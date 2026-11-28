/*
    OpenBLOX N900 platform: X11 window, EGL + OpenGL ES 1.1, input, time.

    Runs on the N900 (Maemo 5, PowerVR SGX530, 800x480) and, for testing, on a
    PC with Mesa (build with makefile_n900_host). The window is fullscreen on
    the phone; set OB_WINDOWED=1 to get a normal window.

    Controls
    - keyboard: W A S D walk, Space jump, arrow keys turn and tilt the camera,
      I / O zoom, Ctrl+Q quit
    - touchscreen: drag to turn and tilt the camera
*/

#ifndef _N900_PLATFORM_H_
#define _N900_PLATFORM_H_

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <math.h>

#include "glload.h"

void print_message(const char *text, ...) {
    va_list ap;
    va_start(ap, text);
    vprintf(text, ap);
    va_end(ap);
    fflush(stdout);
}

struct Platform {
    Display *dpy = nullptr;
    Window win = 0;
    Atom wmDelete;
    EGLDisplay eglDpy = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    int width = 800, height = 480;
    bool quit = false;

    // Input state
    bool keyW = false, keyA = false, keyS = false, keyD = false, keySpace = false;
    bool keyLeft = false, keyRight = false, keyUp = false, keyDown = false, keyI = false, keyO = false;
    bool dragging = false;
    int lastX = 0, lastY = 0;
    float dragYaw = 0, dragPitch = 0;      // accumulated since the last frame, degrees
};

static Platform plat;

static double platformTime() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

static bool platformInit() {
    // Mesa guesses the platform of a native display, and on a PC running Wayland
    // it guesses wrong. It reads this when the library loads. (The N900 only has X11.)
    setenv("EGL_PLATFORM", "x11", 1);     // this program always uses an X11 window
    if (!glLoad()) return false;

    plat.dpy = XOpenDisplay(nullptr);
    if (!plat.dpy) {
        fprintf(stderr, "X11: can't open the display (is DISPLAY set? On the phone: DISPLAY=:0)\n");
        return false;
    }
    int screen = DefaultScreen(plat.dpy);
    bool windowed = getenv("OB_WINDOWED") != nullptr;
    int sw = DisplayWidth(plat.dpy, screen), sh = DisplayHeight(plat.dpy, screen);
    if (!windowed && sw <= 800) { plat.width = sw; plat.height = sh; }   // the phone: whole screen

    plat.eglDpy = eglGetDisplay((EGLNativeDisplayType)plat.dpy);
    EGLint major, minor;
    if (plat.eglDpy == EGL_NO_DISPLAY || !eglInitialize(plat.eglDpy, &major, &minor)) {
        fprintf(stderr, "EGL: initialisation failed (0x%x)\n", eglGetError());
        return false;
    }
    // At least 16-bit colour and depth (what the N900's display and SGX use).
    // Prefer a config that matches the screen's default visual; otherwise
    // create the window with the visual the config asks for.
#ifdef OB_HOST_DESKTOP_GL
    eglBindAPI(EGL_OPENGL_API);
    const EGLint renderable = EGL_OPENGL_BIT;
#else
    const EGLint renderable = EGL_OPENGL_ES_BIT;
#endif
    const EGLint attrs[] = {
        EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5, EGL_DEPTH_SIZE, 16,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, renderable, EGL_NONE
    };
    EGLConfig configs[64];
    EGLint count = 0;
    if (!eglChooseConfig(plat.eglDpy, attrs, configs, 64, &count) || count < 1) {
        fprintf(stderr, "EGL: no suitable config (0x%x)\n", eglGetError());
        return false;
    }
    VisualID defaultVisual = XVisualIDFromVisual(DefaultVisual(plat.dpy, screen));
    EGLConfig config = configs[0];
    EGLint visualId = 0;
    eglGetConfigAttrib(plat.eglDpy, config, EGL_NATIVE_VISUAL_ID, &visualId);
    for (int i = 0; i < count; i++) {
        EGLint v = 0;
        eglGetConfigAttrib(plat.eglDpy, configs[i], EGL_NATIVE_VISUAL_ID, &v);
        if ((VisualID)v == defaultVisual) { config = configs[i]; visualId = v; break; }
    }

    XVisualInfo tmpl;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.visualid = visualId ? (VisualID)visualId : defaultVisual;
    int nvis = 0;
    XVisualInfo *vi = XGetVisualInfo(plat.dpy, VisualIDMask, &tmpl, &nvis);
    Visual *visual = vi ? vi->visual : DefaultVisual(plat.dpy, screen);
    int depth = vi ? vi->depth : DefaultDepth(plat.dpy, screen);

    XSetWindowAttributes swa;
    memset(&swa, 0, sizeof(swa));
    swa.colormap = XCreateColormap(plat.dpy, RootWindow(plat.dpy, screen), visual, AllocNone);
    swa.border_pixel = 0;
    swa.event_mask = KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | StructureNotifyMask | FocusChangeMask;
    plat.win = XCreateWindow(plat.dpy, RootWindow(plat.dpy, screen), 0, 0, plat.width, plat.height, 0,
                             depth, InputOutput, visual, CWColormap | CWBorderPixel | CWEventMask, &swa);
    if (vi) XFree(vi);
    XStoreName(plat.dpy, plat.win, "OpenBLOX");
    plat.wmDelete = XInternAtom(plat.dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(plat.dpy, plat.win, &plat.wmDelete, 1);
    if (!windowed) {
        // _NET_WM_STATE_FULLSCREEN: Hildon's window manager honours it before mapping.
        Atom state = XInternAtom(plat.dpy, "_NET_WM_STATE", False);
        Atom full = XInternAtom(plat.dpy, "_NET_WM_STATE_FULLSCREEN", False);
        XChangeProperty(plat.dpy, plat.win, state, XA_ATOM, 32, PropModeReplace, (unsigned char *)&full, 1);
    }
    XMapWindow(plat.dpy, plat.win);
    XFlush(plat.dpy);

    plat.surface = eglCreateWindowSurface(plat.eglDpy, config, (EGLNativeWindowType)plat.win, nullptr);
    if (plat.surface == EGL_NO_SURFACE) {
        fprintf(stderr, "EGL: can't create the window surface (0x%x)\n", eglGetError());
        return false;
    }
    plat.context = eglCreateContext(plat.eglDpy, config, EGL_NO_CONTEXT, nullptr);
    if (plat.context == EGL_NO_CONTEXT) {
        fprintf(stderr, "EGL: can't create an OpenGL ES 1.1 context (0x%x)\n", eglGetError());
        return false;
    }
    if (!eglMakeCurrent(plat.eglDpy, plat.surface, plat.surface, plat.context)) {
        fprintf(stderr, "EGL: can't make the context current (0x%x)\n", eglGetError());
        return false;
    }
    eglSwapInterval(plat.eglDpy, 1);
    print_message("EGL %d.%d, %s / %s, visual 0x%x\n", major, minor, glGetString(GL_VENDOR),
                  glGetString(GL_RENDERER), (unsigned)tmpl.visualid);
    return true;
}

static void platformShutdown() {
    if (plat.eglDpy != EGL_NO_DISPLAY) {
        eglMakeCurrent(plat.eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (plat.context != EGL_NO_CONTEXT) eglDestroyContext(plat.eglDpy, plat.context);
        if (plat.surface != EGL_NO_SURFACE) eglDestroySurface(plat.eglDpy, plat.surface);
        eglTerminate(plat.eglDpy);
    }
    if (plat.dpy) {
        if (plat.win) XDestroyWindow(plat.dpy, plat.win);
        XCloseDisplay(plat.dpy);
    }
}

static void platformKey(KeySym k, bool down, unsigned int state) {
    switch (k) {
        case XK_w: case XK_W: plat.keyW = down; break;
        case XK_a: case XK_A: plat.keyA = down; break;
        case XK_s: case XK_S: plat.keyS = down; break;
        case XK_d: case XK_D: plat.keyD = down; break;
        case XK_space:        plat.keySpace = down; break;
        case XK_Left:         plat.keyLeft = down; break;
        case XK_Right:        plat.keyRight = down; break;
        case XK_Up:           plat.keyUp = down; break;
        case XK_Down:         plat.keyDown = down; break;
        case XK_i: case XK_I: plat.keyI = down; break;
        case XK_o: case XK_O: plat.keyO = down; break;
        case XK_q: case XK_Q: if (down && (state & ControlMask)) plat.quit = true; break;
        case XK_Escape:       if (down) plat.quit = true; break;
    }
}

static void platformPollEvents() {
    while (XPending(plat.dpy)) {
        XEvent e;
        XNextEvent(plat.dpy, &e);
        switch (e.type) {
            case KeyPress:
            case KeyRelease: {
                // Ignore the release half of auto-repeat (a release immediately followed by a press).
                if (e.type == KeyRelease && XEventsQueued(plat.dpy, QueuedAfterReading)) {
                    XEvent next;
                    XPeekEvent(plat.dpy, &next);
                    if (next.type == KeyPress && next.xkey.time == e.xkey.time && next.xkey.keycode == e.xkey.keycode) {
                        XNextEvent(plat.dpy, &next);
                        break;
                    }
                }
                KeySym k = XLookupKeysym(&e.xkey, 0);
                platformKey(k, e.type == KeyPress, e.xkey.state);
                break;
            }
            case ButtonPress:
                if (e.xbutton.button == Button1 || e.xbutton.button == Button3) {
                    plat.dragging = true;
                    plat.lastX = e.xbutton.x;
                    plat.lastY = e.xbutton.y;
                }
                break;
            case ButtonRelease:
                plat.dragging = false;
                break;
            case MotionNotify:
                if (plat.dragging) {
                    plat.dragYaw += (e.xmotion.x - plat.lastX) * 0.4f;
                    plat.dragPitch += (e.xmotion.y - plat.lastY) * 0.4f;
                    plat.lastX = e.xmotion.x;
                    plat.lastY = e.xmotion.y;
                }
                break;
            case ConfigureNotify:
                plat.width = e.xconfigure.width;
                plat.height = e.xconfigure.height;
                break;
            case ClientMessage:
                if ((Atom)e.xclient.data.l[0] == plat.wmDelete) plat.quit = true;
                break;
        }
    }
}

// gluPerspective / gluLookAt replacements (OpenGL ES has no GLU)
static void platformPerspective(float fovyDeg, float aspect, float zNear, float zFar) {
    float h = tanf(fovyDeg * (float)M_PI / 360.0f) * zNear;
    glFrustumf(-h * aspect, h * aspect, -h, h, zNear, zFar);
}

static void platformLookAt(float ex, float ey, float ez, float cx, float cy, float cz, float ux, float uy, float uz) {
    float f[3] = {cx - ex, cy - ey, cz - ez};
    float fl = sqrtf(f[0]*f[0] + f[1]*f[1] + f[2]*f[2]);
    for (int i = 0; i < 3; i++) f[i] /= fl;
    float s[3] = {f[1]*uz - f[2]*uy, f[2]*ux - f[0]*uz, f[0]*uy - f[1]*ux};
    float sl = sqrtf(s[0]*s[0] + s[1]*s[1] + s[2]*s[2]);
    for (int i = 0; i < 3; i++) s[i] /= sl;
    float u[3] = {s[1]*f[2] - s[2]*f[1], s[2]*f[0] - s[0]*f[2], s[0]*f[1] - s[1]*f[0]};
    GLfloat m[16] = {
        s[0], u[0], -f[0], 0,
        s[1], u[1], -f[1], 0,
        s[2], u[2], -f[2], 0,
        0,    0,    0,     1,
    };
    glMultMatrixf(m);
    glTranslatef(-ex, -ey, -ez);
}

static void platformSwap() {
    eglSwapBuffers(plat.eglDpy, plat.surface);
}

#endif // _N900_PLATFORM_H_
