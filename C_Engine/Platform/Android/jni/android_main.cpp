/*
    OpenBLOX for Android 1.6+ (API 4): the native half.

    Android 1.6 has no NativeActivity, so a small Java activity
    (org.legacyblox.LegacyBlox) owns the window: its GLSurfaceView creates the
    OpenGL ES 1.1 context and calls these JNI functions on its GL thread.
    Touches and keys are queued onto the same thread, so the engine is only
    ever used from one thread.

    Places live on the SD card, in <base> or <base>/places, with <base> =
    /sdcard/legacyblox. The client content (textures, sky, fonts, sounds) is the
    app's own if it was built with it (Content.java), else <base>/content.
    Settings go to the app's private files folder.
*/

#include <jni.h>
#include <android/log.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#define OB_GLES 1
#define OB_SCRIPTS 1

void print_message(const char *text, ...) {
    va_list ap;
    va_start(ap, text);
    __android_log_vprint(ANDROID_LOG_INFO, "LegacyBLOX", text, ap);
    va_end(ap);
}

static double platformTime() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

#include "CoreEngine/Render/camera.h"

// Globals the shared engine code expects
float camera_x = 0, camera_y = 0, camera_z = 0;
float maxPartDist = 256;
#include "CoreEngine/mathHelper.h"
#include "CoreEngine/Node/nodes.h"
#include "CoreEngine/color.h"
#include "rbxl.h"
#include "CoreEngine/Game/game.h"
#include "CoreEngine/App/app.h"

// The legacy immediate-mode renderer and level menu are not used here.
void render_cf(CFrame, vec3, int, float, int) {}
void levelLoaderMenu(Node **, Node **, int, char **) {}

static bool started = false;
static int screenW = 480, screenH = 320;
static double lastTime = 0;

static void glState() {
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glShadeModel(GL_SMOOTH);
    glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_FASTEST);
}

static std::string jstr(JNIEnv *env, jstring s) {
    const char *c = env->GetStringUTFChars(s, nullptr);
    std::string r(c);
    env->ReleaseStringUTFChars(s, c);
    return r;
}

// Android key codes (android.view.KeyEvent) -> app keys
static AppKey mapKey(int code) {
    switch (code) {
        case 51: return KEY_W;          // KEYCODE_W
        case 29: return KEY_A;          // KEYCODE_A
        case 47: return KEY_S;          // KEYCODE_S
        case 32: return KEY_D;          // KEYCODE_D
        case 62: return KEY_JUMP;       // KEYCODE_SPACE
        case 21: return KEY_LEFT;       // KEYCODE_DPAD_LEFT
        case 22: return KEY_RIGHT;      // KEYCODE_DPAD_RIGHT
        case 19: return KEY_UP;         // KEYCODE_DPAD_UP
        case 20: return KEY_DOWN;       // KEYCODE_DPAD_DOWN
        case 37: return KEY_ZOOM_IN;    // KEYCODE_I
        case 43: return KEY_ZOOM_OUT;   // KEYCODE_O
        case 23: case 66: return KEY_ENTER;     // DPAD_CENTER, ENTER
        case 4: case 67: case 82: return KEY_BACK;  // BACK, DEL, MENU
    }
    return KEY_NONE;
}

extern "C" {

// First surface: set everything up. Later surfaces (after the app was paused,
// which loses the GL context on Android 1.6): upload textures and the world again.
JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeSurfaceCreated(JNIEnv *env, jclass, jstring base, jstring files,
                                                                              jstring content) {
    if (started) {
        print_message("GL context recreated: uploading textures and the world again\n");
        gameReloadGL();
        appReloadGL();
        fontLoadDefault(ui.font, contentDir);
        glState();
        return;
    }
    std::string baseDir = jstr(env, base), filesDir = jstr(env, files);
    setenv("HOME", filesDir.c_str(), 1);
    if (!getenv("OB_CONTENT")) setenv("OB_CONTENT", jstr(env, content).c_str(), 1);
    print_message("LegacyBLOX: %s / %s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER));

    gameInitContent();
    Node *characterModel = nullptr;
    if (contentDir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/fonts/character.rbxm", contentDir);
        if (FILE *f = fopen(path, "rb")) {
            characterModel = parseRBXM(f);
            fclose(f);
        }
    }
    std::vector<std::string> dirs;
    dirs.push_back(baseDir);
    dirs.push_back(baseDir + "/places");
    appInit(dirs, characterModel);
    glState();
    lastTime = platformTime();
    started = true;
}

JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeResize(JNIEnv *, jclass, jint w, jint h) {
    screenW = w;
    screenH = h;
}

// One frame. Returns true when the app wants to close.
JNIEXPORT jboolean JNICALL Java_org_legacyblox_LegacyBlox_nativeFrame(JNIEnv *, jclass) {
    double now = platformTime();
    float dt = (float)(now - lastTime);
    lastTime = now;
    if (dt > 0.1f) dt = 0.1f;
    appFrame(dt, screenW, screenH);
    static double reportAt = 0;
    static int frames = 0;
    frames++;
    if (now >= reportAt) {
        if (reportAt > 0)
            print_message("%.1f fps, %d chunks, %d triangles, screen %dx%d\n", frames / 5.0,
                          batchWorld.lastChunksDrawn, batchWorld.lastTriangles, screenW, screenH);
        frames = 0;
        reportAt = now + 5;
    }
    return app.quit ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeKey(JNIEnv *, jclass, jint code, jboolean down) {
    appKey(mapKey(code), down == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeChar(JNIEnv *, jclass, jint c) {
    if (c > 0 && c < 128) appChar((char)c);
}

JNIEXPORT jboolean JNICALL Java_org_legacyblox_LegacyBlox_nativeWantsKeyboard(JNIEnv *, jclass) {
    return appWantsKeyboard() ? JNI_TRUE : JNI_FALSE;
}

// The sound thread: fill a block; false when it is silence.
JNIEXPORT jboolean JNICALL Java_org_legacyblox_Sound_nativeMix(JNIEnv *env, jclass, jshortArray block) {
    static int16_t mix[2048];
    jsize n = env->GetArrayLength(block);
    if (n > 2048) n = 2048;
    bool any = audioMix(mix, n);
    env->SetShortArrayRegion(block, 0, n, (const jshort *)mix);
    return any ? JNI_TRUE : JNI_FALSE;
}

// The screen's size, memory and cores, for the editor's requirements.
JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeDevice(JNIEnv *, jclass, jfloat inches) {
    app.screenInches = inches;
    uiSetScreen(inches);
    app.cores = (int)sysconf(_SC_NPROCESSORS_CONF);
    if (FILE *f = fopen("/proc/meminfo", "r")) {
        long kb = 0;
        if (fscanf(f, "MemTotal: %ld", &kb) == 1) app.memoryMB = (int)(kb / 1024);
        fclose(f);
    }
    print_message("Device: %.1f inch screen, %d cores, %d MB\n", app.screenInches, app.cores, app.memoryMB);
}

// A finger (pointer id) went down (0), up (1) or moved (2), as MotionEvent.ACTION_*.
JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativeTouch(JNIEnv *, jclass, jint id, jint action, jfloat x, jfloat y) {
    appTouch(id, action == 0 ? TOUCH_DOWN : action == 2 ? TOUCH_MOVE : TOUCH_UP, x, y);
}

JNIEXPORT void JNICALL Java_org_legacyblox_LegacyBlox_nativePause(JNIEnv *, jclass) {
    appFocusLost();
}

} // extern "C"
