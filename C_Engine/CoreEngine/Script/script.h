/*
    OpenBLOX script runtime (Lua 5.1), modelled on the 2007 client's
    ScriptContext (RBXDecomp Client/App/script). See docs/LUA.md.

    - One Lua state per place. Every Script runs in its own thread with its
      own global table whose __index falls back to the shared globals, and
      `script` set in it (as ScriptContext::startScript did).
    - Globals: game, workspace, Workspace, shared, print, tick, time, wait,
      delay, spawn, Instance, Vector3, CFrame, BrickColor, Color3, and the
      base (with coroutine), string, math and table libraries. No io, os,
      debug or package (2007 had the same set).
    - wait(t) parks the thread until t seconds of game time have passed
      (at least one step) and returns the time waited; delay(t, f) and
      spawn(f) run f on a new thread later.
    - Instances are userdata. Indexing looks up, in order: property, method,
      event, child with that name, then the same name with a capital first
      letter (so script.parent works), else "X is not a valid member of Y".
    - Changes scripts make to parts (properties, parent, new parts, moves)
      go to scriptOnPartsChanged: the game draws those parts live and bakes
      them back into the static world once scripts leave them alone.
*/

#ifndef _SCRIPT_H_
#define _SCRIPT_H_

extern "C" {
#include "../../ThirdParty/lua-5.1.5/lua.h"
#include "../../ThirdParty/lua-5.1.5/lauxlib.h"
#include "../../ThirdParty/lua-5.1.5/lualib.h"
}

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <map>
#include <unordered_map>

#define SCRIPT_MIN_WAIT     (1.0 / 30.0)    // wait() with no time: one 2007 heartbeat
#ifdef OB_SERVER
#define SCRIPT_TIME_BUDGET  0.015
#else
#define SCRIPT_TIME_BUDGET  0.004           // seconds of script time per frame before resuming waits next frame
#endif

// ---------------------------------------------------------------------------
// State

struct WaitingThread {
    lua_State *thread;
    int ref;            // registry reference that keeps the thread alive
    double wakeAt;      // game time
    double since;       // when it started waiting
    Node *owner;        // its script: the thread ends if that leaves the game
};

struct Connection {
    int id;
    Node *node;
    int event;          // ScriptEvent
    int funcRef;        // registry reference to the Lua function, or the waiting thread
    bool connected;
    bool once;          // signal:wait(): resume the thread, one time
};

enum ScriptEvent { EV_TOUCHED, EV_CHILD_ADDED, EV_CHILD_REMOVED, EV_CHANGED, EV_PLAYER_ADDED, EV_DIED, EV_CHATTED,
                   EV_TOUCH_ENDED, EV_HIT, EV_CLICK, EV_MOUSE_DOWN, EV_MOUSE_UP,
                   EV_EQUIPPED, EV_UNEQUIPPED, EV_ACTIVATED, EV_DEACTIVATED, EV_SELECTED, EV_DESELECTED, EV_BUTTON1_DOWN,
                   EV_BUTTON1_UP, EV_KEY_DOWN, EV_MOVE, EV_IDLE, EV_STEPPED, EV_MOUSE_ENTER, EV_MOUSE_LEAVE, EV_COUNT };
static const char *const scriptEventNames[EV_COUNT] = {"Touched", "ChildAdded", "ChildRemoved", "Changed", "PlayerAdded",
                                                       "Died", "Chatted", "TouchEnded", "Hit",
                                                       "MouseButton1Click", "MouseButton1Down", "MouseButton1Up",
                                                       "Equipped", "Unequipped", "Activated", "Deactivated", "Selected",
                                                       "Deselected", "Button1Down", "Button1Up", "KeyDown", "Move", "Idle",
                                                       "Stepped", "MouseEnter", "MouseLeave"};

struct ScriptRuntime {
    lua_State *L = nullptr;
    Node *game = nullptr, *workspace = nullptr, *players = nullptr;
    double time = 0;
    std::vector<WaitingThread> waiting;
    std::vector<Connection> connections;
    std::unordered_map<Node*, std::vector<int> > connectionsByNode;   // indexes into connections
    int nextConnection = 1;
    int scriptsRun = 0, errors = 0;
    bool running = false;           // this game runs the place's scripts (not online)
    std::vector<ScriptNode*> starting;      // arrived since, to be started
};

static ScriptRuntime scripts;
// Called with an instance (and everything under it) a script changed in the world.
static void (*scriptOnPartsChanged)(Node *n) = nullptr;
// Web requests (Net/http.h), where the program provides them
static int (*scriptHttpStart)(const std::string &url, const std::string *post, const char **why) = nullptr;
static bool (*scriptHttpPoll)(int id, bool &ok, std::string &body) = nullptr;
// Changes that affect joints and physics.
enum StructChange { STRUCT_ADDED, STRUCT_REMOVED, STRUCT_CHANGED, STRUCT_MAKE_JOINTS, STRUCT_BREAK_JOINTS };
static void (*scriptOnStructure)(Node *n, int change) = nullptr;
static void (*scriptOnExplosion)(ExplosionNode *e) = nullptr;
static void (*scriptOnSound)(SoundNode *s, bool play) = nullptr;
static void (*scriptOnLighting)(LightingNode *l) = nullptr;
static void (*scriptOnWalk)(HumanoidNode *h) = nullptr;
static Node *scriptCharacter = nullptr;      // the local character model (set by the game)
static void (*scriptTeleportCharacter)(double x, double y, double z) = nullptr;

static void scriptError(lua_State *L, const char *where) {
    const char *msg = lua_tostring(L, -1);
    print_message("Script error (%s): %s\n", where, msg ? msg : "?");
    scripts.errors++;
}

static Node *findChildNamed(Node *n, const char *name) {
    for (size_t i = 0; i < n->children.size(); i++)
        if (!strcmp(n->children[i]->name, name)) return n->children[i];
    return nullptr;
}

static Node *findChildOfType(Node *n, const char *type) {
    for (size_t i = 0; i < n->children.size(); i++)
        if (!strcmp(n->children[i]->type, type)) return n->children[i];
    return nullptr;
}

static bool inWorld(Node *n) {
    for (; n; n = n->parent) if (n == scripts.workspace) return true;
    return false;
}

// OB_SCRIPTLOG=1: log what makes scripts dirty the world (for finding lag)
static bool scriptLogDirty = getenv("OB_SCRIPTLOG") != nullptr;
static std::map<std::string, int> scriptDirtyReasons;

static void markDirty(Node *n, const char *why = "parent") {
    if (inWorld(n)) {
        if (scriptOnPartsChanged) scriptOnPartsChanged(n);
        if (scriptLogDirty) scriptDirtyReasons[std::string(why) + " " + n->name]++;
    }
}

// ---------------------------------------------------------------------------
// Value types: Vector3, CFrame, Color3, BrickColor (userdata with metatables)

struct LVec3 { double x, y, z; };
struct LCFrame { double p[3]; double r[3][3]; };   // r[row][col], columns = axes
struct LColor3 { double r, g, b; };
struct LBrickColor { int number; };

#define MT_VECTOR3 "Vector3"
#define MT_CFRAME "CFrame"
#define MT_COLOR3 "Color3"
#define MT_BRICKCOLOR "BrickColor"
#define MT_INSTANCE "Object"
#define MT_SIGNAL "RBXScriptSignal"
#define MT_CONNECTION "RBXScriptConnection"

// Registry references to the metatables, for fast type checks (no lookup by name)
static int metaRefVec3 = LUA_NOREF, metaRefInstance = LUA_NOREF;

static inline bool hasMeta(lua_State *L, int i, int ref) {
    if (!lua_getmetatable(L, i)) return false;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    bool ok = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return ok;
}

static void pushVec3(lua_State *L, double x, double y, double z) {
    LVec3 *v = (LVec3 *)lua_newuserdata(L, sizeof(LVec3));
    v->x = x; v->y = y; v->z = z;
    luaL_getmetatable(L, MT_VECTOR3);
    lua_setmetatable(L, -2);
}
static LVec3 *toVec3(lua_State *L, int i) {
    void *p = lua_touserdata(L, i);
    return (p && hasMeta(L, i, metaRefVec3)) ? (LVec3 *)p : nullptr;
}
static LVec3 *checkVec3(lua_State *L, int i) {
    LVec3 *v = toVec3(L, i);
    if (!v) luaL_typerror(L, i, MT_VECTOR3);
    return v;
}

static LCFrame cframeIdentity() {
    LCFrame c;
    memset(&c, 0, sizeof(c));
    c.r[0][0] = c.r[1][1] = c.r[2][2] = 1;
    return c;
}
static void pushCFrame(lua_State *L, const LCFrame &c) {
    LCFrame *v = (LCFrame *)lua_newuserdata(L, sizeof(LCFrame));
    *v = c;
    luaL_getmetatable(L, MT_CFRAME);
    lua_setmetatable(L, -2);
}
static LCFrame *checkCFrame(lua_State *L, int i) { return (LCFrame *)luaL_checkudata(L, i, MT_CFRAME); }

static void pushBrickColor(lua_State *L, int number) {
    LBrickColor *b = (LBrickColor *)lua_newuserdata(L, sizeof(LBrickColor));
    b->number = number;
    luaL_getmetatable(L, MT_BRICKCOLOR);
    lua_setmetatable(L, -2);
}

// Vector3
static int vecNew(lua_State *L) {
    pushVec3(L, luaL_optnumber(L, 1, 0), luaL_optnumber(L, 2, 0), luaL_optnumber(L, 3, 0));
    return 1;
}
static int vecDot(lua_State *L) { LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2); lua_pushnumber(L, a->x * b->x + a->y * b->y + a->z * b->z); return 1; }
static int vecCross(lua_State *L) { LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2); pushVec3(L, a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z, a->x * b->y - a->y * b->x); return 1; }
static int vecLerp(lua_State *L) {
    LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2);
    double t = luaL_checknumber(L, 3);
    pushVec3(L, a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, a->z + (b->z - a->z) * t);
    return 1;
}
static int vecIndex(lua_State *L) {
    LVec3 *v = checkVec3(L, 1);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "x") || !strcmp(k, "X")) lua_pushnumber(L, v->x);
    else if (!strcmp(k, "y") || !strcmp(k, "Y")) lua_pushnumber(L, v->y);
    else if (!strcmp(k, "z") || !strcmp(k, "Z")) lua_pushnumber(L, v->z);
    else if (!strcmp(k, "magnitude")) lua_pushnumber(L, sqrt(v->x * v->x + v->y * v->y + v->z * v->z));
    else if (!strcmp(k, "unit")) {
        double l = sqrt(v->x * v->x + v->y * v->y + v->z * v->z);
        if (l < 1e-12) l = 1;
        pushVec3(L, v->x / l, v->y / l, v->z / l);
    } else if (!strcmp(k, "Dot") || !strcmp(k, "dot")) lua_pushcfunction(L, vecDot);
    else if (!strcmp(k, "Cross") || !strcmp(k, "cross")) lua_pushcfunction(L, vecCross);
    else if (!strcmp(k, "lerp") || !strcmp(k, "Lerp")) lua_pushcfunction(L, vecLerp);
    else if (!strcmp(k, "Magnitude")) lua_pushnumber(L, sqrt(v->x * v->x + v->y * v->y + v->z * v->z));
    else return luaL_error(L, "%s is not a valid member of Vector3", k);
    return 1;
}
static int vecAdd(lua_State *L) { LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2); pushVec3(L, a->x + b->x, a->y + b->y, a->z + b->z); return 1; }
static int vecSub(lua_State *L) { LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2); pushVec3(L, a->x - b->x, a->y - b->y, a->z - b->z); return 1; }
static int vecMul(lua_State *L) {
    if (lua_isnumber(L, 1)) { double k = lua_tonumber(L, 1); LVec3 *v = checkVec3(L, 2); pushVec3(L, v->x * k, v->y * k, v->z * k); return 1; }
    LVec3 *a = checkVec3(L, 1);
    if (lua_isnumber(L, 2)) { double k = lua_tonumber(L, 2); pushVec3(L, a->x * k, a->y * k, a->z * k); return 1; }
    LVec3 *b = checkVec3(L, 2);
    pushVec3(L, a->x * b->x, a->y * b->y, a->z * b->z);
    return 1;
}
static int vecDiv(lua_State *L) {
    LVec3 *a = checkVec3(L, 1);
    if (lua_isnumber(L, 2)) { double k = lua_tonumber(L, 2); pushVec3(L, a->x / k, a->y / k, a->z / k); return 1; }
    LVec3 *b = checkVec3(L, 2);
    pushVec3(L, a->x / b->x, a->y / b->y, a->z / b->z);
    return 1;
}
static int vecUnm(lua_State *L) { LVec3 *a = checkVec3(L, 1); pushVec3(L, -a->x, -a->y, -a->z); return 1; }
static int vecEq(lua_State *L) { LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2); lua_pushboolean(L, a->x == b->x && a->y == b->y && a->z == b->z); return 1; }
static int vecToString(lua_State *L) { LVec3 *v = checkVec3(L, 1); lua_pushfstring(L, "%f, %f, %f", v->x, v->y, v->z); return 1; }

// CFrame
static void cframeFromEuler(LCFrame &c, double rx, double ry, double rz) {
    // CFrame.Angles / fromEulerAnglesXYZ: R = Rx * Ry * Rz
    double cx = cos(rx), sx = sin(rx), cy = cos(ry), sy = sin(ry), cz = cos(rz), sz = sin(rz);
    double Rx[3][3] = {{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}};
    double Ry[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
    double Rz[3][3] = {{cz, -sz, 0}, {sz, cz, 0}, {0, 0, 1}};
    double t[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) t[i][j] = Rx[i][0] * Ry[0][j] + Rx[i][1] * Ry[1][j] + Rx[i][2] * Ry[2][j];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) c.r[i][j] = t[i][0] * Rz[0][j] + t[i][1] * Rz[1][j] + t[i][2] * Rz[2][j];
}
static int cfNew(lua_State *L) {
    LCFrame c = cframeIdentity();
    int n = lua_gettop(L);
    if (n == 0) { pushCFrame(L, c); return 1; }
    if (LVec3 *p = toVec3(L, 1)) {
        c.p[0] = p->x; c.p[1] = p->y; c.p[2] = p->z;
        if (n >= 2) {   // CFrame.new(pos, lookAt)
            LVec3 *t = checkVec3(L, 2);
            double f[3] = {t->x - p->x, t->y - p->y, t->z - p->z};
            double fl = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
            if (fl > 1e-9) {
                for (int i = 0; i < 3; i++) f[i] /= fl;
                double up[3] = {0, 1, 0};
                double rgt[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]};
                double rl = sqrt(rgt[0] * rgt[0] + rgt[1] * rgt[1] + rgt[2] * rgt[2]);
                if (rl < 1e-9) { rgt[0] = 1; rgt[1] = rgt[2] = 0; rl = 1; }
                for (int i = 0; i < 3; i++) rgt[i] /= rl;
                double u[3] = {rgt[1] * f[2] - rgt[2] * f[1], rgt[2] * f[0] - rgt[0] * f[2], rgt[0] * f[1] - rgt[1] * f[0]};
                for (int i = 0; i < 3; i++) { c.r[i][0] = rgt[i]; c.r[i][1] = u[i]; c.r[i][2] = -f[i]; }   // look along -Z
            }
        }
        pushCFrame(L, c);
        return 1;
    }
    c.p[0] = luaL_checknumber(L, 1); c.p[1] = luaL_checknumber(L, 2); c.p[2] = luaL_checknumber(L, 3);
    if (n >= 12)
        for (int i = 0; i < 9; i++) c.r[i / 3][i % 3] = luaL_checknumber(L, 4 + i);
    pushCFrame(L, c);
    return 1;
}
static int cfAngles(lua_State *L) {
    LCFrame c = cframeIdentity();
    cframeFromEuler(c, luaL_optnumber(L, 1, 0), luaL_optnumber(L, 2, 0), luaL_optnumber(L, 3, 0));
    pushCFrame(L, c);
    return 1;
}
static LCFrame cframeInverse(const LCFrame &a) {
    LCFrame c;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) c.r[i][j] = a.r[j][i];
    for (int i = 0; i < 3; i++) c.p[i] = -(c.r[i][0] * a.p[0] + c.r[i][1] * a.p[1] + c.r[i][2] * a.p[2]);
    return c;
}
static LCFrame cframeMul(const LCFrame &a, const LCFrame &b) {
    LCFrame c;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) c.r[i][j] = a.r[i][0] * b.r[0][j] + a.r[i][1] * b.r[1][j] + a.r[i][2] * b.r[2][j];
        c.p[i] = a.p[i] + a.r[i][0] * b.p[0] + a.r[i][1] * b.p[1] + a.r[i][2] * b.p[2];
    }
    return c;
}
static int cfInverse(lua_State *L) { pushCFrame(L, cframeInverse(*checkCFrame(L, 1))); return 1; }
static int cfToWorld(lua_State *L) { pushCFrame(L, cframeMul(*checkCFrame(L, 1), *checkCFrame(L, 2))); return 1; }
static int cfToObject(lua_State *L) { pushCFrame(L, cframeMul(cframeInverse(*checkCFrame(L, 1)), *checkCFrame(L, 2))); return 1; }
static int cfTransform(lua_State *L, bool inverse, bool point) {
    LCFrame c = *checkCFrame(L, 1);
    if (inverse) c = cframeInverse(c);
    LVec3 *v = checkVec3(L, 2);
    double out[3];
    for (int i = 0; i < 3; i++)
        out[i] = (point ? c.p[i] : 0) + c.r[i][0] * v->x + c.r[i][1] * v->y + c.r[i][2] * v->z;
    pushVec3(L, out[0], out[1], out[2]);
    return 1;
}
static int cfPointWorld(lua_State *L) { return cfTransform(L, false, true); }
static int cfPointObject(lua_State *L) { return cfTransform(L, true, true); }
static int cfVectorWorld(lua_State *L) { return cfTransform(L, false, false); }
static int cfVectorObject(lua_State *L) { return cfTransform(L, true, false); }
static int cfComponents(lua_State *L) {
    LCFrame *c = checkCFrame(L, 1);
    for (int i = 0; i < 3; i++) lua_pushnumber(L, c->p[i]);
    for (int i = 0; i < 9; i++) lua_pushnumber(L, c->r[i / 3][i % 3]);
    return 12;
}
static int cfIndex(lua_State *L) {
    LCFrame *c = checkCFrame(L, 1);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "p") || !strcmp(k, "Position")) pushVec3(L, c->p[0], c->p[1], c->p[2]);
    else if (!strcmp(k, "x") || !strcmp(k, "X")) lua_pushnumber(L, c->p[0]);
    else if (!strcmp(k, "y") || !strcmp(k, "Y")) lua_pushnumber(L, c->p[1]);
    else if (!strcmp(k, "z") || !strcmp(k, "Z")) lua_pushnumber(L, c->p[2]);
    else if (!strcmp(k, "lookVector")) pushVec3(L, -c->r[0][2], -c->r[1][2], -c->r[2][2]);
    else {
        static const struct { const char *name; lua_CFunction fn; } methods[] = {
            {"inverse", cfInverse}, {"Inverse", cfInverse}, {"toWorldSpace", cfToWorld}, {"toObjectSpace", cfToObject},
            {"pointToWorldSpace", cfPointWorld}, {"pointToObjectSpace", cfPointObject},
            {"vectorToWorldSpace", cfVectorWorld}, {"vectorToObjectSpace", cfVectorObject}, {"components", cfComponents}};
        for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
            if (!strcmp(k, methods[i].name)) { lua_pushcfunction(L, methods[i].fn); return 1; }
        return luaL_error(L, "%s is not a valid member of CFrame", k);
    }
    return 1;
}
static int cfMul(lua_State *L) {
    LCFrame *a = checkCFrame(L, 1);
    if (LVec3 *v = toVec3(L, 2)) {      // transform a point
        double in[3] = {v->x, v->y, v->z}, out[3];
        for (int i = 0; i < 3; i++) out[i] = a->p[i] + a->r[i][0] * in[0] + a->r[i][1] * in[1] + a->r[i][2] * in[2];
        pushVec3(L, out[0], out[1], out[2]);
        return 1;
    }
    LCFrame *b = checkCFrame(L, 2), c;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) c.r[i][j] = a->r[i][0] * b->r[0][j] + a->r[i][1] * b->r[1][j] + a->r[i][2] * b->r[2][j];
        c.p[i] = a->p[i] + a->r[i][0] * b->p[0] + a->r[i][1] * b->p[1] + a->r[i][2] * b->p[2];
    }
    pushCFrame(L, c);
    return 1;
}
static int cfAdd(lua_State *L) {
    LCFrame c = *checkCFrame(L, 1);
    LVec3 *v = checkVec3(L, 2);
    c.p[0] += v->x; c.p[1] += v->y; c.p[2] += v->z;
    pushCFrame(L, c);
    return 1;
}
static int cfSub(lua_State *L) {
    LCFrame c = *checkCFrame(L, 1);
    LVec3 *v = checkVec3(L, 2);
    c.p[0] -= v->x; c.p[1] -= v->y; c.p[2] -= v->z;
    pushCFrame(L, c);
    return 1;
}
static int cfToString(lua_State *L) {
    LCFrame *c = checkCFrame(L, 1);
    lua_pushfstring(L, "%f, %f, %f, ...", c->p[0], c->p[1], c->p[2]);
    return 1;
}

static void partToCFrame(const Part *p, LCFrame &c) {
    const CFrame &f = p->cf;
    c.p[0] = f.X; c.p[1] = f.Y; c.p[2] = f.Z;
    c.r[0][0] = f.R00; c.r[0][1] = f.R01; c.r[0][2] = f.R02;
    c.r[1][0] = f.R10; c.r[1][1] = f.R11; c.r[1][2] = f.R12;
    c.r[2][0] = f.R20; c.r[2][1] = f.R21; c.r[2][2] = f.R22;
}
static void cframeToPart(const LCFrame &c, Part *p) {
    CFrame &f = p->cf;
    f.X = (float)c.p[0]; f.Y = (float)c.p[1]; f.Z = (float)c.p[2];
    f.R00 = (float)c.r[0][0]; f.R01 = (float)c.r[0][1]; f.R02 = (float)c.r[0][2];
    f.R10 = (float)c.r[1][0]; f.R11 = (float)c.r[1][1]; f.R12 = (float)c.r[1][2];
    f.R20 = (float)c.r[2][0]; f.R21 = (float)c.r[2][1]; f.R22 = (float)c.r[2][2];
}

// BrickColor / Color3
static const struct { int number; const char *name; } brickColorNames[] = {
    {1, "White"}, {5, "Brick yellow"}, {21, "Bright red"}, {23, "Bright blue"}, {24, "Bright yellow"},
    {26, "Black"}, {28, "Dark green"}, {37, "Bright green"}, {106, "Bright orange"}, {119, "Br. yellowish green"},
    {141, "Earth green"}, {192, "Reddish brown"}, {194, "Medium stone grey"}, {199, "Dark stone grey"},
    {208, "Light stone grey"}, {1001, "Institutional white"}, {1003, "Really black"}, {0, nullptr}};
static int brickNew(lua_State *L) {
    if (lua_gettop(L) >= 3) {       // BrickColor.new(r, g, b): the nearest there is
        double want[3] = {luaL_checknumber(L, 1) * 255, luaL_checknumber(L, 2) * 255, luaL_checknumber(L, 3) * 255}, best = 1e18;
        int number = 194;
        for (int i = 0; brickColorNames[i].name; i++) {
            int hex = colorGrab(brickColorNames[i].number, 0);
            double d = 0;
            for (int k = 0; k < 3; k++) { double c = (hex >> (16 - 8 * k)) & 255; d += (c - want[k]) * (c - want[k]); }
            if (d < best) { best = d; number = brickColorNames[i].number; }
        }
        pushBrickColor(L, number);
        return 1;
    }
    if (lua_isnumber(L, 1)) { pushBrickColor(L, (int)lua_tonumber(L, 1)); return 1; }
    const char *name = luaL_checkstring(L, 1);
    for (int i = 0; brickColorNames[i].name; i++)
        if (!strcmp(brickColorNames[i].name, name)) { pushBrickColor(L, brickColorNames[i].number); return 1; }
    pushBrickColor(L, 194);
    return 1;
}
template <int number> static int brickNamed(lua_State *L) { pushBrickColor(L, number); return 1; }
static int brickRandom(lua_State *L) {
    int count = 0;
    while (brickColorNames[count].name) count++;
    pushBrickColor(L, brickColorNames[rand() % count].number);
    return 1;
}
static int brickIndex(lua_State *L) {
    LBrickColor *b = (LBrickColor *)luaL_checkudata(L, 1, MT_BRICKCOLOR);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "Number")) { lua_pushinteger(L, b->number); return 1; }
    if (!strcmp(k, "Name")) {
        for (int i = 0; brickColorNames[i].name; i++)
            if (brickColorNames[i].number == b->number) { lua_pushstring(L, brickColorNames[i].name); return 1; }
        lua_pushstring(L, "Unknown");
        return 1;
    }
    return luaL_error(L, "%s is not a valid member of BrickColor", k);
}
static int brickEq(lua_State *L) {
    LBrickColor *a = (LBrickColor *)luaL_checkudata(L, 1, MT_BRICKCOLOR), *b = (LBrickColor *)luaL_checkudata(L, 2, MT_BRICKCOLOR);
    lua_pushboolean(L, a->number == b->number);
    return 1;
}
static int color3New(lua_State *L) {
    LColor3 *c = (LColor3 *)lua_newuserdata(L, sizeof(LColor3));
    c->r = luaL_optnumber(L, 1, 0); c->g = luaL_optnumber(L, 2, 0); c->b = luaL_optnumber(L, 3, 0);
    luaL_getmetatable(L, MT_COLOR3);
    lua_setmetatable(L, -2);
    return 1;
}
static void pushColor3(lua_State *L, const float c[3]) {
    LColor3 *u = (LColor3 *)lua_newuserdata(L, sizeof(LColor3));
    u->r = c[0]; u->g = c[1]; u->b = c[2];
    luaL_getmetatable(L, MT_COLOR3);
    lua_setmetatable(L, -2);
}
static int color3Index(lua_State *L) {
    LColor3 *c = (LColor3 *)luaL_checkudata(L, 1, MT_COLOR3);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "r")) lua_pushnumber(L, c->r);
    else if (!strcmp(k, "g")) lua_pushnumber(L, c->g);
    else if (!strcmp(k, "b")) lua_pushnumber(L, c->b);
    else return luaL_error(L, "%s is not a valid member of Color3", k);
    return 1;
}

// ---------------------------------------------------------------------------
// Instances

// The same Node always gives the same userdata (so == works), kept in a weak table.
static const char *const instanceCacheKey = "OpenBLOX.instances";

static void pushInstance(lua_State *L, Node *n) {
    if (!n) { lua_pushnil(L); return; }
    lua_getfield(L, LUA_REGISTRYINDEX, instanceCacheKey);
    lua_pushlightuserdata(L, n);
    lua_rawget(L, -2);
    if (!lua_isnil(L, -1)) { lua_remove(L, -2); return; }
    lua_pop(L, 1);
    Node **u = (Node **)lua_newuserdata(L, sizeof(Node *));
    *u = n;
    luaL_getmetatable(L, MT_INSTANCE);
    lua_setmetatable(L, -2);
    lua_pushlightuserdata(L, n);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
    lua_remove(L, -2);
}

static Node *toInstance(lua_State *L, int i) {
    if (lua_isnil(L, i)) return nullptr;
    void *p = lua_touserdata(L, i);
    if (!p || !hasMeta(L, i, metaRefInstance)) luaL_typerror(L, i, "Instance");
    return *(Node **)p;
}

enum NodeKind { K_NODE, K_PART, K_SCRIPT, K_TEXT, K_VALUE, K_HUMANOID, K_PLAYER, K_SOUND, K_GUI, K_LIGHT };
// The class, worked out once per object (dynamic_cast is slow on the N900's ARM)
static inline int nodeKind(Node *n) {
    if (n->scriptKind < 0) {
        n->scriptKind = dynamic_cast<Part*>(n) ? K_PART : dynamic_cast<ScriptNode*>(n) ? K_SCRIPT :
                        dynamic_cast<TextNode*>(n) ? K_TEXT : dynamic_cast<ValueNode*>(n) ? K_VALUE :
                        dynamic_cast<HumanoidNode*>(n) ? K_HUMANOID : dynamic_cast<PlayerNode*>(n) ? K_PLAYER :
                        dynamic_cast<SoundNode*>(n) ? K_SOUND : dynamic_cast<GuiNode*>(n) ? K_GUI :
                        dynamic_cast<LightNode*>(n) ? K_LIGHT : K_NODE;
    }
    return n->scriptKind;
}

static const char *className(Node *n) { return n->type[0] ? n->type : "Instance"; }

static void fireEvent(Node *n, int event, Node *arg);
static void fireEventString(Node *n, int event, const char *arg);

static void jointArrived(Node *n);                     // joints.h

// Scripts run in the Workspace, and in a player's PlayerGui.
static bool scriptRunsThere(Node *n) {
    for (; n; n = n->parent)
        if (n == scripts.workspace || ((!strcmp(n->type, "PlayerGui") || !strcmp(n->type, "Backpack")) && n->parent &&
                                       n->parent->parent == scripts.players)) return true;
    return false;
}
static void scriptQueueScripts(Node *n) {
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n))
        if (!s->started && !s->disabled && !s->source.empty()) scripts.starting.push_back(s);
    for (size_t i = 0; i < n->children.size(); i++) scriptQueueScripts(n->children[i]);
}

static void setParent(Node *n, Node *newParent) {
    Node *old = n->parent;
    if (old == newParent) return;
    for (Node *p = newParent; p; p = p->parent)
        if (p == n) return;                  // can't parent to a descendant
    bool was = inWorld(n);
    markDirty(n);
    n->Reparent(newParent);
    bool is = inWorld(n);
    if (scriptOnStructure && was != is) scriptOnStructure(n, is ? STRUCT_ADDED : STRUCT_REMOVED);
    markDirty(n);
    if (!was && is && scriptOnExplosion)
        if (ExplosionNode *e = dynamic_cast<ExplosionNode*>(n)) scriptOnExplosion(e);
    if (!was && is) jointArrived(n);
    if (scripts.running && newParent && scriptRunsThere(n)) scriptQueueScripts(n);
    if (old) fireEvent(old, EV_CHILD_REMOVED, n);
    if (newParent) fireEvent(newParent, EV_CHILD_ADDED, n);
    fireEventString(n, EV_CHANGED, "Parent");
}

// Methods
static int mGetChildren(lua_State *L) {
    Node *n = toInstance(L, 1);
    lua_newtable(L);
    for (size_t i = 0; i < n->children.size(); i++) {
        pushInstance(L, n->children[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}
static Node *findDescendant(Node *n, const char *name) {
    for (size_t i = 0; i < n->children.size(); i++) {
        if (!strcmp(n->children[i]->name, name)) return n->children[i];
        if (Node *d = findDescendant(n->children[i], name)) return d;
    }
    return nullptr;
}
static int mFindFirstChild(lua_State *L) {
    Node *n = toInstance(L, 1);
    const char *name = luaL_checkstring(L, 2);
    pushInstance(L, lua_toboolean(L, 3) ? findDescendant(n, name) : findChildNamed(n, name));
    return 1;
}
static int mRemove(lua_State *L) { setParent(toInstance(L, 1), nullptr); return 0; }
static int mClone(lua_State *L) {
    Node *n = toInstance(L, 1);
    pushInstance(L, cloneTree(n));
    return 1;
}
static int mIsA(lua_State *L) {
    Node *n = toInstance(L, 1);
    const char *c = luaL_checkstring(L, 2);
    bool is = !strcmp(className(n), c) || !strcmp(c, "Instance") ||
              (!strcmp(c, "BasePart") && dynamic_cast<Part*>(n)) || (!strcmp(c, "Part") && dynamic_cast<Part*>(n));
    lua_pushboolean(L, is);
    return 1;
}
static int mGetFullName(lua_State *L) {
    Node *n = toInstance(L, 1);
    std::string s = n->name;
    for (Node *p = n->parent; p && p != scripts.game; p = p->parent) s = std::string(p->name) + "." + s;
    lua_pushstring(L, s.c_str());
    return 1;
}
static int mMakeJoints(lua_State *L) {
    Node *n = toInstance(L, 1);
    if (scriptOnStructure && inWorld(n)) scriptOnStructure(n, STRUCT_MAKE_JOINTS);
    return 0;
}
static int mBreakJoints(lua_State *L) {
    Node *n = toInstance(L, 1);
    if (scriptOnStructure && inWorld(n)) scriptOnStructure(n, STRUCT_BREAK_JOINTS);
    return 0;
}
static int mTakeDamage(lua_State *L) {
    HumanoidNode *h = dynamic_cast<HumanoidNode*>(toInstance(L, 1));
    if (!h) return luaL_error(L, "TakeDamage: not a Humanoid");
    float before = h->health;
    h->health = (float)fmax(0.0, fmin((double)h->health - luaL_checknumber(L, 2), (double)h->maxHealth));
    if (before > 0 && h->health <= 0) fireEvent(h, EV_DIED, nullptr);
    return 0;
}
static int mIsDescendantOf(lua_State *L) {
    Node *n = toInstance(L, 1), *a = toInstance(L, 2);
    bool is = false;
    for (Node *p = n->parent; p && !is; p = p->parent) is = p == a;
    lua_pushboolean(L, is);
    return 1;
}
static int mGetPlayerFromCharacter(lua_State *L) {
    Node *n = toInstance(L, 1), *c = toInstance(L, 2);
    for (size_t i = 0; i < n->children.size(); i++)
        if (PlayerNode *p = dynamic_cast<PlayerNode*>(n->children[i]))
            if (c && p->character == c) { pushInstance(L, p); return 1; }
    lua_pushnil(L);
    return 1;
}
static int mGetService(lua_State *L) {
    Node *n = toInstance(L, 1);
    const char *c = luaL_checkstring(L, 2);
    Node *s = findChildOfType(n, c);
    if (!s) {
        s = new Node;
        snprintf(s->name, sizeof(s->name), "%s", c);
        snprintf(s->type, sizeof(s->type), "%s", c);
        s->parent = nullptr;
        s->SetParent(n);
    }
    pushInstance(L, s);
    return 1;
}
static int mGetPlayers(lua_State *L) { return mGetChildren(L); }

static void collectParts(Node *n, std::vector<Part*> &out) {
    if (Part *p = dynamic_cast<Part*>(n)) out.push_back(p);
    for (size_t i = 0; i < n->children.size(); i++) collectParts(n->children[i], out);
}

// Player data persistence (2010): SaveNumber/LoadNumber, SaveString/LoadString,
// SaveBoolean/LoadBoolean. Kept for the session in solo play; the server will
// store it per account (docs/PLAN-server.md).
static PlayerNode *checkPlayer(lua_State *L) {
    PlayerNode *p = dynamic_cast<PlayerNode*>(toInstance(L, 1));
    if (!p) luaL_error(L, "not a Player");
    return p;
}
static int mSaveValue(lua_State *L) {
    PlayerNode *p = checkPlayer(L);
    const char *key = luaL_checkstring(L, 2);
    lua_getglobal(L, "tostring");
    lua_pushvalue(L, 3);
    lua_call(L, 1, 1);
    const char *value = lua_tostring(L, -1);
    // (kept for each player between visits on a server: within reason)
    if (strlen(key) > 60 || (value && strlen(value) > 1000) || (p->data.size() >= 64 && !p->data.count(key)))
        return luaL_error(L, "too much to save for one player");
    p->data[key] = value ? value : "";
    return 0;
}
static int mLoadNumber(lua_State *L) {
    PlayerNode *p = checkPlayer(L);
    std::map<std::string, std::string>::iterator it = p->data.find(luaL_checkstring(L, 2));
    lua_pushnumber(L, it == p->data.end() ? 0 : atof(it->second.c_str()));
    return 1;
}
static int mLoadString(lua_State *L) {
    PlayerNode *p = checkPlayer(L);
    std::map<std::string, std::string>::iterator it = p->data.find(luaL_checkstring(L, 2));
    lua_pushstring(L, it == p->data.end() ? "" : it->second.c_str());
    return 1;
}
static int mLoadBoolean(lua_State *L) {
    PlayerNode *p = checkPlayer(L);
    std::map<std::string, std::string>::iterator it = p->data.find(luaL_checkstring(L, 2));
    lua_pushboolean(L, it != p->data.end() && it->second == "true");
    return 1;
}
// httpStart(url [, data to post]): a number, or nil and why not
static int luaHttpStart(lua_State *L) {
    const char *url = luaL_checkstring(L, 1), *why = "this program can't reach the web";
    size_t n = 0;
    const char *data = lua_isnoneornil(L, 2) ? nullptr : luaL_checklstring(L, 2, &n);
    std::string post = data ? std::string(data, n) : std::string();
    int id = scriptHttpStart ? scriptHttpStart(url, data ? &post : nullptr, &why) : 0;
    if (id) { lua_pushnumber(L, id); return 1; }
    lua_pushnil(L);
    lua_pushstring(L, why);
    return 2;
}
// httpPoll(number): done, and then whether it worked and the answer
static int luaHttpPoll(lua_State *L) {
    bool ok = false;
    std::string body;
    bool done = !scriptHttpPoll || scriptHttpPoll(luaL_checkint(L, 1), ok, body);
    lua_pushboolean(L, done);
    lua_pushboolean(L, ok);
    lua_pushlstring(L, body.data(), body.size());
    return 3;
}

static int mWaitForDataReady(lua_State *L) { lua_pushboolean(L, 1); return 1; }

// BadgeService: logged for now; the server will store badges per account.
static int mAwardBadge(lua_State *L) {
    print_message("Badge %d awarded\n", (int)luaL_optnumber(L, 3, 0));
    return 0;
}
static int mUserHasBadge(lua_State *L) { lua_pushboolean(L, 0); return 1; }

// Model:MoveTo(position): the character is teleported; other models are moved
// so the centre of their parts lands on the position.
static int mMoveTo(lua_State *L) {
    Node *n = toInstance(L, 1);
    LVec3 *t = checkVec3(L, 2);
    if (HumanoidNode *h = dynamic_cast<HumanoidNode*>(n)) {     // walk there
        h->walkTo[0] = (float)t->x; h->walkTo[1] = (float)t->y; h->walkTo[2] = (float)t->z;
        h->walking = true;
        if (scriptOnWalk) scriptOnWalk(h);
        return 0;
    }
    if (n == scriptCharacter && scriptTeleportCharacter) {
        scriptTeleportCharacter(t->x, t->y, t->z);
        return 0;
    }
    std::vector<Part*> parts;
    collectParts(n, parts);
    if (parts.empty()) return 0;
    double c[3] = {0, 0, 0};
    for (size_t i = 0; i < parts.size(); i++) { c[0] += parts[i]->cf.X; c[1] += parts[i]->cf.Y; c[2] += parts[i]->cf.Z; }
    for (int k = 0; k < 3; k++) c[k] /= parts.size();
    for (size_t i = 0; i < parts.size(); i++) {
        parts[i]->cf.X += (float)(t->x - c[0]);
        parts[i]->cf.Y += (float)(t->y - c[1]);
        parts[i]->cf.Z += (float)(t->z - c[2]);
    }
    markDirty(n, "MoveTo");
    return 0;
}
static int mDebrisAddItem(lua_State *L);
static void queueThread(lua_State *L, lua_State *thread, double delay);

static int soundCall(lua_State *L, bool play) {
    SoundNode *s = dynamic_cast<SoundNode*>(toInstance(L, 1));
    if (!s) return luaL_error(L, "not a Sound");
    if (scriptOnSound) scriptOnSound(s, play);
    return 0;
}
static int mPlay(lua_State *L) { return soundCall(L, true); }
static int mStop(lua_State *L) { return soundCall(L, false); }

#include "world.h"
#include "gui.h"
#include "joints.h"

static const struct { const char *name; lua_CFunction fn; } instanceMethods[] = {
    {"Play", mPlay}, {"play", mPlay}, {"Stop", mStop}, {"stop", mStop}, {"Pause", mStop}, {"pause", mStop},
    {"GetChildren", mGetChildren}, {"FindFirstChild", mFindFirstChild}, {"Remove", mRemove}, {"Destroy", mRemove},
    {"Clone", mClone}, {"IsA", mIsA}, {"GetFullName", mGetFullName}, {"MakeJoints", mMakeJoints}, {"BreakJoints", mBreakJoints},
    {"TakeDamage", mTakeDamage}, {"IsDescendantOf", mIsDescendantOf}, {"Children", mGetChildren},
    {"GetPlayerFromCharacter", mGetPlayerFromCharacter}, {"PlayerFromCharacter", mGetPlayerFromCharacter},
    {"GetService", mGetService}, {"service", mGetService}, {"GetPlayers", mGetPlayers}, {"AddItem", mDebrisAddItem},
    {"MoveTo", mMoveTo}, {"SaveNumber", mSaveValue}, {"SaveString", mSaveValue}, {"SaveBoolean", mSaveValue},
    {"LoadNumber", mLoadNumber}, {"LoadString", mLoadString}, {"LoadBoolean", mLoadBoolean},
    {"FindPartsInRegion3", mFindPartsInRegion3}, {"FindPartsInRegion3WithIgnoreList", mFindPartsInRegion3},
    {"FindPartOnRay", mFindPartOnRay}, {"FindPartOnRayWithIgnoreList", mFindPartOnRay}, {"findPartOnRay", mFindPartOnRay},
    {"GetMass", mGetMass}, {"getMass", mGetMass},
    {"SetMinutesAfterMidnight", mSetMinutes}, {"GetMinutesAfterMidnight", mGetMinutes},
    {"WaitForDataReady", mWaitForDataReady}, {"AwardBadge", mAwardBadge}, {"UserHasBadge", mUserHasBadge},
    {nullptr, nullptr}};

// Signals: userdata {node, event}; :connect(f) returns a connection
struct LSignal { Node *node; int event; };
struct LConnection { int id; };

static int sigConnect(lua_State *L) {
    LSignal *s = (LSignal *)luaL_checkudata(L, 1, MT_SIGNAL);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    Connection c;
    c.id = scripts.nextConnection++;
    c.node = s->node;
    c.event = s->event;
    c.funcRef = luaL_ref(L, LUA_REGISTRYINDEX);
    c.connected = true;
    c.once = false;
    scripts.connectionsByNode[c.node].push_back((int)scripts.connections.size());
    scripts.connections.push_back(c);
    LConnection *lc = (LConnection *)lua_newuserdata(L, sizeof(LConnection));
    lc->id = c.id;
    luaL_getmetatable(L, MT_CONNECTION);
    lua_setmetatable(L, -2);
    return 1;
}
// signal:wait() parks the thread until the event fires and returns its argument.
static int sigWait(lua_State *L) {
    LSignal *s = (LSignal *)luaL_checkudata(L, 1, MT_SIGNAL);
    Connection c;
    c.id = scripts.nextConnection++;
    c.node = s->node;
    c.event = s->event;
    lua_pushthread(L);
    c.funcRef = luaL_ref(L, LUA_REGISTRYINDEX);
    c.connected = true;
    c.once = true;
    scripts.connectionsByNode[c.node].push_back((int)scripts.connections.size());
    scripts.connections.push_back(c);
    return lua_yield(L, 0);
}
static int sigIndex(lua_State *L) {
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "wait") || !strcmp(k, "Wait")) { lua_pushcfunction(L, sigWait); return 1; }
    if (!strcmp(k, "connect") || !strcmp(k, "Connect")) { lua_pushcfunction(L, sigConnect); return 1; }
    return luaL_error(L, "%s is not a valid member of RBXScriptSignal", k);
}
static int connDisconnect(lua_State *L) {
    LConnection *lc = (LConnection *)luaL_checkudata(L, 1, MT_CONNECTION);
    for (size_t i = 0; i < scripts.connections.size(); i++)
        if (scripts.connections[i].id == lc->id) scripts.connections[i].connected = false;
    return 0;
}
static int connIndex(lua_State *L) {
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "disconnect") || !strcmp(k, "Disconnect")) { lua_pushcfunction(L, connDisconnect); return 1; }
    return luaL_error(L, "%s is not a valid member of RBXScriptConnection", k);
}

static bool resumeThread(lua_State *thread, int nargs, const char *where);

// Call every connected handler on a new thread, with one argument.
template <typename PushArg>
static void fireEventWith(Node *n, int event, PushArg pushArg) {
    if (!scripts.L) return;
    std::unordered_map<Node*, std::vector<int> >::iterator it = scripts.connectionsByNode.find(n);
    if (it == scripts.connectionsByNode.end()) return;
    std::vector<int> list = it->second;             // copy: handlers may connect more
    for (size_t li = 0; li < list.size(); li++) {
        Connection c = scripts.connections[list[li]];
        if (!c.connected || c.event != event) continue;
        if (c.once) {
            scripts.connections[list[li]].connected = false;
            lua_rawgeti(scripts.L, LUA_REGISTRYINDEX, c.funcRef);
            lua_State *waiting = lua_tothread(scripts.L, -1);
            lua_pop(scripts.L, 1);
            if (waiting && lua_status(waiting) == LUA_YIELD) {
                int before = lua_gettop(waiting);
                pushArg(waiting);
                resumeThread(waiting, lua_gettop(waiting) - before, scriptEventNames[event]);
            }
            luaL_unref(scripts.L, LUA_REGISTRYINDEX, c.funcRef);
            continue;
        }
        lua_State *th = lua_newthread(scripts.L);
        int ref = luaL_ref(scripts.L, LUA_REGISTRYINDEX);
        lua_rawgeti(th, LUA_REGISTRYINDEX, c.funcRef);
        pushArg(th);
        resumeThread(th, lua_gettop(th) - 1, scriptEventNames[event]);
        luaL_unref(scripts.L, LUA_REGISTRYINDEX, ref);
    }
}
static void fireEvent(Node *n, int event, Node *arg) { fireEventWith(n, event, [&](lua_State *th) { pushInstance(th, arg); }); }
static void fireEventString(Node *n, int event, const char *arg) {
    fireEventWith(n, event, [&](lua_State *th) { lua_pushstring(th, arg); });
}
// Explosion.Hit(part, distance)
static void fireEventHit(Node *n, Node *part, double distance) {
    fireEventWith(n, EV_HIT, [&](lua_State *th) { pushInstance(th, part); lua_pushnumber(th, distance); });
}

// Touched for parts in flight (a meteor): what each moving part with a handler
// has run into since it was last looked at. The character's touches come from
// the character code.
static void scriptTouchSweep() {
    static std::unordered_map<Node*, std::vector<Part*> > before;
    static Node *world = nullptr;
    if (world != scripts.workspace) { before.clear(); world = scripts.workspace; }
    std::vector<Part*> movers;
    for (size_t i = 0; i < scripts.connections.size(); i++) {
        const Connection &c = scripts.connections[i];
        if (!c.connected || c.event != EV_TOUCHED || nodeKind(c.node) != K_PART) continue;
        Part *p = static_cast<Part*>(c.node);
        if ((p->anchored && !p->held) || !inWorld(p)) continue;
        Body *b = p->simulated && !p->scriptDynamic && !p->held ? physicsBodyOf(p) : nullptr;
        if ((p->held || (b && !b->asleep && v3len(b->vel) > 2.0f)) && std::find(movers.begin(), movers.end(), p) == movers.end())
            movers.push_back(p);
    }
    for (size_t i = 0; i < movers.size() && i < 16; i++) {
        Part *p = movers[i];
        const float *m = &p->cf.R00, *at = &p->cf.X, *s = &p->scale.x;
        float lo[3], hi[3];
        for (int k = 0; k < 3; k++) {
            float e = (fabsf(m[k * 3] * s[0]) + fabsf(m[k * 3 + 1] * s[1]) + fabsf(m[k * 3 + 2] * s[2])) * 0.5f + 0.5f;
            lo[k] = at[k] - e; hi[k] = at[k] + e;
        }
        const std::vector<ScriptPartBox> &boxes = scriptPartBoxes();
        std::vector<Part*> now;
        for (size_t j = 0; j < boxes.size() && now.size() < 8; j++) {
            const ScriptPartBox &b = boxes[j];
            if (b.part == p || b.lo[0] > hi[0] || b.hi[0] < lo[0] || b.lo[2] > hi[2] || b.hi[2] < lo[2] ||
                b.lo[1] > hi[1] || b.hi[1] < lo[1] || !inWorld(b.part)) continue;
            now.push_back(b.part);
        }
        std::vector<Part*> &was = before[p];
        for (size_t j = 0; j < now.size(); j++)
            if (std::find(was.begin(), was.end(), now[j]) == was.end()) fireEvent(p, EV_TOUCHED, now[j]);
        was.swap(now);
    }
}

// The player used one of their GUI buttons
static void scriptClick(Node *n) {
    fireEventWith(n, EV_MOUSE_DOWN, [](lua_State *) {});
    fireEventWith(n, EV_MOUSE_UP, [](lua_State *) {});
    fireEventWith(n, EV_CLICK, [](lua_State *) {});
}

// Members: every name scripts can index is looked up once in a hash table
enum PropId {
    P_NONE, P_NAME, P_CLASSNAME, P_PARENT, P_ARCHIVABLE, P_POSITION, P_SIZE, P_CFRAME, P_BRICKCOLOR,
    P_TRANSPARENCY, P_REFLECTANCE, P_ANCHORED, P_CANCOLLIDE, P_LOCKED, P_VELOCITY, P_ROTVELOCITY,
    P_SURFACE, P_DISABLED, P_TEXT, P_VALUE, P_HEALTH, P_MAXHEALTH, P_WALKSPEED, P_CHARACTER,
    P_DATAREADY, P_USERID, P_LOCALPLAYER, P_WORKSPACE, P_BLASTRADIUS, P_BLASTPRESSURE,
    P_SOUNDID, P_VOLUME, P_LOOPED, P_SHAPE, P_FORMFACTOR, P_JUMP, P_TARGETPOINT
};
enum MemberType { M_PROP, M_METHOD, M_EVENT };
struct Member { int type, id; };

static const std::unordered_map<std::string, Member> &memberTable() {
    static std::unordered_map<std::string, Member> t;
    if (!t.empty()) return t;
    const struct { const char *name; int id; } props[] = {
        {"Name", P_NAME}, {"ClassName", P_CLASSNAME}, {"className", P_CLASSNAME}, {"Parent", P_PARENT},
        {"Archivable", P_ARCHIVABLE}, {"archivable", P_ARCHIVABLE}, {"Position", P_POSITION}, {"Size", P_SIZE},
        {"size", P_SIZE}, {"CFrame", P_CFRAME}, {"BrickColor", P_BRICKCOLOR}, {"Transparency", P_TRANSPARENCY},
        {"Reflectance", P_REFLECTANCE}, {"Anchored", P_ANCHORED}, {"CanCollide", P_CANCOLLIDE}, {"Locked", P_LOCKED},
        {"Velocity", P_VELOCITY}, {"RotVelocity", P_ROTVELOCITY}, {"TopSurface", P_SURFACE},
        {"BottomSurface", P_SURFACE}, {"LeftSurface", P_SURFACE}, {"RightSurface", P_SURFACE},
        {"FrontSurface", P_SURFACE}, {"BackSurface", P_SURFACE}, {"Disabled", P_DISABLED}, {"Text", P_TEXT},
        {"Value", P_VALUE}, {"Health", P_HEALTH}, {"MaxHealth", P_MAXHEALTH}, {"WalkSpeed", P_WALKSPEED},
        {"Character", P_CHARACTER}, {"DataReady", P_DATAREADY}, {"userId", P_USERID}, {"UserId", P_USERID},
        {"LocalPlayer", P_LOCALPLAYER}, {"Workspace", P_WORKSPACE}, {"BlastRadius", P_BLASTRADIUS},
        {"BlastPressure", P_BLASTPRESSURE}, {"SoundId", P_SOUNDID}, {"Volume", P_VOLUME}, {"Looped", P_LOOPED},
        {"Jump", P_JUMP}, {"TargetPoint", P_TARGETPOINT}, {"Shape", P_SHAPE}, {"shape", P_SHAPE}, {"FormFactor", P_FORMFACTOR}, {"formFactor", P_FORMFACTOR},
        {nullptr, 0}};
    for (int i = 0; props[i].name; i++) t[props[i].name] = Member{M_PROP, props[i].id};
    for (int i = 0; instanceMethods[i].name; i++) t[instanceMethods[i].name] = Member{M_METHOD, i};
    for (int e = 0; e < EV_COUNT; e++) t[scriptEventNames[e]] = Member{M_EVENT, e};
    return t;
}

static const Member *findMember(const char *k) {
    const std::unordered_map<std::string, Member> &t = memberTable();
    std::unordered_map<std::string, Member>::const_iterator it = t.find(k);
    return it == t.end() ? nullptr : &it->second;
}

// The player whose script is running: its Backpack's, PlayerGui's or
// character's; the first player for anything else.
static Node *scriptOwner(lua_State *L) {
    lua_getfield(L, LUA_GLOBALSINDEX, "script");
    Node **u = (Node **)lua_touserdata(L, -1);
    lua_pop(L, 1);
    for (Node *n = u ? *u : nullptr; n; n = n->parent) {
        if (dynamic_cast<PlayerNode*>(n)) return n;
        for (size_t i = 0; scripts.players && i < scripts.players->children.size(); i++)
            if (PlayerNode *p = dynamic_cast<PlayerNode*>(scripts.players->children[i]))
                if (p->character == n) return p;
    }
    return scripts.players ? findChildOfType(scripts.players, "Player") : nullptr;
}

static bool getProperty(lua_State *L, Node *n, int id) {
    int kind = nodeKind(n);
    switch (id) {
        case P_NAME: lua_pushstring(L, n->name); return true;
        case P_CLASSNAME: lua_pushstring(L, className(n)); return true;
        case P_PARENT: pushInstance(L, n->parent); return true;
        case P_ARCHIVABLE: lua_pushboolean(L, 1); return true;
        case P_WORKSPACE: if (n != scripts.game) return false; pushInstance(L, scripts.workspace); return true;
        case P_LOCALPLAYER: if (n != scripts.players) return false; pushInstance(L, scriptOwner(L)); return true;
    }
    if (kind == K_PART) {
        Part *p = static_cast<Part*>(n);
        switch (id) {
            case P_POSITION: pushVec3(L, p->cf.X, p->cf.Y, p->cf.Z); return true;
            case P_SIZE: pushVec3(L, p->scale.x, p->scale.y, p->scale.z); return true;
            case P_CFRAME: { LCFrame c; partToCFrame(p, c); pushCFrame(L, c); return true; }
            case P_BRICKCOLOR: pushBrickColor(L, p->color); return true;
            case P_TRANSPARENCY: lua_pushnumber(L, p->transparency); return true;
            case P_REFLECTANCE: lua_pushnumber(L, 0); return true;
            case P_ANCHORED: lua_pushboolean(L, p->anchored); return true;
            case P_CANCOLLIDE: lua_pushboolean(L, p->canCollide); return true;
            case P_LOCKED: lua_pushboolean(L, p->locked); return true;
            case P_VELOCITY: {
                Body *b = p->simulated && !p->scriptDynamic ? physicsBodyOf(p) : nullptr;
                if (b) pushVec3(L, b->vel.x, b->vel.y, b->vel.z);
                else pushVec3(L, p->velocity.x, p->velocity.y, p->velocity.z);
                return true;
            }
            case P_ROTVELOCITY: {
                Body *b = p->simulated && !p->scriptDynamic ? physicsBodyOf(p) : nullptr;
                if (b) pushVec3(L, b->angVel.x, b->angVel.y, b->angVel.z);
                else pushVec3(L, 0, 0, 0);
                return true;
            }
            case P_SURFACE: lua_pushinteger(L, 0); return true;
            case P_SHAPE: lua_pushstring(L, p->shape == SHAPE_BALL ? "Ball" : p->shape == SHAPE_CYLINDER ? "Cylinder" : "Block"); return true;
            case P_FORMFACTOR: lua_pushstring(L, "Custom"); return true;
        }
        return false;
    }
    switch (kind) {
        case K_SCRIPT: if (id == P_DISABLED) { lua_pushboolean(L, static_cast<ScriptNode*>(n)->disabled); return true; } break;
        case K_TEXT: if (id == P_TEXT) { lua_pushstring(L, static_cast<TextNode*>(n)->text.c_str()); return true; } break;
        case K_SOUND: {
            SoundNode *s = static_cast<SoundNode*>(n);
            if (id == P_SOUNDID) { lua_pushstring(L, s->soundId.c_str()); return true; }
            if (id == P_VOLUME) { lua_pushnumber(L, s->volume); return true; }
            if (id == P_LOOPED) { lua_pushboolean(L, s->looped); return true; }
            break;
        }
        case K_VALUE:
            if (id == P_VALUE) {
                ValueNode *v = static_cast<ValueNode*>(n);
                if (v->kind == VALUE_STRING) lua_pushstring(L, v->str.c_str());
                else if (v->kind == VALUE_BOOL) lua_pushboolean(L, v->number != 0);
                else if (v->kind == VALUE_OBJECT) pushInstance(L, v->object);
                else if (v->kind == VALUE_VECTOR3) pushVec3(L, v->vector[0], v->vector[1], v->vector[2]);
                else if (v->kind == VALUE_BRICKCOLOR) pushBrickColor(L, (int)v->number);
                else lua_pushnumber(L, v->number);
                return true;
            }
            break;
        case K_HUMANOID: {
            HumanoidNode *h = static_cast<HumanoidNode*>(n);
            if (id == P_HEALTH) { lua_pushnumber(L, h->health); return true; }
            if (id == P_MAXHEALTH) { lua_pushnumber(L, h->maxHealth); return true; }
            if (id == P_WALKSPEED) { lua_pushnumber(L, h->walkSpeed); return true; }
            if (id == P_JUMP) { lua_pushboolean(L, h->jump); return true; }
            if (id == P_TARGETPOINT) { pushVec3(L, h->target[0], h->target[1], h->target[2]); return true; }
            break;
        }
        case K_PLAYER: {
            PlayerNode *pl = static_cast<PlayerNode*>(n);
            if (id == P_CHARACTER) { pushInstance(L, pl->character); return true; }
            if (id == P_DATAREADY) { lua_pushboolean(L, 1); return true; }     // solo: always ready
            if (id == P_USERID) { lua_pushinteger(L, pl->userId); return true; }
            break;
        }
    }
    return false;
}

static bool setProperty(lua_State *L, Node *n, int id, const char *k) {
    int kind = nodeKind(n);
    if (id == P_NAME) { snprintf(n->name, sizeof(n->name), "%s", luaL_checkstring(L, 3)); return true; }
    if (id == P_PARENT) { setParent(n, toInstance(L, 3)); return true; }
    if (kind == K_PART) {
        Part *p = static_cast<Part*>(n);
        switch (id) {
            case P_POSITION: { LVec3 *v = checkVec3(L, 3); p->cf.X = (float)v->x; p->cf.Y = (float)v->y; p->cf.Z = (float)v->z; break; }
            case P_SIZE: {
                LVec3 *v = checkVec3(L, 3);
                p->scale.x = (float)fmax(v->x, 0.2); p->scale.y = (float)fmax(v->y, 0.2); p->scale.z = (float)fmax(v->z, 0.2);
                break;
            }
            case P_CFRAME: cframeToPart(*checkCFrame(L, 3), p); break;
            case P_BRICKCOLOR: p->color = ((LBrickColor *)luaL_checkudata(L, 3, MT_BRICKCOLOR))->number; break;
            case P_TRANSPARENCY: p->transparency = (float)luaL_checknumber(L, 3); break;
            case P_ANCHORED: p->anchored = lua_toboolean(L, 3) != 0; break;
            case P_CANCOLLIDE: p->canCollide = lua_toboolean(L, 3) != 0; break;
            case P_LOCKED: p->locked = lua_toboolean(L, 3) != 0; return true;
            case P_VELOCITY: case P_ROTVELOCITY: {
                LVec3 *v = checkVec3(L, 3);
                V3 to = v3((float)v->x, (float)v->y, (float)v->z);
                Body *b = p->simulated && !p->scriptDynamic ? physicsBodyOf(p) : nullptr;
                if (id == P_VELOCITY) { p->velocity.x = to.x; p->velocity.y = to.y; p->velocity.z = to.z; }
                p->pushed = 150;
                if (b) {
                    (id == P_VELOCITY ? b->vel : b->angVel) = to;
                    b->asleep = false; b->sleepTimer = b->restTimer = 0;
                }
                return true;
            }
            case P_SHAPE: {
                if (p->shape > SHAPE_CYLINDER) return true;     // wedges stay wedges
                if (lua_type(L, 3) == LUA_TNUMBER) { int v = (int)lua_tonumber(L, 3); p->shape = v >= 0 && v <= 2 ? v : SHAPE_BLOCK; }
                else { const char *v = luaL_checkstring(L, 3); p->shape = !strcmp(v, "Ball") ? SHAPE_BALL : !strcmp(v, "Cylinder") ? SHAPE_CYLINDER : SHAPE_BLOCK; }
                break;
            }
            case P_REFLECTANCE: case P_SURFACE: case P_FORMFACTOR: case P_ARCHIVABLE:
                return true;     // not modelled yet: accepted, nothing changes, nothing to redraw
            default: return false;
        }
        // Anchoring, or moving a loose part, changes the physics
        if (scriptOnStructure && inWorld(p) &&
            (id == P_ANCHORED || ((id == P_POSITION || id == P_CFRAME || id == P_SIZE) && !p->anchored)))
            scriptOnStructure(p, STRUCT_CHANGED);
        markDirty(p, k);
        fireEventString(p, EV_CHANGED, k);
        return true;
    }
    if (id == P_POSITION || id == P_BLASTRADIUS || id == P_BLASTPRESSURE) {
        if (ExplosionNode *e = dynamic_cast<ExplosionNode*>(n)) {
            if (id == P_POSITION) { LVec3 *v = checkVec3(L, 3); e->pos[0] = (float)v->x; e->pos[1] = (float)v->y; e->pos[2] = (float)v->z; }
            else if (id == P_BLASTRADIUS) e->radius = (float)luaL_checknumber(L, 3);
            else e->pressure = (float)luaL_checknumber(L, 3);
            return true;
        }
    }
    switch (kind) {
        case K_SCRIPT:
            if (id == P_DISABLED) {
                ScriptNode *s = static_cast<ScriptNode*>(n);
                s->disabled = lua_toboolean(L, 3) != 0;
                if (scripts.running && !s->disabled && scriptRunsThere(s)) scriptQueueScripts(s);
                return true;
            }
            break;
        case K_TEXT: if (id == P_TEXT) { static_cast<TextNode*>(n)->text = luaL_checkstring(L, 3); return true; } break;
        case K_SOUND: {
            SoundNode *s = static_cast<SoundNode*>(n);
            if (id == P_SOUNDID) { s->soundId = luaL_checkstring(L, 3); return true; }
            if (id == P_VOLUME) { s->volume = (float)luaL_checknumber(L, 3); return true; }
            if (id == P_LOOPED) { s->looped = lua_toboolean(L, 3) != 0; return true; }
            break;
        }
        case K_VALUE:
            if (id == P_VALUE) {
                ValueNode *v = static_cast<ValueNode*>(n);
                if (v->kind == VALUE_STRING) v->str = luaL_checkstring(L, 3);
                else if (v->kind == VALUE_BOOL) v->number = lua_toboolean(L, 3);
                else if (v->kind == VALUE_OBJECT) v->object = toInstance(L, 3);
                else if (v->kind == VALUE_VECTOR3) { LVec3 *a = checkVec3(L, 3); v->vector[0] = (float)a->x; v->vector[1] = (float)a->y; v->vector[2] = (float)a->z; }
                else if (v->kind == VALUE_BRICKCOLOR) v->number = ((LBrickColor *)luaL_checkudata(L, 3, MT_BRICKCOLOR))->number;
                else { v->number = luaL_checknumber(L, 3); if (v->integer) v->number = floor(v->number + 0.5); }
                fireEventString(v, EV_CHANGED, "Value");
                return true;
            }
            break;
        case K_HUMANOID: {
            HumanoidNode *h = static_cast<HumanoidNode*>(n);
            if (id == P_HEALTH) {
                float before = h->health;
                h->health = (float)fmax(0.0, fmin(luaL_checknumber(L, 3), (double)h->maxHealth));
                if (before > 0 && h->health <= 0) fireEvent(h, EV_DIED, nullptr);
                return true;
            }
            if (id == P_MAXHEALTH) { h->maxHealth = (float)luaL_checknumber(L, 3); return true; }
            if (id == P_WALKSPEED) { h->walkSpeed = (float)luaL_checknumber(L, 3); return true; }
            if (id == P_JUMP) {
                h->jump = lua_toboolean(L, 3) != 0;
                if (h->jump && scriptOnWalk) scriptOnWalk(h);
                return true;
            }
            break;
        }
    }
    return false;
}

// 2007 lookup order: property, method, event, child with that name.
static int instIndexName(lua_State *L, Node *n, const char *k) {
    if (Mesh *m = nodeKind(n) == K_NODE ? dynamic_cast<Mesh*>(n) : nullptr) {
        if (!strcmp(k, "Scale")) { pushVec3(L, m->meshScale.x, m->meshScale.y, m->meshScale.z); return 1; }
        if (!strcmp(k, "Offset")) { pushVec3(L, m->offset.x, m->offset.y, m->offset.z); return 1; }
    }
    if (MouseNode *m = nodeKind(n) == K_NODE ? dynamic_cast<MouseNode*>(n) : nullptr) {
        if (!strcmp(k, "Hit")) { LCFrame c; jointToCFrame(m->hit, c); pushCFrame(L, c); return 1; }
        if (!strcmp(k, "Target")) { pushInstance(L, m->target); return 1; }
        if (!strcmp(k, "Icon")) { lua_pushstring(L, m->icon.c_str()); return 1; }
        if (!strcmp(k, "X") || !strcmp(k, "Y")) { lua_pushnumber(L, 0); return 1; }
        if (!strcmp(k, "ViewSizeX")) { lua_pushnumber(L, scriptScreenW); return 1; }
        if (!strcmp(k, "ViewSizeY")) { lua_pushnumber(L, scriptScreenH); return 1; }
    }
    if (JointNode *j = nodeKind(n) == K_NODE ? dynamic_cast<JointNode*>(n) : nullptr) if (jointGet(L, j, k)) return 1;
    if (LightingNode *l = nodeKind(n) == K_NODE ? dynamic_cast<LightingNode*>(n) : nullptr) if (lightingGet(L, l, k)) return 1;
    if (nodeKind(n) == K_GUI && guiGet(L, static_cast<GuiNode*>(n), k)) return 1;
    if (nodeKind(n) == K_LIGHT && lightGet(L, static_cast<LightNode*>(n), k)) return 1;
    if (const Member *m = findMember(k)) {
        if (m->type == M_PROP) {
            if (getProperty(L, n, m->id)) return 1;
        } else if (m->type == M_METHOD) {
            lua_pushcfunction(L, instanceMethods[m->id].fn);
            return 1;
        } else {
            LSignal *sg = (LSignal *)lua_newuserdata(L, sizeof(LSignal));
            sg->node = n;
            sg->event = m->id;
            luaL_getmetatable(L, MT_SIGNAL);
            lua_setmetatable(L, -2);
            return 1;
        }
    }
    if (looseGet(L, n, k)) return 1;
    if (!strcmp(k, "CameraSubject") && !strcmp(n->type, "Camera")) { lua_pushnil(L); return 1; }
    if (!strcmp(k, "PrimaryPart") && !strcmp(n->type, "Model")) {
        Node *torso = findChildNamed(n, "Torso");
        pushInstance(L, torso ? torso : findChildNamed(n, "Head"));
        return 1;
    }
    if (Node *c = findChildNamed(n, k)) { pushInstance(L, c); return 1; }
    return 0;
}

static bool instSetName(lua_State *L, Node *n, const char *k) {
    if (nodeKind(n) == K_LIGHT && lightSet(L, static_cast<LightNode*>(n), k)) return true;
    if (n->type[0] == 'C' && !strcmp(n->type, "Camera")) return true;       // the camera isn't scripted
    if (Mesh *m = nodeKind(n) == K_NODE ? dynamic_cast<Mesh*>(n) : nullptr) {
        if (!strcmp(k, "Scale") || !strcmp(k, "Offset")) {
            LVec3 *v = checkVec3(L, 3);
            vec3 &to = k[0] == 'S' ? m->meshScale : m->offset;
            to.x = (float)v->x; to.y = (float)v->y; to.z = (float)v->z;
            if (m->parent) markDirty(m->parent, k);
            return true;
        }
    }
    // Physical properties the engine doesn't have: accepted, nothing changes
    if (nodeKind(n) == K_PART && (!strcmp(k, "Elasticity") || !strcmp(k, "Friction") || !strcmp(k, "Material"))) return true;
    if (MouseNode *m = nodeKind(n) == K_NODE ? dynamic_cast<MouseNode*>(n) : nullptr) {
        if (!strcmp(k, "Icon")) { m->icon = luaL_checkstring(L, 3); return true; }
        if (!strcmp(k, "TargetFilter")) return true;
    }
    if (JointNode *j = nodeKind(n) == K_NODE ? dynamic_cast<JointNode*>(n) : nullptr) if (jointSet(L, j, k)) return true;
    if (LightingNode *l = nodeKind(n) == K_NODE ? dynamic_cast<LightingNode*>(n) : nullptr) if (lightingSet(L, l, k)) return true;
    if (nodeKind(n) == K_GUI && guiSet(L, static_cast<GuiNode*>(n), k)) { fireEventString(n, EV_CHANGED, k); return true; }
    const Member *m = findMember(k);
    return m && m->type == M_PROP && setProperty(L, n, m->id, k);
}

// Objects that aren't parts keep whatever else a script gives them.
static bool instSetLoose(lua_State *L, Node *n, const char *k) {
    if (nodeKind(n) == K_PART || !looseSet(L, n, k, 3)) return false;
    fireEventString(n, EV_CHANGED, k);
    return true;
}

static int instIndex(lua_State *L) {
    Node *n = toInstance(L, 1);
    const char *k = luaL_checkstring(L, 2);
    if (instIndexName(L, n, k)) return 1;
    // 2007: retry with a capital first letter (script.parent, :getChildren(), :remove())
    if (k[0] >= 'a' && k[0] <= 'z') {
        std::string cap = k;
        cap[0] = (char)(cap[0] - 'a' + 'A');
        if (instIndexName(L, n, cap.c_str())) return 1;
    }
    return luaL_error(L, "%s is not a valid member of %s", k, className(n));
}

static int instNewIndex(lua_State *L) {
    Node *n = toInstance(L, 1);
    const char *k = luaL_checkstring(L, 2);
    if (instSetName(L, n, k)) return 0;
    if (k[0] >= 'a' && k[0] <= 'z') {
        std::string cap = k;
        cap[0] = (char)(cap[0] - 'a' + 'A');
        if (instSetName(L, n, cap.c_str())) return 0;
    }
    if (instSetLoose(L, n, k)) return 0;
    return luaL_error(L, "%s is not a valid member of %s", k, className(n));
}

static int instToString(lua_State *L) { lua_pushstring(L, toInstance(L, 1)->name); return 1; }
static int instEq(lua_State *L) { lua_pushboolean(L, toInstance(L, 1) == toInstance(L, 2)); return 1; }

// Instance.new(className [, parent])
static int instanceNew(lua_State *L) {
    const char *c = luaL_checkstring(L, 1);
    Node *n;
    if (!strcmp(c, "Part") || !strcmp(c, "SpawnLocation") || !strcmp(c, "Seat") || !strcmp(c, "TrussPart")) n = new Part;
    else if (!strcmp(c, "WedgePart")) { Part *p = new Part; p->shape = SHAPE_WEDGE; n = p; }
    else if (!strcmp(c, "Message") || !strcmp(c, "Hint")) n = new TextNode;
    else if (!strcmp(c, "Script") || !strcmp(c, "LocalScript")) n = new ScriptNode;
    else if (!strcmp(c, "Humanoid")) n = new HumanoidNode;
    else if (!strcmp(c, "Sound")) n = new SoundNode;
    else if (strstr(c, "Value")) {
        ValueNode *v = new ValueNode;
        if (!strcmp(c, "StringValue")) v->kind = VALUE_STRING;
        else if (!strcmp(c, "BoolValue")) v->kind = VALUE_BOOL;
        else if (!strcmp(c, "ObjectValue")) v->kind = VALUE_OBJECT;
        else if (!strcmp(c, "Vector3Value")) v->kind = VALUE_VECTOR3;
        else if (!strcmp(c, "BrickColorValue")) v->kind = VALUE_BRICKCOLOR;
        v->integer = !strcmp(c, "IntValue");
        n = v;
    } else if (!strcmp(c, "SpecialMesh") || !strcmp(c, "BlockMesh") || !strcmp(c, "CylinderMesh")) {
        Mesh *m = new Mesh;
        if (!strcmp(c, "CylinderMesh")) m->meshType = MESH_CYLINDER_Y;
        n = m;
    } else if (!strcmp(c, "Decal") || !strcmp(c, "Texture")) n = new Decal;
    else if (!strcmp(c, "Explosion")) n = new ExplosionNode;
    else if (!strcmp(c, "SpotLight") || !strcmp(c, "PointLight") || !strcmp(c, "DirectionalLight")) {
        LightNode *l = new LightNode;
        l->kind = c[0] == 'S' ? LIGHT_SPOT : c[0] == 'P' ? LIGHT_POINT : LIGHT_DIRECTIONAL;
        n = l;
    }
    else if (!strcmp(c, "HopperBin")) n = new HopperNode;
    else if (!strcmp(c, "Weld") || !strcmp(c, "ManualWeld") || !strcmp(c, "Snap") || !strcmp(c, "Glue") ||
             !strcmp(c, "Motor") || !strcmp(c, "Motor6D")) n = new JointNode;
    else if (guiClassKind(c) >= 0) { GuiNode *g = new GuiNode; g->kind = guiClassKind(c); n = g; }
    else n = new Node;      // Model, Folder, Explosion, ... (behaviour comes later)
    snprintf(n->type, sizeof(n->type), "%s", c);
    snprintf(n->name, sizeof(n->name), "%s", c);
    n->parent = nullptr;
    if (Part *p = dynamic_cast<Part*>(n)) {
        p->cf.X = 0; p->cf.Y = 0; p->cf.Z = 0;
        p->anchored = false;
        p->truss = !strcmp(c, "TrussPart");
    }
    if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) setParent(n, toInstance(L, 2));
    pushInstance(L, n);
    return 1;
}

// ---------------------------------------------------------------------------
// Globals: print, tick, time, wait, delay, spawn

static int luaPrint(lua_State *L) {
    std::string line;
    int n = lua_gettop(L);
    lua_getglobal(L, "tostring");
    for (int i = 1; i <= n; i++) {
        lua_pushvalue(L, -1);
        lua_pushvalue(L, i);
        lua_call(L, 1, 1);
        const char *s = lua_tostring(L, -1);
        if (i > 1) line += " ";
        line += s ? s : "?";
        lua_pop(L, 1);
    }
    print_message("Script: %s\n", line.c_str());
    return 0;
}

static int luaTick(lua_State *L) { lua_pushnumber(L, platformTime()); return 1; }
static int luaTime(lua_State *L) { lua_pushnumber(L, scripts.time); return 1; }

static void queueThread(lua_State *L, lua_State *thread, double delay) {
    WaitingThread w;
    w.thread = thread;
    lua_pushthread(thread);
    lua_xmove(thread, L, 1);
    w.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    if (delay < SCRIPT_MIN_WAIT) delay = SCRIPT_MIN_WAIT;
    w.wakeAt = scripts.time + delay;
    w.since = scripts.time;
    lua_getfield(thread, LUA_GLOBALSINDEX, "script");
    Node **owner = (Node **)lua_touserdata(thread, -1);
    w.owner = owner ? *owner : nullptr;
    lua_pop(thread, 1);
    scripts.waiting.push_back(w);
}

static int luaWait(lua_State *L) {
    queueThread(L, L, luaL_optnumber(L, 1, 0));
    return lua_yield(L, 0);
}

// delay(t, f) / spawn(f): run f on a new thread later
static int luaDelay(lua_State *L) {
    double t = luaL_optnumber(L, 1, 0);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_State *th = lua_newthread(L);
    lua_pushvalue(L, 2);
    lua_xmove(L, th, 1);
    queueThread(L, th, t);
    lua_pop(L, 1);
    return 0;
}
static int luaSpawn(lua_State *L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_State *th = lua_newthread(L);
    lua_pushvalue(L, 1);
    lua_xmove(L, th, 1);
    queueThread(L, th, 0);
    lua_pop(L, 1);
    return 0;
}

// Debris:AddItem(item, seconds): remove it later
static int mDebrisAddItem(lua_State *L) {
    Node *item = toInstance(L, 2);
    double t = luaL_optnumber(L, 3, 10);
    lua_State *th = lua_newthread(L);
    luaL_loadstring(th, "local item = ... item.Parent = nil");
    pushInstance(th, item);
    // The thread starts with the chunk and its argument already on its stack
    queueThread(L, th, t);
    lua_pop(L, 1);
    return 0;
}

// Resume a thread; it either finishes, errors, or waits (wait/delay queued it).
static bool resumeThread(lua_State *thread, int nargs, const char *where) {
    int status = lua_resume(thread, nargs);
    if (status == 0 || status == LUA_YIELD) return true;
    scriptError(thread, where);
    return false;
}

// ---------------------------------------------------------------------------
// Setup and stepping

static void registerMeta(lua_State *L, const char *name, const luaL_Reg *methods) {
    luaL_newmetatable(L, name);
    luaL_register(L, nullptr, methods);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "__type");
    lua_pop(L, 1);
}

static void registerLib(lua_State *L, const char *name, const luaL_Reg *fns) {
    lua_newtable(L);
    luaL_register(L, nullptr, fns);
    lua_setglobal(L, name);
}

static void scriptFindScripts(Node *n, std::vector<ScriptNode*> &out) {
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n)) out.push_back(s);
    for (size_t i = 0; i < n->children.size(); i++) scriptFindScripts(n->children[i], out);
}

static void scriptStart(ScriptNode *s) {
    lua_State *L = scripts.L;
    s->started = true;
    lua_State *th = lua_newthread(L);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    // Its own globals, falling back to the shared ones
    lua_newtable(th);
    lua_newtable(th);
    lua_pushvalue(th, LUA_GLOBALSINDEX);
    lua_setfield(th, -2, "__index");
    lua_setmetatable(th, -2);
    lua_replace(th, LUA_GLOBALSINDEX);
    pushInstance(th, s);
    lua_setfield(th, LUA_GLOBALSINDEX, "script");

    std::string chunk = "=" + std::string(s->parent ? s->parent->name : "") + "." + s->name;
    // Source text only: precompiled Lua can break out of the interpreter, and
    // places arrive from servers.
    bool compiled = !s->source.empty() && s->source[0] == LUA_SIGNATURE[0];
    if (compiled) lua_pushstring(th, "precompiled scripts are not run");
    if (compiled || luaL_loadbuffer(th, s->source.data(), s->source.size(), chunk.c_str())) {
        scriptError(th, s->name);
    } else {
        scripts.scriptsRun++;
        resumeThread(th, 0, s->name);
    }
    luaL_unref(L, LUA_REGISTRYINDEX, ref);
}

// Create the Lua state for a place and run its scripts (those in Workspace,
// as in 2007; LocalScripts too, since solo play has no server).
static void scriptInit(Node *game, Node *workspace) {
    scripts = ScriptRuntime();
    scripts.game = game;
    scripts.workspace = workspace;
    lua_State *L = luaL_newstate();
    scripts.L = L;
    lua_pushcfunction(L, luaopen_base);   lua_call(L, 0, 0);
    lua_pushcfunction(L, luaopen_string); lua_call(L, 0, 0);
    lua_pushcfunction(L, luaopen_math);   lua_call(L, 0, 0);
    lua_pushcfunction(L, luaopen_table);  lua_call(L, 0, 0);
    // Base library parts scripts must not have
    lua_pushnil(L); lua_setglobal(L, "dofile");
    lua_pushnil(L); lua_setglobal(L, "loadfile");
    lua_pushnil(L); lua_setglobal(L, "load");
    lua_pushnil(L); lua_setglobal(L, "loadstring");

    lua_newtable(L);                        // instance cache, weak values
    lua_newtable(L);
    lua_pushstring(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, instanceCacheKey);

    static const luaL_Reg vecMeta[] = {{"__index", vecIndex}, {"__add", vecAdd}, {"__sub", vecSub}, {"__mul", vecMul},
                                       {"__div", vecDiv}, {"__unm", vecUnm}, {"__eq", vecEq}, {"__tostring", vecToString}, {nullptr, nullptr}};
    static const luaL_Reg cfMeta[] = {{"__index", cfIndex}, {"__mul", cfMul}, {"__add", cfAdd}, {"__sub", cfSub},
                                      {"__tostring", cfToString}, {nullptr, nullptr}};
    static const luaL_Reg brickMeta[] = {{"__index", brickIndex}, {"__eq", brickEq}, {nullptr, nullptr}};
    static const luaL_Reg colorMeta[] = {{"__index", color3Index}, {nullptr, nullptr}};
    static const luaL_Reg instMeta[] = {{"__index", instIndex}, {"__newindex", instNewIndex}, {"__tostring", instToString},
                                        {"__eq", instEq}, {nullptr, nullptr}};
    static const luaL_Reg sigMeta[] = {{"__index", sigIndex}, {nullptr, nullptr}};
    static const luaL_Reg connMeta[] = {{"__index", connIndex}, {nullptr, nullptr}};
    registerMeta(L, MT_VECTOR3, vecMeta);
    registerMeta(L, MT_CFRAME, cfMeta);
    registerMeta(L, MT_BRICKCOLOR, brickMeta);
    registerMeta(L, MT_COLOR3, colorMeta);
    registerMeta(L, MT_INSTANCE, instMeta);
    registerMeta(L, MT_SIGNAL, sigMeta);
    registerMeta(L, MT_CONNECTION, connMeta);
    luaL_getmetatable(L, MT_VECTOR3);
    metaRefVec3 = luaL_ref(L, LUA_REGISTRYINDEX);
    luaL_getmetatable(L, MT_INSTANCE);
    metaRefInstance = luaL_ref(L, LUA_REGISTRYINDEX);

    static const luaL_Reg vecLib[] = {{"new", vecNew}, {nullptr, nullptr}};
    static const luaL_Reg cfLib[] = {{"new", cfNew}, {"Angles", cfAngles}, {"fromEulerAnglesXYZ", cfAngles}, {nullptr, nullptr}};
    static const luaL_Reg brickLib[] = {{"new", brickNew}, {"random", brickRandom}, {"Random", brickRandom},
        {"White", brickNamed<1>}, {"Black", brickNamed<26>}, {"Red", brickNamed<21>}, {"Blue", brickNamed<23>},
        {"Green", brickNamed<28>}, {"Yellow", brickNamed<24>}, {"Gray", brickNamed<194>}, {"DarkGray", brickNamed<199>},
        {nullptr, nullptr}};
    static const luaL_Reg colorLib[] = {{"new", color3New}, {nullptr, nullptr}};
    static const luaL_Reg instLib[] = {{"new", instanceNew}, {nullptr, nullptr}};
    registerLib(L, "Vector3", vecLib);
    registerLib(L, "CFrame", cfLib);
    registerLib(L, "BrickColor", brickLib);
    registerLib(L, "Color3", colorLib);
    registerLib(L, "Instance", instLib);
    static const luaL_Reg regionMeta[] = {{"__index", regionIndex}, {nullptr, nullptr}};
    static const luaL_Reg rayMeta[] = {{"__index", rayIndex}, {nullptr, nullptr}};
    registerMeta(L, MT_REGION3, regionMeta);
    registerMeta(L, MT_RAY, rayMeta);
    static const luaL_Reg regionLib[] = {{"new", regionNew}, {nullptr, nullptr}};
    static const luaL_Reg rayLib[] = {{"new", rayNew}, {nullptr, nullptr}};
    registerLib(L, "Region3", regionLib);
    registerLib(L, "Ray", rayLib);
    static const luaL_Reg udimMeta[] = {{"__index", udim2Index}, {nullptr, nullptr}};
    registerMeta(L, MT_UDIM2, udimMeta);
    static const luaL_Reg udimLib[] = {{"new", udim2New}, {nullptr, nullptr}};
    registerLib(L, "UDim2", udimLib);
    scriptBoxesOf = nullptr;

    lua_register(L, "print", luaPrint);
    lua_register(L, "tick", luaTick);
    lua_register(L, "time", luaTime);
    lua_register(L, "wait", luaWait);
    lua_register(L, "delay", luaDelay);
    lua_register(L, "spawn", luaSpawn);
    lua_register(L, "httpStart", luaHttpStart);
    lua_register(L, "httpPoll", luaHttpPoll);
    lua_register(L, "Wait", luaWait);
    lua_newtable(L);
    lua_setglobal(L, "shared");
    // Enum.Material.Plastic and the like read as their names, "Plastic"
    luaL_loadstring(L, "local function names(depth) return setmetatable({}, {__index = function(t, k) "
                       "if depth == 0 then return names(1) end return k end}) end Enum = names(0)");
    lua_call(L, 0, 0);
    pushInstance(L, game);
    lua_setglobal(L, "game");
    pushInstance(L, game);
    lua_setglobal(L, "Game");
    pushInstance(L, workspace);
    lua_setglobal(L, "workspace");
    pushInstance(L, workspace);
    lua_setglobal(L, "Workspace");

    scripts.players = findChildOfType(game, "Players");
}

// Run every enabled Script in Workspace.
static void scriptRunAll() {
    if (!scripts.L || !scripts.workspace) return;
    scripts.running = true;
    std::vector<ScriptNode*> list;
    scriptFindScripts(scripts.workspace, list);
    for (size_t i = 0; i < list.size(); i++)
        if (!list[i]->disabled && !list[i]->source.empty()) scriptStart(list[i]);
    print_message("Scripts: %d started, %d errors, %d threads waiting\n",
                  scripts.scriptsRun, scripts.errors, (int)scripts.waiting.size());
}

// Advance game time and resume due threads (stops early when over budget;
// the rest run next frame).
static void scriptStep(double dt) {
    if (!scripts.L) return;
    scripts.time += dt;
    double start = platformTime();
    std::vector<WaitingThread> due;
    for (size_t i = 0; i < scripts.waiting.size();) {
        if (scripts.waiting[i].wakeAt <= scripts.time) {
            due.push_back(scripts.waiting[i]);
            scripts.waiting.erase(scripts.waiting.begin() + i);
        } else {
            i++;
        }
    }
    // RunService.Stepped(time, step)
    if (Node *run = findChildOfType(scripts.game, "RunService")) {
        double now = scripts.time;
        fireEventWith(run, EV_STEPPED, [now, dt](lua_State *th) { lua_pushnumber(th, now); lua_pushnumber(th, dt); });
    }
    scriptTouchSweep();
    std::vector<ScriptNode*> starting;
    starting.swap(scripts.starting);
    for (size_t i = 0; i < starting.size(); i++)
        if (!starting[i]->started && !starting[i]->disabled && scriptRunsThere(starting[i])) scriptStart(starting[i]);
    for (size_t i = 0; i < due.size(); i++) {
        // A script that has been taken out of the game (an old character's) is over
        if (due[i].owner) {
            Node *top = due[i].owner;
            while (top->parent) top = top->parent;
            if (top != scripts.game) { luaL_unref(scripts.L, LUA_REGISTRYINDEX, due[i].ref); continue; }
        }
        if (platformTime() - start > SCRIPT_TIME_BUDGET) {
            scripts.waiting.push_back(due[i]);      // next frame
            continue;
        }
        WaitingThread &w = due[i];
        int nargs = 0;
        if (lua_status(w.thread) == LUA_YIELD) {   // returning from wait(): the time waited
            lua_pushnumber(w.thread, scripts.time - w.since);
            lua_pushnumber(w.thread, scripts.time);
            nargs = 2;
        } else {                                     // a new thread from delay/spawn/Debris
            nargs = lua_gettop(w.thread) - 1;
        }
        double r0 = scriptLogDirty ? platformTime() : 0;
        char from[160] = "";
        if (scriptLogDirty) {
            lua_Debug ar;
            if (lua_getstack(w.thread, 1, &ar) && lua_getinfo(w.thread, "Sl", &ar))
                snprintf(from, sizeof(from), "%s:%d", ar.short_src, ar.currentline);
        }
        resumeThread(w.thread, nargs, "wait");
        if (scriptLogDirty) {
            double ms = (platformTime() - r0) * 1000;
            if (ms > 20) {
                char to[160] = "finished";
                lua_Debug ar;
                if (lua_status(w.thread) == LUA_YIELD && lua_getstack(w.thread, 1, &ar) && lua_getinfo(w.thread, "Sl", &ar))
                    snprintf(to, sizeof(to), "%s:%d", ar.short_src, ar.currentline);
                print_message("Scripts: %.1f ms from %s to %s\n", ms, from[0] ? from : "start", to);
            }
        }
        luaL_unref(scripts.L, LUA_REGISTRYINDEX, w.ref);
    }
}

static void scriptShutdown() {
    if (scripts.L) lua_close(scripts.L);
    scripts = ScriptRuntime();
}

#endif // _SCRIPT_H_
