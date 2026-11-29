/*
    OpenBLOX player character

    - Spawning follows the 2007 client (RBXDecomp SpawnerService::SpawnPlayer):
      pick a random SpawnLocation that is neutral or matches the player's team,
      drop the character 7 studs above it with a ForceField for the spawn's
      Duration, or use (0, 100, 0) when there is no usable spawn.
    - Movement is a kinematic controller: three stacked spheres collide against
      the world (collide.h), with Roblox-like walk speed, jump and gravity. It
      steps up ledges up to 1.2 studs, pushes loose parts, and respawns below
      -500 as in the original.
    - Arms and legs swing while walking; arms go up while jumping or falling.
    - The camera orbits the character (arrows / right mouse drag, I/O to zoom)
      and moves in front of walls so the character stays visible.
*/

#ifndef _CHARACTER_H_
#define _CHARACTER_H_

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <algorithm>

// Roblox 2007 defaults
#define CHAR_WALK_SPEED      16.0f    // Humanoid.WalkSpeed, studs/s
#define CHAR_JUMP_VELOCITY   50.0f    // studs/s, about a 6.4 stud jump
#define CHAR_GRAVITY         196.2f   // Workspace gravity, studs/s^2
#define CHAR_FALLEN_HEIGHT   -500.0f  // falling below this kills the character
#define CHAR_SPAWN_DROP      7.0f     // SpawnPlayer: dropPoint.y += 7
#define CHAR_TORSO_HEIGHT    3.0f     // torso centre above the feet
#define CHAR_SPHERE_RADIUS   1.0f
#define CHAR_MAX_STEP        0.25f    // max distance moved per sub-step
#define CHAR_STEP_UP         1.2f     // tallest ledge walked onto without jumping
#define CHAR_MASS            13.0f    // sum of the six body part volumes
#define CHAR_PUSH            0.3f     // share of the character's momentum given to pushed parts
#define CHAR_CLIMB_SPEED     11.0f    // up and down trusses, studs/s

static const float charSphereY[3] = {1.0f, 2.5f, 4.0f};

enum CharLimb { LIMB_NONE, LIMB_LEFT_ARM, LIMB_RIGHT_ARM, LIMB_LEFT_LEG, LIMB_RIGHT_LEG };

#ifndef OB_SERVER
struct CharPart {
    Part *part;
    Xform local;        // relative to the feet, facing +Z
    int limb;
    V3 pivot;           // shoulder or hip, in the same space
};
#endif

struct Character {
    bool active = false;
    V3 pos;                 // feet centre
    V3 vel;
    float yaw = 0;          // facing, degrees
    bool grounded = false;
    bool climbing = false;  // on a truss
    V3 climbDir;            // toward the truss
    float climbDelay = 0;   // after jumping off, before grabbing again
    float walkSpeed = CHAR_WALK_SPEED;
    Part *standingOn = nullptr;     // the part underfoot: if it moves, the character rides it
    V3 standAt;                     // where on it (in its own axes)
    V3 standWas;                    // and where that was in the world
    V3 ride;                        // how fast it was carrying: kept while jumping
    Part *seat = nullptr;           // the Seat or VehicleSeat sat in
    float seatDelay = 0;            // after getting up, before sitting again
    bool fell = false;              // off the bottom of the world: dead
    bool holding = false;           // a tool: the right arm is held out
    float forcefield = 0;   // seconds of ForceField left
    bool neutral = true;    // Player.Neutral (no teams in solo play)
    int teamColor = 0;
#ifndef OB_SERVER
    std::vector<CharPart> parts;
#endif

    // Animation
    float walkPhase = 0, walkAmount = 0, airAmount = 0;

    // Camera
    float camYaw = 0, camPitch = 20, camDist = 16;
    V3 camEye, camTarget;
};

static Character player;
static std::vector<Part*> characterTouching;    // parts touched during the last update (for Touched events)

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

#ifndef OB_SERVER
static void collectCharParts(Node *n, V3 feet, std::vector<CharPart> &out) {
    if (Part *p = dynamic_cast<Part*>(n)) {
        CharPart cp;
        cp.part = p;
        cp.local = xformFromCFrame(p->cf);
        cp.local.pos[0] -= feet.x; cp.local.pos[1] -= feet.y; cp.local.pos[2] -= feet.z;
        cp.limb = !strcmp(n->name, "Left Arm") ? LIMB_LEFT_ARM : !strcmp(n->name, "Right Arm") ? LIMB_RIGHT_ARM :
                  !strcmp(n->name, "Left Leg") ? LIMB_LEFT_LEG : !strcmp(n->name, "Right Leg") ? LIMB_RIGHT_LEG : LIMB_NONE;
        float top = cp.local.pos[1] + fabsf(p->scale.y) * 0.5f;
        bool arm = cp.limb == LIMB_LEFT_ARM || cp.limb == LIMB_RIGHT_ARM;
        cp.pivot = v3(cp.local.pos[0], arm ? top - 0.5f : top, cp.local.pos[2]);
        out.push_back(cp);
    }
    for (size_t i = 0; i < n->children.size(); i++) collectCharParts(n->children[i], feet, out);
}

// The body parts of a character model, posed relative to its feet.
static void characterParts(Node *model, std::vector<CharPart> &out) {
    out.clear();
    if (!model) return;
    Part *torso = findPartNamed(model, "Torso");
    V3 feet = torso ? v3(torso->cf.X, torso->cf.Y - CHAR_TORSO_HEIGHT, torso->cf.Z) : v3(0, 0, 0);
    collectCharParts(model, feet, out);
}

// Take the look of the loaded character model (content/fonts/character.rbxm).
static void characterSetModel(Node *model) { characterParts(model, player.parts); }
#endif

// Is the character overlapping anything at this feet position?
static bool characterOverlaps(V3 feet) {
    for (int s = 0; s < 3; s++) {
        V3 c = v3(feet.x, feet.y + charSphereY[s], feet.z);
        bool hit = false;
        collideForEachNear(c, CHAR_SPHERE_RADIUS, [&](const CollideShape &shape) {
            V3 n; float depth;
            if (!hit && collideSphere(shape, c, CHAR_SPHERE_RADIUS * 0.95f, &n, &depth)) hit = true;
        });
        if (hit) return true;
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
    player.climbing = false;
    player.standingOn = nullptr;
    player.ride = v3(0, 0, 0);
    player.seat = nullptr;
    player.fell = false;
    player.forcefield = (float)duration;
    player.active = true;
}

// Can this part move this frame: a loose one, or one a script or the server is
// moving? (Looked up rather than read through the pointer, which may be gone.)
static bool characterMovable(const Part *p) {
    const std::vector<CollideShape> *lists[2] = {&collideWorld.dynamic, &collideWorld.scripted};
    for (int l = 0; p && l < 2; l++)
        for (size_t i = 0; i < lists[l]->size(); i++)
            if ((*lists[l])[i].part == p) return true;
    return false;
}

// Resolve collisions at the current position, adjusting velocity. Returns
// true if a wall (not floor or ceiling) was hit.
static bool characterResolve() {
    bool wall = false;
    for (int iter = 0; iter < 4; iter++) {
        bool any = false;
        for (int s = 0; s < 3; s++) {
            V3 c = v3(player.pos.x, player.pos.y + charSphereY[s], player.pos.z);
            collideForEachNear(c, CHAR_SPHERE_RADIUS, [&](const CollideShape &shape) {
                V3 n; float depth;
                if (!collideSphere(shape, c, CHAR_SPHERE_RADIUS, &n, &depth)) return;
                any = true;
                if (shape.part && std::find(characterTouching.begin(), characterTouching.end(), shape.part) == characterTouching.end())
                    characterTouching.push_back(shape.part);
                float into = v3dot(player.vel, n);
                if (shape.body >= 0 && into < 0) {
                    // Push loose parts we walk or fall into.
                    V3 point = v3sub(c, v3mul(n, CHAR_SPHERE_RADIUS));
                    physicsPush(shape.body, point, v3mul(n, into * CHAR_MASS * CHAR_PUSH));
                }
                if (n.y > 0.7f) {           // floor, up to about 45 degrees
                    player.pos.y += depth / n.y;
                    player.grounded = true;
                    if (shape.part) player.standingOn = shape.part;
                    if (player.vel.y < 0) player.vel.y = 0;
                } else {
                    if (n.y > -0.7f) wall = true;
                    player.pos = v3add(player.pos, v3mul(n, depth));
                    if (into < 0) player.vel = v3sub(player.vel, v3mul(n, into));
                }
                c = v3(player.pos.x, player.pos.y + charSphereY[s], player.pos.z);
            });
        }
        if (!any) break;
    }
    return wall;
}

// Is there a truss just ahead (dir, on the ground plane) at body height?
static bool characterTrussAhead(V3 dir) {
    bool found = false;
    static const float heights[4] = {0.3f, 1.4f, 2.6f, 3.6f};
    for (int i = 0; i < 4 && !found; i++) {
        V3 c = v3(player.pos.x + dir.x * 1.2f, player.pos.y + heights[i], player.pos.z + dir.z * 1.2f);
        collideForEachNear(c, 0.4f, [&](const CollideShape &shape) {
            V3 n; float depth;
            if (!found && shape.part && shape.part->truss && collideSphere(shape, c, 0.4f, &n, &depth)) found = true;
        });
    }
    return found;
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

    // Sitting: the character goes where the seat goes until it jumps off
    if (player.seatDelay > 0) player.seatDelay -= dt;
    if (player.seat) {
        Part *s = player.seat;
        if (!jumpHeld && s->parent && s->transparency < 1.0f) {
            float half = (fabsf(s->cf.R10 * s->scale.x) + fabsf(s->cf.R11 * s->scale.y) + fabsf(s->cf.R12 * s->scale.z)) * 0.5f;
            // The torso's underside rests just above the seat
            player.pos = v3(s->cf.X, s->cf.Y + half + 1.0f - CHAR_TORSO_HEIGHT, s->cf.Z);
            player.yaw = atan2f(-s->cf.R02, -s->cf.R22) * 180.0f / (float)M_PI;      // facing its front
            player.vel = v3(0, 0, 0);
            player.grounded = true;
            player.climbing = false;
            player.standingOn = nullptr;
            player.ride = v3(0, 0, 0);
            player.walkAmount = 0;
            player.airAmount = -1;      // the sitting pose, here and to other players
            characterTouching.clear();
            return;
        }
        player.seat = nullptr;
        player.seatDelay = 1.0f;
        player.airAmount = 0;
        if (jumpHeld) player.vel.y = CHAR_JUMP_VELOCITY;
    }

    player.vel.x = wish.x * player.walkSpeed;
    player.vel.z = wish.z * player.walkSpeed;
    if (jumpHeld && player.grounded && !player.climbing) player.vel.y = CHAR_JUMP_VELOCITY;

    // Trusses: walk into one to grab it, then forward climbs and back goes down.
    if (player.climbDelay > 0) player.climbDelay -= dt;
    if (!player.climbing && wl > 0.2f && player.climbDelay <= 0) {
        V3 dir = v3norm(wish);
        if (characterTrussAhead(dir)) { player.climbing = true; player.climbDir = dir; }
    }
    if (player.climbing) {
        float toward = v3dot(wish, player.climbDir);
        if (jumpHeld && !player.grounded) {            // jump off, away from the truss
            player.climbing = false;
            player.climbDelay = 0.35f;
            player.vel = v3mul(player.climbDir, -player.walkSpeed * 0.6f);
            player.vel.y = CHAR_JUMP_VELOCITY * 0.7f;
        } else if (!characterTrussAhead(player.climbDir)) {
            player.climbing = false;
            // Off the top: a hop to get onto whatever is there
            if (toward > 0.3f) player.vel.y = 28.0f;
        } else if (player.grounded && toward < -0.3f) {
            player.climbing = false;                    // walked away at the bottom
        } else {
            float up = toward > 0.3f ? 1.0f : toward < -0.3f ? -1.0f : 0.0f;
            player.vel = v3mul(player.climbDir, up > 0 ? 2.0f : 0.0f);
            player.vel.y = up * CHAR_CLIMB_SPEED;
        }
    }

    // Turn to face the walking direction (the truss while climbing).
    if (player.climbing) {
        player.yaw = atan2f(player.climbDir.x, player.climbDir.z) * 180.0f / (float)M_PI;
    } else if (wl > 0.01f) {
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
    bool wasGrounded = player.grounded;
    player.grounded = false;
    characterTouching.clear();
    // Ride the part stood on: move as far as the spot under the feet has moved
    // since last frame, however it got there (physics, a script, the server
    // putting it right)
    if (wasGrounded && characterMovable(player.standingOn)) {
        const CFrame &f = player.standingOn->cf;
        const V3 &a = player.standAt;
        V3 spot = v3(f.X + f.R00 * a.x + f.R01 * a.y + f.R02 * a.z, f.Y + f.R10 * a.x + f.R11 * a.y + f.R12 * a.z,
                     f.Z + f.R20 * a.x + f.R21 * a.y + f.R22 * a.z);
        V3 moved = v3sub(spot, player.standWas);
        // (a part that jumped across the place takes nobody with it)
        if (v3len(moved) < 12.0f) {
            player.pos = v3add(player.pos, moved);
            // Averaged over a few frames, as corrections come in steps
            if (dt > 0) player.ride = v3add(v3mul(player.ride, 0.8f), v3mul(moved, 0.2f / dt));
        }
    } else if (wasGrounded) {
        player.ride = v3(0, 0, 0);
    } else {
        // In the air off something moving: carry on with it
        player.pos.x += player.ride.x * dt;
        player.pos.z += player.ride.z * dt;
    }
    player.standingOn = nullptr;
    for (int i = 0; i < steps; i++) {
        V3 start = player.pos;
        V3 moveH = v3(player.vel.x * h, 0, player.vel.z * h);
        if (!player.climbing) player.vel.y -= CHAR_GRAVITY * h;
        player.pos = v3add(player.pos, v3mul(player.vel, h));
        bool wall = characterResolve();

        // Step up a ledge we walked into, if there is room on top of it.
        float wanted = v3len(moveH);
        if (wall && wasGrounded && wanted > 1e-4f) {
            V3 moved = v3sub(player.pos, start);
            float progress = (moved.x * moveH.x + moved.z * moveH.z) / (wanted * wanted);
            if (progress < 0.5f) {
                for (float up = 0.3f; up <= CHAR_STEP_UP + 1e-3f; up += 0.3f) {
                    V3 cand = v3add(v3add(start, moveH), v3(0, up, 0));
                    if (!characterOverlaps(cand)) {
                        player.pos = cand;
                        if (player.vel.y < 0) player.vel.y = 0;
                        player.grounded = true;
                        break;
                    }
                }
            }
        }
        if (player.grounded) wasGrounded = true;
    }

    if (player.grounded && characterMovable(player.standingOn)) {
        const CFrame &f = player.standingOn->cf;
        V3 d = v3(player.pos.x - f.X, player.pos.y - f.Y, player.pos.z - f.Z);
        player.standWas = player.pos;
        player.standAt = v3(f.R00 * d.x + f.R10 * d.y + f.R20 * d.z, f.R01 * d.x + f.R11 * d.y + f.R21 * d.z,
                            f.R02 * d.x + f.R12 * d.y + f.R22 * d.z);
    }
    if (player.climbing) player.ride = v3(0, 0, 0);

    // Animation state
    float moving = ((player.grounded || player.climbing) && wl > 0.01f) ? 1.0f : 0.0f;
    player.walkAmount += (moving - player.walkAmount) * fminf(dt * 10.0f, 1.0f);
    float air = player.climbing ? 0.8f : player.grounded ? 0.0f : 1.0f;     // arms up
    player.airAmount += (air - player.airAmount) * fminf(dt * 10.0f, 1.0f);
    // Stepping onto a seat sits down in it
    for (size_t i = 0; i < characterTouching.size() && !player.seat && player.seatDelay <= 0; i++) {
        Part *p = characterTouching[i];
        if ((!strcmp(p->type, "Seat") || !strcmp(p->type, "VehicleSeat")) && p->cf.R11 > 0.8f &&
            player.pos.y > p->cf.Y - 0.5f) player.seat = p;
    }
    player.walkPhase = fmodf(player.walkPhase + dt * 9.0f * moving, 2.0f * (float)M_PI);

    if (player.forcefield > 0) player.forcefield -= dt;
    // Fallen off the world: it stays there, dead, until the game respawns it
    if (player.pos.y < CHAR_FALLEN_HEIGHT) {
        player.pos.y = CHAR_FALLEN_HEIGHT;
        player.vel = v3(0, 0, 0);
        player.fell = true;
    }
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

    // Keep the camera in front of solid, mostly opaque parts.
    float dist = collideRaycast(player.camTarget, back, player.camDist, [](const CollideShape &s) {
        return s.part && s.part->transparency > 0.5f;
    });
    if (dist < player.camDist) dist = fmaxf(dist - 0.5f, 1.0f);
    player.camEye = v3add(player.camTarget, v3mul(back, dist));

    // Distance culling in render_transformed_shape uses the old camera globals.
    camera_x = -player.camEye.x;
    camera_y = -player.camEye.y;
    camera_z = -player.camEye.z;
}

#ifndef OB_SERVER
// a * b for Xforms (apply b, then a)
static Xform xformMul(const Xform &a, const Xform &b) {
    Xform r;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++)
            r.ax[i][k] = a.ax[0][k] * b.ax[i][0] + a.ax[1][k] * b.ax[i][1] + a.ax[2][k] * b.ax[i][2];
    for (int k = 0; k < 3; k++)
        r.pos[k] = a.pos[k] + a.ax[0][k] * b.pos[0] + a.ax[1][k] * b.pos[1] + a.ax[2][k] * b.pos[2];
    return r;
}

static Xform xformRotX(float deg, V3 pivot) {
    float a = deg * (float)M_PI / 180.0f, c = cosf(a), s = sinf(a);
    Xform r = {{{1, 0, 0}, {0, c, s}, {0, -s, c}}, {0, 0, 0}};
    // rotate about pivot: p' = R (p - pivot) + pivot
    r.pos[0] = 0;
    r.pos[1] = pivot.y - (c * pivot.y - s * pivot.z);
    r.pos[2] = pivot.z - (s * pivot.y + c * pivot.z);
    return r;
}

// Draw a character standing at pos, in a walking or jumping pose.
static void characterDraw(const std::vector<CharPart> &parts, V3 pos, float yaw, float walkPhase,
                          float walkAmount, float airAmount, bool forcefield, bool holding = false) {
    float y = yaw * (float)M_PI / 180.0f, cy = cosf(y), sy = sinf(y);
    Xform root = {{{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}, {pos.x, pos.y, pos.z}};

    float swing = sinf(walkPhase) * 45.0f * walkAmount;
    for (size_t i = 0; i < parts.size(); i++) {
        const CharPart &cp = parts[i];
        // Negative angles swing forward (+Z). Arms swing against the legs.
        float angle = 0;
        switch (cp.limb) {
            case LIMB_LEFT_ARM:  angle =  swing + airAmount * -160.0f; break;
            case LIMB_RIGHT_ARM: angle = -swing + airAmount * -160.0f; break;
            case LIMB_LEFT_LEG:  angle = -swing; break;
            case LIMB_RIGHT_LEG: angle =  swing; break;
        }
        if (holding && cp.limb == LIMB_RIGHT_ARM) angle = -90.0f;
        if (airAmount < -0.5f)      // sitting: legs out in front, arms a little forward
            angle = cp.limb == LIMB_LEFT_LEG || cp.limb == LIMB_RIGHT_LEG ? -90.0f : cp.limb == LIMB_NONE ? 0.0f : -35.0f;
        Xform x = cp.local;
        if (angle != 0) x = xformMul(xformRotX(angle, cp.pivot), x);
        drawPartAt(cp.part, xformMul(root, x));
    }
    if (forcefield) {
        // ForceField: a translucent bubble around the character.
        float size[3] = {6, 7, 6}, off[3] = {0, 2.5f, 0};
        unsigned char rgba[4];
        brickColorRGBA(23, 0.75f, rgba);
        drawShapeAt(VIS_SPHERE, size, off, root, rgba);
    }
}

static void characterRender() {
    if (!player.active) return;
    characterDraw(player.parts, player.pos, player.yaw, player.walkPhase, player.walkAmount, player.airAmount,
                  player.forcefield > 0, player.holding);
}
#endif

#endif // _CHARACTER_H_
