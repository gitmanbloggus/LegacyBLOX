/*
    OpenBLOX collision world

    Every CanCollide part becomes a collision shape built from the part's own
    shape (meshes don't change collision, as in Roblox):
    - blocks (and cylinders, approximately) as oriented boxes, exact sphere tests
    - balls as spheres
    - wedges and corner wedges as convex plane sets
    Static shapes live in a 16-stud grid; parts moved by the physics are kept
    in a separate list that is updated every step.
*/

#ifndef _COLLIDE_H_
#define _COLLIDE_H_

#include <math.h>
#include <string.h>
#include <vector>
#include <unordered_map>

struct V3 {
    float x, y, z;
};
static inline V3 v3(float x, float y, float z) { V3 v = {x, y, z}; return v; }
static inline V3 v3add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 v3sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 v3mul(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float v3dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 v3cross(V3 a, V3 b) { return v3(a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x); }
static inline float v3len(V3 a) { return sqrtf(v3dot(a, a)); }
static inline V3 v3norm(V3 a) { float l = v3len(a); return l > 1e-9f ? v3mul(a, 1.0f / l) : v3(0, 1, 0); }

#define COLLIDE_CELL       16.0f    // broadphase grid cell size (studs)
#define COLLIDE_BIG_CELLS  64       // shapes covering more cells go in a global list

enum CollideKind { CK_BOX, CK_SPHERE, CK_CONVEX };

struct CollidePlane {
    V3 n;       // local-space outward normal
    float d;    // plane: dot(n, p) = d
};

struct CollideShape {
    CollideKind kind;
    V3 c;               // centre
    V3 ax[3];           // unit axes in world space
    float h[3];         // half extents (sphere: radius in h[0])
    CollidePlane planes[6];
    int planeCount;     // CK_CONVEX
    float bound;        // bounding sphere radius
    Part *part;         // source part
    int body;           // physics body, -1 for static
    float lo[3], hi[3]; // world-space bounding box
    V3 corners[8];      // vertices of the solid (none for spheres), for the physics
    int cornerCount;
};

struct CollideWorld {
    std::vector<CollideShape> shapes;           // static
    std::unordered_map<long long, std::vector<int> > cells;
    std::vector<int> big;
    std::vector<int> stamp;
    int stampNow = 0;
    std::vector<CollideShape> dynamic;          // moved by the physics, rebuilt every step
    std::vector<CollideShape> scripted;         // parts scripts are changing, rebuilt every frame
    std::unordered_map<Part*, int> index;       // part -> static shape
};

static CollideWorld collideWorld;
static bool collideQuiet = false;   // no log line (rebuilds while scripts run)

static inline long long collideCellKey(int cx, int cz) {
    return ((long long)cx << 32) ^ (unsigned int)cz;
}

static inline V3 collideToLocal(const CollideShape &s, V3 p) {
    V3 d = v3sub(p, s.c);
    return v3(v3dot(d, s.ax[0]), v3dot(d, s.ax[1]), v3dot(d, s.ax[2]));
}

static inline V3 collideToWorldDir(const CollideShape &s, V3 l) {
    return v3add(v3add(v3mul(s.ax[0], l.x), v3mul(s.ax[1], l.y)), v3mul(s.ax[2], l.z));
}

static void collideAddPlane(CollideShape &s, V3 n, V3 through) {
    n = v3norm(n);
    s.planes[s.planeCount].n = n;
    s.planes[s.planeCount].d = v3dot(n, through);
    s.planeCount++;
}

// Fill a shape from a part at the given frame (the part's cf for static parts).
static void collideShapeFromPart(CollideShape &s, Part *p, const CFrame &cf) {
    s.part = p;
    s.body = -1;
    s.c = v3(cf.X, cf.Y, cf.Z);
    s.ax[0] = v3(cf.R00, cf.R10, cf.R20);
    s.ax[1] = v3(cf.R01, cf.R11, cf.R21);
    s.ax[2] = v3(cf.R02, cf.R12, cf.R22);
    float hx = fabsf(p->scale.x) * 0.5f, hy = fabsf(p->scale.y) * 0.5f, hz = fabsf(p->scale.z) * 0.5f;
    s.h[0] = hx; s.h[1] = hy; s.h[2] = hz;
    s.planeCount = 0;
    s.kind = CK_BOX;

    if (p->shape == SHAPE_BALL) {
        s.kind = CK_SPHERE;
        float r = fminf(hx, fminf(hy, hz));
        s.h[0] = s.h[1] = s.h[2] = r;
    } else if (p->shape == SHAPE_WEDGE) {
        s.kind = CK_CONVEX;
        collideAddPlane(s, v3( 1, 0, 0), v3( hx, 0, 0));
        collideAddPlane(s, v3(-1, 0, 0), v3(-hx, 0, 0));
        collideAddPlane(s, v3( 0,-1, 0), v3(0, -hy, 0));
        collideAddPlane(s, v3( 0, 0, 1), v3(0, 0, hz));
        collideAddPlane(s, v3(0, hz, -hy), v3(0, -hy, -hz));      // slope, faces front-up
    } else if (p->shape == SHAPE_CORNERWEDGE) {
        s.kind = CK_CONVEX;
        V3 top = v3(hx, hy, -hz);
        V3 b0 = v3(-hx,-hy,-hz), b2 = v3(hx,-hy, hz), b3 = v3(-hx,-hy, hz);
        collideAddPlane(s, v3( 0,-1, 0), b0);
        collideAddPlane(s, v3( 1, 0, 0), top);
        collideAddPlane(s, v3( 0, 0,-1), top);
        collideAddPlane(s, v3cross(v3sub(top, b2), v3sub(b3, b2)), b2);   // slope toward +Z
        collideAddPlane(s, v3cross(v3sub(top, b3), v3sub(b0, b3)), b3);   // slope toward -X
        // Make the slope normals point outward, using the centroid of the five corners.
        V3 inside = v3(hx * 0.2f, -hy * 0.6f, -hz * 0.2f);
        for (int i = 3; i < 5; i++) {
            if (v3dot(s.planes[i].n, inside) - s.planes[i].d > 0) {
                s.planes[i].n = v3mul(s.planes[i].n, -1);
                s.planes[i].d = -s.planes[i].d;
            }
        }
    }
    s.bound = sqrtf(hx * hx + hy * hy + hz * hz);

    float e[3] = {0, 0, 0};
    for (int i = 0; i < 3; i++) {
        e[0] += fabsf(s.ax[i].x) * s.h[i];
        e[1] += fabsf(s.ax[i].y) * s.h[i];
        e[2] += fabsf(s.ax[i].z) * s.h[i];
    }
    s.lo[0] = s.c.x - e[0]; s.lo[1] = s.c.y - e[1]; s.lo[2] = s.c.z - e[2];
    s.hi[0] = s.c.x + e[0]; s.hi[1] = s.c.y + e[1]; s.hi[2] = s.c.z + e[2];

    // Corners: box, wedge (6) or corner wedge (5) vertices
    float local[8][3];
    int count = 0;
    if (s.kind == CK_SPHERE) {
        count = 0;
    } else if (p->shape == SHAPE_WEDGE) {
        float w[6][3] = {{-hx,-hy,-hz},{hx,-hy,-hz},{-hx,-hy,hz},{hx,-hy,hz},{-hx,hy,hz},{hx,hy,hz}};
        memcpy(local, w, sizeof(w)); count = 6;
    } else if (p->shape == SHAPE_CORNERWEDGE) {
        float w[5][3] = {{hx,hy,-hz},{-hx,-hy,-hz},{hx,-hy,-hz},{hx,-hy,hz},{-hx,-hy,hz}};
        memcpy(local, w, sizeof(w)); count = 5;
    } else {
        for (int i = 0; i < 8; i++) {
            local[i][0] = (i & 1) ? hx : -hx;
            local[i][1] = (i & 2) ? hy : -hy;
            local[i][2] = (i & 4) ? hz : -hz;
        }
        count = 8;
    }
    for (int i = 0; i < count; i++)
        s.corners[i] = v3add(s.c, collideToWorldDir(s, v3(local[i][0], local[i][1], local[i][2])));
    s.cornerCount = count;
}

static void collideAddStatic(Part *p) {
    if (!p->canCollide) return;
    CollideShape s;
    collideShapeFromPart(s, p, p->cf);
    if (s.h[0] <= 0 && s.h[1] <= 0 && s.h[2] <= 0) return;

    int idx = (int)collideWorld.shapes.size();
    collideWorld.shapes.push_back(s);
    collideWorld.index[p] = idx;

    float ex = 0, ez = 0;
    for (int i = 0; i < 3; i++) {
        ex += fabsf(s.ax[i].x) * s.h[i];
        ez += fabsf(s.ax[i].z) * s.h[i];
    }
    int x0 = (int)floorf((s.c.x - ex) / COLLIDE_CELL), x1 = (int)floorf((s.c.x + ex) / COLLIDE_CELL);
    int z0 = (int)floorf((s.c.z - ez) / COLLIDE_CELL), z1 = (int)floorf((s.c.z + ez) / COLLIDE_CELL);
    if ((long long)(x1 - x0 + 1) * (z1 - z0 + 1) > COLLIDE_BIG_CELLS) {
        collideWorld.big.push_back(idx);
        return;
    }
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++)
            collideWorld.cells[collideCellKey(cx, cz)].push_back(idx);
}

// Take a part out of the static world (it moves, or is gone). The slot stays,
// as a shape nothing can touch, until the next rebuild.
static void collideRemovePart(Part *p) {
    std::unordered_map<Part*, int>::iterator it = collideWorld.index.find(p);
    if (it == collideWorld.index.end()) return;
    CollideShape &s = collideWorld.shapes[it->second];
    s.part = nullptr;
    s.kind = CK_SPHERE;
    s.c = v3(1e9f, 1e9f, 1e9f);
    s.h[0] = s.h[1] = s.h[2] = s.bound = 0;
    s.lo[0] = s.lo[1] = s.lo[2] = s.hi[0] = s.hi[1] = s.hi[2] = 1e9f;
    s.cornerCount = 0;
    collideWorld.index.erase(it);
}

static void collideAddTree(Node *n) {
    Part *p = dynamic_cast<Part*>(n);
    if (p && !p->simulated) collideAddStatic(p);
    for (size_t i = 0; i < n->children.size(); i++) collideAddTree(n->children[i]);
}

// Build the static grid from every part not marked simulated.
static void collideBuild(Node *dataModel) {
    collideWorld = CollideWorld();
    if (dataModel) collideAddTree(dataModel);
    collideWorld.stamp.assign(collideWorld.shapes.size(), 0);
    if (!collideQuiet) print_message("Collision: %d static shapes, %d grid cells, %d large.\n",
        (int)collideWorld.shapes.size(), (int)collideWorld.cells.size(), (int)collideWorld.big.size());
}

// Push a sphere out of a shape. Returns true on contact, with the push
// direction (world) in *n and its depth in *depth.
static bool collideSphere(const CollideShape &s, V3 p, float r, V3 *n, float *depth) {
    V3 d = v3sub(p, s.c);
    float bd = s.bound + r;
    if (v3dot(d, d) >= bd * bd) return false;

    if (s.kind == CK_SPHERE) {
        float dist = v3len(d), rr = r + s.h[0];
        if (dist >= rr) return false;
        *n = (dist > 1e-5f) ? v3mul(d, 1.0f / dist) : v3(0, 1, 0);
        *depth = rr - dist;
        return true;
    }

    V3 l = collideToLocal(s, p);

    if (s.kind == CK_CONVEX) {
        // Deepest separating plane. Exact on faces, slightly early near edges.
        int best = 0;
        float bestDist = -1e30f;
        for (int i = 0; i < s.planeCount; i++) {
            float dist = v3dot(s.planes[i].n, l) - s.planes[i].d;
            if (dist > bestDist) { bestDist = dist; best = i; }
        }
        if (bestDist >= r) return false;
        *n = collideToWorldDir(s, s.planes[best].n);
        *depth = r - bestDist;
        return true;
    }

    float local[3] = {l.x, l.y, l.z}, cl[3];
    bool inside = true;
    for (int i = 0; i < 3; i++) {
        cl[i] = local[i];
        if (cl[i] > s.h[i]) { cl[i] = s.h[i]; inside = false; }
        if (cl[i] < -s.h[i]) { cl[i] = -s.h[i]; inside = false; }
    }
    if (!inside) {
        V3 closest = v3add(s.c, collideToWorldDir(s, v3(cl[0], cl[1], cl[2])));
        V3 diff = v3sub(p, closest);
        float dist2 = v3dot(diff, diff);
        if (dist2 >= r * r) return false;
        float dist = sqrtf(dist2);
        *n = (dist > 1e-5f) ? v3mul(diff, 1.0f / dist) : v3(0, 1, 0);
        *depth = r - dist;
        return true;
    }
    int best = 0;
    float bestGap = s.h[0] - fabsf(local[0]);
    for (int i = 1; i < 3; i++) {
        float gap = s.h[i] - fabsf(local[i]);
        if (gap < bestGap) { bestGap = gap; best = i; }
    }
    *n = v3mul(s.ax[best], local[best] >= 0 ? 1.0f : -1.0f);
    *depth = bestGap + r;
    return true;
}

// Static shapes near a point (within r) into out, as indexes into collideWorld.shapes.
// (The stamps mark those taken; each thread asking needs its own.)
static void collideQueryWith(V3 p, float r, std::vector<int> &out, std::vector<int> &stamp, int &stampNow) {
    out.clear();
    if (stamp.size() < collideWorld.shapes.size()) stamp.resize(collideWorld.shapes.size(), 0);
    if (++stampNow == 0) {
        stamp.assign(stamp.size(), 0);
        stampNow = 1;
    }
    int now = stampNow;
    for (size_t i = 0; i < collideWorld.big.size(); i++) out.push_back(collideWorld.big[i]);

    int x0 = (int)floorf((p.x - r) / COLLIDE_CELL), x1 = (int)floorf((p.x + r) / COLLIDE_CELL);
    int z0 = (int)floorf((p.z - r) / COLLIDE_CELL), z1 = (int)floorf((p.z + r) / COLLIDE_CELL);
    for (int cx = x0; cx <= x1; cx++) {
        for (int cz = z0; cz <= z1; cz++) {
            std::unordered_map<long long, std::vector<int> >::const_iterator it =
                collideWorld.cells.find(collideCellKey(cx, cz));
            if (it == collideWorld.cells.end()) continue;
            for (size_t k = 0; k < it->second.size(); k++) {
                int idx = it->second[k];
                if (stamp[idx] == now) continue;
                stamp[idx] = now;
                out.push_back(idx);
            }
        }
    }
}

static void collideQuery(V3 p, float r, std::vector<int> &out) {
    collideQueryWith(p, r, out, collideWorld.stamp, collideWorld.stampNow);
}

// Visit every shape (static and dynamic) that may touch a sphere.
template <typename F>
static void collideForEachNear(V3 p, float r, F fn) {
    static std::vector<int> scratch;
    collideQuery(p, r, scratch);
    for (size_t i = 0; i < scratch.size(); i++) fn(collideWorld.shapes[scratch[i]]);
    for (size_t i = 0; i < collideWorld.dynamic.size(); i++) fn(collideWorld.dynamic[i]);
    float r2;
    for (size_t i = 0; i < collideWorld.scripted.size(); i++) {
        const CollideShape &s = collideWorld.scripted[i];
        V3 d = v3sub(p, s.c);
        r2 = s.bound + r;
        if (v3dot(d, d) <= r2 * r2) fn(s);
    }
}

// Ray against one shape: entry distance along unit dir, or -1.
static float collideRayShape(const CollideShape &s, V3 o, V3 dir, float maxT) {
    // Cheap reject with the bounding sphere.
    V3 oc = v3sub(o, s.c);
    float b = v3dot(oc, dir), cc = v3dot(oc, oc) - s.bound * s.bound;
    if (cc > 0 && b > 0) return -1;
    if (b * b - cc < 0) return -1;

    if (s.kind == CK_SPHERE) {
        float r = s.h[0];
        float c2 = v3dot(oc, oc) - r * r;
        float disc = b * b - c2;
        if (disc < 0) return -1;
        float t = -b - sqrtf(disc);
        return (t >= 0 && t <= maxT) ? t : (c2 < 0 ? 0 : -1);
    }

    // Clip the ray against the convex planes (boxes: their 6 slabs).
    V3 lo = collideToLocal(s, o);
    V3 ld = v3(v3dot(dir, s.ax[0]), v3dot(dir, s.ax[1]), v3dot(dir, s.ax[2]));
    float tIn = 0, tOut = maxT;
    CollidePlane box[6];
    const CollidePlane *pl = s.planes;
    int count = s.planeCount;
    if (s.kind == CK_BOX) {
        for (int i = 0; i < 3; i++) {
            V3 n = v3(i == 0, i == 1, i == 2);
            box[i * 2].n = n;                box[i * 2].d = s.h[i];
            box[i * 2 + 1].n = v3mul(n, -1); box[i * 2 + 1].d = s.h[i];
        }
        pl = box;
        count = 6;
    }
    for (int i = 0; i < count; i++) {
        float denom = v3dot(pl[i].n, ld);
        float dist = pl[i].d - v3dot(pl[i].n, lo);    // >= 0 inside
        if (fabsf(denom) < 1e-9f) {
            if (dist < 0) return -1;
            continue;
        }
        float t = dist / denom;
        if (denom < 0) { if (t > tIn) tIn = t; }   // entering
        else           { if (t < tOut) tOut = t; } // leaving
        if (tIn > tOut) return -1;
    }
    return tIn;
}

// Nearest hit along a segment, ignoring shapes for which skip(shape) is true.
template <typename Skip>
static float collideRaycast(V3 o, V3 dir, float maxT, Skip skip) {
    static std::vector<int> scratch;
    float best = maxT;
    if (++collideWorld.stampNow == 0) {
        collideWorld.stamp.assign(collideWorld.stamp.size(), 0);
        collideWorld.stampNow = 1;
    }
    int now = collideWorld.stampNow;
    // Walk the grid cells along the ray in half-cell steps.
    for (float t = 0; ; t += COLLIDE_CELL * 0.5f) {
        if (t > maxT) t = maxT;
        V3 p = v3add(o, v3mul(dir, t));
        int cx = (int)floorf(p.x / COLLIDE_CELL), cz = (int)floorf(p.z / COLLIDE_CELL);
        for (int dx = -1; dx <= 1; dx++) {
            for (int dz = -1; dz <= 1; dz++) {
                std::unordered_map<long long, std::vector<int> >::iterator it =
                    collideWorld.cells.find(collideCellKey(cx + dx, cz + dz));
                if (it == collideWorld.cells.end()) continue;
                for (size_t k = 0; k < it->second.size(); k++) {
                    int idx = it->second[k];
                    if (collideWorld.stamp[idx] == now) continue;
                    collideWorld.stamp[idx] = now;
                    const CollideShape &s = collideWorld.shapes[idx];
                    if (skip(s)) continue;
                    float hit = collideRayShape(s, o, dir, best);
                    if (hit >= 0 && hit < best) best = hit;
                }
            }
        }
        if (t >= maxT) break;
    }
    for (size_t i = 0; i < collideWorld.big.size(); i++) {
        const CollideShape &s = collideWorld.shapes[collideWorld.big[i]];
        if (skip(s)) continue;
        float hit = collideRayShape(s, o, dir, best);
        if (hit >= 0 && hit < best) best = hit;
    }
    for (size_t i = 0; i < collideWorld.scripted.size(); i++) {
        const CollideShape &s = collideWorld.scripted[i];
        if (skip(s)) continue;
        float hit = collideRayShape(s, o, dir, best);
        if (hit >= 0 && hit < best) best = hit;
    }
    for (size_t i = 0; i < collideWorld.dynamic.size(); i++) {
        const CollideShape &s = collideWorld.dynamic[i];
        if (skip(s)) continue;
        float hit = collideRayShape(s, o, dir, best);
        if (hit >= 0 && hit < best) best = hit;
    }
    return best;
}

#endif // _COLLIDE_H_
