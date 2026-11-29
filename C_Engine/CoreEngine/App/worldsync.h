/*
    Keeping this device's world in step with the server's (see replicate.h).

    The game loads the same place file and simulates the same physics, but runs
    no scripts: objects are created, changed and removed as the server says, the
    server decides what is joined to what, and it corrects moving assemblies.
*/

#ifndef _WORLDSYNC_H_
#define _WORLDSYNC_H_

#include <unordered_map>

#define SYNC_SNAP_DISTANCE 4.0f     // further out than this, jump rather than glide

static std::unordered_map<uint32_t, Node*> syncNodes;

static void syncNumber(Node *n, uint32_t &next) {
    syncNodes[next++] = n;
    for (size_t i = 0; i < n->children.size(); i++) syncNumber(n->children[i], next);
}

// Straight after loading the place, before the game adds anything to it.
static void syncStart(Node *dataModel) {
    syncNodes.clear();
    uint32_t next = 1;
    syncNumber(dataModel, next);
}

static void syncStop() { syncNodes.clear(); }

static Node *syncFind(uint32_t id) {
    std::unordered_map<uint32_t, Node*>::iterator it = syncNodes.find(id);
    return it == syncNodes.end() ? nullptr : it->second;
}

struct SyncBatch {
    std::vector<Part*> removed, changed, seeds;
    std::vector<std::pair<Part*, std::vector<uint32_t> > > joints;
    std::vector<RepBody> bodies;
};

// A change to a decal or mesh changes how its part looks.
static void syncTouched(Node *n, SyncBatch &b) {
    if (Part *p = dynamic_cast<Part*>(n)) b.changed.push_back(p);
    else if (n && n->parent) if (Part *q = dynamic_cast<Part*>(n->parent)) b.changed.push_back(q);
}

static void syncLeaving(Node *n, SyncBatch &b) {
    std::vector<Part*> parts;
    gameCollectBodyParts(n, parts);
    b.removed.insert(b.removed.end(), parts.begin(), parts.end());
}

// The operations of one NET_WORLD frame. False for bad data.
static bool syncRead(const std::vector<unsigned char> &frame, SyncBatch &b) {
    NetReader r(frame.data(), frame.size());
    while (r.ok && r.left()) {
        int op = r.u8();
        if (op == REP_BODY) {
            RepBody body;
            if (!repReadBody(r, body)) return false;
            b.bodies.push_back(body);
            continue;
        }
        uint32_t id = r.u32();
        Node *n = syncFind(id);
        if (op == REP_CREATE) {
            Node *parent = syncFind(r.u32());
            Node *made = repReadObject(r, nullptr);
            if (!made) return false;
            if (n && n == gameWorld) { delete made; continue; }     // the world itself stays
            if (n && n->parent) {                          // replaced: the old one goes
                if (gameInWorld(n)) syncLeaving(n, b);
                n->Reparent(nullptr);
            }
            syncNodes[id] = made;
            if (parent) {
                made->SetParent(parent);
                syncTouched(made, b);
                if (Part *p = dynamic_cast<Part*>(made)) b.seeds.push_back(p);
            }
        } else if (op == REP_UPDATE) {
            Part *p = dynamic_cast<Part*>(n);
            bool anchored = p && p->anchored;
            vec3 scale = p ? p->scale : vec3();
            int shape = p ? p->shape : 0;
            Node *got = repReadObject(r, n);
            if (!got) return false;
            if (!n) { delete got; continue; }
            syncTouched(n, b);
            if (p && (anchored != p->anchored || shape != p->shape || scale.x != p->scale.x ||
                      scale.y != p->scale.y || scale.z != p->scale.z)) b.seeds.push_back(p);
        } else if (op == REP_MOVE) {
            Node *parent = syncFind(r.u32());
            if (!n || !parent || n == gameWorld) continue;
            bool loop = false;
            for (Node *q = parent; q; q = q->parent) loop |= q == n;
            if (loop) continue;
            if (gameInWorld(n) && !gameInWorld(parent)) syncLeaving(n, b);
            n->Reparent(parent);
            syncTouched(n, b);
        } else if (op == REP_REMOVE) {
            if (!n || n == gameWorld || !n->parent) continue;
            if (gameInWorld(n)) {
                syncLeaving(n, b);
                if (!dynamic_cast<Part*>(n)) syncTouched(n->parent, b);
            }
            n->Reparent(nullptr);
        } else if (op == REP_JOINTS) {
            unsigned count = r.u16();
            if (count > REP_MAX_JOINTS) return false;
            std::vector<uint32_t> ids(count);
            for (unsigned i = 0; i < count; i++) ids[i] = r.u32();
            if (Part *p = dynamic_cast<Part*>(n)) b.joints.push_back(std::make_pair(p, ids));
        } else {
            return false;
        }
    }
    return r.ok;
}

static bool syncSameWorld(Node *n) { return gameInWorld(n); }

// Join a part to exactly these parts.
static void syncSetJoints(Part *p, const std::vector<uint32_t> &ids, std::vector<Part*> &seeds) {
    std::vector<Part*> now;
    for (size_t i = 0; i < ids.size(); i++)
        if (Part *q = dynamic_cast<Part*>(syncFind(ids[i]))) if (q != p && gameInWorld(q)) now.push_back(q);
    std::sort(now.begin(), now.end());
    std::vector<Part*> before = physics.joints[p];
    std::sort(before.begin(), before.end());
    if (before == now) return;
    for (size_t i = 0; i < before.size(); i++) {
        if (std::binary_search(now.begin(), now.end(), before[i])) continue;
        std::vector<Part*> &v = physics.joints[before[i]];
        v.erase(std::remove(v.begin(), v.end(), p), v.end());
        seeds.push_back(before[i]);
    }
    for (size_t i = 0; i < now.size(); i++) {
        if (std::binary_search(before.begin(), before.end(), now[i])) continue;
        std::vector<Part*> &v = physics.joints[now[i]];
        if (std::find(v.begin(), v.end(), p) == v.end()) v.push_back(p);
        seeds.push_back(now[i]);
    }
    physics.joints[p] = now;
    seeds.push_back(p);
}

static void syncStructure(SyncBatch &b) {
    // Parts that left the world
    std::vector<Part*> gone;
    for (size_t i = 0; i < b.removed.size(); i++)
        if (!gameInWorld(b.removed[i])) gone.push_back(b.removed[i]);
    std::sort(gone.begin(), gone.end());
    gone.erase(std::unique(gone.begin(), gone.end()), gone.end());
    if (!gone.empty()) {
        std::unordered_map<Part*, char> isGone;
        for (size_t i = 0; i < gone.size(); i++) isGone[gone[i]] = 1;
        for (size_t i = 0; i < gone.size(); i++) {
            Part *p = gone[i];
            p->simulated = p->scriptDynamic = false;
            collideRemovePart(p);
            batchHidePart(p);
            // Faces hidden against it show again: draw its neighbours live
            std::vector<Part*> &near = physics.joints[p];
            for (size_t k = 0; k < near.size(); k++)
                if (!isGone.count(near[k]) && !near[k]->simulated && gameInWorld(near[k])) gameMakeScripted(near[k]);
        }
        size_t w = 0;
        for (size_t i = 0; i < gameScriptedParts.size(); i++)
            if (!isGone.count(gameScriptedParts[i])) gameScriptedParts[w++] = gameScriptedParts[i];
        gameScriptedParts.resize(w);
    }
    // New and changed parts are drawn and collided live until they settle
    for (size_t i = 0; i < b.changed.size(); i++)
        if (gameInWorld(b.changed[i])) gameMakeScripted(b.changed[i]);

    for (size_t i = 0; i < b.joints.size(); i++)
        if (gameInWorld(b.joints[i].first)) syncSetJoints(b.joints[i].first, b.joints[i].second, b.seeds);

    if (gone.empty() && b.seeds.empty()) return;
    physicsRestructure(std::vector<Part*>(), gone, b.seeds, std::vector<Part*>(), syncSameWorld, gameMakeMoving, gameMakeStill);
    physicsSyncParts();
    gameMovingParts.clear();
    for (size_t i = 0; i < physics.bodies.size(); i++)
        for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
            gameMovingParts.push_back(physics.bodies[i].parts[k].part);
}

// Put assemblies where the server has them: small errors are eased out.
static void syncBodies(const std::vector<RepBody> &bodies) {
    if (bodies.empty()) return;
    std::unordered_map<Part*, std::pair<int, int> > where;
    for (size_t i = 0; i < physics.bodies.size(); i++)
        if (!physics.bodies[i].removed)
            for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
                where[physics.bodies[i].parts[k].part] = std::make_pair((int)i, (int)k);
    bool moved = false;
    for (size_t i = 0; i < bodies.size(); i++) {
        const RepBody &s = bodies[i];
        Part *p = dynamic_cast<Part*>(syncFind(s.id));
        if (!p || !gameInWorld(p)) continue;
        M3 R;
        repQuatToMat(s.q, R.m);
        V3 at = v3(s.pos[0], s.pos[1], s.pos[2]);
        std::unordered_map<Part*, std::pair<int, int> >::iterator it = where.find(p);
        if (it == where.end()) continue;        // the joints haven't arrived yet
        Body &b = physics.bodies[it->second.first];
        const BodyPart &bp = b.parts[it->second.second];
        M3 bodyR = m3mulm(R, m3transpose(bp.localR));
        V3 pos = v3sub(at, m3mul(bodyR, bp.localP));
        bool asleep = (s.flags & REP_BODY_ASLEEP) != 0;
        float off = v3len(v3sub(pos, b.pos)), turned = 0;
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) turned += fabsf(bodyR.m[r][c] - b.R.m[r][c]);
        if (asleep && b.asleep && off < 0.1f && turned < 0.1f) continue;
        if (!asleep && off < SYNC_SNAP_DISTANCE && turned < 1.0f) {
            b.pos = v3add(b.pos, v3mul(v3sub(pos, b.pos), 0.5f));
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) b.R.m[r][c] = (b.R.m[r][c] + bodyR.m[r][c]) * 0.5f;
            m3orthonormalize(b.R);
        } else {
            b.pos = pos;
            b.R = bodyR;
        }
        bodyUpdateWorldInertia(b);
        b.vel = v3(s.vel[0], s.vel[1], s.vel[2]);
        b.angVel = v3(s.angVel[0], s.angVel[1], s.angVel[2]);
        b.asleep = asleep;
        b.sleepTimer = b.restTimer = 0;
        b.restPos = b.pos;
        moved = true;
    }
    if (moved) physicsSyncParts();
}

// Once a frame online: apply what arrived. False if it made no sense.
static bool syncApply() {
    if (!net.world.empty()) {
        SyncBatch b;
        for (size_t i = 0; i < net.world.size(); i++)
            if (!syncRead(net.world[i], b)) return false;
        net.world.clear();
        syncStructure(b);
        syncBodies(b.bodies);
    }
    syncBodies(net.bodies);
    net.bodies.clear();
    if (net.selfFresh && gameHumanoid) {
        net.selfFresh = false;
        bool wasDead = gameHumanoid->health <= 0;
        gameHumanoid->health = net.health;
        gameHumanoid->maxHealth = net.maxHealth;
        gameHumanoid->walkSpeed = net.walkSpeed;
        if (wasDead && net.health > 0) characterSpawn(gameWorld);
    }
    if (net.teleported) {
        net.teleported = false;
        gameTeleportCharacter(net.teleport[0], net.teleport[1] + CHAR_TORSO_HEIGHT, net.teleport[2]);
    }
    return true;
}

#endif // _WORLDSYNC_H_
