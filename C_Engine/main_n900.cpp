/*
    OpenBLOX for the Nokia N900 (Maemo 5): OpenGL ES 1.1 through EGL on X11.

    Usage: openblox <place.rbxl>
    The client content folder (textures, sky, fonts/character.rbxm) is found
    through $OB_CONTENT, then ./content.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OB_GLES 1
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

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <place.rbxl>\n", argv[0]);
        return 1;
    }

    Node *dataModel = loadPlace(argv[1], true);
    if (!dataModel) return 1;
    obDumpIfAsked(dataModel);

    if (!platformInit()) {
        platformShutdown();
        return 1;
    }

    // The character model comes with the client content.
    contentInit();
    Node *characterModel = nullptr;
    if (contentDir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/fonts/character.rbxm", contentDir);
        characterModel = loadPlace(path, false);
    }

    // The N900 can't afford the PC's draw distance.
    batchWorld.drawDistance = getenv("OB_DRAWDIST") ? atof(getenv("OB_DRAWDIST")) : 350.0f;

    gameInit(dataModel, characterModel);
    charSimIfAsked(dataModel);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glShadeModel(GL_SMOOTH);
    glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_FASTEST);

    // OB_PROFILE=1: wait for the GPU each frame and report where the time goes.
    // OB_VSYNC=0: don't wait for the display's refresh.
    bool profile = getenv("OB_PROFILE") != nullptr;
    if (getenv("OB_VSYNC")) eglSwapInterval(plat.eglDpy, atoi(getenv("OB_VSYNC")));
    double updateTime = 0, renderTime = 0, swapTime = 0;

    double last = platformTime(), fpsTimer = last;
    int frames = 0;
    while (!plat.quit) {
        platformPollEvents();
        double now = platformTime();
        float dt = (float)(now - last);
        last = now;
        if (dt > 0.1f) dt = 0.1f;

        float moveX = (plat.keyD ? 1.0f : 0.0f) - (plat.keyA ? 1.0f : 0.0f);
        float moveZ = (plat.keyS ? 1.0f : 0.0f) - (plat.keyW ? 1.0f : 0.0f);
        float yaw = ((plat.keyRight ? 1.0f : 0.0f) - (plat.keyLeft ? 1.0f : 0.0f)) * 120.0f * dt + plat.dragYaw;
        float pitch = ((plat.keyUp ? 1.0f : 0.0f) - (plat.keyDown ? 1.0f : 0.0f)) * 90.0f * dt + plat.dragPitch;
        float zoom = ((plat.keyO ? 1.0f : 0.0f) - (plat.keyI ? 1.0f : 0.0f)) * 30.0f * dt;
        plat.dragYaw = plat.dragPitch = 0;
        double t0 = platformTime();
        gameUpdate(dataModel, moveX, moveZ, plat.keySpace, yaw, pitch, zoom, dt);
        double t1 = platformTime();

        glViewport(0, 0, plat.width, plat.height);
        glClearColor(0.5f, 0.6f, 0.8f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        platformPerspective(70.0f, (float)plat.width / plat.height, 0.5f, 1024.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        platformLookAt(player.camEye.x, player.camEye.y, player.camEye.z,
                       player.camTarget.x, player.camTarget.y, player.camTarget.z, 0, 1, 0);
        gameRender();
        if (profile) glFinish();
        double t2 = platformTime();
        platformSwap();
        double t3 = platformTime();
        updateTime += t1 - t0; renderTime += t2 - t1; swapTime += t3 - t2;

        frames++;
        if (now - fpsTimer >= 5.0) {
            print_message("%.1f fps, %d chunks, %d triangles, %d bodies awake", frames / (now - fpsTimer),
                batchWorld.lastChunksDrawn, batchWorld.lastTriangles, physicsAwakeCount());
            if (profile)
                print_message(" | update %.1f ms, render %.1f ms, swap %.1f ms",
                    updateTime * 1000 / frames, renderTime * 1000 / frames, swapTime * 1000 / frames);
            print_message("\n");
            updateTime = renderTime = swapTime = 0;
            frames = 0;
            fpsTimer = now;
        }
    }

    platformShutdown();
    return 0;
}
