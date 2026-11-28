/*
    OpenBLOX part shapes

    Builds triangle geometry for every part shape (block, wedge, corner wedge,
    ball, cylinder) and for the mesh objects that change how a part looks
    (SpecialMesh Head/Sphere/Cylinder/Wedge/Brick, CylinderMesh, BlockMesh).
    Geometry goes into plain vertex arrays so the same data works with desktop
    OpenGL now and OpenGL ES on the N900 later.

    Orientation follows Roblox: a part's front is -Z. A wedge's slope faces the
    front and up; a cylinder's axis is X (CylinderMesh and heads use Y).
*/

#ifndef _SHAPES_H_
#define _SHAPES_H_

#include <math.h>
#include <vector>
#include "../Render/textures.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// What is actually drawn for a part
enum VisualKind { VIS_BOX, VIS_WEDGE, VIS_CORNERWEDGE, VIS_SPHERE, VIS_CYLINDER_X, VIS_CYLINDER_Y, VIS_TRUSS, VIS_NONE };

struct BVtx {
    float p[3];
    float n[3];
    float uv[2];
    unsigned char c[4];
};

// Rotation (columns = local axes in world space) and translation
struct Xform {
    float ax[3][3];   // ax[i] = world direction of local axis i
    float pos[3];
};

static inline Xform xformFromCFrame(const CFrame &cf) {
    Xform x;
    x.ax[0][0] = cf.R00; x.ax[0][1] = cf.R10; x.ax[0][2] = cf.R20;
    x.ax[1][0] = cf.R01; x.ax[1][1] = cf.R11; x.ax[1][2] = cf.R21;
    x.ax[2][0] = cf.R02; x.ax[2][1] = cf.R12; x.ax[2][2] = cf.R22;
    x.pos[0] = cf.X; x.pos[1] = cf.Y; x.pos[2] = cf.Z;
    return x;
}

static inline Xform xformIdentity() {
    Xform x = {{{1,0,0},{0,1,0},{0,0,1}}, {0,0,0}};
    return x;
}

// How a part looks: shape, size and offset after any mesh child is applied.
struct PartVisual {
    VisualKind kind;
    float size[3];
    float offset[3];   // in the part's local space
    bool hasMesh;      // parts with a mesh are drawn without surface textures, as in Roblox
};

static PartVisual partVisual(Part *p) {
    PartVisual v;
    v.size[0] = fabsf(p->scale.x); v.size[1] = fabsf(p->scale.y); v.size[2] = fabsf(p->scale.z);
    v.offset[0] = v.offset[1] = v.offset[2] = 0;
    v.hasMesh = false;
    switch (p->shape) {
        case SHAPE_BALL:        v.kind = VIS_SPHERE; break;
        case SHAPE_CYLINDER:    v.kind = VIS_CYLINDER_X; break;
        case SHAPE_WEDGE:       v.kind = VIS_WEDGE; break;
        case SHAPE_CORNERWEDGE: v.kind = VIS_CORNERWEDGE; break;
        default:                v.kind = p->truss ? VIS_TRUSS : VIS_BOX; break;
    }

    for (size_t i = 0; i < p->children.size(); i++) {
        Mesh *m = dynamic_cast<Mesh*>(p->children[i]);
        if (!m) continue;
        v.hasMesh = true;
        switch (m->meshType) {
            case MESH_HEAD:       v.kind = VIS_CYLINDER_Y; break;
            case MESH_WEDGE:      v.kind = VIS_WEDGE; break;
            case MESH_SPHERE:     v.kind = VIS_SPHERE; break;
            case MESH_CYLINDER:   v.kind = VIS_CYLINDER_X; break;
            case MESH_CYLINDER_Y: v.kind = VIS_CYLINDER_Y; break;
            case MESH_FILE:       return v;   // needs the mesh file: draw the part's own shape for now
            default:              v.kind = VIS_BOX; break;   // Brick, Torso, BlockMesh
        }
        v.size[0] *= fabsf(m->meshScale.x);
        v.size[1] *= fabsf(m->meshScale.y);
        v.size[2] *= fabsf(m->meshScale.z);
        v.offset[0] = m->offset.x; v.offset[1] = m->offset.y; v.offset[2] = m->offset.z;
        if (m->meshType == MESH_HEAD) {
            // The classic head is a rounded cylinder about 1.25 x 1.25 x 1.25 of a 2x1x1 part.
            v.size[0] = v.size[2] = fminf(v.size[0], v.size[2]) * 1.25f;
            v.size[1] *= 1.25f;
        }
        break;
    }
    return v;
}

// ---------------------------------------------------------------------------
// Triangle output
//
// Faces go into one bucket per surface material (smooth, studs, inlet, ...)
// so each bucket can be drawn with its surface texture. Texture coordinates
// are in tiles of 2x2 studs, measured from the part's corner.

typedef std::vector<BVtx> *ShapeBuckets[MAT_COUNT];

enum UvMode { UV_NONE, UV_FACE, UV_SLOPE };

struct ShapeOut {
    std::vector<BVtx> *bucket[MAT_COUNT];
    int faceMat[6];         // material per FaceId
    std::vector<BVtx> *cur;
    Xform x;
    float off[3];
    float h[3];             // half size, for texture coordinates
    unsigned char c[4];
    int uvFace;             // FaceId for UV_FACE
    UvMode uvMode;
    int skip;               // FaceId bits of box faces not to emit (hidden by a neighbour)
    bool shown(int f) const { return !(skip & (1 << f)); }

    void face(int f, UvMode mode = UV_FACE) {
        cur = bucket[(f >= 0) ? faceMat[f] : MAT_SMOOTH];
        if (!cur) cur = bucket[MAT_SMOOTH];
        uvFace = f;
        uvMode = (f >= 0) ? mode : UV_NONE;
    }
    void uvAt(float lx, float ly, float lz, float *u, float *v) {
        float p[3] = {lx, ly, lz};
        if (uvMode == UV_SLOPE) {
            *u = (lx + h[0]) * 0.5f;
            *v = sqrtf((ly + h[1]) * (ly + h[1]) + (lz + h[2]) * (lz + h[2])) * 0.5f;
        } else if (uvMode == UV_FACE) {
            int k = uvFace % 3, i = (k + 1) % 3, j = (k + 2) % 3;
            *u = (p[i] + h[i]) * 0.5f;
            *v = (p[j] + h[j]) * 0.5f;
        } else {
            *u = *v = 0;
        }
    }
    void vert(float lx, float ly, float lz, float nx, float ny, float nz) {
        BVtx v;
        uvAt(lx, ly, lz, &v.uv[0], &v.uv[1]);
        lx += off[0]; ly += off[1]; lz += off[2];
        for (int k = 0; k < 3; k++) {
            v.p[k] = x.pos[k] + x.ax[0][k] * lx + x.ax[1][k] * ly + x.ax[2][k] * lz;
            v.n[k] = x.ax[0][k] * nx + x.ax[1][k] * ny + x.ax[2][k] * nz;
        }
        v.c[0] = c[0]; v.c[1] = c[1]; v.c[2] = c[2]; v.c[3] = c[3];
        cur->push_back(v);
    }
    // Flat triangle, normal from the winding (counter-clockwise = front)
    void tri(const float *a, const float *b, const float *cc) {
        float e1[3] = {b[0]-a[0], b[1]-a[1], b[2]-a[2]};
        float e2[3] = {cc[0]-a[0], cc[1]-a[1], cc[2]-a[2]};
        float n[3] = {e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0]};
        float l = sqrtf(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if (l < 1e-9f) return;
        n[0] /= l; n[1] /= l; n[2] /= l;
        vert(a[0],a[1],a[2], n[0],n[1],n[2]);
        vert(b[0],b[1],b[2], n[0],n[1],n[2]);
        vert(cc[0],cc[1],cc[2], n[0],n[1],n[2]);
    }
    void quad(const float *a, const float *b, const float *cc, const float *d) {
        tri(a, b, cc);
        tri(a, cc, d);
    }
};

static void emitBox(ShapeOut &o, float hx, float hy, float hz) {
    float v[8][3];
    for (int i = 0; i < 8; i++) {
        v[i][0] = (i & 1) ? hx : -hx;
        v[i][1] = (i & 2) ? hy : -hy;
        v[i][2] = (i & 4) ? hz : -hz;
    }
    if (o.shown(FACE_RIGHT))  { o.face(FACE_RIGHT);  o.quad(v[1], v[3], v[7], v[5]); }
    if (o.shown(FACE_LEFT))   { o.face(FACE_LEFT);   o.quad(v[0], v[4], v[6], v[2]); }
    if (o.shown(FACE_TOP))    { o.face(FACE_TOP);    o.quad(v[2], v[6], v[7], v[3]); }
    if (o.shown(FACE_BOTTOM)) { o.face(FACE_BOTTOM); o.quad(v[0], v[1], v[5], v[4]); }
    if (o.shown(FACE_BACK))   { o.face(FACE_BACK);   o.quad(v[4], v[5], v[7], v[6]); }
    if (o.shown(FACE_FRONT))  { o.face(FACE_FRONT);  o.quad(v[0], v[2], v[3], v[1]); }
}

static void emitWedge(ShapeOut &o, float hx, float hy, float hz) {
    // Bottom, back (+Z) and the slope from the top-back edge to the bottom-front
    // edge. The slope shows the part's Top surface.
    float a[3] = {-hx,-hy,-hz}, b[3] = {hx,-hy,-hz};       // bottom front
    float c[3] = {-hx,-hy, hz}, d[3] = {hx,-hy, hz};       // bottom back
    float e[3] = {-hx, hy, hz}, f[3] = {hx, hy, hz};       // top back
    o.face(FACE_BOTTOM);         o.quad(a, b, d, c);
    o.face(FACE_BACK);           o.quad(c, d, f, e);
    o.face(FACE_TOP, UV_SLOPE);  o.quad(a, e, f, b);
    o.face(FACE_RIGHT);          o.tri(b, f, d);
    o.face(FACE_LEFT);           o.tri(a, c, e);
}

static void emitCornerWedge(ShapeOut &o, float hx, float hy, float hz) {
    // Square base, apex above the +X/-Z corner.
    float top[3] = {hx, hy, -hz};
    float b0[3] = {-hx,-hy,-hz}, b1[3] = {hx,-hy,-hz}, b2[3] = {hx,-hy, hz}, b3[3] = {-hx,-hy, hz};
    o.face(FACE_BOTTOM); o.quad(b0, b1, b2, b3);
    o.face(FACE_RIGHT);  o.tri(b1, top, b2);
    o.face(FACE_FRONT);  o.tri(b0, top, b1);
    o.face(FACE_TOP);    o.tri(b2, top, b3);     // slope toward +Z
    o.face(FACE_TOP);    o.tri(b3, top, b0);     // slope toward -X
}

static void emitSphere(ShapeOut &o, float rx, float ry, float rz, int rings, int segs) {
    o.face(-1);
    for (int i = 0; i < rings; i++) {
        float t0 = (float)M_PI * i / rings, t1 = (float)M_PI * (i + 1) / rings;
        for (int j = 0; j < segs; j++) {
            float p0 = 2 * (float)M_PI * j / segs, p1 = 2 * (float)M_PI * (j + 1) / segs;
            float n[4][3] = {
                {sinf(t0)*cosf(p0), cosf(t0), sinf(t0)*sinf(p0)},
                {sinf(t1)*cosf(p0), cosf(t1), sinf(t1)*sinf(p0)},
                {sinf(t1)*cosf(p1), cosf(t1), sinf(t1)*sinf(p1)},
                {sinf(t0)*cosf(p1), cosf(t0), sinf(t0)*sinf(p1)},
            };
            int idx[2][3] = {{0, 2, 1}, {0, 3, 2}};
            for (int t = 0; t < 2; t++) {
                if (i == 0 && t == 1) continue;           // degenerate at the poles
                if (i == rings - 1 && t == 0) continue;
                for (int k = 0; k < 3; k++) {
                    const float *nn = n[idx[t][k]];
                    o.vert(nn[0]*rx, nn[1]*ry, nn[2]*rz, nn[0], nn[1], nn[2]);
                }
            }
        }
    }
}

// Cylinder along local axis `axis` (0 = X, 1 = Y), length 2*h, radius r.
static void emitCylinder(ShapeOut &o, int axis, float h, float r, int segs) {
    o.face(-1);
    // Build along Y, then swap into X when needed.
    for (int j = 0; j < segs; j++) {
        float a0 = 2 * (float)M_PI * j / segs, a1 = 2 * (float)M_PI * (j + 1) / segs;
        float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
        float q[6][6] = {   // x y z nx ny nz (Y-axis cylinder)
            {r*c0, -h, r*s0, c0, 0, s0}, {r*c1,  h, r*s1, c1, 0, s1}, {r*c1, -h, r*s1, c1, 0, s1},
            {r*c0, -h, r*s0, c0, 0, s0}, {r*c0,  h, r*s0, c0, 0, s0}, {r*c1,  h, r*s1, c1, 0, s1},
        };
        float caps[6][6] = {
            {0,  h, 0, 0, 1, 0}, {r*c1,  h, r*s1, 0, 1, 0}, {r*c0,  h, r*s0, 0, 1, 0},
            {0, -h, 0, 0,-1, 0}, {r*c0, -h, r*s0, 0,-1, 0}, {r*c1, -h, r*s1, 0,-1, 0},
        };
        for (int pass = 0; pass < 2; pass++) {
            float (*src)[6] = pass ? caps : q;
            for (int k = 0; k < 6; k++) {
                float *v = src[k];
                if (axis == 0) // Y -> X: (x, y, z) -> (y, -x, z) keeps the winding
                    o.vert(v[1], -v[0], v[2], v[4], -v[3], v[5]);
                else
                    o.vert(v[0], v[1], v[2], v[3], v[4], v[5]);
            }
        }
    }
}

// A flat strip from a to b, `width` wide, in the plane with normal n; visible
// from both sides (the far side of a truss shows through the near one).
static void emitStrip(ShapeOut &o, const float *a, const float *b, int n, float width) {
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float nv[3] = {0, 0, 0};
    nv[n] = 1;
    float s[3] = {nv[1] * d[2] - nv[2] * d[1], nv[2] * d[0] - nv[0] * d[2], nv[0] * d[1] - nv[1] * d[0]};
    float l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (l < 1e-6f) return;
    float q[4][3];
    for (int k = 0; k < 3; k++) {
        float w = s[k] / l * width * 0.5f;
        q[0][k] = a[k] - w; q[1][k] = b[k] - w; q[2][k] = b[k] + w; q[3][k] = a[k] + w;
    }
    o.quad(q[0], q[1], q[2], q[3]);
    o.quad(q[3], q[2], q[1], q[0]);
}

// TrussPart: four corner posts along the longest axis, with a rung and a
// diagonal on each side every 2 studs.
static void emitTruss(ShapeOut &o, float hx, float hy, float hz) {
    float h[3] = {hx, hy, hz};
    int a = (hy >= hx && hy >= hz) ? 1 : (hx >= hz ? 0 : 2);
    int u = (a + 1) % 3, w = (a + 2) % 3;
    const float post = 0.2f;        // half thickness
    o.face(-1);
    for (int i = 0; i < 4; i++) {
        float c[3];
        c[a] = 0;
        c[u] = ((i & 1) ? 1.0f : -1.0f) * (h[u] - post);
        c[w] = ((i & 2) ? 1.0f : -1.0f) * (h[w] - post);
        float e[3];
        e[a] = h[a]; e[u] = post; e[w] = post;
        float saved[3] = {o.off[0], o.off[1], o.off[2]};
        for (int k = 0; k < 3; k++) o.off[k] += c[k];
        emitBox(o, e[0], e[1], e[2]);
        o.face(-1);
        for (int k = 0; k < 3; k++) o.off[k] = saved[k];
    }
    int segments = (int)(h[a] + 0.5f);          // length / 2
    if (segments < 1) segments = 1;
    if (segments > 256) segments = 256;
    float step = 2 * h[a] / segments;
    for (int side = 0; side < 4; side++) {
        int n = (side < 2) ? w : u, t = (side < 2) ? u : w;     // face normal, across
        float at = ((side & 1) ? 1.0f : -1.0f) * (h[n] - 0.02f);
        for (int s = 0; s <= segments; s++) {
            float y = -h[a] + step * s;
            if (s == 0) y += post;
            if (s == segments) y -= post;
            float p0[3], p1[3];
            p0[n] = p1[n] = at; p0[a] = p1[a] = y; p0[t] = -h[t] + post; p1[t] = h[t] - post;
            emitStrip(o, p0, p1, n, post * 2);
            if (s == segments) break;
            p0[a] = -h[a] + step * s; p1[a] = p0[a] + step;
            emitStrip(o, p0, p1, n, post * 1.5f);
        }
    }
}

// Append the triangles of a part shape (size = full size), transformed by x.
// surface: the part's six surface types (FaceId order), or null for all smooth.
// Faces go to buckets[material]; a null bucket falls back to buckets[MAT_SMOOTH].
static void emitShape(ShapeBuckets buckets, VisualKind kind, const float size[3], const float offset[3],
                      const Xform &x, const unsigned char rgba[4], const unsigned char *surface, int skipMask = 0) {
    ShapeOut o;
    o.skip = skipMask;
    for (int m = 0; m < MAT_COUNT; m++) o.bucket[m] = buckets[m];
    for (int f = 0; f < 6; f++) o.faceMat[f] = surface ? surfaceMaterial(surface[f]) : MAT_SMOOTH;
    o.x = x;
    o.off[0] = offset[0]; o.off[1] = offset[1]; o.off[2] = offset[2];
    o.c[0] = rgba[0]; o.c[1] = rgba[1]; o.c[2] = rgba[2]; o.c[3] = rgba[3];
    float hx = size[0] * 0.5f, hy = size[1] * 0.5f, hz = size[2] * 0.5f;
    o.h[0] = hx; o.h[1] = hy; o.h[2] = hz;
    switch (kind) {
        case VIS_BOX:         emitBox(o, hx, hy, hz); break;
        case VIS_WEDGE:       emitWedge(o, hx, hy, hz); break;
        case VIS_CORNERWEDGE: emitCornerWedge(o, hx, hy, hz); break;
        case VIS_SPHERE:      emitSphere(o, hx, hy, hz, 8, 12); break;
        case VIS_CYLINDER_X:  emitCylinder(o, 0, hx, fminf(hy, hz), 16); break;
        case VIS_CYLINDER_Y:  emitCylinder(o, 1, hy, fminf(hx, hz), 16); break;
        case VIS_TRUSS:       emitTruss(o, hx, hy, hz); break;
        case VIS_NONE:        break;
    }
}

// Same, into a single list (no surface textures).
static void emitShapeFlat(std::vector<BVtx> &out, VisualKind kind, const float size[3], const float offset[3],
                          const Xform &x, const unsigned char rgba[4]) {
    ShapeBuckets b = {&out, nullptr, nullptr, nullptr, nullptr, nullptr};
    emitShape(b, kind, size, offset, x, rgba, nullptr);
}

// A decal: the whole image on one face of the part's box (FaceId), lifted a
// little off the surface. Images are upright on side faces; on the front face
// the image's right edge is at -X, as seen from in front of the part.
static void emitDecal(std::vector<BVtx> &out, int face, const float size[3], const float offset[3],
                      const Xform &x, const unsigned char rgba[4]) {
    float h[3] = {size[0] * 0.5f, size[1] * 0.5f, size[2] * 0.5f};
    int k = face % 3;
    float sign = face < 3 ? 1.0f : -1.0f;
    float n[3] = {0, 0, 0};
    n[k] = sign;
    float up[3] = {0, 1, 0};
    if (k == 1) { up[1] = 0; up[2] = -sign; }        // top: image up is -Z; bottom: +Z
    float right[3] = {up[1]*n[2]-up[2]*n[1], up[2]*n[0]-up[0]*n[2], up[0]*n[1]-up[1]*n[0]};
    // Half extents along right and up
    float hr = fabsf(right[0]) * h[0] + fabsf(right[1]) * h[1] + fabsf(right[2]) * h[2];
    float hu = fabsf(up[0]) * h[0] + fabsf(up[1]) * h[1] + fabsf(up[2]) * h[2];
    float c[3] = {n[0] * (h[0] + 0.02f), n[1] * (h[1] + 0.02f), n[2] * (h[2] + 0.02f)};
    float corner[4][5];   // x y z u v
    const float su[4] = {-1, 1, 1, -1}, sv[4] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; i++) {
        for (int a = 0; a < 3; a++) corner[i][a] = c[a] + right[a] * hr * su[i] + up[a] * hu * sv[i];
        corner[i][3] = (su[i] + 1) * 0.5f;
        corner[i][4] = (1 - sv[i]) * 0.5f;
    }
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int t = 0; t < 6; t++) {
        const float *q = corner[order[t]];
        float lx = q[0] + offset[0], ly = q[1] + offset[1], lz = q[2] + offset[2];
        BVtx v;
        for (int a = 0; a < 3; a++) {
            v.p[a] = x.pos[a] + x.ax[0][a] * lx + x.ax[1][a] * ly + x.ax[2][a] * lz;
            v.n[a] = x.ax[0][a] * n[0] + x.ax[1][a] * n[1] + x.ax[2][a] * n[2];
        }
        v.uv[0] = q[3]; v.uv[1] = q[4];
        v.c[0] = rgba[0]; v.c[1] = rgba[1]; v.c[2] = rgba[2]; v.c[3] = rgba[3];
        out.push_back(v);
    }
}

// BrickColor number -> RGBA (uses the engine's colour table)
static void brickColorRGBA(int brickColor, float transparency, unsigned char out[4]) {
    int hex = colorGrab(brickColor, 0);
    out[0] = (unsigned char)getHex_value(hex, 0);
    out[1] = (unsigned char)getHex_value(hex, 1);
    out[2] = (unsigned char)getHex_value(hex, 2);
    float a = 1.0f - transparency;
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    out[3] = (unsigned char)(a * 255.0f + 0.5f);
}

#endif // _SHAPES_H_
