/*
    In the game: the top bar (after Roblox's 2016 CoreGui) with menu, chat and
    backpack buttons, your name, health and the player list; chat; the building
    tools, touch controls and messages; and the pause menu.
*/

#ifndef _HUD_H_
#define _HUD_H_

#define HUD_CHAT_SHOWN   6
#define HUD_CHAT_FADE    12.0     // seconds a message stays on screen while the chat is closed
#define HUD_LIST_ROWS    8

enum MenuTab { MENU_PLAYERS, MENU_SETTINGS, MENU_HELP };
enum MenuAsk { ASK_NOTHING, ASK_RESET, ASK_LEAVE };

// ---- chat ------------------------------------------------------------------------------

static void hudChatOpen() {
    if (app.chatOpen) return;
    memset(app.keys, 0, sizeof(app.keys));      // typing must not walk the character
    app.chatOpen = true;
    app.chatLine.clear();
}

static void hudChatClose() {
    app.chatOpen = false;
    app.chatLine.clear();
}

static void hudChatType(char c) {
    if (c >= 32 && c < 127 && app.chatLine.size() < CHAT_MAX) app.chatLine += c;
}

static void hudChatSend() {
    std::string text = app.chatLine;
    hudChatClose();
    if (text.find_first_not_of(' ') == std::string::npos) return;
    if (app.online) {
        netSendChat(text);                      // it comes back from the server for everyone
    } else {
        chatAdd(gamePlayerName, text);
#ifdef OB_SCRIPTS
        if (PlayerNode *p = gameLocalPlayer) fireEventString(p, EV_CHATTED, text.c_str());
#endif
    }
}

static void hudChat(float top) {
    float s = uiScale(), w = (float)ui.width, x = 8 * s, lw = w * 0.56f, line = 22 * s;
    double now = platformTime();
    size_t first = chatLines.size() > HUD_CHAT_SHOWN ? chatLines.size() - HUD_CHAT_SHOWN : 0;
    while (!app.chatOpen && first < chatLines.size() && now - chatLines[first].time > HUD_CHAT_FADE) first++;
    float y = top + 6 * s;
    if (first < chatLines.size())
        uiRect(x - 4 * s, y - 3 * s, lw, (chatLines.size() - first) * line + 6 * s, uiRGBA(0, 0, 0, app.chatOpen ? 150 : 100));
    for (size_t i = first; i < chatLines.size(); i++, y += line) {
        const ChatLine &c = chatLines[i];
        std::string who = c.name.empty() ? std::string() : c.name + ": ";
        uiText(x, y, 18 * s, who.c_str(), uiRGBA(255, 215, 90));
        float nw = fontTextWidth(ui.font, who.c_str(), 18 * s);
        uiTextFit(x + nw, y, 18 * s, c.text.c_str(), lw - nw - 10 * s, c.name.empty() ? UI_TEXT_DIM : UI_TEXT);
    }
    if (!app.chatOpen) return;
    y += 8 * s;
    uiRect(x - 4 * s, y, lw - 104 * s, 44 * s, uiRGBA(255, 255, 255, 235));
    std::string typed = app.chatLine + "_";
    // Keep the end of a long line in view
    while (fontTextWidth(ui.font, typed.c_str(), 22 * s) > lw - 124 * s && typed.size() > 1) typed.erase(0, 1);
    uiText(x + 6 * s, y + 11 * s, 22 * s, typed.c_str(), uiRGBA(20, 20, 20));
    if (uiButton(x + lw - 104 * s, y, 100 * s, 44 * s, "Send", false, true)) hudChatSend();
}

// ---- the top bar ------------------------------------------------------------------------

// A bar button: its place, whether it was tapped; the caller draws the icon.
static bool hudBarButton(float x, bool on) {
    float s = uiScale(), bw = 56 * s, bh = HUD_BAR * s;
    bool hot = ui.pointerDown && uiInside(x, 0, bw, bh, ui.pressX, ui.pressY);
    bool tapped = ui.releasedThisFrame && uiInside(x, 0, bw, bh, ui.pressX, ui.pressY) && uiInside(x, 0, bw, bh, ui.px, ui.py);
    if (hot || on) uiRect(x, 0, bw, bh, uiRGBA(255, 255, 255, hot ? 70 : 40));
    return tapped;
}

static void hudMenuOpen(int tab) {
    hudChatClose();
    app.screen = SCREEN_MENU;
    app.menuTab = tab;
    app.menuAsk = ASK_NOTHING;
    app.menuScroll = 0;
    ui.focus = -1;
}

static void hudHealthBar(float x, float y, float w, float h, float part) {
    uiRect(x, y, w, h, uiRGBA(60, 20, 20, 220));
    int red = part > 0.5f ? (int)(255 * (1 - part) * 2) : 255, green = part > 0.5f ? 200 : (int)(400 * part);
    uiRect(x, y, w * part, h, uiRGBA(red, green, 40));
}

static std::vector<GuiElem> hudGui;          // the place's screen GUI, this frame

static void hudTopBar() {
    float s = uiScale(), w = (float)ui.width, bar = HUD_BAR * s;
    uiRect(0, 0, w, bar, uiRGBA(0, 0, 0, 125));
    UiColor icon = uiRGBA(255, 255, 255, 235);
    // Menu: three lines
    if (hudBarButton(0, false)) { hudMenuOpen(MENU_PLAYERS); return; }
    for (int i = 0; i < 3; i++) uiRect(15 * s, (11 + 8 * i) * s, 26 * s, 4 * s, icon);
    // Chat: a speech bubble
    if (hudBarButton(60 * s, app.chatOpen)) { if (app.chatOpen) hudChatClose(); else hudChatOpen(); }
    uiRect(74 * s, 9 * s, 28 * s, 18 * s, icon);
    uiRect(77 * s, 27 * s, 8 * s, 6 * s, icon);
    for (int i = 0; i < 3; i++) uiRect((79 + 7 * i) * s, 16 * s, 4 * s, 4 * s, uiRGBA(40, 40, 40));
    // Backpack: shows or hides the tools
    bool tools = false;
    for (size_t k = 0; k < hudGui.size(); k++) tools |= hudGui[k].kind == GUI_TOOL || hudGui[k].kind == GUI_TOOL_ON;
    if (tools) {
        if (hudBarButton(120 * s, app.showTools)) app.showTools = !app.showTools;
        uiFrame(141 * s, 6 * s, 14 * s, 9 * s, 3 * s, icon);
        uiRect(135 * s, 12 * s, 26 * s, 22 * s, icon);
        uiRect(140 * s, 22 * s, 16 * s, 3 * s, uiRGBA(40, 40, 40));
    }

    // Right: your name and health; then everyone, when online
    float lw = 180 * s, x = w - lw - 6 * s;
    float health = 1;
    if (gameHumanoid && gameHumanoid->maxHealth > 0) health = clamp(gameHumanoid->health / gameHumanoid->maxHealth, 0.0f, 1.0f);
    bool hurt = health < 0.999f;
    uiTextFit(w - 12 * s, (hurt ? 5 : 10) * s, 20 * s, app.online ? net.name.c_str() : gamePlayerName, lw, UI_TEXT, UI_RIGHT);
    if (hurt) hudHealthBar(w - 12 * s - 140 * s, 29 * s, 140 * s, 6 * s, health);
    // (a place with a leaderboard shows the players itself)
    bool board = false;
    for (size_t i = 0; i < hudGui.size(); i++) board |= hudGui[i].kind == GUI_BOARD;
    if (app.online && app.showList && !board) {
        float row = 22 * s, y = bar + 4 * s;
        int total = (int)net.players.size() + 1, shown = total < HUD_LIST_ROWS ? total : HUD_LIST_ROWS;
        for (int i = 0; i < shown; i++) {
            const char *name = i == 0 ? net.name.c_str() : net.players[i - 1].name.c_str();
            uiRect(x, y + i * row, lw, row - 2 * s, uiRGBA(0, 0, 0, i == 0 ? 130 : 95));
            uiTextFit(x + 8 * s, y + i * row + 1 * s, 17 * s, name, lw - 16 * s, i == 0 ? UI_FOCUS : UI_TEXT);
        }
        char text[64];
        if (total > shown) snprintf(text, sizeof(text), "+%d more   %d ms", total - shown, net.ping);
        else snprintf(text, sizeof(text), "%d ms", net.ping);
        uiText(w - 12 * s, y + shown * row, 14 * s, text, UI_TEXT_DIM, UI_RIGHT);
    }
    // Tapping the name shows or hides the list
    if (app.online && ui.releasedThisFrame && uiInside(x, 0, lw, bar, ui.pressX, ui.pressY)) app.showList = !app.showList;
}

// ---- the HUD ----------------------------------------------------------------------------

static void appHud() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height, bar = HUD_BAR * s;
    HudLayout l = hudLayout();
    if (ui.keyPressed[UIKEY_BACK]) {
        if (app.chatOpen) hudChatClose();
        else { hudMenuOpen(MENU_PLAYERS); return; }
    }
    // Red at the edges when hurt
    double now = platformTime();
    if (gameHumanoid) {
        if (gameHumanoid->health < app.lastHealth - 0.5f) app.hurtAt = now;
        app.lastHealth = gameHumanoid->health;
    }
    if (now - app.hurtAt < 0.4) {
        UiColor red = uiRGBA(200, 20, 20, (int)(150 * (1 - (now - app.hurtAt) / 0.4)));
        uiFrame(0, 0, w, h, 18 * s, red);
    }
    // Messages and hints that scripts put in Workspace (2007 style)
    if (gameWorld) {
        for (size_t i = 0; i < gameWorld->children.size(); i++) {
            TextNode *t = dynamic_cast<TextNode*>(gameWorld->children[i]);
            if (!t || t->text.empty()) continue;
            if (!strcmp(t->type, "Hint")) {
                uiRect(0, bar, w, 28 * s, uiRGBA(0, 0, 0, 150));
                uiTextFit(w * 0.5f, bar + 3 * s, 20 * s, t->text.c_str(), w - 20 * s, UI_TEXT, UI_CENTER);
            } else {
                uiRect(0, h * 0.35f, w, h * 0.2f, uiRGBA(0, 0, 0, 150));
                uiTextFit(w * 0.5f, h * 0.45f - 14 * s, 28 * s, t->text.c_str(), w - 40 * s, UI_TEXT, UI_CENTER);
            }
        }
    }
    // The place's own screen GUI, under the top bar and the menus
    {
        std::vector<GuiElem> &mine = hudGui;
        mine.clear();
        if (app.online) mine = net.gui;
#ifdef OB_SCRIPTS
        else guiFlatten(gamePlayerGui(), mine);
#endif
        // The tool in hand: a building tool, or a scripted one that takes taps
        app.tool = 0;
        app.holding = false;
        for (size_t i = mine.size(); i-- > 0;) {
            if (mine[i].kind == GUI_TOOL_ON) { app.holding = true; app.tool = mine[i].align <= TOOL_MOVE ? mine[i].align : 0; }
            if (!app.showTools && (mine[i].kind == GUI_TOOL || mine[i].kind == GUI_TOOL_ON)) mine.erase(mine.begin() + i);
        }
        if (app.tool != TOOL_MOVE) gameHeldPart = nullptr;
        player.holding = app.holding && !app.tool;
        int tapped = guiDraw(mine, 0, bar, w, h - bar, !app.chatOpen);
        if (tapped >= 0) {
            if (app.online) netSendClick(tapped);
#ifdef OB_SCRIPTS
            else {
                scriptScreenW = w / s; scriptScreenH = (h - bar) / s;
                if (mine[tapped].kind == GUI_TOOL || mine[tapped].kind == GUI_TOOL_ON) gameToggleTool(gamePlayerGui()->parent, mine[tapped].node);
                else scriptClick(mine[tapped].node);
            }
#endif
            soundClick();
        }
    }
    hudTopBar();
    if (app.screen != SCREEN_GAME) return;
    if (app.settings.showFps) {
        char t[32];
        snprintf(t, sizeof(t), "%.0f fps", app.fps);
        uiText(w * 0.5f, 10 * s, 20 * s, t, UI_TEXT, UI_CENTER);
    }
    if (app.online && !onlineNotice.empty() && now < onlineNoticeUntil)
        uiText(w * 0.5f, bar + 34 * s, 20 * s, onlineNotice.c_str(), UI_TEXT, UI_CENTER);
    hudChat(bar);
#ifdef OB_SCRIPTS
    if (app.tool) {
        const char *hint = app.tool == TOOL_HAMMER ? "Tap a brick to break it" : app.tool == TOOL_CLONE ? "Tap a brick to copy it" :
                           gameHeldPart || (net.selfFlags & NET_SELF_HOLDING) ? "Tap where to put it" : "Tap a brick to pick it up";
        uiText(w * 0.5f, ui.height - 78 * s, 18 * s, hint, UI_TEXT, UI_CENTER);
    }
#endif
    if (!app.settings.touchControls) return;

    // Fingers were given their roles in appTouch(); here the stick is read and drawn.
    float r = l.stickR, cx = l.stickX, cy = l.stickY;
    float kx = cx, ky = cy;
    app.stickJump = false;
    if (app.stickActive) {
        float dx = app.stickPX - cx, dy = app.stickPY - cy, len = sqrtf(dx * dx + dy * dy);
        app.stickJump = app.settings.singleTouchStick && dy < -r * 1.25f;   // pushed past the top of the ring
        if (len > r) { dx *= r / len; dy *= r / len; }
        // Single-touch: a small dead zone so walking straight doesn't also turn
        app.stickX = (app.settings.singleTouchStick && fabsf(dx) < r * 0.15f) ? 0 : dx / r;
        app.stickY = dy / r;
        kx = cx + dx; ky = cy + dy;
    }
    uiCircle(cx, cy, r, uiRGBA(0, 0, 0, 90));
    if (app.settings.singleTouchStick) {
        // Jump marker above the ring
        float my = cy - r * 1.25f;
        UiColor mc = app.stickJump ? uiRGBA(255, 210, 60, 230) : uiRGBA(255, 255, 255, 120);
        uiPush(0);
        UiVtx tri[3] = {{cx, my - 14 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}},
                        {cx - 14 * s, my + 4 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}},
                        {cx + 14 * s, my + 4 * s, 0, 0, {mc.r, mc.g, mc.b, mc.a}}};
        ui.verts.insert(ui.verts.end(), tri, tri + 3);
        ui.segments.back().count += 3;
    }
    uiCircle(kx, ky, r * 0.45f, uiRGBA(255, 255, 255, app.stickActive ? 170 : 110));
    uiCircle(l.jumpX, l.jumpY, l.jumpR, uiRGBA(0, 0, 0, app.jumpTouch ? 150 : 90));
    uiText(l.jumpX, l.jumpY - 13 * s, 24 * s, "Jump", UI_TEXT, UI_CENTER);
    // Zoom in and out (hold)
    for (int i = 0; i < 2; i++) {
        float zy = i ? l.zoomOutY : l.zoomInY;
        uiCircle(l.zoomX, zy, l.zoomR, uiRGBA(0, 0, 0, app.zoomTouch == (i ? 1 : -1) ? 150 : 90));
        uiRect(l.zoomX - 11 * s, zy - 2 * s, 22 * s, 4 * s, uiRGBA(255, 255, 255, 220));
        if (!i) uiRect(l.zoomX - 2 * s, zy - 11 * s, 4 * s, 22 * s, uiRGBA(255, 255, 255, 220));
    }
}

// ---- the pause menu ----------------------------------------------------------------------

static void hudResetCharacter() {
    if (app.online) netSendReset();             // the server decides: die, then respawn
    else gameKillCharacter();
    appEnterGame();
}

static void hudMenuPlayers(float x, float y, float w, float h) {
    float s = uiScale(), row = 46 * s;
    int total = app.online ? (int)net.players.size() + 1 : 1;
    browseScroll(x, y, w, h, total * row, app.menuScroll);
    for (int i = 0; i < total; i++) {
        float py = y + i * row - app.menuScroll;
        if (py < y - 1 || py + row > y + h + 1) continue;
        uiRect(x, py + 2 * s, w - 22 * s, row - 4 * s, uiRGBA(255, 255, 255, i == 0 ? 45 : 22));
        appAvatar(x + 24 * s, py + row * 0.5f, 15 * s);
        const char *name = !app.online ? gamePlayerName : i == 0 ? net.name.c_str() : net.players[i - 1].name.c_str();
        uiTextFit(x + 50 * s, py + 11 * s, 24 * s, name, w - 200 * s, UI_TEXT);
        if (i == 0) {
            char you[40] = "you";
            if (app.online) snprintf(you, sizeof(you), "you   %d ms", net.ping);
            uiText(x + w - 36 * s, py + 14 * s, 18 * s, you, UI_TEXT_DIM, UI_RIGHT);
        }
    }
}

static void hudMenuHelp(float x, float y, float w) {
    float s = uiScale(), line = 27 * s;
    static const char *const rows[][2] = {
        {"Walk", "joystick, or W A S D"},
        {"Jump", "Jump button, or Space"},
        {"Camera", "drag the screen, or the arrow keys"},
        {"Zoom", "+ and - buttons, pinch, I and O, mouse wheel"},
        {"Chat", "chat button, / or Enter"},
        {"Tools", "pick one from the backpack, then tap a brick"},
        {"Menu", "menu button, Backspace or Back"},
        {"In this menu", "R resets your character, L leaves"},
    };
    for (int i = 0; i < 8; i++) {
        uiText(x, y + i * line, 20 * s, rows[i][0], uiRGBA(255, 215, 90));
        uiTextFit(x + 150 * s, y + i * line, 20 * s, rows[i][1], w - 150 * s, UI_TEXT);
    }
}

static void appMenu() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    uiRect(0, 0, w, h, uiRGBA(0, 0, 0, 120));
    float pw = fminf(w - 24 * s, 660 * s), x = (w - pw) * 0.5f;
    uiRect(x, 10 * s, pw, h - 20 * s, uiRGBA(20, 24, 32, 225));
    float bh = 56 * s, by = h - 20 * s - bh, gap = 10 * s, bw = (pw - 4 * gap) / 3;
    bool back = ui.keyPressed[UIKEY_BACK];
    if (app.menuAsk != ASK_NOTHING) {
        const char *question = app.menuAsk == ASK_RESET ? "Reset your character?" : "Leave this place?";
        uiText(w * 0.5f, h * 0.36f, 32 * s, question, UI_TEXT, UI_CENTER);
        bool yes = uiButton(w * 0.5f - 210 * s, h * 0.52f, 200 * s, bh, app.menuAsk == ASK_RESET ? "Reset" : "Leave", false, true);
        bool no = uiButton(w * 0.5f + 10 * s, h * 0.52f, 200 * s, bh, "Cancel", false, true) || back;
        int asked = app.menuAsk;
        if (yes || no) app.menuAsk = ASK_NOTHING;
        if (yes && asked == ASK_RESET) hudResetCharacter();
        else if (yes) appLeavePlace();
        return;
    }
    static const char *tabs[3] = {"Players", "Settings", "Help"};
    float tw = (pw - 4 * gap) / 3, ty = 18 * s, th = 46 * s;
    for (int t = 0; t < 3; t++)
        if (uiButton(x + gap + t * (tw + gap), ty, tw, th, tabs[t], app.menuTab == t, true)) {
            app.menuTab = t;
            app.menuScroll = 0;
        }
    float cy = ty + th + 10 * s, ch = by - cy - 10 * s;
    if (app.menuTab == MENU_PLAYERS) hudMenuPlayers(x + gap, cy, pw - 2 * gap, ch);
    else if (app.menuTab == MENU_SETTINGS) appSettingsRows(x + gap, cy, pw - 2 * gap, ch);
    else hudMenuHelp(x + 24 * s, cy + 8 * s, pw - 48 * s);

    if (uiButton(x + gap, by, bw, bh, "Reset character", false, true) || app.menuKey == 'r') app.menuAsk = ASK_RESET;
    if (uiButton(x + 2 * gap + bw, by, bw, bh, "Leave", false, true) || app.menuKey == 'l') app.menuAsk = ASK_LEAVE;
    bool resume = browsePlayButton(x + 3 * gap + 2 * bw, by, bw, bh, "Resume") || back;
    app.menuKey = 0;
    if (resume) {
        appSaveSettings();
        appEnterGame();
    }
}

#endif // _HUD_H_
