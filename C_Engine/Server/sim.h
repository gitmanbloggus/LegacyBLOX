/*
    The server's world: the game engine without drawing. It runs the place's
    physics and Scripts, gives every player a character that follows what their
    device reports, and works out what has changed so it can be sent to them.
*/

#ifndef _SIM_H_
#define _SIM_H_

#include <algorithm>
#include <unordered_map>
#include <sys/stat.h>

#include "../CoreEngine/mathHelper.h"
#include "../CoreEngine/Node/nodes.h"
#include "../CoreEngine/color.h"
#include "../rbxl.h"
#include "../CoreEngine/Game/game.h"
#include "../CoreEngine/Net/replicate.h"
#include "../CoreEngine/Net/guiwire.h"

#include "source.h"

// ---- players ---------------------------------------------------------------------

struct SimPlayer {
    bool under = false;         // below the world
    int id = 0;
    int user = 0;               // the account (0: a guest)
    std::string name, saved;    // saved: their data as last written
    PlayerNode *player = nullptr;
    Node *model = nullptr;
    HumanoidNode *humanoid = nullptr;
    std::vector<Part*> parts;               // the character's, in gameBody order
    NetCharState state;
    bool hasState = false;
    V3 lastPos;                             // where the character was a step ago
    std::vector<Part*> touching;
    Part *held = nullptr;                   // by the move tool
    float respawn = 0, teleportHold = 0, toolWait = 0, regen = 0;
    V3 teleportTo;

    // Waiting to be sent
    bool selfDirty = true, teleported = false;
    float sentHealth = -1, sentMax = -1, sentSpeed = -1;
    bool sentHolding = false;
};

static std::vector<SimPlayer*> simPlayers;
static std::vector<int> simTools;           // the place's building tools

static void simPlaceCharacter(SimPlayer &p, V3 feet, float yaw) {
    for (size_t i = 0; i < p.parts.size(); i++) gamePosePart(p.parts[i], (int)i, feet, yaw);
}

static void simForgetCharacter(SimPlayer &p) {
    if (!p.model) return;
    Node *old = p.model;
    setParent(old, nullptr);
    gameCharacters.erase(std::remove(gameCharacters.begin(), gameCharacters.end(), old), gameCharacters.end());
    p.model = nullptr;
    p.humanoid = nullptr;
    p.parts.clear();
}

// A new character model in Workspace, as on joining and after dying.
static void simNewCharacter(SimPlayer &p) {
    simForgetCharacter(p);
    Node *model = new Node;
    snprintf(model->name, sizeof(model->name), "%s", p.name.c_str());
    snprintf(model->type, sizeof(model->type), "Model");
    model->parent = nullptr;
    for (int i = 0; i < 6; i++) {
        Part *q = new Part;
        snprintf(q->name, sizeof(q->name), "%s", gameBody[i].name);
        snprintf(q->type, sizeof(q->type), "Part");
        q->scale.x = gameBody[i].size[0]; q->scale.y = gameBody[i].size[1]; q->scale.z = gameBody[i].size[2];
        q->color = gameBody[i].color;
        q->anchored = false;
        q->canCollide = false;
        q->simulated = true;
        q->parent = nullptr;
        q->SetParent(model);
        p.parts.push_back(q);
    }
    p.humanoid = new HumanoidNode;
    snprintf(p.humanoid->name, sizeof(p.humanoid->name), "Humanoid");
    snprintf(p.humanoid->type, sizeof(p.humanoid->type), "Humanoid");
    p.humanoid->parent = nullptr;
    p.humanoid->SetParent(model);
    simPlaceCharacter(p, p.lastPos, p.state.yaw);
    gameCharacters.push_back(model);
    p.model = model;
    p.player->character = model;
    p.touching.clear();
    setParent(model, gameWorld);
}

static SimPlayer *simFindPlayer(int id) {
    for (size_t i = 0; i < simPlayers.size(); i++)
        if (simPlayers[i]->id == id) return simPlayers[i];
    return nullptr;
}

// What scripts save for a signed-in player (SaveNumber and the like) is kept
// in a file beside the place, so it is there on the next visit.
static std::string simSaves;                    // the folder

static std::string simSaveEscape(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == '\\') r += "\\\\";
        else if (s[i] == '\t') r += "\\t";
        else if (s[i] == '\n') r += "\\n";
        else r += s[i];
    return r;
}

static std::string simSaveFile(int user) {
    char name[32];
    snprintf(name, sizeof(name), "/%d.txt", user);
    return simSaves + name;
}

static void simLoadData(PlayerNode *p, int user) {
    FILE *f = user && !simSaves.empty() ? fopen(simSaveFile(user).c_str(), "rb") : nullptr;
    if (!f) return;
    std::string key, part;
    for (int c; (c = fgetc(f)) != EOF && p->data.size() < 64;) {
        if (c == '\t') { key = part; part.clear(); }
        else if (c == '\n') { if (!key.empty()) p->data[key] = part; key.clear(); part.clear(); }
        else if (part.size() < 1100) {
            if (c == '\\') {
                c = fgetc(f);
                c = c == 't' ? '\t' : c == 'n' ? '\n' : '\\';
            }
            part += (char)c;
        }
    }
    fclose(f);
}

static void simSaveData(SimPlayer &p) {
    if (!p.user || simSaves.empty() || !p.player) return;
    std::string text;
    for (std::map<std::string, std::string>::iterator it = p.player->data.begin(); it != p.player->data.end(); ++it)
        text += simSaveEscape(it->first) + "\t" + simSaveEscape(it->second) + "\n";
    if (text == p.saved) return;
    mkdir(simSaves.c_str(), 0700);
    std::string path = simSaveFile(p.user), beside = path + ".new";
    FILE *f = fopen(beside.c_str(), "wb");
    bool ok = f && fwrite(text.data(), 1, text.size(), f) == text.size();
    if (f) ok = fclose(f) == 0 && ok;
    if (ok && !rename(beside.c_str(), path.c_str())) p.saved = text;
}

static void simAddPlayer(int id, const std::string &name, int user) {
    Node *players = scripts.players;
    SimPlayer *p = new SimPlayer;
    p->id = id;
    p->name = name;
    p->lastPos = v3(0, 100, 0);
    PlayerNode *pl = new PlayerNode;
    snprintf(pl->name, sizeof(pl->name), "%s", name.c_str());
    snprintf(pl->type, sizeof(pl->type), "Player");
    pl->userId = id;
    pl->parent = nullptr;
    const char *holders[2] = {"Backpack", "PlayerGui"};
    for (int i = 0; i < 2; i++) {
        Node *h = new Node;
        snprintf(h->name, sizeof(h->name), "%s", holders[i]);
        snprintf(h->type, sizeof(h->type), "%s", holders[i]);
        h->parent = nullptr;
        h->SetParent(pl);
    }
    p->player = pl;
    p->user = user;
    simLoadData(pl, user);
    simPlayers.push_back(p);
    simNewCharacter(*p);
    pl->SetParent(players);
    fireEvent(players, EV_CHILD_ADDED, pl);
    fireEvent(players, EV_PLAYER_ADDED, pl);
    gameGiveGui(pl);
    gameGiveTools(pl);
}

// A player's GUI as it is now, and a tap on one of its buttons (by its place in
// the list last sent to them)
static void simGui(int id, std::vector<GuiElem> &out) {
    SimPlayer *p = simFindPlayer(id);
    guiFlatten(p ? findChildNamed(p->player, "PlayerGui") : nullptr, out);
}
static void simClick(int id, Node *button) {
    SimPlayer *p = simFindPlayer(id);
    if (p && gameIsTool(button)) gameToggleTool(p->player, button);
    else scriptClick(button);
}

static void simRemovePlayer(int id) {
    for (size_t i = 0; i < simPlayers.size(); i++) {
        if (simPlayers[i]->id != id) continue;
        SimPlayer *p = simPlayers[i];
        simSaveData(*p);
        gameUnequip(p->player);
        simForgetCharacter(*p);
        setParent(p->player, nullptr);
        simPlayers.erase(simPlayers.begin() + i);
        delete p;
        return;
    }
}

static void simPlayerState(int id, const NetCharState &s) {
    SimPlayer *p = simFindPlayer(id);
    if (!p) return;
    if (!p->hasState) p->lastPos = v3(s.x, s.y, s.z);
    p->state = s;
    p->hasState = true;
}

static void simKill(SimPlayer &p) {
    if (!p.humanoid || p.humanoid->health <= 0) return;
    p.humanoid->health = 0;
    fireEvent(p.humanoid, EV_DIED, nullptr);
}

static void simExplodePlayers(V3 at, float radius) {
    for (size_t i = 0; i < simPlayers.size(); i++) {
        SimPlayer &p = *simPlayers[i];
        V3 d = v3sub(v3(p.lastPos.x, p.lastPos.y + CHAR_TORSO_HEIGHT, p.lastPos.z), at);
        if (p.hasState && !(p.state.flags & NET_FLAG_FORCEFIELD) && v3len(d) < radius) simKill(p);
    }
}

// The 2007 Player.Chatted event, for the place's scripts
static void simChatted(int id, const std::string &text) {
    if (SimPlayer *p = simFindPlayer(id)) fireEventString(p->player, EV_CHATTED, text.c_str());
}

static void simReset(int id) {
    if (SimPlayer *p = simFindPlayer(id)) simKill(*p);
}

static void simTool(int id, int tool, V3 origin, V3 dir) {
    SimPlayer *p = simFindPlayer(id);
    if (!p || p->toolWait > 0 || !(v3len(dir) > 0.5f) || (p->humanoid && p->humanoid->health <= 0)) return;
    HeldTool *h = gameHolding(p->player);
    if (tool == TOOL_NONE) {            // a click with a scripted tool
        p->toolWait = 0.1f;
        gameClickTool(p->player, origin, v3norm(dir));
        return;
    }
    // A building tool: one of the place's, or the one in hand
    if (std::find(simTools.begin(), simTools.end(), tool) == simTools.end() && !(h && gameBinTool(h->tool) == tool)) return;
    p->toolWait = 0.15f;
    gameHeldPart = p->held;
    gameUseTool(tool, origin, v3norm(dir));
    p->held = gameHeldPart;
    gameHeldPart = nullptr;
}

// Touched events and pushing loose parts: what a character standing here touches,
// checked along the way it moved since the last step.
static void simContacts(SimPlayer &p, V3 from, V3 to, float dt) {
    std::vector<Part*> now;
    std::vector<int> limb;
    V3 move = v3sub(to, from);
    float dist = v3len(move);
    int steps = dist > 20 ? 1 : (int)(dist / 0.5f) + 1;       // not across a teleport
    V3 vel = dt > 0 && dist <= 20 ? v3mul(move, 1.0f / dt) : v3(0, 0, 0);
    for (int k = 1; k <= steps; k++) {
        V3 feet = dist > 20 ? to : v3add(from, v3mul(move, (float)k / steps));
        for (int s = 0; s < 3; s++) {
            V3 c = v3(feet.x, feet.y + charSphereY[s], feet.z);
            collideForEachNear(c, CHAR_SPHERE_RADIUS + 0.15f, [&](const CollideShape &shape) {
                V3 n; float depth;
                if (!shape.part || !collideSphere(shape, c, CHAR_SPHERE_RADIUS + 0.15f, &n, &depth)) return;
                if (std::find(now.begin(), now.end(), shape.part) == now.end()) {
                    now.push_back(shape.part);
                    limb.push_back(s == 0 ? 4 : 0);             // the left leg, else the torso
                }
                float into = v3dot(vel, n);
                // (the physics source's own device pushes what it walks into)
                if (k == steps && shape.body >= 0 && into < -0.5f && depth > 0.15f && p.id != simSource.player)
                    physicsPush(shape.body, v3sub(c, v3mul(n, CHAR_SPHERE_RADIUS)), v3mul(n, into * CHAR_MASS * CHAR_PUSH * 0.5f));
            });
        }
    }
    for (size_t i = 0; i < now.size(); i++)
        if (std::find(p.touching.begin(), p.touching.end(), now[i]) == p.touching.end() &&
            limb[i] < (int)p.parts.size() && p.parts[limb[i]]->parent)
            fireEvent(now[i], EV_TOUCHED, p.parts[limb[i]]);
    p.touching.swap(now);
}

struct SimTrack {
    uint32_t id = 0;
    bool world = false, pristineWorld = false;
    Node *parent = nullptr, *pristineParent = nullptr;
    uint64_t hash = 0, pristineHash = 0, joints = 0, pristineJoints = 0;
    uint32_t seen = 0;
};

static std::unordered_map<Node*, SimTrack> simTracks;

static double simLastStructure = -1e9;

static void simStep(float dt) {
    for (size_t i = 0; i < simPlayers.size(); i++) {
        SimPlayer &p = *simPlayers[i];
        if (p.toolWait > 0) p.toolWait -= dt;
        if (!p.hasState || !p.model) continue;
        V3 at = v3(p.state.x, p.state.y, p.state.z);
        if (p.teleportHold > 0) {
            // Moved by a script: ignore the device until it has caught up
            p.teleportHold -= dt;
            if (v3len(v3sub(at, p.teleportTo)) < 8) p.teleportHold = 0;
            else at = p.teleportTo;
        }
        simPlaceCharacter(p, at, p.state.yaw);
        gamePoseHeld(p.player, at, p.state.yaw, dt);
        bool alive = p.humanoid->health > 0;
        if (alive) simContacts(p, p.lastPos, at, dt);
        p.lastPos = at;
    }

    // Where each torso was put, to notice scripts moving it
    std::vector<V3> torso(simPlayers.size());
    for (size_t i = 0; i < simPlayers.size(); i++) {
        Part *t = simPlayers[i]->parts.empty() ? nullptr : simPlayers[i]->parts[0];
        torso[i] = t ? v3(t->cf.X, t->cf.Y, t->cf.Z) : v3(0, 0, 0);
    }

    scriptStep(dt);
    if (gameStructDirty && scripts.time - simLastStructure >= STRUCTURE_GAP) {
        simLastStructure = scripts.time;
        gameApplyStructure();
    }

    for (size_t i = 0; i < simPlayers.size(); i++) {
        SimPlayer &p = *simPlayers[i];
        if (!p.model) continue;
        Part *t = p.parts[0];
        V3 now = v3(t->cf.X, t->cf.Y, t->cf.Z);
        if (p.hasState && v3len(v3sub(now, torso[i])) > 0.5f) {
            p.teleportTo = p.lastPos = v3(now.x, now.y - CHAR_TORSO_HEIGHT, now.z);
            p.teleportHold = 3;
            p.teleported = true;
        }
        // Without a head, torso or humanoid (or the model) a character is dead
        bool whole = p.model->parent && t->parent == p.model && p.parts[1]->parent == p.model && p.humanoid->parent == p.model;
        if (!whole) simKill(p);
        // Falling off the world kills, once: the device still reports the spot
        // for a moment after the character is new
        bool under = p.hasState && p.state.y <= CHAR_FALLEN_HEIGHT + 1;
        if (under && !p.under) { p.teleportHold = 0; simKill(p); }
        p.under = under;
        if (p.humanoid->health <= 0) {
            p.held = nullptr;
            if ((p.respawn += dt) >= 5.0f) {             // 2007: about five seconds after dying
                p.respawn = 0;
                p.teleportHold = 0;
                simNewCharacter(p);
                gameGiveTools(p.player);
            }
        } else {
            p.respawn = 0;
        }
        gameRegenerate(p.humanoid, p.regen, dt);
        bool holding = p.held != nullptr;
        if (p.humanoid->health != p.sentHealth || p.humanoid->maxHealth != p.sentMax ||
            p.humanoid->walkSpeed != p.sentSpeed || holding != p.sentHolding) {
            p.sentHealth = p.humanoid->health;
            p.sentMax = p.humanoid->maxHealth;
            p.sentSpeed = p.humanoid->walkSpeed;
            p.sentHolding = holding;
            p.selfDirty = true;
        }
    }

    gameUpdateWalkers(dt);
    gameUpdateScriptedParts();
    if (!simSource.player) { physicsUpdate(dt); return; }
    simSourceDetect();
    if (!simSource.arrived.empty()) {
        // The assemblies, by the number any of their parts goes by
        std::unordered_map<uint32_t, std::pair<int, int> > where;
        for (size_t i = 0; i < physics.bodies.size(); i++)
            for (size_t k = 0; k < physics.bodies[i].parts.size(); k++) {
                std::unordered_map<Node*, SimTrack>::iterator it = simTracks.find(physics.bodies[i].parts[k].part);
                if (it != simTracks.end()) where[it->second.id] = std::make_pair((int)i, (int)k);
            }
        simSourceApply(where);
    }
}

// ---- what changed ----------------------------------------------------------------

static uint32_t simNextId = 1, simPass = 0;
static Node *simDataModel = nullptr;

static void simNumber(Node *n) {
    simTracks[n].id = simNextId++;
    for (size_t i = 0; i < n->children.size(); i++) simNumber(n->children[i]);
}

static SimTrack &simTrack(Node *n) {
    SimTrack &t = simTracks[n];
    if (!t.id) t.id = simNextId++;
    return t;
}

// Parts the physics is moving: their position travels as bodies, not as changes.
static std::unordered_map<Part*, char> simMoving;
static void simFindMoving() {
    simMoving.clear();
    for (size_t i = 0; i < physics.bodies.size(); i++)
        if (!physics.bodies[i].removed)
            for (size_t k = 0; k < physics.bodies[i].parts.size(); k++) simMoving[physics.bodies[i].parts[k].part] = 1;
}

static uint64_t simObject(Node *n, NetWriter &w) {
    w.data.clear();
    int cfAt = repWriteObject(w, n);
    if (cfAt >= 0 && simMoving.count(static_cast<Part*>(n))) {
        std::vector<unsigned char> masked = w.data;
        memset(masked.data() + cfAt, 0, 48);
        masked.push_back(1);
        return netHash(masked.data(), masked.size());
    }
    return netHash(w.data.data(), w.data.size());
}

// The ids a part is joined to, among the objects in the world.
static uint64_t simJointIds(Part *p, std::vector<uint32_t> &ids) {
    ids.clear();
    std::unordered_map<Part*, std::vector<Part*> >::iterator it = physics.joints.find(p);
    if (it == physics.joints.end()) return 0;
    for (size_t i = 0; i < it->second.size(); i++) {
        std::unordered_map<Node*, SimTrack>::iterator t = simTracks.find(it->second[i]);
        if (t != simTracks.end() && t->second.world) ids.push_back(t->second.id);
    }
    if (ids.empty()) return 0;
    std::sort(ids.begin(), ids.end());
    if (ids.size() > REP_MAX_JOINTS) ids.resize(REP_MAX_JOINTS);
    return netHash((const unsigned char *)ids.data(), ids.size() * sizeof(uint32_t));
}

// NET_WORLD frames being filled.
struct SimOps {
    std::vector<unsigned char> *out;
    NetWriter frame;
    explicit SimOps(std::vector<unsigned char> *o) : out(o) {}
    void add(const NetWriter &op) {
        if (frame.data.size() + op.data.size() > REP_FRAME_FILL) flush();
        frame.bytes(op.data.data(), op.data.size());
    }
    void flush() {
        if (!frame.data.empty()) netFrame(*out, NET_WORLD, frame);
        frame.data.clear();
    }
    void object(int op, uint32_t id, uint32_t parent, const NetWriter &blob) {
        NetWriter w;
        w.u8(op); w.u32(id);
        if (op == REP_CREATE) w.u32(parent);
        w.bytes(blob.data.data(), blob.data.size());
        add(w);
    }
    void simple(int op, uint32_t id, uint32_t parent) {
        NetWriter w;
        w.u8(op); w.u32(id);
        if (op == REP_MOVE) w.u32(parent);
        add(w);
    }
    void joints(uint32_t id, const std::vector<uint32_t> &ids) {
        NetWriter w;
        w.u8(REP_JOINTS); w.u32(id); w.u16((unsigned)ids.size());
        for (size_t i = 0; i < ids.size(); i++) w.u32(ids[i]);
        add(w);
    }
};

// Everything in Workspace but the characters, parents before children.
static void simWalk(Node *n, std::vector<Node*> &out) {
    for (size_t i = 0; i < n->children.size(); i++) {
        Node *c = n->children[i];
        if (std::find(gameCharacters.begin(), gameCharacters.end(), c) != gameCharacters.end()) {
            // but the tool it holds is seen, as if it lay in the Workspace
            for (size_t k = 0; k < c->children.size(); k++)
                if (gameIsTool(c->children[k])) { out.push_back(c->children[k]); simWalk(c->children[k], out); }
            continue;
        }
        out.push_back(c);
        simWalk(c, out);
    }
}

// The parent players are told of
static Node *simParentOf(Node *n) {
    return std::find(gameCharacters.begin(), gameCharacters.end(), n->parent) != gameCharacters.end() ? gameWorld : n->parent;
}

// The changes since the last call, as NET_WORLD frames appended to out.
static void simChanges(std::vector<unsigned char> &out) {
    simPass++;
    simFindMoving();
    static std::vector<Node*> nodes;
    nodes.clear();
    simWalk(gameWorld, nodes);
    SimOps ops(&out);
    NetWriter blob;
    for (size_t i = 0; i < nodes.size(); i++) {
        Node *n = nodes[i];
        SimTrack &t = simTrack(n);
        uint64_t h = simObject(n, blob);
        if (!t.world) {
            ops.object(REP_CREATE, t.id, simTrack(simParentOf(n)).id, blob);
            t.joints = 0;
        } else {
            if (t.parent != simParentOf(n)) ops.simple(REP_MOVE, t.id, simTrack(simParentOf(n)).id);
            if (t.hash != h) ops.object(REP_UPDATE, t.id, 0, blob);
        }
        t.world = true;
        t.parent = simParentOf(n);
        t.hash = h;
        t.seen = simPass;
    }
    std::vector<uint32_t> ids;
    for (size_t i = 0; i < nodes.size(); i++) {
        Part *p = dynamic_cast<Part*>(nodes[i]);
        if (!p) continue;
        SimTrack &t = simTracks[p];
        uint64_t h = simJointIds(p, ids);
        if (h != t.joints) { ops.joints(t.id, ids); t.joints = h; }
    }
    for (std::unordered_map<Node*, SimTrack>::iterator it = simTracks.begin(); it != simTracks.end(); ++it) {
        SimTrack &t = it->second;
        if (t.world && t.seen != simPass && it->first != gameWorld) {
            ops.simple(REP_REMOVE, t.id, 0);
            t.world = false;
        }
    }
    ops.flush();
}

static bool gameBodyState(const Body &b, RepBody &r) {
    if (b.removed || b.parts.empty()) return false;
    const BodyPart &bp = b.parts[0];
    std::unordered_map<Node*, SimTrack>::iterator it = simTracks.find(bp.part);
    if (it == simTracks.end() || !it->second.world) return false;
    r.id = it->second.id;
    M3 R = m3mulm(b.R, bp.localR);
    V3 p = v3add(b.pos, m3mul(b.R, bp.localP));
    r.pos[0] = p.x; r.pos[1] = p.y; r.pos[2] = p.z;
    repMatToQuat(R.m, r.q);
    r.vel[0] = b.vel.x; r.vel[1] = b.vel.y; r.vel[2] = b.vel.z;
    r.angVel[0] = b.angVel.x; r.angVel[1] = b.angVel.y; r.angVel[2] = b.angVel.z;
    r.flags = b.asleep ? REP_BODY_ASLEEP : 0;
    return true;
}

// Everything that differs from the place file, for a player who just joined.
// Call right after simChanges(), so the records match the world.
static void simSnapshot(std::vector<unsigned char> &out) {
    static std::vector<Node*> nodes;
    nodes.clear();
    simWalk(gameWorld, nodes);
    SimOps ops(&out);
    NetWriter blob;
    simFindMoving();
    std::vector<Node*> rejoin;
    for (size_t i = 0; i < nodes.size(); i++) {
        Node *n = nodes[i];
        SimTrack &t = simTracks[n];
        if (!t.pristineWorld) {
            simObject(n, blob);
            ops.object(REP_CREATE, t.id, simTracks[n->parent].id, blob);
            rejoin.push_back(n);
        } else {
            if (t.parent != t.pristineParent) ops.simple(REP_MOVE, t.id, simTracks[n->parent].id);
            if (t.hash != t.pristineHash) { simObject(n, blob); ops.object(REP_UPDATE, t.id, 0, blob); }
            if (t.joints != t.pristineJoints) rejoin.push_back(n);
        }
    }
    std::vector<uint32_t> ids;
    for (size_t i = 0; i < rejoin.size(); i++)
        if (Part *p = dynamic_cast<Part*>(rejoin[i])) {
            simJointIds(p, ids);
            ops.joints(simTracks[p].id, ids);
        }
    for (std::unordered_map<Node*, SimTrack>::iterator it = simTracks.begin(); it != simTracks.end(); ++it)
        if (it->second.pristineWorld && !it->second.world) ops.simple(REP_REMOVE, it->second.id, 0);
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        RepBody b;
        if (!gameBodyState(physics.bodies[i], b)) continue;
        NetWriter w;
        w.u8(REP_BODY);
        repWriteBody(w, b);
        ops.add(w);
    }
    ops.flush();
}

// The bodies to send now: everything moving, whatever has just stopped, and a
// few resting ones in turn so that a device that drifted gets put right.
#define SIM_BODIES_PER_SYNC 300
#define SIM_RESTING_PER_SYNC 20

static void simBodies(std::vector<RepBody> &out) {
    static std::unordered_map<uint32_t, char> wasAwake;
    static size_t cursor = 0, resting = 0;
    out.clear();
    size_t n = physics.bodies.size();
    std::unordered_map<uint32_t, char> awake;
    RepBody b;
    for (size_t k = 0; k < n; k++) {
        size_t i = (cursor + k) % n;
        if (physics.bodies[i].removed || (physics.bodies[i].asleep)) continue;
        if (!gameBodyState(physics.bodies[i], b)) continue;
        awake[b.id] = 1;
        if (out.size() < SIM_BODIES_PER_SYNC) out.push_back(b);
        else if (out.size() == SIM_BODIES_PER_SYNC) { cursor = i; break; }
    }
    int extra = 0;
    for (size_t k = 0; k < n && extra < SIM_RESTING_PER_SYNC; k++) {
        size_t i = resting++ % n;
        if (!physics.bodies[i].removed && physics.bodies[i].asleep && gameBodyState(physics.bodies[i], b)) {
            out.push_back(b);
            extra++;
        }
    }
    // Bodies that stopped since last time
    for (size_t i = 0; i < n; i++) {
        if (physics.bodies[i].removed || !physics.bodies[i].asleep || physics.bodies[i].parts.empty()) continue;
        std::unordered_map<Node*, SimTrack>::iterator it = simTracks.find(physics.bodies[i].parts[0].part);
        if (it != simTracks.end() && wasAwake.count(it->second.id) && gameBodyState(physics.bodies[i], b)) out.push_back(b);
    }
    wasAwake.swap(awake);
}

// ---- sounds ----------------------------------------------------------------------

// Sounds scripts play: passed on to the players, looping ones to newcomers too.
static std::vector<unsigned char> simSoundsOut;                        // sounds and explosions not yet sent
static std::map<uint32_t, std::vector<unsigned char> > simLoops;

static void simSound(SoundNode *s, bool play) {
    uint32_t key = simTrack(s).id;
    NetWriter w;
    w.u32(key);
    w.u8((play ? NET_SOUND_PLAY : 0) | (s->looped ? NET_SOUND_LOOP : 0));
    w.u8((unsigned)fminf(fmaxf(s->volume * 100, 0), 200));
    w.str(s->soundId);
    std::vector<unsigned char> frame;
    netFrame(frame, NET_SOUND, w);
    if (play && s->looped && simLoops.size() < 32) simLoops[key] = frame;
    else simLoops.erase(key);
    if (simSoundsOut.size() < 16384) simSoundsOut.insert(simSoundsOut.end(), frame.begin(), frame.end());
}

// Explosions are shown by the games.
static void simExploded(V3 at, float radius) {
    NetWriter w;
    w.f32(at.x); w.f32(at.y); w.f32(at.z); w.f32(radius);
    if (simSoundsOut.size() < 16384) netFrame(simSoundsOut, NET_EXPLOSION, w);
}

// ---- loading ---------------------------------------------------------------------

static bool simLoad(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    Node *dm = parseRBXL(f);
    fclose(f);
    if (!dm) return false;
    simDataModel = dm;
    simSaves = std::string(path) + ".saves";
    simNumber(dm);              // the same numbering every game does after loading

    // The world as the file has it: what a joining game starts from
    Node *world = findWorkspace(dm);
    if (!world) world = dm;
    gameWorld = world;
    physicsBuild(world);
    simFindMoving();
    std::vector<Node*> nodes;
    simWalk(world, nodes);
    NetWriter blob;
    for (size_t i = 0; i < nodes.size(); i++) {
        SimTrack &t = simTracks[nodes[i]];
        t.world = t.pristineWorld = true;
        t.parent = t.pristineParent = nodes[i]->parent;
        t.hash = t.pristineHash = simObject(nodes[i], blob);
    }
    simTracks[world].world = true;
    std::vector<uint32_t> ids;
    for (size_t i = 0; i < nodes.size(); i++)
        if (Part *p = dynamic_cast<Part*>(nodes[i])) {
            SimTrack &t = simTracks[p];
            t.joints = t.pristineJoints = simJointIds(p, ids);
        }

    simTools.clear();
    gameFindTools(dm, simTools);
    gameExplodeOthers = simExplodePlayers;
    scriptOnSound = simSound;
    gameExploded = simExploded;
    gameInit(dm, nullptr);
    return true;
}

#endif // _SIM_H_
