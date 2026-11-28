/*
    OpenBLOX batched world renderer

    Parts that never move are baked once into 64-stud chunks of vertex arrays
    (position, normal, texture coordinate, colour). Each chunk keeps one list
    per surface material (smooth, studs, inlet, weld, glue, universal), split
    into opaque and transparent. Each frame a chunk is drawn only if its
    bounding box is inside the view frustum and within the draw distance.

    Surface textures are grey detail maps added on top of the lit part colour
    (GL_COMBINE / GL_ADD_SIGNED), so one texture serves every BrickColor.
    Decals (rbxasset:// textures, the SpawnLocation logo) are drawn as
    textured quads. Moving parts and the character are drawn per frame.

    Only vertex arrays, fixed-function lighting and texture combiners are
    used, which all exist in OpenGL ES 1.1 on the N900.
*/

#ifndef _BATCH_H_
#define _BATCH_H_

#include <math.h>
#include <float.h>
#include <vector>
#include <unordered_map>
#include <map>
#include <algorithm>

#define BATCH_CHUNK 64.0f

// Texture combiner names (OpenGL ES spells the sources GL_SRCn_*, same values)
#ifndef GL_COMBINE
#define GL_COMBINE 0x8570
#endif
#ifndef GL_COMBINE_RGB
#define GL_COMBINE_RGB 0x8571
#endif
#ifndef GL_COMBINE_ALPHA
#define GL_COMBINE_ALPHA 0x8572
#endif
#ifndef GL_ADD_SIGNED
#define GL_ADD_SIGNED 0x8574
#endif
#ifndef GL_PRIMARY_COLOR
#define GL_PRIMARY_COLOR 0x8577
#endif
#ifndef GL_SOURCE0_RGB
#define GL_SOURCE0_RGB 0x8580
#endif
#ifndef GL_SOURCE1_RGB
#define GL_SOURCE1_RGB 0x8581
#endif
#ifndef GL_SOURCE0_ALPHA
#define GL_SOURCE0_ALPHA 0x8588
#endif
#ifndef GL_OPERAND0_RGB
#define GL_OPERAND0_RGB 0x8590
#endif
#ifndef GL_OPERAND1_RGB
#define GL_OPERAND1_RGB 0x8591
#endif
#ifndef GL_OPERAND0_ALPHA
#define GL_OPERAND0_ALPHA 0x8598
#endif

struct MatLists {
    std::vector<BVtx> m[MAT_COUNT];
};

struct BatchChunk {
    MatLists opaque, transparent;
    float lo[3], hi[3];
    float cx, cz;           // chunk centre for back-to-front ordering of transparent chunks
};

struct BatchWorld {
    std::vector<BatchChunk> chunks;
    std::map<GLuint, std::vector<BVtx> > decals;    // static decals by texture
    float drawDistance = 1000.0f;
    int lastChunksDrawn = 0;
    int lastTriangles = 0;
};

static BatchWorld batchWorld;

static const unsigned char rgbaWhite[4] = {255, 255, 255, 255};

// Decals on a part: rbxasset:// Decal children, and the logo on top of spawns.
template <typename F>
static void forEachDecal(Part *p, F fn) {
    for (size_t i = 0; i < p->children.size(); i++) {
        Decal *d = dynamic_cast<Decal*>(p->children[i]);
        if (!d || d->transparency >= 1.0f) continue;
        GLuint tex = textureForUrl(d->texture);
        if (tex) fn(tex, d->face, 1.0f - d->transparency);
    }
    if (dynamic_cast<SpawnLocation*>(p) && spawnTex && p->transparency < 1.0f) fn(spawnTex, FACE_TOP, 1.0f);
}

static void addPartDecals(Part *p, const PartVisual &vis, const Xform &x, std::map<GLuint, std::vector<BVtx> > &out) {
    forEachDecal(p, [&](GLuint tex, int face, float alpha) {
        unsigned char rgba[4] = {255, 255, 255, (unsigned char)(alpha * 255.0f)};
        emitDecal(out[tex], face, vis.size, vis.offset, x, rgba);
    });
}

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
        MatLists &dst = (rgba[3] < 255) ? c.transparent : c.opaque;
        ShapeBuckets buckets;
        size_t before[MAT_COUNT];
        for (int m = 0; m < MAT_COUNT; m++) { buckets[m] = &dst.m[m]; before[m] = dst.m[m].size(); }
        Xform x = xformFromCFrame(p->cf);
        emitShape(buckets, vis.kind, vis.size, vis.offset, x, rgba, p->surface);
        for (int m = 0; m < MAT_COUNT; m++) {
            for (size_t i = before[m]; i < dst.m[m].size(); i++) {
                for (int k = 0; k < 3; k++) {
                    if (dst.m[m][i].p[k] < c.lo[k]) c.lo[k] = dst.m[m][i].p[k];
                    if (dst.m[m][i].p[k] > c.hi[k]) c.hi[k] = dst.m[m][i].p[k];
                }
            }
        }
        addPartDecals(p, vis, x, batchWorld.decals);
    }
    for (size_t i = 0; i < n->children.size(); i++) batchAddTree(n->children[i], index);
}

// Bake every part that is not simulated.
static void batchBuild(Node *dataModel) {
    batchWorld.chunks.clear();
    batchWorld.decals.clear();
    std::unordered_map<long long, int> index;
    if (dataModel) batchAddTree(dataModel, index);
    size_t verts = 0;
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        for (int m = 0; m < MAT_COUNT; m++) {
            batchWorld.chunks[i].opaque.m[m].shrink_to_fit();
            batchWorld.chunks[i].transparent.m[m].shrink_to_fit();
            verts += batchWorld.chunks[i].opaque.m[m].size() + batchWorld.chunks[i].transparent.m[m].size();
        }
    }
    size_t decals = 0;
    for (std::map<GLuint, std::vector<BVtx> >::iterator it = batchWorld.decals.begin(); it != batchWorld.decals.end(); ++it)
        decals += it->second.size() / 6;
    print_message("Renderer: %d chunks, %d triangles, %d decals, %.1f MB of vertices.\n",
        (int)batchWorld.chunks.size(), (int)(verts / 3), (int)decals, verts * sizeof(BVtx) / (1024.0 * 1024.0));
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
#ifndef OB_GLES
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);   // OpenGL ES always tracks these
#endif
    GLfloat spec[] = {0.15f, 0.15f, 0.15f, 1.0f};
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 20.0f);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glDisable(GL_TEXTURE_2D);
}

static void batchEndState() {
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

// Texture mode for surfaces: lit colour + (texture - 0.5)
static void useSurfaceTexture(GLuint tex) {
    if (!tex) {
        glDisable(GL_TEXTURE_2D);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        return;
    }
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_ADD_SIGNED);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
}

static void batchDrawArray(const std::vector<BVtx> &v) {
    if (v.empty()) return;
    glVertexPointer(3, GL_FLOAT, sizeof(BVtx), v[0].p);
    glNormalPointer(GL_FLOAT, sizeof(BVtx), v[0].n);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BVtx), v[0].c);
    glTexCoordPointer(2, GL_FLOAT, sizeof(BVtx), v[0].uv);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)v.size());
    batchWorld.lastTriangles += (int)v.size() / 3;
}

static void batchDrawLists(const MatLists &l) {
    for (int m = 0; m < MAT_COUNT; m++) {
        if (l.m[m].empty()) continue;
        useSurfaceTexture(m == MAT_SMOOTH ? 0 : surfaceTex[m]);
        batchDrawArray(l.m[m]);
    }
}

// Decal quads: texture times lit white, blended, drawn over the surface.
static void batchDrawDecals(const std::map<GLuint, std::vector<BVtx> > &decals) {
    if (decals.empty()) return;
    glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);
    for (std::map<GLuint, std::vector<BVtx> >::const_iterator it = decals.begin(); it != decals.end(); ++it) {
        glBindTexture(GL_TEXTURE_2D, it->first);
        batchDrawArray(it->second);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
}

// Sky box around the eye (drawn first, without depth).
static void skyDraw(const float eye[3]) {
    if (!skyTex[0]) return;
    const float S = 400.0f;
    // face: view direction d, image up, image right (= d x up)
    static const float faces[6][3][3] = {
        {{0, 0,-1}, {0, 1, 0}, { 1, 0, 0}},   // ft
        {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}},   // bk
        {{-1,0, 0}, {0, 1, 0}, { 0, 0,-1}},   // lf
        {{1, 0, 0}, {0, 1, 0}, { 0, 0, 1}},   // rt
        {{0, 1, 0}, {0, 0, 1}, { 1, 0, 0}},   // up
        {{0,-1, 0}, {0, 0,-1}, { 1, 0, 0}},   // dn
    };
    glPushMatrix();
    glTranslatef(eye[0], eye[1], eye[2]);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    for (int f = 0; f < 6; f++) {
        if (!skyTex[f]) continue;
        const float *d = faces[f][0], *u = faces[f][1], *r = faces[f][2];
        float v[4][3], t[4][2];
        const float sr[4] = {-1, 1, 1, -1}, su[4] = {-1, -1, 1, 1};
        for (int i = 0; i < 4; i++) {
            for (int a = 0; a < 3; a++) v[i][a] = (d[a] + r[a] * sr[i] + u[a] * su[i]) * S;
            t[i][0] = (sr[i] + 1) * 0.5f;
            t[i][1] = (1 - su[i]) * 0.5f;
        }
        glBindTexture(GL_TEXTURE_2D, skyTex[f]);
        glVertexPointer(3, GL_FLOAT, 0, v);
        glTexCoordPointer(2, GL_FLOAT, 0, t);
        glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    }
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_LIGHTING);
    glPopMatrix();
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
        batchDrawLists(c.opaque);
        bool hasTransparent = false;
        for (int m = 0; m < MAT_COUNT; m++) hasTransparent |= !c.transparent.m[m].empty();
        if (hasTransparent) {
            float dx = c.cx - eye[0], dz = c.cz - eye[2];
            transparentOrder.push_back(std::make_pair(-(dx * dx + dz * dz), (int)i));
        }
    }
    batchDrawDecals(batchWorld.decals);

    // Transparent chunks far to near, without writing depth.
    std::sort(transparentOrder.begin(), transparentOrder.end());
    glDepthMask(GL_FALSE);
    for (size_t i = 0; i < transparentOrder.size(); i++)
        batchDrawLists(batchWorld.chunks[transparentOrder[i].second].transparent);
    glDepthMask(GL_TRUE);
    batchEndState();
}

static MatLists batchScratch;
static std::map<GLuint, std::vector<BVtx> > decalScratch;

static void scratchClear() {
    for (int m = 0; m < MAT_COUNT; m++) batchScratch.m[m].clear();
    for (std::map<GLuint, std::vector<BVtx> >::iterator it = decalScratch.begin(); it != decalScratch.end(); ++it)
        it->second.clear();
}

static void scratchDraw(bool transparent) {
    batchBeginState();
    if (transparent) glDepthMask(GL_FALSE);
    batchDrawLists(batchScratch);
    glDepthMask(GL_TRUE);
    batchDrawDecals(decalScratch);
    batchEndState();
}

// Draw one shape at an arbitrary frame (no surfaces).
static void drawShapeAt(VisualKind kind, const float size[3], const float offset[3], const Xform &x,
                        const unsigned char rgba[4]) {
    if (rgba[3] == 0) return;
    scratchClear();
    emitShapeFlat(batchScratch.m[MAT_SMOOTH], kind, size, offset, x, rgba);
    scratchDraw(rgba[3] < 255);
}

static void emitPartScratch(Part *p, const Xform &x) {
    unsigned char rgba[4];
    brickColorRGBA(p->color, p->transparency, rgba);
    if (rgba[3] == 0) return;
    PartVisual vis = partVisual(p);
    ShapeBuckets buckets;
    for (int m = 0; m < MAT_COUNT; m++) buckets[m] = &batchScratch.m[m];
    emitShape(buckets, vis.kind, vis.size, vis.offset, x, rgba, p->surface);
    addPartDecals(p, vis, x, decalScratch);
}

// Draw one part at an arbitrary frame (the character's limbs).
static void drawPartAt(Part *p, const Xform &x) {
    scratchClear();
    emitPartScratch(p, x);
    scratchDraw(p->transparency > 0);
}

// Draw many parts at their current CFrames in one go (parts moved by the physics).
static void drawPartsBatched(const std::vector<Part*> &parts) {
    scratchClear();
    for (size_t i = 0; i < parts.size(); i++) emitPartScratch(parts[i], xformFromCFrame(parts[i]->cf));
    scratchDraw(false);
}

#endif // _BATCH_H_
