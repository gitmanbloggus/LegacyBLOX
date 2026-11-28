/*
    OpenBLOX player character

    - Spawning follows the 2007 client (RBXDecomp SpawnerService::SpawnPlayer):
      pick a random SpawnLocation that is neutral or matches the player's team,
      drop the character 7 studs above it with a ForceField for the spawn's
      Duration, or use (0, 100, 0) when there is no usable spawn.
    - Movement is a kinematic controller: three stacked spheres collide against
      every CanCollide part as an oriented box, with Roblox-like walk speed,
      jump and gravity. Falling below -500 respawns, as in the original.
    - The camera orbits the character (arrows / right mouse drag, I/O to zoom).
*/

#ifndef _CHARACTER_H_
#define _CHARACTER_H_

#include <math.h>
#include <stdlib.h>
#include <vector>
#include <unordered_map>

// Roblox 2007 defaults
#define CHAR_WALK_SPEED      16.0f    // Humanoid.WalkSpeed, studs/s
#define CHAR_JUMP_VELOCITY   50.0f    // studs/s, about a 6.4 stud jump
#define CHAR_GRAVITY         196.2f   // Workspace gravity, studs/s^2
#define CHAR_FALLEN_HEIGHT   -500.0f  // below this the character respawns
#define CHAR_SPAWN_DROP      7.0f     // SpawnPlayer: dropPoint.y += 7
#define CHAR_TORSO_HEIGHT    3.0f     // torso centre above the feet
#define CHAR_SPHERE_RADIUS   1.0f
#define CHAR_MAX_STEP        0.25f    // max distance moved per sub-step
#define COLLIDE_CELL         16.0f    // broadphase grid cell size (studs)
#define COLLIDE_BIG_CELLS    64       // parts covering more cells go in a global list

struct V3 {
    float x, y, z;
};
static inline V3 v3(float x, float y, float z) { V3 v = {x, y, z}; return v; }
static inline V3 v3add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 v3sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 v3mul(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float v3dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float v3len(V3 a) { return sqrtf(v3dot(a, a)); }

// ---------------------------------------------------------------------------
// Collision world: every CanCollide part as an oriented box (balls as spheres)

struct CollideBox {
    V3 c;           // centre
    V3 ax[3];       // unit axes in world space
    float h[3];     // half extents
    bool sphere;    // Ball parts: radius h[0]
};

struct CollideWorld {
    std::vector<CollideBox> boxes;
    std::unordered_map<long long, std::vector<int> > cells;
    std::vector<int> big;               // boxes too large for the grid
    std::vector<int> stamp;             // query de-duplication
    int stampNow = 0;
};

static CollideWorld collideWorld;

static inline long long collideCellKey(int cx, int cz) {
    return ((long long)cx << 32) ^ (unsigned int)cz;
}

static void collideAddPart(Part *p) {
    if (!p->canCollide) return;
    CollideBox b;
    const CFrame &cf = p->cf;
    b.c = v3(cf.X, cf.Y, cf.Z);
    // CFrame rows are R0x, R1x, R2x: column j is the part's local axis j.
    b.ax[0] = v3(cf.R00, cf.R10, cf.R20);
    b.ax[1] = v3(cf.R01, cf.R11, cf.R21);
    b.ax[2] = v3(cf.R02, cf.R12, cf.R22);
    b.h[0] = fabsf(p->scale.x) * 0.5f;
    b.h[1] = fabsf(p->scale.y) * 0.5f;
    b.h[2] = fabsf(p->scale.z) * 0.5f;
    b.sphere = (p->shape == 0);
    if (b.sphere) {
        float r = b.h[0];
        if (b.h[1] < r) r = b.h[1];
        if (b.h[2] < r) r = b.h[2];
        b.h[0] = b.h[1] = b.h[2] = r;
    }
    if (b.h[0] <= 0 && b.h[1] <= 0 && b.h[2] <= 0) return;

    int idx = (int)collideWorld.boxes.size();
    collideWorld.boxes.push_back(b);

    // World-space extent on X and Z for the broadphase grid.
    float ex = 0, ez = 0;
    for (int i = 0; i < 3; i++) {
        ex += fabsf(b.ax[i].x) * b.h[i];
        ez += fabsf(b.ax[i].z) * b.h[i];
    }
    int x0 = (int)floorf((b.c.x - ex) / COLLIDE_CELL), x1 = (int)floorf((b.c.x + ex) / COLLIDE_CELL);
    int z0 = (int)floorf((b.c.z - ez) / COLLIDE_CELL), z1 = (int)floorf((b.c.z + ez) / COLLIDE_CELL);
    if ((long long)(x1 - x0 + 1) * (z1 - z0 + 1) > COLLIDE_BIG_CELLS) {
        collideWorld.big.push_back(idx);
        return;
    }
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++)
            collideWorld.cells[collideCellKey(cx, cz)].push_back(idx);
}

static void collideAddTree(Node *n) {
    if (Part *p = dynamic_cast<Part*>(n)) collideAddPart(p);
    for (size_t i = 0; i < n->children.size(); i++) collideAddTree(n->children[i]);
}

static void collideBuild(Node *dataModel) {
    collideWorld = CollideWorld();
    if (dataModel) collideAddTree(dataModel);
    collideWorld.stamp.assign(collideWorld.boxes.size(), 0);
    print_message("Collision: %d boxes, %d grid cells, %d large.\n",
        (int)collideWorld.boxes.size(), (int)collideWorld.cells.size(), (int)collideWorld.big.size());
}

// Push a sphere out of one box. Returns true on contact, with the push
// direction in *n and its depth in *depth.
static bool collideSphereBox(const CollideBox &b, V3 p, float r, V3 *n, float *depth) {
    V3 d = v3sub(p, b.c);
    if (b.sphere) {
        float dist = v3len(d), rr = r + b.h[0];
        if (dist >= rr) return false;
        *n = (dist > 1e-5f) ? v3mul(d, 1.0f / dist) : v3(0, 1, 0);
        *depth = rr - dist;
        return true;
    }

    float local[3], cl[3];
    bool inside = true;
    for (int i = 0; i < 3; i++) {
        local[i] = v3dot(d, b.ax[i]);
        cl[i] = local[i];
        if (cl[i] > b.h[i]) { cl[i] = b.h[i]; inside = false; }
        if (cl[i] < -b.h[i]) { cl[i] = -b.h[i]; inside = false; }
    }

    if (!inside) {
        V3 closest = b.c;
        for (int i = 0; i < 3; i++) closest = v3add(closest, v3mul(b.ax[i], cl[i]));
        V3 diff = v3sub(p, closest);
        float dist2 = v3dot(diff, diff);
        if (dist2 >= r * r) return false;
        float dist = sqrtf(dist2);
        *n = (dist > 1e-5f) ? v3mul(diff, 1.0f / dist) : v3(0, 1, 0);
        *depth = r - dist;
        return true;
    }

    // Centre inside the box: leave through the nearest face.
    int best = 0;
    float bestGap = b.h[0] - fabsf(local[0]);
    for (int i = 1; i < 3; i++) {
        float gap = b.h[i] - fabsf(local[i]);
        if (gap < bestGap) { bestGap = gap; best = i; }
    }
    *n = v3mul(b.ax[best], local[best] >= 0 ? 1.0f : -1.0f);
    *depth = bestGap + r;
    return true;
}

// Collect candidate boxes near a point (radius r) into out.
static void collideQuery(V3 p, float r, std::vector<int> &out) {
    out.clear();
    if (++collideWorld.stampNow == 0) {
        collideWorld.stamp.assign(collideWorld.stamp.size(), 0);
        collideWorld.stampNow = 1;
    }
    int now = collideWorld.stampNow;
    for (size_t i = 0; i < collideWorld.big.size(); i++) out.push_back(collideWorld.big[i]);

    int x0 = (int)floorf((p.x - r) / COLLIDE_CELL), x1 = (int)floorf((p.x + r) / COLLIDE_CELL);
    int z0 = (int)floorf((p.z - r) / COLLIDE_CELL), z1 = (int)floorf((p.z + r) / COLLIDE_CELL);
    for (int cx = x0; cx <= x1; cx++) {
        for (int cz = z0; cz <= z1; cz++) {
            std::unordered_map<long long, std::vector<int> >::iterator it =
                collideWorld.cells.find(collideCellKey(cx, cz));
            if (it == collideWorld.cells.end()) continue;
            for (size_t k = 0; k < it->second.size(); k++) {
                int idx = it->second[k];
                if (collideWorld.stamp[idx] == now) continue;
                collideWorld.stamp[idx] = now;
                out.push_back(idx);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Character

struct CharPartDraw {
    V3 offset;      // part centre relative to the feet, facing +Z
    vec3 euler;
    vec3 size;
    int color;
    int shape;
    float transparency;
};

struct Character {
    bool active = false;
    V3 pos;                 // feet centre
    V3 vel;
    float yaw = 0;          // facing, degrees
    bool grounded = false;
    float forcefield = 0;   // seconds of ForceField left
    bool neutral = true;    // Player.Neutral (no teams in solo play)
    int teamColor = 0;
    std::vector<CharPartDraw> parts;

    // Camera
    float camYaw = 0, camPitch = 20, camDist = 16;
    V3 camEye, camTarget;
};

static Character player;
static std::vector<int> collideScratch;

static void findSpawns(Node *n, std::vector<SpawnLocation*> &out) {
    if (SpawnLocation *s = dynamic_cast<SpawnLocation*>(n)) out.push_back(s);
    for (size_t i = 0; i < n->children.size(); i++) findSpawns(n->children[i], out);
}

static Part *findPartNamed(Node *n, const char *name) {
    Part *p = dynamic_cast<Part*>(n);
    if (p && !strcmp(n->name, name)) return p;
    for (size_t i = 0; i < n->children.size(); i++) {
        Part *found = findPartNamed(n->children[i], name);
        if (found) return found;
    }
    return nullptr;
}

static void collectCharParts(Node *n, V3 feet) {
    if (Part *p = dynamic_cast<Part*>(n)) {
        CharPartDraw d;
        d.offset = v3(p->cf.X - feet.x, p->cf.Y - feet.y, p->cf.Z - feet.z);
        d.euler = p->cf.toEulerAngles();
        d.size = p->scale;
        d.color = p->color;
        d.shape = p->shape;
        d.transparency = p->transparency;
        player.parts.push_back(d);
    }
    for (size_t i = 0; i < n->children.size(); i++) collectCharParts(n->children[i], feet);
}

// Take the look of the loaded character model (content/fonts/character.rbxm).
static void characterSetModel(Node *model) {
    player.parts.clear();
    if (!model) return;
    Part *torso = findPartNamed(model, "Torso");
    V3 feet = torso ? v3(torso->cf.X, torso->cf.Y - CHAR_TORSO_HEIGHT, torso->cf.Z) : v3(0, 0, 0);
    collectCharParts(model, feet);
}

// Is the character overlapping anything at this feet position?
static bool characterOverlaps(V3 feet) {
    const float ys[3] = {1.0f, 2.5f, 4.0f};
    for (int s = 0; s < 3; s++) {
        V3 c = v3(feet.x, feet.y + ys[s], feet.z);
        collideQuery(c, CHAR_SPHERE_RADIUS, collideScratch);
        for (size_t i = 0; i < collideScratch.size(); i++) {
            V3 n; float depth;
            if (collideSphereBox(collideWorld.boxes[collideScratch[i]], c, CHAR_SPHERE_RADIUS * 0.95f, &n, &depth))
                return true;
        }
    }
    return false;
}

// SpawnerService::SpawnPlayer
static void characterSpawn(Node *dataModel) {
    std::vector<SpawnLocation*> spawners;
    if (dataModel) findSpawns(dataModel, spawners);

    std::vector<SpawnLocation*> possible;
    for (size_t i = 0; i < spawners.size(); i++) {
        SpawnLocation *s = spawners[i];
        if (s->neutral || (!player.neutral && player.teamColor == s->teamColor)) possible.push_back(s);
    }

    V3 torso;
    int duration = 0;
    if (possible.empty()) {
        torso = v3(0, 100, 0);
        print_message("Spawn: no usable SpawnLocation (%d found), using (0, 100, 0).\n", (int)spawners.size());
    } else {
        SpawnLocation *loc = possible[rand() % possible.size()];
        torso = v3(loc->cf.X, loc->cf.Y + CHAR_SPAWN_DROP, loc->cf.Z);
        duration = loc->forcefieldDuration;
        print_message("Spawn: %d of %d SpawnLocations usable, picked (%g, %g, %g).\n",
            (int)possible.size(), (int)spawners.size(), loc->cf.X, loc->cf.Y, loc->cf.Z);
    }

    // moveToPoint places the primary part (Torso) at the point, rounded to the
    // 1-stud grid, then moves up until nothing overlaps (MOVE_NO_DROP).
    torso = v3(roundf(torso.x), roundf(torso.y), roundf(torso.z));
    player.pos = v3(torso.x, torso.y - CHAR_TORSO_HEIGHT, torso.z);
    for (int i = 0; i < 200 && characterOverlaps(player.pos); i++) player.pos.y += 1.0f;

    player.vel = v3(0, 0, 0);
    player.grounded = false;
    player.forcefield = (float)duration;
    player.active = true;
}

// Resolve collisions at the current position, adjusting velocity.
static void characterResolve() {
    const float ys[3] = {1.0f, 2.5f, 4.0f};
    for (int iter = 0; iter < 4; iter++) {
        bool any = false;
        for (int s = 0; s < 3; s++) {
            V3 c = v3(player.pos.x, player.pos.y + ys[s], player.pos.z);
            collideQuery(c, CHAR_SPHERE_RADIUS, collideScratch);
            for (size_t i = 0; i < collideScratch.size(); i++) {
                V3 n; float depth;
                if (!collideSphereBox(collideWorld.boxes[collideScratch[i]], c, CHAR_SPHERE_RADIUS, &n, &depth))
                    continue;
                any = true;
                // Stand on slopes up to about 45 degrees without sliding.
                if (n.y > 0.7f) {
                    player.pos.y += depth / n.y;
                    player.grounded = true;
                    if (player.vel.y < 0) player.vel.y = 0;
                } else {
                    player.pos = v3add(player.pos, v3mul(n, depth));
                    float into = v3dot(player.vel, n);
                    if (into < 0) player.vel = v3sub(player.vel, v3mul(n, into));
                }
                c = v3(player.pos.x, player.pos.y + ys[s], player.pos.z);
            }
        }
        if (!any) break;
    }
}

// moveX/moveZ: input axes (right, back) in -1..1; jumpHeld: jump key.
static void characterUpdate(Node *dataModel, float moveX, float moveZ, bool jumpHeld, float dt) {
    if (!player.active) return;
    if (dt > 0.1f) dt = 0.1f;

    // Movement is relative to where the camera looks, on the ground plane.
    float yawRad = player.camYaw * (float)M_PI / 180.0f;
    V3 fwd = v3(sinf(yawRad), 0, cosf(yawRad));
    V3 right = v3(-cosf(yawRad), 0, sinf(yawRad));
    V3 wish = v3add(v3mul(fwd, -moveZ), v3mul(right, moveX));
    float wl = v3len(wish);
    if (wl > 1) wish = v3mul(wish, 1.0f / wl);

    player.vel.x = wish.x * CHAR_WALK_SPEED;
    player.vel.z = wish.z * CHAR_WALK_SPEED;
    if (jumpHeld && player.grounded) player.vel.y = CHAR_JUMP_VELOCITY;

    // Turn to face the walking direction.
    if (wl > 0.01f) {
        float target = atan2f(wish.x, wish.z) * 180.0f / (float)M_PI;
        float diff = fmodf(target - player.yaw + 540.0f, 360.0f) - 180.0f;
        float turn = 720.0f * dt;
        player.yaw += (diff > turn) ? turn : (diff < -turn) ? -turn : diff;
    }

    // Sub-step so nothing moves more than CHAR_MAX_STEP at a time.
    float speed = v3len(player.vel) + CHAR_GRAVITY * dt;
    int steps = (int)ceilf(speed * dt / CHAR_MAX_STEP);
    if (steps < 1) steps = 1;
    if (steps > 64) steps = 64;
    float h = dt / steps;
    player.grounded = false;
    for (int i = 0; i < steps; i++) {
        player.vel.y -= CHAR_GRAVITY * h;
        player.pos = v3add(player.pos, v3mul(player.vel, h));
        characterResolve();
    }

    if (player.forcefield > 0) player.forcefield -= dt;
    if (player.pos.y < CHAR_FALLEN_HEIGHT) characterSpawn(dataModel);
}

// camYawDelta/camPitchDelta in degrees, zoomDelta in studs.
static void characterCamera(float camYawDelta, float camPitchDelta, float zoomDelta) {
    player.camYaw = fmodf(player.camYaw + camYawDelta, 360.0f);
    player.camPitch = clamp(player.camPitch + camPitchDelta, -80.0f, 80.0f);
    player.camDist = clamp(player.camDist + zoomDelta, 4.0f, 100.0f);

    float yaw = player.camYaw * (float)M_PI / 180.0f;
    float pitch = player.camPitch * (float)M_PI / 180.0f;
    player.camTarget = v3(player.pos.x, player.pos.y + 4.5f, player.pos.z);   // head
    V3 back = v3(-sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch));
    player.camEye = v3add(player.camTarget, v3mul(back, player.camDist));

    // Distance culling in render_transformed_shape uses the old camera globals.
    camera_x = -player.camEye.x;
    camera_y = -player.camEye.y;
    camera_z = -player.camEye.z;
}

static void characterRender() {
    if (!player.active) return;
    pushMatrix();
        glTranslatef(player.pos.x, player.pos.y, player.pos.z);
        glRotatef(player.yaw, 0, 1, 0);
        for (size_t i = 0; i < player.parts.size(); i++) {
            const CharPartDraw &d = player.parts[i];
            pushMatrix();
                scale_rotate_translate(fabsf(d.size.x), fabsf(d.size.y), fabsf(d.size.z),
                    d.euler.x, d.euler.y, d.euler.z, d.offset.x, d.offset.y, d.offset.z);
                if (d.shape == 0) render_sphere(d.color, d.transparency);
                else render_cube(d.color, d.transparency);
            popMatrix();
        }
        if (player.forcefield > 0) {
            // ForceField: a translucent bubble around the character.
            pushMatrix();
                scale_rotate_translate(6, 7, 6, 0, 0, 0, 0, 2.5f, 0);
                render_sphere(23, 0.75f);
            popMatrix();
        }
    popMatrix();
}

#endif // _CHARACTER_H_
