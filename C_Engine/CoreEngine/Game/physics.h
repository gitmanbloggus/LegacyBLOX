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
*/

#ifndef _PHYSICS_H_
#define _PHYSICS_H_

#include <math.h>
#include <string.h>
#include <vector>
#include <unordered_map>
#include <algorithm>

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
};

struct PhysicsWorld {
    std::vector<Body> bodies;
    std::vector<Contact> contacts;
    float accumulator = 0;
    int jointCount = 0;
    std::unordered_map<Part*, std::vector<Part*> > joints;
};

static PhysicsWorld physics;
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
static Contact pairContacts[16];
static int pairCount;

// How a static part's surface moves.
static V3 physicsSurfaceVelocity(const Part *p) {
    if (!p || !p->anchored) return v3(0, 0, 0);
    V3 v = v3(p->velocity.x, p->velocity.y, p->velocity.z);
    float big = fmaxf(fabsf(v.x), fmaxf(fabsf(v.y), fabsf(v.z)));
    if (!(big > 1e-3f) || !(big < 1e30f)) return v3(0, 0, 0);
    if (big > PHYS_CONVEYOR_MAX) v = v3mul(v3norm(v3mul(v, 1.0f / big)), PHYS_CONVEYOR_MAX);
    return v;
}

static void physicsAddContact(int a, int b, V3 p, V3 n, float depth, V3 surface) {
    if (pairCount >= 16) return;
    Contact &c = pairContacts[pairCount++];
    c.a = a; c.b = b; c.p = p; c.n = n; c.depth = depth;
    c.jn = c.jt1 = c.jt2 = 0;
    c.surface = surface;
}

// Keep the deepest point, then the points furthest from those already kept.
static void physicsFlushPair() {
    if (pairCount <= PHYS_PAIR_CONTACTS) {
        for (int i = 0; i < pairCount; i++) physics.contacts.push_back(pairContacts[i]);
        pairCount = 0;
        return;
    }
    bool used[16] = {false};
    int kept[PHYS_PAIR_CONTACTS], nk = 0;
    int best = 0;
    for (int i = 1; i < pairCount; i++) if (pairContacts[i].depth > pairContacts[best].depth) best = i;
    kept[nk++] = best; used[best] = true;
    while (nk < PHYS_PAIR_CONTACTS) {
        int pick = -1;
        float pickDist = 0.01f;
        for (int i = 0; i < pairCount; i++) {
            if (used[i]) continue;
            float dmin = 1e30f;
            for (int k = 0; k < nk; k++) {
                V3 d = v3sub(pairContacts[i].p, pairContacts[kept[k]].p);
                dmin = fminf(dmin, v3dot(d, d));
            }
            if (dmin > pickDist) { pickDist = dmin; pick = i; }
        }
        if (pick < 0) break;
        kept[nk++] = pick; used[pick] = true;
    }
    for (int k = 0; k < nk; k++) physics.contacts.push_back(pairContacts[kept[k]]);
    pairCount = 0;
}

// Contacts between shape s (of body a) and other shape o (body o.body or static).
static void physicsCollideShapes(int a, const CollideShape &s, const CollideShape &o) {
    if (s.lo[0] > o.hi[0] || o.lo[0] > s.hi[0] || s.lo[1] > o.hi[1] || o.lo[1] > s.hi[1] ||
        s.lo[2] > o.hi[2] || o.lo[2] > s.hi[2]) return;
    V3 n; float depth;
    V3 surface = o.body < 0 ? physicsSurfaceVelocity(o.part) : v3(0, 0, 0);
    if (s.kind == CK_SPHERE) {
        if (collideSphere(o, s.c, s.h[0], &n, &depth))
            physicsAddContact(a, o.body, v3sub(s.c, v3mul(n, s.h[0] - depth * 0.5f)), n, depth, surface);
        physicsFlushPair();
        return;
    }
    for (int i = 0; i < s.cornerCount; i++)
        if (collideSphere(o, s.corners[i], 0.02f, &n, &depth)) physicsAddContact(a, o.body, s.corners[i], n, depth, surface);
    // And the other shape's corners inside this one (a small post under a plank)
    for (int i = 0; i < o.cornerCount; i++)
        if (collideSphere(s, o.corners[i], 0.02f, &n, &depth)) physicsAddContact(a, o.body, o.corners[i], v3mul(n, -1), depth, surface);
    physicsFlushPair();
}

static void physicsFindContacts() {
    physics.contacts.clear();
    static std::vector<int> scratch;
    std::vector<CollideShape> &dyn = collideWorld.dynamic;
    std::vector<Body> &bodies = physics.bodies;
    for (size_t ai = 0; ai < bodies.size(); ai++) {
        Body &A = bodies[ai];
        if (A.removed) continue;

        // Against the static world (awake bodies only)
        if (!bodyIdle(A)) {
            for (int i = 0; i < A.shapeCount; i++) {
                const CollideShape &s = dyn[A.shapeFirst + i];
                collideQuery(s.c, s.bound, scratch);
                for (size_t k = 0; k < scratch.size(); k++)
                    physicsCollideShapes((int)ai, s, collideWorld.shapes[scratch[k]]);
                for (size_t k = 0; k < collideWorld.scripted.size(); k++)       // parts scripts are moving
                    physicsCollideShapes((int)ai, s, collideWorld.scripted[k]);
            }
        }
        // Against other bodies: whole-body bounding spheres first
        for (size_t bi = ai + 1; bi < bodies.size(); bi++) {
            Body &B = bodies[bi];
            if (B.removed || (bodyIdle(A) && bodyIdle(B))) continue;
            V3 d = v3sub(A.pos, B.pos);
            float r = A.bound + B.bound;
            if (v3dot(d, d) > r * r) continue;
            for (int i = 0; i < A.shapeCount; i++)
                for (int j = 0; j < B.shapeCount; j++)
                    physicsCollideShapes((int)ai, dyn[A.shapeFirst + i], dyn[B.shapeFirst + j]);
        }
    }
}

static inline V3 bodyPointVel(const Body &b, V3 r) { return v3add(b.vel, v3cross(b.angVel, r)); }

static void bodyApplyImpulse(Body &b, V3 r, V3 j) {
    b.vel = v3add(b.vel, v3mul(j, b.invMass));
    b.angVel = v3add(b.angVel, m3mul(b.invInertiaWorld, v3cross(r, j)));
}

static float contactMass(const Body *A, const Body *B, V3 ra, V3 rb, V3 n) {
    float k = 0;
    if (A) k += A->invMass + v3dot(n, v3cross(m3mul(A->invInertiaWorld, v3cross(ra, n)), ra));
    if (B) k += B->invMass + v3dot(n, v3cross(m3mul(B->invInertiaWorld, v3cross(rb, n)), rb));
    return k > 1e-9f ? 1.0f / k : 0;
}

static void physicsSolve(float dt) {
    std::vector<Contact> &cs = physics.contacts;
    for (size_t i = 0; i < cs.size(); i++) {
        Contact &c = cs[i];
        Body *A = &physics.bodies[c.a];
        Body *B = c.b >= 0 ? &physics.bodies[c.b] : nullptr;
        if (B && B->asleep && !B->frozen && !bodyIdle(*A) && bodyMovingFast(*A)) { B->asleep = false; B->sleepTimer = 0; }
        if (A->asleep && !A->frozen && B && !bodyIdle(*B) && bodyMovingFast(*B)) { A->asleep = false; A->sleepTimer = 0; }
        V3 ra = v3sub(c.p, A->pos), rb = B ? v3sub(c.p, B->pos) : v3(0, 0, 0);
        V3 rel = v3sub(bodyPointVel(*A, ra), B ? bodyPointVel(*B, rb) : v3(0, 0, 0));
        float vn = v3dot(rel, c.n);
        c.bias = PHYS_BAUMGARTE / dt * fmaxf(c.depth - PHYS_SLOP, 0.0f);
        if (vn < -PHYS_BOUNCE_SPEED) c.bias = fmaxf(c.bias, -PHYS_ELASTICITY * vn);
        V3 helper = fabsf(c.n.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0);
        c.t1 = v3norm(v3cross(c.n, helper));
        c.t2 = v3cross(c.n, c.t1);
    }

    for (int it = 0; it < PHYS_ITERATIONS; it++) {
        for (size_t i = 0; i < cs.size(); i++) {
            Contact &c = cs[i];
            Body *A = &physics.bodies[c.a];
            Body *B = c.b >= 0 ? &physics.bodies[c.b] : nullptr;
            if (bodyIdle(*A) && (!B || bodyIdle(*B))) continue;
            V3 ra = v3sub(c.p, A->pos), rb = B ? v3sub(c.p, B->pos) : v3(0, 0, 0);

            // Normal
            V3 rel = v3sub(bodyPointVel(*A, ra), B ? bodyPointVel(*B, rb) : v3(0, 0, 0));
            float vn = v3dot(rel, c.n);
            float dj = contactMass(A, B, ra, rb, c.n) * (c.bias - vn);
            float old = c.jn;
            c.jn = fmaxf(old + dj, 0.0f);
            dj = c.jn - old;
            V3 J = v3mul(c.n, dj);
            bodyApplyImpulse(*A, ra, J);
            if (B) bodyApplyImpulse(*B, rb, v3mul(J, -1));

            // Friction (two tangents, clamped by the normal impulse)
            for (int t = 0; t < 2; t++) {
                V3 tn = t ? c.t2 : c.t1;
                float &acc = t ? c.jt2 : c.jt1;
                rel = v3sub(bodyPointVel(*A, ra), B ? bodyPointVel(*B, rb) : v3(0, 0, 0));
                float vt = v3dot(v3sub(rel, c.surface), tn);
                float djt = -contactMass(A, B, ra, rb, tn) * vt;
                float maxF = PHYS_FRICTION * c.jn;
                float o2 = acc;
                acc = fmaxf(-maxF, fminf(o2 + djt, maxF));
                djt = acc - o2;
                V3 Jt = v3mul(tn, djt);
                bodyApplyImpulse(*A, ra, Jt);
                if (B) bodyApplyImpulse(*B, rb, v3mul(Jt, -1));
            }
        }
    }
}

static void physicsIntegrate(float dt) {
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        Body &b = physics.bodies[i];
        if (b.removed || b.asleep || (b.frozen && !physicsFollow)) continue;
        if (!b.frozen) b.vel = v3mul(b.vel, 1.0f / (1.0f + PHYS_LIN_DAMPING * dt));
        if (!b.frozen) b.angVel = v3mul(b.angVel, 1.0f / (1.0f + PHYS_ANG_DAMPING * dt));
        b.pos = v3add(b.pos, v3mul(b.vel, dt));
        // R += [w]x R dt
        V3 w = b.angVel;
        M3 W = m3zero();
        W.m[0][1] = -w.z; W.m[0][2] =  w.y;
        W.m[1][0] =  w.z; W.m[1][2] = -w.x;
        W.m[2][0] = -w.y; W.m[2][1] =  w.x;
        M3 dR = m3mulm(W, b.R);
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) b.R.m[r][c] += dR.m[r][c] * dt;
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
        if (PHYS_ACTIVE_RADIUS > 0) {
            V3 d = v3sub(b.pos, physicsFocus);
            float r = PHYS_ACTIVE_RADIUS + b.bound;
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
    while (physics.accumulator >= PHYS_STEP && steps < PHYS_MAX_STEPS) {
        physicsStep(PHYS_STEP);
        physics.accumulator -= PHYS_STEP;
        steps++;
    }
    if (steps == PHYS_MAX_STEPS) physics.accumulator = 0;   // too slow: drop time rather than spiral
    physicsSeconds += platformTime() - started;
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
