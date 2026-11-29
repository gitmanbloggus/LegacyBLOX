/*
    Publishing a place to a server, from the editor: choose the server, sign in,
    name it, publish. An admin also chooses here who else may publish. Included
    by editor.h.

    The server decides everything (Server/lobby.h): who may publish, and that a
    publisher replaces only their own places.
*/

#ifndef _EDITOR_PUBLISH_H_
#define _EDITOR_PUBLISH_H_

static struct {
    UiField name, description, address, search;
    bool changing = false;          // typing another server's address
    bool admin = false;             // choosing who may publish
    bool askedRole = false;
    float scroll = 0;
    std::string message;
} publish;

// ---- the picture: the place's thumbnail, as a PNG --------------------------------

static void publishBig(std::vector<unsigned char> &out, uint32_t v) {
    for (int k = 24; k >= 0; k -= 8) out.push_back((unsigned char)(v >> k));
}

static void publishChunk(std::vector<unsigned char> &png, const char *type, const std::vector<unsigned char> &data) {
    publishBig(png, (uint32_t)data.size());
    size_t from = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = from; i < png.size(); i++) {
        crc ^= png[i];
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    publishBig(png, ~crc);
}

// Empty if there is no thumbnail. Not compressed: it is small.
static std::vector<unsigned char> publishPicture(const std::string &name) {
    std::vector<unsigned char> png;
    FILE *f = fopen(thumbPath(name).c_str(), "rb");
    if (!f) return png;
    unsigned char hdr[8];
    int w = 0, h = 0;
    std::vector<unsigned short> px;
    if (fread(hdr, 1, 8, f) == 8 && !memcmp(hdr, "OBT1", 4)) {
        w = hdr[4] | (hdr[5] << 8);
        h = hdr[6] | (hdr[7] << 8);
        if (w > 0 && h > 0 && h * (w * 3 + 1) < 65536) {
            px.resize(w * h);
            if (fread(px.data(), 2, px.size(), f) != px.size()) px.clear();
        }
    }
    fclose(f);
    if (px.empty()) return png;
    std::vector<unsigned char> raw;
    for (int y = 0; y < h; y++) {
        raw.push_back(0);               // no filter
        for (int x = 0; x < w; x++) {
            unsigned short v = px[y * w + x];
            raw.push_back((unsigned char)(((v >> 11) & 31) * 255 / 31));
            raw.push_back((unsigned char)(((v >> 5) & 63) * 255 / 63));
            raw.push_back((unsigned char)((v & 31) * 255 / 31));
        }
    }
    static const unsigned char magic[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    png.assign(magic, magic + 8);
    std::vector<unsigned char> head;
    publishBig(head, w);
    publishBig(head, h);
    static const unsigned char kind[5] = {8, 2, 0, 0, 0};       // 8 bits, RGB
    head.insert(head.end(), kind, kind + 5);
    publishChunk(png, "IHDR", head);
    // zlib holding one stored block
    std::vector<unsigned char> z;
    z.push_back(0x78); z.push_back(0x01); z.push_back(1);
    z.push_back(raw.size() & 255); z.push_back(raw.size() >> 8);
    z.push_back(~raw.size() & 255); z.push_back((~raw.size() >> 8) & 255);
    z.insert(z.end(), raw.begin(), raw.end());
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw.size(); i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    publishBig(z, (b << 16) | a);
    publishChunk(png, "IDAT", z);
    publishChunk(png, "IEND", std::vector<unsigned char>());
    return png;
}

// ---- the screen -------------------------------------------------------------------

static void publishConnect() {
    netClose();
    publish.askedRole = false;
    publish.admin = false;
    account.error.clear();
    account.notice.clear();
    browseConnect();
}

static void publishOpen() {
    if (editor.dirty && !editorSave()) return;
    editor.wantPicture = true;
    std::string name = editor.name;
    size_t edit = name.rfind(" (edit)");
    if (edit != std::string::npos && edit + 7 == name.size()) name.erase(edit);
    publish.name.text = netCleanPlaceName(name);
    publish.name.most = NET_PLACE_NAME_MAX;
    publish.description.text.clear();
    publish.description.most = 100;
    publish.address.most = ADDRESS_MAX;
    publish.search.text.clear();
    publish.search.most = NET_NAME_MAX;
    publish.message.clear();
    publish.changing = browseAddressNow().empty();
    publish.address.text.clear();
    editor.popup = POPUP_PUBLISH;
    publishConnect();
}

// Use the server at the address typed, remembering it.
static void publishUseServer() {
    std::string address;
    for (size_t i = 0; i < publish.address.text.size() && address.size() < ADDRESS_MAX; i++)
        if (appAddressChar(publish.address.text[i])) address += publish.address.text[i];
    if (address.empty()) return;
    int at = -1;
    for (size_t i = 0; i < browse.servers.size(); i++)
        if (browse.servers[i].address == address) at = (int)i;
    if (at < 0) {
        if (browse.servers.size() >= 64) return;
        SavedServer sv;
        sv.address = address;
        browse.servers.push_back(sv);
        at = (int)browse.servers.size() - 1;
    }
    browse.server = at;
    browse.direct.clear();
    browseSaveServers();
    publish.changing = false;
    appStopTyping();
    publishConnect();
}

static void publishSend() {
    std::string name = netCleanPlaceName(publish.name.text);
    publish.message.clear();
    if (name.empty()) { publish.message = "Give the place a name"; return; }
    std::vector<unsigned char> place;
    if (FILE *f = fopen(editor.path.c_str(), "rb")) {
        unsigned char buf[16384];
        size_t n;
        while (place.size() <= NET_MAX_PLACE && (n = fread(buf, 1, sizeof(buf), f)) > 0) place.insert(place.end(), buf, buf + n);
        fclose(f);
    }
    if (place.empty()) { publish.message = "Couldn't read the saved place"; return; }
    if (place.size() > NET_MAX_PLACE) { publish.message = "The place is too big (32 MB at most)"; return; }
    netPublish(browseCurrent().token, name, publish.description.text, place, publishPicture(editor.name));
}

// An admin's list: who may publish.
static void publishRoles(float top) {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height, fw = 620 * s, x = (w - fw) * 0.5f;
    uiField(x, top, fw - 130 * s, 48 * s, publish.search, "search by name");
    bool search = uiButton(x + fw - 120 * s, top, 120 * s, 48 * s, "Search", false, true) || publish.search.entered;
    if (search) {
        publish.search.entered = false;
        appStopTyping();
        publish.scroll = 0;
        std::vector<std::string> f = accountFields("roles", browseCurrent().token);
        f.push_back(publish.search.text);
        accountSend(ASKED_ROLES, f);
    }
    float ly = top + 58 * s, lh = h - ly - 34 * s, row = 52 * s;
    browseScroll(x, ly, fw + 24 * s, lh, account.roles.size() * row, publish.scroll);
    for (size_t i = 0; i < account.roles.size(); i++) {
        float y = ly + i * row - publish.scroll;
        if (y < ly - 1 || y + row > ly + lh + 1) continue;      // whole rows only
        UserRole &r = account.roles[i];
        uiRect(x, y + 2 * s, fw, row - 4 * s, uiRGBA(30, 38, 54));
        uiTextFit(x + 14 * s, y + 15 * s, 22 * s, r.name.c_str(), fw - 260 * s, UI_TEXT);
        if (r.role >= 2) {
            uiText(x + fw - 14 * s, y + 16 * s, 19 * s, "admin", UI_TEXT_DIM, UI_RIGHT);
        } else if (uiButton(x + fw - 224 * s, y + 5 * s, 218 * s, row - 10 * s, r.role ? "Can publish" : "Can't publish",
                            r.role != 0, true) && !accountWaiting(ASKED_SETROLE)) {
            char id[16];
            snprintf(id, sizeof(id), "%d", r.id);
            std::vector<std::string> f = accountFields("setrole", browseCurrent().token);
            f.push_back(id);
            f.push_back(r.role ? "0" : "1");
            account.error.clear();
            if (accountSend(ASKED_SETROLE, f)) {
                r.role = !r.role;
                std::vector<std::string> again = accountFields("roles", browseCurrent().token);
                again.push_back(publish.search.text);
                accountSend(ASKED_ROLES, again);        // as the server has it
            }
        }
    }
    accountMessage(x, h - 26 * s, fw);
}

// False once the screen should close.
static bool publishScreen() {
    float s = editorScale(), w = (float)ui.width, h = (float)ui.height, fw = 620 * s, x = (w - fw) * 0.5f;
    uiRect(0, 0, w, h, uiRGBA(22, 26, 36, 255));
    uiRect(0, 0, w, 52 * s, uiRGBA(16, 24, 40, 255));
    bool back = uiButton(6 * s, 6 * s, 80 * s, 40 * s, "Back", false, true) ||
                (ui.keyPressed[UIKEY_BACK] && uiTyping == nullptr);
    uiTextFit(w * 0.5f, 14 * s, 24 * s, publish.admin ? "Who can publish" : "Publish to a server", w - 200 * s,
              UI_TEXT, UI_CENTER);
    if (back) {
        if (!publish.admin) return false;
        publish.admin = false;
        appStopTyping();
        account.error.clear();
        account.notice.clear();
        return true;
    }
    if (publish.admin) { publishRoles(62 * s); return true; }

    // ---- the server ----
    float y = 62 * s;
    if (publish.changing) {
        uiField(x, y, fw - 150 * s, 48 * s, publish.address, "server address, such as wss://name");
        if (uiButton(x + fw - 140 * s, y, 140 * s, 48 * s, "Connect", false, true) || publish.address.entered) {
            publish.address.entered = false;
            publishUseServer();
        }
        return true;
    }
    std::string server = "Server: " + (net.serverName.empty() ? browseAddressNow() : net.serverName + "  (" + browseAddressNow() + ")");
    uiTextFit(x, y + 14 * s, 20 * s, server.c_str(), fw - 150 * s, UI_TEXT);
    bool busy = net.publishing == PUBLISH_ASKING || net.publishing == PUBLISH_SENDING;
    if (!busy && uiButton(x + fw - 140 * s, y, 140 * s, 48 * s, "Change", false, true)) {
        publish.changing = true;
        publish.address.text = browseAddressNow();
        return true;
    }
    y += 60 * s;
    if (net.stage != NET_LOBBY || !net.accounts) {
        const char *why = net.stage == NET_FAILED ? net.error.c_str() :
                          net.stage == NET_LOBBY ? "This server has no accounts, so nothing can be published to it." :
                          "Connecting...";
        uiTextFit(w * 0.5f, y + 40 * s, 22 * s, why, fw, UI_TEXT, UI_CENTER);
        if (net.stage == NET_FAILED && uiButton(w * 0.5f - 100 * s, y + 100 * s, 200 * s, 52 * s, "Try again", false, true))
            publishConnect();
        return true;
    }

    // ---- signing in ----
    if (!accountSignedIn()) {
        publish.askedRole = false;
        uiField(x, y, fw, 48 * s, account.name, "Name");
        uiField(x, y + 56 * s, fw, 48 * s, account.password, "Password");
        float by = y + 112 * s, bw = (fw - 10 * s) * 0.5f;
        bool in = uiButton(x, by, bw, 50 * s, "Sign in", false, true) || account.password.entered;
        bool create = uiButton(x + bw + 10 * s, by, bw, 50 * s, "Create account", false, true);
        if (account.name.entered) appType(&account.password);
        account.name.entered = account.password.entered = false;
        accountMessage(x, by + 62 * s, fw);
        if (accountWaiting(ASKED_LOGIN)) uiText(x, by + 62 * s, 19 * s, "Please wait...", UI_TEXT_DIM);
        if (in) accountSubmit(false);
        else if (create) accountSubmit(true);
        return true;
    }
    if (!publish.askedRole && !accountWaiting(ASKED_WHOAMI)) {
        publish.askedRole = true;
        account.role = -1;
        accountSend(ASKED_ROLE, accountFields("role", browseCurrent().token));
    }
    uiTextFit(x, y + 12 * s, 20 * s, ("Signed in as " + browseCurrent().user).c_str(), fw - 380 * s, UI_TEXT);
    if (account.role >= 2 && !busy && uiButton(x + fw - 360 * s, y, 220 * s, 44 * s, "Who can publish", false, true)) {
        publish.admin = true;
        publish.scroll = 0;
        account.error.clear();
        account.notice.clear();
        account.roles.clear();
        std::vector<std::string> f = accountFields("roles", browseCurrent().token);
        f.push_back(publish.search.text);
        accountSend(ASKED_ROLES, f);
        return true;
    }
    if (!busy && uiButton(x + fw - 130 * s, y, 130 * s, 44 * s, "Sign out", false, true)) {
        account.error.clear();
        accountSend(ASKED_LOGOUT, accountFields("logout", browseCurrent().token));
        accountForget();
        publish.askedRole = false;
        return true;
    }
    y += 56 * s;
    if (account.role < 1) {
        bool waiting = accountWaiting(ASKED_ROLE) || accountWaiting(ASKED_WHOAMI);
        uiTextFit(w * 0.5f, y + 30 * s, 22 * s, waiting ? "Checking..." :
                  account.role == 0 ? "Your account may not publish here yet. Ask an admin of this server." :
                  "The server didn't say whether you may publish.", fw, UI_TEXT, UI_CENTER);
        accountMessage(x, y + 66 * s, fw);
        if (!waiting && uiButton(w * 0.5f - 110 * s, y + 100 * s, 220 * s, 50 * s, "Check again", false, true)) {
            account.error.clear();
            publish.askedRole = false;
        }
        return true;
    }

    // ---- what to publish ----
    uiText(x, y + 14 * s, 19 * s, "Name", UI_TEXT_DIM);
    uiField(x + 130 * s, y, fw - 130 * s, 48 * s, publish.name, "name on the server");
    uiText(x, y + 70 * s, 19 * s, "Description", UI_TEXT_DIM);
    uiField(x + 130 * s, y + 56 * s, fw - 130 * s, 48 * s, publish.description, "optional");
    publish.name.entered = publish.description.entered = false;
    y += 114 * s;
    std::string wanted = netCleanPlaceName(publish.name.text);
    bool replaces = false;
    for (size_t i = 0; i < net.places.size(); i++) replaces |= strcasecmp(net.places[i].name.c_str(), wanted.c_str()) == 0;
    if (replaces && net.publishing != PUBLISH_DONE)
        uiTextFit(x, y, 18 * s, "A place of this name is there already: publishing replaces it.", fw, uiRGBA(255, 215, 90));
    y += 30 * s;
    if (busy) {
        float done = net.publishData.empty() ? 0 : (float)net.publishSent / net.publishData.size();
        uiRect(x, y, fw, 54 * s, uiRGBA(0, 0, 0, 180));
        uiRect(x, y, fw * done, 54 * s, uiRGBA(40, 160, 40));
        char text[64];
        snprintf(text, sizeof(text), net.publishing == PUBLISH_ASKING ? "Asking the server..." :
                 done < 1 ? "Publishing... %d%%" : "Finishing...", (int)(done * 100));
        uiText(w * 0.5f, y + 15 * s, 22 * s, text, UI_TEXT, UI_CENTER);
    } else if (browsePlayButton(x + fw * 0.25f, y, fw * 0.5f, 54 * s, replaces ? "Replace" : "Publish")) {
        appStopTyping();
        publishSend();
    }
    y += 70 * s;
    if (!publish.message.empty())
        uiTextFit(w * 0.5f, y, 20 * s, publish.message.c_str(), fw, uiRGBA(255, 130, 110), UI_CENTER);
    else if (net.publishing == PUBLISH_DONE)
        uiTextFit(w * 0.5f, y, 22 * s, ("\"" + net.publishWhy + "\" is on the server.").c_str(), fw,
                  uiRGBA(150, 230, 150), UI_CENTER);
    else if (net.publishing == PUBLISH_REFUSED)
        uiTextFit(w * 0.5f, y, 20 * s, net.publishWhy.c_str(), fw, uiRGBA(255, 130, 110), UI_CENTER);
    else accountMessage(x, y, fw);
    return true;
}

#endif // _EDITOR_PUBLISH_H_
