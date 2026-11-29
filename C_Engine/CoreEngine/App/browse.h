/*
    The home screens, from the user's sketches:

      Home      Settings | Servers | Local | Online | player along the top. The
                chosen place on the left with Play; on the right a scrolling grid
                of places under three tabs.
      Servers   the saved servers, and Add.
      Place     an online place: picture, its running servers (and Create
                instance), description, Play.

    Local places are the files on this device. Online places come from the lobby
    of the chosen server.
*/

#ifndef _BROWSE_H_
#define _BROWSE_H_

#define BROWSE_PICTURE_SIDE 2048    // larger pictures are refused: phones can't decode them

// ---- the screens' parts ------------------------------------------------------------

static void browseBackground(int dim) {
    float w = (float)ui.width, h = (float)ui.height;
    if (app.background.tex) {
        appImageCover(app.background, 0, 0, w, h, uiRGBA(255, 255, 255));
        uiRect(0, 0, w, h, uiRGBA(10, 20, 40, dim));
    }
}

// Drag the area, or its scroll bar, to move through content taller than it.
static void browseScroll(float x, float y, float w, float h, float contentH, float &off) {
    float s = uiScale(), barW = 16 * s, room = contentH - h;
    if (room <= 0) { off = 0; return; }
    bool onBar = uiInside(x + w - barW - 8 * s, y, barW + 16 * s, h, ui.pressX, ui.pressY);
    if (ui.pointerDown && onBar) {
        off = (ui.py - y) / h * contentH - h * 0.5f;
        ui.pointerUsed = true;
    } else if (ui.pointerDown && ui.dragged && !ui.pressedThisFrame && uiInside(x, y, w, h, ui.pressX, ui.pressY)) {
        off -= ui.py - browse.lastY;
    }
    off = fmaxf(0, fminf(off, room));
    float thumb = fmaxf(28 * s, h * h / contentH);
    uiRect(x + w - barW, y, barW, h, uiRGBA(0, 0, 0, 120));
    uiRect(x + w - barW + 2 * s, y + (h - thumb) * off / room, barW - 4 * s, thumb, uiRGBA(220, 220, 220, 200));
}

static bool browsePlayButton(float x, float y, float w, float h, const char *label = "Play") {
    float s = uiScale();
    int index = ui.widgetIndex;
    bool hot = ui.pointerDown && uiInside(x, y, w, h, ui.pressX, ui.pressY);
    bool pressed = uiButton(x, y, w, h, "", false, true);
    uiRect(x, y, w, h, hot ? uiRGBA(60, 190, 60) : uiRGBA(40, 160, 40));       // the 2009 site's green
    if (ui.focus == index) uiFrame(x, y, w, h, 2 * s, UI_FOCUS);
    uiText(x + w * 0.5f, y + (h - 32 * s) * 0.5f, 32 * s, label, UI_TEXT, UI_CENTER);
    return pressed;
}

static bool browseBack() {
    float s = uiScale();
    return uiButton(12 * s, 8 * s, 96 * s, 46 * s, "<  Back", false, true) || ui.keyPressed[UIKEY_BACK];
}

// Words wrapped to a width; each '\n' starts a new line.
static std::vector<std::string> browseWrap(const std::string &text, float size, float width) {
    std::vector<std::string> lines;
    std::string line, word;
    for (size_t i = 0; i <= text.size(); i++) {
        char c = i < text.size() ? text[i] : '\n';
        if (c != ' ' && c != '\n') {
            word += c;
            // A word too long for a line is cut
            if (fontTextWidth(ui.font, word.c_str(), size) > width && word.size() > 1) {
                if (!line.empty()) { lines.push_back(line); line.clear(); }
                lines.push_back(word.substr(0, word.size() - 1));
                word.erase(0, word.size() - 1);
            }
            continue;
        }
        if (!word.empty()) {
            std::string longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && fontTextWidth(ui.font, longer.c_str(), size) > width) {
                lines.push_back(line);
                line = word;
            } else {
                line = longer;
            }
            word.clear();
        }
        if (c == '\n') { lines.push_back(line); line.clear(); }
    }
    return lines;
}

// ---- servers -------------------------------------------------------------------------

static std::string browseServersPath() { return libraryDir() + "/servers.txt"; }

static void browseSaveServers() {
    mkdir(libraryDir().c_str(), 0755);
    FILE *f = fopen(browseServersPath().c_str(), "w");
    if (!f) return;
    chmod(browseServersPath().c_str(), 0600);       // it holds sign-ins
    fprintf(f, "selected %d\n", browse.server);
    for (size_t i = 0; i < browse.servers.size(); i++) {
        const SavedServer &sv = browse.servers[i];
        fprintf(f, "%s\t%s\t%s\t%s\t%s\t%d\n", sv.address.c_str(), sv.name.c_str(), sv.fingerprint.c_str(),
                sv.token.c_str(), sv.user.c_str(), sv.userId);
    }
    fclose(f);
}

static void browseLoadServers() {
    FILE *f = fopen(browseServersPath().c_str(), "r");
    if (!f) return;                             // none until the player adds one
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "selected ", 9)) { browse.server = atoi(line + 9); continue; }
        std::string field[6];
        int n = 0;
        for (const char *c = line; *c && *c != '\n' && n < 6; c++) {
            if (*c == '\t') n++;
            else if (*c >= 32 && *c < 127) field[n] += *c;
        }
        SavedServer sv;
        for (size_t i = 0; i < field[0].size(); i++) if (appAddressChar(field[0][i])) sv.address += field[0][i];
        sv.name = field[1]; sv.fingerprint = field[2]; sv.token = field[3]; sv.user = field[4];
        sv.userId = atoi(field[5].c_str());
        if (!sv.address.empty() && browse.servers.size() < 64) browse.servers.push_back(sv);
    }
    fclose(f);
    if (browse.server < 0 || browse.server >= (int)browse.servers.size()) browse.server = browse.servers.empty() ? -1 : 0;
}

// The server in use. One joined without saving it (OB_JOIN) is remembered
// only while the game runs.
static SavedServer &browseCurrent() {
    static SavedServer passing;
    if (browse.direct.empty() && browse.server >= 0) return browse.servers[browse.server];
    if (passing.address != browse.direct) { passing = SavedServer(); passing.address = browse.direct; }
    return passing;
}

static std::string browseAddressNow() {
    if (!browse.direct.empty()) return browse.direct;
    return browse.server >= 0 ? browse.servers[browse.server].address : std::string();
}

static void browseConnect() {
    std::string address = browseAddressNow();
    if (!address.empty())
        netConnect(address, avatar.name, avatar.colors, avatar.face, platformTime(), true, browseCurrent().fingerprint);
}

static void browseGo(AppScreen screen) {
    app.screen = screen;
    ui.focus = -1;
}

// Show a server's places (OB_JOIN starts here too).
static void appJoin(const std::string &address) {
    browse.direct = address;
    browse.online = true;
    app.message.clear();
    netClose();
    browseGo(SCREEN_PICKER);
}

static void browseAddServer() {
    if (browse.address.empty()) return;
    int at = -1;
    for (size_t i = 0; i < browse.servers.size(); i++)
        if (browse.servers[i].address == browse.address) at = (int)i;
    if (at < 0) {
        if (browse.servers.size() >= 64) return;
        SavedServer sv;
        sv.address = browse.address;
        browse.servers.push_back(sv);
        at = (int)browse.servers.size() - 1;
    }
    browse.server = at;
    browseSaveServers();
    appJoin(std::string());                     // show its places
    browse.address.clear();
}

// ---- pictures from the server ----------------------------------------------------------

static std::string browsePicturePath(uint64_t hash) {
    char name[48];
    snprintf(name, sizeof(name), "/cache/picture-%08x%08x", (unsigned)(hash >> 32), (unsigned)hash);
    return libraryDir() + name;
}

static bool browseLoadPicture(uint64_t hash) {
    std::string path = browsePicturePath(hash);
    int w = 0, h = 0, n = 0;
    if (!stbi_info(path.c_str(), &w, &h, &n)) return false;
    UiImage img;
    if (w <= BROWSE_PICTURE_SIDE && h <= BROWSE_PICTURE_SIDE) img = uiImageLoad(path.c_str(), 512, GL_RGB);
    if (!img.tex) return false;
    browse.pictures[hash] = img;
    return true;
}

// Fetch the pictures we don't have, one at a time.
static void browsePictures() {
    if (net.stage != NET_LOBBY) return;
    if (net.picturePlace >= 0) {
        if (net.picturePlace >= (int)net.places.size()) { net.picturePlace = -1; return; }
        if (!net.pictureSize || net.picture.size() < net.pictureSize) return;      // still arriving
        uint64_t hash = net.places[net.picturePlace].picture;
        mkdir(libraryDir().c_str(), 0755);
        mkdir((libraryDir() + "/cache").c_str(), 0755);
        if (netHash(net.picture.data(), net.picture.size()) == hash)
            if (FILE *f = fopen(browsePicturePath(hash).c_str(), "wb")) {
                fwrite(net.picture.data(), 1, net.picture.size(), f);
                fclose(f);
            }
        if (!browseLoadPicture(hash)) browse.pictures[hash] = UiImage();        // unusable: don't ask again
        net.picturePlace = -1;
        std::vector<unsigned char>().swap(net.picture);
        return;
    }
    for (int k = -1; k < (int)net.places.size(); k++) {
        int i = k < 0 ? browse.place : k;           // the one being looked at first
        if (i < 0 || i >= (int)net.places.size()) continue;
        uint64_t hash = net.places[i].picture;
        if (!hash || browse.pictures.count(hash)) continue;
        if (browseLoadPicture(hash)) return;        // kept from before (one a frame)
        netWantPicture(i);
        return;
    }
}

static void browseOnlinePicture(const NetPlace &p, float x, float y, float w, float h) {
    std::map<uint64_t, UiImage>::iterator it = browse.pictures.find(p.picture);
    if (p.picture && it != browse.pictures.end() && it->second.tex) appImageCover(it->second, x, y, w, h, uiRGBA(255, 255, 255));
    else appThumb(x, y, w, h, p.name);
    uiFrame(x, y, w, h, 2 * uiScale(), uiRGBA(0, 0, 0, 140));
}

// ---- home ------------------------------------------------------------------------------

// The places shown on the current tab, in order.
static std::vector<int> browseShown() {
    std::vector<int> v;
    if (browse.online) {
        if (net.stage != NET_LOBBY) return v;
        for (size_t i = 0; i < net.places.size(); i++)
            if (browse.onlineTab != 1 || net.places[i].players > 0) v.push_back((int)i);
        if (browse.onlineTab == 0)
            std::stable_sort(v.begin(), v.end(), [](int a, int b) { return net.places[a].modified > net.places[b].modified; });
        else if (browse.onlineTab == 1)
            std::stable_sort(v.begin(), v.end(), [](int a, int b) { return net.places[a].players > net.places[b].players; });
    } else {
        for (size_t i = 0; i < app.places.size(); i++)
            if (browse.localTab != 1 || placeStats[app.places[i].name].lastPlayed) v.push_back((int)i);
        if (browse.localTab == 0)
            std::stable_sort(v.begin(), v.end(), [](int a, int b) { return app.places[a].modified > app.places[b].modified; });
        else if (browse.localTab == 1)
            std::stable_sort(v.begin(), v.end(), [](int a, int b) {
                return placeStats[app.places[a].name].lastPlayed > placeStats[app.places[b].name].lastPlayed;
            });
    }
    return v;
}

static void browseOpenPlace(int place) {
    browse.place = place;
    browse.instance = NET_ANY_INSTANCE;
    browse.instanceScroll = browse.textScroll = 0;
    browseGo(SCREEN_PLACE);
}

static void browsePlay(int place, int instance) {
    browse.place = place;
    netPick(place, instance, browseCurrent().token);
    app.message.clear();
    netView(-1);
    browseGo(SCREEN_CONNECTING);
}

// The left half: the chosen place (local) or the most popular one (online).
static void browseFeatured(float x, float y, float w) {
    float s = uiScale(), h = (float)ui.height, th = w * 9 / 16;
    float playH = 62 * s, playY = h - playH - (contentDir[0] ? 14 : 34) * s;
    if (browse.online) {
        if (net.stage != NET_LOBBY || net.places.empty()) return;
        int best = 0;
        for (size_t i = 1; i < net.places.size(); i++)
            if (net.places[i].players > net.places[best].players) best = (int)i;
        const NetPlace &p = net.places[best];
        uiText(x, y, 20 * s, "Popular", UI_TEXT_DIM);
        uiTextFit(x, y + 24 * s, 30 * s, p.name.c_str(), w, UI_TEXT);
        float py = y + 62 * s;
        th = fminf(th, playY - py - 36 * s);
        bool open = uiButton(x, py, w, th, "", false, true);       // the picture opens the place's page
        browseOnlinePicture(p, x, py, w, th);
        char info[80];
        snprintf(info, sizeof(info), "%d playing", p.players);
        uiText(x, py + th + 8 * s, 18 * s, info, UI_TEXT_DIM);
        if (browsePlayButton(x, playY, w, playH)) browsePlay(best, NET_ANY_INSTANCE);
        else if (open) browseOpenPlace(best);
    } else {
        if (app.selected < 0 || app.selected >= (int)app.places.size()) return;
        PlaceEntry &p = app.places[app.selected];
        uiTextFit(x, y + 6 * s, 30 * s, p.name.c_str(), w, UI_TEXT);
        float py = y + 48 * s;
        th = fminf(th, playY - py - 36 * s);
        appPlaceThumb(p, x, py, w, th);
        const PlaceStats &st = placeStats[p.name];
        char info[160];
        snprintf(info, sizeof(info), "%.1f MB   played %d time%s, last %s", p.size / 1048576.0, st.plays,
                 st.plays == 1 ? "" : "s", appWhen(st.lastPlayed).c_str());
        uiTextFit(x, py + th + 8 * s, 17 * s, info, w, UI_TEXT_DIM);
        if (browsePlayButton(x, playY, w, playH)) appStartLoading(app.selected);
    }
}

static void browseTopBar() {
    float s = uiScale(), w = (float)ui.width, barH = 58 * s, by = 8 * s, bh = barH - 16 * s;
    uiRect(0, 0, w, barH, uiRGBA(16, 24, 40, 235));
    uiRect(0, barH - 3 * s, w, 3 * s, UI_TEXT);
    float x = 10 * s, bw = 112 * s, gap = 6 * s;
    if (uiButton(x, by, bw, bh, "Settings")) { app.settingsReturn = SCREEN_PICKER; browseGo(SCREEN_SETTINGS); }
    x += bw + gap;
    if (uiButton(x, by, bw, bh, "Servers")) { browse.serverScroll = 0; browse.removing = -1; browseGo(SCREEN_SERVERS); }
    x += bw + gap;
    if (uiButton(x, by, bw, bh, "Local", !browse.online)) {
        browse.online = false;
        browse.gridScroll = 0;
        netClose();
    }
    x += bw + gap;
    if (uiButton(x, by, bw, bh, "Online", browse.online) && !browse.online) {
        browse.online = true;
        browse.gridScroll = 0;
        app.message.clear();
    }
    x += bw + gap;
    float uw = w - x - 10 * s, ar = bh * 0.42f;
    if (uiButton(x, by, uw, bh, "")) accountOpenMine();      // your profile, or the avatar editor
    appAvatar(x + uw - 8 * s - ar, by + bh * 0.5f, ar);
    const char *who = browse.online && !browseCurrent().user.empty() ? browseCurrent().user.c_str() :
                      browse.online && net.stage == NET_LOBBY && net.accounts ? "Sign in" : avatar.name.c_str();
    uiTextFit(x + 10 * s, by + bh * 0.5f - 12 * s, 24 * s, who, uw - 2 * ar - 28 * s, UI_TEXT);
}

static void browseHome() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height, barH = 58 * s;
    if (browse.online && net.stage == NET_OFF) browseConnect();
    // For testing without a screen to touch: pick a place by name, once
    static bool picked = false;
    const char *want = getenv("OB_PLACE");
    if (want && !picked && browse.online && net.stage == NET_LOBBY)
        for (size_t i = 0; i < net.places.size(); i++)
            if (net.places[i].name == want) { picked = true; browsePlay((int)i, NET_ANY_INSTANCE); return; }

    browseBackground(120);
    float gridX = w * 0.5f, gridW = w - gridX - 10 * s;
    float tabsY = barH + 8 * s, tabsH = 40 * s, top = tabsY + tabsH + 10 * s, viewH = h - top - 6 * s;
    std::vector<int> shown = browseShown();
    if (!browse.online && !shown.empty() && (app.selected < 0 || app.selected >= (int)app.places.size())) app.selected = shown[0];

    // ---- the grid (drawn first: the bars cover what scrolls under them) ----
    float barW = 24 * s, gap = 12 * s, cardW = (gridW - barW - gap) * 0.5f, thumbH = cardW * 9 / 16;
    float cardH = thumbH + (browse.online ? 46 * s : 30 * s);
    float contentH = (shown.size() + 1) / 2 * (cardH + gap);
    browseScroll(gridX, top, gridW, viewH, contentH, browse.gridScroll);
    for (size_t k = 0; k < shown.size(); k++) {
        float x = gridX + (k % 2) * (cardW + gap), y = top + (k / 2) * (cardH + gap) - browse.gridScroll;
        if (ui.focus == ui.widgetIndex && !ui.pointerDown) {      // keyboard: keep the focused card visible
            float cy = (k / 2) * (cardH + gap);
            if (cy < browse.gridScroll) browse.gridScroll = cy;
            if (cy + cardH > browse.gridScroll + viewH) browse.gridScroll = cy + cardH - viewH;
        }
        if (y + cardH < top || y > h) { ui.widgetIndex++; continue; }
        int i = shown[k];
        bool sel = !browse.online && i == app.selected, tapped = false;
        // A tap above the grid belongs to the tabs, whatever has scrolled under them
        if (ui.pressY >= top || !(ui.pointerDown || ui.releasedThisFrame))
            tapped = uiButton(x - 3 * s, y - 3 * s, cardW + 6 * s, cardH + 4 * s, "", sel);
        else ui.widgetIndex++;
        if (browse.online) {
            const NetPlace &p = net.places[i];
            browseOnlinePicture(p, x, y, cardW, thumbH);
            uiTextFit(x + cardW * 0.5f, y + thumbH + 4 * s, 18 * s, p.name.c_str(), cardW, UI_TEXT, UI_CENTER);
            char info[40];
            snprintf(info, sizeof(info), "%d playing", p.players);
            uiText(x + cardW * 0.5f, y + thumbH + 25 * s, 15 * s, info, UI_TEXT_DIM, UI_CENTER);
            if (tapped) browseOpenPlace(i);
        } else {
            PlaceEntry &p = app.places[i];
            appPlaceThumb(p, x, y, cardW, thumbH);
            uiTextFit(x + cardW * 0.5f, y + thumbH + 6 * s, 18 * s, p.name.c_str(), cardW, UI_TEXT, UI_CENTER);
            if (tapped) {           // tap selects; tap again (or Enter) plays
                if (sel || ui.keyPressed[UIKEY_ENTER]) appStartLoading(i);
                else app.selected = i;
            }
        }
    }
    // Cover what scrolled up under the tabs
    if (app.background.tex) {
        float ia = (float)app.background.w / app.background.h, ra = w / h;
        float u0 = 0, u1 = 1, v0 = 0, v1 = 1;
        if (ra > ia) { float k = ia / ra; v0 = (1 - k) * 0.5f; v1 = 1 - v0; }
        else         { float k = ra / ia; u0 = (1 - k) * 0.5f; u1 = 1 - u0; }
        float fy0 = barH / h, fy1 = top / h, fx0 = (gridX - 6 * s) / w;
        uiQuad(app.background.tex, gridX - 6 * s, barH, w, top, u0 + (u1 - u0) * fx0, v0 + (v1 - v0) * fy0, u1,
               v0 + (v1 - v0) * fy1, uiRGBA(255, 255, 255));
        uiRect(gridX - 6 * s, barH, w - gridX + 6 * s, top - barH, uiRGBA(10, 20, 40, 120));
    } else {
        uiRect(gridX - 6 * s, barH, w - gridX + 6 * s, top - barH, uiRGBA(31, 41, 61, 255));
    }

    // ---- tabs ----
    const char *local[3] = {"New", "Recent", "All"}, *online[3] = {"New", "Active", "All"};
    int &tab = browse.online ? browse.onlineTab : browse.localTab;
    float tw = (gridW - 2 * 6 * s) / 3;
    for (int t = 0; t < 3; t++)
        if (uiButton(gridX + t * (tw + 6 * s), tabsY, tw, tabsH, (browse.online ? online : local)[t], tab == t)) {
            tab = t;
            browse.gridScroll = 0;
        }

    // ---- left half, and why the right one is empty ----
    float px = 14 * s, pw = gridX - 34 * s;
    uiRect(px - 6 * s, barH + 6 * s, pw + 12 * s, h - barH - 12 * s, uiRGBA(0, 0, 0, 110));
    browseFeatured(px, barH + 12 * s, pw);
    float mx = gridX + 4 * s, my = top + 8 * s, mw = gridW - 8 * s;
    if (browse.online) {
        std::string address = browseAddressNow();
        if (address.empty()) {
            uiText(mx, my, 20 * s, "No server yet.", UI_TEXT);
            uiTextFit(mx, my + 30 * s, 17 * s, "Add one to see its places.", mw, UI_TEXT_DIM);
            if (uiButton(mx, my + 66 * s, 180 * s, 48 * s, "Servers", false, true)) browseGo(SCREEN_SERVERS);
        } else if (net.stage == NET_FAILED) {
            uiTextFit(mx, my, 20 * s, net.error.c_str(), mw, uiRGBA(255, 120, 100));
            uiTextFit(mx, my + 30 * s, 17 * s, address.c_str(), mw, UI_TEXT_DIM);
            if (uiButton(mx, my + 66 * s, 180 * s, 48 * s, "Try again", false, true)) netClose();
        } else if (net.stage != NET_LOBBY) {
            uiTextFit(mx, my, 20 * s, ("Connecting to " + address + "...").c_str(), mw, UI_TEXT);
        } else if (shown.empty()) {
            uiTextFit(mx, my, 20 * s, net.places.empty() ? "This server has no places." : "Nobody is playing yet.", mw, UI_TEXT_DIM);
        }
    } else if (!contentDir[0] && app.places.empty()) {
        uiTextFit(mx, my, 18 * s, "No client content or places found.", mw, UI_TEXT);
        uiTextFit(mx, my + 26 * s, 16 * s, "Copy a content folder and .rbxl files to", mw, UI_TEXT_DIM);
        for (size_t i = 0; i < app.placeDirs.size() && i < 4; i++)
            uiTextFit(mx, my + (50 + 22 * i) * s, 16 * s, app.placeDirs[i].c_str(), mw, UI_TEXT_DIM);
    } else if (shown.empty()) {
        uiTextFit(mx, my, 18 * s, app.places.empty() ? "No places yet: copy .rbxl files to" : "Nothing played yet", mw, UI_TEXT_DIM);
        if (app.places.empty())
            for (size_t i = 0; i < app.placeDirs.size() && i < 4; i++)
                uiTextFit(mx, my + (26 + 24 * i) * s, 16 * s, app.placeDirs[i].c_str(), mw, UI_TEXT_DIM);
    }
    // Without the client's content everything is plain: say why
    if (!contentDir[0] && app.message.empty()) {
        uiRect(0, h - 26 * s, w, 26 * s, uiRGBA(0, 0, 0, 200));
        uiTextFit(w * 0.5f, h - 22 * s, 16 * s, "No client content folder found: plain colours, no sounds (see the README)",
                  w - 20 * s, uiRGBA(255, 210, 90), UI_CENTER);
    }
    if (!app.message.empty()) {
        uiRect(0, h - 30 * s, w, 30 * s, uiRGBA(0, 0, 0, 200));
        uiTextFit(w * 0.5f, h - 26 * s, 18 * s, app.message.c_str(), w - 20 * s, uiRGBA(255, 120, 100), UI_CENTER);
    }
    if (app.screen == SCREEN_PICKER) browseTopBar();
}

// ---- the Servers screen ---------------------------------------------------------------

static void browseServersScreen() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    browseBackground(150);
    float x = w * 0.5f - 320 * s, lw = 640 * s, top = 66 * s, viewH = h - top - 78 * s, row = 60 * s, gap = 8 * s;
    float contentH = browse.servers.size() * (row + gap);
    browseScroll(x, top, lw + 28 * s, viewH, contentH, browse.serverScroll);
    int remove = -1, choose = -1;
    for (size_t i = 0; i < browse.servers.size(); i++) {
        float y = top + i * (row + gap) - browse.serverScroll;
        if (y < top - 1 || y + row > top + viewH + 1) continue;     // whole rows only
        const SavedServer &sv = browse.servers[i];
        if (uiButton(x, y, lw - 138 * s, row, "", (int)i == browse.server)) choose = (int)i;
        char title[200];
        snprintf(title, sizeof(title), "%d - %s", (int)i + 1, sv.name.empty() ? sv.address.c_str() : sv.name.c_str());
        uiTextFit(x + 14 * s, y + (sv.name.empty() ? 18 : 8) * s, 24 * s, title, lw - 166 * s, UI_TEXT);
        if (!sv.name.empty()) uiTextFit(x + 14 * s, y + 36 * s, 16 * s, sv.address.c_str(), lw - 166 * s, UI_TEXT_DIM);
        // Removing takes a second tap
        if (uiButton(x + lw - 130 * s, y, 130 * s, row, browse.removing == (int)i ? "Sure?" : "Remove")) {
            if (browse.removing == (int)i) remove = (int)i;
            else browse.removing = (int)i;
        }
    }
    if (browse.servers.empty())
        uiText(w * 0.5f, top + 40 * s, 22 * s, "No servers yet. Add one by its address.", UI_TEXT_DIM, UI_CENTER);
    uiText(w * 0.5f, 18 * s, 32 * s, "Servers", UI_TEXT, UI_CENTER);
    bool add = uiButton(x, h - 68 * s, lw, 56 * s, "Add", false, true);
    bool back = browseBack();
    if (remove >= 0) {
        browse.servers.erase(browse.servers.begin() + remove);
        if (browse.server > remove || browse.server >= (int)browse.servers.size()) browse.server--;
        if (browse.server < 0 && !browse.servers.empty()) browse.server = 0;
        browse.removing = -1;
        browse.direct.clear();
        netClose();
        browseSaveServers();
    } else if (choose >= 0) {
        browse.server = choose;
        browseSaveServers();
        appJoin(std::string());
    } else if (add) {
        browse.address.clear();
        browseGo(SCREEN_ADD_SERVER);
    } else if (back) {
        browseGo(SCREEN_PICKER);
    }
}

static void browseAddScreen() {
    float s = uiScale(), w = (float)ui.width, gap = 6 * s, kh = 52 * s;
    browseBackground(150);
    float kw0 = 480 * s, x = w * 0.5f - kw0 * 0.5f, y = 66 * s;
    uiText(w * 0.5f, 18 * s, 32 * s, "Add a server", UI_TEXT, UI_CENTER);
    // The keys below do for an address in numbers; tap the box to type a name
    static UiField typed;
    if (uiTyping == &typed) {
        std::string clean;
        for (size_t i = 0; i < typed.text.size() && clean.size() < ADDRESS_MAX; i++)
            if (appAddressChar(typed.text[i])) clean += typed.text[i];
        browse.address = clean;
    }
    if (uiButton(x, y, kw0, 52 * s, "", false, true)) {
        typed.text = browse.address;
        typed.most = ADDRESS_MAX;
        appType(&typed);
    }
    if (typed.entered) { typed.entered = false; appStopTyping(); browse.addBack = false; browseAddServer(); return; }
    uiRect(x, y, kw0, 52 * s, uiRGBA(0, 0, 0, uiTyping == &typed ? 220 : 170));
    std::string label = browse.address.empty() ? "address (tap to type: wss://name)" : browse.address + "_";
    uiTextFit(w * 0.5f, y + 13 * s, 26 * s, label.c_str(), kw0 - 16 * s,
              browse.address.empty() ? UI_TEXT_DIM : UI_TEXT, UI_CENTER);
    y += 52 * s + 2 * gap;
    static const char *keys[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", ":"};
    float kw = (kw0 - 3 * gap) / 4;
    for (int i = 0; i < 12; i++)
        if (uiButton(x + (i % 3) * (kw + gap), y + (i / 3) * (kh + gap), kw, kh, keys[i], false, true) &&
            browse.address.size() < ADDRESS_MAX) browse.address += keys[i];
    if (uiButton(x + 3 * (kw + gap), y, kw, kh, "Delete", false, true) && !browse.address.empty())
        browse.address.erase(browse.address.size() - 1);
    if (uiButton(x + 3 * (kw + gap), y + kh + gap, kw, kh, "Clear", false, true)) browse.address.clear();
    bool add = uiButton(x + 3 * (kw + gap), y + 2 * (kh + gap), kw, 2 * kh + gap, "Add", false, true);
    bool back = uiButton(12 * s, 8 * s, 96 * s, 46 * s, "<  Back", false, true) || browse.addBack;
    browse.addBack = false;
    if (add || back) appStopTyping();
    if (add) browseAddServer();
    else if (back) browseGo(SCREEN_SERVERS);
}

// ---- an online place --------------------------------------------------------------------

static void browsePlacePage() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    browseBackground(150);
    if (net.stage == NET_OFF) browseConnect();
    if (net.stage == NET_FAILED || (net.stage == NET_LOBBY && browse.place >= (int)net.places.size()) || browse.place < 0) {
        browseGo(SCREEN_PICKER);
        return;
    }
    bool back = browseBack();
    if (net.stage != NET_LOBBY) {
        uiText(w * 0.5f, h * 0.45f, 24 * s, "Connecting...", UI_TEXT, UI_CENTER);
        if (back) browseGo(SCREEN_PICKER);
        return;
    }
    netView(browse.place);
    const NetPlace &p = net.places[browse.place];
    bool known = net.detailsPlace == browse.place;

    // Picture, with the description below it
    float lx = 12 * s, lw = w * 0.56f - lx, py = 62 * s, ph = lw * 9 / 16;
    if (ph > h * 0.52f) ph = h * 0.52f;
    browseOnlinePicture(p, lx, py, lw, ph);
    float dy = py + ph + 8 * s, dh = h - dy - 10 * s;
    uiRect(lx, dy, lw, dh, uiRGBA(0, 0, 0, 130));
    uiText(lx + 10 * s, dy + 6 * s, 22 * s, "Description", UI_TEXT);
    float ty = dy + 36 * s, th = dh - 40 * s, line = 21 * s;
    std::string text = !known ? "..." : net.description.empty() ? "No description." : net.description;
    std::vector<std::string> lines = browseWrap(text, 18 * s, lw - 44 * s);
    browseScroll(lx, ty, lw - 4 * s, th, lines.size() * line, browse.textScroll);
    for (size_t i = 0; i < lines.size(); i++) {
        float y = ty + i * line - browse.textScroll;
        if (y >= ty - 4 * s && y + line <= ty + th + 4 * s) uiText(lx + 10 * s, y, 18 * s, lines[i].c_str(), UI_TEXT_DIM);
    }

    // Name, servers, Play
    float rx = lx + lw + 14 * s, rw = w - rx - 12 * s;
    uiTextFit(rx, 16 * s, 30 * s, p.name.c_str(), rw, UI_TEXT);
    float playH = 96 * s, playY = h - playH - 10 * s;
    float top = 62 * s, viewH = playY - top - (net.sorry.empty() ? 10 : 34) * s, row = 46 * s, gap = 4 * s;
    size_t count = known ? net.instances.size() : 0;
    // Forget a chosen server that has gone
    bool there = false;
    for (size_t i = 0; i < count; i++) there |= net.instances[i].id == browse.instance;
    if (known && !there) browse.instance = NET_ANY_INSTANCE;
    uiRect(rx, top, rw, viewH, uiRGBA(0, 0, 0, 130));
    browseScroll(rx, top, rw, viewH, (count + 1) * (row + gap), browse.instanceScroll);
    bool create = false;
    for (size_t i = 0; i <= count; i++) {
        float y = top + 2 * s + i * (row + gap) - browse.instanceScroll;
        if (y < top - 1 || y + row > top + viewH + 1) continue;
        float bx = rx + 3 * s, bw = rw - 26 * s;
        if (i == count) {
            create = uiButton(bx, y, bw, row, "Create instance");
            continue;
        }
        const NetInstance &n = net.instances[i];
        if (uiButton(bx, y, bw, row, "", browse.instance == n.id)) {
            browse.instance = browse.instance == n.id ? NET_ANY_INSTANCE : n.id;
            net.sorry.clear();
        }
        char name[40], load[40];
        snprintf(name, sizeof(name), "Server %d", n.number);
        if (n.flags & NET_INSTANCE_STARTING) snprintf(load, sizeof(load), "starting");
        else snprintf(load, sizeof(load), "%d/%d", n.players, p.maxPlayers);
        uiText(bx + 10 * s, y + 12 * s, 22 * s, name, UI_TEXT);
        uiText(bx + bw - 10 * s, y + 12 * s, 22 * s, load, n.players >= p.maxPlayers ? uiRGBA(255, 150, 120) : UI_TEXT, UI_RIGHT);
    }
    if (!net.sorry.empty()) uiTextFit(rx, playY - 28 * s, 18 * s, net.sorry.c_str(), rw, uiRGBA(255, 120, 100));
    char label[40] = "Play";
    for (size_t i = 0; i < count; i++)
        if (net.instances[i].id == browse.instance) snprintf(label, sizeof(label), "Play on %d", net.instances[i].number);
    bool play = browsePlayButton(rx, playY, rw, playH, label);
    if (play) browsePlay(browse.place, browse.instance);
    else if (create) browsePlay(browse.place, NET_NEW_INSTANCE);
    else if (back) {
        netView(-1);
        browseGo(SCREEN_PICKER);
    }
}

#endif // _BROWSE_H_
