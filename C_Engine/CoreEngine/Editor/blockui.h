/*
    The block script screen: categories and their blocks on the left, the
    script on the right. Drag a block across (or tap it) to add it, drag blocks
    to reorder them, drag one back to the left to throw it away, and tap a white
    value to change it. Blocks that give a value are dragged onto a white box,
    or picked from the list that tapping the box shows. Included by editor.h.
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
// A white box: which block's, which value, and the statement it is part of
struct BlockChip { int id, value, owner; float x, y, w, h; };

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
    const char *hint = nullptr;     // shown along the bottom until the next touch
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
    blocks.hint = nullptr;
}

// The list a block is in, and where in it
static std::vector<Block> *blocksFind(std::vector<Block> &list, int id, size_t *at) {
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i].id == id) { *at = i; return &list; }
        if (std::vector<Block> *in = blocksFind(list[i].body, id, at)) return in;
    }
    return nullptr;
}
// Any block, in the script or in another's box
static Block *blocksLook(std::vector<Block> &list, int id) {
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i].id == id) return &list[i];
        if (Block *b = blocksLook(list[i].body, id)) return b;
        for (int v = 0; v < BLOCK_VALUES; v++)
            if (Block *b = blocksLook(list[i].inner[v], id)) return b;
    }
    return nullptr;
}
static Block *blocksGet(int id) { return id ? blocksLook(blocks.list, id) : nullptr; }

// The block a statement is inside (0: none)
static int blocksHolder(const std::vector<Block> &list, int id, int holder) {
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i].id == id) return holder;
        int found = blocksHolder(list[i].body, id, list[i].id);
        if (found >= 0) return found;
    }
    return -1;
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
    if (blockKinds[kind].reports) { blocks.hint = "Drag it onto a white box"; return; }
    Block b = blockMake(kind);
    int parent = 0, before = 0;
    std::string id = blockKinds[kind].id;
    // "Otherwise" goes after the "If" that is selected, or that the selection is in
    if (id == "else" || id == "elseif") {
        for (int at = blocks.selected; at > 0; at = blocksHolder(blocks.list, at, 0)) {
            Block *sel = blocksGet(at);
            std::string what = sel ? blockKinds[sel->kind].id : "";
            if (!blockIsIf(what) && what != "elseif") continue;
            size_t where;
            std::vector<Block> *in = blocksFind(blocks.list, at, &where);
            parent = blocksHolder(blocks.list, at, 0);
            before = in && where + 1 < in->size() ? (*in)[where + 1].id : 0;
            blocksInsert(b, parent, before);
            blocksChanged();
            return;
        }
    }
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
                                                 {170, 60, 100}, {30, 140, 150}, {190, 60, 50}, {215, 115, 0},
                                                 {80, 90, 175}, {95, 135, 40}, {120, 105, 90}, {205, 70, 140},
                                                 {85, 100, 115}};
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
    if (blockKinds[b.kind].types[v] == BV_BOOL) return "?";
    if (value.empty()) return " ";
    return value;
}

// The width a block takes with letters of this size
static float blockMeasure(const Block &b, float size) {
    float k = size / 17.0f;
    const char *words = blockKinds[b.kind].words;
    float width = 20 * k;
    int v = 0;
    for (const char *p = words; *p;) {
        const char *hole = strstr(p, "{}");
        std::string piece = hole ? std::string(p, hole - p) : std::string(p);
        width += fontTextWidth(ui.font, piece.c_str(), size);
        if (!hole) break;
        if (!b.inner[v].empty()) width += blockMeasure(b.inner[v][0], size) + 4 * k;
        else if (blockKinds[b.kind].types[v] == BV_COLOUR) width += 44 * k;
        else width += fminf(fontTextWidth(ui.font, blockShown(b, v).c_str(), size), 180 * k) + 20 * k;
        v++;
        p = hole + 2;
    }
    return width;
}

static void blockPaint(const Block &b, float x, float y, float h, float size, int owner, std::vector<BlockChip> *chips) {
    float s = editorScale(), k = size / 17.0f;
    uiRect(x, y, blockMeasure(b, size), h, blockColour(b.kind));
    float at = x + 10 * k;
    int v = 0;
    for (const char *p = blockKinds[b.kind].words; *p;) {
        const char *hole = strstr(p, "{}");
        std::string piece = hole ? std::string(p, hole - p) : std::string(p);
        uiText(at, y + (h - size) * 0.5f, size, piece.c_str(), UI_TEXT);
        at += fontTextWidth(ui.font, piece.c_str(), size);
        if (!hole) break;
        float cw, inset = fminf(3 * s, h * 0.1f);
        if (!b.inner[v].empty()) {
            cw = blockMeasure(b.inner[v][0], size) + 4 * k;
            // (the box before what is in it: a tap takes the innermost)
            if (chips) { BlockChip c = {b.id, v, owner, at, y, cw, h}; chips->push_back(c); }
            uiRect(at + 2 * k - 1.5f * s, y + inset - 1.5f * s, cw - 4 * k + 3 * s, h - 2 * inset + 3 * s, uiRGBA(255, 255, 255, 200));
            blockPaint(b.inner[v][0], at + 2 * k, y + inset, h - 2 * inset, size, owner, chips);
        } else {
            float pad = fminf(7 * s, h * 0.16f);
            if (blockKinds[b.kind].types[v] == BV_COLOUR) {
                cw = 44 * k;
                unsigned char c[4];
                brickColorRGBA(atoi(b.values[v].c_str()), 0, c);
                uiRect(at + 2 * k, y + pad, cw - 4 * k, h - 2 * pad, uiRGBA(255, 255, 255));
                uiRect(at + 5 * k, y + pad + 3 * k, cw - 10 * k, h - 2 * pad - 6 * k, uiRGBA(c[0], c[1], c[2]));
            } else {
                std::string shown = blockShown(b, v);
                float tw = fminf(fontTextWidth(ui.font, shown.c_str(), size), 180 * k);
                cw = tw + 20 * k;
                bool condition = blockKinds[b.kind].types[v] == BV_BOOL;
                uiRect(at + 2 * k, y + pad, cw - 4 * k, h - 2 * pad, condition ? uiRGBA(30, 35, 60) : uiRGBA(245, 248, 255));
                uiTextFit(at + cw * 0.5f, y + (h - size) * 0.5f, size, shown.c_str(), tw + 2 * k,
                          condition ? UI_TEXT : uiRGBA(20, 25, 35), UI_CENTER);
            }
            if (chips) { BlockChip c = {b.id, v, owner, at, y, cw, h}; chips->push_back(c); }
        }
        at += cw;
        v++;
        p = hole + 2;
    }
}

// One block's shape, words and values. Returns its width.
static float blockDraw(const Block &b, float x, float y, float most, bool lit, std::vector<BlockChip> *chips) {
    float s = editorScale(), size = 17 * s, h = 44 * s;
    // Shrink the writing if the block would not fit
    float width = blockMeasure(b, size);
    if (width > most) {
        size *= fmaxf(0.5f, most / width);
        width = blockMeasure(b, size);
    }
    if (lit) uiRect(x - 3 * s, y - 3 * s, width + 6 * s, h + 6 * s, uiRGBA(255, 255, 255));
    blockPaint(b, x, y, h, size, b.id, chips);
    return width;
}

// The last box drawn there that the block would go in (-1: none)
static int blockChipAt(const std::vector<BlockChip> &chips, float px, float py, int reporter) {
    for (int i = (int)chips.size() - 1; i >= 0; i--) {
        const BlockChip &c = chips[i];
        if (!uiInside(c.x, c.y, c.w, c.h, px, py)) continue;
        if (reporter < 0) return i;
        Block *b = blocksGet(c.id);
        if (b && blockFits(b->kind, c.value, reporter)) return i;
    }
    return -1;
}

static void blocksPut(int id, int value, int reporter) {
    Block *b = blocksGet(id);
    if (!b || !blockFits(b->kind, value, reporter)) return;
    b->inner[value].assign(1, blockMake(reporter));
    b->values[value].clear();
    blocksChanged();
}

// The variables the script mentions
static void blocksNames(const std::vector<Block> &list, std::vector<std::string> &out) {
    for (size_t i = 0; i < list.size(); i++) {
        const Block &b = list[i];
        for (int v = 0; v < blockValueCount(b.kind); v++) {
            if (blockKinds[b.kind].types[v] == BV_NAME && !b.values[v].empty() &&
                std::find(out.begin(), out.end(), b.values[v]) == out.end()) out.push_back(b.values[v]);
            blocksNames(b.inner[v], out);
        }
        blocksNames(b.body, out);
    }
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
                    want == 3 ? dynamic_cast<ScriptNode*>(c) != nullptr :
                    dynamic_cast<Part*>(c) || !strcmp(c->type, "Model") || gameIsTool(c);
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
    // The blocks that could go in this box
    std::vector<int> fit;
    for (int k = 0; k < BLOCK_KINDS; k++) if (blockFits(b->kind, v, k)) fit.push_back(k);
    // (where text or a number goes, conditions are the unlikely choice: last)
    if (type == BV_ANY) std::stable_partition(fit.begin(), fit.end(), [](int k) { return blockKinds[k].reports != BR_BOOL; });
    // A list of them to tap; true once one was put in
    auto reporters = [&](float lx, float top, float lw, float lh) {
        float row = 50 * s;
        browseScroll(lx, top, lw, lh, fit.size() * row, blocks.listScroll);
        for (size_t i = (size_t)(blocks.listScroll / row); i < fit.size(); i++) {
            float ry = top + i * row - blocks.listScroll;
            if (ry < top - 1) continue;
            if (ry + row > top + lh + 1) break;
            float bw = blockDraw(blockMake(fit[i]), lx + 4 * s, ry + 3 * s, lw - 30 * s, false, nullptr);
            if (ui.releasedThisFrame && !ui.dragged && uiInside(lx, ry, bw + 8 * s, row, ui.pressX, ui.pressY)) {
                blocksPut(blocks.editId, v, fit[i]);
                return true;
            }
        }
        return false;
    };
    auto take = [&]() {         // the block in the box, taken out again
        b->inner[v].clear();
        b->values[v] = type == BV_NUMBER ? "0" : "";
        blocksChanged();
        blocks.editId = 0;
    };
    if (type == BV_NUMBER || type == BV_TEXT || type == BV_ANY || type == BV_NAME) {
        std::vector<std::string> names;
        if (type == BV_NAME) blocksNames(blocks.list, names);
        bool held = !b->inner[v].empty(), more = !fit.empty() || !names.empty();
        float ph = more ? h - y - 16 * s : 190 * s;
        pw = 620 * s; x = (w - pw) * 0.5f;
        uiRect(x, y, pw, ph, uiRGBA(20, 28, 44, 255));
        uiText(x + 14 * s, y + 12 * s, 22 * s, type == BV_NUMBER ? "Number" : type == BV_NAME ? "Variable name" :
               type == BV_ANY ? "Number or text" : "Text", UI_TEXT);
        // A number is typed afresh, showing the old one until then; text is edited
        uiField(x + 14 * s, y + 46 * s, pw - 250 * s, 54 * s, blocks.field,
                held ? "type to replace the block" : type == BV_NUMBER ? b->values[v].c_str() : "type here");
        bool ok = uiButton(x + pw - 226 * s, y + 46 * s, 100 * s, 54 * s, "OK", false, true) || blocks.field.entered;
        bool cancel = uiButton(x + pw - 118 * s, y + 46 * s, 104 * s, 54 * s, "Cancel", false, true) || back;
        blocks.field.entered = false;
        if (ok && !((type == BV_NUMBER || type == BV_NAME || held) && blocks.field.text.empty())) {
            b->inner[v].clear();
            b->values[v] = type == BV_NUMBER ? blockNumber(blocks.field.text) : blocks.field.text;
            blocksChanged();
        }
        if (ok || cancel) { appStopTyping(); blocks.editId = 0; return; }
        float top = y + 112 * s;
        if (held) {
            if (uiButton(x + 14 * s, top, 260 * s, 44 * s, "Take the block out", false, true)) { appStopTyping(); take(); return; }
            top += 54 * s;
        }
        if (!names.empty()) {
            uiText(x + 14 * s, top, 17 * s, "This script's variables", UI_TEXT_DIM);
            top += 26 * s;
            for (size_t i = 0; i < names.size() && i < 12; i++) {
                float bx = x + 14 * s + (i % 3) * (pw - 22 * s) / 3, by = top + (i / 3) * 50 * s;
                if (uiButton(bx, by, (pw - 22 * s) / 3 - 8 * s, 44 * s, names[i].c_str(), b->values[v] == names[i], true)) {
                    b->values[v] = names[i];
                    blocksChanged();
                    appStopTyping();
                    blocks.editId = 0;
                    return;
                }
            }
        }
        if (!fit.empty()) {
            uiText(x + 14 * s, top, 17 * s, "Or use a block", UI_TEXT_DIM);
            top += 26 * s;
            if (reporters(x + 10 * s, top, pw - 20 * s, y + ph - top - 8 * s)) { appStopTyping(); blocks.editId = 0; }
        }
        return;
    }
    if (type == BV_BOOL) {
        pw = 620 * s; x = (w - pw) * 0.5f;
        uiRect(x, y, pw, h - y - 16 * s, uiRGBA(20, 28, 44, 255));
        uiText(x + 14 * s, y + 12 * s, 22 * s, "Which condition?", UI_TEXT);
        if (uiButton(x + pw - 124 * s, y + 8 * s, 110 * s, 42 * s, "Cancel", false, true) || back) { blocks.editId = 0; return; }
        float top = y + 60 * s;
        if (!b->inner[v].empty()) {
            if (uiButton(x + 14 * s, top, 260 * s, 44 * s, "Take the block out", false, true)) { take(); return; }
            top += 54 * s;
        }
        if (reporters(x + 10 * s, top, pw - 20 * s, h - top - 24 * s)) blocks.editId = 0;
        return;
    }
    if (type == BV_CHOICE) {
        std::vector<std::string> all = blockChoices(b->kind, v);
        int rows = ((int)all.size() + 1) / 2;
        uiRect(x, y, pw, (110 + rows * 52) * s, uiRGBA(20, 28, 44, 255));
        uiText(x + 14 * s, y + 12 * s, 22 * s, "Which?", UI_TEXT);
        for (size_t i = 0; i < all.size(); i++) {
            float bx = x + 14 * s + (i % 2) * (pw - 22 * s) * 0.5f, by = y + 48 * s + (i / 2) * 52 * s;
            if (uiButton(bx, by, (pw - 34 * s) * 0.5f, 46 * s, all[i].c_str(), b->values[v] == all[i], true)) {
                b->values[v] = all[i];
                blocksChanged();
                blocks.editId = 0;
                return;
            }
        }
        if (uiButton(x + pw - 124 * s, y + (56 + rows * 52) * s, 110 * s, 42 * s, "Cancel", false, true) || back) blocks.editId = 0;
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
    int want = !strcmp(id, "setvalue") || !strcmp(id, "addvalue") || !strcmp(id, "ifvalue") ? 1 :
               !strcmp(id, "clicked") ? 2 : !strcmp(id, "givescript") ? 3 : 0;
    std::vector<BlockTarget> targets;
    static const char *const places[4] = {"Workspace", "ServerStorage", "StarterPack", "StarterGui"};
    for (int i = 0; i < 4; i++) {
        Node *n = findChildOfType(editor.dataModel, places[i]);
        if (!n || (want == 2) != (i == 3)) continue;
        // the place itself can be chosen too
        BlockTarget root = {want == 2 ? std::string() : std::string(places[i]), places[i], 0};
        targets.push_back(root);
        blocksTargets(n, places[i], 1, want, targets);
    }
    Node *parent = blocks.node->parent;
    float side = fit.empty() ? 0 : 330 * s;
    x = (w - pw - side) * 0.5f;
    uiRect(x, y, pw + side, h - y - 20 * s, uiRGBA(20, 28, 44, 255));
    uiText(x + 14 * s, y + 12 * s, 22 * s, "Which object?", UI_TEXT);
    if (side > 0) {
        uiText(x + pw + 4 * s, y + 12 * s, 17 * s, "Or use a block", UI_TEXT_DIM);
        if (reporters(x + pw, y + 48 * s, side - 8 * s, h - y - 140 * s)) { blocks.editId = 0; return; }
    }
    std::string self = std::string("This object: ") + (parent ? parent->name : "(none)") + " (what the script is in)";
    auto choose = [&](const std::string &path) {
        b->inner[v].clear();
        b->values[v] = path;
        blocksChanged();
        blocks.editId = 0;
    };
    if (uiButton(x + 14 * s, y + 48 * s, pw - 28 * s, 46 * s, self.c_str(), b->inner[v].empty() && b->values[v] == "this", true))
        choose("this");
    float top = y + 104 * s;
    if (!want) {
        static const char *const others[2] = {"player", "hit"};
        static const char *const called[2] = {"The player", "What a ray hit"};
        for (int i = 0; i < 2; i++)
            if (uiButton(x + 14 * s + i * (pw - 22 * s) * 0.5f, top, (pw - 34 * s) * 0.5f, 42 * s, called[i], b->values[v] == others[i], true))
                choose(others[i]);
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
        if (here && ui.releasedThisFrame && !ui.dragged) choose(t.path);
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
        // A block that gives a value is dropped on a white box
        bool valueDrag = blocks.dragging && blocks.pressKind >= 0 && blockKinds[blocks.pressKind].reports;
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

        if (blocks.hint) uiTextFit(cx + cw * 0.5f, h - 34 * s, 20 * s, blocks.hint, cw - 20 * s, uiRGBA(255, 215, 90), UI_CENTER);

        // ---- fingers ----
        if (pressed) {
            blocks.hint = nullptr;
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
            if (valueDrag) {
                int at = ui.px >= cx ? blockChipAt(chips, ui.px, ui.py, blocks.pressKind) : -1;
                if (at >= 0) uiFrame(chips[at].x, chips[at].y, chips[at].w, chips[at].h, 4 * s, uiRGBA(255, 240, 80));
            }
            else if (ui.px >= cx) uiRect(dropX, dropY - 2 * s, 240 * s, 5 * s, uiRGBA(255, 255, 255));
            else if (blocks.pressId) {
                uiRect(0, bar, cx, h - bar, uiRGBA(150, 30, 30, 170));
                uiText(cx * 0.5f, h - 50 * s, 24 * s, "Drop here to delete", UI_TEXT, UI_CENTER);
            }
            blockDraw(ghost, ui.px - 30 * s, ui.py - 22 * s, 400 * s, false, nullptr);
        }
        if (released) {
            if (blocks.dragging) {
                bool onScript = ui.px >= cx && ui.py >= bar;
                if (valueDrag) {
                    int at = onScript ? blockChipAt(chips, ui.px, ui.py, blocks.pressKind) : -1;
                    if (at >= 0) blocksPut(chips[at].id, chips[at].value, blocks.pressKind);
                } else if (blocks.pressKind >= 0 && onScript) {
                    blocksInsert(blockMake(blocks.pressKind), dropParent, dropBefore);
                    blocksChanged();
                } else if (blocks.pressId && onScript) blocksMove(blocks.pressId, dropParent, dropBefore);
                else if (blocks.pressId && ui.px < cx) blocksDelete(blocks.pressId);
            } else if (!ui.dragged && blocks.pressKind >= 0) {
                blocksAdd(blocks.pressKind);
            } else if (!ui.dragged && ui.pressX >= cx && ui.pressY >= bar) {
                int hit = blockChipAt(chips, ui.pressX, ui.pressY, -1);
                bool onChip = hit >= 0;
                if (onChip) {
                    const BlockChip &c = chips[hit];
                    Block *b = blocksGet(c.id);
                    blocks.selected = c.owner;
                    int type = blockKinds[b->kind].types[c.value];
                    std::vector<std::string> all;
                    if (type == BV_CHOICE) all = blockChoices(b->kind, c.value);
                    if (type == BV_CHOICE && all.size() <= 4) {
                        // Tapping steps through a few choices
                        size_t now = std::find(all.begin(), all.end(), b->values[c.value]) - all.begin();
                        b->values[c.value] = all[(now + 1) % all.size()];
                        blocksChanged();
                    } else {
                        blocks.editId = c.id;
                        blocks.editValue = c.value;
                        blocks.listScroll = 0;
                        if (type == BV_NUMBER || type == BV_TEXT || type == BV_ANY || type == BV_NAME) {
                            blocks.field.text = type == BV_NUMBER ? std::string() : b->values[c.value];
                            blocks.field.most = 80;
                            // (where blocks can go here, the keyboard waits for a tap
                            // on the field, so as not to cover their list)
                            std::vector<int> fit;
                            for (int k = 0; k < BLOCK_KINDS; k++) if (blockFits(b->kind, c.value, k)) fit.push_back(k);
                            if (fit.empty()) appType(&blocks.field);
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
