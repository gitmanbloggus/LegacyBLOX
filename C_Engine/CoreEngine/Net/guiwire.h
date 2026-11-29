/*
    A player's GUI (the ScreenGuis in their PlayerGui) as a flat list, parents
    before children: what the game draws, and what the server sends it.
    Positions stay as scale and offset, so each screen lays them out itself.
*/

#ifndef _NET_GUIWIRE_H_
#define _NET_GUIWIRE_H_

#include "protocol.h"

#define GUI_MAX_ELEMENTS 128
#define GUI_MAX_TEXT     80

struct GuiElem {
    int parent = -1;            // index in the list; -1: the screen
    int kind = GUI_FRAME;
    float pos[4] = {0, 0, 0, 0}, size[4] = {0, 0, 0, 0};    // x scale, x offset, y scale, y offset
    unsigned char back[4] = {0, 0, 0, 0}, ink[4] = {0, 0, 0, 255};
    int fontSize = 12, align = GUI_CENTRE;
    std::string text;
    Node *node = nullptr;       // not sent
};

static unsigned char guiByte(float v) { return (unsigned char)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255 + 0.5f); }

static void guiGather(Node *n, int parent, std::vector<GuiElem> &out) {
    GuiNode *g = dynamic_cast<GuiNode*>(n);
    if (!g || !g->visible || (int)out.size() >= GUI_MAX_ELEMENTS) return;
    if (g->kind != GUI_SCREEN) {
        GuiElem e;
        e.parent = parent;
        e.kind = g->kind;
        memcpy(e.pos, g->pos, sizeof(e.pos));
        memcpy(e.size, g->size, sizeof(e.size));
        for (int i = 0; i < 3; i++) { e.back[i] = guiByte(g->back[i]); e.ink[i] = guiByte(g->ink[i]); }
        e.back[3] = guiByte(1 - g->backTransparency);
        e.ink[3] = guiByte(1 - g->textTransparency);
        e.fontSize = g->fontSize;
        e.align = g->align;
        if (g->kind == GUI_LABEL || g->kind == GUI_BUTTON || g->kind == GUI_TEXTBOX) e.text = g->text.substr(0, GUI_MAX_TEXT);
        e.node = g;
        parent = (int)out.size();
        out.push_back(e);
    }
    for (size_t i = 0; i < g->children.size(); i++) guiGather(g->children[i], parent, out);
}

static GuiElem guiBox(int parent, float x, float y, float w, float h, const std::string &text, int align) {
    GuiElem e;
    e.parent = parent;
    e.kind = text.empty() ? GUI_FRAME : GUI_LABEL;
    e.pos[1] = x; e.pos[3] = y; e.size[1] = w; e.size[3] = h;
    e.ink[0] = e.ink[1] = e.ink[2] = 255;
    e.text = text.substr(0, GUI_MAX_TEXT);
    e.align = align;
    return e;
}

// The leaderboard (2008+): players' "leaderstats" values, top right.
static void guiLeaderboard(Node *players, std::vector<GuiElem> &out) {
    std::vector<Node*> with, columns;
    for (size_t i = 0; players && i < players->children.size() && with.size() < 8; i++) {
        Node *p = players->children[i];
        for (size_t k = 0; k < p->children.size(); k++) {
            if (strcmp(p->children[k]->name, "leaderstats")) continue;
            Node *stats = p->children[k];
            with.push_back(p);
            for (size_t v = 0; v < stats->children.size() && columns.size() < 3; v++) {
                bool had = false;
                for (size_t c = 0; c < columns.size(); c++) had |= !strcmp(columns[c]->name, stats->children[v]->name);
                if (!had && dynamic_cast<ValueNode*>(stats->children[v])) columns.push_back(stats->children[v]);
            }
            break;
        }
    }
    if (with.empty() || columns.empty() || out.size() + (with.size() + 1) * (columns.size() + 1) + 1 > GUI_MAX_ELEMENTS) return;
    float nameW = 120, colW = 66, row = 20, width = nameW + colW * columns.size() + 8, height = row * (with.size() + 1) + 6;
    int board = (int)out.size();
    GuiElem back = guiBox(-1, -width - 6, 34, width, height, "", GUI_LEFT);     // under a Hint bar
    back.kind = GUI_BOARD;
    back.pos[0] = 1;
    back.back[3] = 130;
    out.push_back(back);
    for (size_t c = 0; c < columns.size(); c++)
        out.push_back(guiBox(board, nameW + colW * c, 3, colW, row, columns[c]->name, GUI_RIGHT));
    for (size_t i = 0; i < with.size(); i++) {
        float y = 3 + row * (i + 1);
        out.push_back(guiBox(board, 6, y, nameW - 6, row, with[i]->name, GUI_LEFT));
        Node *stats = nullptr;
        for (size_t k = 0; k < with[i]->children.size() && !stats; k++)
            if (!strcmp(with[i]->children[k]->name, "leaderstats")) stats = with[i]->children[k];
        for (size_t c = 0; stats && c < columns.size(); c++)
            for (size_t v = 0; v < stats->children.size(); v++) {
                ValueNode *value = dynamic_cast<ValueNode*>(stats->children[v]);
                if (!value || strcmp(value->name, columns[c]->name)) continue;
                char text[32];
                snprintf(text, sizeof(text), "%.10g", value->number);
                out.push_back(guiBox(board, nameW + colW * c, y, colW, row, value->kind == VALUE_STRING ? value->str : text,
                                     GUI_RIGHT));
                break;
            }
    }
}

// The game's toolbar of a player's tools (Game/tools.h)
static void (*guiAddTools)(Node *player, std::vector<GuiElem> &out) = nullptr;

static void guiFlatten(Node *playerGui, std::vector<GuiElem> &out) {
    out.clear();
    for (size_t i = 0; playerGui && i < playerGui->children.size(); i++) guiGather(playerGui->children[i], -1, out);
    // PlayerGui is in a Player, which is in Players
    if (playerGui && playerGui->parent && playerGui->parent->parent) {
        guiLeaderboard(playerGui->parent->parent, out);
        if (guiAddTools) guiAddTools(playerGui->parent, out);
    }
}

static void guiWrite(NetWriter &w, const std::vector<GuiElem> &list) {
    w.u8((unsigned)list.size());
    for (size_t i = 0; i < list.size(); i++) {
        const GuiElem &e = list[i];
        w.u8(e.parent < 0 ? 255 : (unsigned)e.parent);
        w.u8(e.kind);
        for (int k = 0; k < 4; k++) w.f32(e.pos[k]);
        for (int k = 0; k < 4; k++) w.f32(e.size[k]);
        w.bytes(e.back, 4);
        w.bytes(e.ink, 4);
        w.u8(e.fontSize);
        w.u8(e.align);
        w.str(e.text);
    }
}

static bool guiRead(NetReader &r, std::vector<GuiElem> &list) {
    list.clear();
    int count = r.u8();
    if (count > GUI_MAX_ELEMENTS) return false;
    for (int i = 0; i < count && r.ok; i++) {
        GuiElem e;
        int parent = r.u8();
        e.parent = parent < i ? parent : -1;
        e.kind = r.u8();
        for (int k = 0; k < 4; k++) e.pos[k] = r.f32();
        for (int k = 0; k < 4; k++) e.size[k] = r.f32();
        for (int k = 0; k < 4; k++) e.back[k] = (unsigned char)r.u8();
        for (int k = 0; k < 4; k++) e.ink[k] = (unsigned char)r.u8();
        e.fontSize = r.u8();
        e.align = r.u8();
        e.text = r.str();
        for (int k = 0; k < 4; k++)
            if (!(fabsf(e.pos[k]) <= 100000.0f) || !(fabsf(e.size[k]) <= 100000.0f)) return false;
        list.push_back(e);
    }
    return r.ok;
}

#endif // _NET_GUIWIRE_H_
