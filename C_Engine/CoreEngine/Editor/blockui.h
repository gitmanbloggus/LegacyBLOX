/*
    The block script screen: categories and their blocks on the left, the
    script on the right. Drag a block across (or tap it) to add it, drag blocks
    to reorder them, drag one back to the left to throw it away, and tap a white
    value to change it. Included by editor.h.
*/

#ifndef _EDITOR_BLOCKUI_H_
#define _EDITOR_BLOCKUI_H_

#include "blocks.h"

struct BlockRow {
    Block *block;
    int parent;                 // the block it is inside (0: none)
    bool end;                   // the closing bar of a block that holds others
    float x, y, h, w;           // (w: known once drawn)
};
struct BlockChip { int id, value; float x, y, w, h; };

static struct {
    Node *node = nullptr;       // the script
    std::vector<Block> list;
    bool written = false;       // the script holds code that wasn't made from blocks
    bool code = false, replace = false;
    int unfolded = 1 << BG_EVENTS, selected = 0;    // which categories show their blocks
    float palScroll = 0;
    float scroll = 0, codeScroll = 0, listScroll = 0, lastY = 0;
    // Something pressed that may become a drag
    int pressKind = -1, pressId = 0;
    bool dragging = false;
    // A value being changed
    int editId = 0, editValue = 0;
    UiField field;
} blocks;

static void blocksOpen(Node *script) {
    ScriptNode *s = dynamic_cast<ScriptNode*>(script);
    if (!s) return;
    blocks.node = script;
    blocks.written = !s->source.empty() && !blockRead(s->source, blocks.list);
    if (s->source.empty()) blocks.list.clear();
    blocks.code = blocks.written;
    blocks.replace = false;
    blocks.selected = blocks.pressId = blocks.editId = 0;
    blocks.pressKind = -1;
    blocks.dragging = false;
    blocks.scroll = blocks.codeScroll = 0;
}

// The list a block is in, and where in it
static std::vector<Block> *blocksFind(std::vector<Block> &list, int id, size_t *at) {
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i].id == id) { *at = i; return &list; }
        if (std::vector<Block> *in = blocksFind(list[i].body, id, at)) return in;
    }
    return nullptr;
}
static Block *blocksGet(int id) {
    size_t at;
    std::vector<Block> *in = id ? blocksFind(blocks.list, id, &at) : nullptr;
    return in ? &(*in)[at] : nullptr;
}

static void blocksChanged() {
    ScriptNode *s = static_cast<ScriptNode*>(blocks.node);
    s->source = blockSource(blocks.list);
    placeEdited.insert(std::make_pair((const Node*)blocks.node, std::string("Source")));
    editor.dirty = true;
    editor.status.clear();
}

// Put a block inside `parent` (0: the top) before `before` (0: at the end).
// Only events stand at the top; anything else dropped there joins the event
// above, or a new "When the game starts".
static void blocksInsert(Block b, int parent, int before) {
    bool event = blockKinds[b.kind].event;
    if (event) {
        if (parent) { before = 0; parent = 0; }
    } else if (!parent) {
        int home = -1;
        for (size_t i = 0; i < blocks.list.size() && blocks.list[i].id != before; i++) home = (int)i;
        if (home < 0 && blocks.list.empty()) { blocks.list.push_back(blockMake(blockKindNamed("start"))); home = 0; before = 0; }
        if (home < 0) {         // above the first event: to its beginning
            parent = blocks.list[0].id;
            before = blocks.list[0].body.empty() ? 0 : blocks.list[0].body[0].id;
        } else {
            parent = blocks.list[home].id;
            before = 0;
        }
    }
    Block *holder = blocksGet(parent);
    std::vector<Block> &to = holder ? holder->body : blocks.list;
    size_t at = 0;
    while (at < to.size() && to[at].id != before) at++;
    int id = b.id;
    to.insert(to.begin() + at, b);
    blocks.selected = id;
}

static void blocksMove(int id, int parent, int before) {
    Block *moving = blocksGet(id);
    size_t at;
    if (!moving || id == before || id == parent) return;
    if ((parent && blocksFind(moving->body, parent, &at)) || (before && blocksFind(moving->body, before, &at))) return;
    Block copy = *moving;
    std::vector<Block> *from = blocksFind(blocks.list, id, &at);
    from->erase(from->begin() + at);
    blocksInsert(copy, parent, before);
    blocksChanged();
}

static void blocksDelete(int id) {
    size_t at;
    if (std::vector<Block> *in = blocksFind(blocks.list, id, &at)) {
        in->erase(in->begin() + at);
        blocks.selected = 0;
        blocksChanged();
    }
}

// A block tapped in the palette goes after the selected block, or inside it if
// it holds blocks, or at the end of the script.
static void blocksAdd(int kind) {
    Block b = blockMake(kind);
    int parent = 0, before = 0;
    size_t at;
    std::vector<Block> *in = blocks.selected ? blocksFind(blocks.list, blocks.selected, &at) : nullptr;
    if (in && !blockKinds[kind].event) {
        Block &sel = (*in)[at];
        if (blockKinds[sel.kind].holds) parent = sel.id;
        else {
            before = at + 1 < in->size() ? (*in)[at + 1].id : 0;
            for (size_t i = 0; i < blocks.list.size(); i++) {
                std::vector<Block*> look(1, &blocks.list[i]);
                while (!look.empty()) {
                    Block *h = look.back();
                    look.pop_back();
                    if (&h->body == in) parent = h->id;
                    for (size_t k = 0; k < h->body.size(); k++) look.push_back(&h->body[k]);
                }
            }
        }
    }
    blocksInsert(b, parent, before);
    // Keep a new container selected so the next block goes inside it
    blocksChanged();
}

static void blocksRows(std::vector<Block> &list, int parent, float x, float &y, std::vector<BlockRow> &rows) {
    float s = editorScale();
    for (size_t i = 0; i < list.size(); i++) {
        Block &b = list[i];
        if (!parent && i) y += 14 * s;
        BlockRow r = {&b, parent, false, x, y, 44 * s, 0};
        rows.push_back(r);
        y += 47 * s;
        if (blockKinds[b.kind].holds) {
            blocksRows(b.body, b.id, x + 26 * s, y, rows);
            BlockRow e = {&b, parent, true, x, y, 16 * s, 0};
            rows.push_back(e);
            y += 19 * s;
        }
    }
}

static UiColor blockColour(int kind, int alpha = 255) {
    static const unsigned char c[BG_COUNT][3] = {{196, 140, 20}, {200, 100, 30}, {120, 80, 190}, {50, 110, 200}, {40, 150, 90},
                                                 {170, 60, 100}, {30, 140, 150}, {190, 60, 50}};
    const unsigned char *k = c[blockKinds[kind].group];
    return uiRGBA(k[0], k[1], k[2], alpha);
}

static std::string blockShown(const Block &b, int v) {
    const std::string &value = b.values[v];
    if (blockKinds[b.kind].types[v] == BV_OBJECT) {
        if (value == "this") return "this object";
        if (value == "player") return "the player";
        if (value == "hit") return "what was hit";
        return value.substr(value.find_last_of('/') + 1);
    }
    if (blockKinds[b.kind].types[v] == BV_TEXT && value.empty()) return " ";
    return value;
}

// One block's shape, words and values. Returns its width.
static float blockDraw(const Block &b, float x, float y, float most, bool lit, std::vector<BlockChip> *chips) {
    float s = editorScale(), size = 17 * s, h = 44 * s;
    const char *words = blockKinds[b.kind].words;
    // Measure, then shrink the writing if the block would not fit
    float width = 0;
    for (int pass = 0; pass < 2; pass++) {
        width = 20 * s;
        int v = 0;
        for (const char *p = words; *p;) {
            const char *hole = strstr(p, "{}");
            std::string piece = hole ? std::string(p, hole - p) : std::string(p);
            width += fontTextWidth(ui.font, piece.c_str(), size);
            if (!hole) break;
            if (blockKinds[b.kind].types[v] == BV_COLOUR) width += 44 * s;
            else width += fminf(fontTextWidth(ui.font, blockShown(b, v).c_str(), size), 180 * s) + 20 * s;
            v++;
            p = hole + 2;
        }
        if (width <= most || pass) break;
        size *= fmaxf(0.6f, most / width);
    }
    if (lit) uiRect(x - 3 * s, y - 3 * s, width + 6 * s, h + 6 * s, uiRGBA(255, 255, 255));
    uiRect(x, y, width, h, blockColour(b.kind));
    float at = x + 10 * s;
    int v = 0;
    for (const char *p = words; *p;) {
        const char *hole = strstr(p, "{}");
        std::string piece = hole ? std::string(p, hole - p) : std::string(p);
        uiText(at, y + (h - size) * 0.5f, size, piece.c_str(), UI_TEXT);
        at += fontTextWidth(ui.font, piece.c_str(), size);
        if (!hole) break;
        float cw;
        if (blockKinds[b.kind].types[v] == BV_COLOUR) {
            cw = 44 * s;
            unsigned char c[4];
            brickColorRGBA(atoi(b.values[v].c_str()), 0, c);
            uiRect(at + 2 * s, y + 7 * s, cw - 4 * s, h - 14 * s, uiRGBA(255, 255, 255));
            uiRect(at + 5 * s, y + 10 * s, cw - 10 * s, h - 20 * s, uiRGBA(c[0], c[1], c[2]));
        } else {
            std::string shown = blockShown(b, v);
            float tw = fminf(fontTextWidth(ui.font, shown.c_str(), size), 180 * s);
            cw = tw + 20 * s;
            uiRect(at + 2 * s, y + 7 * s, cw - 4 * s, h - 14 * s, uiRGBA(245, 248, 255));
            uiTextFit(at + cw * 0.5f, y + (h - size) * 0.5f, size, shown.c_str(), tw + 2 * s, uiRGBA(20, 25, 35), UI_CENTER);
        }
        if (chips) { BlockChip c = {b.id, v, at, y, cw, h}; chips->push_back(c); }
        at += cw;
        v++;
        p = hole + 2;
    }
    return width;
}

// ---- changing a value -------------------------------------------------------------

struct BlockTarget { std::string path, shown; int depth; };

// What a block can act on: parts and models, values, or screen buttons
static void blocksTargets(Node *n, const std::string &path, int depth, int want, std::vector<BlockTarget> &out) {
    for (size_t i = 0; i < n->children.size() && out.size() < 600; i++) {
        Node *c = n->children[i];
        if (!c->name[0] || strchr(c->name, '/')) continue;
        std::string at = path + "/" + c->name;
        GuiNode *g = dynamic_cast<GuiNode*>(c);
        bool fits = want == 1 ? dynamic_cast<ValueNode*>(c) != nullptr :
                    want == 2 ? g && (g->kind == GUI_BUTTON || g->kind == GUI_IMAGEBUTTON) :
                    dynamic_cast<Part*>(c) || !strcmp(c->type, "Model");
        size_t before = out.size();
        BlockTarget t = {at, c->name, depth};
        out.push_back(t);
        blocksTargets(c, at, depth + 1, want, out);
        // Kept for what is inside it, or for itself
        if (!fits && out.size() == before + 1) out.pop_back();
        else if (!fits) out[before].path.clear();
    }
}

static void blocksEditValue() {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height;
    Block *b = blocksGet(blocks.editId);
    if (!b) { blocks.editId = 0; return; }
    int v = blocks.editValue, type = blockKinds[b->kind].types[v];
    uiRect(0, 0, w, h, uiRGBA(0, 0, 0, 170));
    float pw = 520 * s, x = (w - pw) * 0.5f, y = 40 * s;
    bool back = ui.keyPressed[UIKEY_BACK] && uiTyping == nullptr;
    if (type == BV_NUMBER || type == BV_TEXT) {
        uiRect(x, y, pw, 190 * s, uiRGBA(20, 28, 44, 255));
        uiText(x + 14 * s, y + 12 * s, 22 * s, type == BV_NUMBER ? "Number" : "Text", UI_TEXT);
        // A number is typed afresh, showing the old one until then; text is edited
        uiField(x + 14 * s, y + 52 * s, pw - 28 * s, 54 * s, blocks.field, type == BV_NUMBER ? b->values[v].c_str() : "text");
        bool ok = uiButton(x + 14 * s, y + 122 * s, pw * 0.5f - 20 * s, 52 * s, "OK", false, true) || blocks.field.entered;
        bool cancel = uiButton(x + pw * 0.5f + 6 * s, y + 122 * s, pw * 0.5f - 20 * s, 52 * s, "Cancel", false, true) || back;
        blocks.field.entered = false;
        if (ok && !(type == BV_NUMBER && blocks.field.text.empty())) {
            b->values[v] = type == BV_NUMBER ? blockNumber(blocks.field.text) : blocks.field.text;
            blocksChanged();
        }
        if (ok || cancel) { appStopTyping(); blocks.editId = 0; }
        return;
    }
    if (type == BV_COLOUR) {
        uiRect(x, y, pw, 330 * s, uiRGBA(20, 28, 44, 255));
        uiText(x + 14 * s, y + 12 * s, 22 * s, "Colour", UI_TEXT);
        for (int i = 0; i < 32; i++) {
            float cx = x + 12 * s + (i % 8) * 62 * s, cy = y + 48 * s + (i / 8) * 56 * s;
            unsigned char c[4];
            brickColorRGBA(avatarPalette[i], 0, c);
            if (uiButton(cx, cy, 58 * s, 52 * s, "", atoi(b->values[v].c_str()) == avatarPalette[i], true)) {
                char number[16];
                snprintf(number, sizeof(number), "%d", avatarPalette[i]);
                b->values[v] = number;
                blocksChanged();
                blocks.editId = 0;
            }
            uiRect(cx + 5 * s, cy + 5 * s, 48 * s, 42 * s, uiRGBA(c[0], c[1], c[2]));
        }
        if (uiButton(x + pw - 124 * s, y + 280 * s, 110 * s, 42 * s, "Cancel", false, true) || back) blocks.editId = 0;
        return;
    }
    // An object: the script's own parent, or anything found by its name
    const char *id = blockKinds[b->kind].id;
    int want = strstr(id, "value") ? 1 : !strcmp(id, "clicked") ? 2 : 0;
    std::vector<BlockTarget> targets;
    static const char *const places[2] = {"Workspace", "StarterGui"};
    for (int i = 0; i < 2; i++) {
        Node *n = findChildOfType(editor.dataModel, places[i]);
        if (!n || (want == 2) != (i == 1)) continue;
        blocksTargets(n, places[i], 0, want, targets);
    }
    Node *parent = blocks.node->parent;
    uiRect(x, y, pw, h - y - 20 * s, uiRGBA(20, 28, 44, 255));
    uiText(x + 14 * s, y + 12 * s, 22 * s, "Which object?", UI_TEXT);
    std::string self = std::string("This object: ") + (parent ? parent->name : "(none)") + " (what the script is in)";
    if (uiButton(x + 14 * s, y + 48 * s, pw - 28 * s, 46 * s, self.c_str(), b->values[v] == "this", true)) {
        b->values[v] = "this";
        blocksChanged();
        blocks.editId = 0;
    }
    float top = y + 104 * s;
    if (!want) {
        static const char *const others[2] = {"player", "hit"};
        static const char *const called[2] = {"The player", "What a ray hit"};
        for (int i = 0; i < 2; i++)
            if (uiButton(x + 14 * s + i * (pw - 22 * s) * 0.5f, top, (pw - 34 * s) * 0.5f, 42 * s, called[i], b->values[v] == others[i], true)) {
                b->values[v] = others[i];
                blocksChanged();
                blocks.editId = 0;
            }
        top += 50 * s;
    }
    float lh = h - top - 82 * s, row = 36 * s;
    browseScroll(x + 14 * s, top, pw - 28 * s, lh, targets.size() * row, blocks.listScroll);
    for (size_t i = (size_t)(blocks.listScroll / row); i < targets.size() && blocks.editId; i++) {
        float ry = top + i * row - blocks.listScroll;
        if (ry < top - 1) continue;
        if (ry + row > top + lh + 1) break;
        const BlockTarget &t = targets[i];
        float tx = x + (20 + t.depth * 18) * s, tw = x + pw - 40 * s - tx;
        bool can = !t.path.empty(), here = can && uiInside(tx, ry, tw, row, ui.pressX, ui.pressY);
        if (can && b->values[v] == t.path) uiRect(tx, ry, tw, row, uiRGBA(40, 110, 200, 200));
        uiTextFit(tx + 6 * s, ry + 8 * s, 18 * s, t.shown.c_str(), tw - 12 * s, can ? UI_TEXT : UI_TEXT_DIM);
        if (here && ui.releasedThisFrame && !ui.dragged) {
            b->values[v] = t.path;
            blocksChanged();
            blocks.editId = 0;
        }
    }
    if (uiButton(x + pw - 124 * s, h - 72 * s, 110 * s, 42 * s, "Cancel", false, true) || back) blocks.editId = 0;
}

// ---- the screen -------------------------------------------------------------------

// False once the screen should close.
static bool blocksScreen() {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height, bar = 52 * s;
    ScriptNode *script = static_cast<ScriptNode*>(blocks.node);
    bool modal = blocks.editId || blocks.replace, open = true;
    bool pressed = ui.pressedThisFrame && !modal, released = ui.releasedThisFrame && !modal;
    uiRect(0, 0, w, h, uiRGBA(22, 26, 36, 255));

    float cx = 340 * s, cw = w - cx;       // the tree of blocks on the left, the script right of it
    if (!blocks.code) {
        // ---- the script ----
        std::vector<BlockRow> rows;
        float y = bar + 14 * s - blocks.scroll, start = y;
        blocksRows(blocks.list, 0, cx + 16 * s, y, rows);
        float content = y - start + 140 * s;
        // Where a drag would put things
        int dropParent = 0, dropBefore = 0;
        float dropY = rows.empty() ? bar + 12 * s : rows.back().y + rows.back().h + 2 * s, dropX = cx + 16 * s;
        bool eventDrag = blocks.dragging && ((blocks.pressKind >= 0 && blockKinds[blocks.pressKind].event) ||
                         (blocksGet(blocks.pressId) && blockKinds[blocksGet(blocks.pressId)->kind].event));
        for (size_t i = 0; i < rows.size(); i++) {
            const BlockRow &r = rows[i];
            if (eventDrag && (r.parent || r.end)) continue;
            if (ui.py < r.y + r.h * 0.5f) {
                dropParent = r.end ? r.block->id : r.parent;
                dropBefore = r.end ? 0 : r.block->id;
                dropY = r.y - 3 * s;
                dropX = r.x + (r.end ? 26 * s : 0);
                break;
            }
        }
        std::vector<BlockChip> chips;
        for (size_t i = 0; i < rows.size(); i++) {
            BlockRow &r = rows[i];
            if (blockKinds[r.block->kind].holds && !r.end) {
                // The bar down the side of what it holds
                for (size_t k = i + 1; k < rows.size(); k++)
                    if (rows[k].end && rows[k].block == r.block) {
                        uiRect(r.x, r.y + r.h, 14 * s, rows[k].y - r.y - r.h, blockColour(r.block->kind));
                        break;
                    }
            }
            if (r.y + r.h < bar || r.y > h) continue;
            if (r.end) uiRect(r.x, r.y, 110 * s, r.h, blockColour(r.block->kind));
            else r.w = blockDraw(*r.block, r.x, r.y, cx + cw - r.x - 26 * s, blocks.selected == r.block->id, &chips);
        }
        if (rows.empty())
            uiTextFit(cx + cw * 0.5f, h * 0.45f, 22 * s, "Drag a block here, starting with an event", cw - 40 * s, UI_TEXT_DIM, UI_CENTER);

        // ---- the blocks, as a tree: tap a category to fold or unfold it ----
        uiRect(0, bar, cx, h - bar, uiRGBA(14, 18, 28, 255));
        int overBlock = -1;
        float py = bar + 6 * s - blocks.palScroll, top = py;
        for (int g = 0; g < BG_COUNT; g++) {
            bool open_ = (blocks.unfolded >> g) & 1;
            if (py + 40 * s > bar && py < h) {
                bool over = !modal && ui.pressY >= bar && uiInside(6 * s, py, cx - 30 * s, 40 * s, ui.pressX, ui.pressY);
                uiRect(6 * s, py, cx - 30 * s, 40 * s, over && ui.pointerDown ? UI_BUTTON_HOT : uiRGBA(45, 56, 78));
                for (int k = 0; k < BLOCK_KINDS; k++)
                    if (blockKinds[k].group == g) { uiRect(6 * s, py, 8 * s, 40 * s, blockColour(k)); break; }
                float ax = 28 * s, ay = py + 20 * s, a = 6 * s;
                uiRect(ax - a, ay - 1.5f * s, a * 2, 3 * s, UI_TEXT);              // - when open
                if (!open_) uiRect(ax - 1.5f * s, ay - a, 3 * s, a * 2, UI_TEXT);   // + when folded
                uiText(48 * s, py + 10 * s, 20 * s, blockGroupNames[g], UI_TEXT);
                if (over && released && !ui.dragged) blocks.unfolded ^= 1 << g;
            }
            py += 46 * s;
            if (!open_) continue;
            for (int k = 0; k < BLOCK_KINDS; k++) {
                if (blockKinds[k].group != g) continue;
                if (py + 44 * s > bar && py < h) {
                    blockDraw(blockMake(k), 24 * s, py, cx - 52 * s, false, nullptr);
                    if (pressed && ui.pressY >= bar && uiInside(24 * s, py - 3 * s, cx - 48 * s, 50 * s, ui.pressX, ui.pressY))
                        overBlock = k;
                }
                py += 50 * s;
            }
        }
        float tree = py - top + 60 * s;

        // ---- fingers ----
        if (pressed) {
            blocks.pressKind = overBlock;
            blocks.pressId = 0;
            blocks.dragging = false;
            if (ui.pressX >= cx && ui.pressY >= bar)
                for (size_t i = 0; i < rows.size(); i++)
                    if (!rows[i].end && uiInside(rows[i].x, rows[i].y, rows[i].w, rows[i].h, ui.pressX, ui.pressY))
                        blocks.pressId = rows[i].block->id;
        }
        if (!modal && ui.pointerDown && ui.dragged && !blocks.dragging && (blocks.pressKind >= 0 || blocks.pressId)) {
            // Up or down in the tree scrolls it; sideways takes the block
            if (blocks.pressKind >= 0 && fabsf(ui.py - ui.pressY) > 1.5f * fabsf(ui.px - ui.pressX)) blocks.pressKind = -1;
            else blocks.dragging = true;
        }
        // Dragging empty space scrolls; so does holding a block near an edge
        if (!blocks.dragging) {
            if (!modal) {
                browseScroll(cx, bar, cw, h - bar, content, blocks.scroll);
                if (blocks.pressKind < 0 || ui.dragged) browseScroll(0, bar, cx, h - bar, tree, blocks.palScroll);
            }
        } else {
            if (ui.px >= cx && ui.py > h - 50 * s) blocks.scroll += 9 * s;
            if (ui.px >= cx && ui.py < bar + 40 * s) blocks.scroll -= 9 * s;
            blocks.scroll = fmaxf(0, fminf(blocks.scroll, fmaxf(0, content - (h - bar))));
            Block ghost = blocks.pressKind >= 0 ? blockMake(blocks.pressKind) : *blocksGet(blocks.pressId);
            if (ui.px >= cx) uiRect(dropX, dropY - 2 * s, 240 * s, 5 * s, uiRGBA(255, 255, 255));
            else if (blocks.pressId) {
                uiRect(0, bar, cx, h - bar, uiRGBA(150, 30, 30, 170));
                uiText(cx * 0.5f, h - 50 * s, 24 * s, "Drop here to delete", UI_TEXT, UI_CENTER);
            }
            blockDraw(ghost, ui.px - 30 * s, ui.py - 22 * s, 400 * s, false, nullptr);
        }
        if (released) {
            if (blocks.dragging) {
                bool onScript = ui.px >= cx && ui.py >= bar;
                if (blocks.pressKind >= 0 && onScript) {
                    blocksInsert(blockMake(blocks.pressKind), dropParent, dropBefore);
                    blocksChanged();
                } else if (blocks.pressId && onScript) blocksMove(blocks.pressId, dropParent, dropBefore);
                else if (blocks.pressId && ui.px < cx) blocksDelete(blocks.pressId);
            } else if (!ui.dragged && blocks.pressKind >= 0) {
                blocksAdd(blocks.pressKind);
            } else if (!ui.dragged && ui.pressX >= cx && ui.pressY >= bar) {
                bool onChip = false;
                for (size_t i = 0; i < chips.size() && !onChip; i++) {
                    const BlockChip &c = chips[i];
                    if (!uiInside(c.x, c.y, c.w, c.h, ui.pressX, ui.pressY)) continue;
                    onChip = true;
                    Block *b = blocksGet(c.id);
                    blocks.selected = c.id;
                    if (blockKinds[b->kind].types[c.value] == BV_CHOICE) {
                        // Tapping steps through the choices
                        std::vector<std::string> all = blockChoices(b->kind, c.value);
                        size_t now = std::find(all.begin(), all.end(), b->values[c.value]) - all.begin();
                        b->values[c.value] = all[(now + 1) % all.size()];
                        blocksChanged();
                    } else {
                        blocks.editId = c.id;
                        blocks.editValue = c.value;
                        blocks.listScroll = 0;
                        if (blockKinds[b->kind].types[c.value] == BV_NUMBER || blockKinds[b->kind].types[c.value] == BV_TEXT) {
                            blocks.field.text = blockKinds[b->kind].types[c.value] == BV_TEXT ? b->values[c.value] : std::string();
                            blocks.field.most = 80;
                            appType(&blocks.field);
                        }
                    }
                }
                if (!onChip) blocks.selected = blocks.pressId;
            }
            blocks.pressKind = -1;
            blocks.pressId = 0;
            blocks.dragging = false;
        }
    } else {
        // ---- the code ----
        const std::string &source = script->source;
        // The blocks' own record at the top isn't code to read
        size_t from = 0;
        if (blockIsBlocks(source)) {
            size_t end = source.find("\n]==]\n");
            if (end != std::string::npos) from = end + 6;
        }
        std::vector<std::string> lines;
        for (size_t a = from; a < source.size() && lines.size() < 5000;) {
            size_t end = source.find('\n', a);
            if (end == std::string::npos) end = source.size();
            std::string line = source.substr(a, end - a);
            for (size_t t; (t = line.find('\t')) != std::string::npos;) line.replace(t, 1, "    ");
            if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
            lines.push_back(line);
            a = end + 1;
        }
        float row = 22 * s;
        if (!modal) browseScroll(0, bar, w, h - bar, lines.size() * row + 20 * s, blocks.codeScroll);
        for (size_t i = (size_t)(blocks.codeScroll / row); i < lines.size(); i++) {
            float ly = bar + 8 * s + i * row - blocks.codeScroll;
            if (ly > h) break;
            size_t indent = lines[i].find_first_not_of(' ');
            if (indent == std::string::npos) continue;
            uiTextFit(16 * s + indent * 9 * s, ly, 17 * s, lines[i].c_str() + indent, w - 60 * s - indent * 9 * s, UI_TEXT);
        }
        if (lines.empty()) uiText(w * 0.5f, h * 0.45f, 22 * s, "This script is empty", UI_TEXT_DIM, UI_CENTER);
    }

    // ---- the toolbar ----
    uiRect(0, 0, w, bar, uiRGBA(16, 24, 40, 255));
    if (uiButton(6 * s, 6 * s, 80 * s, 40 * s, "Back", false, true) && !modal) open = false;
    uiTextFit(96 * s, 16 * s, 20 * s, script->name, 200 * s, UI_TEXT);
    float rx = w - 6 * s;
    auto tool = [&](float width, const char *label, bool on) {
        rx -= width * s;
        bool tapped = uiButton(rx, 6 * s, width * s, 40 * s, label, on, true) && !modal;
        rx -= 6 * s;
        return tapped;
    };
    if (blocks.written) {
        if (tool(220, "Replace with blocks", false)) blocks.replace = true;
        uiTextFit(rx, 16 * s, 17 * s, "Written by hand: view only", rx - 310 * s, UI_TEXT_DIM, UI_RIGHT);
    } else {
        if (tool(90, blocks.code ? "Blocks" : "Code", blocks.code)) { blocks.code = !blocks.code; blocks.codeScroll = 0; }
        if (!blocks.code && blocks.selected) {
            if (tool(90, "Delete", false)) blocksDelete(blocks.selected);
            if (tool(90, "Copy", false)) {
                size_t at;
                if (std::vector<Block> *in = blocksFind(blocks.list, blocks.selected, &at)) {
                    Block copy = blockCopy((*in)[at]);
                    in->insert(in->begin() + at + 1, copy);
                    blocks.selected = copy.id;
                    blocksChanged();
                }
            }
        }
    }

    // (a dialog waits a frame, so the tap that opened it doesn't also press it)
    if (blocks.replace && modal) {
        uiRect(0, 0, w, h, uiRGBA(0, 0, 0, 180));
        uiTextFit(w * 0.5f, h * 0.34f, 26 * s, "Throw away this script's code and start with blocks?", w - 40 * s, UI_TEXT, UI_CENTER);
        if (uiButton(w * 0.5f - 200 * s, h * 0.5f, 190 * s, 54 * s, "Replace", false, true)) {
            blocks.list.clear();
            blocks.written = blocks.code = blocks.replace = false;
            blocksChanged();
        }
        if (uiButton(w * 0.5f + 10 * s, h * 0.5f, 190 * s, 54 * s, "Cancel", false, true) || ui.keyPressed[UIKEY_BACK]) blocks.replace = false;
    } else if (blocks.editId && modal) {
        blocksEditValue();
    } else if (!modal && ui.keyPressed[UIKEY_BACK] && uiTyping == nullptr) {
        open = false;
    }
    return open;
}

#endif // _EDITOR_BLOCKUI_H_
