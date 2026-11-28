/*
    OpenBLOX N900 platform: X11 window, EGL + OpenGL ES 1.1, input, time.

    Runs on the N900 (Maemo 5, PowerVR SGX530, 800x480) and, for testing, on a
    PC with Mesa (build with makefile_n900_host). The window is fullscreen on
    the phone; set OB_WINDOWED=1 to get a normal window.

    Input is passed on as it arrives through platformOnKey() / platformOnPointer(),
    which the program implements. Ctrl+Q always quits.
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
    bool pointerDown = false;
};

// Implemented by the program (main_n900.cpp): input events as they arrive.
static void platformOnKey(KeySym key, bool down, unsigned int modifiers);
static void platformOnText(char c);     // a typed character
static void platformOnFocusLost();      // forget held keys
enum { POINTER_DOWN, POINTER_MOVE, POINTER_UP };
static void platformOnPointer(int what, float x, float y);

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
    // Hildon's window manager only gives keyboard focus to windows that say
    // they take input; without this the N900's keyboard never reaches us.
    XWMHints hints;
    memset(&hints, 0, sizeof(hints));
    hints.flags = InputHint | StateHint;
    hints.input = True;
    hints.initial_state = NormalState;
    XSetWMHints(plat.dpy, plat.win, &hints);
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


static void platformPollEvents() {
    static bool inputLog = getenv("OB_INPUTLOG") != nullptr;   // OB_INPUTLOG=1: print every input event
    while (XPending(plat.dpy)) {
        XEvent e;
        XNextEvent(plat.dpy, &e);
        if (inputLog) {
            if (e.type == KeyPress || e.type == KeyRelease) {
                KeySym k0 = XLookupKeysym(&e.xkey, 0), k1 = XLookupKeysym(&e.xkey, 1);
                const char *n0 = XKeysymToString(k0), *n1 = XKeysymToString(k1);
                printf("INPUT %s keycode=%u state=0x%x keysym0=%s keysym1=%s time=%lu\n",
                       e.type == KeyPress ? "KeyPress" : "KeyRelease", e.xkey.keycode, e.xkey.state,
                       n0 ? n0 : "-", n1 ? n1 : "-", (unsigned long)e.xkey.time);
            } else if (e.type == ButtonPress || e.type == ButtonRelease) {
                printf("INPUT %s button=%u x=%d y=%d time=%lu\n", e.type == ButtonPress ? "ButtonPress" : "ButtonRelease",
                       e.xbutton.button, e.xbutton.x, e.xbutton.y, (unsigned long)e.xbutton.time);
            } else if (e.type == MotionNotify) {
                printf("INPUT Motion x=%d y=%d state=0x%x\n", e.xmotion.x, e.xmotion.y, e.xmotion.state);
            } else if (e.type == FocusIn || e.type == FocusOut) {
                printf("INPUT %s\n", e.type == FocusIn ? "FocusIn" : "FocusOut");
            }
            fflush(stdout);
        }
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
                if (e.type == KeyPress && (k == XK_q || k == XK_Q) && (e.xkey.state & ControlMask)) plat.quit = true;
                platformOnKey(k, e.type == KeyPress, e.xkey.state);
                if (e.type == KeyPress) {
                    char text[8];
                    KeySym sym;
                    int n = XLookupString(&e.xkey, text, sizeof(text), &sym, nullptr);
                    for (int i = 0; i < n; i++) platformOnText(text[i]);
                }
                break;
            }
            case ButtonPress:
                // Button1: touchscreen / left mouse; Button3: right mouse (camera on a PC)
                if (e.xbutton.button == Button1 || e.xbutton.button == Button3) {
                    plat.pointerDown = true;
                    platformOnPointer(POINTER_DOWN, (float)e.xbutton.x, (float)e.xbutton.y);
                }
                break;
            case ButtonRelease:
                if (plat.pointerDown && (e.xbutton.button == Button1 || e.xbutton.button == Button3)) {
                    plat.pointerDown = false;
                    platformOnPointer(POINTER_UP, (float)e.xbutton.x, (float)e.xbutton.y);
                }
                break;
            case MotionNotify:
                platformOnPointer(POINTER_MOVE, (float)e.xmotion.x, (float)e.xmotion.y);
                break;
            case MapNotify:
                // Ask for the keyboard once the window is on screen.
                XSetInputFocus(plat.dpy, plat.win, RevertToParent, CurrentTime);
                break;
            case FocusOut:
                platformOnFocusLost();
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
