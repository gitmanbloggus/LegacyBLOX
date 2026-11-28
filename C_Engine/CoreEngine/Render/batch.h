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
#include <stddef.h>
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

#ifdef OB_GLES
#define OB_DEPTH_RANGE glDepthRangef
#else
#define OB_DEPTH_RANGE glDepthRange
#endif

// Built on the CPU; with OpenGL ES (the N900) each list is then moved into a
// GPU buffer of packed GVtx vertices and the CPU copy is freed.
struct MatLists {
    std::vector<BVtx> m[MAT_COUNT];
    GLuint vbo[MAT_COUNT] = {0};
    int count[MAT_COUNT] = {0};     // vertices in vbo
};

// Packed vertex for GPU buffers: 24 bytes instead of 36.
struct GVtx {
    float p[3];
    signed char n[4];       // normal * 127
    short uv[2];            // texture coordinate * GVTX_UV_SCALE
    unsigned char c[4];
};
#define GVTX_UV_SCALE 32.0f

struct BatchChunk {
    MatLists opaque;
    float lo[3], hi[3];
};

// Transparent parts are kept one by one (in shared lists) so they can be sorted
// far to near every frame; sorting whole chunks blended near glass under far glass.
struct TransPart {
    float lo[3], hi[3];
    int first[MAT_COUNT], count[MAT_COUNT];     // vertex ranges in BatchWorld::transLists
};

// Where a baked part's triangles are, so it can be blanked when a script starts
// changing it (it is then drawn per frame instead) without a rebuild.
struct BakedRange {
    int chunk;                  // opaque chunk, or -1
    int trans;                  // index in transParts, or -1
    int first[MAT_COUNT], count[MAT_COUNT];
};

struct BatchWorld {
    std::vector<BatchChunk> chunks;
    std::unordered_map<Part*, BakedRange> baked;
    MatLists transLists;
    std::vector<TransPart> transParts;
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

// ---------------------------------------------------------------------------
// Hidden faces: a box face that lies flat against an opaque box neighbour,
// facing it and completely covered by it, can never be seen.

#define OCC_CELL 8.0f

static std::vector<Part*> occluders;
static std::unordered_map<long long, std::vector<int> > occGrid;

static bool isPlainOpaqueBox(Part *p) {
    if (p->simulated || p->transparency > 0 || p->shape != SHAPE_BLOCK) return false;
    PartVisual v = partVisual(p);
    return v.kind == VIS_BOX && v.offset[0] == 0 && v.offset[1] == 0 && v.offset[2] == 0 &&
           v.size[0] == fabsf(p->scale.x) && v.size[1] == fabsf(p->scale.y) && v.size[2] == fabsf(p->scale.z);
}

static void partBounds(Part *p, float lo[3], float hi[3]) {
    float c[3] = {p->cf.X, p->cf.Y, p->cf.Z}, e[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        V3 a = partAxis(p, k);
        float h = partHalf(p, k);
        e[0] += fabsf(a.x) * h; e[1] += fabsf(a.y) * h; e[2] += fabsf(a.z) * h;
    }
    for (int i = 0; i < 3; i++) { lo[i] = c[i] - e[i] - 0.05f; hi[i] = c[i] + e[i] + 0.05f; }
}

static void occlusionCollect(Node *n) {
    Part *p = dynamic_cast<Part*>(n);
    if (p && isPlainOpaqueBox(p)) {
        int idx = (int)occluders.size();
        occluders.push_back(p);
        float lo[3], hi[3];
        partBounds(p, lo, hi);
        int x0 = (int)floorf(lo[0] / OCC_CELL), x1 = (int)floorf(hi[0] / OCC_CELL);
        int z0 = (int)floorf(lo[2] / OCC_CELL), z1 = (int)floorf(hi[2] / OCC_CELL);
        if ((long long)(x1 - x0 + 1) * (z1 - z0 + 1) <= 1024) {    // huge parts only occlude through their own cells
            for (int x = x0; x <= x1; x++)
                for (int z = z0; z <= z1; z++)
                    occGrid[((long long)x << 32) ^ (unsigned int)z].push_back(idx);
        }
    }
    for (size_t i = 0; i < n->children.size(); i++) occlusionCollect(n->children[i]);
}

// Is face f of a fully covered by an opposite face of b in the same plane?
static bool faceCoveredBy(Part *a, int f, Part *b) {
    if (!fuzzyAxisAligned(a, b, 0.01f)) return false;
    int ax0 = faceAxis(f);
    V3 n0 = v3mul(partAxis(a, ax0), faceSign(f));
    int f1 = -1;
    for (int g = 0; g < 6; g++)
        if (v3dot(v3mul(partAxis(b, faceAxis(g)), faceSign(g)), n0) < -0.99f) { f1 = g; break; }
    if (f1 < 0) return false;
    int ax1 = faceAxis(f1);
    V3 c0 = v3add(v3(a->cf.X, a->cf.Y, a->cf.Z), v3mul(n0, partHalf(a, ax0)));
    V3 c1 = v3add(v3(b->cf.X, b->cf.Y, b->cf.Z), v3mul(v3mul(partAxis(b, ax1), faceSign(f1)), partHalf(b, ax1)));
    if (fabsf(v3dot(n0, v3sub(c1, c0))) > 0.01f) return false;
    for (int k = 0; k < 3; k++) {
        if (k == ax0) continue;
        V3 u = partAxis(a, k);
        float e0 = partHalf(a, k), e1 = 0;
        for (int j = 0; j < 3; j++) if (j != ax1) e1 += fabsf(v3dot(u, partAxis(b, j))) * partHalf(b, j);
        float d = v3dot(u, v3sub(c1, c0));
        if (d - e1 > -e0 + 0.01f || d + e1 < e0 - 0.01f) return false;
    }
    return true;
}

static int hiddenFaceMask(Part *p) {
    if (!isPlainOpaqueBox(p)) return 0;
    float lo[3], hi[3];
    partBounds(p, lo, hi);
    int x0 = (int)floorf(lo[0] / OCC_CELL), x1 = (int)floorf(hi[0] / OCC_CELL);
    int z0 = (int)floorf(lo[2] / OCC_CELL), z1 = (int)floorf(hi[2] / OCC_CELL);
    if ((long long)(x1 - x0 + 1) * (z1 - z0 + 1) > 1024) return 0;
    int mask = 0;
    for (int x = x0; x <= x1 && mask != 63; x++) {
        for (int z = z0; z <= z1 && mask != 63; z++) {
            std::unordered_map<long long, std::vector<int> >::iterator it = occGrid.find(((long long)x << 32) ^ (unsigned int)z);
            if (it == occGrid.end()) continue;
            for (size_t k = 0; k < it->second.size(); k++) {
                Part *b = occluders[it->second[k]];
                if (b == p) continue;
                float blo[3], bhi[3];
                partBounds(b, blo, bhi);
                if (blo[0] > hi[0] || bhi[0] < lo[0] || blo[1] > hi[1] || bhi[1] < lo[1] || blo[2] > hi[2] || bhi[2] < lo[2]) continue;
                for (int f = 0; f < 6; f++)
                    if (!(mask & (1 << f)) && faceCoveredBy(p, f, b)) mask |= 1 << f;
            }
        }
    }
    return mask;
}

static int batchHiddenFaces = 0;
static bool batchQuiet = false;     // no log line (rebuilds while scripts run)

static void batchAddTree(Node *n, std::unordered_map<long long, int> &index) {
    Part *p = dynamic_cast<Part*>(n);
    if (p && !p->simulated && p->transparency < 1.0f) {
        PartVisual vis = partVisual(p);
        unsigned char rgba[4];
        brickColorRGBA(p->color, p->transparency, rgba);
        Xform x = xformFromCFrame(p->cf);
        int hidden = hiddenFaceMask(p);
        for (int f = 0; f < 6; f++) if (hidden & (1 << f)) batchHiddenFaces++;

        float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        bool transparent = rgba[3] < 255;
        MatLists *dst;
        int chunkIndex = -1;
        if (transparent) {
            dst = &batchWorld.transLists;
        } else {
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
            } else {
                ci = it->second;
            }
            dst = &batchWorld.chunks[ci].opaque;
            chunkIndex = ci;
        }
        ShapeBuckets buckets;
        size_t before[MAT_COUNT];
        for (int m = 0; m < MAT_COUNT; m++) { buckets[m] = &dst->m[m]; before[m] = dst->m[m].size(); }
        emitShape(buckets, vis.kind, vis.size, vis.offset, x, rgba, vis.hasMesh ? nullptr : p->surface, hidden);
        for (int m = 0; m < MAT_COUNT; m++) {
            for (size_t i = before[m]; i < dst->m[m].size(); i++) {
                for (int k = 0; k < 3; k++) {
                    if (dst->m[m][i].p[k] < lo[k]) lo[k] = dst->m[m][i].p[k];
                    if (dst->m[m][i].p[k] > hi[k]) hi[k] = dst->m[m][i].p[k];
                }
            }
        }
        BakedRange br;
        br.chunk = chunkIndex;
        br.trans = transparent ? (int)batchWorld.transParts.size() : -1;
        for (int m = 0; m < MAT_COUNT; m++) {
            br.first[m] = (int)before[m];
            br.count[m] = (int)(dst->m[m].size() - before[m]);
        }
        batchWorld.baked[p] = br;
        if (transparent) {
            TransPart tp;
            for (int k = 0; k < 3; k++) { tp.lo[k] = lo[k]; tp.hi[k] = hi[k]; }
            for (int m = 0; m < MAT_COUNT; m++) {
                tp.first[m] = (int)before[m];
                tp.count[m] = (int)(dst->m[m].size() - before[m]);
            }
            batchWorld.transParts.push_back(tp);
        } else {
            BatchChunk &c = batchWorld.chunks[index[((long long)(int)floorf(p->cf.X / BATCH_CHUNK) << 32) ^
                                                  (unsigned int)(int)floorf(p->cf.Z / BATCH_CHUNK)]];
            for (int k = 0; k < 3; k++) {
                if (lo[k] < c.lo[k]) c.lo[k] = lo[k];
                if (hi[k] > c.hi[k]) c.hi[k] = hi[k];
            }
        }
        addPartDecals(p, vis, x, batchWorld.decals);
    }
    for (size_t i = 0; i < n->children.size(); i++) batchAddTree(n->children[i], index);
}

#ifdef OB_GLES
// Move a chunk's lists into GPU buffers of packed vertices.
static void batchUpload(MatLists &l) {
    static std::vector<GVtx> packed;
    for (int m = 0; m < MAT_COUNT; m++) {
        std::vector<BVtx> &v = l.m[m];
        if (v.empty()) continue;
        packed.resize(v.size());
        for (size_t t = 0; t + 2 < v.size(); t += 3) {
            // Texture coordinates repeat: shift each triangle near 0 so they fit in shorts.
            float su = floorf(fminf(v[t].uv[0], fminf(v[t+1].uv[0], v[t+2].uv[0])));
            float sv = floorf(fminf(v[t].uv[1], fminf(v[t+1].uv[1], v[t+2].uv[1])));
            for (int k = 0; k < 3; k++) {
                const BVtx &a = v[t + k];
                GVtx &g = packed[t + k];
                g.p[0] = a.p[0]; g.p[1] = a.p[1]; g.p[2] = a.p[2];
                for (int i = 0; i < 3; i++) g.n[i] = (signed char)lrintf(a.n[i] * 127.0f);
                g.n[3] = 0;
                g.uv[0] = (short)lrintf(fminf((a.uv[0] - su) * GVTX_UV_SCALE, 32767.0f));
                g.uv[1] = (short)lrintf(fminf((a.uv[1] - sv) * GVTX_UV_SCALE, 32767.0f));
                g.c[0] = a.c[0]; g.c[1] = a.c[1]; g.c[2] = a.c[2]; g.c[3] = a.c[3];
            }
        }
        glGenBuffers(1, &l.vbo[m]);
        glBindBuffer(GL_ARRAY_BUFFER, l.vbo[m]);
        glBufferData(GL_ARRAY_BUFFER, packed.size() * sizeof(GVtx), packed.data(), GL_STATIC_DRAW);
        l.count[m] = (int)v.size();
        std::vector<BVtx>().swap(v);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}
#endif

// Ranges of GPU buffers to blank, gathered during a frame and uploaded together
// before drawing: one update per merged run instead of one per part (each
// update can stall the GPU on the N900's SGX).
struct PendingHide { GLuint vbo; int first, count; };
static std::vector<PendingHide> batchPendingHides;

static void batchFlushHides() {
#ifdef OB_GLES
    if (batchPendingHides.empty()) return;
    std::sort(batchPendingHides.begin(), batchPendingHides.end(), [](const PendingHide &a, const PendingHide &b) {
        return a.vbo != b.vbo ? a.vbo < b.vbo : a.first < b.first;
    });
    static std::vector<GVtx> zeros;
    size_t i = 0;
    while (i < batchPendingHides.size()) {
        GLuint vbo = batchPendingHides[i].vbo;
        int first = batchPendingHides[i].first, end = first + batchPendingHides[i].count;
        size_t j = i + 1;
        // Merge runs that touch or are close (rewriting a few live vertices with
        // zeros would hide them, so only merge exact neighbours and overlaps)
        while (j < batchPendingHides.size() && batchPendingHides[j].vbo == vbo && batchPendingHides[j].first <= end) {
            int e = batchPendingHides[j].first + batchPendingHides[j].count;
            if (e > end) end = e;
            j++;
        }
        if (zeros.size() < (size_t)(end - first)) {
            zeros.resize(end - first);
            memset(zeros.data(), 0, zeros.size() * sizeof(GVtx));
        }
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferSubData(GL_ARRAY_BUFFER, first * sizeof(GVtx), (end - first) * sizeof(GVtx), zeros.data());
        i = j;
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    batchPendingHides.clear();
#endif
}

// Blank a baked part's triangles (they collapse to a point) so the part can be
// drawn per frame instead. No rebuild; the buffer update happens before the
// next draw (batchFlushHides).
static void batchHidePart(Part *p) {
    std::unordered_map<Part*, BakedRange>::iterator it = batchWorld.baked.find(p);
    if (it == batchWorld.baked.end()) return;
    BakedRange r = it->second;
    batchWorld.baked.erase(it);
    if (r.trans >= 0) {
        TransPart &t = batchWorld.transParts[r.trans];
        for (int m = 0; m < MAT_COUNT; m++) t.count[m] = 0;
        return;
    }
    if (r.chunk < 0) return;
    MatLists &l = batchWorld.chunks[r.chunk].opaque;
    for (int m = 0; m < MAT_COUNT; m++) {
        if (!r.count[m]) continue;
#ifdef OB_GLES
        if (l.vbo[m]) {
            PendingHide h = {l.vbo[m], r.first[m], r.count[m]};
            batchPendingHides.push_back(h);
            continue;
        }
#endif
        for (int i = 0; i < r.count[m]; i++) {
            BVtx &v = l.m[m][r.first[m] + i];
            v.p[0] = v.p[1] = v.p[2] = 0;
        }
    }
}

// Bake every part that is not simulated.
static void batchBuild(Node *dataModel) {
    batchWorld.chunks.clear();
    batchWorld.decals.clear();
    batchWorld.transLists = MatLists();
    batchWorld.transParts.clear();
    batchWorld.baked.clear();
    batchPendingHides.clear();         // their buffers are being replaced
    batchHiddenFaces = 0;
    occluders.clear();
    occGrid.clear();
    if (dataModel) occlusionCollect(dataModel);
    std::unordered_map<long long, int> index;
    if (dataModel) batchAddTree(dataModel, index);
    occluders.clear();
    occGrid.clear();
    size_t verts = 0;
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        for (int m = 0; m < MAT_COUNT; m++) {
            batchWorld.chunks[i].opaque.m[m].shrink_to_fit();
            verts += batchWorld.chunks[i].opaque.m[m].size();
        }
    }
    for (int m = 0; m < MAT_COUNT; m++) verts += batchWorld.transLists.m[m].size();
    size_t decals = 0;
    for (std::map<GLuint, std::vector<BVtx> >::iterator it = batchWorld.decals.begin(); it != batchWorld.decals.end(); ++it)
        decals += it->second.size() / 6;
#ifdef OB_GLES
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        batchUpload(batchWorld.chunks[i].opaque);
    }
    batchUpload(batchWorld.transLists);
    double mb = verts * sizeof(GVtx) / (1024.0 * 1024.0);
#else
    double mb = verts * sizeof(BVtx) / (1024.0 * 1024.0);
#endif
    if (!batchQuiet) print_message("Renderer: %d chunks, %d transparent parts, %d triangles, %d hidden faces removed, %d decals, %.1f MB of vertices.\n",
        (int)batchWorld.chunks.size(), (int)batchWorld.transParts.size(), (int)(verts / 3), batchHiddenFaces, (int)decals, mb);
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
// Settings
static bool renderSky = true;
static bool renderTextures = true;

static void useSurfaceTexture(GLuint tex) {
    if (!renderTextures) tex = 0;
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

// Draw vertices [first, first + count) of one material list.
static void batchDrawMat(const MatLists &l, int m, int first, int count) {
    if (count <= 0) return;
    useSurfaceTexture(m == MAT_SMOOTH ? 0 : surfaceTex[m]);
#ifdef OB_GLES
    if (l.vbo[m]) {
        glBindBuffer(GL_ARRAY_BUFFER, l.vbo[m]);
        glVertexPointer(3, GL_FLOAT, sizeof(GVtx), (const void *)offsetof(GVtx, p));
        glNormalPointer(GL_BYTE, sizeof(GVtx), (const void *)offsetof(GVtx, n));
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GVtx), (const void *)offsetof(GVtx, c));
        glTexCoordPointer(2, GL_SHORT, sizeof(GVtx), (const void *)offsetof(GVtx, uv));
        glMatrixMode(GL_TEXTURE);
        glLoadIdentity();
        glScalef(1.0f / GVTX_UV_SCALE, 1.0f / GVTX_UV_SCALE, 1.0f);
        glMatrixMode(GL_MODELVIEW);
        glDrawArrays(GL_TRIANGLES, first, count);
        batchWorld.lastTriangles += count / 3;
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glMatrixMode(GL_TEXTURE);
        glLoadIdentity();
        glMatrixMode(GL_MODELVIEW);
        return;
    }
#endif
    const std::vector<BVtx> &v = l.m[m];
    glVertexPointer(3, GL_FLOAT, sizeof(BVtx), v[0].p);
    glNormalPointer(GL_FLOAT, sizeof(BVtx), v[0].n);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BVtx), v[0].c);
    glTexCoordPointer(2, GL_FLOAT, sizeof(BVtx), v[0].uv);
    glDrawArrays(GL_TRIANGLES, first, count);
    batchWorld.lastTriangles += count / 3;
}

static void batchDrawLists(const MatLists &l) {
    for (int m = 0; m < MAT_COUNT; m++) {
        int count = l.count[m] ? l.count[m] : (int)l.m[m].size();
        batchDrawMat(l, m, 0, count);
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
        {{1, 0, 0}, {0, 1, 0}, { 0, 0, 1}},   // lf (+X, right of ft: the edges only meet this way)
        {{-1,0, 0}, {0, 1, 0}, { 0, 0,-1}},   // rt
        {{0, 1, 0}, {0, 0, 1}, { 1, 0, 0}},   // up
        {{0,-1, 0}, {0, 0,-1}, { 1, 0, 0}},   // dn
    };
    glPushMatrix();
    glTranslatef(eye[0], eye[1], eye[2]);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    // Drawn after the opaque world at the far end of the depth range, so only
    // the pixels nothing else covered are filled.
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    OB_DEPTH_RANGE(1, 1);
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
            float u = (sr[i] + 1) * 0.5f, v = (1 - su[i]) * 0.5f;
            // The client's up and down images are turned relative to the sides
            // (found by matching their edges to the side images' edges).
            if (f == 4) { float tu = u; u = v; v = 1 - tu; }            // up: rotated 90 degrees
            else if (f == 5) { float tu = u; u = 1 - v; v = tu; }       // down: rotated the other way
            t[i][0] = u;
            t[i][1] = v;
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
    OB_DEPTH_RANGE(0, 1);
    glDepthMask(GL_TRUE);
    glEnable(GL_LIGHTING);
#ifdef OB_GLES
    glEnable(GL_CULL_FACE);
#endif
    glPopMatrix();
}

static Frustum batchFrustum;
static float batchEye[3];

// Draw the static world's opaque parts and decals. eye is the camera position
// (for distance culling). Call batchDrawTransparent() later in the frame.
static void batchDrawOpaque(const float eye[3]) {
    batchFlushHides();
    batchFrustum = frustumFromGL();
    batchEye[0] = eye[0]; batchEye[1] = eye[1]; batchEye[2] = eye[2];
    batchWorld.lastChunksDrawn = 0;
    batchWorld.lastTriangles = 0;

    batchBeginState();
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        BatchChunk &c = batchWorld.chunks[i];
        float dist = boxDistance(c.lo, c.hi, eye);
        if (dist > batchWorld.drawDistance || !frustumBox(batchFrustum, c.lo, c.hi)) continue;
        batchWorld.lastChunksDrawn++;
        batchDrawLists(c.opaque);
    }
    batchDrawDecals(batchWorld.decals);
    batchEndState();
}

// Transparent parts, sorted far to near, without writing depth.
static void batchDrawTransparent() {
    static std::vector<std::pair<float, int> > order;
    order.clear();
    for (size_t i = 0; i < batchWorld.transParts.size(); i++) {
        const TransPart &t = batchWorld.transParts[i];
        if (boxDistance(t.lo, t.hi, batchEye) > batchWorld.drawDistance || !frustumBox(batchFrustum, t.lo, t.hi)) continue;
        float d2 = 0;
        for (int k = 0; k < 3; k++) {
            float c = (t.lo[k] + t.hi[k]) * 0.5f - batchEye[k];
            d2 += c * c;
        }
        order.push_back(std::make_pair(-d2, (int)i));
    }
    if (order.empty()) return;
    std::sort(order.begin(), order.end());
    batchBeginState();
    glDepthMask(GL_FALSE);
    for (size_t i = 0; i < order.size(); i++) {
        const TransPart &t = batchWorld.transParts[order[i].second];
        for (int m = 0; m < MAT_COUNT; m++) batchDrawMat(batchWorld.transLists, m, t.first[m], t.count[m]);
    }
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
    emitShape(buckets, vis.kind, vis.size, vis.offset, x, rgba, vis.hasMesh ? nullptr : p->surface);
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
    for (size_t i = 0; i < parts.size(); i++)
        if (parts[i]->parent) emitPartScratch(parts[i], xformFromCFrame(parts[i]->cf));     // not removed by a script
    scratchDraw(false);
}

#endif // _BATCH_H_
