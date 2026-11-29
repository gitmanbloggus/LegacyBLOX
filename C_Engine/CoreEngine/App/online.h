/*
    Playing online: the other players' characters, the name tags and player list,
    and finding the server's place on this device.
*/

#ifndef _ONLINE_H_
#define _ONLINE_H_

#include "../Net/client.h"
#include "worldsync.h"

struct OnlineLook {
    int id;
    std::string name;
    Node *model;                    // a dressed copy of the character
    std::vector<CharPart> parts;
};

static std::vector<OnlineLook> onlineLooks;
static std::string onlineNotice;
static double onlineNoticeUntil = 0;

static void onlineClearLooks() {
    for (size_t i = 0; i < onlineLooks.size(); i++) deleteTree(onlineLooks[i].model);
    onlineLooks.clear();
    onlineNotice.clear();
}

// A character model for each player in the game, made and removed as they come and go.
static void onlineSyncLooks(Node *characterModel) {
    for (size_t i = 0; i < onlineLooks.size();) {
        NetPlayer *p = netFindPlayer(onlineLooks[i].id);
        if (p && p->name == onlineLooks[i].name) { i++; continue; }
        deleteTree(onlineLooks[i].model);
        onlineLooks.erase(onlineLooks.begin() + i);
    }
    if (!characterModel) return;
    for (size_t i = 0; i < net.players.size(); i++) {
        const NetPlayer &p = net.players[i];
        bool have = false;
        for (size_t k = 0; k < onlineLooks.size() && !have; k++) have = onlineLooks[k].id == p.id;
        if (have) continue;
        OnlineLook l;
        l.id = p.id;
        l.name = p.name;
        l.model = cloneTree(characterModel);
        std::string face = p.face;
        if (face != "classic" && face != "none") {      // a face this device doesn't have
            std::string path = std::string(contentDir) + "/textures/faces/" + face;
            struct stat st;
            if (stat(path.c_str(), &st)) face = "classic";
        }
        avatarDress(l.model, p.colors, face);
        characterParts(l.model, l.parts);
        onlineLooks.push_back(l);
    }
}

static void onlineDrawPlayers() {
    double now = platformTime();
    for (size_t i = 0; i < onlineLooks.size(); i++) {
        NetPlayer *p = netFindPlayer(onlineLooks[i].id);
        NetCharState s;
        if (!p || !netPlayerState(*p, now, s) || (s.flags & NET_FLAG_DEAD)) continue;
        characterDraw(onlineLooks[i].parts, v3(s.x, s.y, s.z), s.yaw, s.walkPhase, s.walkAmount, s.airAmount,
                      (s.flags & NET_FLAG_FORCEFIELD) != 0);
    }
}

// Once a frame while playing: send where we are and keep the others up to date.
static void onlineUpdate(Node *characterModel, bool dead) {
    double now = platformTime();
    NetCharState s;
    s.x = player.pos.x; s.y = player.pos.y; s.z = player.pos.z;
    s.yaw = player.yaw;
    s.walkPhase = player.walkPhase; s.walkAmount = player.walkAmount; s.airAmount = player.airAmount;
    s.flags = (player.forcefield > 0 ? NET_FLAG_FORCEFIELD : 0) | (dead ? NET_FLAG_DEAD : 0);
    netSendState(s, now);
    onlineSyncLooks(characterModel);
    if (!net.notices.empty()) {
        onlineNotice = net.notices.back();
        onlineNoticeUntil = now + 4;
        net.notices.clear();
    }
}

// Names above the other players' heads. fov: vertical, degrees.
static void onlineDrawNames(float fov) {
    double now = platformTime();
    float s = uiScale(), w = (float)ui.width, h = (float)ui.height, t = tanf(fov * 0.5f * (float)M_PI / 180.0f);
    V3 fwd = v3norm(v3sub(player.camTarget, player.camEye));
    V3 right = v3norm(v3cross(fwd, v3(0, 1, 0))), up = v3cross(right, fwd);
    for (size_t i = 0; i < net.players.size(); i++) {
        NetCharState st;
        if (!netPlayerState(net.players[i], now, st) || (st.flags & NET_FLAG_DEAD)) continue;
        V3 d = v3sub(v3(st.x, st.y + 6.2f, st.z), player.camEye);
        float z = v3dot(d, fwd), dist = v3len(d);
        if (z < 1 || dist > 150) continue;
        float x = (v3dot(d, right) / z / (t * w / h) + 1) * 0.5f * w, y = (1 - v3dot(d, up) / z / t) * 0.5f * h;
        float size = 18 * s;
        uiText(x + s, y - size + s, size, net.players[i].name.c_str(), uiRGBA(0, 0, 0, 200), UI_CENTER);
        uiText(x, y - size, size, net.players[i].name.c_str(), UI_TEXT, UI_CENTER);
    }
}

// The player list (top right), the ping and "X joined" notices.
static void onlineHud(float top) {
    float s = uiScale(), w = (float)ui.width, lw = 170 * s, row = 22 * s, x = w - lw - 8 * s;
    int shown = (int)net.players.size() < 8 ? (int)net.players.size() : 8;
    uiRect(x, top, lw, (shown + 2) * row + 6 * s, uiRGBA(0, 0, 0, 110));
    uiTextFit(x + 8 * s, top + 4 * s, 18 * s, net.name.c_str(), lw - 16 * s, UI_FOCUS);
    for (int i = 0; i < shown; i++)
        uiTextFit(x + 8 * s, top + 4 * s + (i + 1) * row, 18 * s, net.players[i].name.c_str(), lw - 16 * s, UI_TEXT);
    char text[64];
    if ((int)net.players.size() > shown) snprintf(text, sizeof(text), "+%d more   %d ms", (int)net.players.size() - shown, net.ping);
    else snprintf(text, sizeof(text), "%d ms", net.ping);
    uiText(w - 16 * s, top + 8 * s + (shown + 1) * row, 15 * s, text, UI_TEXT_DIM, UI_RIGHT);
    if (!onlineNotice.empty() && platformTime() < onlineNoticeUntil)
        uiText(w * 0.5f, 58 * s, 20 * s, onlineNotice.c_str(), UI_TEXT, UI_CENTER);
}

// ---- the server's place on this device ------------------------------------------

static bool onlineFileMatches(const std::string &path, uint32_t size, uint64_t hash) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    bool match = ftell(f) == (long)size;
    if (match) {
        std::vector<unsigned char> data(size);
        fseek(f, 0, SEEK_SET);
        match = fread(data.data(), 1, size, f) == size && netHash(data.data(), size) == hash;
    }
    fclose(f);
    return match;
}

// Downloaded places are kept under their hash, away from the player's own files.
static std::string onlineCachePath(uint64_t hash) {
    char name[40];
    snprintf(name, sizeof(name), "/cache/%08x%08x.rbxl", (unsigned)(hash >> 32), (unsigned)hash);
    return libraryDir() + name;
}

static bool onlineSavePlace(const std::string &path) {
    mkdir(libraryDir().c_str(), 0755);
    mkdir((libraryDir() + "/cache").c_str(), 0755);
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(net.place.data(), 1, net.place.size(), f) == net.place.size();
    return fclose(f) == 0 && ok;
}

#endif // _ONLINE_H_
