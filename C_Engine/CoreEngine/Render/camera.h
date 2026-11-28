/*
    gluPerspective / gluLookAt replacements (OpenGL ES has no GLU).
    Shared by the platform layers; uses the platform's GL functions.
*/

#ifndef _CAMERA_H_
#define _CAMERA_H_

#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

#endif // _CAMERA_H_
