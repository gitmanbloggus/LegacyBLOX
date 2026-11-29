/*
    OpenBLOX for the Nokia N900 (Maemo 5): OpenGL ES 1.1 through EGL on X11.

    Usage: legacyblox [place.rbxl | folder ...]
    With a place file it starts straight in that place; otherwise it shows the
    place picker for the given folders, $OB_PLACES, the current folder,
    ~/MyDocs/legacyblox and ~/MyDocs.
    The client content folder (textures, sky, fonts) is found through
    $OB_CONTENT, then ./content.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OB_GLES 1
#define OB_SCRIPTS 1
#include "Platform/N900/n900_platform.h"

// Globals the shared engine code expects
float camera_x = 0, camera_y = 0, camera_z = 0;
float maxPartDist = 256;
#include "CoreEngine/mathHelper.h"
#include "CoreEngine/Node/nodes.h"
#include "CoreEngine/color.h"
#include "rbxl.h"
#include "CoreEngine/Game/game.h"
#include "CoreEngine/Debug/dumpTree.h"
#include "CoreEngine/Debug/charSim.h"
#include "CoreEngine/App/app.h"
#include "Platform/N900/audio_pulse.h"

// The legacy immediate-mode renderer and level menu are not used on the N900.
void render_cf(CFrame, vec3, int, float, int) {}
void levelLoaderMenu(Node **, Node **, int, char **) {}

static Node *loadPlace(const char *path, bool place) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        print_message("Can't open %s\n", path);
        return nullptr;
    }
    print_message("Loading %s\n", path);
    Node *n = place ? parseRBXL(f) : parseRBXM(f);
    fclose(f);
    return n;
}

// X11 keys -> app keys
static void platformOnKey(KeySym k, bool down, unsigned int modifiers) {
    (void)modifiers;
    AppKey key = KEY_NONE;
    switch (k) {
        case XK_w: case XK_W: key = KEY_W; break;
        case XK_a: case XK_A: key = KEY_A; break;
        case XK_s: case XK_S: key = KEY_S; break;
        case XK_d: case XK_D: key = KEY_D; break;
        case XK_space:        key = KEY_JUMP; break;
        case XK_Left:         key = KEY_LEFT; break;
        case XK_Right:        key = KEY_RIGHT; break;
        case XK_Up:           key = KEY_UP; break;
        case XK_Down:         key = KEY_DOWN; break;
        case XK_i: case XK_I: key = KEY_ZOOM_IN; break;
        case XK_o: case XK_O: key = KEY_ZOOM_OUT; break;
        case XK_Return: case XK_KP_Enter: key = KEY_ENTER; break;
        case XK_BackSpace: case XK_Escape: key = KEY_BACK; break;
        case XK_Tab:          key = KEY_LIST; break;
    }
    appKey(key, down);
}

static void platformOnText(char c) { appChar(c); }
static void platformOnWheel(int steps) { appZoom(steps * 3.0f); }
static void platformOnFocusLost() { appFocusLost(); }

static void platformOnPointer(int what, float x, float y) {
    if (what == POINTER_DOWN) appPointerDown(x, y);
    else if (what == POINTER_MOVE) appPointerMove(x, y);
    else appPointerUp(x, y);
}

static bool isDirectory(const char *path) {
    DIR *d = opendir(path);
    if (!d) return false;
    closedir(d);
    return true;
}

int main(int argc, char **argv) {
    // Debug tools that work on one place file without the UI
    if (argc >= 2 && (getenv("OB_DUMP") || getenv("OB_CHARSIM")) && !isDirectory(argv[1])) {
        Node *dataModel = loadPlace(argv[1], true);
        if (!dataModel) return 1;
        obDumpIfAsked(dataModel);
        if (!platformInit()) { platformShutdown(); return 1; }
        contentInit();
        Node *characterModel = nullptr;
        if (contentDir[0]) {
            char path[1200];
            snprintf(path, sizeof(path), "%s/fonts/character.rbxm", contentDir);
            characterModel = loadPlace(path, false);
        }
        gameInit(dataModel, characterModel);
        charSimIfAsked(dataModel);
        platformShutdown();
        return 0;
    }

    if (!platformInit()) {
        platformShutdown();
        return 1;
    }

    // Folders to look for places in
    std::vector<std::string> dirs;
    std::string startPlace;
    for (int i = 1; i < argc; i++) {
        if (isDirectory(argv[i])) dirs.push_back(argv[i]);
        else startPlace = argv[i];
    }
    if (getenv("OB_PLACES")) dirs.push_back(getenv("OB_PLACES"));
    dirs.push_back(".");
    if (const char *home = getenv("HOME")) {
        dirs.push_back(std::string(home) + "/MyDocs/legacyblox");
        dirs.push_back(std::string(home) + "/MyDocs");
    }

    // The character model and font come with the client content.
    contentInit();
    Node *characterModel = nullptr;
    if (contentDir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/fonts/character.rbxm", contentDir);
        characterModel = loadPlace(path, false);
    }
    appInit(dirs, characterModel);
    {
        // The phone itself is too small for the editor; a PC window is not
        FILE *m = fopen("/proc/meminfo", "r");
        long kb = 0;
        if (m) { if (fscanf(m, "MemTotal: %ld", &kb) != 1) kb = 0; fclose(m); }
        app.memoryMB = (int)(kb / 1024);
        app.cores = (int)sysconf(_SC_NPROCESSORS_CONF);
        app.screenInches = getenv("OB_INCHES") ? atof(getenv("OB_INCHES")) : plat.width > 800 ? 10.1f : 3.5f;
        uiSetScreen(app.screenInches);
    }
    audioStart();

    if (!startPlace.empty()) {
        PlaceEntry p;
        p.path = startPlace;
        p.name = startPlace.substr(startPlace.find_last_of('/') + 1);
        p.name = p.name.substr(0, p.name.rfind('.'));
        p.size = 0;
        app.places.insert(app.places.begin(), p);
        appStartLoading(0);
    }

    if (const char *server = getenv("OB_JOIN")) appJoin(server);     // join a server straight away

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glShadeModel(GL_SMOOTH);
    glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_FASTEST);
    if (getenv("OB_VSYNC")) eglSwapInterval(plat.eglDpy, atoi(getenv("OB_VSYNC")));

    // OB_PROFILE=1: report frame rate and where the time goes every 5 seconds.
    bool profile = getenv("OB_PROFILE") != nullptr;
    double last = platformTime(), reportAt = last + 5;
    double frameTime = 0;
    int frames = 0;
    double quitAt = getenv("OB_QUITAFTER") ? platformTime() + atof(getenv("OB_QUITAFTER")) : 0;   // debug: clean exit (profiling)
    while (!plat.quit && !app.quit) {
        if (quitAt && platformTime() >= quitAt) break;
        platformPollEvents();
        double now = platformTime();
        float dt = (float)(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        appFrame(dt, plat.width, plat.height);
        if (profile) glFinish();
        frameTime += platformTime() - now;
        platformSwap();

        frames++;
        if (profile && now >= reportAt) {
            print_message("%.1f fps, frame %.1f ms (physics %.1f), %d chunks, %d triangles, %d bodies awake\n", frames / 5.0,
                frameTime * 1000 / frames, physicsSeconds * 1000 / frames, batchWorld.lastChunksDrawn,
                batchWorld.lastTriangles, physicsAwakeCount());
            physicsSeconds = 0;
            frames = 0;
            frameTime = 0;
            reportAt = now + 5;
        }
    }

    audioShutdown();
    if (app.dataModel) gameUnload(app.dataModel);
    platformShutdown();
    return 0;
}
