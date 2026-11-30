// Streaming loader for XML places/models (.rbxl / .rbxm).
//
// The file is read once through a small fixed buffer. Each <Item> becomes a
// Node as soon as its tag opens, and each property is applied as soon as it
// closes, so no document tree is built and nothing is copied to the heap
// except the Nodes themselves. Peak memory is the data model plus a few KB.
//
// Values that are longer than the fixed buffers (scripts, long strings) are
// truncated; nothing that uses them yet needs the full text.

#ifndef _RBXL_XMLSTREAM_H_
#define _RBXL_XMLSTREAM_H_

#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XS_NAME_MAX  64   // element and attribute names
#define XS_ATTR_MAX  128  // attribute values
#define XS_TEXT_MAX  256  // element text (property values)
#define XS_MAX_ATTRS 4

enum XsEventType { XS_EOF, XS_OPEN, XS_CLOSE, XS_TEXT };

struct XsAttr {
    char name[XS_NAME_MAX];
    char value[XS_ATTR_MAX];
};

struct XsEvent {
    XsEventType type;
    bool selfClosing;               // <tag/>
    char name[XS_NAME_MAX];         // element name for OPEN and CLOSE
    XsAttr attrs[XS_MAX_ATTRS];
    int attrCount;
    char text[XS_TEXT_MAX];         // for TEXT (truncated)
};

struct XsReader {
    FILE *f;
    unsigned char buf[8192];
    size_t len, pos;
    bool pendingLt;                 // a '<' was read while flushing text; start the next tag with it
    bool pendingClose;              // a <tag/> was returned as OPEN; emit its CLOSE next
    std::string *bigText;           // when set, element text also goes here, without a size limit
    char pendingName[XS_NAME_MAX];
};

static void xs_init(XsReader *r, FILE *f) {
    r->f = f;
    r->len = r->pos = 0;
    r->pendingLt = false;
    r->pendingClose = false;
    r->bigText = nullptr;
}

static int xs_get(XsReader *r) {
    if (r->pos >= r->len) {
        r->len = fread(r->buf, 1, sizeof(r->buf), r->f);
        r->pos = 0;
        if (r->len == 0) return EOF;
    }
    return r->buf[r->pos++];
}

static int xs_peek(XsReader *r) {
    int c = xs_get(r);
    if (c != EOF) r->pos--;
    return c;
}

static bool xs_isSpace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Consume input until the terminator sequence has been read.
static void xs_skipPast(XsReader *r, const char *term) {
    size_t n = strlen(term), matched = 0;
    int c;
    while ((c = xs_get(r)) != EOF) {
        if (c == term[matched]) {
            if (++matched == n) return;
        } else {
            matched = (c == term[0]) ? 1 : 0;
        }
    }
}

// Append a character to a bounded buffer, silently truncating.
static void xs_put(char *dst, size_t *len, size_t cap, int c) {
    if (*len + 1 < cap) dst[(*len)++] = (char)c;
}

// The UTF-8 bytes of a character reference; returns how many
static int xs_utf8(int v, char out[4]) {
    if (v < 0x80) { out[0] = (char)v; return 1; }
    int n = v < 0x800 ? 2 : v < 0x10000 ? 3 : 4;
    for (int i = n - 1; i > 0; i--, v >>= 6) out[i] = (char)(0x80 | (v & 0x3F));
    out[0] = (char)(((0xF00 >> n) & 0xFF) | v);
    return n;
}

// Decode the five predefined entities and numeric character references.
static int xs_readEntity(XsReader *r) {
    char ent[12];
    size_t n = 0;
    int c;
    while ((c = xs_get(r)) != EOF && c != ';' && n < sizeof(ent) - 1) ent[n++] = (char)c;
    ent[n] = 0;
    if (!strcmp(ent, "lt")) return '<';
    if (!strcmp(ent, "gt")) return '>';
    if (!strcmp(ent, "amp")) return '&';
    if (!strcmp(ent, "quot")) return '"';
    if (!strcmp(ent, "apos")) return '\'';
    if (ent[0] == '#') {
        long v = (ent[1] == 'x') ? strtol(ent + 2, NULL, 16) : strtol(ent + 1, NULL, 10);
        return (v > 0 && v < 0x110000) ? (int)v : '?';
    }
    return '?';
}

static void xs_readName(XsReader *r, char *out) {
    size_t n = 0;
    int c;
    while ((c = xs_peek(r)) != EOF && !xs_isSpace(c) && c != '>' && c != '/' && c != '=') {
        xs_get(r);
        xs_put(out, &n, XS_NAME_MAX, c);
    }
    out[n] = 0;
}

// Parse the rest of an open tag after its name: attributes, then '>' or '/>'.
static void xs_readAttrs(XsReader *r, XsEvent *ev) {
    int c;
    ev->attrCount = 0;
    ev->selfClosing = false;
    for (;;) {
        while ((c = xs_peek(r)) != EOF && xs_isSpace(c)) xs_get(r);
        if (c == EOF) return;
        if (c == '>') { xs_get(r); return; }
        if (c == '/') { xs_get(r); xs_skipPast(r, ">"); ev->selfClosing = true; return; }

        XsAttr scratch;
        XsAttr *a = (ev->attrCount < XS_MAX_ATTRS) ? &ev->attrs[ev->attrCount++] : &scratch;
        xs_readName(r, a->name);
        while ((c = xs_peek(r)) != EOF && xs_isSpace(c)) xs_get(r);
        a->value[0] = 0;
        if (c != '=') continue;               // attribute without a value
        xs_get(r);
        while ((c = xs_peek(r)) != EOF && xs_isSpace(c)) xs_get(r);
        int quote = xs_get(r);
        if (quote != '"' && quote != '\'') continue;
        size_t n = 0;
        while ((c = xs_get(r)) != EOF && c != quote) {
            if (c == '&') {
                char bytes[4];
                int count = xs_utf8(xs_readEntity(r), bytes);
                for (int i = 0; i < count; i++) xs_put(a->value, &n, XS_ATTR_MAX, bytes[i]);
                continue;
            }
            xs_put(a->value, &n, XS_ATTR_MAX, c);
        }
        a->value[n] = 0;
    }
}

// Return the next event. TEXT events merge plain text, entities and CDATA
// sections up to the next tag, and are only returned if not all whitespace.
static XsEventType xs_next(XsReader *r, XsEvent *ev) {
    if (r->pendingClose) {
        r->pendingClose = false;
        ev->type = XS_CLOSE;
        strcpy(ev->name, r->pendingName);
        return ev->type;
    }

    size_t tlen = 0;
    bool onlySpace = true;
    int c;
    for (;;) {
        if (r->pendingLt) {
            r->pendingLt = false;
            c = '<';
        } else {
            c = xs_get(r);
        }
        if (c == EOF) break;
        if (c != '<') {
            if (c == '&') {
                char bytes[4];
                int count = xs_utf8(xs_readEntity(r), bytes);
                for (int i = 0; i < count; i++) {
                    if (!xs_isSpace((unsigned char)bytes[i])) onlySpace = false;
                    xs_put(ev->text, &tlen, XS_TEXT_MAX, bytes[i]);
                    if (r->bigText) r->bigText->push_back(bytes[i]);
                }
                continue;
            }
            if (!xs_isSpace(c)) onlySpace = false;
            xs_put(ev->text, &tlen, XS_TEXT_MAX, c);
            if (r->bigText) r->bigText->push_back((char)c);
            continue;
        }

        int next = xs_peek(r);
        if (next == '!') {
            xs_get(r);
            if (xs_peek(r) == '[') {                    // <![CDATA[ ... ]]>
                xs_skipPast(r, "[");                    // "["
                xs_skipPast(r, "[");                    // "CDATA["
                // Hold back up to two ']' until we know whether "]]>" ends the section.
                size_t held = 0;
                while ((c = xs_get(r)) != EOF) {
                    if (c == ']') {
                        if (held == 2) {
                            xs_put(ev->text, &tlen, XS_TEXT_MAX, ']'); onlySpace = false;
                            if (r->bigText) r->bigText->push_back(']');
                        }
                        else held++;
                        continue;
                    }
                    if (c == '>' && held == 2) break;
                    for (; held; held--) {
                        xs_put(ev->text, &tlen, XS_TEXT_MAX, ']'); onlySpace = false;
                        if (r->bigText) r->bigText->push_back(']');
                    }
                    if (!xs_isSpace(c)) onlySpace = false;
                    xs_put(ev->text, &tlen, XS_TEXT_MAX, c);
                    if (r->bigText) r->bigText->push_back((char)c);
                }
            } else if (xs_peek(r) == '-') {             // <!-- comment -->
                xs_skipPast(r, "-->");
            } else {                                    // <!DOCTYPE ...>
                xs_skipPast(r, ">");
            }
            continue;
        }
        if (next == '?') {                              // <?xml ... ?>
            xs_skipPast(r, "?>");
            continue;
        }

        // A real tag. Flush pending text first by stepping back over '<'.
        if (tlen > 0 && !onlySpace) {
            r->pendingLt = true;
            ev->text[tlen] = 0;
            ev->type = XS_TEXT;
            return ev->type;
        }
        tlen = 0;
        onlySpace = true;

        if (next == '/') {
            xs_get(r);
            xs_readName(r, ev->name);
            xs_skipPast(r, ">");
            ev->type = XS_CLOSE;
            return ev->type;
        }

        xs_readName(r, ev->name);
        xs_readAttrs(r, ev);
        if (ev->selfClosing) {
            r->pendingClose = true;
            strcpy(r->pendingName, ev->name);
        }
        ev->type = XS_OPEN;
        return ev->type;
    }

    if (tlen > 0 && !onlySpace) {
        ev->text[tlen] = 0;
        ev->type = XS_TEXT;
        return ev->type;
    }
    ev->type = XS_EOF;
    return ev->type;
}

static const char *xs_attr(const XsEvent *ev, const char *name) {
    for (int i = 0; i < ev->attrCount; i++)
        if (!strcmp(ev->attrs[i].name, name)) return ev->attrs[i].value;
    return "";
}

// Skip the rest of an element whose OPEN event was just returned.
static void xs_skipElement(XsReader *r, XsEvent *ev) {
    int depth = 1;
    while (depth > 0) {
        XsEventType t = xs_next(r, ev);
        if (t == XS_EOF) return;
        if (t == XS_OPEN) depth++;
        else if (t == XS_CLOSE) depth--;
    }
}

// ---------------------------------------------------------------------------
// Roblox XML format

// One property value: its text, plus the X/Y/Z/Rxx children of Vector3 and
// CoordinateFrame properties.
struct XsProp {
    char type[XS_NAME_MAX];    // element name: bool, float, CoordinateFrame, ...
    char name[XS_ATTR_MAX];    // name="..." attribute
    char text[XS_TEXT_MAX];
    float comp[12];            // X Y Z R00 R01 R02 R10 R11 R12 R20 R21 R22
};

static int xs_compIndex(const char *n) {
    if (!n[0]) return -1;
    if (!n[1]) {
        switch (n[0]) {
            case 'X': case 'R': return 0;
            case 'Y': case 'G': return 1;
            case 'Z': case 'B': return 2;
        }
        return -1;
    }
    if (!strcmp(n, "url")) return 100;      // <Content><url>...</url></Content>
    if ((n[0] == 'X' || n[0] == 'Y') && (n[1] == 'S' || n[1] == 'O') && !n[2])      // UDim2
        return (n[0] == 'Y' ? 2 : 0) + (n[1] == 'O' ? 1 : 0);
    if (n[0] == 'R' && n[1] >= '0' && n[1] <= '2' && n[2] >= '0' && n[2] <= '2' && !n[3])
        return 3 + (n[1] - '0') * 3 + (n[2] - '0');
    return -1;
}

static bool xs_verbose() {
    static int v = -1;
    if (v < 0) v = getenv("OB_VERBOSE") ? 1 : 0;
    return v == 1;
}

// Color3: packed 0xAARRGGBB number (2008+) or <R> <G> <B> children (older).
static void xs_color3(const XsProp *p, float out[3]) {
    if (p->text[0] >= '0' && p->text[0] <= '9') {
        unsigned long v = strtoul(p->text, NULL, 10);
        out[0] = ((v >> 16) & 255) / 255.0f;
        out[1] = ((v >> 8) & 255) / 255.0f;
        out[2] = (v & 255) / 255.0f;
    } else {
        out[0] = p->comp[0]; out[1] = p->comp[1]; out[2] = p->comp[2];
    }
}

// References between objects (a weld's parts, an ObjectValue), joined up once
// everything is read.
struct XsPending { Node **slot; std::string referent; };
static std::vector<XsPending> xsPending;

static void xsResolve(Node *root) {
    if (xsPending.empty()) return;
    std::map<std::string, Node*> named;
    std::vector<Node*> look(1, root);
    while (!look.empty()) {
        Node *n = look.back();
        look.pop_back();
        if (!n->referent.empty()) named[n->referent] = n;
        look.insert(look.end(), n->children.begin(), n->children.end());
    }
    for (size_t i = 0; i < xsPending.size(); i++) {
        std::map<std::string, Node*>::const_iterator it = named.find(xsPending[i].referent);
        if (it != named.end()) *xsPending[i].slot = it->second;
    }
    xsPending.clear();
}

// Apply one property to a node. Property names and aliases match the old
// DOM loader (CoordinateFrame -> CFrame, CanSelect -> Locked).
static void xs_applyProp(Node *node, XsProp *p) {
    const char *n = p->name;

    if (!strcmp(n, "Name")) {
        strncpy(node->name, p->text, sizeof(node->name) - 1);
        node->name[sizeof(node->name) - 1] = 0;
        return;
    }

    Part *part = dynamic_cast<Part*>(node);
    if (part) {
        if (!strcmp(n, "size")) {
            part->scale.x = p->comp[0]; part->scale.y = p->comp[1]; part->scale.z = p->comp[2];
            return;
        }
        if (!strcmp(n, "CFrame") || !strcmp(n, "CoordinateFrame")) {
            CFrame &cf = part->cf;
            cf.X = p->comp[0]; cf.Y = p->comp[1]; cf.Z = p->comp[2];
            cf.R00 = p->comp[3];  cf.R01 = p->comp[4];  cf.R02 = p->comp[5];
            cf.R10 = p->comp[6];  cf.R11 = p->comp[7];  cf.R12 = p->comp[8];
            cf.R20 = p->comp[9];  cf.R21 = p->comp[10]; cf.R22 = p->comp[11];
            return;
        }
        if (!strcmp(n, "Velocity"))     { part->velocity.x = p->comp[0]; part->velocity.y = p->comp[1]; part->velocity.z = p->comp[2]; return; }
        if (!strcmp(n, "BrickColor"))   { part->color = atoi(p->text); return; }
        if (!strcmp(n, "shape"))        { xmlserialize_token(&part->shape, p->text, p->name); return; }
        if (!strcmp(n, "Locked") || !strcmp(n, "CanSelect")) { part->locked = !strcmp(p->text, "true"); return; }
        if (!strcmp(n, "Anchored"))     { part->anchored = !strcmp(p->text, "true"); return; }
        if (!strcmp(n, "Transparency")) { part->transparency = atof(p->text); return; }
        if (!strcmp(n, "CanCollide"))   { part->canCollide = !strcmp(p->text, "true"); return; }

        // Surfaces: <token name="TopSurface">3</token>, in RBX::NormalId order
        static const char *surfNames[6] = { "RightSurface", "TopSurface", "BackSurface",
                                            "LeftSurface", "BottomSurface", "FrontSurface" };
        for (int i = 0; i < 6; i++) {
            if (!strcmp(n, surfNames[i])) {
                int v = 0;
                xmlserialize_token(&v, p->text, p->name);
                part->surface[i] = (unsigned char)v;
                return;
            }
        }

        if (SpawnLocation *spawn = dynamic_cast<SpawnLocation*>(part)) {
            if (!strcmp(n, "Neutral"))   { spawn->neutral = !strcmp(p->text, "true"); return; }
            if (!strcmp(n, "TeamColor")) { spawn->teamColor = atoi(p->text); return; }
            if (!strcmp(n, "Duration"))  { spawn->forcefieldDuration = atoi(p->text); return; }
        }
    }

    if (ToolNode *t = dynamic_cast<ToolNode*>(node)) {
        if (!strcmp(n, "Grip")) { memcpy(t->grip, p->comp, sizeof(p->comp)); return; }
        const char *names[4] = {"GripPos", "GripRight", "GripUp", "GripForward"};
        for (int i = 0; i < 4; i++) {
            if (strcmp(n, names[i])) continue;
            for (int k = 0; k < 3; k++) {
                if (i == 0) t->grip[k] = p->comp[k];
                else t->grip[3 + k * 3 + i - 1] = i == 3 ? -p->comp[k] : p->comp[k];
            }
            return;
        }
    }
    if (HopperNode *hop = dynamic_cast<HopperNode*>(node)) {
        if (!strcmp(n, "BinType")) { hop->binType = atoi(p->text); return; }
        if (!strcmp(n, "Command")) { hop->command = p->text; return; }
        if (!strcmp(n, "TextureName") && hop->command.empty()) { hop->command = p->text; return; }
    }
    if (SoundNode *snd = dynamic_cast<SoundNode*>(node)) {
        if (!strcmp(n, "SoundId")) { snd->soundId = p->text; return; }
        if (!strcmp(n, "Volume")) { snd->volume = atof(p->text); return; }
        if (!strcmp(n, "Looped")) { snd->looped = !strcmp(p->text, "true"); return; }
    }
    if (ScriptNode *sc = dynamic_cast<ScriptNode*>(node)) {
        if (!strcmp(n, "Disabled")) { sc->disabled = !strcmp(p->text, "true"); return; }
    }
    if (JointNode *j = dynamic_cast<JointNode*>(node)) {
        if (!strcmp(n, "Part0") || !strcmp(n, "Part1")) {
            XsPending r = {n[4] == '0' ? &j->part0 : &j->part1, p->text};
            xsPending.push_back(r);
            return;
        }
        if (!strcmp(n, "C0") || !strcmp(n, "C1")) { memcpy(n[1] == '0' ? j->c0 : j->c1, p->comp, sizeof(p->comp)); return; }
    }
    if (GuiNode *g = dynamic_cast<GuiNode*>(node)) {
        if (!strcmp(n, "Position") || !strcmp(n, "Size")) {
            float *to = n[0] == 'P' ? g->pos : g->size;
            for (int i = 0; i < 4; i++) to[i] = p->comp[i];
            return;
        }
        if (!strcmp(n, "BackgroundColor3")) { xs_color3(p, g->back); return; }
        if (!strcmp(n, "TextColor3")) { xs_color3(p, g->ink); return; }
        if (!strcmp(n, "BackgroundTransparency")) { g->backTransparency = atof(p->text); return; }
        if (!strcmp(n, "TextTransparency")) { g->textTransparency = atof(p->text); return; }
        if (!strcmp(n, "Visible")) { g->visible = !strcmp(p->text, "true"); return; }
        if (!strcmp(n, "Text")) { g->text = p->text; return; }
        if (!strcmp(n, "Image")) { g->image = p->text; return; }
        if (!strcmp(n, "TextXAlignment")) { g->align = atoi(p->text); return; }
        if (!strcmp(n, "FontSize")) {
            static const int sizes[] = {8, 9, 10, 11, 12, 14, 18, 24, 36, 48};
            int i = atoi(p->text);
            g->fontSize = i >= 0 && i < 10 ? sizes[i] : 12;
            return;
        }
    }
    if (TextNode *tn = dynamic_cast<TextNode*>(node)) {
        if (!strcmp(n, "Text")) { tn->text = p->text; return; }
    }
    if (ValueNode *vn = dynamic_cast<ValueNode*>(node)) {
        if (!strcmp(n, "Value")) {
            if (vn->kind == VALUE_STRING) vn->str = p->text;
            else if (vn->kind == VALUE_BOOL) vn->number = !strcmp(p->text, "true");
            else if (vn->kind == VALUE_NUMBER) vn->number = atof(p->text);
            else if (vn->kind == VALUE_VECTOR3) memcpy(vn->vector, p->comp, sizeof(vn->vector));
            else if (vn->kind == VALUE_BRICKCOLOR) vn->number = atoi(p->text);
            else if (vn->kind == VALUE_OBJECT) { XsPending r = {&vn->object, p->text}; xsPending.push_back(r); }
            return;
        }
    }
    if (HumanoidNode *hn = dynamic_cast<HumanoidNode*>(node)) {
        if (!strcmp(n, "Health")) { hn->health = atof(p->text); return; }
        if (!strcmp(n, "MaxHealth")) { hn->maxHealth = atof(p->text); return; }
        if (!strcmp(n, "WalkSpeed")) { hn->walkSpeed = atof(p->text); return; }
    }

    if (Decal *decal = dynamic_cast<Decal*>(node)) {
        if (!strcmp(n, "Face"))         { decal->face = atoi(p->text); return; }
        if (!strcmp(n, "Texture"))      { snprintf(decal->texture, sizeof(decal->texture), "%s", p->text); return; }
        if (!strcmp(n, "Transparency")) { decal->transparency = atof(p->text); return; }
    }

    if (LightNode *l = dynamic_cast<LightNode*>(node)) {
        if (!strcmp(n, "Color")) { xs_color3(p, l->color); return; }
        if (!strcmp(n, "Brightness")) { l->brightness = clamp((float)atof(p->text), 0.0f, 10.0f); return; }
        if (!strcmp(n, "Range")) { l->range = clamp((float)atof(p->text), 0.0f, 200.0f); return; }
        if (!strcmp(n, "Angle")) { l->angle = clamp((float)atof(p->text), 0.0f, 180.0f); return; }
        if (!strcmp(n, "Face")) { int f = atoi(p->text); if (f >= 0 && f < 6) l->face = f; return; }
        if (!strcmp(n, "Enabled")) { l->enabled = !strcmp(p->text, "true"); return; }
    }
    if (LightingNode *l = dynamic_cast<LightingNode*>(node)) {
        float *dst = nullptr;
        if (!strcmp(n, "Ambient"))              { dst = l->ambient; l->hasAmbient = true; }
        else if (!strcmp(n, "TopAmbientV9"))    { dst = l->topAmbient; l->v9 = true; }
        else if (!strcmp(n, "BottomAmbientV9")) { dst = l->bottomAmbient; l->v9 = true; }
        else if (!strcmp(n, "SpotLightV9"))     { dst = l->spotLight; l->v9 = true; }
        if (dst) { xs_color3(p, dst); return; }
        if (!strcmp(n, "Brightness"))         { l->brightness = atof(p->text); return; }
        if (!strcmp(n, "GeographicLatitude")) { l->latitude = atof(p->text); return; }
        if (!strcmp(n, "TimeOfDay")) {
            int hh = 14, mm = 0, ss = 0;
            sscanf(p->text, "%d:%d:%d", &hh, &mm, &ss);
            l->timeOfDay = hh + mm / 60.0f + ss / 3600.0f;
            return;
        }
    }

    if (Mesh *mesh = dynamic_cast<Mesh*>(node)) {
        if (!strcmp(n, "MeshType")) { mesh->meshType = atoi(p->text); return; }
        if (!strcmp(n, "Scale"))  { mesh->meshScale.x = p->comp[0]; mesh->meshScale.y = p->comp[1]; mesh->meshScale.z = p->comp[2]; return; }
        if (!strcmp(n, "Offset")) { mesh->offset.x = p->comp[0]; mesh->offset.y = p->comp[1]; mesh->offset.z = p->comp[2]; return; }
    }

    if (xs_verbose()) print_message("ns: %s %s\n", n, p->text);
}

static Node *xs_newNodeForClass(const char *className) {
    Node *node;
    if (!strcmp(className, "SpawnLocation")) {
        node = new SpawnLocation;
    } else if (!strcmp(className, "Part") || !strcmp(className, "TrussPart") || !strcmp(className, "Seat") ||
               !strcmp(className, "VehicleSeat") || !strcmp(className, "SkateboardPlatform") ||
               !strcmp(className, "FlagStand") || !strcmp(className, "Platform")) {
        node = new Part;    // all of these are blocks with extra behaviour
        static_cast<Part*>(node)->truss = !strcmp(className, "TrussPart");
    } else if (!strcmp(className, "WedgePart")) {
        Part *p = new Part;
        p->shape = SHAPE_WEDGE;
        node = p;
    } else if (!strcmp(className, "CornerWedgePart")) {
        Part *p = new Part;
        p->shape = SHAPE_CORNERWEDGE;
        node = p;
    } else if (!strcmp(className, "SpecialMesh")) {
        node = new Mesh;
    } else if (!strcmp(className, "CylinderMesh")) {
        Mesh *m = new Mesh;
        m->meshType = MESH_CYLINDER_Y;
        node = m;
    } else if (!strcmp(className, "BlockMesh")) {
        node = new Mesh;    // MESH_BRICK
    } else if (!strcmp(className, "Decal") || !strcmp(className, "Texture")) {
        node = new Decal;
    } else if (!strcmp(className, "SpotLight") || !strcmp(className, "PointLight") || !strcmp(className, "DirectionalLight")) {
        LightNode *l = new LightNode;
        l->kind = className[0] == 'S' ? LIGHT_SPOT : className[0] == 'P' ? LIGHT_POINT : LIGHT_DIRECTIONAL;
        node = l;
    } else if (!strcmp(className, "Lighting")) {
        node = new LightingNode;
    } else if (!strcmp(className, "Script") || !strcmp(className, "LocalScript")) {
        ScriptNode *sn = new ScriptNode;
        sn->isLocal = !strcmp(className, "LocalScript");
        node = sn;
    } else if (!strcmp(className, "Message") || !strcmp(className, "Hint")) {
        node = new TextNode;
    } else if (!strcmp(className, "Sound")) {
        node = new SoundNode;
    } else if (strstr(className, "Value") && strcmp(className, "Value")) {
        ValueNode *vn = new ValueNode;      // IntValue, NumberValue, StringValue, ...
        if (!strcmp(className, "StringValue")) vn->kind = VALUE_STRING;
        else if (!strcmp(className, "BoolValue")) vn->kind = VALUE_BOOL;
        else if (!strcmp(className, "ObjectValue")) vn->kind = VALUE_OBJECT;
        else if (!strcmp(className, "Vector3Value")) vn->kind = VALUE_VECTOR3;
        else if (!strcmp(className, "BrickColorValue")) vn->kind = VALUE_BRICKCOLOR;
        vn->integer = !strcmp(className, "IntValue");
        node = vn;
    } else if (!strcmp(className, "GuiMain")) {      // the 2007 ScreenGui
        GuiNode *g = new GuiNode;
        g->kind = GUI_SCREEN;
        node = g;
    } else if (!strcmp(className, "ScreenGui") || !strcmp(className, "Frame") || !strcmp(className, "TextLabel") ||
               !strcmp(className, "TextButton") || !strcmp(className, "ImageLabel") || !strcmp(className, "ImageButton") ||
               !strcmp(className, "TextBox")) {
        static const char *const kinds[] = {"ScreenGui", "Frame", "TextLabel", "TextButton", "ImageLabel", "ImageButton", "TextBox"};
        GuiNode *g = new GuiNode;
        for (int i = 0; i < 7; i++) if (!strcmp(className, kinds[i])) g->kind = i;
        node = g;
    } else if (!strcmp(className, "Weld") || !strcmp(className, "ManualWeld") || !strcmp(className, "Snap") ||
               !strcmp(className, "Glue") || !strcmp(className, "Motor") || !strcmp(className, "Motor6D")) {
        node = new JointNode;
    } else if (!strcmp(className, "Tool")) {
        node = new ToolNode;
    } else if (!strcmp(className, "HopperBin")) {
        node = new HopperNode;
    } else if (!strcmp(className, "Humanoid")) {
        node = new HumanoidNode;
    } else {
        node = new Node;
    }
    node->name[0] = 0;
    strncpy(node->type, className, sizeof(node->type) - 1);
    node->type[sizeof(node->type) - 1] = 0;
    node->parent = nullptr;
    return node;
}

static bool xsKeepProperties = false;      // the editor: remember every property

static void xs_escape(std::string &out, const std::string &s) {
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
}

static void xs_writeOpen(std::string &out, const XsEvent *ev) {
    out += '<';
    out += ev->name;
    for (int i = 0; i < ev->attrCount; i++) {
        out += ' ';
        out += ev->attrs[i].name;
        out += "=\"";
        xs_escape(out, ev->attrs[i].value);
        out += '"';
    }
    out += '>';
}

// Read one property element whose OPEN event is in ev, up to its CLOSE.
static void xs_readProp(XsReader *r, XsEvent *ev, Node *node) {
    XsProp p;
    strcpy(p.type, ev->name);
    strncpy(p.name, xs_attr(ev, "name"), sizeof(p.name) - 1);
    p.name[sizeof(p.name) - 1] = 0;
    p.text[0] = 0;
    memset(p.comp, 0, sizeof(p.comp));

    // Script source can be any length: capture it whole.
    ScriptNode *scriptNode = dynamic_cast<ScriptNode*>(node);
    bool isSource = scriptNode && !strcmp(p.name, "Source");
    std::string text, kept;
    if (isSource || xsKeepProperties) r->bigText = &text;
    if (xsKeepProperties) xs_writeOpen(kept, ev);
    std::string source;
    bool leaf = true;       // nothing but text since the last opening tag

    int compIdx = -1;
    int depth = 1;
    while (depth > 0) {
        switch (xs_next(r, ev)) {
            case XS_EOF:
                return;
            case XS_OPEN:
                depth++;
                compIdx = (depth == 2) ? xs_compIndex(ev->name) : -1;
                if (xsKeepProperties) xs_writeOpen(kept, ev);
                text.clear();               // indentation
                leaf = true;
                break;
            case XS_CLOSE:
                depth--;
                compIdx = -1;
                if (xsKeepProperties) {
                    if (leaf) xs_escape(kept, text);        // a value that is only spaces
                    kept += "</"; kept += ev->name; kept += '>';
                }
                text.clear();
                leaf = false;
                break;
            case XS_TEXT:
                if (xsKeepProperties) xs_escape(kept, text);
                if (isSource) source += text;
                text.clear();
                if (depth == 1) {
                    strcpy(p.text, ev->text);
                } else if (depth == 2 && compIdx == 100) {
                    strcpy(p.text, ev->text);
                } else if (depth == 2 && compIdx >= 0) {
                    p.comp[compIdx] = atof(ev->text);
                }
                break;
        }
    }
    r->bigText = nullptr;
    if (xsKeepProperties) {
        RawProp raw = {p.name, kept};
        std::vector<RawProp> *list = node->raw ? new std::vector<RawProp>(*node->raw) : new std::vector<RawProp>;
        list->push_back(raw);
        node->raw.reset(list);
    }
    if (isSource) {
        scriptNode->source = source;
        return;
    }
    xs_applyProp(node, &p);
}

// Read <Properties> (or a <Feature>) children up to the matching CLOSE.
static void xs_readProperties(XsReader *r, XsEvent *ev, Node *node) {
    for (;;) {
        switch (xs_next(r, ev)) {
            case XS_EOF:
            case XS_CLOSE:
                return;
            case XS_OPEN:
                if (!strcmp(ev->name, "Feature")) {
                    if (!strcmp(xs_attr(ev, "name"), "Card")) xs_skipElement(r, ev);
                    else xs_readProperties(r, ev, node);
                } else {
                    xs_readProp(r, ev, node);
                }
                break;
            case XS_TEXT:
                break;
        }
    }
}

static void xs_readItemChildren(XsReader *r, XsEvent *ev, Node *parent);

// Read one <Item> whose OPEN event is in ev, up to its CLOSE.
static Node *xs_readItem(XsReader *r, XsEvent *ev) {
    Node *node = xs_newNodeForClass(xs_attr(ev, "class"));
    node->referent = xs_attr(ev, "referent");

    for (;;) {
        switch (xs_next(r, ev)) {
            case XS_EOF:
            case XS_CLOSE:
                return node;
            case XS_OPEN:
                if (!strcmp(ev->name, "Properties")) {
                    xs_readProperties(r, ev, node);
                } else if (!strcmp(ev->name, "Item")) {
                    Node *child = xs_readItem(r, ev);
                    child->SetParent(node);
                } else {
                    xs_skipElement(r, ev);
                }
                break;
            case XS_TEXT:
                break;
        }
    }
}

// Parse a whole XML place or model from f into a new data model.
Node *parseRBXMxStream(FILE *f) {
    xsPending.clear();
    Node *dataModel = xs_newNodeForClass("DataModel");
    XsReader *r = new XsReader;
    XsEvent *ev = new XsEvent;
    xs_init(r, f);

    // Items directly under <roblox> belong to the data model.
    int depth = 0;
    for (;;) {
        XsEventType t = xs_next(r, ev);
        if (t == XS_EOF) break;
        if (t == XS_OPEN) {
            if (depth == 1 && !strcmp(ev->name, "Item")) {
                Node *child = xs_readItem(r, ev);
                child->SetParent(dataModel);
            } else if (depth == 0) {
                depth = 1;                 // <roblox>
            } else {
                xs_skipElement(r, ev);     // <External>, <Meta>, ...
            }
        } else if (t == XS_CLOSE) {
            depth--;
        }
    }

    delete ev;
    delete r;
    xsResolve(dataModel);
    return dataModel;
}

#endif // _RBXL_XMLSTREAM_H_
