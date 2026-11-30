/*
    The place editor, a separate app for 7 inch and larger tablets
    (docs/EDITOR.md): a toolbar along the top, the 3D view, and the Explorer
    above the Properties on the right. home.h is its first screen.

    Parts that change are drawn one by one until the place is opened again.
*/

#ifndef _EDITOR_H_
#define _EDITOR_H_

#include <set>
#include <unistd.h>

#include "placeio.h"
#include "classes.h"

enum EditorTool { EDIT_SELECT, EDIT_MOVE, EDIT_SIZE, EDIT_ROTATE };
enum EditorPopup { POPUP_NONE, POPUP_COLOUR, POPUP_SURFACE, POPUP_INSERT, POPUP_LEAVE, POPUP_BLOCKS, POPUP_PUBLISH };

#define EDIT_TOOLBAR 52.0f      // at 600 lines
#define EDIT_PANEL   270.0f

static struct {
    Node *dataModel = nullptr, *workspace = nullptr, *selected = nullptr;
    std::string path, name, status;
    bool dirty = false, wantPicture = false;
    int tool = EDIT_SELECT, popup = POPUP_NONE, face = -1;     // surface face, -1: all
    float yaw = 30, pitch = 25, distance = 60;
    V3 focus;
    std::vector<Part*> live;        // changed parts, drawn one by one
    std::set<Node*> open;           // expanded in the Explorer
    float treeScroll = 0, propScroll = 0;
    UiField rename;
    Node *renaming = nullptr;
    // An object held in the Explorer, to be dropped into another
    Node *carried = nullptr, *pressed = nullptr;
    double pressedAt = 0;
    UiField values[10];             // the typed properties of the selected object
    Node *valuesOf = nullptr;
    // A part held under a finger in Move mode, and then dragged
    struct Drag {
        Part *part = nullptr;
        bool moving = false;
        int finger = 0;
        float x = 0, y = 0;         // where it was pressed
        double since = 0;
        V3 grab;                    // from the point held to the part's middle
        // Resizing by one of the dots: which face, and where things began
        int axis = -1, side = 0;
        float size = 0, perStudX = 0, perStudY = 0;
        V3 from;
    } drag;
} editor;

#define EDIT_HOLD 0.35          // seconds a finger rests on a part before it can be dragged

static float editorScale() { return uiScale(); }

// The 3D view, in screen pixels from the top left.
static void editorView(float *x, float *y, float *w, float *h) {
    float s = editorScale();
    *x = 0; *y = EDIT_TOOLBAR * s;
    *w = ui.width - EDIT_PANEL * s; *h = ui.height - *y;
}

// A touch that belongs to the camera: in the view, and not on its buttons.
static bool editorTouchesView(float px, float py) {
    float x, y, w, h, s = editorScale();
    editorView(&x, &y, &w, &h);
    if (editor.popup != POPUP_NONE) return false;
    if (editor.tool != EDIT_SELECT && px < 330 * s && py > ui.height - 120 * s) return false;      // the nudge pad
    if (px > x + w - 132 * s && py < y + 58 * s) return false;                  // Publish
    return uiInside(x, y, w, h, px, py);
}

static void editorCollect(Node *n, std::vector<Part*> &out) {
    if (Part *p = dynamic_cast<Part*>(n)) out.push_back(p);
    for (size_t i = 0; i < n->children.size(); i++) editorCollect(n->children[i], out);
}

static void editorClose() {
    if (!editor.dataModel) return;
    gameFreeBuffers();
    float far = batchWorld.drawDistance;
    batchWorld = BatchWorld();
    batchWorld.drawDistance = far;
    collideWorld = CollideWorld();
    physics = PhysicsWorld();
    deleteTree(editor.dataModel);
    editor.dataModel = editor.workspace = editor.selected = editor.renaming = editor.valuesOf = nullptr;
    editor.carried = editor.pressed = nullptr;
    placeEdited.clear();
    editor.drag = decltype(editor.drag)();
    editor.live.clear();
    editor.open.clear();
    gameWorld = nullptr;
}

// Open a place file for editing. `path` is the file that will be saved.
static bool editorOpen(const std::string &path, const std::string &name) {
    editorClose();
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    xsKeepProperties = true;
    Node *dm = parseRBXL(f);
    xsKeepProperties = false;
    fclose(f);
    if (!dm) return false;
    gameInitContent();
    editor.dataModel = dm;
    editor.workspace = findWorkspace(dm);
    if (!editor.workspace) editor.workspace = dm;
    // The places things are kept in, to be dropped into
    static const char *const services[3] = {"ServerStorage", "StarterPack", "EventService"};
    for (int i = 0; i < 3; i++) {
        if (findChildOfType(dm, services[i])) continue;
        Node *service = xs_newNodeForClass(services[i]);
        snprintf(service->name, sizeof(service->name), "%s", services[i]);
        snprintf(service->type, sizeof(service->type), "%s", services[i]);
        service->SetParent(dm);
    }
    editor.carried = editor.pressed = nullptr;
    gameWorld = editor.workspace;
    gameLighting = LightingNode();
    if (LightingNode *l = findLighting(dm)) gameLighting = *l;
    gameLighting.children.clear();
    physics = PhysicsWorld();
    batchBuild(editor.workspace);               // nothing moves in the editor: all of it is static
    editor.path = path;
    editor.name = name;
    editor.status.clear();
    editor.dirty = false;
    editor.tool = EDIT_SELECT;
    editor.popup = POPUP_NONE;
    editor.treeScroll = editor.propScroll = 0;
    editor.open.insert(editor.workspace);
    // Look at where most of the building is: the middle value of the positions,
    // which a few huge or far away parts don't drag off
    std::vector<Part*> parts;
    editorCollect(editor.workspace, parts);
    editor.focus = v3(0, 0, 0);
    float *to = &editor.focus.x;
    for (int k = 0; k < 3 && !parts.empty(); k++) {
        std::vector<float> at(parts.size());
        for (size_t i = 0; i < parts.size(); i++) at[i] = (&parts[i]->cf.X)[k];
        std::nth_element(at.begin(), at.begin() + at.size() / 2, at.end());
        to[k] = at[at.size() / 2];
    }
    editor.distance = 90;
    editor.yaw = 30;
    editor.pitch = 28;
    return true;
}

static bool editorCopyFile(const std::string &from, const std::string &to) {
    FILE *in = fopen(from.c_str(), "rb"), *out = in ? fopen(to.c_str(), "wb") : nullptr;
    bool ok = in && out;
    char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out) ok = fclose(out) == 0 && ok;
    if (!ok) remove(to.c_str());
    return ok;
}

static bool editorSave() {
    bool ok = placeSave(editor.dataModel, editor.path);
    editor.status = ok ? "Saved" : "Couldn't save: is the storage full?";
    if (ok) { editor.dirty = false; editor.wantPicture = true; }
    return ok;
}

// A part is about to change, or is new: stop drawing it from the baked world.
static void editorTouch(Part *p) {
    editor.dirty = true;
    editor.status.clear();
    if (!gameInWorld(p) || p->simulated) return;
    batchHidePart(p);
    p->simulated = true;                    // (the saved file has no such property)
    editor.live.push_back(p);
}

static void editorForget(Node *n) {
    if (Part *p = dynamic_cast<Part*>(n)) {
        batchHidePart(p);
        editor.live.erase(std::remove(editor.live.begin(), editor.live.end(), p), editor.live.end());
    }
    for (size_t i = 0; i < n->children.size(); i++) editorForget(n->children[i]);
}

static void editorFresh(Node *n) {
    if (Part *p = dynamic_cast<Part*>(n)) {
        p->simulated = false;               // clones copy it from their original
        editorTouch(p);
    }
    for (size_t i = 0; i < n->children.size(); i++) editorFresh(n->children[i]);
}

static void editorDelete() {
    Node *n = editor.selected;
    if (!n || !n->parent || n->parent == editor.dataModel) return;      // services stay
    editorForget(n);
    editor.selected = n->parent;
    n->Reparent(nullptr);                   // kept in memory until the place is closed
    editor.dirty = true;
}

static void editorDuplicate() {
    Node *n = editor.selected;
    if (!n || !n->parent || n->parent == editor.dataModel) return;
    Node *c = cloneTree(n);
    c->SetParent(n->parent);
    if (Part *p = dynamic_cast<Part*>(c)) p->cf.Y += fabsf(p->scale.y);
    editorFresh(c);
    editor.selected = c;
    editor.dirty = true;
}

// The nearest part along a ray, with the distance to it.
static Part *editorPick(V3 origin, V3 dir, float *distance, const Part *skip = nullptr) {
    std::vector<Part*> parts;
    editorCollect(editor.workspace, parts);
    float best = 5000;
    Part *hit = nullptr;
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i] == skip || parts[i]->transparency >= 1.0f) continue;
        CollideShape shape;
        collideShapeFromPart(shape, parts[i], parts[i]->cf);
        float d = collideRayShape(shape, origin, dir, best);
        if (d >= 0 && d < best) { best = d; hit = parts[i]; }
    }
    *distance = best;
    return hit;
}

static void editorInsert(int shape, bool spawn) {
    Part *p = spawn ? new SpawnLocation : new Part;
    const char *type = spawn ? "SpawnLocation" : shape == SHAPE_WEDGE ? "WedgePart" : "Part";
    snprintf(p->type, sizeof(p->type), "%s", type);
    snprintf(p->name, sizeof(p->name), "%s", spawn ? "SpawnLocation" : shape == SHAPE_BALL ? "Ball" :
             shape == SHAPE_CYLINDER ? "Cylinder" : shape == SHAPE_WEDGE ? "Wedge" : "Part");
    p->parent = nullptr;
    p->shape = shape;
    p->anchored = true;
    p->scale.x = spawn ? 6.0f : shape == SHAPE_BALL ? 4.0f : 4.0f;
    p->scale.y = shape == SHAPE_BALL ? 4.0f : shape == SHAPE_CYLINDER || shape == SHAPE_WEDGE ? 2.0f : 1.2f;
    p->scale.z = shape == SHAPE_BALL ? 4.0f : spawn ? 6.0f : 2.0f;
    // On whatever is in the middle of the view, on the stud grid
    V3 at = editor.focus, dir = v3norm(v3sub(player.camTarget, player.camEye));
    float distance;
    if (editorPick(player.camEye, dir, &distance)) {
        at = v3add(player.camEye, v3mul(dir, distance));
        float lo[3], hi[3];
        Part *under = editorPick(player.camEye, dir, &distance);
        partBounds(under, lo, hi);
        if (at.y > hi[1] - 0.3f) at.y = hi[1] - 0.05f;      // sitting on its top
    }
    p->cf.X = roundf(at.x); p->cf.Y = at.y + p->scale.y * 0.5f; p->cf.Z = roundf(at.z);
    if (shape == SHAPE_BALL || spawn) p->surface[FACE_TOP] = p->surface[FACE_BOTTOM] = SURF_SMOOTH;
    p->SetParent(editor.workspace);
    editorFresh(p);
    editor.selected = p;
}

// The parts that move together with a part: all of a character, else itself.
static void editorWith(Part *p, std::vector<Part*> &out) {
    out.clear();
    if (p->parent && p->parent != editor.workspace && findChildOfType(p->parent, "Humanoid")) editorCollect(p->parent, out);
    else out.push_back(p);
}

static void editorShift(Part *p, float dx, float dy, float dz) {
    std::vector<Part*> all;
    editorWith(p, all);
    for (size_t i = 0; i < all.size(); i++) {
        editorTouch(all[i]);
        all[i]->cf.X += dx; all[i]->cf.Y += dy; all[i]->cf.Z += dz;
    }
}

// Turn a part a quarter about a world axis (0: X, 1: Y, 2: Z).
static void editorRotate(Part *p, int axis, int way) {
    float m[3][3] = {{p->cf.R00, p->cf.R01, p->cf.R02}, {p->cf.R10, p->cf.R11, p->cf.R12}, {p->cf.R20, p->cf.R21, p->cf.R22}};
    int a = (axis + 1) % 3, b = (axis + 2) % 3;
    for (int c = 0; c < 3; c++) {
        float u = m[a][c], v = m[b][c];
        m[a][c] = way > 0 ? -v : v;
        m[b][c] = way > 0 ? u : -u;
    }
    float *to = &p->cf.R00;
    for (int i = 0; i < 9; i++) to[i] = m[i / 3][i % 3];
}

static void editorNudge(int axis, int way) {
    Part *p = dynamic_cast<Part*>(editor.selected);
    // A selected model (a character just inserted, say) moves as a whole
    if (!p && editor.tool == EDIT_MOVE && editor.selected && !strcmp(editor.selected->type, "Model")) {
        std::vector<Part*> all;
        editorCollect(editor.selected, all);
        for (size_t i = 0; i < all.size(); i++) {
            editorTouch(all[i]);
            (&all[i]->cf.X)[axis] += way;
        }
        if (!all.empty()) return;
    }
    if (!p || p->locked) { editor.status = p ? "That part is locked" : "Select a part first"; return; }
    editorTouch(p);
    if (editor.tool == EDIT_MOVE) {
        editorShift(p, axis == 0 ? (float)way : 0, axis == 1 ? (float)way : 0, axis == 2 ? (float)way : 0);
    } else if (editor.tool == EDIT_SIZE) {
        float *c = axis == 0 ? &p->scale.x : axis == 1 ? &p->scale.y : &p->scale.z;
        float step = axis == 1 && (*c + way * 0.4f) < 2 ? 0.4f : 1.0f;     // plates and bricks: 0.4 steps
        *c = fminf(fmaxf(*c + way * step, axis == 1 ? 0.4f : 1.0f), 512.0f);
    } else if (editor.tool == EDIT_ROTATE) {
        editorRotate(p, axis, way);
    }
}

static void blocksOpen(Node *script);                 // blockui.h

// A new object that isn't a part, inside the selected object (GUI objects go to
// StarterGui unless something that holds them is selected).
static void editorInsertObject(const char *type) {
    Node *n = editorMake(type), *in = editor.selected ? editor.selected : editor.workspace;
    if (GuiNode *g = dynamic_cast<GuiNode*>(n)) {
        GuiNode *holder = dynamic_cast<GuiNode*>(in);
        if (!holder || g->kind == GUI_SCREEN) {
            Node *starter = findChildOfType(editor.dataModel, "StarterGui");
            if (!starter) { starter = editorMake("StarterGui"); starter->SetParent(editor.dataModel); }
            in = starter;
            if (g->kind != GUI_SCREEN) {
                for (size_t i = 0; i < starter->children.size() && in == starter; i++)
                    if (!strcmp(starter->children[i]->type, "ScreenGui")) in = starter->children[i];
                if (in == starter) { Node *screen = editorMake("ScreenGui"); screen->SetParent(starter); in = screen; }
            }
        }
    }
    // A tool goes where players are given it from, with a handle to hold
    if (!strcmp(type, "Tool")) {
        Node *pack = findChildOfType(editor.dataModel, "StarterPack");
        if (pack && (in == editor.workspace || !editor.selected)) in = pack;
        Part *handle = new Part;
        snprintf(handle->name, sizeof(handle->name), "Handle");
        snprintf(handle->type, sizeof(handle->type), "Part");
        handle->parent = nullptr;
        handle->scale.x = 1; handle->scale.y = 0.8f; handle->scale.z = 4;
        handle->color = 199;
        handle->surface[FACE_TOP] = handle->surface[FACE_BOTTOM] = SURF_SMOOTH;
        handle->SetParent(n);
    }
    n->SetParent(in);
    if (gameInWorld(n)) editorFresh(n);
    for (Node *p = in; p; p = p->parent) editor.open.insert(p);
    editor.selected = n;
    editor.propScroll = 0;
    editor.dirty = true;
    editor.status.clear();
    if (dynamic_cast<ScriptNode*>(n)) {
        blocksOpen(n);
        editor.popup = POPUP_BLOCKS;
    }
}

// The direction into the world through a point of the screen.
static V3 editorRay(float px, float py) {
    float x, y, w, h;
    editorView(&x, &y, &w, &h);
    V3 fwd = v3norm(v3sub(player.camTarget, player.camEye));
    V3 right = v3norm(v3cross(fwd, v3(0, 1, 0))), up = v3cross(right, fwd);
    float t = tanf(APP_FOV * 0.5f * (float)M_PI / 180.0f);
    float sx = ((px - x) / w * 2 - 1) * t * w / h, sy = (1 - (py - y) / h * 2) * t;
    return v3norm(v3add(fwd, v3add(v3mul(right, sx), v3mul(up, sy))));
}

static void editorSelect(Node *p) {
    editor.selected = p;
    editor.propScroll = 0;
    // Show it in the Explorer
    for (Node *n = p ? p->parent : nullptr; n; n = n->parent) editor.open.insert(n);
}

// The part under a point of the screen.
static void editorTap(float px, float py) {
    float distance;
    editorSelect(editorPick(player.camEye, editorRay(px, py), &distance));
}

// A new character that scripts can walk, standing where the view looks.
static void editorInsertCharacter() {
    V3 at = editor.focus, dir = v3norm(v3sub(player.camTarget, player.camEye));
    float distance;
    if (editorPick(player.camEye, dir, &distance)) at = v3add(player.camEye, v3mul(dir, distance));
    Node *model = editorMake("Model");
    snprintf(model->name, sizeof(model->name), "NPC");
    for (int i = 0; i < 6; i++) {
        Part *q = new Part;
        snprintf(q->name, sizeof(q->name), "%s", gameBody[i].name);
        snprintf(q->type, sizeof(q->type), "Part");
        q->parent = nullptr;
        q->scale.x = gameBody[i].size[0]; q->scale.y = gameBody[i].size[1]; q->scale.z = gameBody[i].size[2];
        q->color = gameBody[i].color;
        q->anchored = true;
        q->surface[FACE_TOP] = q->surface[FACE_BOTTOM] = SURF_SMOOTH;
        gamePosePart(q, i, v3(roundf(at.x), at.y, roundf(at.z)), editor.yaw + 180);
        q->SetParent(model);
    }
    Node *h = editorMake("Humanoid");
    h->SetParent(model);
    model->SetParent(editor.workspace);
    editorFresh(model);
    editorSelect(model);
    editor.dirty = true;
}

// ---- dragging a part ----------------------------------------------------------------

static void editorDragEnd() {
    if (editor.drag.moving) editor.status.clear();
    editor.drag.part = nullptr;
    editor.drag.moving = false;
    editor.drag.axis = -1;
}

static bool editorDragging(int finger) { return editor.drag.moving && editor.drag.finger == finger; }

// ---- the resize dots ----------------------------------------------------------------

// Where a point of the world is on the screen; false behind the camera.
static bool editorProject(V3 at, float *px, float *py) {
    float x, y, w, h;
    editorView(&x, &y, &w, &h);
    V3 fwd = v3norm(v3sub(player.camTarget, player.camEye));
    V3 right = v3norm(v3cross(fwd, v3(0, 1, 0))), up = v3cross(right, fwd), d = v3sub(at, player.camEye);
    float z = v3dot(d, fwd), t = tanf(APP_FOV * 0.5f * (float)M_PI / 180.0f);
    if (z < 0.5f) return false;
    *px = x + (v3dot(d, right) / z / (t * w / h) + 1) * 0.5f * w;
    *py = y + (1 - v3dot(d, up) / z / t) * 0.5f * h;
    return true;
}

static V3 editorPartAxis(const Part *p, int a) {
    const float *m = &p->cf.R00;
    return v3(m[a], m[3 + a], m[6 + a]);
}

// The dot on one face: a little way out from its middle, so thin parts' dots
// don't lie on top of each other. False if it isn't on the view.
static bool editorHandle(const Part *p, int axis, int side, float *px, float *py) {
    float half = fabsf((&p->scale.x)[axis]) * 0.5f;
    V3 centre = v3(p->cf.X, p->cf.Y, p->cf.Z), out = v3mul(editorPartAxis(p, axis), (float)side);
    V3 face = v3add(centre, v3mul(out, half));
    // A steady distance on the screen, whatever the zoom
    float reach = v3len(v3sub(face, player.camEye)) * 0.07f;
    float x, y, w, h;
    editorView(&x, &y, &w, &h);
    return editorProject(v3add(face, v3mul(out, reach)), px, py) && uiInside(x, y, w, h, *px, *py);
}

static Part *editorSizing() {
    Part *p = editor.tool == EDIT_SIZE ? dynamic_cast<Part*>(editor.selected) : nullptr;
    return p && gameInWorld(p) ? p : nullptr;
}

static void editorDrawHandles() {
    Part *p = editorSizing();
    float s = editorScale();
    static const unsigned char colour[3][3] = {{230, 60, 60}, {60, 190, 70}, {60, 120, 230}};
    for (int axis = 0; p && !p->locked && axis < 3; axis++)
        for (int side = -1; side <= 1; side += 2) {
            float x, y;
            if (!editorHandle(p, axis, side, &x, &y)) continue;
            bool held = editor.drag.axis == axis && editor.drag.side == side;
            uiCircle(x, y, (held ? 17 : 13) * s, uiRGBA(255, 255, 255, 235));
            uiCircle(x, y, (held ? 13 : 9) * s, uiRGBA(colour[axis][0], colour[axis][1], colour[axis][2]));
        }
}

// A finger on a dot takes hold of that face. The nearest, if several are close.
static bool editorGrabHandle(int finger, float px, float py) {
    Part *p = editorSizing();
    if (!p) return false;
    float best = 30 * editorScale(), hx = 0, hy = 0;
    int axis = -1, side = 0;
    for (int a = 0; a < 3; a++)
        for (int d = -1; d <= 1; d += 2) {
            float x, y;
            if (editorHandle(p, a, d, &x, &y) && hypotf(x - px, y - py) < best) {
                best = hypotf(x - px, y - py);
                axis = a; side = d; hx = x; hy = y;
            }
        }
    if (axis < 0) return false;
    if (p->locked) { editor.status = "That part is locked"; return false; }
    editor.drag.part = p;
    editor.drag.moving = true;
    editor.drag.finger = finger;
    editor.drag.x = px; editor.drag.y = py;
    editor.drag.axis = axis; editor.drag.side = side;
    editor.drag.size = (&p->scale.x)[axis];
    editor.drag.from = v3(p->cf.X, p->cf.Y, p->cf.Z);
    // How far the dot goes on the screen for each stud the face moves out
    V3 centre = editor.drag.from, out = v3mul(editorPartAxis(p, axis), (float)side);
    V3 face = v3add(centre, v3mul(out, fabsf(editor.drag.size) * 0.5f));
    float ax, ay, bx, by;
    editor.drag.perStudX = editor.drag.perStudY = 0;
    if (editorProject(face, &ax, &ay) && editorProject(v3add(face, out), &bx, &by)) {
        editor.drag.perStudX = bx - ax;
        editor.drag.perStudY = by - ay;
    }
    // Pointing almost straight at the camera: dragging up makes it longer
    float least = 4 * editorScale();
    if (hypotf(editor.drag.perStudX, editor.drag.perStudY) < least) { editor.drag.perStudX = 0; editor.drag.perStudY = -least * 3; }
    return true;
}

// The held face follows the finger, whole studs at a time (thin parts in 0.4
// steps upwards); the opposite face stays where it is.
static void editorResizeTo(float px, float py) {
    Part *p = editor.drag.part;
    int axis = editor.drag.axis;
    float ux = editor.drag.perStudX, uy = editor.drag.perStudY;
    float studs = ((px - editor.drag.x) * ux + (py - editor.drag.y) * uy) / (ux * ux + uy * uy);
    float size = editor.drag.size + studs;
    float step = axis == 1 && size < 2 ? 0.4f : 1.0f;
    size = clamp(floorf(size / step + 0.5f) * step, axis == 1 ? 0.4f : 1.0f, 512.0f);
    if (fabsf(size - (&p->scale.x)[axis]) < 0.001f) return;
    editorTouch(p);
    (&p->scale.x)[axis] = size;
    V3 at = v3add(editor.drag.from, v3mul(editorPartAxis(p, axis), editor.drag.side * (size - editor.drag.size) * 0.5f));
    p->cf.X = at.x; p->cf.Y = at.y; p->cf.Z = at.z;
}

// A finger came down on the view: in Move mode it may be about to drag a part.
static void editorPress(int finger, float px, float py) {
    editorDragEnd();
    if (editorGrabHandle(finger, px, py)) return;
    if (editor.tool != EDIT_MOVE) return;
    float distance;
    V3 dir = editorRay(px, py);
    Part *p = editorPick(player.camEye, dir, &distance);
    if (!p) return;
    editor.drag.part = p;
    editor.drag.finger = finger;
    editor.drag.x = px; editor.drag.y = py;
    editor.drag.since = platformTime();
    editor.drag.grab = v3sub(v3(p->cf.X, p->cf.Y, p->cf.Z), v3add(player.camEye, v3mul(dir, distance)));
}

// Each frame: a finger that has rested long enough picks its part up.
static void editorHold() {
    if (!editor.drag.part || editor.drag.moving || platformTime() - editor.drag.since < EDIT_HOLD) return;
    if (editor.drag.part->locked) {
        editor.status = "That part is locked";
        editorDragEnd();
        return;
    }
    editor.drag.moving = true;
    editorSelect(editor.drag.part);
    editor.status = "Drag to move it";
}

// The held part follows the finger: it rests against whatever surface is under
// it, on the stud grid; over empty sky it moves level.
static void editorDragTo(float px, float py) {
    Part *p = editor.drag.part;
    if (!p || !editor.drag.moving) return;
    if (editor.drag.axis >= 0) { editorResizeTo(px, py); return; }
    // Half its size along each world axis, however it is turned
    float r[3][3] = {{p->cf.R00, p->cf.R01, p->cf.R02}, {p->cf.R10, p->cf.R11, p->cf.R12}, {p->cf.R20, p->cf.R21, p->cf.R22}};
    float half[3];
    for (int a = 0; a < 3; a++)
        half[a] = (fabsf(r[a][0] * p->scale.x) + fabsf(r[a][1] * p->scale.y) + fabsf(r[a][2] * p->scale.z)) * 0.5f;
    V3 dir = editorRay(px, py), eye = player.camEye;
    float distance, at[3] = {p->cf.X, p->cf.Y, p->cf.Z};
    const float *grab = &editor.drag.grab.x;
    std::vector<Part*> with;
    editorWith(p, with);
    Part *under = editorPick(eye, dir, &distance, p);
    for (int i = 0; i < 8 && under && std::find(with.begin(), with.end(), under) != with.end(); i++) {
        float more;
        V3 past = v3add(eye, v3mul(dir, distance + 0.05f));
        under = editorPick(past, dir, &more, under);
        distance += more + 0.05f;
    }
    if (under && std::find(with.begin(), with.end(), under) != with.end()) return;
    V3 point = v3add(eye, v3mul(dir, distance));
    int normal = -1;            // the world axis the surface faces along
    float way = 1;
    if (under) {
        // The face of the part under the finger that the point is on
        float m[3][3] = {{under->cf.R00, under->cf.R01, under->cf.R02}, {under->cf.R10, under->cf.R11, under->cf.R12},
                         {under->cf.R20, under->cf.R21, under->cf.R22}};
        float rel[3] = {point.x - under->cf.X, point.y - under->cf.Y, point.z - under->cf.Z};
        float size[3] = {under->scale.x, under->scale.y, under->scale.z};
        int face = 0;
        float nearest = 1e9f, side = 1;
        for (int a = 0; a < 3; a++) {
            float local = m[0][a] * rel[0] + m[1][a] * rel[1] + m[2][a] * rel[2];
            float gap = fabsf(fabsf(size[a]) * 0.5f - fabsf(local));
            if (gap < nearest) { nearest = gap; face = a; side = local < 0 ? -1.0f : 1.0f; }
        }
        for (int a = 0; a < 3; a++)
            if (normal < 0 || fabsf(m[a][face]) > fabsf(m[normal][face])) normal = a;
        way = m[normal][face] * side < 0 ? -1.0f : 1.0f;
    } else {
        // Level with where it is now
        float plane = at[1] - grab[1];
        if (fabsf(dir.y) < 0.02f) return;
        distance = (plane - eye.y) / dir.y;
        if (distance <= 0 || distance > 2000) return;
        point = v3add(eye, v3mul(dir, distance));
    }
    const float *hit = &point.x;
    for (int a = 0; a < 3; a++) {
        if (a == normal) at[a] = floorf((hit[a] + way * half[a]) * 100 + 0.5f) / 100;
        else if (under || a != 1) {
            float step = a == 1 ? 0.4f : 1.0f;
            float offset = fmaxf(-half[a], fminf(half[a], grab[a]));
            // Edges, not middles, line up with the studs
            at[a] = floorf((hit[a] + offset - half[a]) / step + 0.5f) * step + half[a];
        }
    }
    if (at[0] == p->cf.X && at[1] == p->cf.Y && at[2] == p->cf.Z) return;
    editorShift(p, at[0] - p->cf.X, at[1] - p->cf.Y, at[2] - p->cf.Z);
}

// ---- drawing ------------------------------------------------------------------------

static void editorCamera(float yawDelta, float pitchDelta, float zoom, float panX, float panY) {
    editor.yaw = fmodf(editor.yaw + yawDelta, 360.0f);
    editor.pitch = clamp(editor.pitch + pitchDelta, -85.0f, 85.0f);
    editor.distance = clamp(editor.distance * (1 + zoom * 0.02f), 6.0f, 800.0f);
    float yaw = editor.yaw * (float)M_PI / 180.0f, pitch = editor.pitch * (float)M_PI / 180.0f;
    V3 back = v3(-sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch));
    V3 right = v3norm(v3cross(v3mul(back, -1), v3(0, 1, 0)));
    // Dragging moves over the ground, the world following the finger; with the
    // view held level, up and down move the camera up and down instead
    float per = editor.distance * 0.0022f / editorScale();
    V3 move = v3mul(right, -panX * per);
    if (fabsf(editor.pitch) < 8) move.y += panY * per;
    else move = v3add(move, v3mul(v3(sinf(yaw), 0, cosf(yaw)), panY * per / fmaxf(fabsf(sinf(pitch)), 0.7f)));
    editor.focus = v3add(editor.focus, move);
    player.camTarget = editor.focus;
    player.camEye = v3add(editor.focus, v3mul(back, editor.distance));
    camera_x = -player.camEye.x; camera_y = -player.camEye.y; camera_z = -player.camEye.z;
}

static void editorRender() {
    float x, y, w, h;
    editorView(&x, &y, &w, &h);
    glViewport((int)x, ui.height - (int)(y + h), (int)w, (int)h);
    glClearColor(0.5f, 0.6f, 0.8f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    platformPerspective(APP_FOV, w / h, 0.5f, 2048.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    platformLookAt(player.camEye.x, player.camEye.y, player.camEye.z,
                   player.camTarget.x, player.camTarget.y, player.camTarget.z, 0, 1, 0);
    float eye[3] = {player.camEye.x, player.camEye.y, player.camEye.z};
    gameApplyLights();
    batchDrawOpaque(eye);
    drawPartsBatched(editor.live);
    if (renderSky) skyDraw(eye);
    batchDrawTransparent();
    if (Part *p = dynamic_cast<Part*>(editor.selected)) {
        if (gameInWorld(p)) {
            // A see-through blue box around the selection
            float size[3] = {fabsf(p->scale.x) + 0.3f, fabsf(p->scale.y) + 0.3f, fabsf(p->scale.z) + 0.3f}, off[3] = {0, 0, 0};
            unsigned char rgba[4] = {40, 140, 255, 90};
            glDisable(GL_DEPTH_TEST);           // seen even from behind other parts
            drawShapeAt(VIS_BOX, size, off, xformFromCFrame(p->cf), rgba);
            glEnable(GL_DEPTH_TEST);
        }
    }
    glViewport(0, 0, ui.width, ui.height);
}

static bool editorButton(float &x, float w, const char *label, bool on = false) {
    float s = editorScale();
    bool tapped = uiButton(x * s, 6 * s, w * s, 40 * s, "", on, true);
    uiTextFit((x + w * 0.5f) * s, 17 * s, 17 * s, label, (w - 4) * s, UI_TEXT, UI_CENTER);
    x += w + 4;
    return tapped;
}

#include "blockui.h"
#include "publish.h"

// Move an object, with all it holds, into another. False if it can't go there.
static bool editorMoveInto(Node *n, Node *target) {
    if (!n || !target || !n->parent || n->parent == editor.dataModel || target == editor.dataModel) return false;
    for (Node *p = target; p; p = p->parent) if (p == n) return false;
    if (n->parent == target) return false;
    if (gameInWorld(n)) editorForget(n);
    n->Reparent(target);
    if (gameInWorld(n)) editorFresh(n);
    for (Node *p = target; p; p = p->parent) editor.open.insert(p);
    editor.selected = n;
    editor.dirty = true;
    editor.status.clear();
    return true;
}

static void editorExplorer(float x, float y, float w, float h) {
    float s = editorScale(), row = 30 * s;
    std::vector<std::pair<Node*, int> > rows;
    std::vector<std::pair<Node*, int> > stack;
    for (size_t i = editor.dataModel->children.size(); i > 0; i--) stack.push_back(std::make_pair(editor.dataModel->children[i - 1], 0));
    while (!stack.empty()) {
        std::pair<Node*, int> at = stack.back();
        stack.pop_back();
        rows.push_back(at);
        if (editor.open.count(at.first))
            for (size_t i = at.first->children.size(); i > 0; i--)
                stack.push_back(std::make_pair(at.first->children[i - 1], at.second + 1));
    }
    // Holding a finger still on a name picks the object up
    if (!ui.pointerDown) editor.pressed = nullptr;
    if (editor.pressed && !editor.carried && ui.dragged) editor.pressed = nullptr;     // that is scrolling
    if (editor.pressed && !editor.carried && platformTime() - editor.pressedAt > 0.4) {
        if (editor.pressed->parent && editor.pressed->parent != editor.dataModel) {
            editor.carried = editor.selected = editor.pressed;
            editor.status = "Drag it onto the object to put it in";
        }
        editor.pressed = nullptr;
    }
    Node *over = nullptr;
    if (editor.carried) {
        // Near the top or bottom the list moves along
        float most = fmaxf(0, rows.size() * row - h);
        // (only right at the edge, so the end rows can still be dropped on)
        if (ui.py < y + 6 * s) editor.treeScroll = fmaxf(0, editor.treeScroll - 7 * s);
        if (ui.py > y + h - 6 * s) editor.treeScroll = fminf(most, editor.treeScroll + 7 * s);
        int at = (int)floorf((ui.py - y + editor.treeScroll) / row);
        if (uiInside(x, y, w, h, ui.px, ui.py) && at >= 0 && at < (int)rows.size()) over = rows[at].first;
    } else {
        browseScroll(x, y, w, h, rows.size() * row, editor.treeScroll);
    }
    size_t first = (size_t)(editor.treeScroll / row);
    for (size_t i = first; i < rows.size(); i++) {
        float ry = y + i * row - editor.treeScroll;
        if (ry < y - 1) continue;
        if (ry + row > y + h + 1) break;
        Node *n = rows[i].first;
        float ix = x + (4 + (rows[i].second > 8 ? 8 : rows[i].second) * 14) * s;
        bool has = !n->children.empty(), isOpen = editor.open.count(n) != 0;
        if (has && uiButton(ix, ry + 2 * s, 28 * s, row - 4 * s, isOpen ? "-" : "+")) {
            if (isOpen) editor.open.erase(n);
            else editor.open.insert(n);
        }
        float nx = ix + 44 * s;
        UiColor sort = dynamic_cast<Part*>(n) ? uiRGBA(150, 170, 190) : dynamic_cast<ScriptNode*>(n) ? uiRGBA(240, 200, 60) :
                       dynamic_cast<ValueNode*>(n) ? uiRGBA(90, 200, 110) : dynamic_cast<GuiNode*>(n) ? uiRGBA(180, 120, 230) :
                       !strcmp(n->type, "Model") ? uiRGBA(230, 130, 70) : uiRGBA(100, 110, 130);
        uiRect(ix + 32 * s, ry + 10 * s, 10 * s, 10 * s, sort);
        if (n == editor.selected) uiRect(nx, ry, x + w - 22 * s - nx, row, uiRGBA(40, 110, 200, 200));
        if (n == over && n != editor.carried) uiRect(x, ry, w - 22 * s, row, uiRGBA(240, 200, 60, 130));
        bool onName = uiInside(nx, ry, x + w - 22 * s - nx, row, ui.pressX, ui.pressY) && editor.popup == POPUP_NONE;
        if (ui.pressedThisFrame && onName) { editor.pressed = n; editor.pressedAt = platformTime(); }
        if (ui.releasedThisFrame && !ui.dragged && onName && !editor.carried) {
            editor.selected = n;
            editor.propScroll = 0;
        }
        uiTextFit(nx + 4 * s, ry + 6 * s, 17 * s, n->name[0] ? n->name : n->type, x + w - 28 * s - nx, UI_TEXT);
    }
    if (editor.carried) {
        Node *held = editor.carried;
        uiTextFit(ui.px - 90 * s, ui.py - 34 * s, 20 * s, held->name[0] ? held->name : held->type, 180 * s,
                  uiRGBA(255, 215, 90));
        if (!ui.pointerDown) {
            editor.carried = nullptr;
            editor.status.clear();
            if (over && over != held && !editorMoveInto(held, over)) editor.status = "It can't go in there";
        }
    }
}

static void editorProperties(float x, float y, float w, float h) {
    float s = editorScale(), row = 34 * s, lx = x + 8 * s, vx = x + 100 * s, vw = w - 126 * s;
    Node *n = editor.selected;
    if (!n) { uiText(lx, y + 8 * s, 17 * s, "Nothing selected", UI_TEXT_DIM); return; }
    Part *p = dynamic_cast<Part*>(n);
    std::vector<EditorRow> rows;
    if (!p) editorRows(n, rows);
    ScriptNode *script = dynamic_cast<ScriptNode*>(n);
    int count = p ? 9 : 2 + (int)rows.size() + (script ? 2 : 0);
    browseScroll(x, y, w, h, count * row, editor.propScroll);
    float ry = y - editor.propScroll;
    int i = 0;
    // Whole rows only
    auto line = [&](const char *label) -> float {
        float at = ry + i++ * row;
        if (at < y - 1 || at + row > y + h + 1) return -1;
        uiText(lx, at + 8 * s, 17 * s, label, UI_TEXT_DIM);
        return at;
    };
    float at;
    if ((at = line("Class")) >= 0) uiTextFit(vx, at + 8 * s, 17 * s, n->type, vw, UI_TEXT);
    if ((at = line("Name")) >= 0) {
        if (editor.renaming != n) { editor.renaming = n; editor.rename.text = n->name; editor.rename.most = 48; }
        uiField(vx, at + 2 * s, vw, row - 4 * s, editor.rename, "name");
        if (uiTyping == &editor.rename && editor.rename.text != n->name) {
            snprintf(n->name, sizeof(n->name), "%s", editor.rename.text.c_str());
            placeEdited.insert(std::make_pair((const Node*)n, std::string("Name")));
            editor.dirty = true;
        } else if (uiTyping != &editor.rename) {
            editor.rename.text = n->name;
        }
    }
    char text[96];
    if (!p) {
        bool fresh = editor.valuesOf != n;
        editor.valuesOf = n;
        for (size_t k = 0; k < rows.size() && k < 10; k++) {
            const EditorRow &r = rows[k];
            UiField &field = editor.values[k];
            if (fresh && uiTyping == &field) appStopTyping();
            if (uiTyping != &field) { field.text = editorShown(r); field.most = 200; }
            if ((at = line(r.label)) < 0) continue;
            bool changed = false;
            if (r.kind == PK_BOOL) {
                bool *v = (bool*)r.value;
                if (uiButton(vx, at + 2 * s, vw, row - 4 * s, *v ? "yes" : "no", *v)) { *v = !*v; changed = true; }
            } else if (r.kind == PK_CHOICE) {
                if (uiButton(vx, at + 2 * s, vw, row - 4 * s, editorShown(r).c_str())) {
                    int next = (*(int*)r.value + 1) % r.count;
                    *(int*)r.value = next;
                    if (!strcmp(r.name, "FontSize")) static_cast<GuiNode*>(n)->fontSize = atoi(r.choices[next]);
                    changed = true;
                }
            } else {
                uiField(vx, at + 2 * s, vw, row - 4 * s, field, r.label);
                if (uiTyping == &field && field.text != editorShown(r)) changed = editorTyped(r, field.text);
            }
            if (changed) {
                placeEdited.insert(std::make_pair((const Node*)n, std::string(r.name)));
                editor.dirty = true;
                editor.status.clear();
            }
        }
        if (script && (at = line("Script")) >= 0 &&
            uiButton(vx, at + 2 * s, vw, row - 4 * s, script->source.empty() || blockIsBlocks(script->source) ? "Edit blocks" : "View code", true) &&
            editor.popup == POPUP_NONE) {
            blocksOpen(n);
            editor.popup = POPUP_BLOCKS;
        }
        if (script && (at = line("Lines")) >= 0) {
            snprintf(text, sizeof(text), "%d", script->source.empty() ? 0 :
                     (int)std::count(script->source.begin(), script->source.end(), '\n') + 1);
            uiText(vx, at + 8 * s, 17 * s, text, UI_TEXT);
        }
        return;
    }
    if ((at = line("Position")) >= 0) {
        snprintf(text, sizeof(text), "%.6g, %.6g, %.6g", p->cf.X, p->cf.Y, p->cf.Z);
        uiTextFit(vx, at + 8 * s, 17 * s, text, vw, UI_TEXT);
    }
    if ((at = line("Size")) >= 0) {
        snprintf(text, sizeof(text), "%.6g, %.6g, %.6g", p->scale.x, p->scale.y, p->scale.z);
        uiTextFit(vx, at + 8 * s, 17 * s, text, vw, UI_TEXT);
    }
    if ((at = line("Colour")) >= 0) {
        unsigned char c[4];
        brickColorRGBA(p->color, 0, c);
        if (uiButton(vx, at + 2 * s, vw, row - 4 * s, "")) editor.popup = POPUP_COLOUR;
        uiRect(vx + 4 * s, at + 6 * s, vw - 8 * s, row - 12 * s, uiRGBA(c[0], c[1], c[2]));
    }
    if ((at = line("See-through")) >= 0) {
        snprintf(text, sizeof(text), "%d%%", (int)(p->transparency * 100 + 0.5f));
        uiText(vx + vw * 0.5f, at + 8 * s, 17 * s, text, UI_TEXT, UI_CENTER);
        float step = 0;
        if (uiButton(vx, at + 2 * s, 36 * s, row - 4 * s, "-")) step = -0.25f;
        if (uiButton(vx + vw - 36 * s, at + 2 * s, 36 * s, row - 4 * s, "+")) step = 0.25f;
        if (step != 0) { editorTouch(p); p->transparency = clamp(p->transparency + step, 0.0f, 1.0f); }
    }
    struct Toggle { const char *label; bool *value; } toggles[3] = {{"Anchored", &p->anchored}, {"Collides", &p->canCollide}, {"Locked", &p->locked}};
    for (int k = 0; k < 3; k++)
        if ((at = line(toggles[k].label)) >= 0 && uiButton(vx, at + 2 * s, vw, row - 4 * s, *toggles[k].value ? "yes" : "no", *toggles[k].value)) {
            editorTouch(p);
            *toggles[k].value = !*toggles[k].value;
        }
}

static void editorPopups() {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height;
    if (editor.popup == POPUP_NONE || editor.popup == POPUP_LEAVE) return;
    float pw = 520 * s, ph = (editor.popup == POPUP_INSERT ? 508 : 330) * s, x = (w - pw) * 0.5f, y = 62 * s;
    uiRect(x, y, pw, ph, uiRGBA(15, 20, 30, 245));
    Part *p = dynamic_cast<Part*>(editor.selected);
    bool done = uiButton(x + pw - 110 * s, y + ph - 50 * s, 100 * s, 40 * s, "Close", false, true);
    if (editor.popup == POPUP_INSERT) {
        uiText(x + 12 * s, y + 12 * s, 22 * s, "Insert", UI_TEXT);
        static const char *what[5] = {"Brick", "Ball", "Cylinder", "Wedge", "Spawn"};
        static const int shapes[5] = {SHAPE_BLOCK, SHAPE_BALL, SHAPE_CYLINDER, SHAPE_WEDGE, SHAPE_BLOCK};
        for (int i = 0; i < 5; i++)
            if (uiButton(x + 12 * s + (i % 3) * 166 * s, y + 60 * s + (i / 3) * 72 * s, 160 * s, 64 * s, what[i], false, true)) {
                editorInsert(shapes[i], i == 4);
                done = true;
            }
        if (uiButton(x + 12 * s + 2 * 166 * s, y + 132 * s, 160 * s, 64 * s, "Character", false, true)) {
            editorInsertCharacter();
            done = true;
        }
        uiText(x + 12 * s, y + 208 * s, 17 * s, "Objects go inside what is selected", UI_TEXT_DIM);
        for (int i = 0; i < EDITOR_OBJECTS; i++)
            if (uiButton(x + 12 * s + (i % 4) * 124 * s, y + 232 * s + (i / 4) * 54 * s, 118 * s, 48 * s, editorObjectNames[i], false, true)) {
                editor.popup = POPUP_NONE;
                editorInsertObject(editorObjects[i]);
                return;
            }
    } else if (!p) {
        uiText(x + 12 * s, y + 12 * s, 22 * s, "Select a part first", UI_TEXT);
    } else if (editor.popup == POPUP_COLOUR) {
        uiText(x + 12 * s, y + 12 * s, 22 * s, "Colour", UI_TEXT);
        for (int i = 0; i < 32; i++) {
            float cx = x + 12 * s + (i % 8) * 62 * s, cy = y + 48 * s + (i / 8) * 56 * s;
            unsigned char c[4];
            brickColorRGBA(avatarPalette[i], 0, c);
            if (uiButton(cx, cy, 58 * s, 52 * s, "", p->color == avatarPalette[i], true)) {
                editorTouch(p);
                p->color = avatarPalette[i];
                done = true;
            }
            uiRect(cx + 5 * s, cy + 5 * s, 48 * s, 42 * s, uiRGBA(c[0], c[1], c[2]));
        }
    } else {
        uiText(x + 12 * s, y + 12 * s, 22 * s, "Surface", UI_TEXT);
        static const char *faces[7] = {"All", "Right", "Top", "Back", "Left", "Bottom", "Front"};
        for (int i = 0; i < 7; i++)
            if (uiButton(x + 12 * s + (i % 4) * 124 * s, y + 52 * s + (i / 4) * 50 * s, 118 * s, 44 * s, faces[i], editor.face == i - 1, true))
                editor.face = i - 1;
        static const char *kinds[5] = {"Smooth", "Studs", "Inlet", "Weld", "Glue"};
        static const int values[5] = {SURF_SMOOTH, SURF_STUDS, SURF_INLET, SURF_WELD, SURF_GLUE};
        for (int i = 0; i < 5; i++)
            if (uiButton(x + 12 * s + (i % 3) * 166 * s, y + 170 * s + (i / 3) * 50 * s, 160 * s, 44 * s, kinds[i], false, true)) {
                editorTouch(p);
                for (int f = 0; f < 6; f++)
                    if (editor.face < 0 || editor.face == f) p->surface[f] = values[i];
            }
    }
    if (done || ui.keyPressed[UIKEY_BACK]) editor.popup = POPUP_NONE;
}

// The whole editor interface. Returns 1 to leave, 2 to play-test.
static int editorUi() {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height;
    if (editor.popup == POPUP_PUBLISH) {
        if (!publishScreen()) {
            appStopTyping();
            netClose();
            editor.popup = POPUP_NONE;
        }
        return 0;
    }
    if (editor.popup == POPUP_BLOCKS) {
        if (!blocksScreen()) {
            appStopTyping();
            editor.popup = POPUP_NONE;
        }
        return 0;
    }
    float vx, vy, vw, vh;
    editorView(&vx, &vy, &vw, &vh);
    // While a GUI object is selected, the screen GUI as players will see it
    for (Node *n = editor.selected; n; n = n->parent) {
        if (strcmp(n->type, "StarterGui")) continue;
        std::vector<GuiElem> list;
        guiFlatten(n, list);
        guiDraw(list, vx, vy, vw, vh, false);
        break;
    }
    int result = 0;
    bool busy = editor.popup != POPUP_NONE;
    if (!busy) editorDrawHandles();

    // ---- right: Explorer above Properties ----
    float px = w - EDIT_PANEL * s, pw = EDIT_PANEL * s, half = (h - vy) * 0.52f;
    uiRect(px, vy, pw, h - vy, uiRGBA(24, 28, 38, 255));
    uiRect(px, vy, pw, 26 * s, uiRGBA(40, 52, 74, 255));
    uiText(px + 8 * s, vy + 4 * s, 18 * s, "Explorer", UI_TEXT);
    editorExplorer(px, vy + 26 * s, pw, half - 26 * s);
    uiRect(px, vy + half, pw, 26 * s, uiRGBA(40, 52, 74, 255));
    uiText(px + 8 * s, vy + half + 4 * s, 18 * s, "Properties", UI_TEXT);
    editorProperties(px, vy + half + 26 * s, pw, h - vy - half - 26 * s);

    // ---- the view's own controls ----
    if (editor.tool != EDIT_SELECT && !busy) {
        static const char *axis[3] = {"X", "Y", "Z"};
        float by = h - 108 * s;
        uiRect(6 * s, by - 6 * s, 318 * s, 108 * s, uiRGBA(0, 0, 0, 120));
        for (int a = 0; a < 3; a++) {
            char minus[8], plus[8];
            snprintf(minus, sizeof(minus), "%s -", axis[a]);
            snprintf(plus, sizeof(plus), "%s +", axis[a]);
            if (uiButton(12 * s + a * 104 * s, by, 98 * s, 46 * s, plus, false, true)) editorNudge(a, 1);
            if (uiButton(12 * s + a * 104 * s, by + 50 * s, 98 * s, 46 * s, minus, false, true)) editorNudge(a, -1);
        }
    }
    uiTextFit(vx + 8 * s, vy + 6 * s, 17 * s, (editor.name + (editor.dirty ? " *" : "")).c_str(), vw * 0.6f, UI_TEXT);
    if (!editor.status.empty()) uiText(vx + 8 * s, vy + 28 * s, 17 * s, editor.status.c_str(), uiRGBA(255, 215, 90));

    if (!busy && uiButton(vx + vw - 126 * s, vy + 8 * s, 118 * s, 44 * s, "Publish", false, true)) publishOpen();

    // ---- the toolbar ----
    uiRect(0, 0, w, vy, uiRGBA(16, 24, 40, 255));
    float x = 6;
    if (editorButton(x, 62, "Back")) { if (editor.dirty) editor.popup = POPUP_LEAVE; else result = 1; }
    x += 8;
    static const char *tools[4] = {"Select", "Move", "Resize", "Rotate"};
    for (int t = 0; t < 4; t++) if (editorButton(x, 66, tools[t], editor.tool == t)) editor.tool = t;
    x += 8;
    if (editorButton(x, 62, "Copy")) editorDuplicate();
    if (editorButton(x, 62, "Delete")) editorDelete();
    x += 8;
    // Colour and surface (the material applier), with Insert beside them
    if (editorButton(x, 66, "Colour", editor.popup == POPUP_COLOUR)) editor.popup = editor.popup == POPUP_COLOUR ? POPUP_NONE : POPUP_COLOUR;
    if (editorButton(x, 72, "Surface", editor.popup == POPUP_SURFACE)) editor.popup = editor.popup == POPUP_SURFACE ? POPUP_NONE : POPUP_SURFACE;
    if (editorButton(x, 62, "Insert", editor.popup == POPUP_INSERT)) editor.popup = editor.popup == POPUP_INSERT ? POPUP_NONE : POPUP_INSERT;
    float rx = ui.width / s - 140;
    if (editorButton(rx, 62, "Save", editor.dirty)) editorSave();
    if (browsePlayButton(rx * s, 6 * s, 66 * s, 40 * s) && (!editor.dirty || editorSave())) result = 2;

    editorPopups();
    if (editor.popup == POPUP_LEAVE) {
        uiRect(0, 0, w, h, uiRGBA(0, 0, 0, 160));
        uiText(w * 0.5f, h * 0.34f, 30 * s, "Save your changes?", UI_TEXT, UI_CENTER);
        float bw = 180 * s, by = h * 0.5f;
        if (uiButton(w * 0.5f - bw * 1.5f - 10 * s, by, bw, 54 * s, "Save", false, true)) { if (editorSave()) result = 1; editor.popup = POPUP_NONE; }
        if (uiButton(w * 0.5f - bw * 0.5f, by, bw, 54 * s, "Discard", false, true)) { result = 1; editor.popup = POPUP_NONE; }
        if (uiButton(w * 0.5f + bw * 0.5f + 10 * s, by, bw, 54 * s, "Cancel", false, true) || ui.keyPressed[UIKEY_BACK]) editor.popup = POPUP_NONE;
    } else if (!busy && ui.keyPressed[UIKEY_BACK] && uiTyping == nullptr) {
        if (editor.dirty) editor.popup = POPUP_LEAVE;
        else result = 1;
    }
    return result;
}

#endif // _EDITOR_H_
