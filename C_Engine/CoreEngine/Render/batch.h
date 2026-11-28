/*
    OpenBLOX batched world renderer

    Parts that never move are baked once into 64-stud chunks of vertex arrays
    (position, normal, colour), split into opaque and transparent lists. Each
    frame a chunk is drawn only if its bounding box is inside the view frustum
    and within the draw distance. Parts moved by the physics and the character
    are drawn individually with drawPartAt().

    Only vertex arrays and fixed-function lighting are used, which maps
    directly onto OpenGL ES 1.1 for the N900.
*/

#ifndef _BATCH_H_
#define _BATCH_H_

#include <math.h>
#include <float.h>
#include <vector>
#include <unordered_map>
#include <algorithm>

#define BATCH_CHUNK 64.0f

struct BatchChunk {
    std::vector<BVtx> opaque, transparent;
    float lo[3], hi[3];
    float cx, cz;           // chunk centre for back-to-front ordering of transparent chunks
};

struct BatchWorld {
    std::vector<BatchChunk> chunks;
    float drawDistance = 1000.0f;
    int lastChunksDrawn = 0;
    int lastTriangles = 0;
};

static BatchWorld batchWorld;
static std::vector<BVtx> batchScratch;

static void batchAddTree(Node *n, std::unordered_map<long long, int> &index) {
    Part *p = dynamic_cast<Part*>(n);
    if (p && !p->simulated && p->transparency < 1.0f) {
        int cx = (int)floorf(p->cf.X / BATCH_CHUNK), cz = (int)floorf(p->cf.Z / BATCH_CHUNK);
        long long key = ((long long)cx << 32) ^ (unsigned int)cz;
        std::unordered_map<long long, int>::iterator it = index.find(key);
        int ci;
        if (it == index.end()) {
            ci = (int)batchWorld.chunks.size();
            index[key] = ci;
            batchWorld.chunks.push_back(BatchChunk());
            BatchChunk &c = batchWorld.chunks.back();
            c.lo[0] = c.lo[1] = c.lo[2] = FLT_MAX;
            c.hi[0] = c.hi[1] = c.hi[2] = -FLT_MAX;
            c.cx = (cx + 0.5f) * BATCH_CHUNK;
            c.cz = (cz + 0.5f) * BATCH_CHUNK;
        } else {
            ci = it->second;
        }
        BatchChunk &c = batchWorld.chunks[ci];
        PartVisual vis = partVisual(p);
        unsigned char rgba[4];
        brickColorRGBA(p->color, p->transparency, rgba);
        std::vector<BVtx> &dst = (rgba[3] < 255) ? c.transparent : c.opaque;
        size_t first = dst.size();
        emitShape(dst, vis.kind, vis.size, vis.offset, xformFromCFrame(p->cf), rgba);
        for (size_t i = first; i < dst.size(); i++) {
            for (int k = 0; k < 3; k++) {
                if (dst[i].p[k] < c.lo[k]) c.lo[k] = dst[i].p[k];
                if (dst[i].p[k] > c.hi[k]) c.hi[k] = dst[i].p[k];
            }
        }
    }
    for (size_t i = 0; i < n->children.size(); i++) batchAddTree(n->children[i], index);
}

// Bake every part that is not simulated.
static void batchBuild(Node *dataModel) {
    batchWorld.chunks.clear();
    std::unordered_map<long long, int> index;
    if (dataModel) batchAddTree(dataModel, index);
    size_t verts = 0;
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        batchWorld.chunks[i].opaque.shrink_to_fit();
        batchWorld.chunks[i].transparent.shrink_to_fit();
        verts += batchWorld.chunks[i].opaque.size() + batchWorld.chunks[i].transparent.size();
    }
    print_message("Renderer: %d chunks, %d triangles, %.1f MB of vertices.\n",
        (int)batchWorld.chunks.size(), (int)(verts / 3), verts * sizeof(BVtx) / (1024.0 * 1024.0));
}

// ---------------------------------------------------------------------------
// Culling

struct Frustum {
    float pl[6][4];
};

// Planes from the current projection * modelview (call after the camera is set).
static Frustum frustumFromGL() {
    float p[16], m[16], c[16];
    glGetFloatv(GL_PROJECTION_MATRIX, p);
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            c[i * 4 + j] = m[i * 4 + 0] * p[0 * 4 + j] + m[i * 4 + 1] * p[1 * 4 + j] +
                           m[i * 4 + 2] * p[2 * 4 + j] + m[i * 4 + 3] * p[3 * 4 + j];
    // Row r of the combined matrix is (c[r], c[4+r], c[8+r], c[12+r]).
    Frustum f;
    for (int k = 0; k < 6; k++) {
        int r = k / 2;
        float s = (k & 1) ? -1.0f : 1.0f;
        for (int j = 0; j < 4; j++) f.pl[k][j] = c[j * 4 + 3] + s * c[j * 4 + r];
        float l = sqrtf(f.pl[k][0] * f.pl[k][0] + f.pl[k][1] * f.pl[k][1] + f.pl[k][2] * f.pl[k][2]);
        for (int j = 0; j < 4; j++) f.pl[k][j] /= l;
    }
    return f;
}

static bool frustumBox(const Frustum &f, const float lo[3], const float hi[3]) {
    for (int k = 0; k < 6; k++) {
        // The box corner furthest along the plane normal
        float x = f.pl[k][0] >= 0 ? hi[0] : lo[0];
        float y = f.pl[k][1] >= 0 ? hi[1] : lo[1];
        float z = f.pl[k][2] >= 0 ? hi[2] : lo[2];
        if (f.pl[k][0] * x + f.pl[k][1] * y + f.pl[k][2] * z + f.pl[k][3] < 0) return false;
    }
    return true;
}

static float boxDistance(const float lo[3], const float hi[3], const float eye[3]) {
    float d2 = 0;
    for (int k = 0; k < 3; k++) {
        float v = eye[k] < lo[k] ? lo[k] - eye[k] : (eye[k] > hi[k] ? eye[k] - hi[k] : 0);
        d2 += v * v;
    }
    return sqrtf(d2);
}

// ---------------------------------------------------------------------------
// Drawing

static void batchBeginState() {
    glEnable(GL_LIGHTING);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    GLfloat spec[] = {0.5f, 0.5f, 0.5f, 1.0f};
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 0.9f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
}

static void batchEndState() {
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisable(GL_COLOR_MATERIAL);
}

static void batchDrawArray(const std::vector<BVtx> &v) {
    if (v.empty()) return;
    glVertexPointer(3, GL_FLOAT, sizeof(BVtx), v[0].p);
    glNormalPointer(GL_FLOAT, sizeof(BVtx), v[0].n);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BVtx), v[0].c);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)v.size());
    batchWorld.lastTriangles += (int)v.size() / 3;
}

// Draw the static world. eye is the camera position (for distance culling).
static void batchDrawWorld(const float eye[3]) {
    Frustum f = frustumFromGL();
    static std::vector<std::pair<float, int> > transparentOrder;
    transparentOrder.clear();
    batchWorld.lastChunksDrawn = 0;
    batchWorld.lastTriangles = 0;

    batchBeginState();
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        BatchChunk &c = batchWorld.chunks[i];
        float dist = boxDistance(c.lo, c.hi, eye);
        if (dist > batchWorld.drawDistance || !frustumBox(f, c.lo, c.hi)) continue;
        batchWorld.lastChunksDrawn++;
        batchDrawArray(c.opaque);
        if (!c.transparent.empty()) {
            float dx = c.cx - eye[0], dz = c.cz - eye[2];
            transparentOrder.push_back(std::make_pair(-(dx * dx + dz * dz), (int)i));
        }
    }

    // Transparent chunks far to near, without writing depth.
    std::sort(transparentOrder.begin(), transparentOrder.end());
    glDepthMask(GL_FALSE);
    for (size_t i = 0; i < transparentOrder.size(); i++)
        batchDrawArray(batchWorld.chunks[transparentOrder[i].second].transparent);
    glDepthMask(GL_TRUE);
    batchEndState();
}

// Draw one shape at an arbitrary frame.
static void drawShapeAt(VisualKind kind, const float size[3], const float offset[3], const Xform &x,
                        const unsigned char rgba[4]) {
    if (rgba[3] == 0) return;
    batchScratch.clear();
    emitShape(batchScratch, kind, size, offset, x, rgba);
    batchBeginState();
    if (rgba[3] < 255) glDepthMask(GL_FALSE);
    batchDrawArray(batchScratch);
    glDepthMask(GL_TRUE);
    batchEndState();
}

// Draw one part at an arbitrary frame (the character's limbs).
static void drawPartAt(Part *p, const Xform &x) {
    PartVisual vis = partVisual(p);
    unsigned char rgba[4];
    brickColorRGBA(p->color, p->transparency, rgba);
    drawShapeAt(vis.kind, vis.size, vis.offset, x, rgba);
}

// Draw many parts at their current CFrames in one call (parts moved by the physics).
static void drawPartsBatched(const std::vector<Part*> &parts) {
    static std::vector<BVtx> opaque, transparent;
    opaque.clear();
    transparent.clear();
    for (size_t i = 0; i < parts.size(); i++) {
        Part *p = parts[i];
        unsigned char rgba[4];
        brickColorRGBA(p->color, p->transparency, rgba);
        if (rgba[3] == 0) continue;
        PartVisual vis = partVisual(p);
        emitShape(rgba[3] < 255 ? transparent : opaque, vis.kind, vis.size, vis.offset, xformFromCFrame(p->cf), rgba);
    }
    batchBeginState();
    batchDrawArray(opaque);
    glDepthMask(GL_FALSE);
    batchDrawArray(transparent);
    glDepthMask(GL_TRUE);
    batchEndState();
}

#endif // _BATCH_H_
