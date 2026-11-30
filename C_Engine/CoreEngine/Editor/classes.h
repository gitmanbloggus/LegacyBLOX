/*
    The editor's knowledge of the objects that aren't parts: what the Properties
    list shows for each, how each is saved, and what Insert can make. Included
    by editor.h after placeio.h.
*/

#ifndef _EDITOR_CLASSES_H_
#define _EDITOR_CLASSES_H_

enum EditorKind { PK_BOOL, PK_FLOAT, PK_DOUBLE, PK_INT, PK_STRING, PK_CHARS, PK_CHOICE, PK_UDIM2, PK_COLOR };

struct EditorRow {
    const char *label, *name, *type;    // shown as; the file's property; its XML element
    int kind;
    void *value;
    const char *const *choices;
    int count, size;                    // choices; room in a char array
};

static void editorRow(std::vector<EditorRow> &out, const char *label, const char *name, const char *type, int kind,
                      void *value, const char *const *choices = nullptr, int count = 0, int size = 0) {
    EditorRow r = {label, name, type, kind, value, choices, count, size};
    out.push_back(r);
}

static void editorRows(Node *n, std::vector<EditorRow> &out) {
    static const char *const faces[6] = {"Right", "Top", "Back", "Left", "Bottom", "Front"};
    static const char *const meshes[7] = {"Head", "Torso", "Wedge", "Sphere", "Cylinder", "File", "Brick"};
    static const char *const sizes[10] = {"8", "9", "10", "11", "12", "14", "18", "24", "36", "48"};
    static const char *const aligns[3] = {"Left", "Right", "Centre"};
    out.clear();
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n)) {
        editorRow(out, "Disabled", "Disabled", "bool", PK_BOOL, &s->disabled);
    } else if (ValueNode *v = dynamic_cast<ValueNode*>(n)) {
        if (v->kind == VALUE_STRING) editorRow(out, "Value", "Value", "string", PK_STRING, &v->str);
        else if (v->kind == VALUE_NUMBER)
            editorRow(out, "Value", "Value", v->integer ? "int" : "double", PK_DOUBLE, &v->number);
    } else if (LightNode *l = dynamic_cast<LightNode*>(n)) {
        editorRow(out, "On", "Enabled", "bool", PK_BOOL, &l->enabled);
        editorRow(out, "Colour", "Color", "Color3", PK_COLOR, l->color);
        editorRow(out, "Brightness", "Brightness", "float", PK_FLOAT, &l->brightness);
        if (l->kind != LIGHT_DIRECTIONAL) editorRow(out, "Reach", "Range", "float", PK_FLOAT, &l->range);
        if (l->kind == LIGHT_SPOT) editorRow(out, "Angle", "Angle", "float", PK_FLOAT, &l->angle);
        if (l->kind != LIGHT_POINT) editorRow(out, "Shines from", "Face", "token", PK_CHOICE, &l->face, faces, 6);
    } else if (TextNode *t = dynamic_cast<TextNode*>(n)) {
        editorRow(out, "Text", "Text", "string", PK_STRING, &t->text);
    } else if (SoundNode *snd = dynamic_cast<SoundNode*>(n)) {
        editorRow(out, "Sound", "SoundId", "Content", PK_STRING, &snd->soundId);
        editorRow(out, "Volume", "Volume", "float", PK_FLOAT, &snd->volume);
        editorRow(out, "Looped", "Looped", "bool", PK_BOOL, &snd->looped);
    } else if (Decal *d = dynamic_cast<Decal*>(n)) {
        editorRow(out, "Face", "Face", "token", PK_CHOICE, &d->face, faces, 6);
        editorRow(out, "Picture", "Texture", "Content", PK_CHARS, d->texture, nullptr, 0, (int)sizeof(d->texture));
        editorRow(out, "See-through", "Transparency", "float", PK_FLOAT, &d->transparency);
    } else if (Mesh *m = dynamic_cast<Mesh*>(n)) {
        if (m->meshType != MESH_CYLINDER_Y) editorRow(out, "Shape", "MeshType", "token", PK_CHOICE, &m->meshType, meshes, 7);
    } else if (HumanoidNode *h = dynamic_cast<HumanoidNode*>(n)) {
        editorRow(out, "Health", "Health", "float", PK_FLOAT, &h->health);
        editorRow(out, "Max health", "MaxHealth", "float", PK_FLOAT, &h->maxHealth);
        editorRow(out, "Walk speed", "WalkSpeed", "float", PK_FLOAT, &h->walkSpeed);
    } else if (GuiNode *g = dynamic_cast<GuiNode*>(n)) {
        if (g->kind == GUI_SCREEN) return;
        editorRow(out, "Visible", "Visible", "bool", PK_BOOL, &g->visible);
        editorRow(out, "Position", "Position", "UDim2", PK_UDIM2, g->pos);
        editorRow(out, "Size", "Size", "UDim2", PK_UDIM2, g->size);
        editorRow(out, "Back", "BackgroundColor3", "Color3", PK_COLOR, g->back);
        editorRow(out, "See-through", "BackgroundTransparency", "float", PK_FLOAT, &g->backTransparency);
        if (g->kind == GUI_LABEL || g->kind == GUI_BUTTON || g->kind == GUI_TEXTBOX) {
            editorRow(out, "Text", "Text", "string", PK_STRING, &g->text);
            editorRow(out, "Text colour", "TextColor3", "Color3", PK_COLOR, g->ink);
            // (the size is kept in pixels; the choice is turned into them below)
            static int fontChoice;
            for (fontChoice = 0; fontChoice < 9 && atoi(sizes[fontChoice]) < g->fontSize; fontChoice++) {}
            editorRow(out, "Text size", "FontSize", "token", PK_CHOICE, &fontChoice, sizes, 10);
            editorRow(out, "Align", "TextXAlignment", "token", PK_CHOICE, &g->align, aligns, 3);
        } else if (g->kind == GUI_IMAGE || g->kind == GUI_IMAGEBUTTON) {
            editorRow(out, "Picture", "Image", "Content", PK_STRING, &g->image);
        }
    }
}

// The value as it is typed and shown.
static std::string editorShown(const EditorRow &r) {
    char text[128] = "";
    switch (r.kind) {
        case PK_BOOL: return *(bool*)r.value ? "yes" : "no";
        case PK_FLOAT: snprintf(text, sizeof(text), "%.6g", *(float*)r.value); break;
        case PK_DOUBLE: snprintf(text, sizeof(text), "%.14g", *(double*)r.value); break;
        case PK_INT: snprintf(text, sizeof(text), "%d", *(int*)r.value); break;
        case PK_STRING: return *(std::string*)r.value;
        case PK_CHARS: return (const char*)r.value;
        case PK_CHOICE: { int i = *(int*)r.value; return i >= 0 && i < r.count ? r.choices[i] : "?"; }
        case PK_UDIM2: {
            const float *v = (const float*)r.value;
            snprintf(text, sizeof(text), "%.4g, %.4g, %.4g, %.4g", v[0], v[1], v[2], v[3]);
            break;
        }
        case PK_COLOR: {
            const float *v = (const float*)r.value;
            snprintf(text, sizeof(text), "%d, %d, %d", (int)(v[0] * 255 + 0.5f), (int)(v[1] * 255 + 0.5f), (int)(v[2] * 255 + 0.5f));
            break;
        }
    }
    return text;
}

// Take what was typed; false if it isn't a value of that sort (yet).
static bool editorTyped(const EditorRow &r, const std::string &text) {
    float v[4];
    char *end = nullptr;
    switch (r.kind) {
        case PK_FLOAT: case PK_DOUBLE: {
            double d = strtod(text.c_str(), &end);
            if (text.empty() || *end || !(fabs(d) < 1e12)) return false;
            if (r.kind == PK_FLOAT) *(float*)r.value = (float)d;
            else *(double*)r.value = !strcmp(r.type, "int") ? floor(d + 0.5) : d;
            return true;
        }
        case PK_STRING: *(std::string*)r.value = text; return true;
        case PK_CHARS: snprintf((char*)r.value, r.size, "%s", text.c_str()); return true;
        case PK_UDIM2:
            if (sscanf(text.c_str(), "%f , %f , %f , %f", &v[0], &v[1], &v[2], &v[3]) != 4) return false;
            for (int i = 0; i < 4; i++) if (!(fabsf(v[i]) <= 100000.0f)) return false;
            memcpy(r.value, v, 4 * sizeof(float));
            return true;
        case PK_COLOR:
            if (sscanf(text.c_str(), "%f , %f , %f", &v[0], &v[1], &v[2]) != 3) return false;
            for (int i = 0; i < 3; i++) ((float*)r.value)[i] = clamp(v[i] / 255.0f, 0.0f, 1.0f);
            return true;
    }
    return false;
}

// The property as the file has it.
static std::string placeRow(Node *n, const EditorRow &r) {
    if (r.kind == PK_UDIM2) {
        const float *v = (const float*)r.value;
        return placeProp("UDim2", r.name, "<XS>" + placeNumber(v[0]) + "</XS><XO>" + placeNumber(v[1]) + "</XO><YS>" +
                                          placeNumber(v[2]) + "</YS><YO>" + placeNumber(v[3]) + "</YO>");
    }
    if (r.kind == PK_COLOR) {
        const float *v = (const float*)r.value;
        unsigned long packed = 0xFF000000ul | ((unsigned long)(v[0] * 255 + 0.5f) << 16) |
                               ((unsigned long)(v[1] * 255 + 0.5f) << 8) | (unsigned long)(v[2] * 255 + 0.5f);
        char text[24];
        snprintf(text, sizeof(text), "%lu", packed);
        return placeProp("Color3", r.name, text);
    }
    if (r.kind == PK_BOOL) return placeProp("bool", r.name, *(bool*)r.value ? "true" : "false");
    if (r.kind == PK_CHOICE) {
        int i = *(int*)r.value;
        if (!strcmp(r.name, "FontSize")) {      // the object holds pixels
            GuiNode *g = static_cast<GuiNode*>(n);
            static const int pixels[10] = {8, 9, 10, 11, 12, 14, 18, 24, 36, 48};
            for (i = 0; i < 9 && pixels[i] < g->fontSize; i++) {}
        }
        return placeProp("token", r.name, placeWhole(i));
    }
    std::string text = editorShown(r);
    if (!strcmp(r.type, "Content")) return placeProp("Content", r.name, text.empty() ? "<null></null>" : "<url>" + placeText(text) + "</url>");
    return placeProp(r.type, r.name, placeText(text));
}

// What Insert makes besides parts
#define EDITOR_OBJECTS 15
static const char *const editorObjects[EDITOR_OBJECTS] = {
    "Model", "Script", "LocalScript", "StringValue", "IntValue", "Message", "ScreenGui", "Frame", "TextLabel",
    "TextButton", "Tool", "Hint", "SpotLight", "PointLight", "DirectionalLight"};

static const char *const editorObjectNames[EDITOR_OBJECTS] = {
    "Model", "Script", "Local", "Text", "Number", "Message", "Screen", "Frame", "Label", "Button", "Tool", "Hint",
    "Spotlight", "Lamp", "Sunlight"};

static Node *editorMake(const char *type) {
    Node *n = xs_newNodeForClass(type);
    snprintf(n->name, sizeof(n->name), "%s", type);
    if (LightNode *l = dynamic_cast<LightNode*>(n))
        if (l->kind == LIGHT_SPOT) l->face = 4;     // a new spotlight shines down
    if (ScriptNode *s = dynamic_cast<ScriptNode*>(n)) s->source = "";
    if (GuiNode *g = dynamic_cast<GuiNode*>(n)) {
        g->size[1] = g->kind == GUI_FRAME ? 300.0f : 160.0f;
        g->size[3] = g->kind == GUI_FRAME ? 200.0f : 40.0f;
        g->pos[1] = g->pos[3] = 20;
        g->fontSize = 14;
        g->text = g->kind == GUI_LABEL ? "Label" : g->kind == GUI_BUTTON ? "Button" : "";
    }
    return n;
}

static std::string placeOther(Node *n, const std::string &name) {
    if (name == "Name" || dynamic_cast<Part*>(n)) return std::string();
    // A loaded object keeps its own text unless the property was changed
    if (n->raw && !placeEdited.count(std::make_pair((const Node*)n, name))) return std::string();
    std::vector<EditorRow> rows;
    editorRows(n, rows);
    for (size_t i = 0; i < rows.size(); i++) if (name == rows[i].name) return placeRow(n, rows[i]);
    return std::string();
}

static void placeNewNames(Node *n, std::vector<std::string> &names) {
    if (dynamic_cast<Part*>(n)) return;
    std::vector<EditorRow> rows;
    editorRows(n, rows);
    for (size_t i = 0; i < rows.size(); i++)
        if (std::find(names.begin(), names.end(), rows[i].name) == names.end()) names.push_back(rows[i].name);
}

#endif // _EDITOR_CLASSES_H_
