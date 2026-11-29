/*
    What later places ask of the world from scripts (2010-2011): Region3 and
    Ray, the parts in a region or along a ray, and properties of objects the
    engine has no class for (Fire.Size, BodyForce.force, Tool.GripPos...).
    Included by script.h.
*/

#ifndef _SCRIPT_WORLD_H_
#define _SCRIPT_WORLD_H_

#define MT_REGION3 "Region3"
#define MT_RAY     "Ray"

struct LRegion3 { double lo[3], hi[3]; };
struct LRay { double o[3], d[3]; };

static int regionNew(lua_State *L) {
    LVec3 *a = checkVec3(L, 1), *b = checkVec3(L, 2);
    LRegion3 *r = (LRegion3 *)lua_newuserdata(L, sizeof(LRegion3));
    const double u[3] = {a->x, a->y, a->z}, v[3] = {b->x, b->y, b->z};
    for (int i = 0; i < 3; i++) { r->lo[i] = fmin(u[i], v[i]); r->hi[i] = fmax(u[i], v[i]); }
    luaL_getmetatable(L, MT_REGION3);
    lua_setmetatable(L, -2);
    return 1;
}
static int regionIndex(lua_State *L) {
    LRegion3 *r = (LRegion3 *)luaL_checkudata(L, 1, MT_REGION3);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "Size")) pushVec3(L, r->hi[0] - r->lo[0], r->hi[1] - r->lo[1], r->hi[2] - r->lo[2]);
    else if (!strcmp(k, "CFrame")) {
        LCFrame c = cframeIdentity();
        for (int i = 0; i < 3; i++) c.p[i] = (r->lo[i] + r->hi[i]) / 2;
        pushCFrame(L, c);
    } else return luaL_error(L, "%s is not a valid member of Region3", k);
    return 1;
}

static int rayNew(lua_State *L) {
    LVec3 *o = checkVec3(L, 1), *d = checkVec3(L, 2);
    LRay *r = (LRay *)lua_newuserdata(L, sizeof(LRay));
    r->o[0] = o->x; r->o[1] = o->y; r->o[2] = o->z;
    r->d[0] = d->x; r->d[1] = d->y; r->d[2] = d->z;
    luaL_getmetatable(L, MT_RAY);
    lua_setmetatable(L, -2);
    return 1;
}
static int rayIndex(lua_State *L) {
    LRay *r = (LRay *)luaL_checkudata(L, 1, MT_RAY);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "Origin")) pushVec3(L, r->o[0], r->o[1], r->o[2]);
    else if (!strcmp(k, "Direction")) pushVec3(L, r->d[0], r->d[1], r->d[2]);
    else return luaL_error(L, "%s is not a valid member of Ray", k);
    return 1;
}

// The parts of the world with the boxes round them, gathered at most ten times
// a second: a wave asks about dozens of regions every step.
struct ScriptPartBox { Part *part; float lo[3], hi[3]; };
static std::vector<ScriptPartBox> scriptBoxes;
static double scriptBoxesAt = -1;
static Node *scriptBoxesOf = nullptr;

static void scriptGatherBoxes(Node *n) {
    if (nodeKind(n) == K_PART) {
        Part *p = static_cast<Part*>(n);
        ScriptPartBox b;
        b.part = p;
        const float *m = &p->cf.R00, *c = &p->cf.X, *s = &p->scale.x;
        for (int i = 0; i < 3; i++) {
            float e = (fabsf(m[i * 3] * s[0]) + fabsf(m[i * 3 + 1] * s[1]) + fabsf(m[i * 3 + 2] * s[2])) * 0.5f;
            b.lo[i] = c[i] - e; b.hi[i] = c[i] + e;
        }
        scriptBoxes.push_back(b);
    }
    for (size_t i = 0; i < n->children.size(); i++) scriptGatherBoxes(n->children[i]);
}

static const std::vector<ScriptPartBox> &scriptPartBoxes() {
    if (scriptBoxesOf != scripts.workspace || scripts.time - scriptBoxesAt >= 0.1 || scripts.time < scriptBoxesAt) {
        scriptBoxes.clear();
        scriptGatherBoxes(scripts.workspace);
        scriptBoxesAt = scripts.time;
        scriptBoxesOf = scripts.workspace;
    }
    return scriptBoxes;
}

// What to leave out: one instance, or a list of them (with everything inside).
static std::vector<Node*> scriptIgnoreList(lua_State *L, int index) {
    std::vector<Node*> out;
    if (lua_istable(L, index)) {
        for (int i = 1; i <= (int)lua_objlen(L, index); i++) {
            lua_rawgeti(L, index, i);
            if (!lua_isnil(L, -1)) out.push_back(toInstance(L, lua_gettop(L)));
            lua_pop(L, 1);
        }
    } else if (!lua_isnoneornil(L, index)) {
        out.push_back(toInstance(L, index));
    }
    return out;
}
static bool scriptIgnored(Node *n, const std::vector<Node*> &ignore) {
    for (; n; n = n->parent) {
        for (size_t i = 0; i < ignore.size(); i++) if (ignore[i] == n) return true;
        if (n == scripts.workspace) return false;
    }
    return true;        // no longer in the world
}

// Workspace:FindPartsInRegion3(region, ignore, most)
static int mFindPartsInRegion3(lua_State *L) {
    LRegion3 *r = (LRegion3 *)luaL_checkudata(L, 2, MT_REGION3);
    std::vector<Node*> ignore = scriptIgnoreList(L, 3);
    int most = (int)luaL_optnumber(L, 4, 20), found = 0;
    const std::vector<ScriptPartBox> &boxes = scriptPartBoxes();
    float lo[3] = {(float)r->lo[0], (float)r->lo[1], (float)r->lo[2]};
    float hi[3] = {(float)r->hi[0], (float)r->hi[1], (float)r->hi[2]};
    lua_newtable(L);
    for (size_t i = 0; i < boxes.size() && found < most; i++) {
        const ScriptPartBox &b = boxes[i];
        if (b.lo[0] > hi[0] || b.hi[0] < lo[0] || b.lo[2] > hi[2] || b.hi[2] < lo[2] || b.lo[1] > hi[1] || b.hi[1] < lo[1]) continue;
        if (scriptIgnored(b.part, ignore)) continue;
        pushInstance(L, b.part);
        lua_rawseti(L, -2, ++found);
    }
    return 1;
}

// Workspace:FindPartOnRay(ray, ignore) -> the first part along it (or nil) and
// the point. Parts count as boxes.
static int mFindPartOnRay(lua_State *L) {
    LRay *r = (LRay *)luaL_checkudata(L, 2, MT_RAY);
    std::vector<Node*> ignore = scriptIgnoreList(L, 3);
    const std::vector<ScriptPartBox> &boxes = scriptPartBoxes();
    float best = 1.0f;          // along the ray's whole length
    Part *hit = nullptr;
    for (size_t i = 0; i < boxes.size(); i++) {
        const ScriptPartBox &b = boxes[i];
        float t0 = 0, t1 = best;
        for (int a = 0; a < 3 && t0 <= t1; a++) {   // the box round it first
            float o = (float)r->o[a], d = (float)r->d[a];
            if (fabsf(d) < 1e-6f) { if (o < b.lo[a] || o > b.hi[a]) t1 = -1; continue; }
            float u = (b.lo[a] - o) / d, v = (b.hi[a] - o) / d;
            t0 = fmaxf(t0, fminf(u, v)); t1 = fminf(t1, fmaxf(u, v));
        }
        if (t0 > t1) continue;
        Part *p = b.part;
        const float *m = &p->cf.R00, *c = &p->cf.X, *s = &p->scale.x;
        float n0 = 0, n1 = best;
        for (int a = 0; a < 3 && n0 <= n1; a++) {   // then the part itself, along its own axes
            float o = 0, d = 0;
            for (int k = 0; k < 3; k++) { o += m[k * 3 + a] * ((float)r->o[k] - c[k]); d += m[k * 3 + a] * (float)r->d[k]; }
            float h = fabsf(s[a]) * 0.5f;
            if (fabsf(d) < 1e-6f) { if (fabsf(o) > h) n1 = -1; continue; }
            float u = (-h - o) / d, v = (h - o) / d;
            n0 = fmaxf(n0, fminf(u, v)); n1 = fminf(n1, fmaxf(u, v));
        }
        if (n0 > n1 || n0 >= best || scriptIgnored(p, ignore)) continue;
        best = n0;
        hit = p;
    }
    pushInstance(L, hit);
    pushVec3(L, r->o[0] + r->d[0] * best, r->o[1] + r->d[1] * best, r->o[2] + r->d[2] * best);
    return 2;
}

// Part:GetMass(), at 2011 plastic's density
static int mGetMass(lua_State *L) {
    Part *p = dynamic_cast<Part*>(toInstance(L, 1));
    if (!p) return luaL_error(L, "GetMass: not a part");
    double v = (double)p->scale.x * p->scale.y * p->scale.z;
    if (p->shape == SHAPE_BALL) v *= 3.14159265 / 6;
    else if (p->shape == SHAPE_CYLINDER) v *= 3.14159265 / 4;
    else if (p->shape == SHAPE_WEDGE) v *= 0.5;
    lua_pushnumber(L, v * 0.7);
    return 1;
}

// ---- properties the engine keeps without understanding them ------------------

static bool looseGet(lua_State *L, Node *n, const char *k) {
    if (!n->loose) return false;
    std::map<std::string, LooseValue>::const_iterator it = n->loose->find(k);
    if (it == n->loose->end()) return false;
    const LooseValue &v = it->second;
    switch (v.kind) {
        case LOOSE_NUMBER: lua_pushnumber(L, v.v[0]); break;
        case LOOSE_BOOL: lua_pushboolean(L, v.v[0] != 0); break;
        case LOOSE_STRING: lua_pushlstring(L, v.s.data(), v.s.size()); break;
        case LOOSE_VECTOR3: pushVec3(L, v.v[0], v.v[1], v.v[2]); break;
        case LOOSE_CFRAME: {
            LCFrame c;
            for (int i = 0; i < 3; i++) c.p[i] = v.v[i];
            for (int i = 0; i < 9; i++) c.r[i / 3][i % 3] = v.v[3 + i];
            pushCFrame(L, c);
            break;
        }
        case LOOSE_BRICKCOLOR: pushBrickColor(L, (int)v.v[0]); break;
        case LOOSE_INSTANCE: pushInstance(L, v.object); break;
        default: lua_pushnil(L); break;
    }
    return true;
}
static bool looseSet(lua_State *L, Node *n, const char *k, int index) {
    LooseValue v;
    switch (lua_type(L, index)) {
        case LUA_TNUMBER: v.kind = LOOSE_NUMBER; v.v[0] = lua_tonumber(L, index); break;
        case LUA_TBOOLEAN: v.kind = LOOSE_BOOL; v.v[0] = lua_toboolean(L, index); break;
        case LUA_TSTRING: { size_t len; const char *s = lua_tolstring(L, index, &len); v.kind = LOOSE_STRING; v.s.assign(s, len); break; }
        case LUA_TNIL: v.kind = LOOSE_NIL; break;
        case LUA_TUSERDATA:
            if (hasMeta(L, index, metaRefVec3)) {
                LVec3 *a = (LVec3 *)lua_touserdata(L, index);
                v.kind = LOOSE_VECTOR3; v.v[0] = a->x; v.v[1] = a->y; v.v[2] = a->z;
                break;
            }
            luaL_getmetatable(L, MT_CFRAME);
            if (lua_getmetatable(L, index) && lua_rawequal(L, -1, -2)) {
                LCFrame *c = (LCFrame *)lua_touserdata(L, index);
                v.kind = LOOSE_CFRAME;
                for (int i = 0; i < 3; i++) v.v[i] = c->p[i];
                for (int i = 0; i < 9; i++) v.v[3 + i] = c->r[i / 3][i % 3];
                lua_pop(L, 2);
                break;
            }
            lua_settop(L, 3);
            if (hasMeta(L, index, metaRefInstance)) { v.kind = LOOSE_INSTANCE; v.object = *(Node **)lua_touserdata(L, index); break; }
            luaL_getmetatable(L, MT_BRICKCOLOR);
            if (lua_getmetatable(L, index) && lua_rawequal(L, -1, -2)) {
                v.kind = LOOSE_BRICKCOLOR;
                v.v[0] = ((LBrickColor *)lua_touserdata(L, index))->number;
                lua_pop(L, 2);
                break;
            }
            lua_settop(L, 3);
            return false;
        default: return false;
    }
    // Clones share them until one changes
    if (!n->loose) n->loose.reset(new std::map<std::string, LooseValue>);
    else if (n->loose.use_count() > 1) n->loose.reset(new std::map<std::string, LooseValue>(*n->loose));
    (*n->loose)[k] = v;
    return true;
}

#endif // _SCRIPT_WORLD_H_
