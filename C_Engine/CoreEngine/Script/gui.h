/*
    Scripts and the GUI objects: UDim2, and the properties of ScreenGui, Frame,
    TextLabel, TextButton, ImageLabel. Included by script.h.
*/

#ifndef _SCRIPT_GUI_H_
#define _SCRIPT_GUI_H_

#define MT_UDIM2 "UDim2"

struct LUDim2 { double v[4]; };         // x scale, x offset, y scale, y offset

static void pushUDim2(lua_State *L, const float v[4]) {
    LUDim2 *u = (LUDim2 *)lua_newuserdata(L, sizeof(LUDim2));
    for (int i = 0; i < 4; i++) u->v[i] = v[i];
    luaL_getmetatable(L, MT_UDIM2);
    lua_setmetatable(L, -2);
}
static int udim2New(lua_State *L) {
    float v[4];
    for (int i = 0; i < 4; i++) v[i] = (float)luaL_optnumber(L, i + 1, 0);
    pushUDim2(L, v);
    return 1;
}
static void pushUDim(lua_State *L, double scale, double offset) {
    lua_createtable(L, 0, 2);
    lua_pushnumber(L, scale); lua_setfield(L, -2, "Scale");
    lua_pushnumber(L, offset); lua_setfield(L, -2, "Offset");
}
static int udim2Index(lua_State *L) {
    LUDim2 *u = (LUDim2 *)luaL_checkudata(L, 1, MT_UDIM2);
    const char *k = luaL_checkstring(L, 2);
    if (!strcmp(k, "X")) pushUDim(L, u->v[0], u->v[1]);
    else if (!strcmp(k, "Y")) pushUDim(L, u->v[2], u->v[3]);
    else return luaL_error(L, "%s is not a valid member of UDim2", k);
    return 1;
}

// The screen scripts are told about (the server can't know each player's)
static float scriptScreenW = 800, scriptScreenH = 480;

// Where an element is on that screen: x, y, width, height
static void guiPlace(GuiNode *g, float out[4]) {
    float in[4] = {0, 0, scriptScreenW, scriptScreenH};
    if (GuiNode *p = dynamic_cast<GuiNode*>(g->parent))
        if (p->kind != GUI_SCREEN) guiPlace(p, in);
    out[0] = in[0] + g->pos[0] * in[2] + g->pos[1];
    out[1] = in[1] + g->pos[2] * in[3] + g->pos[3];
    out[2] = g->size[0] * in[2] + g->size[1];
    out[3] = g->size[2] * in[3] + g->size[3];
}

static void pushColor3(lua_State *L, const float c[3]);

static bool guiGet(lua_State *L, GuiNode *g, const char *k) {
    if (!strcmp(k, "Position")) pushUDim2(L, g->pos);
    else if (!strcmp(k, "Size")) pushUDim2(L, g->size);
    else if (!strcmp(k, "Visible")) lua_pushboolean(L, g->visible);
    else if (!strcmp(k, "Text")) lua_pushlstring(L, g->text.data(), g->text.size());
    else if (!strcmp(k, "Image")) lua_pushstring(L, g->image.c_str());
    else if (!strcmp(k, "BackgroundColor3")) pushColor3(L, g->back);
    else if (!strcmp(k, "TextColor3")) pushColor3(L, g->ink);
    else if (!strcmp(k, "BackgroundTransparency")) lua_pushnumber(L, g->backTransparency);
    else if (!strcmp(k, "TextTransparency")) lua_pushnumber(L, g->textTransparency);
    else if (!strcmp(k, "AbsoluteSize") || !strcmp(k, "AbsolutePosition")) {
        float at[4];
        guiPlace(g, at);
        bool size = k[8] == 'S';
        lua_createtable(L, 0, 4);
        const char *names[2] = {"X", "Y"}, *lower[2] = {"x", "y"};
        for (int i = 0; i < 2; i++) {
            lua_pushnumber(L, at[(size ? 2 : 0) + i]); lua_setfield(L, -2, names[i]);
            lua_pushnumber(L, at[(size ? 2 : 0) + i]); lua_setfield(L, -2, lower[i]);
        }
    } else return false;
    return true;
}

static bool guiSet(lua_State *L, GuiNode *g, const char *k) {
    if (!strcmp(k, "BackgroundColor") || !strcmp(k, "TextColor")) {      // 2007: BrickColors
        int hex = colorGrab(((LBrickColor *)luaL_checkudata(L, 3, MT_BRICKCOLOR))->number, 0);
        float *to = k[0] == 'B' ? g->back : g->ink;
        for (int i = 0; i < 3; i++) to[i] = ((hex >> (16 - 8 * i)) & 255) / 255.0f;
        return true;
    }
    if (!strcmp(k, "Position") || !strcmp(k, "Size")) {
        LUDim2 *u = (LUDim2 *)luaL_checkudata(L, 3, MT_UDIM2);
        float *to = k[0] == 'P' ? g->pos : g->size;
        for (int i = 0; i < 4; i++) to[i] = (float)u->v[i];
    } else if (!strcmp(k, "Visible")) g->visible = lua_toboolean(L, 3) != 0;
    else if (!strcmp(k, "Text")) { size_t n; const char *s = luaL_checklstring(L, 3, &n); g->text.assign(s, n < 1024 ? n : 1024); }
    else if (!strcmp(k, "Image")) g->image = luaL_checkstring(L, 3);
    else if (!strcmp(k, "BackgroundColor3") || !strcmp(k, "TextColor3")) {
        LColor3 *c = (LColor3 *)luaL_checkudata(L, 3, MT_COLOR3);
        float *to = k[0] == 'B' ? g->back : g->ink;
        to[0] = (float)c->r; to[1] = (float)c->g; to[2] = (float)c->b;
    } else if (!strcmp(k, "BackgroundTransparency")) g->backTransparency = (float)luaL_checknumber(L, 3);
    else if (!strcmp(k, "TextTransparency")) g->textTransparency = (float)luaL_checknumber(L, 3);
    else return false;
    return true;
}

static int guiClassKind(const char *c) {
    static const char *const names[] = {"ScreenGui", "Frame", "TextLabel", "TextButton", "ImageLabel", "ImageButton", "TextBox"};
    for (int i = 0; i < 7; i++) if (!strcmp(c, names[i])) return i;
    return -1;
}

#endif // _SCRIPT_GUI_H_
