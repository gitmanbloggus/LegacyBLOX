/*
    OpenBLOX avatar editor: body colours, face and player name, with a live 3D
    preview. Opened from the player button on the home screen.

    Saved in $HOME/.legacyblox/avatar.txt:
        name <player name>
        colors <head> <torso> <left arm> <right arm> <left leg> <right leg>
        face <classic | none | file name in content/textures/faces>
*/

#ifndef _AVATAR_H_
#define _AVATAR_H_

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

#define AVATAR_PARTS 6
#define AVATAR_NAME_MAX 20

static const char *avatarPartNames[AVATAR_PARTS] = {"Head", "Torso", "Left Arm", "Right Arm", "Left Leg", "Right Leg"};
// The 2007 client's default character (content/fonts/character.rbxm)
static const int avatarDefaultColors[AVATAR_PARTS] = {24, 23, 24, 24, 119, 119};

// BrickColors offered by the editor
static const int avatarPalette[32] = {
    1, 208, 194, 199, 26, 1003, 21, 1004,
    106, 24, 226, 5, 18, 38, 192, 217,
    119, 37, 28, 141, 29, 151, 23, 102,
    11, 45, 107, 104, 9, 101, 153, 125,
};

struct Avatar {
    int colors[AVATAR_PARTS];
    std::string face = "classic";
    std::string name = "Player";

    // Editor state
    int tab = 0;                    // colours, face, name
    int part = 1;                   // part being coloured
    std::vector<std::string> faces; // choices on the face tab
    float yaw = 20;                 // preview turn, degrees
    float dragX = 0;
    bool lowerCase = false;
    bool typing = false;            // a real keyboard is being used on the name tab
    float viewX = 0, viewY = 0, viewW = 0, viewH = 0;   // preview rectangle
};

static Avatar avatar;

static std::string avatarPath() { return libraryDir() + "/avatar.txt"; }

static bool avatarNameChar(char c) { return isalnum((unsigned char)c) || c == '_'; }

static void avatarLoad(const std::string &defaultName) {
    memcpy(avatar.colors, avatarDefaultColors, sizeof(avatar.colors));
    avatar.face = "classic";
    avatar.name = defaultName;
    FILE *f = fopen(avatarPath().c_str(), "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "name ", 5)) {
            std::string n;
            for (const char *c = line + 5; *c && n.size() < AVATAR_NAME_MAX; c++)
                if (avatarNameChar(*c)) n += *c;
            if (!n.empty()) avatar.name = n;
        } else if (!strncmp(line, "colors ", 7)) {
            int c[AVATAR_PARTS];
            if (sscanf(line + 7, "%d %d %d %d %d %d", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]) == AVATAR_PARTS)
                memcpy(avatar.colors, c, sizeof(c));
        } else if (!strncmp(line, "face ", 5)) {
            avatar.face = line + 5;
        }
    }
    fclose(f);
}

static void avatarSave() {
    mkdir(libraryDir().c_str(), 0755);
    FILE *f = fopen(avatarPath().c_str(), "w");
    if (!f) return;
    fprintf(f, "name %s\ncolors", avatar.name.c_str());
    for (int i = 0; i < AVATAR_PARTS; i++) fprintf(f, " %d", avatar.colors[i]);
    fprintf(f, "\nface %s\n", avatar.face.c_str());
    fclose(f);
}

// Give a character model these body colours and this face.
static void avatarDress(Node *model, const int *colors, const std::string &face) {
    if (!model) return;
    for (int i = 0; i < AVATAR_PARTS; i++)
        if (Part *p = findPartNamed(model, avatarPartNames[i])) p->color = colors[i];
    Part *head = findPartNamed(model, "Head");
    if (!head) return;
    for (size_t i = 0; i < head->children.size(); i++) {
        Decal *d = dynamic_cast<Decal*>(head->children[i]);
        if (!d || strcmp(d->name, "face")) continue;
        d->transparency = face == "none" ? 1.0f : 0.0f;
        if (face == "classic" || face == "none")
            snprintf(d->texture, sizeof(d->texture), "rbxasset://textures/face.png");
        else
            snprintf(d->texture, sizeof(d->texture), "rbxasset://textures/faces/%s", face.c_str());
    }
}

// Dress the character model the game draws (and clones for scripts).
static void avatarApply(Node *model) {
    snprintf(gamePlayerName, sizeof(gamePlayerName), "%s", avatar.name.c_str());
    avatarDress(model, avatar.colors, avatar.face);
}

// The client has one face; more can be dropped into content/textures/faces.
static void avatarScanFaces() {
    avatar.faces.clear();
    avatar.faces.push_back("classic");
    avatar.faces.push_back("none");
    if (!contentDir[0]) return;
    DIR *dir = opendir((std::string(contentDir) + "/textures/faces").c_str());
    if (!dir) return;
    while (struct dirent *e = readdir(dir)) {
        size_t n = strlen(e->d_name);
        if (n > 4 && (!strcasecmp(e->d_name + n - 4, ".png") || !strcasecmp(e->d_name + n - 4, ".jpg")))
            avatar.faces.push_back(e->d_name);
    }
    closedir(dir);
    std::sort(avatar.faces.begin() + 2, avatar.faces.end());
}

static void avatarOpen(Node *model) {
    avatarScanFaces();
    avatar.tab = 0;
    avatar.yaw = 20;
    avatar.typing = false;
    characterSetModel(model);
}

static void avatarType(char c) {
    if (avatar.tab == 2 && avatarNameChar(c) && avatar.name.size() < AVATAR_NAME_MAX) avatar.name += c;
}

// The editor's widgets. Returns true when the player is done.
static bool avatarScreen(Node *model) {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    bool changed = false, done = false;

    uiText(14 * s, 12 * s, 30 * s, "Avatar", UI_TEXT);

    // ---- preview (left) ----
    float vx = 12 * s, vy = 54 * s, vw = w * 0.34f, vh = h - vy - 66 * s;
    avatar.viewX = vx; avatar.viewY = vy; avatar.viewW = vw; avatar.viewH = vh;
    uiTextFit(vx + vw, 20 * s, 18 * s, "drag to turn", vw * 0.5f, UI_TEXT_DIM, UI_RIGHT);
    if (ui.pressedThisFrame) avatar.dragX = ui.pressX;
    if ((ui.pointerDown || ui.releasedThisFrame) && uiInside(vx, vy, vw, vh, ui.pressX, ui.pressY)) {
        avatar.yaw = fmodf(avatar.yaw + (ui.px - avatar.dragX) * 0.8f / s, 360.0f);
        avatar.dragX = ui.px;
    }

    // ---- tabs and their contents (right) ----
    float rx = vx + vw + 14 * s, rw = w - rx - 12 * s, ty = 8 * s, th = 40 * s, gap = 6 * s;
    float tabX = rx + 40 * s, tabW = (rw - 40 * s - 2 * gap) / 3;
    const char *tabs[3] = {"Colours", "Face", "Name"};
    for (int t = 0; t < 3; t++)
        if (uiButton(tabX + t * (tabW + gap), ty, tabW, th, tabs[t], avatar.tab == t, true)) avatar.tab = t;

    float y = 56 * s;
    if (avatar.tab == 0) {
        float bw = (rw - 2 * gap) / 3, bh = 40 * s;
        for (int i = 0; i < AVATAR_PARTS; i++) {
            float x = rx + (i % 3) * (bw + gap), by = y + (i / 3) * (bh + gap);
            if (uiButton(x, by, bw, bh, "", avatar.part == i, true)) avatar.part = i;
            unsigned char c[4];
            brickColorRGBA(avatar.colors[i], 0, c);
            uiRect(x + 6 * s, by + 9 * s, 22 * s, 22 * s, uiRGBA(c[0], c[1], c[2]));
            uiTextFit(x + 34 * s, by + 9 * s, 21 * s, avatarPartNames[i], bw - 38 * s, UI_TEXT);
        }
        y += 2 * (bh + gap) + 6 * s;
        float sw = (rw - 7 * gap) / 8, sh = fminf((h - y - 10 * s - 3 * gap) / 4, 64 * s);
        for (int i = 0; i < 32; i++) {
            float x = rx + (i % 8) * (sw + gap), by = y + (i / 8) * (sh + gap);
            bool sel = avatar.colors[avatar.part] == avatarPalette[i];
            if (uiButton(x, by, sw, sh, "", sel, true)) {
                avatar.colors[avatar.part] = avatarPalette[i];
                changed = true;
            }
            unsigned char c[4];
            brickColorRGBA(avatarPalette[i], 0, c);
            float edge = (sel ? 5 : 2) * s;
            uiRect(x + edge, by + edge, sw - 2 * edge, sh - 2 * edge, uiRGBA(c[0], c[1], c[2]));
        }
    } else if (avatar.tab == 1) {
        float bw = (rw - 2 * gap) / 3, bh = 56 * s;
        for (size_t i = 0; i < avatar.faces.size() && i < 18; i++) {
            const std::string &f = avatar.faces[i];
            std::string label = f == "classic" ? "Classic" : f == "none" ? "No face" : f.substr(0, f.rfind('.'));
            if (uiButton(rx + (i % 3) * (bw + gap), y + (i / 3) * (bh + gap), bw, bh, label.c_str(), avatar.face == f, true)) {
                avatar.face = f;
                changed = true;
            }
        }
        if (avatar.faces.size() <= 2)
            uiTextFit(rx, y + bh + 20 * s, 18 * s, "More faces: put .png files in content/textures/faces", rw, UI_TEXT_DIM);
    } else {
        uiRect(rx, y, rw, 46 * s, UI_PANEL);
        std::string shown = avatar.name + "_";
        uiTextFit(rx + 12 * s, y + 9 * s, 28 * s, shown.c_str(), rw - 24 * s, UI_TEXT);
        y += 56 * s;
        // On-screen keyboard: most of the supported devices have no usable one.
        static const char *rows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL_", "ZXCVBNM"};
        float kg = 4 * s, kw = (rw - 9 * kg) / 10, kh = fminf((h - y - 10 * s - 3 * kg) / 4, 62 * s);
        for (int r = 0; r < 4; r++) {
            for (int i = 0; rows[r][i]; i++) {
                char key[2] = {rows[r][i], 0};
                if (avatar.lowerCase) key[0] = (char)tolower((unsigned char)key[0]);
                if (uiButton(rx + i * (kw + kg), y + r * (kh + kg), kw, kh, key, false, true)) avatarType(key[0]);
            }
        }
        float by = y + 3 * (kh + kg), x = rx + 7 * (kw + kg);
        if (uiButton(x, by, kw * 1.5f + kg * 0.5f, kh, avatar.lowerCase ? "ABC" : "abc", false, true))
            avatar.lowerCase = !avatar.lowerCase;
        x += kw * 1.5f + 1.5f * kg;
        if (uiButton(x, by, rx + rw - x, kh, "Del", false, true) && !avatar.name.empty())
            avatar.name.erase(avatar.name.size() - 1);
    }

    // ---- bottom left ----
    float by = h - 56 * s, bw = (vw - gap) * 0.5f;
    if (uiButton(vx, by, bw, 46 * s, "Reset", false, true)) {
        memcpy(avatar.colors, avatarDefaultColors, sizeof(avatar.colors));
        avatar.face = "classic";
        changed = true;
    }
    if (uiButton(vx + bw + gap, by, bw, 46 * s, "Done", false, true)) done = true;

    if (changed) avatarApply(model);
    return done;
}

// The character in the preview rectangle. Call after uiEnd(), so it is drawn
// over the screen's background.
static void avatarRenderPreview(int screenW, int screenH) {
    int x = (int)avatar.viewX, w = (int)avatar.viewW, h = (int)avatar.viewH;
    int y = screenH - (int)avatar.viewY - h;        // GL counts from the bottom
    (void)screenW;
    if (w <= 0 || h <= 0) return;
    glViewport(x, y, w, h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
    glClearColor(0.36f, 0.50f, 0.70f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    float aspect = (float)w / h;
    // Keep the whole character in view in narrow rectangles too
    float dist = 9.5f * fmaxf(1.0f, 0.85f / aspect);
    platformPerspective(40.0f, aspect, 0.5f, 100.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    platformLookAt(0, 3.6f, dist, 0, 2.6f, 0, 0, 1, 0);

    gameLighting = LightingNode();
    gameApplyLights();
    player.pos = v3(0, 0, 0);
    player.yaw = avatar.yaw;
    player.walkPhase = player.walkAmount = player.airAmount = player.forcefield = 0;
    player.active = true;
    characterRender();
    player.active = false;

    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, screenW, screenH);
}

#endif // _AVATAR_H_
