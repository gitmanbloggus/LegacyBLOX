/*
    The editor app's first screen, from the user's sketch: the title and "new
    place" on the left, a scroll bar down the middle, and the places there are
    on the right, two to a row, newest first.

    The editor's places live in the "places" folder, where the game finds them
    too. Opening a place from elsewhere edits a copy made there.
*/

#ifndef _EDITOR_HOME_H_
#define _EDITOR_HOME_H_

#include <time.h>

static struct {
    float scroll = 0, lastY = 0;
    bool naming = false, warned = false;
    UiField name;
    std::string message;
} editorHome;

static std::string editorFolder() {
    std::string folder;
    for (size_t i = 0; i < app.placeDirs.size() && folder.empty(); i++) {
        const std::string &d = app.placeDirs[i];
        if (d.size() > 7 && d.compare(d.size() - 7, 7, "/places") == 0) folder = d;
    }
    if (folder.empty()) {
        folder = (app.placeDirs.empty() ? std::string(".") : app.placeDirs[0]) + "/places";
    }
    // Listed first, so its places win over others with the same name
    app.placeDirs.erase(std::remove(app.placeDirs.begin(), app.placeDirs.end(), folder), app.placeDirs.end());
    app.placeDirs.insert(app.placeDirs.begin(), folder);
    mkdir(folder.c_str(), 0755);
    return folder;
}

// Newest first.
static void editorListPlaces() {
    editorHome.scroll = 0;
    editorFolder();
    appScanPlaces();
    std::stable_sort(app.places.begin(), app.places.end(),
                     [](const PlaceEntry &a, const PlaceEntry &b) { return a.modified > b.modified; });
}

static std::string editorWhen(long t) {
    if ((long)time(nullptr) - t < 7 * 86400) return appWhen(t);
    time_t at = (time_t)t;
    struct tm *d = localtime(&at);
    char text[32];
    snprintf(text, sizeof(text), "%d/%d/%02d", d->tm_mday, d->tm_mon + 1, d->tm_year % 100);
    return text;
}

static void editorStart(const std::string &path) {
    std::string name = path.substr(path.find_last_of('/') + 1);
    name = name.substr(0, name.rfind('.'));
    editorHome.message.clear();
    if (!editorOpen(path, name)) { editorHome.message = "Couldn't open " + name; return; }
    app.screen = SCREEN_EDITOR;
    ui.focus = -1;
}

// A place outside the editor's folder is edited as a copy inside it.
static void editorOpenPlace(const std::string &path) {
    std::string folder = editorFolder(), file = path.substr(path.find_last_of('/') + 1);
    if (path.compare(0, folder.size() + 1, folder + "/") == 0) { editorStart(path); return; }
    std::string stem = file.substr(0, file.rfind('.'));
    std::string copy = folder + "/" + stem + " (edit).rbxl";
    if (access(copy.c_str(), F_OK) != 0 && !editorCopyFile(path, copy)) {
        editorHome.message = "Couldn't make a copy to edit: is the storage full?";
        return;
    }
    editorStart(copy);
}

static Node *editorNode(Node *parent, Node *n, const char *type, const char *name) {
    snprintf(n->type, sizeof(n->type), "%s", type);
    snprintf(n->name, sizeof(n->name), "%s", name);
    n->parent = nullptr;
    n->SetParent(parent);
    return n;
}

// A new place: a baseplate and a spawn.
static void editorNewPlace(const std::string &wanted) {
    std::string name;
    for (size_t i = 0; i < wanted.size(); i++) {
        char c = wanted[i];
        if (isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_' || c == '(' || c == ')') name += c;
    }
    while (!name.empty() && name[name.size() - 1] == ' ') name.erase(name.size() - 1);
    if (name.empty()) name = "My place";
    // A name no place has yet: the game lists places by name
    std::string unique = name, path;
    for (int n = 2; ; n++) {
        path = editorFolder() + "/" + unique + ".rbxl";
        bool taken = access(path.c_str(), F_OK) == 0;
        for (size_t i = 0; i < app.places.size() && !taken; i++)
            taken = strcasecmp(app.places[i].name.c_str(), unique.c_str()) == 0;
        if (!taken) break;
        char number[16];
        snprintf(number, sizeof(number), " %d", n);
        unique = name + number;
    }
    Node root;
    Node *workspace = editorNode(&root, new Node, "Workspace", "Workspace");
    Part *base = static_cast<Part*>(editorNode(workspace, new Part, "Part", "Baseplate"));
    base->scale.x = 256; base->scale.y = 1.2f; base->scale.z = 256;
    base->cf.Y = -0.6f;
    base->color = 37;               // Bright green
    base->locked = true;
    SpawnLocation *spawn = static_cast<SpawnLocation*>(editorNode(workspace, new SpawnLocation, "SpawnLocation", "SpawnLocation"));
    spawn->scale.x = 6; spawn->scale.y = 1.2f; spawn->scale.z = 6;
    spawn->cf.Y = 0.6f;
    spawn->surface[FACE_TOP] = spawn->surface[FACE_BOTTOM] = SURF_SMOOTH;
    editorNode(&root, new Node, "Lighting", "Lighting");
    bool saved = placeSave(&root, path);
    for (size_t i = 0; i < root.children.size(); i++) deleteTree(root.children[i]);
    root.children.clear();
    if (saved) editorStart(path);
    else editorHome.message = "Couldn't save the new place: is the storage full?";
}

// Shown instead of the editor on devices below the requirements.
static bool editorGate() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    const char *refusal = appEditorRefusal();
    // "512 MB" and "1 GB" devices report less: what the system keeps is not counted
    bool low = app.memoryMB > 0 && app.memoryMB < 850;
    if (!refusal && (!low || editorHome.warned)) return true;
    uiText(w * 0.5f, h * 0.3f, 34 * s, refusal ? "This device can't run the editor" : "This device is low on memory",
           UI_TEXT, UI_CENTER);
    uiTextFit(w * 0.5f, h * 0.43f, 22 * s, refusal ? refusal :
              "The editor recommends 1 GB. Large places may be slow or close the app.", w - 40 * s, UI_TEXT_DIM, UI_CENTER);
    if (uiButton(w * 0.5f - 130 * s, h * 0.58f, 260 * s, 60 * s, refusal ? "Quit" : "Continue", false, true)) {
        if (refusal) app.quit = true;
        else editorHome.warned = true;
    }
    return false;
}

// A thick line, for the sketch's arrow.
static void editorLine(float x0, float y0, float x1, float y1, float t, UiColor c) {
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    float nx = -dy / len * t * 0.5f, ny = dx / len * t * 0.5f;
    uiPush(0);
    float p[6][2] = {{x0 + nx, y0 + ny}, {x1 + nx, y1 + ny}, {x1 - nx, y1 - ny},
                     {x0 + nx, y0 + ny}, {x1 - nx, y1 - ny}, {x0 - nx, y0 - ny}};
    for (int i = 0; i < 6; i++) {
        UiVtx v = {p[i][0], p[i][1], 0, 0, {c.r, c.g, c.b, c.a}};
        ui.verts.push_back(v);
    }
    ui.segments.back().count += 6;
}

static void editorHomeScreen() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    glClearColor(0.07f, 0.09f, 0.13f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!editorGate()) return;
    if (editorHome.naming) {
        bool back = ui.keyPressed[UIKEY_BACK] && uiTyping == nullptr;
        float fw = 460 * s, x = w * 0.5f - fw * 0.5f, y = h * 0.16f;
        uiText(w * 0.5f, y, 32 * s, "Name your new place", UI_TEXT, UI_CENTER);
        uiField(x, y + 58 * s, fw, 56 * s, editorHome.name, "name");
        bool create = uiButton(x, y + 130 * s, fw * 0.5f - 6 * s, 56 * s, "Create", false, true) || editorHome.name.entered;
        bool cancel = uiButton(x + fw * 0.5f + 6 * s, y + 130 * s, fw * 0.5f - 6 * s, 56 * s, "Cancel", false, true) || back;
        editorHome.name.entered = false;
        if (create || cancel) {
            appStopTyping();
            editorHome.naming = false;
            if (create) editorNewPlace(editorHome.name.text);
        }
        return;
    }
    float split = w * 0.5f, barW = 26 * s;

    // ---- right: existing places, two to a row ----
    float rx = split + barW + 14 * s, rw = w - rx - 14 * s, top = 58 * s, gap = 14 * s;
    float cardW = (rw - gap) * 0.5f, thumbH = cardW * 0.56f, cardH = thumbH + 52 * s;
    float viewH = h - top, contentH = ((app.places.size() + 1) / 2) * (cardH + gap);
    float room = fmaxf(0, contentH - viewH);
    bool onBar = uiInside(split - 8 * s, 0, barW + 16 * s, h, ui.pressX, ui.pressY);
    if (ui.pointerDown && onBar && room > 0) editorHome.scroll = ui.py / h * contentH - viewH * 0.5f;
    else if (ui.pointerDown && ui.dragged && !ui.pressedThisFrame && ui.pressX > split) editorHome.scroll -= ui.py - editorHome.lastY;
    editorHome.lastY = ui.py;
    editorHome.scroll = fmaxf(0, fminf(editorHome.scroll, room));
    int open = -1;
    for (size_t i = 0; i < app.places.size(); i++) {
        float x = rx + (i % 2) * (cardW + gap), y = top + (i / 2) * (cardH + gap) - editorHome.scroll;
        if (y + cardH < top || y > h) continue;
        PlaceEntry &p = app.places[i];
        // A tap above the list belongs to the heading, whatever has scrolled under it
        float cx = x - 4 * s, cy = y - 4 * s, cw = cardW + 8 * s, ch = cardH + 4 * s;
        if (ui.pressY >= top && uiInside(cx, cy, cw, ch, ui.pressX, ui.pressY) && uiInside(cx, cy, cw, ch, ui.px, ui.py)) {
            if (ui.releasedThisFrame && !ui.dragged) { open = (int)i; if (uiOnActivate) uiOnActivate(); }
            else if (ui.pointerDown && !ui.dragged) uiRect(cx, cy, cw, ch, UI_BUTTON_HOT);
        }
        appPlaceThumb(p, x, y, cardW, thumbH);
        uiTextFit(x, y + thumbH + 6 * s, 20 * s, p.name.c_str(), cardW, UI_TEXT);
        uiTextFit(x, y + thumbH + 29 * s, 16 * s, ("edited " + editorWhen(p.modified)).c_str(), cardW, UI_TEXT_DIM);
    }
    uiRect(split + barW, 0, w - split - barW, top, uiRGBA(18, 23, 33, 255));
    uiText(rx, 14 * s, 28 * s, "Existing places", UI_TEXT);
    if (app.places.empty()) uiText(rx, top + 16 * s, 20 * s, "None yet.", UI_TEXT_DIM);

    // ---- the scroll bar down the middle ----
    uiRect(split, 0, barW, h, uiRGBA(0, 0, 0, 160));
    uiFrame(split, 0, barW, h, 2 * s, uiRGBA(255, 255, 255, 90));
    float bar = room > 0 ? fmaxf(48 * s, h * viewH / contentH) : h;
    uiRect(split + 4 * s, room > 0 ? (h - bar) * editorHome.scroll / room : 0, barW - 8 * s, bar,
           uiRGBA(220, 220, 220, room > 0 ? 220 : 90));

    // ---- left: new place ----
    uiTextFit(20 * s, 16 * s, 34 * s, "LegacyBLOX Editor", split - 40 * s, UI_TEXT);
    float bx = 20 * s, by = 72 * s, bw = split * 0.58f, bh = bw * 0.46f;
    bool create = uiButton(bx, by, bw, bh, "", false, true);
    uiFrame(bx, by, bw, bh, 3 * s, UI_TEXT);
    float cx = bx + bw * 0.5f, cy = by + bh * 0.5f, arm = bh * 0.24f;
    uiRect(cx - arm, cy - 4 * s, arm * 2, 8 * s, UI_TEXT);
    uiRect(cx - 4 * s, cy - arm, 8 * s, arm * 2, UI_TEXT);
    // The arrow from the words up to the box
    float tipX = bx + bw * 0.8f, tipY = by + bh + 8 * s, t = 5 * s;
    editorLine(tipX - 36 * s, tipY + 96 * s, tipX - 14 * s, tipY + 70 * s, t, UI_TEXT);
    editorLine(tipX - 14 * s, tipY + 70 * s, tipX - 2 * s, tipY + 38 * s, t, UI_TEXT);
    editorLine(tipX - 2 * s, tipY + 38 * s, tipX, tipY, t, UI_TEXT);
    editorLine(tipX, tipY, tipX - 28 * s, tipY + 22 * s, t, UI_TEXT);
    editorLine(tipX, tipY, tipX + 24 * s, tipY + 24 * s, t, UI_TEXT);
    uiTextFit(bx, tipY + 108 * s, 26 * s, "Tap here for a", split - 40 * s, UI_TEXT);
    uiTextFit(bx, tipY + 140 * s, 26 * s, "new place", split - 40 * s, UI_TEXT);
    if (!editorHome.message.empty())
        uiTextFit(bx, h - 40 * s, 20 * s, editorHome.message.c_str(), split - 40 * s, uiRGBA(255, 130, 110));

    if (create) {
        editorHome.name.text = "My place";
        editorHome.name.most = 40;
        editorHome.naming = true;
        appType(&editorHome.name);
    } else if (open >= 0) {
        editorOpenPlace(app.places[open].path);
    } else if (ui.keyPressed[UIKEY_BACK]) {
        app.quit = true;
    }
}

#endif // _EDITOR_HOME_H_
