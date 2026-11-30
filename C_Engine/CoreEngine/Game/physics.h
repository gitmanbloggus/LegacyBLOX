/*
    OpenBLOX physics

    1. Joints, using the 2007 client's rules (RBXDecomp JointBuilder::canJoin):
       two parts whose aligned faces touch are joined if
       - either face is Weld, or one is Studs and the other Inlet ("tight":
         faces within 0.01 studs and 0.01 rad), or
       - either face is Glue ("loose": 0.05), or
       - either face is a Hinge/Motor (treated as rigid here for now),
       and the faces overlap by more than 0.35 studs.
    2. Joined parts form assemblies. An assembly with an anchored part never
       moves; every other assembly becomes one rigid body.
    3. Bodies fall with Roblox gravity, collide with the static world, each
       other and the character (corner points against shapes), and are
       solved with sequential impulses. Resting bodies go to sleep. Bodies
       that fall below -500 are removed, as in Roblox.
    4. With several threads (threadsUse), contacts are found for many bodies
       at once, and the solver takes the touching pairs in groups ("colours")
       in which no body appears twice, sharing each group out.
*/

#ifndef _PHYSICS_H_
#define _PHYSICS_H_

#include <math.h>
#include <string.h>
#include <vector>
#include <unordered_map>
#include <algorithm>

#include "threads.h"

#define PHYS_GRAVITY        196.2f
#if defined(OB_SERVER)   // fewer, longer steps than the desktop: the server only needs to be as good as a client
#define PHYS_STEP           (1.0f / 60.0f)
#define PHYS_MAX_STEPS      8
#define PHYS_ITERATIONS     8
#elif defined(OB_GLES)
// N900: a 600 MHz CPU. Fewer, larger steps and fewer solver passes.
#define PHYS_STEP           (1.0f / 60.0f)
#define PHYS_MAX_STEPS      2
#define PHYS_ITERATIONS     5
#else
#define PHYS_STEP           (1.0f / 120.0f)
#define PHYS_MAX_STEPS      4
#define PHYS_ITERATIONS     10
#endif
#define PHYS_FRICTION       0.3f        // Roblox default Friction
#define PHYS_ELASTICITY     0.3f
#define PHYS_SLOP           0.02f
#define PHYS_BAUMGARTE      0.15f
#define PHYS_SLEEP_SPEED    0.5f
#define PHYS_SLEEP_TIME     0.5f
#define PHYS_FALLEN_HEIGHT  -500.0f
// Anchored parts with a Velocity drag what rests on them. Old places use huge
// values (1000 and more) for fast rivers; the drag speed is limited to this.
#define PHYS_CONVEYOR_MAX   24.0f
#define PHYS_WAKE_SPEED     1.0f        // a sleeping body only wakes when hit faster than this
#ifdef OB_GLES
#define PHYS_ACTIVE_RADIUS  200.0f      // N900: loose parts further from the player pause
#define PHYS_MAX_AWAKE      40          // handhelds: beyond this, the furthest loose parts pause
#else
#define PHYS_ACTIVE_RADIUS  0.0f        // 0 = simulate everything
#define PHYS_MAX_AWAKE      0           // 0 = no limit
#endif
#define PHYS_JITTER_TIME    1.0f        // seconds
#define PHYS_JITTER_DIST    0.5f        // studs
#define PHYS_BOUNCE_SPEED   10.0f       // impacts faster than this bounce
#define PHYS_LIN_DAMPING    0.05f       // per second
#define PHYS_ANG_DAMPING    0.6f        // per second (rolling resistance for balls)
#define PHYS_PAIR_CONTACTS  4           // contact points kept per touching pair

struct M3 {
    float m[3][3];  // m[row][col]
};
static inline M3 m3zero() { M3 r; memset(&r, 0, sizeof(r)); return r; }
static inline M3 m3ident() { M3 r = m3zero(); r.m[0][0] = r.m[1][1] = r.m[2][2] = 1; return r; }
static inline V3 m3mul(const M3 &a, V3 v) {
    return v3(a.m[0][0]*v.x + a.m[0][1]*v.y + a.m[0][2]*v.z,
              a.m[1][0]*v.x + a.m[1][1]*v.y + a.m[1][2]*v.z,
              a.m[2][0]*v.x + a.m[2][1]*v.y + a.m[2][2]*v.z);
}
static inline V3 m3mulT(const M3 &a, V3 v) {
    return v3(a.m[0][0]*v.x + a.m[1][0]*v.y + a.m[2][0]*v.z,
              a.m[0][1]*v.x + a.m[1][1]*v.y + a.m[2][1]*v.z,
              a.m[0][2]*v.x + a.m[1][2]*v.y + a.m[2][2]*v.z);
}
static inline M3 m3mulm(const M3 &a, const M3 &b) {
    M3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r.m[i][j] = a.m[i][0]*b.m[0][j] + a.m[i][1]*b.m[1][j] + a.m[i][2]*b.m[2][j];
    return r;
}
static inline M3 m3transpose(const M3 &a) {
    M3 r;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[i][j] = a.m[j][i];
    return r;
}
static M3 m3inverse(const M3 &a) {
    const float (*m)[3] = a.m;
    float det = m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1]) - m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])
              + m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
    M3 r = m3zero();
    if (fabsf(det) < 1e-12f) return r;
    float id = 1.0f / det;
    r.m[0][0] =  (m[1][1]*m[2][2]-m[1][2]*m[2][1])*id;
    r.m[0][1] = -(m[0][1]*m[2][2]-m[0][2]*m[2][1])*id;
    r.m[0][2] =  (m[0][1]*m[1][2]-m[0][2]*m[1][1])*id;
    r.m[1][0] = -(m[1][0]*m[2][2]-m[1][2]*m[2][0])*id;
    r.m[1][1] =  (m[0][0]*m[2][2]-m[0][2]*m[2][0])*id;
    r.m[1][2] = -(m[0][0]*m[1][2]-m[0][2]*m[1][0])*id;
    r.m[2][0] =  (m[1][0]*m[2][1]-m[1][1]*m[2][0])*id;
    r.m[2][1] = -(m[0][0]*m[2][1]-m[0][1]*m[2][0])*id;
    r.m[2][2] =  (m[0][0]*m[1][1]-m[0][1]*m[1][0])*id;
    return r;
}
static inline M3 m3fromCFrame(const CFrame &cf) {
    M3 r;
    r.m[0][0] = cf.R00; r.m[0][1] = cf.R01; r.m[0][2] = cf.R02;
    r.m[1][0] = cf.R10; r.m[1][1] = cf.R11; r.m[1][2] = cf.R12;
    r.m[2][0] = cf.R20; r.m[2][1] = cf.R21; r.m[2][2] = cf.R22;
    return r;
}
static inline void m3toCFrame(const M3 &r, V3 p, CFrame &cf) {
    cf.R00 = r.m[0][0]; cf.R01 = r.m[0][1]; cf.R02 = r.m[0][2];
    cf.R10 = r.m[1][0]; cf.R11 = r.m[1][1]; cf.R12 = r.m[1][2];
    cf.R20 = r.m[2][0]; cf.R21 = r.m[2][1]; cf.R22 = r.m[2][2];
    cf.X = p.x; cf.Y = p.y; cf.Z = p.z;
}
static void m3orthonormalize(M3 &r) {
    V3 x = v3(r.m[0][0], r.m[1][0], r.m[2][0]);
    V3 y = v3(r.m[0][1], r.m[1][1], r.m[2][1]);
    x = v3norm(x);
    y = v3norm(v3sub(y, v3mul(x, v3dot(x, y))));
    V3 z = v3cross(x, y);
    r.m[0][0] = x.x; r.m[1][0] = x.y; r.m[2][0] = x.z;
    r.m[0][1] = y.x; r.m[1][1] = y.y; r.m[2][1] = y.z;
    r.m[0][2] = z.x; r.m[1][2] = z.y; r.m[2][2] = z.z;
}

// ---------------------------------------------------------------------------
// Joints and assemblies

static V3 partAxis(const Part *p, int i) {
    const CFrame &c = p->cf;
    if (i == 0) return v3(c.R00, c.R10, c.R20);
    if (i == 1) return v3(c.R01, c.R11, c.R21);
    return v3(c.R02, c.R12, c.R22);
}
static float partHalf(const Part *p, int i) {
    return fabsf(i == 0 ? p->scale.x : i == 1 ? p->scale.y : p->scale.z) * 0.5f;
}
// FaceId -> (axis, sign)
static inline int faceAxis(int f) { return f % 3; }
static inline float faceSign(int f) { return f < 3 ? 1.0f : -1.0f; }

// Every axis of b lines up with some axis of a within angleMax radians.
static bool fuzzyAxisAligned(const Part *a, const Part *b, float angleMax) {
    float cosMin = cosf(angleMax);
    for (int i = 0; i < 3; i++) {
        V3 bi = partAxis(b, i);
        bool ok = false;
        for (int j = 0; j < 3 && !ok; j++) ok = fabsf(v3dot(bi, partAxis(a, j))) >= cosMin;
        if (!ok) return false;
    }
    return true;
}

// Can face f0 of a and face f1 of b be joined with these tolerances?
static bool facesJoin(const Part *a, int f0, const Part *b, int f1, float angleMax, float planarMax) {
    if (!fuzzyAxisAligned(a, b, angleMax)) return false;
    int ax0 = faceAxis(f0), ax1 = faceAxis(f1);
    V3 n0 = v3mul(partAxis(a, ax0), faceSign(f0));
    V3 c0 = v3add(v3(a->cf.X, a->cf.Y, a->cf.Z), v3mul(n0, partHalf(a, ax0)));
    V3 n1 = v3mul(partAxis(b, ax1), faceSign(f1));
    V3 c1 = v3add(v3(b->cf.X, b->cf.Y, b->cf.Z), v3mul(n1, partHalf(b, ax1)));

    // Faces in the same plane (within planarMax)
    if (fabsf(v3dot(n0, v3sub(c1, c0))) > planarMax) return false;

    // Overlap of the two face rectangles along the face's two in-plane axes
    for (int k = 0; k < 3; k++) {
        if (k == ax0) continue;
        V3 u = partAxis(a, k);
        float e0 = partHalf(a, k);
        float e1 = 0;
        for (int j = 0; j < 3; j++) e1 += fabsf(v3dot(u, partAxis(b, j))) * partHalf(b, j) * (j == ax1 ? 0.0f : 1.0f);
        float d = v3dot(u, v3sub(c1, c0));
        float overlap = fminf(e0, d + e1) - fmaxf(-e0, d - e1);
        if (overlap <= 0.35f) return false;
    }
    return true;
}

// JointBuilder::canJoin
static bool partsJoin(const Part *a, const Part *b) {
    for (int f0 = 0; f0 < 6; f0++) {
        V3 n = v3mul(partAxis(a, faceAxis(f0)), -faceSign(f0));     // facing the other part
        // getClosestObjectNormalId(n, b)
        int f1 = 0;
        float best = -2;
        for (int f = 0; f < 6; f++) {
            float d = v3dot(v3mul(partAxis(b, faceAxis(f)), faceSign(f)), n);
            if (d > best) { best = d; f1 = f; }
        }
        int t0 = a->surface[f0], t1 = b->surface[f1];
        if ((t0 >= SURF_ROTATE || t1 >= SURF_ROTATE) && facesJoin(a, f0, b, f1, 0.025f, 0.01f)) return true;
        if ((t0 == SURF_WELD || t1 == SURF_WELD) && facesJoin(a, f0, b, f1, 0.01f, 0.01f)) return true;
        if (((t0 == SURF_STUDS && t1 == SURF_INLET) || (t0 == SURF_INLET && t1 == SURF_STUDS)) &&
            facesJoin(a, f0, b, f1, 0.01f, 0.01f)) return true;
        if ((t0 == SURF_GLUE || t1 == SURF_GLUE) && facesJoin(a, f0, b, f1, 0.05f, 0.05f)) return true;
    }
    return false;
}

// The axis-aligned box around a part (a little larger).
static void partBounds(Part *p, float lo[3], float hi[3]) {
    float c[3] = {p->cf.X, p->cf.Y, p->cf.Z}, e[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        V3 a = partAxis(p, k);
        float h = partHalf(p, k);
        e[0] += fabsf(a.x) * h; e[1] += fabsf(a.y) * h; e[2] += fabsf(a.z) * h;
    }
    for (int i = 0; i < 3; i++) { lo[i] = c[i] - e[i] - 0.05f; hi[i] = c[i] + e[i] + 0.05f; }
}

// ---------------------------------------------------------------------------
// Bodies

struct BodyPart {
    Part *part;
    M3 localR;      // part rotation in the body frame
    V3 localP;      // part centre in the body frame
};

struct Body {
    std::vector<BodyPart> parts;
    V3 pos;             // centre of mass
    M3 R;               // body rotation
    V3 vel, angVel;
    float invMass;
    M3 invInertiaLocal;
    M3 invInertiaWorld;
    float bound;        // radius around pos containing every part
    bool asleep = false;
    bool frozen = false;    // paused: too far from the player (PHYS_ACTIVE_RADIUS)
    float sleepTimer = 0;
    bool removed = false;
    int shapeFirst = 0, shapeCount = 0;     // this body's shapes in collideWorld.dynamic
    V3 restPos;                             // where it was at the start of the jitter check
    float restTimer = 0;
};

struct Contact {
    int a, b;           // body indexes (b = -1: static world)
    V3 p, n;            // point and normal (pushes a along n)
    float depth;
    float jn, jt1, jt2; // accumulated impulses
    V3 t1, t2;
    float bias;
    V3 surface;             // velocity of the static surface touched (conveyors)
    // Worked out once a step: along the normal and the two tangents, the mass
    // the contact feels and how a unit impulse spins each body
    float mass[3];
    V3 spinA[3], spinB[3];
};

struct PhysicsWorld {
    std::vector<Body> bodies;
    std::vector<Contact> contacts;
    float accumulator = 0;
    int jointCount = 0;
    std::unordered_map<Part*, std::vector<Part*> > joints;
};

static PhysicsWorld physics;
// Loose parts further than this from physicsFocus pause (0: none do)
static float physicsActiveRadius = PHYS_ACTIVE_RADIUS;
static int physicsMaxSteps = PHYS_MAX_STEPS;    // in one frame, before time is dropped
static double physicsRan = 0;                   // seconds simulated, ever
#define PHYS_FOLLOW_PARTS 24    // online handhelds: parts simulated at once
// At most this many assemblies are simulated at once (0 = no limit); the rest
// pause. Online they follow the server instead: carried along at the velocity
// it last sent, with no collisions.
static int physicsMaxAwake = PHYS_MAX_AWAKE;
static bool physicsFollow = false;
static double physicsSeconds = 0;       // time spent, for OB_PROFILE
static V3 physicsFocus = {0, 0, 0};     // the player: bodies near it are simulated

static inline bool bodyIdle(const Body &b) { return b.asleep || b.frozen; }
static inline bool bodyMovingFast(const Body &b) {
    return v3len(b.vel) > PHYS_WAKE_SPEED || v3len(b.angVel) > PHYS_WAKE_SPEED;
}

static void physicsCollectParts(Node *n, std::vector<Part*> &out) {
    if (Part *p = dynamic_cast<Part*>(n)) out.push_back(p);
    for (size_t i = 0; i < n->children.size(); i++) physicsCollectParts(n->children[i], out);
}

static void bodyUpdateWorldInertia(Body &b) {
    b.invInertiaWorld = m3mulm(m3mulm(b.R, b.invInertiaLocal), m3transpose(b.R));
}

// Which parts touch which: pairs near each other in an 8-stud grid. Tests every
// pair with at least one part marked in `fresh` (all pairs when fresh is empty)
// and records the joints.
static void physicsJoin(const std::vector<Part*> &parts, const std::vector<char> &fresh) {
    int n = (int)parts.size();
    std::vector<V3> lo(n), hi(n);
    std::vector<int> cx0(n), cz0(n);
    std::unordered_map<long long, std::vector<int> > grid;
    std::vector<int> huge;      // parts covering too many cells: checked against every part
    std::vector<char> isHuge(n, 0);
    const float cell = 8.0f;
    for (int i = 0; i < n; i++) {
        Part *p = parts[i];
        V3 c = v3(p->cf.X, p->cf.Y, p->cf.Z);
        V3 e = v3(0, 0, 0);
        for (int k = 0; k < 3; k++) {
            V3 a = partAxis(p, k);
            float h = partHalf(p, k) + 0.05f;
            e = v3add(e, v3(fabsf(a.x) * h, fabsf(a.y) * h, fabsf(a.z) * h));
        }
        lo[i] = v3sub(c, e);
        hi[i] = v3add(c, e);
        int x0 = (int)floorf(lo[i].x / cell), x1 = (int)floorf(hi[i].x / cell);
        int z0 = (int)floorf(lo[i].z / cell), z1 = (int)floorf(hi[i].z / cell);
        cx0[i] = x0; cz0[i] = z0;
        if ((long long)(x1 - x0 + 1) * (z1 - z0 + 1) > 256) { huge.push_back(i); isHuge[i] = 1; continue; }
        for (int x = x0; x <= x1; x++)
            for (int z = z0; z <= z1; z++)
                grid[((long long)x << 32) ^ (unsigned int)z].push_back(i);
    }
    auto tryJoin = [&](int a, int b) {
        if (!fresh.empty() && !fresh[a] && !fresh[b]) return;
        if (lo[a].x > hi[b].x || lo[b].x > hi[a].x || lo[a].y > hi[b].y || lo[b].y > hi[a].y ||
            lo[a].z > hi[b].z || lo[b].z > hi[a].z) return;
        if (partsJoin(parts[a], parts[b]) || partsJoin(parts[b], parts[a])) {
            physics.joints[parts[a]].push_back(parts[b]);
            physics.joints[parts[b]].push_back(parts[a]);
            physics.jointCount++;
        }
    };
    for (std::unordered_map<long long, std::vector<int> >::iterator it = grid.begin(); it != grid.end(); ++it) {
        std::vector<int> &v = it->second;
        int x = (int)(it->first >> 32), z = (int)(unsigned int)it->first;
        for (size_t i = 0; i < v.size(); i++)
            for (size_t j = i + 1; j < v.size(); j++) {
                // Each pair once: in the first cell the two share
                int a = v[i], b = v[j];
                if (x != (cx0[a] > cx0[b] ? cx0[a] : cx0[b]) || z != (cz0[a] > cz0[b] ? cz0[a] : cz0[b])) continue;
                tryJoin(a, b);
            }
    }
    for (size_t h = 0; h < huge.size(); h++)
        for (int i = 0; i < n; i++)
            if (i != huge[h] && (!isHuge[i] || i > huge[h])) tryJoin(huge[h], i);
}

// One rigid body from the joined parts of a free assembly.
static void physicsMakeBody(const std::vector<Part*> &g) {
    Body body;
    // Mass and centre of mass (density 1)
    float mass = 0;
    V3 com = v3(0, 0, 0);
    for (size_t i = 0; i < g.size(); i++) {
        Part *p = g[i];
        float m = fmaxf(fabsf(p->scale.x * p->scale.y * p->scale.z), 0.01f);
        mass += m;
        com = v3add(com, v3mul(v3(p->cf.X, p->cf.Y, p->cf.Z), m));
    }
    com = v3mul(com, 1.0f / mass);
    body.pos = com;
    body.R = m3ident();
    body.vel = body.angVel = v3(0, 0, 0);
    body.invMass = 1.0f / mass;

    // Inertia tensor about the centre of mass (box per part, parallel axis)
    M3 I = m3zero();
    body.bound = 0;
    for (size_t i = 0; i < g.size(); i++) {
        Part *p = g[i];
        p->simulated = true;
        float m = fmaxf(fabsf(p->scale.x * p->scale.y * p->scale.z), 0.01f);
        float sx = p->scale.x * p->scale.x, sy = p->scale.y * p->scale.y, sz = p->scale.z * p->scale.z;
        M3 Ib = m3zero();
        Ib.m[0][0] = m * (sy + sz) / 12; Ib.m[1][1] = m * (sx + sz) / 12; Ib.m[2][2] = m * (sx + sy) / 12;
        M3 Rp = m3fromCFrame(p->cf);
        M3 Iw = m3mulm(m3mulm(Rp, Ib), m3transpose(Rp));
        V3 r = v3sub(v3(p->cf.X, p->cf.Y, p->cf.Z), com);
        float rr = v3dot(r, r);
        float rv[3] = {r.x, r.y, r.z};
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                I.m[a][b] += Iw.m[a][b] + m * ((a == b ? rr : 0) - rv[a] * rv[b]);

        BodyPart bp;
        bp.part = p;
        bp.localR = Rp;
        bp.localP = r;
        body.parts.push_back(bp);
        float reach = v3len(r) + sqrtf(sx + sy + sz) * 0.5f;
        if (reach > body.bound) body.bound = reach;
    }
    body.invInertiaLocal = m3inverse(I);
    body.restPos = body.pos;
    bodyUpdateWorldInertia(body);
    physics.bodies.push_back(body);
}

// The connected assemblies among `seeds` (following joints).
static void physicsAssemblies(const std::vector<Part*> &seeds, std::vector<std::vector<Part*> > &out) {
    std::unordered_map<Part*, char> seen;
    for (size_t s = 0; s < seeds.size(); s++) {
        if (seen.count(seeds[s])) continue;
        seen[seeds[s]] = 1;
        std::vector<Part*> g(1, seeds[s]);
        for (size_t i = 0; i < g.size(); i++) {
            std::unordered_map<Part*, std::vector<Part*> >::iterator it = physics.joints.find(g[i]);
            if (it == physics.joints.end()) continue;
            for (size_t k = 0; k < it->second.size(); k++) {
                Part *q = it->second[k];
                if (!seen.count(q)) { seen[q] = 1; g.push_back(q); }
            }
        }
        out.push_back(g);
    }
}

static bool physicsAnchored(const std::vector<Part*> &g) {
    for (size_t i = 0; i < g.size(); i++) if (g[i]->anchored) return true;
    return false;
}

// Build joints and bodies. Marks the parts of free assemblies as simulated;
// call before collideBuild() and batchBuild() so those skip them.
// The place's joint objects (welds): hold their two parts together. With a set
// of parts, only the joints that touch it.
static Node *physicsRoot = nullptr;
static void physicsWeld(const std::unordered_map<Part*, char> *only) {
    if (!physicsRoot) return;
    std::vector<Node*> look(1, physicsRoot);
    std::vector<JointNode*> welds;
    while (!look.empty()) {
        Node *n = look.back();
        look.pop_back();
        if (JointNode *j = dynamic_cast<JointNode*>(n)) welds.push_back(j);
        look.insert(look.end(), n->children.begin(), n->children.end());
    }
    for (size_t i = 0; i < welds.size(); i++) {
        Part *a = dynamic_cast<Part*>(welds[i]->part0), *b = dynamic_cast<Part*>(welds[i]->part1);
        if (!a || !b || a == b || (only && !only->count(a) && !only->count(b))) continue;
        bool both = true;                   // a part taken out of the world is not held
        for (int k = 0; k < 2 && both; k++) {
            Node *n = k ? (Node*)b : (Node*)a;
            while (n && n != physicsRoot) n = n->parent;
            both = n != nullptr;
        }
        if (!both) continue;
        std::vector<Part*> &v = physics.joints[a];
        if (std::find(v.begin(), v.end(), b) != v.end()) continue;
        v.push_back(b);
        physics.joints[b].push_back(a);
        physics.jointCount++;
    }
}

static void physicsBuild(Node *dataModel) {
    physics = PhysicsWorld();
    physicsRoot = dataModel;
    std::vector<Part*> parts;
    if (dataModel) physicsCollectParts(dataModel, parts);
    physicsJoin(parts, std::vector<char>());
    physicsWeld(nullptr);

    std::vector<std::vector<Part*> > groups;
    physicsAssemblies(parts, groups);
    int simulatedParts = 0;
    for (size_t i = 0; i < groups.size(); i++) {
        if (physicsAnchored(groups[i])) continue;
        physicsMakeBody(groups[i]);
        simulatedParts += (int)groups[i].size();
    }
    print_message("Physics: %d parts, %d joints, %d moving bodies (%d parts).\n",
        (int)parts.size(), physics.jointCount, (int)physics.bodies.size(), simulatedParts);
}

// Remove every joint of a part; the parts it was joined to are added to seeds.
static void physicsBreakJoints(Part *p, std::vector<Part*> &seeds) {
    std::unordered_map<Part*, std::vector<Part*> >::iterator it = physics.joints.find(p);
    if (it == physics.joints.end()) return;
    for (size_t k = 0; k < it->second.size(); k++) {
        Part *q = it->second[k];
        std::vector<Part*> &v = physics.joints[q];
        v.erase(std::remove(v.begin(), v.end(), p), v.end());
        seeds.push_back(q);
        physics.jointCount--;
    }
    physics.joints.erase(p);
}

static Body *physicsBodyOf(Part *p) {
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        if (physics.bodies[i].removed) continue;
        for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
            if (physics.bodies[i].parts[k].part == p) return &physics.bodies[i];
    }
    return nullptr;
}


// Write each body's parts back to their CFrames and rebuild the dynamic shapes.
static void physicsSyncParts() {
    collideWorld.dynamic.clear();
    for (size_t bi = 0; bi < physics.bodies.size(); bi++) {
        Body &b = physics.bodies[bi];
        b.shapeFirst = (int)collideWorld.dynamic.size();
        b.shapeCount = 0;
        if (b.removed) continue;
        for (size_t i = 0; i < b.parts.size(); i++) {
            BodyPart &bp = b.parts[i];
            M3 R = m3mulm(b.R, bp.localR);
            V3 p = v3add(b.pos, m3mul(b.R, bp.localP));
            m3toCFrame(R, p, bp.part->cf);
            if (bp.part->canCollide) {
                CollideShape s;
                collideShapeFromPart(s, bp.part, bp.part->cf);
                s.body = (int)bi;
                collideWorld.dynamic.push_back(s);
                b.shapeCount++;
            }
        }
    }
}

// Contacts for the shape pair being tested, reduced before they are kept.
// Each thread finding contacts has one.
struct PairContacts {
    Contact c[16];
    int count = 0;
    std::vector<Contact> *out = nullptr;
    std::vector<int> nearby, stamp;
    int stampNow = 0;
};
static PairContacts pairWork[THREADS_MOST];

// How a static part's surface moves.
static V3 physicsSurfaceVelocity(const Part *p) {
    if (!p || !p->anchored) return v3(0, 0, 0);
    V3 v = v3(p->velocity.x, p->velocity.y, p->velocity.z);
    float big = fmaxf(fabsf(v.x), fmaxf(fabsf(v.y), fabsf(v.z)));
    if (!(big > 1e-3f) || !(big < 1e30f)) return v3(0, 0, 0);
    if (big > PHYS_CONVEYOR_MAX) v = v3mul(v3norm(v3mul(v, 1.0f / big)), PHYS_CONVEYOR_MAX);
    return v;
}

static void physicsAddContact(PairContacts &w, int a, int b, V3 p, V3 n, float depth, V3 surface) {
    if (w.count >= 16) return;
    Contact &c = w.c[w.count++];
    c.a = a; c.b = b; c.p = p; c.n = n; c.depth = depth;
    c.jn = c.jt1 = c.jt2 = 0;
    c.surface = surface;
}

// Keep the deepest point, then the points furthest from those already kept.
static void physicsFlushPair(PairContacts &w) {
    if (w.count <= PHYS_PAIR_CONTACTS) {
        for (int i = 0; i < w.count; i++) w.out->push_back(w.c[i]);
        w.count = 0;
        return;
    }
    bool used[16] = {false};
    int kept[PHYS_PAIR_CONTACTS], nk = 0;
    int best = 0;
    for (int i = 1; i < w.count; i++) if (w.c[i].depth > w.c[best].depth) best = i;
    kept[nk++] = best; used[best] = true;
    while (nk < PHYS_PAIR_CONTACTS) {
        int pick = -1;
        float pickDist = 0.01f;
        for (int i = 0; i < w.count; i++) {
            if (used[i]) continue;
            float dmin = 1e30f;
            for (int k = 0; k < nk; k++) {
                V3 d = v3sub(w.c[i].p, w.c[kept[k]].p);
                dmin = fminf(dmin, v3dot(d, d));
            }
            if (dmin > pickDist) { pickDist = dmin; pick = i; }
        }
        if (pick < 0) break;
        kept[nk++] = pick; used[pick] = true;
    }
    for (int k = 0; k < nk; k++) w.out->push_back(w.c[kept[k]]);
    w.count = 0;
}

// Contacts between shape s (of body a) and other shape o (body o.body or static).
static void physicsCollideShapes(PairContacts &w, int a, const CollideShape &s, const CollideShape &o) {
    if (s.lo[0] > o.hi[0] || o.lo[0] > s.hi[0] || s.lo[1] > o.hi[1] || o.lo[1] > s.hi[1] ||
        s.lo[2] > o.hi[2] || o.lo[2] > s.hi[2]) return;
    V3 n; float depth;
    V3 surface = o.body < 0 ? physicsSurfaceVelocity(o.part) : v3(0, 0, 0);
    if (s.kind == CK_SPHERE) {
        if (collideSphere(o, s.c, s.h[0], &n, &depth))
            physicsAddContact(w, a, o.body, v3sub(s.c, v3mul(n, s.h[0] - depth * 0.5f)), n, depth, surface);
        physicsFlushPair(w);
        return;
    }
    for (int i = 0; i < s.cornerCount; i++)
        if (collideSphere(o, s.corners[i], 0.02f, &n, &depth)) physicsAddContact(w, a, o.body, s.corners[i], n, depth, surface);
    // And the other shape's corners inside this one (a small post under a plank)
    for (int i = 0; i < o.cornerCount; i++)
        if (collideSphere(s, o.corners[i], 0.02f, &n, &depth)) physicsAddContact(w, a, o.body, o.corners[i], v3mul(n, -1), depth, surface);
    physicsFlushPair(w);
}

// The pairs of bodies whose bounding spheres meet (one at least awake): for
// body a, the later ones, in order, from other[first[a]] to other[first[a + 1]]
static struct {
    std::vector<std::pair<float, int> > along;      // start along the sweep axis, body
    std::vector<std::pair<int, int> > pairs;
    std::vector<int> first, other, fill;
} physicsNear;

// Sweeping along the axis the bodies are most spread out on, so that each is
// only compared with those beside it.
static void physicsFindNear() {
    std::vector<Body> &bodies = physics.bodies;
    int n = (int)bodies.size(), live = 0;
    double sum[3] = {0, 0, 0}, squares[3] = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        if (bodies[i].removed) continue;
        const float *p = &bodies[i].pos.x;
        for (int k = 0; k < 3; k++) { sum[k] += p[k]; squares[k] += (double)p[k] * p[k]; }
        live++;
    }
    int axis = 0;
    double widest = -1;
    for (int k = 0; k < 3 && live; k++) {
        double spread = squares[k] / live - (sum[k] / live) * (sum[k] / live);
        if (spread > widest) { widest = spread; axis = k; }
    }
    physicsNear.along.clear();
    for (int i = 0; i < n; i++)
        if (!bodies[i].removed) physicsNear.along.push_back(std::make_pair((&bodies[i].pos.x)[axis] - bodies[i].bound, i));
    std::sort(physicsNear.along.begin(), physicsNear.along.end());
    physicsNear.pairs.clear();
    physicsNear.first.assign(n + 1, 0);
    for (size_t i = 0; i < physicsNear.along.size(); i++) {
        int a = physicsNear.along[i].second;
        const Body &A = bodies[a];
        float end = (&A.pos.x)[axis] + A.bound;
        bool idle = bodyIdle(A);
        for (size_t j = i + 1; j < physicsNear.along.size() && physicsNear.along[j].first <= end; j++) {
            int b = physicsNear.along[j].second;
            const Body &B = bodies[b];
            V3 d = v3sub(A.pos, B.pos);
            float r = A.bound + B.bound;
            if (v3dot(d, d) > r * r || (idle && bodyIdle(B))) continue;
            physicsNear.pairs.push_back(a < b ? std::make_pair(a, b) : std::make_pair(b, a));
            physicsNear.first[(a < b ? a : b) + 1]++;
        }
    }
    for (int i = 0; i < n; i++) physicsNear.first[i + 1] += physicsNear.first[i];
    physicsNear.other.resize(physicsNear.pairs.size());
    physicsNear.fill.assign(physicsNear.first.begin(), physicsNear.first.end());
    for (size_t k = 0; k < physicsNear.pairs.size(); k++)
        physicsNear.other[physicsNear.fill[physicsNear.pairs[k].first]++] = physicsNear.pairs[k].second;
    for (int i = 0; i < n; i++)
        std::sort(physicsNear.other.begin() + physicsNear.first[i], physicsNear.other.begin() + physicsNear.first[i + 1]);
}

// The contacts of body ai: with the static world, and with the bodies after it.
static void physicsBodyContacts(PairContacts &w, size_t ai) {
    std::vector<CollideShape> &dyn = collideWorld.dynamic;
    std::vector<Body> &bodies = physics.bodies;
    Body &A = bodies[ai];
    if (A.removed) return;

    // Against the static world (awake bodies only)
    if (!bodyIdle(A)) {
        for (int i = 0; i < A.shapeCount; i++) {
            const CollideShape &s = dyn[A.shapeFirst + i];
            collideQueryWith(s.c, s.bound, w.nearby, w.stamp, w.stampNow);
            for (size_t k = 0; k < w.nearby.size(); k++)
                physicsCollideShapes(w, (int)ai, s, collideWorld.shapes[w.nearby[k]]);
            for (size_t k = 0; k < collideWorld.scripted.size(); k++)       // parts scripts are moving
                physicsCollideShapes(w, (int)ai, s, collideWorld.scripted[k]);
        }
    }
    // Against other bodies
    for (int k = physicsNear.first[ai]; k < physicsNear.first[ai + 1]; k++) {
        int bi = physicsNear.other[k];
        Body &B = bodies[bi];
        for (int i = 0; i < A.shapeCount; i++)
            for (int j = 0; j < B.shapeCount; j++)
                physicsCollideShapes(w, (int)ai, dyn[A.shapeFirst + i], dyn[B.shapeFirst + j]);
    }
}

#define PHYS_CHUNK 8        // bodies a thread takes at a time

static std::vector<std::vector<Contact> > physicsFound;     // by chunk, so the order stays

static void physicsContactJob(void *, int thread, int begin, int end) {
    PairContacts &w = pairWork[thread];
    for (int chunk = begin; chunk < end; chunk++) {
        w.out = &physicsFound[chunk];
        w.out->clear();
        size_t last = (size_t)(chunk + 1) * PHYS_CHUNK;
        if (last > physics.bodies.size()) last = physics.bodies.size();
        for (size_t ai = (size_t)chunk * PHYS_CHUNK; ai < last; ai++) physicsBodyContacts(w, ai);
    }
}

static void physicsFindContacts() {
    physics.contacts.clear();
    physicsFindNear();
    if (threadsCount() <= 1 || physics.bodies.size() < PHYS_CHUNK * 4) {
        pairWork[0].out = &physics.contacts;
        for (size_t ai = 0; ai < physics.bodies.size(); ai++) physicsBodyContacts(pairWork[0], ai);
        return;
    }
    int chunks = (int)((physics.bodies.size() + PHYS_CHUNK - 1) / PHYS_CHUNK);
    if ((int)physicsFound.size() < chunks) physicsFound.resize(chunks);
    threadsFor(chunks, 1, physicsContactJob, nullptr);
    for (int i = 0; i < chunks; i++)
        physics.contacts.insert(physics.contacts.end(), physicsFound[i].begin(), physicsFound[i].end());
}

static inline V3 bodyPointVel(const Body &b, V3 r) { return v3add(b.vel, v3cross(b.angVel, r)); }

static void bodyApplyImpulse(Body &b, V3 r, V3 j) {
    b.vel = v3add(b.vel, v3mul(j, b.invMass));
    b.angVel = v3add(b.angVel, m3mul(b.invInertiaWorld, v3cross(r, j)));
}

// The bias, tangents, masses and spins of contacts begin..end
static void physicsPrepare(float dt, int begin, int end) {
    for (int i = begin; i < end; i++) {
        Contact &c = physics.contacts[i];
        Body *A = &physics.bodies[c.a];
        Body *B = c.b >= 0 ? &physics.bodies[c.b] : nullptr;
        V3 ra = v3sub(c.p, A->pos), rb = B ? v3sub(c.p, B->pos) : v3(0, 0, 0);
        V3 rel = v3sub(bodyPointVel(*A, ra), B ? bodyPointVel(*B, rb) : v3(0, 0, 0));
        float vn = v3dot(rel, c.n);
        c.bias = PHYS_BAUMGARTE / dt * fmaxf(c.depth - PHYS_SLOP, 0.0f);
        if (vn < -PHYS_BOUNCE_SPEED) c.bias = fmaxf(c.bias, -PHYS_ELASTICITY * vn);
        V3 helper = fabsf(c.n.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0);
        c.t1 = v3norm(v3cross(c.n, helper));
        c.t2 = v3cross(c.n, c.t1);
        for (int d = 0; d < 3; d++) {
            V3 n = d == 0 ? c.n : d == 1 ? c.t1 : c.t2;
            c.spinA[d] = m3mul(A->invInertiaWorld, v3cross(ra, n));
            float k = A->invMass + v3dot(n, v3cross(c.spinA[d], ra));
            if (B) {
                c.spinB[d] = m3mul(B->invInertiaWorld, v3cross(rb, n));
                k += B->invMass + v3dot(n, v3cross(c.spinB[d], rb));
            }
            c.mass[d] = k > 1e-9f ? 1.0f / k : 0;
        }
    }
}

// One pass over one contact: the normal impulse, then friction.
static inline void physicsSolveContact(Contact &c) {
    Body *A = &physics.bodies[c.a];
    Body *B = c.b >= 0 ? &physics.bodies[c.b] : nullptr;
    if (bodyIdle(*A) && (!B || bodyIdle(*B))) return;
    V3 ra = v3sub(c.p, A->pos), rb = B ? v3sub(c.p, B->pos) : v3(0, 0, 0);
    for (int d = 0; d < 3; d++) {
        V3 n = d == 0 ? c.n : d == 1 ? c.t1 : c.t2;
        V3 rel = v3sub(bodyPointVel(*A, ra), B ? bodyPointVel(*B, rb) : v3(0, 0, 0));
        float j;
        if (d == 0) {               // Normal
            j = c.mass[0] * (c.bias - v3dot(rel, n));
            float old = c.jn;
            c.jn = fmaxf(old + j, 0.0f);
            j = c.jn - old;
        } else {                    // Friction (two tangents, clamped by the normal impulse)
            float &acc = d == 1 ? c.jt1 : c.jt2;
            j = -c.mass[d] * v3dot(v3sub(rel, c.surface), n);
            float maxF = PHYS_FRICTION * c.jn, old = acc;
            acc = fmaxf(-maxF, fminf(old + j, maxF));
            j = acc - old;
        }
        A->vel = v3add(A->vel, v3mul(n, j * A->invMass));
        A->angVel = v3add(A->angVel, v3mul(c.spinA[d], j));
        if (B) {
            B->vel = v3sub(B->vel, v3mul(n, j * B->invMass));
            B->angVel = v3sub(B->angVel, v3mul(c.spinB[d], j));
        }
    }
}

#define PHYS_COLOURS      64        // the last is for pairs no other colour takes: solved in turn
#define PHYS_SHARE_FROM   256       // contacts, below which threads aren't worth waking

// The touching pairs (runs of contacts), grouped so no body is twice in a group
static struct {
    std::vector<std::pair<int, int> > pairs[PHYS_COLOURS];      // first contact, count
    std::vector<unsigned long long> used;                       // colours each body is in
    std::vector<Contact> sorted;
    std::vector<std::pair<int, std::pair<int, int> > > moves;   // new place, old run
    float dt;
} physicsColours;

static void physicsMoveJob(void *, int, int begin, int end) {
    for (int i = begin; i < end; i++) {
        const std::pair<int, std::pair<int, int> > &m = physicsColours.moves[i];
        for (int k = 0; k < m.second.second; k++) physicsColours.sorted[m.first + k] = physics.contacts[m.second.first + k];
    }
}

static void physicsColour() {
    std::vector<Contact> &cs = physics.contacts;
    for (int k = 0; k < PHYS_COLOURS; k++) physicsColours.pairs[k].clear();
    physicsColours.used.assign(physics.bodies.size(), 0);
    for (int i = 0, n = (int)cs.size(); i < n;) {
        int j = i + 1, a = cs[i].a, b = cs[i].b;
        while (j < n && cs[j].a == a && cs[j].b == b) j++;
        unsigned long long taken = physicsColours.used[a] | (b >= 0 ? physicsColours.used[b] : 0);
        int colour = 0;
        while (colour < PHYS_COLOURS - 1 && (taken >> colour & 1)) colour++;
        if (colour < PHYS_COLOURS - 1) {
            physicsColours.used[a] |= 1ull << colour;
            if (b >= 0) physicsColours.used[b] |= 1ull << colour;
        }
        physicsColours.pairs[colour].push_back(std::make_pair(i, j - i));
        i = j;
    }
    // Put each colour's contacts together in memory: read in turn, they come
    // from the cache far better than hopping about
    std::vector<std::pair<int, std::pair<int, int> > > &moves = physicsColours.moves;
    moves.clear();
    int at = 0;
    for (int k = 0; k < PHYS_COLOURS; k++)
        for (size_t p = 0; p < physicsColours.pairs[k].size(); p++) {
            std::pair<int, int> &run = physicsColours.pairs[k][p];
            moves.push_back(std::make_pair(at, run));
            run.first = at;
            at += run.second;
        }
    physicsColours.sorted.resize(cs.size());
    threadsFor((int)moves.size(), 256, physicsMoveJob, nullptr);
    cs.swap(physicsColours.sorted);
}

static void physicsSolvePairs(const std::vector<std::pair<int, int> > &list, int begin, int end) {
    for (int k = begin; k < end; k++)
        for (int i = list[k].first; i < list[k].first + list[k].second; i++) physicsSolveContact(physics.contacts[i]);
}

static void physicsSolveJob(void *list, int, int begin, int end) {
    physicsSolvePairs(*(std::vector<std::pair<int, int> > *)list, begin, end);
}

static void physicsPrepareJob(void *, int, int begin, int end) { physicsPrepare(physicsColours.dt, begin, end); }

static void physicsSolve(float dt) {
    std::vector<Contact> &cs = physics.contacts;
    // A fast body wakes what it hits
    for (size_t i = 0; i < cs.size(); i++) {
        Contact &c = cs[i];
        Body *A = &physics.bodies[c.a];
        Body *B = c.b >= 0 ? &physics.bodies[c.b] : nullptr;
        if (B && B->asleep && !B->frozen && !bodyIdle(*A) && bodyMovingFast(*A)) { B->asleep = false; B->sleepTimer = 0; }
        if (A->asleep && !A->frozen && B && !bodyIdle(*B) && bodyMovingFast(*B)) { A->asleep = false; A->sleepTimer = 0; }
    }
    if (threadsCount() <= 1 || cs.size() < PHYS_SHARE_FROM) {
        physicsPrepare(dt, 0, (int)cs.size());
        for (int it = 0; it < PHYS_ITERATIONS; it++)
            for (size_t i = 0; i < cs.size(); i++) physicsSolveContact(cs[i]);
        return;
    }
    physicsColours.dt = dt;
    threadsFor((int)cs.size(), 128, physicsPrepareJob, nullptr);
    physicsColour();
    for (int it = 0; it < PHYS_ITERATIONS; it++) {
        for (int k = 0; k < PHYS_COLOURS - 1; k++)
            threadsFor((int)physicsColours.pairs[k].size(), 16, physicsSolveJob, &physicsColours.pairs[k]);
        physicsSolvePairs(physicsColours.pairs[PHYS_COLOURS - 1], 0, (int)physicsColours.pairs[PHYS_COLOURS - 1].size());
    }
}

#define PHYS_SWEEP_FROM     0.15f   // studs in a step: further than this, the way is checked
#define PHYS_SWEEP_SINK     0.05f   // how far in a fast body is let, so that a contact is made

// How much of this step's movement a fast body can make before a corner of it
// runs into something solid (1: all of it). Without this a part moving, or
// spinning, further in a step than a floor is thick ends up under it, or is
// pushed out the wrong side.
static float physicsSweep(const Body &b, float dt) {
    if (b.shapeCount <= 0 || (v3len(b.vel) + v3len(b.angVel) * b.bound) * dt < PHYS_SWEEP_FROM) return 1;
    static std::vector<int> nearby;
    float fraction = 1;
    for (int i = 0; i < b.shapeCount; i++) {
        const CollideShape &s = collideWorld.dynamic[b.shapeFirst + i];
        V3 middle = v3mul(v3add(b.vel, v3cross(b.angVel, v3sub(s.c, b.pos))), dt);
        float most = v3len(middle) + v3len(b.angVel) * s.bound * dt;
        collideQuery(v3add(s.c, v3mul(middle, 0.5f)), s.bound + most, nearby);
        // Only what is within reach this step
        size_t kept = 0;
        for (size_t k = 0; k < nearby.size(); k++) {
            const CollideShape &o = collideWorld.shapes[nearby[k]];
            float reach = s.bound + most;
            if (s.c.x + reach < o.lo[0] || s.c.x - reach > o.hi[0] || s.c.y + reach < o.lo[1] ||
                s.c.y - reach > o.hi[1] || s.c.z + reach < o.lo[2] || s.c.z - reach > o.hi[2]) continue;
            nearby[kept++] = nearby[k];
        }
        nearby.resize(kept);
        if (nearby.empty() && collideWorld.scripted.empty()) continue;
        // From each corner (a ball: its leading point) and the middle
        int rays = s.cornerCount + 1;
        for (int r = 0; r < rays; r++) {
            V3 from = r < s.cornerCount ? s.corners[r] : s.c;
            V3 move = v3mul(v3add(b.vel, v3cross(b.angVel, v3sub(from, b.pos))), dt);
            float length = v3len(move);
            if (length < PHYS_SWEEP_FROM) continue;
            V3 dir = v3mul(move, 1.0f / length);
            if (s.kind == CK_SPHERE) from = v3add(from, v3mul(dir, s.h[0]));
            float free = length;
            size_t count = nearby.size() + collideWorld.scripted.size();
            for (size_t k = 0; k < count; k++) {
                const CollideShape &o = k < nearby.size() ? collideWorld.shapes[nearby[k]]
                                                          : collideWorld.scripted[k - nearby.size()];
                float hit = collideRayShape(o, from, dir, free);
                // (nothing already touching counts: the contacts deal with it)
                if (hit > 1e-3f && hit < free) free = hit;
            }
            if (free < length) fraction = fminf(fraction, (free + PHYS_SWEEP_SINK) / length);
        }
    }
    return fraction;
}

static void physicsIntegrate(float dt) {
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        Body &b = physics.bodies[i];
        if (b.removed || b.asleep || (b.frozen && !physicsFollow)) continue;
        if (!b.frozen) b.vel = v3mul(b.vel, 1.0f / (1.0f + PHYS_LIN_DAMPING * dt));
        if (!b.frozen) b.angVel = v3mul(b.angVel, 1.0f / (1.0f + PHYS_ANG_DAMPING * dt));
        float part = b.frozen ? 1.0f : physicsSweep(b, dt);     // of the step that it can move
        b.pos = v3add(b.pos, v3mul(b.vel, dt * part));
        // R += [w]x R dt
        V3 w = b.angVel;
        M3 W = m3zero();
        W.m[0][1] = -w.z; W.m[0][2] =  w.y;
        W.m[1][0] =  w.z; W.m[1][2] = -w.x;
        W.m[2][0] = -w.y; W.m[2][1] =  w.x;
        M3 dR = m3mulm(W, b.R);
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) b.R.m[r][c] += dR.m[r][c] * dt * part;
        m3orthonormalize(b.R);
        bodyUpdateWorldInertia(b);

        if (b.frozen) continue;     // following: the server says when it stops

        // Sleep when resting
        if (v3len(b.vel) < PHYS_SLEEP_SPEED && v3len(b.angVel) < PHYS_SLEEP_SPEED) {
            b.sleepTimer += dt;
            if (b.sleepTimer > PHYS_SLEEP_TIME) {
                b.asleep = true;
                b.vel = b.angVel = v3(0, 0, 0);
            }
        } else {
            b.sleepTimer = 0;
        }
        // A body that is awake but hasn't really gone anywhere in a second is just
        // jittering against its neighbours: put it to sleep.
        b.restTimer += dt;
        if (b.restTimer >= PHYS_JITTER_TIME) {
            V3 moved = v3sub(b.pos, b.restPos);
            if (v3dot(moved, moved) < PHYS_JITTER_DIST * PHYS_JITTER_DIST) {
                b.asleep = true;
                b.vel = b.angVel = v3(0, 0, 0);
            }
            b.restPos = b.pos;
            b.restTimer = 0;
        }
        if (b.pos.y < PHYS_FALLEN_HEIGHT) {
            // Workspace.FallenPartsDestroyHeight: the parts are gone
            b.removed = true;
            for (size_t k = 0; k < b.parts.size(); k++) b.parts[k].part->transparency = 1.0f;
        }
    }
}

static void physicsStep(float dt) {
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        Body &b = physics.bodies[i];
        b.frozen = false;
        if (physicsActiveRadius > 0) {
            V3 d = v3sub(b.pos, physicsFocus);
            float r = physicsActiveRadius + b.bound;
            // (a meteor a script has just thrown from far above still falls)
            b.frozen = v3dot(d, d) > r * r && b.parts[0].part->pushed <= 0;
        }
    }
    if (physicsMaxAwake > 0) {
        // Falling maps (disasters) can wake hundreds of bodies: keep the nearest
        static std::vector<std::pair<float, int> > awake;
        awake.clear();
        for (size_t i = 0; i < physics.bodies.size(); i++) {
            Body &b = physics.bodies[i];
            if (b.removed || bodyIdle(b)) continue;
            V3 d = v3sub(b.pos, physicsFocus);
            float key = v3dot(d, d) / (float)(b.parts.size() * b.parts.size());     // big assemblies first
            // What a script has just pushed (a tornado, a wave) comes before what merely lies near
            if (b.parts[0].part->pushed > 0) { b.parts[0].part->pushed--; key *= 0.001f; }
            awake.push_back(std::make_pair(key, (int)i));
        }
        if (physicsFollow) {
            // Online: large assemblies cost the most and the server has them anyway
            std::sort(awake.begin(), awake.end());
            int bodies = 0, parts = 0;
            for (size_t i = 0; i < awake.size(); i++) {
                Body &b = physics.bodies[awake[i].second];
                int n = (int)b.parts.size();
                if (bodies < physicsMaxAwake && parts + n <= PHYS_FOLLOW_PARTS) { bodies++; parts += n; }
                else b.frozen = true;
            }
        } else if ((int)awake.size() > physicsMaxAwake) {
            std::nth_element(awake.begin(), awake.begin() + physicsMaxAwake, awake.end());
            for (size_t i = physicsMaxAwake; i < awake.size(); i++) physics.bodies[awake[i].second].frozen = true;
        }
    }
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        Body &b = physics.bodies[i];
        if (!b.removed && !bodyIdle(b)) b.vel.y -= PHYS_GRAVITY * dt;
    }
    physicsFindContacts();
    physicsSolve(dt);
    physicsIntegrate(dt);
    physicsSyncParts();
}

// Bodies already resting on something when the place loads start asleep, so
// parts the builder left touching or slightly overlapping stay where they were
// put until something disturbs them. Unsupported bodies start awake and fall.
static void physicsSettleOnLoad() {
    physicsFindContacts();
    std::vector<char> supported(physics.bodies.size(), 0);
    for (size_t i = 0; i < physics.contacts.size(); i++) {
        const Contact &c = physics.contacts[i];
        if (c.n.y > 0.5f && v3dot(c.surface, c.surface) == 0) supported[c.a] = 1;
        if (c.b >= 0 && c.n.y < -0.5f) supported[c.b] = 1;
    }
    int asleep = 0;
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        if (supported[i]) { physics.bodies[i].asleep = true; asleep++; }
    }
    physics.contacts.clear();
    print_message("Physics: %d bodies resting at load, %d falling.\n", asleep, (int)physics.bodies.size() - asleep);
}

// Bodies from `first` on that rest on something start asleep, as at load, so a
// copied map doesn't wake hundreds of parts at once.
static void physicsSleepSupported(size_t first, const std::vector<char> &still) {
    physicsSyncParts();
    physicsFindContacts();
    for (size_t i = 0; i < physics.contacts.size(); i++) {
        const Contact &c = physics.contacts[i];
        int under = c.n.y > 0.5f ? c.a : (c.b >= 0 && c.n.y < -0.5f) ? c.b : -1;
        if (under >= (int)first && still[under - first] && v3dot(c.surface, c.surface) == 0)
            physics.bodies[under].asleep = true;
    }
    physics.contacts.clear();
}

// The world changed while running. removed: parts that left it. seeds: parts
// whose joints or Anchored changed. fresh: parts to join to whatever they now
// touch (all: every part in the world; only needed when fresh isn't empty). The affected assemblies are worked out
// again; makeMoving / makeStill tell the game about each part's new state.
static void physicsRestructure(const std::vector<Part*> &all, const std::vector<Part*> &removed,
                               std::vector<Part*> seeds, const std::vector<Part*> &fresh,
                               bool (*inWorldNow)(Node *), void (*makeMoving)(Part*), void (*makeStill)(Part*)) {
    for (size_t i = 0; i < removed.size(); i++) physicsBreakJoints(removed[i], seeds);
    if (!fresh.empty()) {
        std::unordered_map<Part*, char> isFresh;
        V3 lo = v3(1e30f, 1e30f, 1e30f), hi = v3(-1e30f, -1e30f, -1e30f);
        for (size_t i = 0; i < fresh.size(); i++) {
            Part *p = fresh[i];
            physicsBreakJoints(p, seeds);
            isFresh[p] = 1;
            float r = v3len(v3(partHalf(p, 0), partHalf(p, 1), partHalf(p, 2))) + 0.1f;
            lo = v3(fminf(lo.x, p->cf.X - r), fminf(lo.y, p->cf.Y - r), fminf(lo.z, p->cf.Z - r));
            hi = v3(fmaxf(hi.x, p->cf.X + r), fmaxf(hi.y, p->cf.Y + r), fmaxf(hi.z, p->cf.Z + r));
        }
        // Only parts near the new ones can join them
        std::vector<Part*> near;
        std::vector<char> mark;
        for (size_t i = 0; i < all.size(); i++) {
            Part *p = all[i];
            float r = v3len(v3(partHalf(p, 0), partHalf(p, 1), partHalf(p, 2))) + 0.1f;
            if (p->cf.X + r < lo.x || p->cf.X - r > hi.x || p->cf.Y + r < lo.y || p->cf.Y - r > hi.y ||
                p->cf.Z + r < lo.z || p->cf.Z - r > hi.z) continue;
            near.push_back(p);
            mark.push_back(isFresh.count(p) ? 1 : 0);
        }
        physicsJoin(near, mark);
        physicsWeld(&isFresh);
        seeds.insert(seeds.end(), fresh.begin(), fresh.end());
    }

    // Bodies holding any affected part are taken apart; remember their motion.
    std::unordered_map<Part*, char> dirty, gone;
    for (size_t i = 0; i < seeds.size(); i++) dirty[seeds[i]] = 1;
    for (size_t i = 0; i < removed.size(); i++) gone[removed[i]] = 1;
    std::unordered_map<Part*, std::pair<V3, V3> > motion;
    std::vector<Body> keep;
    for (size_t bi = 0; bi < physics.bodies.size(); bi++) {
        Body &b = physics.bodies[bi];
        if (b.removed) continue;
        bool hit = false;
        for (size_t k = 0; k < b.parts.size() && !hit; k++)
            hit = dirty.count(b.parts[k].part) || gone.count(b.parts[k].part);
        if (!hit) { keep.push_back(b); continue; }
        for (size_t k = 0; k < b.parts.size(); k++) {
            Part *p = b.parts[k].part;
            V3 r = m3mul(b.R, b.parts[k].localP);
            motion[p] = std::make_pair(v3add(b.vel, v3cross(b.angVel, r)), b.angVel);
            if (!gone.count(p)) seeds.push_back(p);
        }
    }
    physics.bodies.swap(keep);
    // Whatever rested on a part that is gone wakes up
    for (size_t i = 0; i < removed.size(); i++) {
        Part *p = removed[i];
        float r = v3len(v3(partHalf(p, 0), partHalf(p, 1), partHalf(p, 2))) + 1.0f;
        for (size_t bi = 0; bi < physics.bodies.size(); bi++) {
            Body &b = physics.bodies[bi];
            V3 d = v3sub(b.pos, v3(p->cf.X, p->cf.Y, p->cf.Z));
            if (v3dot(d, d) < (b.bound + r) * (b.bound + r)) { b.asleep = false; b.sleepTimer = b.restTimer = 0; }
        }
    }
    size_t firstNew = physics.bodies.size();
    std::vector<char> still;        // new bodies that start without any motion

    std::vector<Part*> live;
    for (size_t i = 0; i < seeds.size(); i++) if (!gone.count(seeds[i]) && inWorldNow(seeds[i])) live.push_back(seeds[i]);
    std::vector<std::vector<Part*> > groups;
    physicsAssemblies(live, groups);
    for (size_t i = 0; i < groups.size(); i++) {
        std::vector<Part*> &g = groups[i];
        if (physicsAnchored(g)) {
            for (size_t k = 0; k < g.size(); k++) if (motion.count(g[k])) makeStill(g[k]);
            continue;
        }
        for (size_t k = 0; k < g.size(); k++) makeMoving(g[k]);
        physicsMakeBody(g);
        // Mass-weighted velocity of the parts it is made of
        Body &b = physics.bodies.back();
        V3 v = v3(0, 0, 0), w = v3(0, 0, 0);
        float total = 0;
        for (size_t k = 0; k < g.size(); k++) {
            Part *p = g[k];
            float m = fmaxf(fabsf(p->scale.x * p->scale.y * p->scale.z), 0.01f);
            std::unordered_map<Part*, std::pair<V3, V3> >::iterator it = motion.find(p);
            V3 pv = it != motion.end() ? it->second.first : v3(p->velocity.x, p->velocity.y, p->velocity.z);
            if (it != motion.end()) w = v3add(w, v3mul(it->second.second, m));
            v = v3add(v, v3mul(pv, m));
            total += m;
        }
        b.vel = v3mul(v, 1.0f / total);
        b.angVel = v3mul(w, 1.0f / total);
        still.push_back(v3len(b.vel) < 0.01f);
    }
    if (physics.bodies.size() > firstNew) physicsSleepSupported(firstNew, still);
}

// Advance by frame time dt with a fixed step.
static void physicsUpdate(float dt) {
    if (physics.bodies.empty()) return;
    double started = platformTime();
    physics.accumulator += dt;
    int steps = 0;
    while (physics.accumulator >= PHYS_STEP && steps < physicsMaxSteps) {
        physicsStep(PHYS_STEP);
        physics.accumulator -= PHYS_STEP;
        steps++;
    }
    if (steps == physicsMaxSteps) physics.accumulator = 0;  // too slow: drop time rather than spiral
    physicsRan += steps * PHYS_STEP;
    physicsSeconds += platformTime() - started;
}

// A rough measure of how fast this device does physics on that many threads,
// the same sum everywhere, to compare a player's device with the server.
static uint32_t physicsScore(int threadCount) {
    V3 a = v3(0.3f, 0.5f, 0.7f), b = v3(0.9f, 0.1f, 0.4f);
    double started = platformTime(), took = 0;
    long done = 0;
    do {
        for (int i = 0; i < 2000; i++) {
            V3 c = v3cross(a, b);
            float j = v3dot(c, a) / (v3dot(b, b) + 1.0f);
            a = v3norm(v3add(a, v3mul(c, 0.01f + j)));
            b = v3norm(v3add(b, v3mul(a, 0.02f)));
        }
        done += 2000;
        took = platformTime() - started;
    } while (took < 0.03);
    static volatile float keep;
    keep = a.x + b.y;
    (void)keep;
    // Further threads each add a part of what the first does
    double score = done / took / 1000.0 * (10 + 6 * (threadCount - 1)) / 10.0;
    return score > 1e9 ? 1000000000u : (uint32_t)score;
}

// The character pushes a body: impulse j at world point p.
static void physicsPush(int bodyIndex, V3 p, V3 j) {
    if (bodyIndex < 0 || bodyIndex >= (int)physics.bodies.size()) return;
    Body &b = physics.bodies[bodyIndex];
    if (b.removed) return;
    b.asleep = false;
    b.sleepTimer = 0;
    bodyApplyImpulse(b, v3sub(p, b.pos), j);
}

static int physicsAwakeCount() {
    int n = 0;
    for (size_t i = 0; i < physics.bodies.size(); i++)
        if (!physics.bodies[i].removed && !bodyIdle(physics.bodies[i])) n++;
    return n;
}

#endif // _PHYSICS_H_
