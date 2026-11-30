/*
    Scripts and joints (Weld, Snap, Motor), and the Lighting service. Included
    by script.h.
*/

#ifndef _SCRIPT_JOINTS_H_
#define _SCRIPT_JOINTS_H_

static void jointToCFrame(const float c[12], LCFrame &out) {
    for (int i = 0; i < 3; i++) out.p[i] = c[i];
    for (int i = 0; i < 9; i++) out.r[i / 3][i % 3] = c[3 + i];
}

// A new or changed joint in the world: the second part moves to where the joint
// puts it, and is held there.
static void jointApply(JointNode *j) {
    Part *a = dynamic_cast<Part*>(j->part0), *b = dynamic_cast<Part*>(j->part1);
    if (!a || !b || a == b || !inWorld(j) || !inWorld(a) || !inWorld(b)) return;
    LCFrame at, c0, c1;
    partToCFrame(a, at);
    jointToCFrame(j->c0, c0);
    jointToCFrame(j->c1, c1);
    cframeToPart(cframeMul(cframeMul(at, c0), cframeInverse(c1)), b);
    markDirty(b, "joint");
    if (scriptOnStructure) {
        scriptOnStructure(a, STRUCT_MAKE_JOINTS);
        scriptOnStructure(b, STRUCT_MAKE_JOINTS);
    }
}

// Something has come into the world: apply any joints that came with it.
// (Those whose parts came with it already fit, as the place file has them.)
static void jointArrived(Node *n) {
    if (JointNode *j = dynamic_cast<JointNode*>(n)) jointApply(j);
}

static bool jointGet(lua_State *L, JointNode *j, const char *k) {
    if (!strcmp(k, "Part0")) pushInstance(L, j->part0);
    else if (!strcmp(k, "Part1")) pushInstance(L, j->part1);
    else if (!strcmp(k, "C0") || !strcmp(k, "C1")) {
        LCFrame c;
        jointToCFrame(k[1] == '0' ? j->c0 : j->c1, c);
        pushCFrame(L, c);
    } else return false;
    return true;
}

static bool jointSet(lua_State *L, JointNode *j, const char *k) {
    if (!strcmp(k, "Part0")) j->part0 = toInstance(L, 3);
    else if (!strcmp(k, "Part1")) j->part1 = toInstance(L, 3);
    else if (!strcmp(k, "C0") || !strcmp(k, "C1")) {
        const LCFrame *c = checkCFrame(L, 3);
        float *to = k[1] == '0' ? j->c0 : j->c1;
        for (int i = 0; i < 3; i++) to[i] = (float)c->p[i];
        for (int i = 0; i < 9; i++) to[3 + i] = (float)c->r[i / 3][i % 3];
    } else return false;
    jointApply(j);
    return true;
}

// ---- Lighting ---------------------------------------------------------------

static void lightingChanged(LightingNode *l) { if (scriptOnLighting) scriptOnLighting(l); }

static bool lightingGet(lua_State *L, LightingNode *l, const char *k) {
    if (!strcmp(k, "TimeOfDay")) {
        int seconds = (int)(l->timeOfDay * 3600 + 0.5f);
        char text[16];
        snprintf(text, sizeof(text), "%02d:%02d:%02d", seconds / 3600 % 24, seconds / 60 % 60, seconds % 60);
        lua_pushstring(L, text);
    } else if (!strcmp(k, "Brightness")) lua_pushnumber(L, l->brightness);
    else if (!strcmp(k, "Ambient")) pushColor3(L, l->ambient);
    else if (!strcmp(k, "TopAmbientV9")) pushColor3(L, l->topAmbient);
    else if (!strcmp(k, "BottomAmbientV9")) pushColor3(L, l->bottomAmbient);
    else return false;
    return true;
}

static bool lightingSet(lua_State *L, LightingNode *l, const char *k) {
    if (!strcmp(k, "TimeOfDay")) {
        int h = 0, m = 0, s = 0;
        if (lua_type(L, 3) == LUA_TNUMBER) l->timeOfDay = (float)fmod(lua_tonumber(L, 3), 24.0);
        else { sscanf(luaL_checkstring(L, 3), "%d:%d:%d", &h, &m, &s); l->timeOfDay = fmodf(h + m / 60.0f + s / 3600.0f, 24.0f); }
    } else if (!strcmp(k, "Brightness")) l->brightness = (float)luaL_checknumber(L, 3);
    else if (!strcmp(k, "Ambient") || !strcmp(k, "TopAmbientV9") || !strcmp(k, "BottomAmbientV9")) {
        LColor3 *c = (LColor3 *)luaL_checkudata(L, 3, MT_COLOR3);
        float *to = k[0] == 'A' ? l->ambient : k[0] == 'T' ? l->topAmbient : l->bottomAmbient;
        to[0] = (float)c->r; to[1] = (float)c->g; to[2] = (float)c->b;
        if (k[0] == 'A') l->hasAmbient = true;
    } else return false;
    lightingChanged(l);
    return true;
}

static bool lightGet(lua_State *L, LightNode *l, const char *k) {
    if (!strcmp(k, "Color")) pushColor3(L, l->color);
    else if (!strcmp(k, "Brightness")) lua_pushnumber(L, l->brightness);
    else if (!strcmp(k, "Range")) lua_pushnumber(L, l->range);
    else if (!strcmp(k, "Angle")) lua_pushnumber(L, l->angle);
    else if (!strcmp(k, "Enabled")) lua_pushboolean(L, l->enabled);
    else return false;
    return true;
}

static bool lightSet(lua_State *L, LightNode *l, const char *k) {
    if (!strcmp(k, "Color")) {
        LColor3 *c = (LColor3 *)luaL_checkudata(L, 3, MT_COLOR3);
        l->color[0] = (float)c->r; l->color[1] = (float)c->g; l->color[2] = (float)c->b;
    } else if (!strcmp(k, "Brightness") || !strcmp(k, "Range") || !strcmp(k, "Angle")) {
        double v = luaL_checknumber(L, 3), most = k[0] == 'B' ? 10 : k[0] == 'R' ? 200 : 180;
        (k[0] == 'B' ? l->brightness : k[0] == 'R' ? l->range : l->angle) = (float)(v > 0 ? v < most ? v : most : 0);
    } else if (!strcmp(k, "Enabled")) l->enabled = lua_toboolean(L, 3) != 0;
    else return false;
    markDirty(l, k);
    return true;
}

static int mSetMinutes(lua_State *L) {
    LightingNode *l = dynamic_cast<LightingNode*>(toInstance(L, 1));
    if (!l) return luaL_error(L, "SetMinutesAfterMidnight: not Lighting");
    double m = fmod(luaL_checknumber(L, 2), 1440.0);
    l->timeOfDay = (float)((m < 0 ? m + 1440 : m) / 60);
    lightingChanged(l);
    return 0;
}
static int mGetMinutes(lua_State *L) {
    LightingNode *l = dynamic_cast<LightingNode*>(toInstance(L, 1));
    if (!l) return luaL_error(L, "GetMinutesAfterMidnight: not Lighting");
    lua_pushnumber(L, l->timeOfDay * 60);
    return 1;
}

#endif // _SCRIPT_JOINTS_H_
