/*
    Characters that aren't players: a model with a Humanoid and a Torso walks
    where a script tells it to (Humanoid:MoveTo, Humanoid.Jump). While it walks
    its parts are anchored and moved together; at no health it falls apart.
    Included by game.h.
*/

#ifndef _GAME_NPC_H_
#define _GAME_NPC_H_

#define NPC_MAX 24

static std::vector<HumanoidNode*> gameWalkers;
static std::vector<std::pair<Node*, float> > gameFallen;     // the dead, and how long until they go

static void gameWalk(HumanoidNode *h) {
    if (std::find(gameWalkers.begin(), gameWalkers.end(), h) == gameWalkers.end() && gameWalkers.size() < NPC_MAX)
        gameWalkers.push_back(h);
}

static bool gameInside(Node *n, Node *model) {
    for (; n; n = n->parent) if (n == model) return true;
    return false;
}

static void gameDie(HumanoidNode *h, Node *model, const std::vector<Part*> &parts) {
    for (size_t i = 0; i < parts.size(); i++) parts[i]->anchored = false;
    gameStructureChanged(model, STRUCT_BREAK_JOINTS);
    gameStructureChanged(model, STRUCT_CHANGED);
    gameFallen.push_back(std::make_pair(model, 5.0f));
    h->afoot = false;
}

// One walker, one step. False once it is no longer walking.
static bool gameStepWalker(HumanoidNode *h, float dt) {
    Node *model = h->parent;
    if (!model || !gameInWorld(model)) return false;
    if (gameInCharacter(model)) {
#ifndef OB_SERVER
        // The player's own humanoid: a script may make it jump
        if (h == gameHumanoid && h->jump && player.grounded) player.vel.y = CHAR_JUMP_VELOCITY;
#endif
        h->jump = h->walking = false;
        return false;
    }
    Part *torso = findPartNamed(model, "Torso");
    if (!torso) return false;
    std::vector<Part*> parts;
    physicsCollectParts(model, parts);
    if (h->health <= 0) { gameDie(h, model, parts); return false; }
    if (!h->afoot) {
        h->afoot = true;
        h->fall = 0;
        float bottom = torso->cf.Y;
        for (size_t i = 0; i < parts.size(); i++) {
            float lo[3], hi[3];
            partBounds(parts[i], lo, hi);
            bottom = fminf(bottom, lo[1] + 0.05f);
            parts[i]->anchored = true;
        }
        h->foot = clamp(torso->cf.Y - bottom, 1.0f, 40.0f);
        gameStructureChanged(model, STRUCT_CHANGED);
    }
    auto skip = [model](const CollideShape &s) { return s.part && (!s.part->canCollide || gameInside(s.part, model)); };
    V3 at = v3(torso->cf.X, torso->cf.Y, torso->cf.Z), to = at;
    float feet = at.y - h->foot;
    V3 way = v3(h->walkTo[0] - at.x, 0, h->walkTo[2] - at.z);
    float far = v3len(way), turn = 0;
    bool grounded = h->grounded;
    if (h->walking && far > 1.0f) {
        way = v3mul(way, 1.0f / far);
        float step = fminf(h->walkSpeed * dt, far), reach = step + 1.2f;
        // A wall at chest height stops it; if there is room above, it jumps
        if (collideRaycast(v3(at.x, feet + h->foot, at.z), way, reach, skip) >= reach) {
            to.x += way.x * step;
            to.z += way.z * step;
        } else if (grounded && collideRaycast(v3(at.x, feet + h->foot + 3.5f, at.z), way, reach, skip) >= reach) {
            h->jump = true;
        }
        // Turn towards where it is going (a body's front is -Z)
        float now = atan2f(-torso->cf.R02, -torso->cf.R22), want = atan2f(way.x, way.z);
        float d = fmodf(want - now + 3 * (float)M_PI, 2 * (float)M_PI) - (float)M_PI;
        turn = clamp(d, -12.0f * dt, 12.0f * dt);
    } else {
        h->walking = false;
    }
    h->fall = fmaxf(h->fall - CHAR_GRAVITY * dt, -150.0f);
    if (h->jump && grounded) h->fall = CHAR_JUMP_VELOCITY;
    h->jump = false;
    float next = feet + h->fall * dt;
    h->grounded = false;
    if (h->fall <= 0) {
        // Ground under the new place, from a step's height above the feet
        float from = feet + 2.0f, length = 2.0f + fmaxf(0.0f, feet - next) + 0.1f;
        float d = collideRaycast(v3(to.x, from, to.z), v3(0, -1, 0), length, skip);
        if (d < length && next <= from - d + 0.05f) {
            next = from - d;
            h->fall = 0;
            h->grounded = true;
        }
    }
    to.y = next + h->foot;
    if (to.y < CHAR_FALLEN_HEIGHT) h->health = 0;
    V3 moved = v3sub(to, at);
    if (v3len(moved) < 0.001f && fabsf(turn) < 0.001f) return true;      // standing still
    float c = cosf(turn), s = sinf(turn);
    for (size_t i = 0; i < parts.size(); i++) {
        CFrame &f = parts[i]->cf;
        float x = f.X - at.x, z = f.Z - at.z;
        f.X = to.x + c * x + s * z;
        f.Y += moved.y;
        f.Z = to.z - s * x + c * z;
        float a[3] = {f.R00, f.R01, f.R02}, b[3] = {f.R20, f.R21, f.R22};
        f.R00 = c * a[0] + s * b[0]; f.R01 = c * a[1] + s * b[1]; f.R02 = c * a[2] + s * b[2];
        f.R20 = -s * a[0] + c * b[0]; f.R21 = -s * a[1] + c * b[1]; f.R22 = -s * a[2] + c * b[2];
    }
    markDirty(model, "walk");
    return true;
}

static void gameUpdateWalkers(float dt) {
    for (size_t i = 0; i < gameWalkers.size();) {
        if (gameStepWalker(gameWalkers[i], dt)) i++;
        else gameWalkers.erase(gameWalkers.begin() + i);
    }
    for (size_t i = 0; i < gameFallen.size();) {
        if ((gameFallen[i].second -= dt) > 0) { i++; continue; }
        if (gameInWorld(gameFallen[i].first)) setParent(gameFallen[i].first, nullptr);
        gameFallen.erase(gameFallen.begin() + i);
    }
}

#endif // _GAME_NPC_H_
