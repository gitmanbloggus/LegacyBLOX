/*
    OpenGL ES 1.1 and EGL loaded at runtime

    The N900's PowerVR libraries (libEGL, libGLES_CM) are on the phone but not
    in the SDK sysroot, so nothing links against them: they are opened with
    dlopen() and every function used is looked up by name. The same code runs
    on a PC against Mesa's libEGL.so.1 / libGLESv1_CM.so.1, which is how the
    renderer is tested without a phone.

    After this header, glFoo(...) calls go through the loaded pointers.
*/

#ifndef _GLLOAD_H_
#define _GLLOAD_H_

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <GLES/gl.h>
#include <EGL/egl.h>

// name, return type, arguments
#define OB_GL_FUNCS(X) \
    X(glBindBuffer, void, (GLenum, GLuint)) \
    X(glBufferData, void, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(glBufferSubData, void, (GLenum, GLintptr, GLsizeiptr, const void *)) \
    X(glDeleteBuffers, void, (GLsizei, const GLuint *)) \
    X(glDepthRangef, void, (GLfloat, GLfloat)) \
    X(glGenBuffers, void, (GLsizei, GLuint *)) \
    X(glPixelStorei, void, (GLenum, GLint)) \
    X(glReadPixels, void, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
    X(glOrthof, void, (GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glScalef, void, (GLfloat, GLfloat, GLfloat)) \
    X(glActiveTexture, void, (GLenum)) \
    X(glBindTexture, void, (GLenum, GLuint)) \
    X(glBlendFunc, void, (GLenum, GLenum)) \
    X(glClear, void, (GLbitfield)) \
    X(glClearColor, void, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glClearDepthf, void, (GLfloat)) \
    X(glColorPointer, void, (GLint, GLenum, GLsizei, const void *)) \
    X(glCullFace, void, (GLenum)) \
    X(glDepthFunc, void, (GLenum)) \
    X(glDepthMask, void, (GLboolean)) \
    X(glDisable, void, (GLenum)) \
    X(glDisableClientState, void, (GLenum)) \
    X(glDrawArrays, void, (GLenum, GLint, GLsizei)) \
    X(glEnable, void, (GLenum)) \
    X(glEnableClientState, void, (GLenum)) \
    X(glFinish, void, (void)) \
    X(glFrustumf, void, (GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glGenTextures, void, (GLsizei, GLuint *)) \
    X(glGetError, GLenum, (void)) \
    X(glGetFloatv, void, (GLenum, GLfloat *)) \
    X(glGetString, const GLubyte *, (GLenum)) \
    X(glHint, void, (GLenum, GLenum)) \
    X(glLightModelfv, void, (GLenum, const GLfloat *)) \
    X(glLightfv, void, (GLenum, GLenum, const GLfloat *)) \
    X(glLoadIdentity, void, (void)) \
    X(glMaterialf, void, (GLenum, GLenum, GLfloat)) \
    X(glMaterialfv, void, (GLenum, GLenum, const GLfloat *)) \
    X(glMatrixMode, void, (GLenum)) \
    X(glMultMatrixf, void, (const GLfloat *)) \
    X(glNormalPointer, void, (GLenum, GLsizei, const void *)) \
    X(glPolygonOffset, void, (GLfloat, GLfloat)) \
    X(glPopMatrix, void, (void)) \
    X(glPushMatrix, void, (void)) \
    X(glScissor, void, (GLint, GLint, GLsizei, GLsizei)) \
    X(glRotatef, void, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glShadeModel, void, (GLenum)) \
    X(glTexCoordPointer, void, (GLint, GLenum, GLsizei, const void *)) \
    X(glTexEnvi, void, (GLenum, GLenum, GLint)) \
    X(glTexImage2D, void, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(glTexParameteri, void, (GLenum, GLenum, GLint)) \
    X(glTranslatef, void, (GLfloat, GLfloat, GLfloat)) \
    X(glVertexPointer, void, (GLint, GLenum, GLsizei, const void *)) \
    X(glViewport, void, (GLint, GLint, GLsizei, GLsizei))

#define OB_EGL_FUNCS(X) \
    X(eglChooseConfig, EGLBoolean, (EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *)) \
    X(eglCreateContext, EGLContext, (EGLDisplay, EGLConfig, EGLContext, const EGLint *)) \
    X(eglCreateWindowSurface, EGLSurface, (EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint *)) \
    X(eglDestroyContext, EGLBoolean, (EGLDisplay, EGLContext)) \
    X(eglGetConfigAttrib, EGLBoolean, (EGLDisplay, EGLConfig, EGLint, EGLint *)) \
    X(eglDestroySurface, EGLBoolean, (EGLDisplay, EGLSurface)) \
    X(eglGetDisplay, EGLDisplay, (EGLNativeDisplayType)) \
    X(eglGetError, EGLint, (void)) \
    X(eglGetProcAddress, void *, (const char *)) \
    X(eglBindAPI, EGLBoolean, (EGLenum)) \
    X(eglInitialize, EGLBoolean, (EGLDisplay, EGLint *, EGLint *)) \
    X(eglMakeCurrent, EGLBoolean, (EGLDisplay, EGLSurface, EGLSurface, EGLContext)) \
    X(eglSwapBuffers, EGLBoolean, (EGLDisplay, EGLSurface)) \
    X(eglSwapInterval, EGLBoolean, (EGLDisplay, EGLint)) \
    X(eglTerminate, EGLBoolean, (EGLDisplay))

#define OB_DECLARE_PTR(name, ret, args) static ret (*p_##name) args;
OB_GL_FUNCS(OB_DECLARE_PTR)
OB_EGL_FUNCS(OB_DECLARE_PTR)
#undef OB_DECLARE_PTR

static void *obOpenFirst(const char *const *names) {
    for (int i = 0; names[i]; i++) {
        void *h = dlopen(names[i], RTLD_NOW | RTLD_GLOBAL);
        if (h) {
            printf("GL: loaded %s\n", names[i]);
            return h;
        }
    }
    return nullptr;
}

#ifdef OB_HOST_DESKTOP_GL
// Host testing only: some PC Mesa builds have no OpenGL ES 1.1, so the same
// calls go to desktop OpenGL instead (a superset of ES 1.1 apart from these two).
static void (*p_glFrustumd)(double, double, double, double, double, double);
static void (*p_glClearDepthd)(double);
static void (*p_glDepthRanged)(double, double);
static void (*p_glOrthod)(double, double, double, double, double, double);
static void hostOrthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) { p_glOrthod(l, r, b, t, n, f); }
static void hostDepthRangef(GLfloat n, GLfloat f) { p_glDepthRanged(n, f); }
static void hostFrustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) { p_glFrustumd(l, r, b, t, n, f); }
static void hostClearDepthf(GLfloat d) { p_glClearDepthd(d); }
#endif

// Returns false (and says what is missing) if the libraries or a function can't be found.
static bool glLoad() {
    // N900 (PowerVR SGX) names first, then Mesa's
    static const char *const eglNames[] = {"libEGL.so", "libEGL.so.1", nullptr};
#ifdef OB_HOST_DESKTOP_GL
    static const char *const glesNames[] = {"libGL.so.1", "libGL.so", nullptr};
#else
    static const char *const glesNames[] = {"libGLES_CM.so", "libGLES_CM.so.1", "libGLESv1_CM.so.1", "libGLESv1_CM.so", nullptr};
#endif
    void *egl = obOpenFirst(eglNames);
    void *gles = obOpenFirst(glesNames);
    if (!egl || !gles) {
        fprintf(stderr, "GL: can't open %s (%s)\n", egl ? "OpenGL ES 1.1" : "EGL", dlerror());
        return false;
    }
    bool ok = true;
#ifdef OB_HOST_DESKTOP_GL
    p_glFrustumd = (decltype(p_glFrustumd))dlsym(gles, "glFrustum");
    p_glClearDepthd = (decltype(p_glClearDepthd))dlsym(gles, "glClearDepth");
    p_glDepthRanged = (decltype(p_glDepthRanged))dlsym(gles, "glDepthRange");
    p_glOrthod = (decltype(p_glOrthod))dlsym(gles, "glOrtho");
#define OB_HOST_SKIP(name) (!strcmp(#name, "glFrustumf") || !strcmp(#name, "glClearDepthf") || !strcmp(#name, "glDepthRangef") || !strcmp(#name, "glOrthof"))
#else
#define OB_HOST_SKIP(name) false
#endif
#define OB_LOAD(lib, name) \
    p_##name = OB_HOST_SKIP(name) ? nullptr : (decltype(p_##name))dlsym(lib, #name); \
    if (!p_##name && !OB_HOST_SKIP(name) && p_eglGetProcAddress && lib == gles) \
        p_##name = (decltype(p_##name))p_eglGetProcAddress(#name); \
    if (!p_##name && !OB_HOST_SKIP(name)) { fprintf(stderr, "GL: missing %s\n", #name); ok = false; }
#define OB_LOAD_GL(name, ret, args) OB_LOAD(gles, name)
#define OB_LOAD_EGL(name, ret, args) OB_LOAD(egl, name)
    OB_EGL_FUNCS(OB_LOAD_EGL)
    OB_GL_FUNCS(OB_LOAD_GL)
#undef OB_LOAD_GL
#undef OB_LOAD_EGL
#undef OB_LOAD
#ifdef OB_HOST_DESKTOP_GL
    p_glFrustumf = hostFrustumf;
    p_glClearDepthf = hostClearDepthf;
    p_glDepthRangef = hostDepthRangef;
    p_glOrthof = hostOrthof;
#endif
    return ok;
}

// From here on, calls use the loaded pointers.
#define glActiveTexture p_glActiveTexture
#define glBindBuffer p_glBindBuffer
#define glBufferData p_glBufferData
#define glBufferSubData p_glBufferSubData
#define glDeleteBuffers p_glDeleteBuffers
#define glDepthRangef p_glDepthRangef
#define glGenBuffers p_glGenBuffers
#define glPixelStorei p_glPixelStorei
#define glReadPixels p_glReadPixels
#define glOrthof p_glOrthof
#define glScalef p_glScalef
#define glBindTexture p_glBindTexture
#define glBlendFunc p_glBlendFunc
#define glClear p_glClear
#define glClearColor p_glClearColor
#define glClearDepthf p_glClearDepthf
#define glColorPointer p_glColorPointer
#define glCullFace p_glCullFace
#define glDepthFunc p_glDepthFunc
#define glDepthMask p_glDepthMask
#define glDisable p_glDisable
#define glDisableClientState p_glDisableClientState
#define glDrawArrays p_glDrawArrays
#define glEnable p_glEnable
#define glEnableClientState p_glEnableClientState
#define glFinish p_glFinish
#define glFrustumf p_glFrustumf
#define glGenTextures p_glGenTextures
#define glGetError p_glGetError
#define glGetFloatv p_glGetFloatv
#define glGetString p_glGetString
#define glHint p_glHint
#define glLightModelfv p_glLightModelfv
#define glLightfv p_glLightfv
#define glLoadIdentity p_glLoadIdentity
#define glMaterialf p_glMaterialf
#define glMaterialfv p_glMaterialfv
#define glMatrixMode p_glMatrixMode
#define glMultMatrixf p_glMultMatrixf
#define glNormalPointer p_glNormalPointer
#define glPolygonOffset p_glPolygonOffset
#define glPopMatrix p_glPopMatrix
#define glPushMatrix p_glPushMatrix
#define glRotatef p_glRotatef
#define glShadeModel p_glShadeModel
#define glTexCoordPointer p_glTexCoordPointer
#define glTexEnvi p_glTexEnvi
#define glTexImage2D p_glTexImage2D
#define glTexParameteri p_glTexParameteri
#define glTranslatef p_glTranslatef
#define glVertexPointer p_glVertexPointer
#define glScissor p_glScissor
#define glViewport p_glViewport
#define eglChooseConfig p_eglChooseConfig
#define eglCreateContext p_eglCreateContext
#define eglCreateWindowSurface p_eglCreateWindowSurface
#define eglDestroyContext p_eglDestroyContext
#define eglGetConfigAttrib p_eglGetConfigAttrib
#define eglDestroySurface p_eglDestroySurface
#define eglGetDisplay p_eglGetDisplay
#define eglGetError p_eglGetError
#define eglGetProcAddress p_eglGetProcAddress
#define eglBindAPI p_eglBindAPI
#define eglInitialize p_eglInitialize
#define eglMakeCurrent p_eglMakeCurrent
#define eglSwapBuffers p_eglSwapBuffers
#define eglSwapInterval p_eglSwapInterval
#define eglTerminate p_eglTerminate

#endif // _GLLOAD_H_
