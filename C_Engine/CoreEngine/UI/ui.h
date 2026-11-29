/*
    OpenBLOX engine-drawn UI

    A small immediate-mode UI drawn with OpenGL ES 1.1 vertex arrays, so it
    looks and behaves the same on every platform (N900, PC, Android) without a
    toolkit. Each frame: uiBegin(), call widgets (they draw and return whether
    they were activated), uiEnd() to draw everything in order.

    Input comes from the platform as pointer (mouse / touchscreen) and key
    events. Widgets work with the pointer, and with the keyboard: Up/Down move
    the focus between buttons, Enter activates, Back goes back.

    Coordinates are pixels from the top-left; uiScale() gives a size factor so
    layouts written for a 480-pixel-high screen fit any screen.
*/

#ifndef _UI_H_
#define _UI_H_

#include <math.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#include "font.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum UiKey { UIKEY_NONE, UIKEY_UP, UIKEY_DOWN, UIKEY_LEFT, UIKEY_RIGHT, UIKEY_ENTER, UIKEY_BACK, UIKEY_COUNT };

struct UiColor { unsigned char r, g, b, a; };
static inline UiColor uiRGBA(int r, int g, int b, int a = 255) {
    UiColor c = {(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a};
    return c;
}

// The 2009 client's look: dark translucent panels, grey buttons, white text.
#define UI_PANEL      uiRGBA(0, 0, 0, 150)
#define UI_BUTTON     uiRGBA(90, 90, 90, 220)
#define UI_BUTTON_HOT uiRGBA(130, 130, 130, 235)
#define UI_BUTTON_ON  uiRGBA(40, 110, 200, 235)
#define UI_FOCUS      uiRGBA(255, 210, 60, 255)
#define UI_TEXT       uiRGBA(255, 255, 255, 255)
#define UI_TEXT_DIM   uiRGBA(190, 190, 190, 255)

struct UiVtx {
    float x, y, u, v;
    unsigned char c[4];
};

struct UiSegment {
    GLuint tex;
    size_t first, count;
};

enum UiAlign { UI_LEFT, UI_CENTER, UI_RIGHT };

struct Ui {
    int width = 800, height = 480;
    float lines = 480;              // how many layout units tall the screen is (more on bigger screens)
    UiFont font;

    // Pointer: one at a time (the N900 and the PC have one; Android 1.6 mostly too)
    float px = -1, py = -1;
    bool pointerDown = false;
    bool pressedThisFrame = false, releasedThisFrame = false;
    float pressX = 0, pressY = 0;
    bool pointerUsed = false;       // a widget took this press (so the game ignores it)
    bool dragged = false;           // the pointer moved far since the press: not a tap

    bool keyPressed[UIKEY_COUNT];   // this frame
    int focus = -1;                 // focused widget index, -1 = none (pointer use clears it)
    int widgetIndex = 0;            // counts focusable widgets this frame
    int widgetCount = 0;            // last frame's count, for wrapping

    std::vector<UiVtx> verts;
    std::vector<UiSegment> segments;
};

static Ui ui;

static inline float uiScale() { return ui.height / ui.lines; }

// Tablets have room for more, smaller things: a button is about the same size
// under a finger on any screen. inches: the diagonal, 0 if unknown.
static void uiSetScreen(float inches) {
    ui.lines = inches >= 8.5f ? 800.0f : inches >= 6.5f ? 600.0f : inches >= 4.8f ? 540.0f : 480.0f;
}

// ---- input from the platform ------------------------------------------------

static void uiPointerDown(float x, float y) {
    ui.px = x; ui.py = y;
    ui.pointerDown = true;
    ui.pressedThisFrame = true;
    ui.pressX = x; ui.pressY = y;
    ui.dragged = false;
    ui.focus = -1;
}
static void uiPointerMove(float x, float y) {
    ui.px = x; ui.py = y;
    float dx = x - ui.pressX, dy = y - ui.pressY, lim = 14.0f * uiScale();
    if (ui.pointerDown && dx * dx + dy * dy > lim * lim) ui.dragged = true;
}
static void uiPointerUp(float x, float y) {
    ui.px = x; ui.py = y;
    ui.pointerDown = false;
    ui.releasedThisFrame = true;
}
static void uiKey(UiKey k) {
    if (k > UIKEY_NONE && k < UIKEY_COUNT) ui.keyPressed[k] = true;
}

// ---- drawing ---------------------------------------------------------------

static void uiPush(GLuint tex) {
    if (ui.segments.empty() || ui.segments.back().tex != tex) {
        UiSegment s = {tex, ui.verts.size(), 0};
        ui.segments.push_back(s);
    }
}

static void uiQuad(GLuint tex, float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, UiColor c) {
    uiPush(tex);
    UiVtx q[6] = {
        {x0, y0, u0, v0, {c.r, c.g, c.b, c.a}}, {x1, y0, u1, v0, {c.r, c.g, c.b, c.a}}, {x1, y1, u1, v1, {c.r, c.g, c.b, c.a}},
        {x0, y0, u0, v0, {c.r, c.g, c.b, c.a}}, {x1, y1, u1, v1, {c.r, c.g, c.b, c.a}}, {x0, y1, u0, v1, {c.r, c.g, c.b, c.a}},
    };
    ui.verts.insert(ui.verts.end(), q, q + 6);
    ui.segments.back().count += 6;
}

static void uiRect(float x, float y, float w, float h, UiColor c) {
    uiQuad(0, x, y, x + w, y + h, 0, 0, 0, 0, c);
}

static void uiFrame(float x, float y, float w, float h, float t, UiColor c) {
    uiRect(x, y, w, t, c);
    uiRect(x, y + h - t, w, t, c);
    uiRect(x, y + t, t, h - 2 * t, c);
    uiRect(x + w - t, y + t, t, h - 2 * t, c);
}

static void uiCircle(float cx, float cy, float r, UiColor c) {
    uiPush(0);
    const int segs = 24;
    for (int i = 0; i < segs; i++) {
        float a0 = 2 * (float)M_PI * i / segs, a1 = 2 * (float)M_PI * (i + 1) / segs;
        UiVtx t[3] = {
            {cx, cy, 0, 0, {c.r, c.g, c.b, c.a}},
            {cx + cosf(a0) * r, cy + sinf(a0) * r, 0, 0, {c.r, c.g, c.b, c.a}},
            {cx + cosf(a1) * r, cy + sinf(a1) * r, 0, 0, {c.r, c.g, c.b, c.a}},
        };
        ui.verts.insert(ui.verts.end(), t, t + 3);
        ui.segments.back().count += 3;
    }
}

// Text with its top at y, size = line height in pixels.
static void uiText(float x, float y, float size, const char *s, UiColor c, UiAlign align = UI_LEFT) {
    const UiFont &f = ui.font;
    if (!f.ok) return;
    float w = fontTextWidth(f, s, size);
    if (align == UI_CENTER) x -= w * 0.5f;
    else if (align == UI_RIGHT) x -= w;
    float scale = size / f.cellH;
    float cw = f.cellW * scale, ch = f.cellH * scale;
    for (; *s; s++) {
        unsigned char ch8 = (unsigned char)*s;
        if (ch8 >= 128) ch8 = '?';
        float adv = f.advance[ch8] * scale;
        if (ch8 > ' ') {
            int col = ch8 % 16, row = ch8 / 16;
            float u0 = col * (float)f.cellW / f.texW, v0 = row * (float)f.cellH / f.texH;
            float u1 = u0 + (float)f.cellW / f.texW, v1 = v0 + (float)f.cellH / f.texH;
            float x0 = x + adv * 0.5f - cw * 0.5f;     // glyphs are centred in their cells
            uiQuad(f.tex, x0, y, x0 + cw, y + ch, u0, v0, u1, v1, c);
        }
        x += adv;
    }
}

// Fit text into a width by cutting it and adding "..."
static void uiTextFit(float x, float y, float size, const char *s, float maxW, UiColor c, UiAlign align = UI_LEFT) {
    if (fontTextWidth(ui.font, s, size) <= maxW) { uiText(x, y, size, s, c, align); return; }
    char buf[256];
    size_t n = strlen(s);
    if (n > sizeof(buf) - 4) n = sizeof(buf) - 4;
    while (n > 0) {
        memcpy(buf, s, n);
        strcpy(buf + n, "...");
        if (fontTextWidth(ui.font, buf, size) <= maxW) break;
        n--;
    }
    uiText(x, y, size, buf, c, align);
}

// ---- widgets ---------------------------------------------------------------

static inline bool uiInside(float x, float y, float w, float h, float px, float py) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

// True on the pointer's first frame inside a rectangle (takes the press).
static bool uiPressedIn(float x, float y, float w, float h) {
    if (ui.pressedThisFrame && !ui.pointerUsed && uiInside(x, y, w, h, ui.pressX, ui.pressY)) {
        ui.pointerUsed = true;
        return true;
    }
    return false;
}

static void (*uiOnActivate)() = nullptr;      // a button was used (the click sound)

// A button: activated by a tap/click that starts and ends on it, or Enter when focused.
// loose: a press and release inside the button count even if the finger moved
// in between (for buttons where nothing scrolls; fingers and resistive screens wobble).
static bool uiButton(float x, float y, float w, float h, const char *label, bool on = false, bool loose = false) {
    int index = ui.widgetIndex++;
    bool focused = ui.focus == index;
    bool hot = ui.pointerDown && uiInside(x, y, w, h, ui.pressX, ui.pressY) && uiInside(x, y, w, h, ui.px, ui.py);
    bool activated = false;
    if (ui.releasedThisFrame && (loose || !ui.dragged) && uiInside(x, y, w, h, ui.pressX, ui.pressY) && uiInside(x, y, w, h, ui.px, ui.py)) {
        activated = true;
        ui.pointerUsed = true;
    }
    if (ui.pressedThisFrame && uiInside(x, y, w, h, ui.pressX, ui.pressY)) ui.pointerUsed = true;
    if (focused && ui.keyPressed[UIKEY_ENTER]) activated = true;
    if (activated && uiOnActivate) uiOnActivate();

    uiRect(x, y, w, h, hot ? UI_BUTTON_HOT : (on ? UI_BUTTON_ON : UI_BUTTON));
    if (focused) uiFrame(x, y, w, h, 2 * uiScale(), UI_FOCUS);
    float size = fminf(h * 0.6f, 26 * uiScale());
    uiTextFit(x + w * 0.5f, y + (h - size) * 0.5f, size, label, w - 8 * uiScale(), UI_TEXT, UI_CENTER);
    return activated;
}

// A text field: tap it, then type (appType() starts the typing).
struct UiField {
    std::string text;
    bool entered = false;       // Enter was pressed in it
    bool secret = false;
    int most = 40;
};

static UiField *uiTyping = nullptr;
static void appType(UiField *f);

// True when its text changed since it was last drawn.
static bool uiField(float x, float y, float w, float h, UiField &f, const char *placeholder) {
    float s = uiScale();
    bool on = uiTyping == &f;
    if (uiButton(x, y, w, h, "", on, true)) appType(&f);
    uiRect(x + 2 * s, y + 2 * s, w - 4 * s, h - 4 * s, on ? uiRGBA(255, 255, 255, 235) : uiRGBA(0, 0, 0, 190));
    std::string shown = f.secret ? std::string(f.text.size(), '*') : f.text;
    float size = fminf(h * 0.55f, 24 * s);
    if (on) shown += "_";
    // While typing the end stays in view; otherwise the start is shown
    while (on && fontTextWidth(ui.font, shown.c_str(), size) > w - 20 * s && shown.size() > 1) shown.erase(0, 1);
    if (!on && !shown.empty()) uiTextFit(x + 10 * s, y + (h - size) * 0.5f, size, shown.c_str(), w - 20 * s, UI_TEXT);
    else if (shown.empty()) uiTextFit(x + 10 * s, y + (h - size) * 0.5f, size, placeholder, w - 20 * s, UI_TEXT_DIM);
    else uiText(x + 10 * s, y + (h - size) * 0.5f, size, shown.c_str(), on ? uiRGBA(20, 20, 20) : UI_TEXT);
    static std::map<const UiField*, std::string> before;
    bool changed = before.count(&f) && before[&f] != f.text;
    before[&f] = f.text;
    return changed;
}

// Give the keyboard focus to the first widget when nothing has it.
static void uiFocusFirst() { if (ui.focus < 0) ui.focus = 0; }

static void uiBegin(int width, int height) {
    ui.width = width;
    ui.height = height;
    ui.widgetIndex = 0;
    ui.verts.clear();
    ui.segments.clear();
    // Keyboard focus movement uses last frame's widget count.
    if (ui.widgetCount > 0) {
        if (ui.keyPressed[UIKEY_DOWN]) ui.focus = (ui.focus < 0) ? 0 : (ui.focus + 1) % ui.widgetCount;
        if (ui.keyPressed[UIKEY_UP]) ui.focus = (ui.focus <= 0) ? ui.widgetCount - 1 : ui.focus - 1;
    }
}

// Draw everything queued this frame, then reset the per-frame input.
static void uiEnd() {
    ui.widgetCount = ui.widgetIndex;
    if (ui.focus >= ui.widgetCount) ui.focus = ui.widgetCount - 1;

    if (!ui.verts.empty()) {
        glMatrixMode(GL_PROJECTION);
        glPushMatrix();
        glLoadIdentity();
#ifdef OB_GLES
        glOrthof(0, (float)ui.width, (float)ui.height, 0, -1, 1);
#else
        glOrtho(0, ui.width, ui.height, 0, -1, 1);
#endif
        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
        glLoadIdentity();
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_LIGHTING);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(2, GL_FLOAT, sizeof(UiVtx), &ui.verts[0].x);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(UiVtx), ui.verts[0].c);
        glTexCoordPointer(2, GL_FLOAT, sizeof(UiVtx), &ui.verts[0].u);
        for (size_t i = 0; i < ui.segments.size(); i++) {
            const UiSegment &s = ui.segments[i];
            if (s.tex) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, s.tex);
                glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            } else {
                glDisable(GL_TEXTURE_2D);
                glDisableClientState(GL_TEXTURE_COORD_ARRAY);
            }
            glDrawArrays(GL_TRIANGLES, (GLint)s.first, (GLsizei)s.count);
        }
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_DEPTH_TEST);
#ifdef OB_GLES
        glEnable(GL_CULL_FACE);     // the world relies on back-face culling
#endif
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        glPopMatrix();
    }

    ui.pressedThisFrame = ui.releasedThisFrame = false;
    ui.pointerUsed = false;
    memset(ui.keyPressed, 0, sizeof(ui.keyPressed));
}

#endif // _UI_H_
