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
    - Changes scripts make to parts set scriptWorldDirty; the game rebuilds
      the static world from it (see gameUpdate).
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

#define SCRIPT_MIN_WAIT     (1.0 / 30.0)    // wait() with no time: one 2007 heartbeat
#define SCRIPT_TIME_BUDGET  0.004           // seconds of script time per frame before resuming waits next frame

// ---------------------------------------------------------------------------
// State

struct WaitingThread {
    lua_State *thread;
    int ref;            // registry reference that keeps the thread alive
    double wakeAt;      // game time
    double since;       // when it started waiting
};

struct Connection {
    int id;
    Node *node;
    int event;          // ScriptEvent
    int funcRef;        // registry reference to the Lua function
    bool connected;
};

enum ScriptEvent { EV_TOUCHED, EV_CHILD_ADDED, EV_CHILD_REMOVED, EV_CHANGED, EV_PLAYER_ADDED, EV_DIED, EV_CHATTED,
                   EV_TOUCH_ENDED, EV_COUNT };
static const char *const scriptEventNames[EV_COUNT] = {"Touched", "ChildAdded", "ChildRemoved", "Changed", "PlayerAdded",
                                                       "Died", "Chatted", "TouchEnded"};

struct ScriptRuntime {
    lua_State *L = nullptr;
    Node *game = nullptr, *workspace = nullptr, *players = nullptr;
    double time = 0;
    std::vector<WaitingThread> waiting;
    std::vector<Connection> connections;
    int nextConnection = 1;
    int scriptsRun = 0, errors = 0;
};

static ScriptRuntime scripts;
static bool scriptWorldDirty = false;       // a script changed parts of the static world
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

static void markDirty(Node *n) {
    if (inWorld(n) || dynamic_cast<Part*>(n)) scriptWorldDirty = true;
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

static void pushVec3(lua_State *L, double x, double y, double z) {
    LVec3 *v = (LVec3 *)lua_newuserdata(L, sizeof(LVec3));
    v->x = x; v->y = y; v->z = z;
    luaL_getmetatable(L, MT_VECTOR3);
    lua_setmetatable(L, -2);
}
static LVec3 *checkVec3(lua_State *L, int i) { return (LVec3 *)luaL_checkudata(L, i, MT_VECTOR3); }
static LVec3 *toVec3(lua_State *L, int i) {
    void *p = lua_touserdata(L, i);
    if (!p || !lua_getmetatable(L, i)) return nullptr;
    luaL_getmetatable(L, MT_VECTOR3);
    bool ok = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);
    return ok ? (LVec3 *)p : nullptr;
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
    } else return luaL_error(L, "%s is not a valid member of Vector3", k);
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
static int cfIndex(lua_State *L) {
    LCFrame *c = checkCFrame(L, 1);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "p") || !strcmp(k, "Position")) pushVec3(L, c->p[0], c->p[1], c->p[2]);
    else if (!strcmp(k, "x") || !strcmp(k, "X")) lua_pushnumber(L, c->p[0]);
    else if (!strcmp(k, "y") || !strcmp(k, "Y")) lua_pushnumber(L, c->p[1]);
    else if (!strcmp(k, "z") || !strcmp(k, "Z")) lua_pushnumber(L, c->p[2]);
    else if (!strcmp(k, "lookVector")) pushVec3(L, -c->r[0][2], -c->r[1][2], -c->r[2][2]);
    else return luaL_error(L, "%s is not a valid member of CFrame", k);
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
    if (lua_isnumber(L, 1)) { pushBrickColor(L, (int)lua_tonumber(L, 1)); return 1; }
    const char *name = luaL_checkstring(L, 1);
    for (int i = 0; brickColorNames[i].name; i++)
        if (!strcmp(brickColorNames[i].name, name)) { pushBrickColor(L, brickColorNames[i].number); return 1; }
    pushBrickColor(L, 194);
    return 1;
}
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
    Node **u = (Node **)luaL_checkudata(L, i, MT_INSTANCE);
    return *u;
}

static const char *className(Node *n) { return n->type[0] ? n->type : "Instance"; }

static void fireEvent(Node *n, int event, Node *arg);
static void fireEventString(Node *n, int event, const char *arg);

static void setParent(Node *n, Node *newParent) {
    Node *old = n->parent;
    if (old == newParent) return;
    for (Node *p = newParent; p; p = p->parent)
        if (p == n) return;                  // can't parent to a descendant
    markDirty(n);
    n->Reparent(newParent);
    markDirty(n);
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
static int mNoop(lua_State *) { return 0; }       // MakeJoints, BreakJoints: joints are rebuilt with the world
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
    p->data[key] = lua_tostring(L, -1);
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
    markDirty(n);
    return 0;
}
static int mDebrisAddItem(lua_State *L);

static const struct { const char *name; lua_CFunction fn; } instanceMethods[] = {
    {"GetChildren", mGetChildren}, {"FindFirstChild", mFindFirstChild}, {"Remove", mRemove}, {"Destroy", mRemove},
    {"Clone", mClone}, {"IsA", mIsA}, {"GetFullName", mGetFullName}, {"MakeJoints", mNoop}, {"BreakJoints", mNoop},
    {"GetService", mGetService}, {"service", mGetService}, {"GetPlayers", mGetPlayers}, {"AddItem", mDebrisAddItem},
    {"MoveTo", mMoveTo}, {"SaveNumber", mSaveValue}, {"SaveString", mSaveValue}, {"SaveBoolean", mSaveValue},
    {"LoadNumber", mLoadNumber}, {"LoadString", mLoadString}, {"LoadBoolean", mLoadBoolean},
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
    scripts.connections.push_back(c);
    LConnection *lc = (LConnection *)lua_newuserdata(L, sizeof(LConnection));
    lc->id = c.id;
    luaL_getmetatable(L, MT_CONNECTION);
    lua_setmetatable(L, -2);
    return 1;
}
static int sigIndex(lua_State *L) {
    const char *k = luaL_checkstring(L, 2);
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
    for (size_t i = 0; i < scripts.connections.size(); i++) {
        Connection c = scripts.connections[i];      // copy: handlers may connect more
        if (!c.connected || c.node != n || c.event != event) continue;
        lua_State *th = lua_newthread(scripts.L);
        int ref = luaL_ref(scripts.L, LUA_REGISTRYINDEX);
        lua_rawgeti(th, LUA_REGISTRYINDEX, c.funcRef);
        pushArg(th);
        resumeThread(th, 1, scriptEventNames[event]);
        luaL_unref(scripts.L, LUA_REGISTRYINDEX, ref);
    }
}
static void fireEvent(Node *n, int event, Node *arg) { fireEventWith(n, event, [&](lua_State *th) { pushInstance(th, arg); }); }
static void fireEventString(Node *n, int event, const char *arg) {
    fireEventWith(n, event, [&](lua_State *th) { lua_pushstring(th, arg); });
}

// Properties
static bool getProperty(lua_State *L, Node *n, const char *k) {
    if (!strcmp(k, "Name")) { lua_pushstring(L, n->name); return true; }
    if (!strcmp(k, "ClassName") || !strcmp(k, "className")) { lua_pushstring(L, className(n)); return true; }
    if (!strcmp(k, "Parent")) { pushInstance(L, n->parent); return true; }
    if (!strcmp(k, "Archivable") || !strcmp(k, "archivable")) { lua_pushboolean(L, 1); return true; }
    if (Part *p = dynamic_cast<Part*>(n)) {
        if (!strcmp(k, "Position")) { pushVec3(L, p->cf.X, p->cf.Y, p->cf.Z); return true; }
        if (!strcmp(k, "Size") || !strcmp(k, "size")) { pushVec3(L, p->scale.x, p->scale.y, p->scale.z); return true; }
        if (!strcmp(k, "CFrame")) { LCFrame c; partToCFrame(p, c); pushCFrame(L, c); return true; }
        if (!strcmp(k, "BrickColor")) { pushBrickColor(L, p->color); return true; }
        if (!strcmp(k, "Transparency")) { lua_pushnumber(L, p->transparency); return true; }
        if (!strcmp(k, "Reflectance")) { lua_pushnumber(L, 0); return true; }
        if (!strcmp(k, "Anchored")) { lua_pushboolean(L, p->anchored); return true; }
        if (!strcmp(k, "CanCollide")) { lua_pushboolean(L, p->canCollide); return true; }
        if (!strcmp(k, "Locked")) { lua_pushboolean(L, p->locked); return true; }
        if (!strcmp(k, "Velocity") || !strcmp(k, "RotVelocity")) { pushVec3(L, 0, 0, 0); return true; }
    }
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n))
        if (!strcmp(k, "Disabled")) { lua_pushboolean(L, s->disabled); return true; }
    if (TextNode *t = dynamic_cast<TextNode*>(n))
        if (!strcmp(k, "Text")) { lua_pushstring(L, t->text.c_str()); return true; }
    if (ValueNode *v = dynamic_cast<ValueNode*>(n)) {
        if (!strcmp(k, "Value")) {
            if (v->kind == VALUE_STRING) lua_pushstring(L, v->str.c_str());
            else if (v->kind == VALUE_BOOL) lua_pushboolean(L, v->number != 0);
            else if (v->kind == VALUE_OBJECT) pushInstance(L, v->object);
            else lua_pushnumber(L, v->number);
            return true;
        }
    }
    if (HumanoidNode *h = dynamic_cast<HumanoidNode*>(n)) {
        if (!strcmp(k, "Health")) { lua_pushnumber(L, h->health); return true; }
        if (!strcmp(k, "MaxHealth")) { lua_pushnumber(L, h->maxHealth); return true; }
        if (!strcmp(k, "WalkSpeed")) { lua_pushnumber(L, h->walkSpeed); return true; }
    }
    if (PlayerNode *pl = dynamic_cast<PlayerNode*>(n)) {
        if (!strcmp(k, "Character")) { pushInstance(L, pl->character); return true; }
        if (!strcmp(k, "DataReady")) { lua_pushboolean(L, 1); return true; }     // solo: always ready
        if (!strcmp(k, "userId") || !strcmp(k, "UserId")) { lua_pushinteger(L, pl->userId); return true; }
    }
    if (n == scripts.players && !strcmp(k, "LocalPlayer")) {
        pushInstance(L, findChildOfType(n, "Player"));
        return true;
    }
    if (n == scripts.game && !strcmp(k, "Workspace")) { pushInstance(L, scripts.workspace); return true; }
    return false;
}

static bool setProperty(lua_State *L, Node *n, const char *k) {
    if (!strcmp(k, "Name")) {
        snprintf(n->name, sizeof(n->name), "%s", luaL_checkstring(L, 3));
        return true;
    }
    if (!strcmp(k, "Parent")) { setParent(n, toInstance(L, 3)); return true; }
    if (Part *p = dynamic_cast<Part*>(n)) {
        bool changed = true;
        if (!strcmp(k, "Position")) { LVec3 *v = checkVec3(L, 3); p->cf.X = (float)v->x; p->cf.Y = (float)v->y; p->cf.Z = (float)v->z; }
        else if (!strcmp(k, "Size") || !strcmp(k, "size")) {
            LVec3 *v = checkVec3(L, 3);
            p->scale.x = (float)fmax(v->x, 0.2); p->scale.y = (float)fmax(v->y, 0.2); p->scale.z = (float)fmax(v->z, 0.2);
        }
        else if (!strcmp(k, "CFrame")) cframeToPart(*checkCFrame(L, 3), p);
        else if (!strcmp(k, "BrickColor")) p->color = ((LBrickColor *)luaL_checkudata(L, 3, MT_BRICKCOLOR))->number;
        else if (!strcmp(k, "Transparency")) p->transparency = (float)luaL_checknumber(L, 3);
        else if (!strcmp(k, "Anchored")) p->anchored = lua_toboolean(L, 3) != 0;
        else if (!strcmp(k, "CanCollide")) p->canCollide = lua_toboolean(L, 3) != 0;
        else if (!strcmp(k, "Locked")) p->locked = lua_toboolean(L, 3) != 0;
        else if (!strcmp(k, "Reflectance") || !strcmp(k, "Velocity") || !strcmp(k, "RotVelocity") ||
                 !strcmp(k, "TopSurface") || !strcmp(k, "BottomSurface")) { /* not modelled yet */ }
        else changed = false;
        if (changed) { markDirty(p); fireEventString(p, EV_CHANGED, k); return true; }
    }
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n))
        if (!strcmp(k, "Disabled")) { s->disabled = lua_toboolean(L, 3) != 0; return true; }
    if (TextNode *t = dynamic_cast<TextNode*>(n))
        if (!strcmp(k, "Text")) { t->text = luaL_checkstring(L, 3); return true; }
    if (ValueNode *v = dynamic_cast<ValueNode*>(n)) {
        if (!strcmp(k, "Value")) {
            if (v->kind == VALUE_STRING) v->str = luaL_checkstring(L, 3);
            else if (v->kind == VALUE_BOOL) v->number = lua_toboolean(L, 3);
            else if (v->kind == VALUE_OBJECT) v->object = toInstance(L, 3);
            else { v->number = luaL_checknumber(L, 3); if (v->integer) v->number = floor(v->number + 0.5); }
            fireEventString(v, EV_CHANGED, "Value");
            return true;
        }
    }
    if (HumanoidNode *h = dynamic_cast<HumanoidNode*>(n)) {
        if (!strcmp(k, "Health")) {
            float before = h->health;
            h->health = (float)fmax(0.0, fmin(luaL_checknumber(L, 3), (double)h->maxHealth));
            if (before > 0 && h->health <= 0) fireEvent(h, EV_DIED, nullptr);
            return true;
        }
        if (!strcmp(k, "MaxHealth")) { h->maxHealth = (float)luaL_checknumber(L, 3); return true; }
        if (!strcmp(k, "WalkSpeed")) { h->walkSpeed = (float)luaL_checknumber(L, 3); return true; }
    }
    return false;
}

static int instIndexName(lua_State *L, Node *n, const char *k) {
    if (getProperty(L, n, k)) return 1;
    for (int i = 0; instanceMethods[i].name; i++)
        if (!strcmp(instanceMethods[i].name, k)) { lua_pushcfunction(L, instanceMethods[i].fn); return 1; }
    for (int e = 0; e < EV_COUNT; e++) {
        if (!strcmp(scriptEventNames[e], k)) {
            LSignal *s = (LSignal *)lua_newuserdata(L, sizeof(LSignal));
            s->node = n;
            s->event = e;
            luaL_getmetatable(L, MT_SIGNAL);
            lua_setmetatable(L, -2);
            return 1;
        }
    }
    if (Node *c = findChildNamed(n, k)) { pushInstance(L, c); return 1; }
    return 0;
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
    if (setProperty(L, n, k)) return 0;
    if (k[0] >= 'a' && k[0] <= 'z') {
        std::string cap = k;
        cap[0] = (char)(cap[0] - 'a' + 'A');
        if (setProperty(L, n, cap.c_str())) return 0;
    }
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
    else if (strstr(c, "Value")) {
        ValueNode *v = new ValueNode;
        if (!strcmp(c, "StringValue")) v->kind = VALUE_STRING;
        else if (!strcmp(c, "BoolValue")) v->kind = VALUE_BOOL;
        else if (!strcmp(c, "ObjectValue")) v->kind = VALUE_OBJECT;
        v->integer = !strcmp(c, "IntValue");
        n = v;
    } else if (!strcmp(c, "SpecialMesh") || !strcmp(c, "BlockMesh") || !strcmp(c, "CylinderMesh")) {
        Mesh *m = new Mesh;
        if (!strcmp(c, "CylinderMesh")) m->meshType = MESH_CYLINDER_Y;
        n = m;
    } else if (!strcmp(c, "Decal") || !strcmp(c, "Texture")) n = new Decal;
    else n = new Node;      // Model, Folder, Explosion, ... (behaviour comes later)
    snprintf(n->type, sizeof(n->type), "%s", c);
    snprintf(n->name, sizeof(n->name), "%s", c);
    n->parent = nullptr;
    if (Part *p = dynamic_cast<Part*>(n)) {
        p->cf.X = 0; p->cf.Y = 0; p->cf.Z = 0;
        p->anchored = false;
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
    scripts.waiting.push_back(w);
}

static int luaWait(lua_State *L) {
    queueThread(L, L, luaL_optnumber(L, 1, 0));
    return lua_yield(L, 0);
}

// delay(t, f) / spawn(f): run f on a new thread later
static int luaDelay(lua_State *L) {
    double t = luaL_checknumber(L, 1);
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
    if (luaL_loadbuffer(th, s->source.data(), s->source.size(), chunk.c_str())) {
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

    static const luaL_Reg vecLib[] = {{"new", vecNew}, {nullptr, nullptr}};
    static const luaL_Reg cfLib[] = {{"new", cfNew}, {"Angles", cfAngles}, {"fromEulerAnglesXYZ", cfAngles}, {nullptr, nullptr}};
    static const luaL_Reg brickLib[] = {{"new", brickNew}, {"random", brickRandom}, {nullptr, nullptr}};
    static const luaL_Reg colorLib[] = {{"new", color3New}, {nullptr, nullptr}};
    static const luaL_Reg instLib[] = {{"new", instanceNew}, {nullptr, nullptr}};
    registerLib(L, "Vector3", vecLib);
    registerLib(L, "CFrame", cfLib);
    registerLib(L, "BrickColor", brickLib);
    registerLib(L, "Color3", colorLib);
    registerLib(L, "Instance", instLib);

    lua_register(L, "print", luaPrint);
    lua_register(L, "tick", luaTick);
    lua_register(L, "time", luaTime);
    lua_register(L, "wait", luaWait);
    lua_register(L, "delay", luaDelay);
    lua_register(L, "spawn", luaSpawn);
    lua_register(L, "Wait", luaWait);
    lua_newtable(L);
    lua_setglobal(L, "shared");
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
    for (size_t i = 0; i < due.size(); i++) {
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
        resumeThread(w.thread, nargs, "wait");
        luaL_unref(scripts.L, LUA_REGISTRYINDEX, w.ref);
    }
}

static void scriptShutdown() {
    if (scripts.L) lua_close(scripts.L);
    scripts = ScriptRuntime();
}

#endif // _SCRIPT_H_
