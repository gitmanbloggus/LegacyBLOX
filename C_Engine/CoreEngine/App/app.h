/*
    OpenBLOX app: screens and controls shared by every platform.

    Screens: place picker -> loading -> game, with a pause menu and settings.
    The platform layer only creates the window and GL context, forwards
    touch and key events (appTouch for each finger, or appPointer* for a single
    pointer, appKey, appChar), calls appFrame() once per
    frame and swaps buffers. It provides:
        double platformTime();
        void   platformCameraLook(...)  -- not needed; the camera is set up here
    and the GL helpers platformPerspective() / platformLookAt().

    Places are found in the folders given to appInit() (*.rbxl, *.rbxlx).
    Settings are saved to $HOME/.openblox.cfg.
*/

#ifndef _APP_H_
#define _APP_H_

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

#include "../UI/ui.h"
#include "library.h"
#include "avatar.h"
#include "online.h"

// Game keys (held state) and menu keys, as sent by the platform
enum AppKey {
    KEY_NONE, KEY_W, KEY_A, KEY_S, KEY_D, KEY_JUMP,
    KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_ZOOM_IN, KEY_ZOOM_OUT,
    KEY_ENTER, KEY_BACK, KEY_COUNT
};

enum AppScreen { SCREEN_PICKER, SCREEN_LOADING, SCREEN_GAME, SCREEN_MENU, SCREEN_SETTINGS, SCREEN_AVATAR, SCREEN_CONNECTING,
                 SCREEN_SERVERS, SCREEN_ADD_SERVER, SCREEN_PLACE };

struct AppSettings {
    float drawDistance = 350;
    bool textures = true;
    bool sky = true;
    bool showFps = false;
    bool touchControls = true;
    // Single-touch joystick: left/right turns and pushing past the top jumps, so
    // one finger does everything (resistive screens). Off: the stick walks in
    // every direction, for screens where another finger can turn and jump.
    bool singleTouchStick = true;
};

struct PlaceEntry {
    std::string path, name;
    long size;
    long modified = 0;
    UiImage thumb;          // snapshot, loaded when first shown
    bool thumbTried = false;
};

#define APP_FOV 70.0f


struct App {
    AppScreen screen = SCREEN_PICKER;
    AppScreen settingsReturn = SCREEN_PICKER;
    AppSettings settings;
    std::vector<std::string> placeDirs;
    std::vector<PlaceEntry> places;
    std::string message;            // shown on the home screen (load errors)
    int selected = -1;              // place shown in the detail panel
    UiImage background, defaultThumb, logo;
    int playingPlace = -1;
    bool thumbPending = false;      // take a snapshot once the place has been on screen a moment
    float thumbTimer = 0;
    bool quit = false;

    Node *dataModel = nullptr;
    Node *characterModel = nullptr;
    int loadingPlace = -1;
    int loadingFramesShown = 0;
    std::string placeName, loadingPath;
    bool online = false;            // the place being loaded or played is a server's

    bool keys[KEY_COUNT];

    // Touch controls
    // Built for single-touch screens (the N900's resistive one, older Android
    // phones): the stick alone walks (up/down), turns (left/right) and jumps
    // (pushed past the top of its ring).
    bool stickActive = false;
    float stickX = 0, stickY = 0;   // -1..1
    bool stickJump = false;
    bool jumpTouch = false;
    bool cameraDrag = false;
    float stickPX = 0, stickPY = 0;     // where the stick's finger is

    // Fingers (multi-touch on Android 2.0+; one on the N900 and Android 1.6).
    // Each takes a role when it touches down.
    struct Finger { int id; int role; float x, y; bool used; float startX, startY; bool moved; } fingers[5];
    int tool = 0;                       // GameTool in hand
    std::vector<int> tools;             // the place's building tools
    bool tapPending = false;            // a tap on the world with a tool in hand
    float tapX = 0, tapY = 0;
    int uiFinger = -1;                  // the finger driving the UI widgets
    float dragYaw = 0, dragPitch = 0;
    float lastPX = 0, lastPY = 0;

    // FPS counter
    double fpsTime = 0;
    int fpsFrames = 0;
    float fps = 0;
};

static App app;

struct SavedServer { std::string address, name; };

// The home, Servers and place screens (browse.h)
struct Browse {
    bool online = false;            // the Online tab, else Local
    int localTab = 0, onlineTab = 0;
    float gridScroll = 0, serverScroll = 0, instanceScroll = 0, textScroll = 0, lastY = 0;
    std::vector<SavedServer> servers;
    int server = -1;                // the chosen one
    std::string direct;             // an address joined without saving it (OB_JOIN)
    std::string address;            // being typed on the Add screen
    bool addBack = false;
    int removing = -1;
    int place = -1, instance = 0;   // on the place page
    std::map<uint64_t, UiImage> pictures;
};

static Browse browse;

// ---- settings file -----------------------------------------------------------

static std::string appSettingsPath() {
    const char *home = getenv("HOME");
    return std::string(home ? home : ".") + "/.openblox.cfg";
}

static void appLoadSettings() {
    FILE *f = fopen(appSettingsPath().c_str(), "r");
    if (!f) return;
    char key[64];
    float v;
    while (fscanf(f, "%63s %f", key, &v) == 2) {
        if (!strcmp(key, "drawDistance")) app.settings.drawDistance = v;
        else if (!strcmp(key, "textures")) app.settings.textures = v != 0;
        else if (!strcmp(key, "sky")) app.settings.sky = v != 0;
        else if (!strcmp(key, "showFps")) app.settings.showFps = v != 0;
        else if (!strcmp(key, "touchControls")) app.settings.touchControls = v != 0;
        else if (!strcmp(key, "singleTouchStick")) app.settings.singleTouchStick = v != 0;
    }
    fclose(f);
}

static void appSaveSettings() {
    FILE *f = fopen(appSettingsPath().c_str(), "w");
    if (!f) return;
    fprintf(f, "drawDistance %g\ntextures %d\nsky %d\nshowFps %d\ntouchControls %d\nsingleTouchStick %d\n",
            app.settings.drawDistance, app.settings.textures, app.settings.sky,
            app.settings.showFps, app.settings.touchControls, app.settings.singleTouchStick);
    fclose(f);
}

static void appApplySettings() {
    batchWorld.drawDistance = app.settings.drawDistance;
    renderTextures = app.settings.textures;
    renderSky = app.settings.sky;
}

// ---- places --------------------------------------------------------------------

static bool hasPlaceExtension(const char *name) {
    size_t n = strlen(name);
    return (n > 5 && !strcasecmp(name + n - 5, ".rbxl")) || (n > 6 && !strcasecmp(name + n - 6, ".rbxlx"));
}

static void appScanPlaces() {
    app.places.clear();
    for (size_t d = 0; d < app.placeDirs.size(); d++) {
        DIR *dir = opendir(app.placeDirs[d].c_str());
        if (!dir) continue;
        while (struct dirent *e = readdir(dir)) {
            if (!hasPlaceExtension(e->d_name)) continue;
            PlaceEntry p;
            p.path = app.placeDirs[d] + "/" + e->d_name;
            p.name = e->d_name;
            p.name = p.name.substr(0, p.name.rfind('.'));
            FILE *f = fopen(p.path.c_str(), "rb");
            p.size = 0;
            if (f) { fseek(f, 0, SEEK_END); p.size = ftell(f); fclose(f); }
            struct stat st;
            if (!stat(p.path.c_str(), &st)) p.modified = (long)st.st_mtime;
            bool dup = false;
            for (size_t i = 0; i < app.places.size() && !dup; i++) dup = app.places[i].name == p.name;
            if (!dup) app.places.push_back(p);
        }
        closedir(dir);
    }
    std::sort(app.places.begin(), app.places.end(), [](const PlaceEntry &a, const PlaceEntry &b) {
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

// Images from the ROBLOX 1.0 Android app (tools/extract_apk_ui.sh), if present.
static void appLoadUiImages() {
    if (!contentDir[0]) return;
    std::string ui = std::string(contentDir) + "/ui/";
    app.background = uiImageLoad((ui + "home_bkg.png").c_str(), 1024, GL_RGB);
    app.defaultThumb = uiImageLoad((ui + "placeholder.png").c_str(), 128, GL_RGBA);
    app.logo = uiImageLoad((ui + "roblox_logo.png").c_str(), 512, GL_RGBA);
}

// ---- server addresses -------------------------------------------------------------

#define ADDRESS_MAX 80

static bool appAddressChar(char c) { return isalnum((unsigned char)c) || c == '.' || c == '-' || c == ':'; }

static void appJoin(const std::string &address);        // browse.h
static void browseAddServer();
static void browseLoadServers();

// After a lost GL context (Android): every texture id is gone.
static void appReloadGL() {
    appLoadUiImages();
    for (size_t i = 0; i < app.places.size(); i++) {
        app.places[i].thumb = UiImage();
        app.places[i].thumbTried = false;
    }
    browse.pictures.clear();
}

static void appInit(const std::vector<std::string> &placeDirs, Node *characterModel) {
    memset(app.keys, 0, sizeof(app.keys));
    memset(app.fingers, 0, sizeof(app.fingers));
    app.placeDirs = placeDirs;
    app.characterModel = characterModel;
    const char *user = getenv("USER");
    std::string defaultName = (user && *user && strcmp(user, "user") && strcmp(user, "root")) ? user : "Player";
    gameInitContent();
    appLoadSettings();
    appApplySettings();
    appScanPlaces();
    if (contentDir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/fonts/arial.fnt", contentDir);
        if (!fontLoad(ui.font, path)) print_message("UI: can't load the font %s\n", path);
    }
    appLoadUiImages();
    libraryLoad();
    browseLoadServers();
    gameDrawOthers = onlineDrawPlayers;
    avatarLoad(defaultName);
    avatarApply(characterModel);
}

// ---- input from the platform -----------------------------------------------------

static void appKey(AppKey k, bool down) {
    if (k <= KEY_NONE || k >= KEY_COUNT) return;
    app.keys[k] = down;
    if (!down) return;
    bool inGame = app.screen == SCREEN_GAME;
    switch (k) {
        case KEY_UP:    if (!inGame) uiKey(UIKEY_UP); break;
        case KEY_DOWN:  if (!inGame) uiKey(UIKEY_DOWN); break;
        case KEY_LEFT:  if (!inGame) uiKey(UIKEY_LEFT); break;
        case KEY_RIGHT: if (!inGame) uiKey(UIKEY_RIGHT); break;
        case KEY_ENTER:
            if (app.screen == SCREEN_ADD_SERVER && ui.focus < 0) browseAddServer();
            else uiKey(UIKEY_ENTER);
            break;
        case KEY_BACK:
            // Typing on a real keyboard: Backspace deletes
            if (app.screen == SCREEN_AVATAR && avatar.typing && !avatar.name.empty()) {
                avatar.name.erase(avatar.name.size() - 1);
            } else if (app.screen == SCREEN_ADD_SERVER) {
                if (!browse.address.empty()) browse.address.erase(browse.address.size() - 1);
                else browse.addBack = true;
            } else {
                uiKey(UIKEY_BACK);
            }
            break;
        default: break;
    }
}


// Typed characters (for the search box)
static void appChar(char c) {
    if (app.screen == SCREEN_AVATAR) {
        if (avatar.tab == 2 && avatarNameChar(c)) { avatar.typing = true; avatarType(c); }
        return;
    }
    if (app.screen == SCREEN_ADD_SERVER && appAddressChar(c) && browse.address.size() < ADDRESS_MAX) browse.address += c;
}

// ---- touch / pointer -----------------------------------------------------------

enum TouchAction { TOUCH_DOWN, TOUCH_MOVE, TOUCH_UP };
enum FingerRole { ROLE_NONE, ROLE_UI, ROLE_STICK, ROLE_JUMP, ROLE_CAMERA };

// The tool buttons along the bottom of the screen
static void hudToolRect(int i, int count, float *x, float *y, float *w, float *h) {
    float s = ui.height / 480.0f, bw = 108 * s, gap = 6 * s;
    *w = bw; *h = 44 * s;
    *x = ui.width * 0.5f - (count * bw + (count - 1) * gap) * 0.5f + i * (bw + gap);
    *y = ui.height - *h - 8 * s;
}

// Where the HUD's controls are (shared by drawing and touch handling)
struct HudLayout { float menuX, menuY, menuW, menuH, stickX, stickY, stickR, jumpX, jumpY, jumpR; };
static HudLayout hudLayout() {
    float s = ui.height / 480.0f, w = (float)ui.width, h = (float)ui.height;
    HudLayout l;
    l.menuX = 10 * s; l.menuY = 10 * s; l.menuW = 110 * s; l.menuH = 44 * s;
    l.stickR = 70 * s; l.stickX = 30 * s + l.stickR; l.stickY = h - 30 * s - l.stickR;
    l.jumpR = 50 * s; l.jumpX = w - 40 * s - l.jumpR; l.jumpY = h - 40 * s - l.jumpR;
    return l;
}

static void appReleaseStick() {
    app.stickActive = false;
    app.stickX = app.stickY = 0;
    app.stickJump = false;
}

// A finger (id) touched down, moved or lifted at x, y (pixels).
static void appTouch(int id, TouchAction what, float x, float y) {
    App::Finger *f = nullptr;
    for (int i = 0; i < 5 && !f; i++) if (app.fingers[i].used && app.fingers[i].id == id) f = &app.fingers[i];

    if (what == TOUCH_DOWN) {
        if (f) appTouch(id, TOUCH_UP, f->x, f->y);      // a lost lift: end it first
        f = nullptr;
        for (int i = 0; i < 5 && !f; i++) if (!app.fingers[i].used) f = &app.fingers[i];
        if (!f) return;
        f->used = true; f->id = id; f->x = x; f->y = y;
        f->startX = x; f->startY = y; f->moved = false;
        f->role = ROLE_UI;
        if (app.screen == SCREEN_GAME) {
            HudLayout l = hudLayout();
            float sdx = x - l.stickX, sdy = y - l.stickY, jdx = x - l.jumpX, jdy = y - l.jumpY;
            bool onTool = false;
            for (int i = 0; i < (int)app.tools.size() && !onTool; i++) {
                float bx, by, bw, bh;
                hudToolRect(i, (int)app.tools.size(), &bx, &by, &bw, &bh);
                onTool = uiInside(bx, by, bw, bh, x, y);
            }
            if (uiInside(l.menuX, l.menuY, l.menuW, l.menuH, x, y) || onTool) f->role = ROLE_UI;
            else if (app.settings.touchControls && sdx * sdx + sdy * sdy < (l.stickR * 1.4f) * (l.stickR * 1.4f)) f->role = ROLE_STICK;
            else if (app.settings.touchControls && jdx * jdx + jdy * jdy < (l.jumpR * 1.3f) * (l.jumpR * 1.3f)) f->role = ROLE_JUMP;
            else f->role = ROLE_CAMERA;
        }
        switch (f->role) {
            case ROLE_UI:
                if (app.uiFinger < 0) {
                    app.uiFinger = id;
                    app.lastPX = x; app.lastPY = y;
                    uiPointerDown(x, y);
                } else {
                    f->role = ROLE_NONE;            // the UI follows one finger
                }
                break;
            case ROLE_STICK: app.stickActive = true; app.stickPX = x; app.stickPY = y; break;
            case ROLE_JUMP:  app.jumpTouch = true; break;
            default: break;
        }
        return;
    }
    if (!f) return;

    if (what == TOUCH_MOVE) {
        switch (f->role) {
            case ROLE_UI:     uiPointerMove(x, y); break;
            case ROLE_STICK:  app.stickPX = x; app.stickPY = y; break;
            // Dragging right turns the view right; dragging up swings the camera
            // down behind the character so the view tilts up.
            case ROLE_CAMERA:
                if (fabsf(x - f->startX) + fabsf(y - f->startY) > 20.0f * ui.height / 480.0f) f->moved = true;
                if (app.tool && !f->moved) return;      // maybe a tap: don't turn yet
                app.dragYaw -= (x - f->x) * 0.4f; app.dragPitch += (y - f->y) * 0.4f; break;
            default: break;
        }
        f->x = x; f->y = y;
        return;
    }

    // TOUCH_UP
    switch (f->role) {
        case ROLE_UI:    uiPointerUp(x, y); app.uiFinger = -1; break;
        case ROLE_STICK: appReleaseStick(); break;
        case ROLE_JUMP: {
            bool other = false;
            for (int i = 0; i < 5; i++)
                if (&app.fingers[i] != f && app.fingers[i].used && app.fingers[i].role == ROLE_JUMP) other = true;
            app.jumpTouch = other;
            break;
        }
        case ROLE_CAMERA:
            if (app.tool && !f->moved && app.screen == SCREEN_GAME) { app.tapPending = true; app.tapX = x; app.tapY = y; }
            break;
        default: break;
    }
    f->used = false;
}

// Single-pointer platforms (mouse, resistive touchscreen): finger 0
static void appPointerDown(float x, float y) { appTouch(0, TOUCH_DOWN, x, y); }
static void appPointerMove(float x, float y) { appTouch(0, TOUCH_MOVE, x, y); }
static void appPointerUp(float x, float y) { appTouch(0, TOUCH_UP, x, y); }

// The window lost the keyboard or touch: releases may never arrive, so forget
// held keys and lift every finger.
static void appFocusLost() {
    memset(app.keys, 0, sizeof(app.keys));
    for (int i = 0; i < 5; i++)
        if (app.fingers[i].used) appTouch(app.fingers[i].id, TOUCH_UP, app.fingers[i].x, app.fingers[i].y);
}

// ---- screens -------------------------------------------------------------------

static void appTitle(const char *title) {
    float s = uiScale();
    uiText(ui.width * 0.5f, 18 * s, 40 * s, title, UI_TEXT, UI_CENTER);
}

static void appBackground() {
    glClearColor(0.12f, 0.16f, 0.24f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void appImageCover(const UiImage &img, float x, float y, float w, float h, UiColor tint);

// Switch to playing. Keys held in a menu are forgotten, so a key whose release
// went to another screen can't keep the character walking or the camera turning.
static void appEnterGame() {
    memset(app.keys, 0, sizeof(app.keys));
    app.stickActive = app.jumpTouch = app.cameraDrag = false;
    app.stickX = app.stickY = 0;
    for (int i = 0; i < 5; i++)
        if (app.fingers[i].used && app.fingers[i].role != ROLE_UI) app.fingers[i].used = false;
    app.dragYaw = app.dragPitch = 0;
    app.screen = SCREEN_GAME;
    ui.focus = -1;
}

static void appStartLoading(int index) {
    app.loadingPlace = index;
    app.loadingFramesShown = 0;
    app.placeName = app.places[index].name;
    app.loadingPath = app.places[index].path;
    app.online = false;
    app.screen = SCREEN_LOADING;
}

// The server's place, wherever it was found on this device.
static void appStartOnline(const std::string &path) {
    app.loadingPlace = -1;
    app.loadingFramesShown = 0;
    app.placeName = net.placeName;
    app.loadingPath = path;
    app.online = true;
    app.screen = SCREEN_LOADING;
}

static void appConnecting() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    if (app.background.tex) {
        appImageCover(app.background, 0, 0, w, h, uiRGBA(255, 255, 255));
        uiRect(0, 0, w, h, uiRGBA(10, 20, 40, 150));
    }
    if (net.stage == NET_REDIRECT_READY) {
        char to[200];
        snprintf(to, sizeof(to), "%s:%d", net.host.c_str(), net.redirect);
        netConnect(to, avatar.name, avatar.colors, avatar.face, platformTime());
    }
    if (net.stage == NET_LOBBY) {               // it couldn't: back to the place, which says why
        app.message = net.sorry;
        app.screen = SCREEN_PLACE;
        ui.focus = -1;
        return;
    }
    appTitle("Joining");
    char msg[200] = "Connecting...";
    if (net.stage == NET_STARTING) snprintf(msg, sizeof(msg), "Finding a server...");
    if (net.stage == NET_DOWNLOADING)
        snprintf(msg, sizeof(msg), "Downloading %s: %d%%", net.placeName.c_str(),
                 (int)(net.place.size() * 100.0 / net.placeSize));
    uiTextFit(w * 0.5f, h * 0.45f, 26 * s, msg, w - 40 * s, UI_TEXT, UI_CENTER);
    bool cancel = uiButton(w * 0.5f - 110 * s, h * 0.65f, 220 * s, 50 * s, "Cancel") || ui.keyPressed[UIKEY_BACK];

    if (net.stage == NET_WELCOMED) {
        // Do we have this very file already?
        std::string found;
        std::string cached = onlineCachePath(net.placeHash);
        for (size_t i = 0; i < app.places.size() && found.empty(); i++)
            if (app.places[i].size == (long)net.placeSize &&
                onlineFileMatches(app.places[i].path, net.placeSize, net.placeHash)) found = app.places[i].path;
        if (found.empty() && onlineFileMatches(cached, net.placeSize, net.placeHash)) found = cached;
        if (!found.empty()) appStartOnline(found);
        else netWantPlace();
    } else if (net.stage == NET_DOWNLOADED) {
        std::string cached = onlineCachePath(net.placeHash);
        if (onlineSavePlace(cached)) appStartOnline(cached);
        else netFail("Can't save the place (is the storage full?)");
    }
    if (cancel) {
        netClose();
        app.screen = SCREEN_PICKER;
        ui.focus = -1;
    }
}

// The classic head: a yellow circle with the client's face on it.
static void appAvatar(float cx, float cy, float r) {
    uiCircle(cx, cy, r, uiRGBA(245, 205, 48));
    if (faceTex) uiQuad(faceTex, cx - r, cy - r, cx + r, cy + r, 0, 0, 1, 1, uiRGBA(255, 255, 255));
}

// A placeholder thumbnail: a colour from the name, and its first letter.
static void appThumb(float x, float y, float w, float h, const std::string &name) {
    static const int palette[8][3] = {{196, 40, 28}, {13, 105, 172}, {75, 151, 75}, {245, 205, 48},
                                      {218, 133, 65}, {107, 50, 124}, {39, 70, 45}, {99, 95, 98}};
    unsigned int hsh = 0;
    for (size_t i = 0; i < name.size(); i++) hsh = hsh * 31 + (unsigned char)name[i];
    const int *c = palette[hsh % 8];
    uiRect(x, y, w, h, uiRGBA(c[0], c[1], c[2]));
    uiFrame(x, y, w, h, 2 * uiScale(), uiRGBA(0, 0, 0, 120));
    char letter[2] = {name.empty() ? '?' : (char)toupper((unsigned char)name[0]), 0};
    uiText(x + w * 0.5f, y + h * 0.5f - h * 0.3f, h * 0.6f, letter, uiRGBA(255, 255, 255, 220), UI_CENTER);
}

// Draw an image over a rectangle, cropped to fill it without stretching.
static void appImageCover(const UiImage &img, float x, float y, float w, float h, UiColor tint) {
    if (!img.tex || img.w <= 0 || img.h <= 0) return;
    float ia = (float)img.w / img.h, ra = w / h;
    float u0 = 0, u1 = 1, v0 = 0, v1 = 1;
    if (ra > ia) { float k = ia / ra; v0 = (1 - k) * 0.5f; v1 = 1 - v0; }
    else         { float k = ra / ia; u0 = (1 - k) * 0.5f; u1 = 1 - u0; }
    uiQuad(img.tex, x, y, x + w, y + h, u0, v0, u1, v1, tint);
}

static void appEnsureThumb(PlaceEntry &p) {
    if (!p.thumbTried) {
        p.thumb = thumbLoad(p.name);
        p.thumbTried = true;
    }
}

// A thumbnail: the place's snapshot, else the app's default picture, else a colour.
static void appPlaceThumb(PlaceEntry &p, float x, float y, float w, float h) {
    appEnsureThumb(p);
    if (p.thumb.tex) appImageCover(p.thumb, x, y, w, h, uiRGBA(255, 255, 255));
    else if (app.defaultThumb.tex) {
        // Not visited yet: the "R" icon on a dark tile
        uiRect(x, y, w, h, uiRGBA(45, 50, 60));
        float sz = fminf(w, h) * 0.7f;
        appImageCover(app.defaultThumb, x + (w - sz) * 0.5f, y + (h - sz) * 0.5f, sz, sz, uiRGBA(255, 255, 255));
    } else appThumb(x, y, w, h, p.name);
    uiFrame(x, y, w, h, 2 * uiScale(), uiRGBA(0, 0, 0, 140));
}

static std::string appWhen(long t) {
    if (!t) return "never";
    long d = (long)time(nullptr) - t;
    char buf[64];
    if (d < 120) return "just now";
    if (d < 7200) snprintf(buf, sizeof(buf), "%ld minutes ago", d / 60);
    else if (d < 172800) snprintf(buf, sizeof(buf), "%ld hours ago", d / 3600);
    else snprintf(buf, sizeof(buf), "%ld days ago", d / 86400);
    return buf;
}

#include "browse.h"

static void appAvatarEditor() {
    if (app.background.tex) {
        appImageCover(app.background, 0, 0, (float)ui.width, (float)ui.height, uiRGBA(255, 255, 255));
        uiRect(0, 0, (float)ui.width, (float)ui.height, uiRGBA(10, 20, 40, 150));
    }
    bool back = ui.keyPressed[UIKEY_BACK];
    if (avatarScreen(app.characterModel) || back) {
        if (avatar.name.empty()) avatar.name = "Player";
        avatarSave();
        avatarApply(app.characterModel);
        app.screen = SCREEN_PICKER;
        ui.focus = -1;
    }
}

static void appLoading() {
    float s = uiScale();
    if (app.background.tex) {
        appImageCover(app.background, 0, 0, (float)ui.width, (float)ui.height, uiRGBA(255, 255, 255));
        uiRect(0, 0, (float)ui.width, (float)ui.height, uiRGBA(10, 20, 40, 150));
    }
    appTitle("OpenBLOX");
    char msg[300];
    snprintf(msg, sizeof(msg), "Loading %s...", app.placeName.c_str());
    uiText(ui.width * 0.5f, ui.height * 0.5f - 15 * s, 26 * s, msg, UI_TEXT, UI_CENTER);
}

// Load once the loading screen has been on screen for a frame.
static void appDoLoading() {
    if (app.loadingFramesShown++ < 2) return;
    FILE *f = fopen(app.loadingPath.c_str(), "rb");
    Node *dm = f ? parseRBXL(f) : nullptr;
    if (f) fclose(f);
    if (!dm) {
        app.message = "Couldn't load " + app.placeName;
        if (app.online) netClose();
        app.screen = SCREEN_PICKER;
        return;
    }
    app.dataModel = dm;
    if (app.online) syncStart(dm);          // number the objects as the server does
    gameRemote = app.online;
    if (!app.online) libraryPlayed(app.placeName);
    app.playingPlace = app.loadingPlace;
    app.thumbPending = !app.online;
    app.thumbTimer = 0;
    if (app.online) snprintf(gamePlayerName, sizeof(gamePlayerName), "%s", net.name.c_str());   // may be "Name2"
    gameInit(dm, app.characterModel);
    app.tool = 0;
    app.tapPending = false;
    app.tools.clear();
#ifdef OB_SCRIPTS
    gameFindTools(dm, app.tools);
#endif
    appApplySettings();
    app.message.clear();
    appEnterGame();
    if (app.online) netReady(platformTime());
}

static void appLeavePlace() {
    if (app.online) {
        netClose();
        onlineClearLooks();
        syncStop();
        avatarApply(app.characterModel);        // our own name again
        app.online = false;
    }
    gameUnload(app.dataModel);
    app.dataModel = nullptr;
    app.screen = SCREEN_PICKER;
    ui.focus = -1;
}

static void appSettings() {
    float s = uiScale(), w = (float)ui.width;
    if (app.settingsReturn == SCREEN_PICKER && app.background.tex) {
        appImageCover(app.background, 0, 0, w, (float)ui.height, uiRGBA(255, 255, 255));
        uiRect(0, 0, w, (float)ui.height, uiRGBA(10, 20, 40, 120));
    }
    uiRect(w * 0.5f - 280 * s, 10 * s, 560 * s, ui.height - 20 * s, UI_PANEL);
    appTitle("Settings");
    float x = w * 0.5f - 250 * s, bw = 500 * s, bh = 44 * s, y = 70 * s, gap = 51 * s;
    char label[96];

    snprintf(label, sizeof(label), "Draw distance: %d studs", (int)app.settings.drawDistance);
    uiText(x, y + 12 * s, 22 * s, label, UI_TEXT);
    if (uiButton(x + bw - 130 * s, y, 60 * s, bh, "-")) app.settings.drawDistance = fmaxf(100, app.settings.drawDistance - 50);
    if (uiButton(x + bw - 60 * s, y, 60 * s, bh, "+")) app.settings.drawDistance = fminf(1000, app.settings.drawDistance + 50);
    y += gap;
    if (uiButton(x, y, bw, bh, app.settings.textures ? "Surface textures: on" : "Surface textures: off", app.settings.textures))
        app.settings.textures = !app.settings.textures;
    y += gap;
    if (uiButton(x, y, bw, bh, app.settings.sky ? "Sky: on" : "Sky: off", app.settings.sky))
        app.settings.sky = !app.settings.sky;
    y += gap;
    if (uiButton(x, y, bw, bh, app.settings.touchControls ? "Touch controls: on" : "Touch controls: off", app.settings.touchControls))
        app.settings.touchControls = !app.settings.touchControls;
    y += gap;
    if (uiButton(x, y, bw, bh, app.settings.singleTouchStick ? "Joystick: single-touch" : "Joystick: regular",
                 app.settings.singleTouchStick))
        app.settings.singleTouchStick = !app.settings.singleTouchStick;
    y += gap;
    if (uiButton(x, y, bw, bh, app.settings.showFps ? "Show FPS: on" : "Show FPS: off", app.settings.showFps))
        app.settings.showFps = !app.settings.showFps;
    y += gap + 10 * s;
    if (app.settingsReturn == SCREEN_PICKER) {
        if (uiButton(x, y, bw * 0.32f, bh, "Back") || ui.keyPressed[UIKEY_BACK]) {
            appSaveSettings();
            app.screen = SCREEN_PICKER;
            ui.focus = -1;
        }
        if (uiButton(x + bw * 0.34f, y, bw * 0.32f, bh, "Rescan places")) { appScanPlaces(); app.message.clear(); }
        if (uiButton(x + bw * 0.68f, y, bw * 0.32f, bh, "Quit")) { appSaveSettings(); app.quit = true; }
        appApplySettings();
        return;
    }
    if (uiButton(x, y, bw, bh, "Back") || ui.keyPressed[UIKEY_BACK]) {
        appSaveSettings();
        app.screen = app.settingsReturn;
        ui.focus = -1;
    }
    appApplySettings();
}

static void appMenu() {
    float s = uiScale(), w = (float)ui.width;
    float bw = 360 * s, bh = 52 * s, x = w * 0.5f - bw * 0.5f, y = 100 * s, gap = 64 * s;
    uiRect(x - 20 * s, 20 * s, bw + 40 * s, 5 * gap + 100 * s, UI_PANEL);
    appTitle(app.placeName.c_str());
    if (uiButton(x, y, bw, bh, "Resume") || ui.keyPressed[UIKEY_BACK]) appEnterGame();
    y += gap;
    if (uiButton(x, y, bw, bh, "Reset character")) {
        if (app.online) netSendReset();         // the server decides: die, then respawn
        else characterSpawn(gameWorld);
        appEnterGame();
    }
    y += gap;
    if (uiButton(x, y, bw, bh, "Settings")) { app.settingsReturn = SCREEN_MENU; app.screen = SCREEN_SETTINGS; ui.focus = -1; }
    y += gap;
    if (uiButton(x, y, bw, bh, "Leave place")) appLeavePlace();
    y += gap;
    if (uiButton(x, y, bw, bh, "Quit")) app.quit = true;
}

// In-game overlay: menu button, FPS, touch joystick and jump button.
static void appHud() {
    float s = uiScale(), w = (float)ui.width;
    HudLayout l = hudLayout();
    if (uiButton(l.menuX, l.menuY, l.menuW, l.menuH, "Menu") || ui.keyPressed[UIKEY_BACK]) {
        app.screen = SCREEN_MENU;
        ui.focus = 0;
        return;
    }
    if (app.online) onlineHud((app.settings.showFps ? 40 : 10) * s);
    if (app.settings.showFps) {
        char t[32];
        snprintf(t, sizeof(t), "%.0f fps", app.fps);
        uiText(w - 10 * s, 12 * s, 20 * s, t, UI_TEXT, UI_RIGHT);
    }
    // Messages and hints that scripts put in Workspace (2007 style)
    if (gameWorld) {
        for (size_t i = 0; i < gameWorld->children.size(); i++) {
            TextNode *t = dynamic_cast<TextNode*>(gameWorld->children[i]);
            if (!t || t->text.empty()) continue;
            if (!strcmp(t->type, "Hint")) {
                uiRect(0, 0, w, 30 * s, uiRGBA(0, 0, 0, 150));
                uiTextFit(w * 0.5f, 4 * s, 20 * s, t->text.c_str(), w - 20 * s, UI_TEXT, UI_CENTER);
            } else {
                float h = (float)ui.height;
                uiRect(0, h * 0.35f, w, h * 0.2f, uiRGBA(0, 0, 0, 150));
                uiTextFit(w * 0.5f, h * 0.45f - 14 * s, 28 * s, t->text.c_str(), w - 40 * s, UI_TEXT, UI_CENTER);
            }
        }
    }
#ifdef OB_SCRIPTS
    // Building tools: tap one to hold it, then tap the world
    static const char *toolNames[4] = {"", "Hammer", "Clone", "Move"};
    for (int i = 0; i < (int)app.tools.size(); i++) {
        float bx, by, bw, bh;
        hudToolRect(i, (int)app.tools.size(), &bx, &by, &bw, &bh);
        int t = app.tools[i];
        if (uiButton(bx, by, bw, bh, toolNames[t], app.tool == t, true)) {
            app.tool = app.tool == t ? 0 : t;
            gameHeldPart = nullptr;
            net.selfFlags = 0;
        }
    }
    if (app.tool) {
        const char *hint = app.tool == TOOL_HAMMER ? "Tap a brick to break it" : app.tool == TOOL_CLONE ? "Tap a brick to copy it" :
                           gameHeldPart || (net.selfFlags & NET_SELF_HOLDING) ? "Tap where to put it" : "Tap a brick to pick it up";
        uiText(w * 0.5f, ui.height - 78 * s, 18 * s, hint, UI_TEXT, UI_CENTER);
    }
#endif
    if (!app.settings.touchControls) return;

    // Fingers were given their roles in appTouch(); here the stick is read and drawn.
    float r = l.stickR, cx = l.stickX, cy = l.stickY;
    float kx = cx, ky = cy;
    app.stickJump = false;
    if (app.stickActive) {
        float dx = app.stickPX - cx, dy = app.stickPY - cy, len = sqrtf(dx * dx + dy * dy);
        app.stickJump = app.settings.singleTouchStick && dy < -r * 1.25f;   // pushed past the top of the ring
        if (len > r) { dx *= r / len; dy *= r / len; }
        // Single-touch: a small dead zone so walking straight doesn't also turn
        app.stickX = (app.settings.singleTouchStick && fabsf(dx) < r * 0.15f) ? 0 : dx / r;
        app.stickY = dy / r;
        kx = cx + dx; ky = cy + dy;
    }
    uiCircle(cx, cy, r, uiRGBA(0, 0, 0, 90));
    if (app.settings.singleTouchStick) {
        // Jump marker above the ring
        float my = cy - r * 1.25f;
        UiColor mc = app.stickJump ? uiRGBA(255, 210, 60, 230) : uiRGBA(255, 255, 255, 120);
        uiPush(0);
        UiVtx tri[3] = {{cx, my - 14 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}},
                        {cx - 14 * s, my + 4 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}},
                        {cx + 14 * s, my + 4 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}}};
        ui.verts.insert(ui.verts.end(), tri, tri + 3);
        ui.segments.back().count += 3;
    }
    uiCircle(kx, ky, r * 0.45f, uiRGBA(255, 255, 255, app.stickActive ? 170 : 110));
    uiCircle(l.jumpX, l.jumpY, l.jumpR, uiRGBA(0, 0, 0, app.jumpTouch ? 150 : 90));
    uiText(l.jumpX, l.jumpY - 13 * s, 24 * s, "Jump", UI_TEXT, UI_CENTER);
}

static void appRenderWorld() {
    glViewport(0, 0, ui.width, ui.height);
    glClearColor(0.5f, 0.6f, 0.8f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    platformPerspective(APP_FOV, (float)ui.width / ui.height, 0.5f, 1024.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    platformLookAt(player.camEye.x, player.camEye.y, player.camEye.z,
                   player.camTarget.x, player.camTarget.y, player.camTarget.z, 0, 1, 0);
    gameRender();
}

// One frame: update, draw the world (if any) and the UI.
static void appFrame(float dt, int width, int height) {
    double now = platformTime();
    app.fpsFrames++;
    if (now - app.fpsTime >= 1.0) {
        app.fps = app.fpsFrames / (float)(now - app.fpsTime);
        app.fpsFrames = 0;
        app.fpsTime = now;
    }

    if (app.screen == SCREEN_LOADING) appDoLoading();

    netPoll(now);
    if (app.online && app.dataModel && net.stage != NET_PLAYING) {
        std::string why = net.error.empty() ? "Disconnected" : net.error;
        appLeavePlace();
        app.message = why;
        browse.online = true;
    }
    if (app.screen == SCREEN_CONNECTING && net.stage == NET_FAILED) {
        app.message = net.error;
        netClose();                     // the home screen connects again
        app.screen = SCREEN_PICKER;
    }
    // The chosen server tells us its name
    if (net.stage == NET_LOBBY && browse.direct.empty() && browse.server >= 0 &&
        browse.servers[browse.server].name != net.serverName) {
        browse.servers[browse.server].name = net.serverName;
        browseSaveServers();
    }
    browsePictures();

    bool inPlace = app.dataModel && (app.screen == SCREEN_GAME || app.screen == SCREEN_MENU ||
                                     (app.screen == SCREEN_SETTINGS && app.settingsReturn == SCREEN_MENU));
    if (inPlace) {
        // The HUD runs first so it can take the pointer from the camera.
        uiBegin(width, height);
        if (app.screen == SCREEN_GAME) appHud();
        else if (app.screen == SCREEN_MENU) appMenu();
        else appSettings();

        bool playing = app.screen == SCREEN_GAME;
        // Keyboard: WASD walk, arrows turn/tilt. Stick: single-touch walks up/down
        // and turns left/right; regular walks in every direction.
        float stickTurn = app.settings.singleTouchStick ? app.stickX : 0.0f;
        float stickStrafe = app.settings.singleTouchStick ? 0.0f : app.stickX;
        float moveX = (app.keys[KEY_D] ? 1.0f : 0.0f) - (app.keys[KEY_A] ? 1.0f : 0.0f) + stickStrafe;
        float moveZ = (app.keys[KEY_S] ? 1.0f : 0.0f) - (app.keys[KEY_W] ? 1.0f : 0.0f) + app.stickY;
        // Right (key or stick) turns the view to the right: a negative camera yaw.
        float yaw = ((app.keys[KEY_LEFT] ? 1.0f : 0.0f) - (app.keys[KEY_RIGHT] ? 1.0f : 0.0f) - stickTurn) * 120.0f * dt
                    + app.dragYaw;
        float pitch = ((app.keys[KEY_UP] ? 1.0f : 0.0f) - (app.keys[KEY_DOWN] ? 1.0f : 0.0f)) * 90.0f * dt + app.dragPitch;
        float zoom = ((app.keys[KEY_ZOOM_OUT] ? 1.0f : 0.0f) - (app.keys[KEY_ZOOM_IN] ? 1.0f : 0.0f)) * 30.0f * dt;
        bool jump = app.keys[KEY_JUMP] || app.jumpTouch || app.stickJump;
        app.dragYaw = app.dragPitch = 0;
        if (!playing) { moveX = moveZ = yaw = pitch = zoom = 0; jump = false; }
        if (app.online && !syncApply()) netFail("The server sent a world this game can't read");
        // Online the world never pauses: others are playing in it
        if (app.screen == SCREEN_GAME || app.screen == SCREEN_MENU || app.online)
            gameUpdate(app.dataModel, moveX, moveZ, jump, yaw, pitch, zoom, playing || app.online ? dt : 0);
        if (app.online) {
            bool dead = false;
#ifdef OB_SCRIPTS
            dead = gameHumanoid && gameHumanoid->health <= 0;
#endif
            onlineUpdate(app.characterModel, dead);
            if (app.screen == SCREEN_GAME) onlineDrawNames(APP_FOV);
        }
#ifdef OB_SCRIPTS
        if (app.tapPending && playing && app.tool) {
            // The ray from the camera through the tapped pixel
            V3 fwd = v3norm(v3sub(player.camTarget, player.camEye));
            V3 right = v3norm(v3cross(fwd, v3(0, 1, 0))), up = v3cross(right, fwd);
            float t = tanf(APP_FOV * 0.5f * (float)M_PI / 180.0f);
            float sx = (app.tapX / width * 2 - 1) * t * width / height, sy = (1 - app.tapY / height * 2) * t;
            V3 dir = v3norm(v3add(fwd, v3add(v3mul(right, sx), v3mul(up, sy))));
            if (app.online) {
                float o[3] = {player.camEye.x, player.camEye.y, player.camEye.z}, d[3] = {dir.x, dir.y, dir.z};
                netSendTool(app.tool, o, d);
            } else {
                gameUseTool(app.tool, player.camEye, dir);
            }
        }
        app.tapPending = false;
#endif

        // Draw the world, then the UI queued above on top of it.
        appRenderWorld();
        if (app.thumbPending && app.screen == SCREEN_GAME && (app.thumbTimer += dt) >= 2.0f) {
            // The place's snapshot for the browser, before the UI is drawn over it
            app.thumbPending = false;
            if (app.playingPlace >= 0 && app.playingPlace < (int)app.places.size()) {
                PlaceEntry &pe = app.places[app.playingPlace];
                pe.thumb = thumbCapture(pe.name, width, height);
                pe.thumbTried = true;
            }
        }
        uiEnd();
        return;
    }

    glViewport(0, 0, width, height);
    appBackground();
    uiBegin(width, height);
    switch (app.screen) {
        case SCREEN_PICKER:   browseHome(); break;
        case SCREEN_SERVERS:  browseServersScreen(); break;
        case SCREEN_ADD_SERVER: browseAddScreen(); break;
        case SCREEN_PLACE:    browsePlacePage(); break;
        case SCREEN_LOADING:  appLoading(); break;
        case SCREEN_SETTINGS: appSettings(); break;
        case SCREEN_AVATAR:   appAvatarEditor(); break;
        case SCREEN_CONNECTING: appConnecting(); break;
        default: break;
    }
    browse.lastY = ui.py;
    bool preview = app.screen == SCREEN_AVATAR;     // not on the frame the editor closes
    uiEnd();
    if (preview) avatarRenderPreview(width, height);
}

#endif // _APP_H_
