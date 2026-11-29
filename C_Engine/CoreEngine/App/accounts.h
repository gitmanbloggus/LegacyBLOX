/*
    Accounts, friends and profiles, from the user's sketches. Each server has
    its own accounts; without one you play there as a guest.

      Sign in   name and password: sign in, or create an account.
      Users     < Back | Search | Your profile | Sort, and a grid of players.
      Profile   < Back | Players | name; the avatar on the left; About me with
                the friend button, then their places.
      Account   change the password, or delete the account.

    Requests go over the lobby connection (netApi) and are answered as
    tab-separated rows.
*/

#ifndef _ACCOUNTS_H_
#define _ACCOUNTS_H_

#define ACCOUNT_USERS_PAGE 30

enum AccountAsk {
    ASKED_LOGIN = 1, ASKED_LOGOUT, ASKED_WHOAMI, ASKED_BLOCKED, ASKED_USERS, ASKED_PROFILE, ASKED_RELATION,
    ASKED_ABOUT, ASKED_AVATAR, ASKED_PASSWORD, ASKED_DELETE, ASKED_ROLE, ASKED_ROLES, ASKED_SETROLE
};

struct UserRole {
    int id, role;                   // 0: player, 1: may publish, 2: admin
    std::string name;
};

struct UserCard {
    int id;
    std::string name, colors, face, place, relation;
};

struct UserProfile {
    int id = -1;                    // -1: not loaded
    std::string name, colors, face, about, joined, relation, place;
    int port = 0, friends = 0;
    std::vector<std::string> places;
};

static const char *const accountSorts[4] = {"new", "name", "online", "friends"};
static const char *const accountSortNames[4] = {"Newest", "By name", "Online", "Friends"};

static struct {
    std::map<int, int> asked;       // request number -> what it was
    std::string error, notice;
    // sign in and account screens
    UiField name, password, newPassword, search, about;
    AppScreen after = SCREEN_PROFILE;
    int confirmDelete = 0;
    // users
    std::vector<UserCard> users;
    int total = 0, sort = 0;
    bool usersWanted = true;
    float usersScroll = 0, aboutScroll = 0, placesScroll = 0;
    // profile
    UserProfile profile;
    int profileId = 0;              // asked for; 0: mine
    bool profileWanted = true, editingAbout = false;
    AppScreen profileBack = SCREEN_PICKER;
    std::set<std::string> blocked;  // names whose chat is hidden
    // publishing (the editor)
    int role = -1;                  // mine; -1: not known
    std::vector<UserRole> roles;    // for an admin choosing who may publish
    Node *model = nullptr;          // the dressed character shown on a profile
    std::string modelLook;
} account;

static bool accountSignedIn() { return !browseCurrent().token.empty(); }

static std::vector<std::string> accountSplit(const std::string &line) {
    std::vector<std::string> f(1);
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (c == '\t') f.push_back(std::string());
        else if (c == '\\' && i + 1 < line.size()) {
            char n = line[++i];
            f.back() += n == 't' ? ' ' : n == 'n' ? '\n' : n;
        } else if (c >= 32 && c < 127) {
            f.back() += c;
        }
    }
    return f;
}

static void accountColors(const std::string &text, int out[NET_COLORS]) {
    int c[NET_COLORS] = {24, 23, 24, 24, 119, 119};
    sscanf(text.c_str(), "%d %d %d %d %d %d", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]);
    memcpy(out, c, sizeof(c));
}

static bool accountSend(int what, const std::vector<std::string> &fields) {
    int request = netApi(fields);
    if (request) account.asked[request] = what;
    return request != 0;
}

static std::vector<std::string> accountFields(const std::string &a, const std::string &b = std::string()) {
    std::vector<std::string> f;
    f.push_back(a);
    f.push_back(b);
    return f;
}

static bool accountWaiting(int what) {
    for (std::map<int, int>::iterator it = account.asked.begin(); it != account.asked.end(); ++it)
        if (it->second == what) return true;
    return false;
}

static void accountForget() {
    SavedServer &sv = browseCurrent();
    sv.token.clear();
    sv.user.clear();
    sv.userId = 0;
    account.blocked.clear();
    account.role = -1;
    account.roles.clear();
    account.profileWanted = account.usersWanted = true;
    browseSaveServers();
}

static void accountRefresh() { account.profileWanted = account.usersWanted = true; }

// A new lobby connection: what was asked on the old one is lost.
static void accountConnected() {
    account.asked.clear();
    account.users.clear();
    account.profile = UserProfile();
    account.blocked.clear();
    account.role = -1;
    account.roles.clear();
    accountRefresh();
    if (accountSignedIn()) {
        accountSend(ASKED_WHOAMI, accountFields("whoami", browseCurrent().token));
        accountSend(ASKED_BLOCKED, accountFields("blocked", browseCurrent().token));
    }
}

// The account's look becomes this device's.
static void accountWear(const std::string &colors, const std::string &face) {
    int c[NET_COLORS];
    accountColors(colors, c);
    memcpy(avatar.colors, c, sizeof(c));
    avatar.face = netCleanFace(face);
    avatarSave();
    avatarApply(app.characterModel);
}

// The avatar editor closed.
static void accountSaveAvatar() {
    if (!accountSignedIn()) return;
    char colors[64];
    snprintf(colors, sizeof(colors), "%d %d %d %d %d %d", avatar.colors[0], avatar.colors[1], avatar.colors[2],
             avatar.colors[3], avatar.colors[4], avatar.colors[5]);
    std::vector<std::string> f = accountFields("avatar", browseCurrent().token);
    f.push_back(colors);
    f.push_back(avatar.face);
    accountSend(ASKED_AVATAR, f);
}

static void accountReply(int what, const std::vector<std::vector<std::string> > &rows) {
    SavedServer &sv = browseCurrent();
    switch (what) {
        case ASKED_LOGIN:
            if (rows.empty() || rows[0].size() < 5) return;
            sv.token = rows[0][0];
            sv.userId = atoi(rows[0][1].c_str());
            sv.user = netCleanName(rows[0][2]);
            accountWear(rows[0][3], rows[0][4]);
            browseSaveServers();
            account.password.text.clear();
            appStopTyping();
            accountSend(ASKED_BLOCKED, accountFields("blocked", sv.token));
            accountRefresh();
            account.profileId = 0;
            account.role = -1;
            if (app.screen == SCREEN_SIGNIN) browseGo(account.after);
            break;
        case ASKED_WHOAMI:
            if (rows.empty() || rows[0].size() < 4) return;
            sv.userId = atoi(rows[0][0].c_str());
            sv.user = netCleanName(rows[0][1]);
            accountWear(rows[0][2], rows[0][3]);       // changed on another device
            browseSaveServers();
            break;
        case ASKED_BLOCKED:
            account.blocked.clear();
            for (size_t i = 0; i < rows.size(); i++) account.blocked.insert(rows[i][0]);
            break;
        case ASKED_USERS: {
            if (rows.empty() || rows[0].size() < 3 || rows[0][0] != "total") return;
            account.total = atoi(rows[0][1].c_str());
            if (atoi(rows[0][2].c_str()) != (int)account.users.size()) account.users.clear();
            for (size_t i = 1; i < rows.size() && account.users.size() < 600; i++) {
                if (rows[i].size() < 6) continue;
                UserCard c = {atoi(rows[i][0].c_str()), netCleanName(rows[i][1]), rows[i][2], netCleanFace(rows[i][3]),
                              rows[i][4], rows[i][5]};
                account.users.push_back(c);
            }
            break;
        }
        case ASKED_PROFILE: {
            UserProfile p;
            for (size_t i = 0; i < rows.size(); i++) {
                const std::vector<std::string> &r = rows[i];
                if (r.size() >= 11 && r[0] == "user") {
                    p.id = atoi(r[1].c_str()); p.name = netCleanName(r[2]); p.colors = r[3]; p.face = netCleanFace(r[4]);
                    p.about = r[5]; p.joined = r[6]; p.relation = r[7]; p.place = r[8];
                    p.port = atoi(r[9].c_str()); p.friends = atoi(r[10].c_str());
                } else if (r.size() >= 2 && r[0] == "place") {
                    p.places.push_back(r[1]);
                }
            }
            account.profile = p;
            break;
        }
        case ASKED_RELATION:
            accountRefresh();
            accountSend(ASKED_BLOCKED, accountFields("blocked", sv.token));
            break;
        case ASKED_ROLE:
            if (!rows.empty()) account.role = atoi(rows[0][0].c_str());
            break;
        case ASKED_ROLES:
            account.roles.clear();
            for (size_t i = 0; i < rows.size(); i++) {
                if (rows[i].size() < 3) continue;
                UserRole r = {atoi(rows[i][0].c_str()), atoi(rows[i][2].c_str()), netCleanName(rows[i][1])};
                account.roles.push_back(r);
            }
            break;
        case ASKED_SETROLE:
            account.notice = "Saved.";
            break;
        case ASKED_ABOUT:
            account.editingAbout = false;
            appStopTyping();
            account.profileWanted = true;
            break;
        case ASKED_PASSWORD:
            account.password.text.clear();
            account.newPassword.text.clear();
            appStopTyping();
            account.notice = "Password changed.";
            break;
        case ASKED_LOGOUT:
        case ASKED_DELETE:
            accountForget();
            account.password.text.clear();
            appStopTyping();
            if (what == ASKED_DELETE) account.notice = "The account is deleted.";
            browseGo(SCREEN_PICKER);
            break;
        default:
            break;
    }
}

// Once a frame: take the answers that arrived.
static void accountUpdate() {
    for (size_t i = 0; i < net.replies.size(); i++) {
        std::map<int, int>::iterator it = account.asked.find(net.replies[i].request);
        if (it == account.asked.end()) continue;
        int what = it->second;
        account.asked.erase(it);
        const std::string &text = net.replies[i].text;
        std::vector<std::vector<std::string> > rows;
        size_t at = 0;
        for (size_t end; (end = text.find('\n', at)) != std::string::npos; at = end + 1)
            rows.push_back(accountSplit(text.substr(at, end - at)));
        if (rows.empty()) continue;
        if (rows[0][0] != "ok") {
            std::string why = rows[0].size() > 1 ? rows[0][1] : "The server had a problem";
            if (why == "Please sign in again") accountForget();
            if (what != ASKED_BLOCKED) account.error = why;
            if (what == ASKED_LOGOUT) { accountForget(); browseGo(SCREEN_PICKER); }
            continue;
        }
        rows.erase(rows.begin());
        accountReply(what, rows);
    }
    net.replies.clear();
}

// ---- screens ---------------------------------------------------------------------------

// Several lines of text in a box; Enter starts a new line.
static void uiTextArea(float x, float y, float w, float h, UiField &f, const char *placeholder) {
    float s = uiScale(), size = 18 * s, line = 21 * s;
    if (uiButton(x, y, w, h, "", true, true)) appType(&f);
    uiRect(x + 2 * s, y + 2 * s, w - 4 * s, h - 4 * s, uiRGBA(255, 255, 255, 235));
    std::string text = f.text + (uiTyping == &f ? "_" : "");
    std::vector<std::string> lines = browseWrap(text.empty() ? placeholder : text, size, w - 24 * s);
    size_t most = (size_t)((h - 10 * s) / line), first = lines.size() > most ? lines.size() - most : 0;
    for (size_t i = first; i < lines.size(); i++)
        uiText(x + 10 * s, y + 6 * s + (i - first) * line, size, lines[i].c_str(),
               f.text.empty() && uiTyping != &f ? uiRGBA(110, 110, 110) : uiRGBA(20, 20, 20));
}

// A face in an avatar's head colour.
static void accountFace(float cx, float cy, float r, const std::string &colors) {
    int c[NET_COLORS];
    accountColors(colors, c);
    unsigned char rgba[4];
    brickColorRGBA(c[0], 0, rgba);
    uiCircle(cx, cy, r, uiRGBA(rgba[0], rgba[1], rgba[2]));
    if (faceTex) uiQuad(faceTex, cx - r, cy - r, cx + r, cy + r, 0, 0, 1, 1, uiRGBA(255, 255, 255));
}

static void accountMessage(float x, float y, float w) {
    float s = uiScale();
    if (!account.error.empty()) uiTextFit(x, y, 19 * s, account.error.c_str(), w, uiRGBA(255, 130, 110));
    else if (!account.notice.empty()) uiTextFit(x, y, 19 * s, account.notice.c_str(), w, uiRGBA(150, 230, 150));
}

// Screens that need the lobby: false (and says why) until it is there.
static bool accountReady() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    if (browseAddressNow().empty()) { browseGo(SCREEN_PICKER); return false; }
    if (net.stage == NET_OFF) browseConnect();
    if (net.stage == NET_LOBBY && net.accounts) return true;
    const char *why = net.stage == NET_FAILED ? net.error.c_str() :
                      net.stage == NET_LOBBY ? "This server has no accounts." : "Connecting...";
    uiTextFit(w * 0.5f, h * 0.45f, 24 * s, why, w - 40 * s, UI_TEXT, UI_CENTER);
    if (net.stage == NET_FAILED && uiButton(w * 0.5f - 100 * s, h * 0.6f, 200 * s, 52 * s, "Try again", false, true)) netClose();
    return false;
}

static void accountGo(AppScreen screen) {
    account.error.clear();
    account.notice.clear();
    account.confirmDelete = 0;
    account.editingAbout = false;
    appStopTyping();
    browseGo(screen);
}

static void accountOpenProfile(int id, AppScreen back) {
    account.profileId = id;
    account.profileBack = back;
    account.profile = UserProfile();
    account.profileWanted = true;
    account.aboutScroll = account.placesScroll = 0;
    accountGo(SCREEN_PROFILE);
}

// The name button on the home screen.
static void accountOpenMine() {
    if (browse.online && net.stage == NET_LOBBY && net.accounts) {
        if (accountSignedIn()) { accountOpenProfile(0, SCREEN_PICKER); return; }
        account.after = SCREEN_PROFILE;
        account.profileId = 0;
        account.profileBack = SCREEN_PICKER;
        account.profileWanted = true;
        accountGo(SCREEN_SIGNIN);
        return;
    }
    avatarOpen(app.characterModel);         // no server with accounts: just the avatar
    app.avatarBack = SCREEN_PICKER;
    browseGo(SCREEN_AVATAR);
}

static void accountSubmit(bool create) {
    if (account.name.text.empty() || account.password.text.empty()) {
        account.error = "Enter a name and a password";
        return;
    }
    account.error.clear();
    if (accountWaiting(ASKED_LOGIN)) return;
    std::vector<std::string> f = accountFields(create ? "register" : "login", account.name.text);
    f.push_back(account.password.text);
#ifdef OB_GLES
    f.push_back("phone");
#else
    f.push_back("computer");
#endif
    if (create) {
        char colors[64];
        snprintf(colors, sizeof(colors), "%d %d %d %d %d %d", avatar.colors[0], avatar.colors[1], avatar.colors[2],
                 avatar.colors[3], avatar.colors[4], avatar.colors[5]);
        f.push_back(colors);
        f.push_back(avatar.face);
    }
    if (!accountSend(ASKED_LOGIN, f)) account.error = "Not connected to the server";
}

static void accountSignInScreen() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height;
    browseBackground(150);
    bool back = browseBack();
    uiText(w * 0.5f, 16 * s, 32 * s, "Sign in", UI_TEXT, UI_CENTER);
    if (accountReady()) {
        float fw = 440 * s, x = w * 0.5f - fw * 0.5f, y = 62 * s;
        // Kept high, above an on-screen keyboard
        uiField(x, y, fw, 44 * s, account.name, "Name");
        uiField(x, y + 52 * s, fw, 44 * s, account.password, "Password");
        float by = y + 104 * s, bw = (fw - 10 * s) * 0.5f;
        bool in = uiButton(x, by, bw, 48 * s, "Sign in", false, true) || account.password.entered;
        bool create = uiButton(x + bw + 10 * s, by, bw, 48 * s, "Create account", false, true);
        if (account.name.entered) appType(&account.password);
        account.name.entered = account.password.entered = false;
        accountMessage(x, by + 56 * s, fw);
        if (accountWaiting(ASKED_LOGIN)) uiText(x, by + 56 * s, 19 * s, "Please wait...", UI_TEXT_DIM);
        float low = h - 66 * s;
        uiTextFit(w * 0.5f, low - 28 * s, 16 * s, "Accounts belong to this server. Don't reuse an important password.",
                  w - 30 * s, UI_TEXT_DIM, UI_CENTER);
        if (uiButton(x, low, bw, 50 * s, "Change avatar", false, true)) {
            appStopTyping();
            avatarOpen(app.characterModel);
            app.avatarBack = SCREEN_SIGNIN;
            browseGo(SCREEN_AVATAR);
        }
        if (uiButton(x + bw + 10 * s, low, bw, 50 * s, "Players", false, true)) accountGo(SCREEN_USERS);
        if (in) accountSubmit(false);
        else if (create) accountSubmit(true);
    }
    if (back) accountGo(SCREEN_PICKER);
}

static void accountUsersScreen() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height, barH = 58 * s;
    browseBackground(150);
    bool ready = accountReady();
    if (ready && account.usersWanted && !accountWaiting(ASKED_USERS)) {
        account.usersWanted = false;
        account.users.clear();
        std::vector<std::string> f = accountFields("users", browseCurrent().token);
        f.push_back(account.search.text);
        f.push_back(accountSorts[account.sort]);
        f.push_back("0");
        accountSend(ASKED_USERS, f);
    }
    float cardW = (w - 24 * s - 28 * s - 12 * s) * 0.5f, cardH = 72 * s, gap = 12 * s, top = barH + 10 * s;
    float viewH = h - top - 6 * s;
    int shown = (int)account.users.size();
    bool more = account.total > shown;
    float contentH = ((shown + (more ? 1 : 0) + 1) / 2) * (cardH + gap);
    int open = -1;
    bool loadMore = false;
    if (ready) {
        browseScroll(12 * s, top, w - 24 * s, viewH, contentH, account.usersScroll);
        for (int i = 0; i < shown + (more ? 1 : 0); i++) {
            float x = 12 * s + (i % 2) * (cardW + gap), y = top + (i / 2) * (cardH + gap) - account.usersScroll;
            if (y < top - 1 || y + cardH > h + 1) continue;      // whole cards only
            if (i == shown) { loadMore = uiButton(x, y, cardW, cardH, "More players"); continue; }
            const UserCard &c = account.users[i];
            if (uiButton(x, y, cardW, cardH, "")) open = c.id;
            accountFace(x + 38 * s, y + cardH * 0.5f, 25 * s, c.colors);
            uiTextFit(x + 76 * s, y + 12 * s, 26 * s, c.name.c_str(), cardW - 86 * s, UI_TEXT);
            const char *note = c.relation == "incoming" ? "wants to be friends" : !c.place.empty() ? c.place.c_str() :
                               c.relation == "friend" ? "friend" : c.relation == "requested" ? "request sent" :
                               c.relation == "blocked" ? "blocked" : c.relation == "self" ? "you" : "";
            uiTextFit(x + 76 * s, y + 43 * s, 17 * s, note, cardW - 86 * s,
                      c.relation == "incoming" ? uiRGBA(255, 215, 90) : !c.place.empty() ? uiRGBA(150, 230, 150) : UI_TEXT_DIM);
        }
        if (!shown)
            uiText(w * 0.5f, top + 40 * s, 22 * s, accountWaiting(ASKED_USERS) ? "Loading..." :
                   account.sort == 3 ? "No friends or requests yet." : "No players found.", UI_TEXT_DIM, UI_CENTER);
        accountMessage(12 * s, h - 24 * s, w - 24 * s);
    }
    // < Back | Search | Your profile | Sort
    uiRect(0, 0, w, barH, uiRGBA(16, 24, 40, 235));
    uiRect(0, barH - 3 * s, w, 3 * s, UI_TEXT);
    bool back = browseBack();
    float x = 116 * s, bh = 46 * s, sw = w * 0.34f;
    if (uiField(x, 8 * s, sw, bh, account.search, "Search")) account.usersWanted = true;
    account.search.entered = false;
    float px = x + sw + 8 * s, pw = w * 0.26f;
    bool mine = uiButton(px, 8 * s, pw, bh, accountSignedIn() ? "Your profile" : "Sign in", false, true);
    if (uiButton(px + pw + 8 * s, 8 * s, w - px - pw - 18 * s, bh, accountSortNames[account.sort], false, true)) {
        account.sort = (account.sort + 1) % 4;
        account.usersWanted = true;
        account.usersScroll = 0;
    }
    if (loadMore && !accountWaiting(ASKED_USERS)) {
        std::vector<std::string> f = accountFields("users", browseCurrent().token);
        f.push_back(account.search.text);
        f.push_back(accountSorts[account.sort]);
        char at[16];
        snprintf(at, sizeof(at), "%d", shown);
        f.push_back(at);
        accountSend(ASKED_USERS, f);
    }
    if (open >= 0) accountOpenProfile(open, SCREEN_USERS);
    else if (mine) {
        if (accountSignedIn()) accountOpenProfile(0, SCREEN_USERS);
        else { account.after = SCREEN_USERS; accountGo(SCREEN_SIGNIN); }
    } else if (back) accountGo(SCREEN_PICKER);
}

// The character on the left of a profile (drawn after the widgets).
static void accountDressModel(const UserProfile &p) {
    std::string look = p.colors + "|" + p.face;
    if (account.model && account.modelLook == look) return;
    if (account.model) deleteTree(account.model);
    account.model = cloneTree(app.characterModel);
    account.modelLook = look;
    int c[NET_COLORS];
    accountColors(p.colors, c);
    avatarDress(account.model, c, p.face);
}

static void accountRelate(const char *action) {
    std::vector<std::string> f = accountFields(action, browseCurrent().token);
    char id[16];
    snprintf(id, sizeof(id), "%d", account.profile.id);
    f.push_back(id);
    account.error.clear();
    accountSend(ASKED_RELATION, f);
}

static void accountProfileScreen() {
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height, barH = 58 * s;
    browseBackground(150);
    bool ready = accountReady();
    if (ready && account.profileWanted && !accountWaiting(ASKED_PROFILE)) {
        if (account.profileId == 0 && !accountSignedIn()) { account.after = SCREEN_PROFILE; accountGo(SCREEN_SIGNIN); return; }
        account.profileWanted = false;
        std::vector<std::string> f = accountFields("profile", browseCurrent().token);
        char id[16];
        snprintf(id, sizeof(id), "%d", account.profileId);
        f.push_back(id);
        accountSend(ASKED_PROFILE, f);
    }
    const UserProfile &p = account.profile;
    bool have = ready && p.id >= 0, self = have && p.relation == "self";
    const char *relation = nullptr, *label = nullptr, *joinPlace = nullptr;
    bool block = false, edit = false, signOut = false, avatarButton = false, settings = false, join = false;
    int playPlace = -1;
    app.profilePreview = false;
    if (have) {
        // ---- left: the avatar ----
        float lx = 10 * s, ly = barH + 8 * s, lw = w * 0.38f, lh = h - ly - 66 * s;
        accountDressModel(p);
        avatar.viewX = lx; avatar.viewY = ly; avatar.viewW = lw; avatar.viewH = lh;
        app.profilePreview = true;
        if (ui.pressedThisFrame) avatar.dragX = ui.pressX;
        if ((ui.pointerDown || ui.releasedThisFrame) && uiInside(lx, ly, lw, lh, ui.pressX, ui.pressY)) {
            avatar.yaw = fmodf(avatar.yaw + (ui.px - avatar.dragX) * 0.8f / s, 360.0f);
            avatar.dragX = ui.px;
        }
        float by = h - 58 * s;
        if (self) {
            float bw = (lw - 12 * s) / 3;
            avatarButton = uiButton(lx, by, bw, 50 * s, "Avatar", false, true);
            settings = uiButton(lx + bw + 6 * s, by, bw, 50 * s, "Account", false, true);
            signOut = uiButton(lx + 2 * (bw + 6 * s), by, bw, 50 * s, "Sign out", false, true);
        } else if (!p.place.empty()) {
            join = browsePlayButton(lx, by, lw, 50 * s, "Join");
            joinPlace = p.place.c_str();
        } else {
            uiText(lx + lw * 0.5f, by + 16 * s, 19 * s, "Not playing", UI_TEXT_DIM, UI_CENTER);
        }
        // ---- right: about me, places ----
        float rx = lx + lw + 12 * s, rw = w - rx - 10 * s, y = barH + 8 * s, bh = 44 * s;
        uiText(rx, y + 10 * s, 26 * s, "About me", UI_TEXT);
        float ax = rx + 150 * s, aw = rw - 150 * s;
        if (self) {
            edit = uiButton(ax + aw - 120 * s, y, 120 * s, bh, account.editingAbout ? "Save" : "Edit", account.editingAbout, true);
        } else if (accountSignedIn()) {
            relation = p.relation == "friend" ? "unfriend" : p.relation == "requested" ? "unfriend" :
                       p.relation == "blocked" ? "unblock" : "friend";
            label = p.relation == "friend" ? "Unfriend" : p.relation == "requested" ? "Cancel request" :
                    p.relation == "incoming" ? "Accept friend" : p.relation == "blocked" ? "Unblock" : "Add friend";
            float blockW = p.relation == "blocked" ? 0 : 84 * s;
            if (!uiButton(ax, y, aw - blockW - (blockW > 0 ? 6 * s : 0), bh, label, p.relation == "incoming", true)) relation = nullptr;
            if (blockW > 0) block = uiButton(ax + aw - blockW, y, blockW, bh, "Block", false, true);
        } else if (uiButton(ax, y, aw, bh, "Sign in to add", false, true)) {
            account.after = SCREEN_PROFILE;
            accountGo(SCREEN_SIGNIN);
            return;
        }
        y += bh + 8 * s;
        float ah = (h - y) * 0.46f;
        uiRect(rx, y, rw, ah, uiRGBA(0, 0, 0, 130));
        if (account.editingAbout) {
            uiTextArea(rx, y, rw, ah, account.about, "Write something about yourself");
        } else {
            std::vector<std::string> lines = browseWrap(p.about.empty() ? "Nothing here yet." : p.about, 18 * s, rw - 40 * s);
            float line = 21 * s;
            browseScroll(rx, y + 6 * s, rw - 4 * s, ah - 12 * s, lines.size() * line, account.aboutScroll);
            for (size_t i = 0; i < lines.size(); i++) {
                float ty = y + 6 * s + i * line - account.aboutScroll;
                if (ty >= y && ty + line <= y + ah + 2 * s) uiText(rx + 10 * s, ty, 18 * s, lines[i].c_str(), UI_TEXT_DIM);
            }
        }
        y += ah + 8 * s;
        char info[96];
        snprintf(info, sizeof(info), "joined %s, %d friend%s", p.joined.c_str(), p.friends, p.friends == 1 ? "" : "s");
        uiText(rx, y, 24 * s, "Places", UI_TEXT);
        uiTextFit(rx + rw, y + 5 * s, 15 * s, info, rw - 90 * s, UI_TEXT_DIM, UI_RIGHT);
        y += 30 * s;
        float ph = h - y - 28 * s, row = 40 * s;
        browseScroll(rx, y, rw, ph, ((p.places.size() + 1) / 2) * (row + 6 * s), account.placesScroll);
        for (size_t i = 0; i < p.places.size(); i++) {
            float pw = (rw - 26 * s) * 0.5f, px = rx + (i % 2) * (pw + 6 * s), py = y + (i / 2) * (row + 6 * s) - account.placesScroll;
            if (py < y - 1 || py + row > y + ph + 1) continue;
            if (uiButton(px, py, pw, row, p.places[i].c_str()))
                for (size_t k = 0; k < net.places.size(); k++) if (net.places[k].name == p.places[i]) playPlace = (int)k;
        }
        if (p.places.empty()) uiText(rx, y + 6 * s, 18 * s, "No places yet.", UI_TEXT_DIM);
        if (!p.place.empty() && !self && account.error.empty())
            uiTextFit(rx, h - 24 * s, 19 * s, ("Playing " + p.place).c_str(), rw, uiRGBA(150, 230, 150));
        else accountMessage(rx, h - 24 * s, rw);
    } else if (ready) {
        uiText(w * 0.5f, h * 0.45f, 22 * s, accountWaiting(ASKED_PROFILE) ? "Loading..." : account.error.c_str(),
               UI_TEXT, UI_CENTER);
    }
    // < Back | Players | name
    uiRect(0, 0, w, barH, uiRGBA(16, 24, 40, 235));
    uiRect(0, barH - 3 * s, w, 3 * s, UI_TEXT);
    bool back = browseBack();
    bool players = uiButton(116 * s, 8 * s, 150 * s, 46 * s, "Players", false, true);
    if (have) uiTextFit(284 * s, 15 * s, 32 * s, p.name.c_str(), w - 296 * s, UI_TEXT);

    if (relation) accountRelate(relation);
    else if (block) accountRelate("block");
    if (edit) {
        if (account.editingAbout) {
            std::vector<std::string> f = accountFields("about", browseCurrent().token);
            f.push_back(account.about.text);
            accountSend(ASKED_ABOUT, f);
        } else {
            account.editingAbout = true;
            account.about.text = p.about;
            appType(&account.about);
        }
    }
    if (signOut) accountSend(ASKED_LOGOUT, accountFields("logout", browseCurrent().token));
    if (settings) { account.password.text.clear(); account.newPassword.text.clear(); accountGo(SCREEN_ACCOUNT); return; }
    if (avatarButton) {
        avatarOpen(app.characterModel);
        app.avatarBack = SCREEN_PROFILE;
        account.profileWanted = true;
        browseGo(SCREEN_AVATAR);
        return;
    }
    if (join && joinPlace)
        for (size_t k = 0; k < net.places.size(); k++)
            if (net.places[k].name == joinPlace) { browsePlay((int)k, p.port); return; }
    if (playPlace >= 0) { browse.online = true; browseOpenPlace(playPlace); return; }
    if (players) accountGo(SCREEN_USERS);
    else if (back) {
        if (account.profileBack == SCREEN_USERS) accountGo(SCREEN_USERS);
        else accountGo(SCREEN_PICKER);
    }
}

static void accountSettingsScreen() {
    float s = uiScale(), w = (float)ui.width;
    browseBackground(150);
    bool back = browseBack();
    uiText(w * 0.5f, 16 * s, 32 * s, "Account", UI_TEXT, UI_CENTER);
    if (accountReady()) {
        if (!accountSignedIn()) { accountGo(SCREEN_PICKER); return; }
        float fw = 440 * s, x = w * 0.5f - fw * 0.5f, y = 62 * s;
        uiField(x, y, fw, 44 * s, account.password, "Current password");
        uiField(x, y + 52 * s, fw, 44 * s, account.newPassword, "New password");
        bool change = uiButton(x, y + 104 * s, fw, 46 * s, "Change password", false, true) || account.newPassword.entered;
        if (account.password.entered) appType(&account.newPassword);
        account.password.entered = account.newPassword.entered = false;
        bool remove = uiButton(x, y + 190 * s, fw, 46 * s,
                               account.confirmDelete ? "Tap again: delete for good" : "Delete this account", false, true);
        uiTextFit(x, y + 244 * s, 16 * s, "Deleting needs your current password above. It can't be undone.", fw, UI_TEXT_DIM);
        accountMessage(x, y + 268 * s, fw);
        if (change) {
            std::vector<std::string> f = accountFields("password", browseCurrent().token);
            f.push_back(account.password.text);
            f.push_back(account.newPassword.text);
            account.error.clear();
            account.notice.clear();
            accountSend(ASKED_PASSWORD, f);
        }
        if (remove) {
            if (account.password.text.empty()) account.error = "Enter your current password first";
            else if (!account.confirmDelete) account.confirmDelete = 1;
            else {
                account.confirmDelete = 0;
                std::vector<std::string> f = accountFields("delete", browseCurrent().token);
                f.push_back(account.password.text);
                accountSend(ASKED_DELETE, f);
            }
        }
    }
    if (back) accountOpenProfile(0, SCREEN_PICKER);
}

#endif // _ACCOUNTS_H_
