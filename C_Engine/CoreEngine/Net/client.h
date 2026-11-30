/*
    LegacyBLOX network client: one connection to a game server, polled once a
    frame (nothing blocks except looking up a host name). See protocol.h.
*/

#ifndef _NET_CLIENT_H_
#define _NET_CLIENT_H_

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <algorithm>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include "replicate.h"      // needs the engine's nodes.h first
#include "guiwire.h"
#include "tls.h"
#include "web.h"

#define NET_CONNECT_TIMEOUT 10.0
#define NET_SILENCE_TIMEOUT 15.0
#define NET_DELAY           0.12        // others are shown this far in the past, to smooth them
#define NET_SAMPLES         16

enum NetStage {
    NET_OFF, NET_CONNECTING, NET_JOINING,       // waiting for WELCOME
    NET_LOBBY,                                  // choosing from a lobby's places
    NET_STARTING,                               // chosen: waiting for a server to run it
    NET_REDIRECT_READY,                         // the app connects to net.redirect
    NET_WELCOMED,                               // the app finds or asks for the place
    NET_DOWNLOADING, NET_DOWNLOADED,            // the app saves and loads it
    NET_PLAYING, NET_FAILED
};

struct NetSample { double time; NetCharState s; };

struct NetPlayer {
    int id;
    std::string name, face;
    int colors[NET_COLORS];
    NetSample samples[NET_SAMPLES];
    int count = 0;                  // samples held, oldest first
};

struct NetPlace {
    std::string name;
    uint32_t modified;
    int players, servers, maxPlayers;
    uint64_t picture;
};

struct NetInstance { int id, number, players; unsigned flags; };

struct NetSound {
    uint32_t key;
    unsigned flags, volume;
    std::string id;
};

struct NetExplosion { float x, y, z, radius; };

struct NetReply { int request; std::string text; };

struct NetPushed { uint32_t number; int kind; RepBody body; };

enum NetPublishing { PUBLISH_NONE, PUBLISH_ASKING, PUBLISH_SENDING, PUBLISH_DONE, PUBLISH_REFUSED };

struct NetClient {
    TlsLink *tls = nullptr;                 // the lobby connection is encrypted
    bool secure = false;
    std::string expected, fingerprint;      // the server's key: remembered, and seen now
    std::string ticket;                     // to show the instance we were sent to
    bool accounts = false;                  // the lobby offers them
    std::vector<NetReply> replies;          // answers to netApi, whole
    std::string partial;
    int nextRequest = 1;
    size_t apiOutstanding = 0;
    NetStage stage = NET_OFF;
    std::string error;
    std::string host;                       // where we connected, for redirects
    std::vector<NetPlace> places;           // a lobby's
    std::string serverName, sorry;          // sorry: why the last pick failed
    int viewing = -1;                       // the place whose details were asked for
    int detailsPlace = -1;                  // and whose details these are
    std::string description;
    std::vector<NetInstance> instances;
    int picturePlace = -1;                  // being downloaded, or done
    uint32_t pictureSize = 0;
    std::vector<unsigned char> picture;
    int redirect = 0;                       // port
    int tcp = -1, udp = -1;
    std::vector<unsigned char> in, out;
    // A web connection: frames wrapped as WebSocket messages
    bool web = false;
    int webStage = 0;                       // 0: not asked yet, 1: asked, 2: open
    std::string webBase, webPath, webKey;   // the address without a path, the path, our handshake key
    std::vector<unsigned char> webIn, wire; // as received, and waiting to go
    double since = 0, heard = 0, nextSend = 0;

    int id = 0;
    uint64_t token = 0;
    std::string name, placeName;
    uint32_t placeSize = 0;
    uint64_t placeHash = 0;
    std::vector<unsigned char> place;       // being downloaded

    std::vector<NetPlayer> players;         // everyone else
    std::vector<std::string> notices;       // "X joined", for the app to show
    uint32_t seq = 0, snapshotTime = 0;
    double clockOffset = 0;                 // server clock - ours, seconds
    bool clockKnown = false;
    int ping = 0;                           // ms, as the server measures it

    // From the server, for the app to apply to its world
    std::vector<std::vector<unsigned char> > world;     // NET_WORLD payloads, in order
    std::vector<RepBody> bodies;
    uint32_t bodyTime = 0;
    bool selfFresh = false, teleported = false;
    float health = 100, maxHealth = 100, walkSpeed = 16;
    unsigned selfFlags = 0;
    float teleport[3];
    std::vector<std::pair<int, std::string> > chats;    // who said what, for the app
    std::vector<NetSound> sounds;
    std::vector<NetExplosion> explosions;
    std::vector<GuiElem> gui;           // my screen GUI, as the server last sent it
    unsigned guiSerial = 0;
    // Doing the server's physics
    bool source = false;
    std::vector<NetPushed> pushes;      // what the server did to assemblies, for the app
    uint32_t sourceSeq = 0;
    // A place being published
    int publishing = 0;                 // NetPublishing
    std::string publishWhy;             // why not, or the name it went up as
    std::vector<unsigned char> publishData;
    size_t publishSent = 0;
};

static NetClient net;

static void netClose() {
    tlsClose(net.tls);
    if (net.tcp >= 0) close(net.tcp);
    if (net.udp >= 0) close(net.udp);
    net = NetClient();
}

static void netFail(const std::string &why) {
    netClose();
    net.stage = NET_FAILED;
    net.error = why;
}

static void netSend(int type, const NetWriter &w) { netFrame(net.out, type, w); }

// "host" or "host:port"
static bool netParseAddress(const std::string &address, std::string &host, int &port) {
    size_t colon = address.rfind(':');
    host = address.substr(0, colon);
    port = NET_PORT;
    if (colon != std::string::npos) port = atoi(address.c_str() + colon + 1);
    return !host.empty() && port > 0 && port < 65536;
}

// "wss://host[:port][/path]", or ws:// (not encrypted: only to this machine)
static bool netIsWeb(const std::string &address) {
    return address.compare(0, 6, "wss://") == 0 || address.compare(0, 5, "ws://") == 0 ||
           address.compare(0, 8, "https://") == 0;
}

static bool netParseWeb(const std::string &address, std::string &host, int &port, bool &secure, std::string &base,
                        std::string &path) {
    size_t at = address.find("://") + 3, slash = address.find('/', at);
    secure = address.compare(0, 3, "ws:") != 0;
    base = address.substr(0, slash);
    path = slash == std::string::npos ? "/" : address.substr(slash);
    std::string where = address.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
    size_t colon = where.rfind(':');
    host = where.substr(0, colon);
    port = colon == std::string::npos ? (secure ? 443 : 80) : atoi(where.c_str() + colon + 1);
    if (!secure && host != "127.0.0.1" && host != "localhost") return false;
    return !host.empty() && port > 0 && port < 65536;
}

// secure: a lobby, over TLS, whose key must be `expected` if that is known.
static void netConnect(const std::string &address, const std::string &name, const int *colors,
                       const std::string &face, double now, bool secure, const std::string &expected = std::string(),
                       const std::string &ticket = std::string()) {
    netClose();
    std::string host, base, path;
    int port;
    bool web = netIsWeb(address), webSecure = false;
    if (web ? !netParseWeb(address, host, port, webSecure, base, path) : !netParseAddress(address, host, port)) {
        netFail("That isn't a server address");
        return;
    }
    char service[16];
    snprintf(service, sizeof(service), "%d", port);
    struct addrinfo hints, *found = nullptr;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), service, &hints, &found) || !found) { netFail("Can't find " + host); return; }

    net.tcp = socket(AF_INET, SOCK_STREAM, 0);
    net.udp = socket(AF_INET, SOCK_DGRAM, 0);
    bool ok = net.tcp >= 0 && net.udp >= 0;
    if (ok) {
        fcntl(net.tcp, F_SETFL, fcntl(net.tcp, F_GETFL, 0) | O_NONBLOCK);
        fcntl(net.udp, F_SETFL, fcntl(net.udp, F_GETFL, 0) | O_NONBLOCK);
        int one = 1;
        setsockopt(net.tcp, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        ok = connect(net.udp, found->ai_addr, found->ai_addrlen) == 0 &&
             (connect(net.tcp, found->ai_addr, found->ai_addrlen) == 0 || errno == EINPROGRESS);
    }
    freeaddrinfo(found);
    if (!ok) { netFail("Can't reach the server"); return; }

    net.web = web;
    net.webBase = base;
    net.webPath = path;
    // A web connection is checked by its public certificate instead
    net.secure = web ? webSecure : secure;
    net.expected = web ? std::string() : expected;
    net.host = host;
    net.stage = NET_CONNECTING;
    net.since = net.heard = now;
    NetWriter w;
    w.u32(NET_MAGIC);
    w.u16(NET_VERSION);
    w.str(name);
    for (int i = 0; i < NET_COLORS; i++) w.u16(colors[i]);
    w.str(face);
    w.u16((unsigned)ticket.size());
    w.bytes(ticket.data(), ticket.size());
    netSend(NET_HELLO, w);              // goes out once connected
}

static NetPlayer *netFindPlayer(int id) {
    for (size_t i = 0; i < net.players.size(); i++)
        if (net.players[i].id == id) return &net.players[i];
    return nullptr;
}

static void netReadBodies(const unsigned char *p, size_t n);
static void netReadSnapshot(const unsigned char *p, size_t n, double now);

static void netHandle(int type, const unsigned char *p, size_t n, double now) {
    NetReader r(p, n);
    switch (type) {
        case NET_REJECT: netFail(netCleanText(r.str(), 80)); return;
        case NET_PLACES: {
            if (net.stage != NET_JOINING && net.stage != NET_LOBBY && net.stage != NET_STARTING) break;
            std::string serverName = netCleanText(r.str(), 40);
            bool accounts = r.u8() != 0;
            int count = r.u8();
            if (count > NET_MAX_PLACES) break;
            std::vector<NetPlace> places(count);
            for (int i = 0; i < count; i++) {
                places[i].name = netCleanText(r.str(), 64);
                places[i].modified = r.u32();
                places[i].players = r.u16();
                places[i].servers = r.u8();
                places[i].maxPlayers = r.u8();
                places[i].picture = r.u64();
            }
            if (!r.ok) break;
            net.serverName = serverName;
            net.accounts = accounts;
            net.places.swap(places);
            if (net.stage == NET_JOINING) net.stage = NET_LOBBY;
            return;
        }
        case NET_DETAILS: {
            if (net.stage != NET_LOBBY && net.stage != NET_STARTING) break;
            int place = r.u8();
            size_t len = r.u16();
            if (len > NET_MAX_DESCRIPTION || len > r.left()) break;
            std::string text;
            for (size_t i = 0; i < len; i++) {
                unsigned c = r.u8();
                if (c == '\n' || (c >= 32 && c < 127)) text += (char)c;
            }
            int count = r.u8();
            if (count > NET_MAX_LISTED_INSTANCES) break;
            std::vector<NetInstance> list(count);
            for (int i = 0; i < count; i++) {
                list[i].id = r.u16(); list[i].number = r.u16();
                list[i].players = r.u8(); list[i].flags = r.u8();
            }
            if (!r.ok) break;
            net.detailsPlace = place;
            net.description = text;
            net.instances.swap(list);
            return;
        }
        case NET_PICTURE: {
            if (net.stage != NET_LOBBY && net.stage != NET_STARTING) break;
            int place = r.u8();
            uint32_t size = r.u32(), offset = r.u32();
            if (!r.ok || place != net.picturePlace || size > NET_MAX_PICTURE) return;     // not asked for
            if (offset == 0) net.picture.clear();
            if (offset != net.picture.size() || r.left() > size - offset) break;
            net.pictureSize = size;
            net.picture.insert(net.picture.end(), r.p, r.end);
            return;
        }
        case NET_PUBLISHED: {
            if (net.publishing != PUBLISH_ASKING && net.publishing != PUBLISH_SENDING) break;
            unsigned state = r.u8();
            std::string text = netCleanText(r.str(), 120);
            if (!r.ok) break;
            if (state == NET_PUBLISH_SEND) {
                net.publishing = PUBLISH_SENDING;
            } else {
                net.publishing = state == NET_PUBLISH_DONE ? PUBLISH_DONE : PUBLISH_REFUSED;
                net.publishWhy = text;
                std::vector<unsigned char>().swap(net.publishData);
            }
            return;
        }
        case NET_SOURCE: {
            bool on = r.u8() != 0;
            if (!r.ok || net.stage != NET_PLAYING) break;
            net.source = on;
            if (!on) net.pushes.clear();
            return;
        }
        case NET_PUSH: {
            if (net.stage != NET_PLAYING || !net.source) return;
            uint32_t number = r.u32();
            int count = r.u8();
            for (int i = 0; i < count && net.pushes.size() < 20000; i++) {
                NetPushed p;
                p.number = number;
                p.kind = r.u8();
                if (!repReadBody(r, p.body)) break;
                net.pushes.push_back(p);
            }
            return;
        }
        case NET_SORRY:
            if (net.stage != NET_STARTING) break;
            net.sorry = netCleanText(r.str(), 80);
            net.stage = NET_LOBBY;
            return;
        case NET_API_REPLY: {
            if (net.stage != NET_LOBBY && net.stage != NET_STARTING) break;
            int request = r.u16();
            bool more = r.u8() != 0;
            if (!r.ok || net.partial.size() + r.left() > NET_API_REPLY_MAX) break;
            net.partial.append((const char *)r.p, r.left());
            if (!more) {
                NetReply reply = {request, net.partial};
                net.replies.push_back(reply);
                net.partial.clear();
                if (net.apiOutstanding) net.apiOutstanding--;
            }
            return;
        }
        case NET_REDIRECT: {
            if (net.stage != NET_STARTING) break;
            net.redirect = r.u16();
            size_t len = r.u16();
            if (!r.ok || !net.redirect || len > r.left() || len > 512) break;
            net.ticket.assign((const char *)r.p, len);
            net.stage = NET_REDIRECT_READY;
            return;
        }
        case NET_WELCOME: {
            if (net.stage != NET_JOINING) break;
            net.id = r.u8();
            net.token = r.u64();
            net.name = netCleanName(r.str());
            net.placeName = netCleanText(r.str(), 64);
            net.placeSize = r.u32();
            net.placeHash = r.u64();
            if (!r.ok || !net.placeSize || net.placeSize > NET_MAX_PLACE) break;
            if (net.placeName.empty()) net.placeName = "Place";
            net.stage = NET_WELCOMED;
            return;
        }
        case NET_PLACE:
            if (net.stage != NET_DOWNLOADING || n > net.placeSize - net.place.size()) break;
            net.place.insert(net.place.end(), p, p + n);
            if (net.place.size() == net.placeSize) {
                if (netHash(net.place.data(), net.place.size()) != net.placeHash) { netFail("The place arrived damaged"); return; }
                net.stage = NET_DOWNLOADED;
            }
            return;
        case NET_JOIN: {
            NetPlayer pl;
            pl.id = r.u8();
            pl.name = netCleanName(r.str());
            for (int i = 0; i < NET_COLORS; i++) pl.colors[i] = (int)r.u16();
            pl.face = netCleanFace(r.str());
            if (!r.ok || netFindPlayer(pl.id) || net.players.size() >= NET_MAX_PLAYERS) break;
            net.players.push_back(pl);
            net.notices.push_back(pl.name + " is here");
            return;
        }
        case NET_LEAVE: {
            int id = r.u8();
            for (size_t i = 0; i < net.players.size(); i++)
                if (net.players[i].id == id) {
                    net.notices.push_back(net.players[i].name + " left");
                    net.players.erase(net.players.begin() + i);
                    break;
                }
            return;
        }
        case NET_WORLD:
            if (net.stage != NET_PLAYING) break;
            net.world.push_back(std::vector<unsigned char>(p, p + n));
            return;
        case NET_SELF:
            net.health = repFloat(r); net.maxHealth = repFloat(r); net.walkSpeed = repFloat(r);
            net.selfFlags = r.u8();
            if (!r.ok) break;
            net.selfFresh = true;
            return;
        case NET_CHATTED: {
            int who = r.u8();
            std::string text = netCleanChat(r.str());
            if (!r.ok || net.chats.size() > 64) break;
            net.chats.push_back(std::make_pair(who, text));
            return;
        }
        case NET_SOUND: {
            NetSound s;
            s.key = r.u32() & 0x7fffffffu;
            s.flags = r.u8(); s.volume = r.u8();
            s.id = r.str();
            if (!r.ok || net.sounds.size() > 64) break;
            net.sounds.push_back(s);
            return;
        }
        case NET_EXPLOSION: {
            NetExplosion e;
            e.x = repFloat(r); e.y = repFloat(r); e.z = repFloat(r); e.radius = repFloat(r);
            if (!r.ok || net.explosions.size() > 32) break;
            net.explosions.push_back(e);
            return;
        }
        case NET_GUI: {
            unsigned serial = r.u16();
            std::vector<GuiElem> list;
            if (!r.ok || !guiRead(r, list)) break;
            net.gui.swap(list);
            net.guiSerial = serial;
            return;
        }
        case NET_DOWN:
            if (net.stage == NET_PLAYING && n && n <= 2048) {
                netReadSnapshot(p, n, now);
                netReadBodies(p, n);
            }
            return;
        case NET_TELEPORT:
            for (int i = 0; i < 3; i++) net.teleport[i] = repFloat(r);
            if (!r.ok) break;
            net.teleported = true;
            return;
        case NET_PING: {
            NetWriter w;
            w.u32(r.u32());
            netSend(NET_PONG, w);
            return;
        }
    }
    netFail("The server sent something unexpected");
}

static void netReadBodies(const unsigned char *p, size_t n) {
    NetReader r(p, n);
    if (r.u8() != NET_BODIES) return;
    uint32_t ms = r.u32();
    int count = r.u8();
    if (!r.ok || (int32_t)(ms - net.bodyTime) < 0 || net.bodies.size() > 4000) return;     // late
    net.bodyTime = ms;
    for (int i = 0; i < count; i++) {
        RepBody b;
        if (!repReadBody(r, b)) return;
        net.bodies.push_back(b);
    }
}

static void netReadSnapshot(const unsigned char *p, size_t n, double now) {
    NetReader r(p, n);
    if (r.u8() != NET_SNAPSHOT) return;
    uint32_t ms = r.u32();
    int ping = r.u16(), count = r.u8();
    if (!r.ok || (net.clockKnown && (int32_t)(ms - net.snapshotTime) <= 0)) return;    // late
    net.snapshotTime = ms;
    net.ping = ping;
    double t = ms / 1000.0, offset = t - now;
    // Follow the quickest packets: delayed ones must not pull the clock back much.
    if (!net.clockKnown || offset > net.clockOffset || net.clockOffset - offset > 1.0) net.clockOffset = offset;
    else net.clockOffset += (offset - net.clockOffset) * 0.02;
    net.clockKnown = true;
    for (int i = 0; i < count; i++) {
        int id = r.u8();
        NetCharState s;
        if (!netReadState(r, s)) return;
        NetPlayer *pl = netFindPlayer(id);
        if (!pl) continue;
        if (pl->count == NET_SAMPLES) {
            memmove(pl->samples, pl->samples + 1, sizeof(NetSample) * (NET_SAMPLES - 1));
            pl->count--;
        }
        pl->samples[pl->count].time = t;
        pl->samples[pl->count].s = s;
        pl->count++;
    }
}

// Where a player is shown now: between the two samples around (now - delay).
static bool netPlayerState(const NetPlayer &pl, double now, NetCharState &out) {
    if (!pl.count) return false;
    double t = now + net.clockOffset - NET_DELAY;
    int i = pl.count - 1;
    while (i > 0 && pl.samples[i - 1].time >= t) i--;
    const NetSample &b = pl.samples[i];
    out = b.s;
    if (i == 0 || b.time <= t) return true;
    const NetSample &a = pl.samples[i - 1];
    float k = (float)((t - a.time) / (b.time - a.time));
    if (k < 0) k = 0;
    float dx = b.s.x - a.s.x, dy = b.s.y - a.s.y, dz = b.s.z - a.s.z;
    if (dx * dx + dy * dy + dz * dz > 20 * 20) return true;      // teleported or respawned
    out.x = a.s.x + dx * k; out.y = a.s.y + dy * k; out.z = a.s.z + dz * k;
    out.yaw = a.s.yaw + (fmodf(b.s.yaw - a.s.yaw + 540.0f, 360.0f) - 180.0f) * k;
    const float full = 6.2831853f;
    out.walkPhase = a.s.walkPhase + (fmodf(b.s.walkPhase - a.s.walkPhase + full * 1.5f, full) - full * 0.5f) * k;
    out.walkAmount = a.s.walkAmount + (b.s.walkAmount - a.s.walkAmount) * k;
    out.airAmount = a.s.airAmount + (b.s.airAmount - a.s.airAmount) * k;
    return true;
}

static void netPoll(double now) {
    if (net.stage == NET_OFF || net.stage == NET_FAILED || net.stage == NET_REDIRECT_READY) return;
    if (net.stage == NET_CONNECTING) {
        pollfd p = {net.tcp, POLLOUT, 0};
        if (poll(&p, 1, 0) > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            getsockopt(net.tcp, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err || (p.revents & (POLLERR | POLLHUP))) { netFail("No server answered at that address"); return; }
            if (net.secure && !(net.tls = (net.web ? tlsOpenWeb(net.tcp, net.host) : tlsOpen(net.tcp, false)))) { netFail("Encryption couldn't start"); return; }
            net.stage = NET_JOINING;
            net.heard = now;
        } else {
            if (now - net.since > NET_CONNECT_TIMEOUT) netFail("No server answered at that address");
            return;
        }
    }
    if (net.tls && !net.tls->connected) {
        int done = tlsHandshake(net.tls);
        if (done < 0) {
            netFail(net.web ? "Not secure: check the address and date" :
                              "That isn't a LegacyBLOX server, or it runs another version");
            return;
        }
        if (!done) {
            if (now - net.heard > NET_CONNECT_TIMEOUT) netFail("The server stopped answering");
            return;
        }
        // Nothing is sent before the server has shown the key we know it by
        net.fingerprint = tlsFingerprint(net.tls);
        if (net.web) net.fingerprint.clear();
        else if (net.fingerprint.empty() || (!net.expected.empty() && net.expected != net.fingerprint)) {
            netFail("This server's key has changed. Remove and add it again if you trust it.");
            return;
        }
        net.heard = now;
    }
    if (net.web && net.webStage == 0) {
        // Ask for the connection to become a WebSocket
        unsigned char random[16] = {0};
        if (!tlsInit() || mbedtls_ctr_drbg_random(&tlsShared.random, random, sizeof(random))) { netFail("Can't start a connection"); return; }
        net.webKey = wsBase64(random, sizeof(random));
        std::string ask = "GET " + net.webPath + " HTTP/1.1\r\nHost: " + net.host +
                          "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " +
                          net.webKey + "\r\nUser-Agent: LegacyBLOX\r\n\r\n";
        net.wire.assign(ask.begin(), ask.end());
        net.webStage = 1;
    }
    // A place goes out as fast as the connection takes it
    while (net.publishing == PUBLISH_SENDING && net.publishSent < net.publishData.size() &&
           net.out.size() < 96 * 1024 && net.wire.size() < 96 * 1024) {
        size_t n = net.publishData.size() - net.publishSent;
        if (n > NET_CHUNK) n = NET_CHUNK;
        NetWriter w;
        w.bytes(net.publishData.data() + net.publishSent, n);
        netSend(NET_PUBLISH_DATA, w);
        net.publishSent += n;
        net.heard = now;            // (the server may say nothing while it listens)
    }
    if (net.web && net.webStage == 2 && !net.out.empty() && net.wire.size() < 65536) {
        unsigned char mask[4] = {0};
        mbedtls_ctr_drbg_random(&tlsShared.random, mask, sizeof(mask));
        wsEncode(net.wire, 2, net.out.data(), net.out.size(), mask);
        net.out.clear();
    }
    std::vector<unsigned char> &going = net.web ? net.wire : net.out;
    while (!going.empty()) {
        int n;
        if (net.tls) {
            n = tlsWrite(net.tls, going.data(), going.size());
        } else {
            ssize_t r = send(net.tcp, going.data(), going.size(), MSG_NOSIGNAL);
            n = r >= 0 ? (int)r : errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ENOTCONN ? 0 : -1;
        }
        if (n < 0) { netFail("Connection lost"); return; }
        if (n == 0) break;
        going.erase(going.begin(), going.begin() + n);
    }
    // A bounded amount each frame, so a download doesn't stall the screen
    bool closed = false;
    unsigned char buf[8192];
    for (int i = 0; i < 32; i++) {
        int n;
        if (net.tls) {
            n = tlsRead(net.tls, buf, sizeof(buf));
        } else {
            ssize_t r = recv(net.tcp, buf, sizeof(buf), 0);
            n = r > 0 ? (int)r : r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
        }
        if (n > 0) {
            std::vector<unsigned char> &to = net.web ? net.webIn : net.in;
            to.insert(to.end(), buf, buf + n);
            net.heard = now;
            continue;
        }
        if (n < 0) closed = true;
        break;
    }
    if (net.web && net.webStage == 1) {
        static const char ending[] = "\r\n\r\n";
        std::vector<unsigned char>::iterator end = std::search(net.webIn.begin(), net.webIn.end(), ending, ending + 4);
        if (end != net.webIn.end()) {
            std::string head(net.webIn.begin(), end + 2);
            net.webIn.erase(net.webIn.begin(), end + 4);
            if (head.compare(0, 12, "HTTP/1.1 101") || wsHeader(head, "Sec-WebSocket-Accept") != wsAccept(net.webKey)) {
                netFail(head.compare(0, 12, "HTTP/1.1 101") ? "The web address has no LegacyBLOX server behind it" :
                                                               "That isn't a LegacyBLOX server");
                return;
            }
            net.webStage = 2;
        } else if (net.webIn.size() > WS_MAX_HEAD) { netFail("That isn't a LegacyBLOX server"); return; }
    }
    if (net.web && net.webStage == 2) {
        std::vector<unsigned char> ping;
        int got = wsDecode(net.webIn, net.in, ping, false);
        if (got < 0) { netFail("The server sent something unexpected"); return; }
        if (got > 0) closed = true;
        if (!ping.empty()) {
            unsigned char mask[4] = {1, 2, 3, 4};
            mbedtls_ctr_drbg_random(&tlsShared.random, mask, sizeof(mask));
            wsEncode(net.wire, 10, ping.data(), ping.size(), mask);
        }
    }
    size_t pos = 0;
    int type;
    const unsigned char *p;
    size_t len;
    while (net.stage != NET_FAILED) {
        int got = netNextFrame(net.in, &pos, &type, &p, &len);
        if (got < 0) { netFail("The server sent something unexpected"); return; }
        if (!got) break;
        netHandle(type, p, len, now);
    }
    if (net.stage == NET_FAILED) return;
    net.in.erase(net.in.begin(), net.in.begin() + pos);
    // A lobby may hang up as soon as it has sent us on
    if (closed && net.stage != NET_REDIRECT_READY) { netFail("The server closed the connection"); return; }
    for (int i = 0; i < 64; i++) {
        unsigned char u[2048];
        ssize_t n = net.web ? -1 : recv(net.udp, u, sizeof(u), 0);
        if (n <= 0) break;
        if (net.stage != NET_PLAYING) continue;
        netReadSnapshot(u, n, now);
        netReadBodies(u, n);
    }
    // The app doesn't wait on us in these two stages
    if (net.stage != NET_WELCOMED && net.stage != NET_DOWNLOADED && net.stage != NET_REDIRECT_READY &&
        now - net.heard > NET_SILENCE_TIMEOUT)
        netFail("The server stopped answering");
}

// A request to the accounts: tab-separated fields. Returns its number, 0 if it can't go.
static int netApi(const std::vector<std::string> &fields) {
    if ((net.stage != NET_LOBBY && net.stage != NET_STARTING) || !net.accounts) return 0;
    std::string line;
    for (size_t i = 0; i < fields.size(); i++) {
        if (i) line += '\t';
        for (size_t k = 0; k < fields[i].size(); k++) {
            char c = fields[i][k];
            if (c == '\\') line += "\\\\";
            else if (c == '\t') line += "\\t";
            else if (c == '\n') line += "\\n";
            else if (c != '\r') line += c;
        }
    }
    if (line.size() > NET_API_MAX) return 0;
    NetWriter w;
    int request = net.nextRequest;
    net.nextRequest = net.nextRequest % 60000 + 1;
    w.u16(request);
    w.bytes(line.data(), line.size());
    netSend(NET_API, w);
    net.apiOutstanding++;
    return request;
}

// Publish a place to the lobby, with its picture (PNG, may be empty).
static bool netPublish(const std::string &token, const std::string &name, const std::string &description,
                       const std::vector<unsigned char> &place, const std::vector<unsigned char> &picture) {
    if (net.stage != NET_LOBBY || net.publishing == PUBLISH_ASKING || net.publishing == PUBLISH_SENDING) return false;
    size_t len = description.size() > NET_MAX_DESCRIPTION ? NET_MAX_DESCRIPTION : description.size();
    NetWriter w;
    w.str(token);
    w.str(name);
    w.u16((unsigned)len);
    w.bytes(description.data(), len);
    w.u32((uint32_t)place.size());
    w.u32((uint32_t)picture.size());
    netSend(NET_PUBLISH, w);
    net.publishing = PUBLISH_ASKING;
    net.publishWhy.clear();
    net.publishData = place;
    net.publishData.insert(net.publishData.end(), picture.begin(), picture.end());
    net.publishSent = 0;
    return true;
}

static void netPick(int place, int instance = NET_ANY_INSTANCE, const std::string &token = std::string()) {
    NetWriter w;
    w.u8(place);
    w.u16(instance);
    w.str(token);
    netSend(NET_PICK, w);
    net.sorry.clear();
    net.stage = NET_STARTING;
}

static void netView(int place) {
    if (net.viewing == place) return;
    net.viewing = place;
    net.detailsPlace = -1;
    NetWriter w;
    w.u8(place < 0 ? 255 : place);
    netSend(NET_VIEW, w);
}

static void netWantPicture(int place) {
    net.picturePlace = place;
    net.pictureSize = 0;
    net.picture.clear();
    NetWriter w;
    w.u8(place);
    netSend(NET_WANT_PICTURE, w);
}

static void netWantPlace() {
    net.place.clear();
    net.place.reserve(net.placeSize);
    net.stage = NET_DOWNLOADING;
    netSend(NET_WANT_PLACE, NetWriter());
}

// The place is loaded: join the others.
static void netReady(double now) {
    net.stage = NET_PLAYING;
    net.heard = now;
    std::vector<unsigned char>().swap(net.place);
    netSend(NET_READY, NetWriter());
}

static void netSendTool(int tool, const float origin[3], const float dir[3]) {
    NetWriter w;
    w.u8(tool);
    for (int i = 0; i < 3; i++) w.f32(origin[i]);
    for (int i = 0; i < 3; i++) w.f32(dir[i]);
    netSend(NET_TOOL, w);
}

static void netSendClick(int element) {
    NetWriter w;
    w.u16(net.guiSerial);
    w.u8(element);
    netSend(NET_CLICK, w);
}
static void netSendReset() { netSend(NET_RESET, NetWriter()); }

static void netSendChat(const std::string &text) {
    NetWriter w;
    w.str(netCleanChat(text));
    netSend(NET_CHAT, w);
}

static void netSendSpeed(uint32_t speed) {
    NetWriter w;
    w.u32(speed);
    netSend(NET_SPEED, w);
}

// Where assemblies are, from the device doing the physics: as many packets as
// they take. ack: the last push taken; percent: of real time simulated.
static void netSendSourced(const std::vector<RepBody> &bodies, uint32_t ack, int percent) {
    if (net.stage != NET_PLAYING) return;
    size_t at = 0;
    do {
        size_t n = bodies.size() - at < NET_SOURCE_PACKET ? bodies.size() - at : NET_SOURCE_PACKET;
        NetWriter w;
        w.u8(NET_SOURCED);
        w.u64(net.token);
        w.u32(++net.sourceSeq);
        w.u32(ack);
        w.u8(percent < 0 ? 0 : percent > 255 ? 255 : percent);
        w.u8((unsigned)n);
        for (size_t i = 0; i < n; i++) repWriteBody(w, bodies[at + i]);
        if (!net.web) send(net.udp, w.data.data(), w.data.size(), MSG_NOSIGNAL);
        else if (net.out.size() + net.wire.size() < 48 * 1024) netSend(NET_UP, w);
        at += n;
    } while (at < bodies.size());
}

static void netSendState(const NetCharState &s, double now) {
    if (net.stage != NET_PLAYING || now < net.nextSend) return;
    net.nextSend += 1.0 / NET_SEND_RATE;
    if (net.nextSend < now) net.nextSend = now + 0.5 / NET_SEND_RATE;
    NetWriter w;
    w.u8(NET_STATE);
    w.u64(net.token);
    w.u32(++net.seq);
    netWriteState(w, s);
    if (!net.web) send(net.udp, w.data.data(), w.data.size(), MSG_NOSIGNAL);
    else if (net.out.size() + net.wire.size() < 4096) netSend(NET_UP, w);    // else it is already out of date
}

#endif // _NET_CLIENT_H_
