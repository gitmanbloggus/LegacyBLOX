/*
    Draws the player's GUI (made by the place's scripts) under the game's own
    top bar and menus, and passes taps on its buttons back.
*/

#ifndef _APP_GUI_H_
#define _APP_GUI_H_

struct GuiBox { float x, y, w, h; bool button; };
static std::vector<GuiBox> guiBoxes;       // where things were drawn, for telling touches apart
static int guiPressed = -1;

// A touch that belongs to the GUI rather than the camera or the controls
static bool guiTouches(float x, float y) {
    for (size_t i = 0; i < guiBoxes.size(); i++)
        if (uiInside(guiBoxes[i].x, guiBoxes[i].y, guiBoxes[i].w, guiBoxes[i].h, x, y)) return true;
    return false;
}

// Lays out and draws the list; returns the button tapped, or -1.
static int guiDraw(const std::vector<GuiElem> &list, float left, float top, float width, float height, bool taps) {
    float s = uiScale();
    guiBoxes.clear();
    std::vector<GuiBox> at(list.size());
    for (size_t i = 0; i < list.size(); i++) {
        const GuiElem &e = list[i];
        GuiBox in = {left, top, width, height, false};
        if (e.parent >= 0) in = at[e.parent];
        GuiBox &b = at[i];
        b.x = in.x + e.pos[0] * in.w + e.pos[1] * s;
        b.y = in.y + e.pos[2] * in.h + e.pos[3] * s;
        b.w = e.size[0] * in.w + e.size[1] * s;
        b.h = e.size[2] * in.h + e.size[3] * s;
        b.button = e.kind == GUI_BUTTON || e.kind == GUI_IMAGEBUTTON || e.kind == GUI_TOOL || e.kind == GUI_TOOL_ON;
        if (b.button || e.back[3] > 40) guiBoxes.push_back(b);
    }
    // The topmost button under a tap
    int pressed = -1, tapped = -1;
    if (taps)
        for (int i = (int)list.size() - 1; i >= 0 && pressed < 0; i--)
            if (at[i].button && uiInside(at[i].x, at[i].y, at[i].w, at[i].h, ui.pressX, ui.pressY)) pressed = i;
    if (pressed >= 0 && ui.releasedThisFrame && uiInside(at[pressed].x, at[pressed].y, at[pressed].w, at[pressed].h, ui.px, ui.py)) {
        tapped = pressed;
        ui.pointerUsed = true;
    }
    for (size_t i = 0; i < list.size(); i++) {
        const GuiElem &e = list[i];
        const GuiBox &b = at[i];
        if (b.w <= 0 || b.h <= 0) continue;
        bool held = (int)i == pressed && ui.pointerDown;
        if (e.back[3]) {
            int dim = held ? 40 : 0;
            uiRect(b.x, b.y, b.w, b.h, uiRGBA(e.back[0] > dim ? e.back[0] - dim : 0, e.back[1] > dim ? e.back[1] - dim : 0,
                                              e.back[2] > dim ? e.back[2] - dim : 0, e.back[3]));
        } else if (held) {
            uiRect(b.x, b.y, b.w, b.h, uiRGBA(0, 0, 0, 60));
        }
        // Pictures from Roblox's site aren't available: their frame shows where one goes
        if ((e.kind == GUI_IMAGE || e.kind == GUI_IMAGEBUTTON) && e.back[3] < 40)
            uiFrame(b.x, b.y, b.w, b.h, 2 * s, uiRGBA(255, 255, 255, 70));
        if (!e.text.empty() && e.ink[3]) {
            float size = fminf(e.fontSize * s * 1.15f, b.h);
            UiColor ink = uiRGBA(e.ink[0], e.ink[1], e.ink[2], e.ink[3]);
            int align = e.kind == GUI_TOOL || e.kind == GUI_TOOL_ON ? GUI_CENTRE : e.align;
            float tx = align == GUI_LEFT ? b.x + 2 * s : align == GUI_RIGHT ? b.x + b.w - 2 * s : b.x + b.w * 0.5f;
            uiTextFit(tx, b.y + (b.h - size) * 0.5f, size, e.text.c_str(), b.w,
                      ink, align == GUI_LEFT ? UI_LEFT : align == GUI_RIGHT ? UI_RIGHT : UI_CENTER);
        }
    }
    guiPressed = pressed;
    return tapped;
}

#endif // _APP_GUI_H_
