/*
    LegacyBLOX game server.

    Usage: legacyblox-server [options] folder | place.rbxl ...
        --name TEXT       what players see the server called
        --data FOLDER     the server's key and accounts (default legacyblox-data)
        --php-dir FOLDER  where api.php is (default: Server/php beside the build)
        --port N          TCP and UDP port (default 53640); a lobby's instances
                          use the ports after it
        --max-players N   per server, default 12
        --max-instances N a lobby runs at most this many servers (default 8)
        --empty-close N   a lobby closes a server left empty this many seconds (60)
        --bind ADDRESS    listen on one address only (default: all)
        --web-port N      also take WebSocket connections, for a web tunnel (default: off)
        --web-bind ADDRESS  where those are taken (default 127.0.0.1)
        --sync-rate N     times a second the moving parts are sent (default 5)
        --sim-rate N      times a second the world is simulated (default 30)

    Players join by address. The server gives them the place file, runs the
    place (physics and Scripts), and keeps every game's world in step with its
    own. Each device moves its own character. There are no accounts: anyone who
    can reach the port can join.
*/

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <strings.h>
#include <unistd.h>

#define OB_SERVER 1
#define OB_SCRIPTS 1

// What the engine expects from the program it is part of
float camera_x = 0, camera_y = 0, camera_z = 0;
float maxPartDist = 256;
static bool quietEngine = false;
void print_message(const char *text, ...) {
    if (quietEngine) return;
    va_list ap;
    va_start(ap, text);
    vprintf(text, ap);
    va_end(ap);
    fflush(stdout);
}
static double platformTime() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

#include "sim.h"
#include "../CoreEngine/Net/ticket.h"
#include "../CoreEngine/Net/http.h"

void render_cf(CFrame, vec3, int, float, int) {}      // nothing is drawn
void levelLoaderMenu(Node **, Node **, int, char **) {}

#define MAX_CONNECTIONS   64
#define MAX_PER_ADDRESS   8
#define HELLO_TIMEOUT     10.0
#define LOADING_TIMEOUT   180.0     // old phones take a while to load a large place
#define PLAYING_TIMEOUT   15.0
#define OUT_LIMIT         (16 * 1024 * 1024)   // a large world's changes, queued for a slow device
#define CHANGE_RATE       10                     // times a second objects are checked for changes

static double now() { return platformTime(); }

static void logLine(const char *fmt, const char *a = "", const char *b = "") {
    char when[32];
    time_t t = time(nullptr);
    strftime(when, sizeof(when), "%H:%M:%S", localtime(&t));
    printf("%s  ", when);
    printf(fmt, a, b);
    printf("\n");
    fflush(stdout);
}

enum ClientStage { STAGE_HELLO, STAGE_LOADING, STAGE_PLAYING };

struct Client {
    int fd = -1;
    ClientStage stage = STAGE_HELLO;
    in_addr address;
    std::vector<unsigned char> in, out;
    size_t placeSent = 0;           // place bytes queued so far
    bool sendingPlace = false, placeAsked = false;
    double connected = 0, heard = 0, nextPing = 0;
    float ping = -1;                // seconds, smoothed

    int id = 0;
    uint64_t token = 0;
    std::string name, face;
    int colors[NET_COLORS];
    int user = 0;                       // the account, 0 for a guest
    double chatTimes[5] = {0, 0, 0, 0, 0};     // when the last messages were sent
    std::vector<unsigned char> guiSent;         // their screen GUI as last sent
    unsigned guiSerial = 0;
    double lastClick = 0;

    bool hasUdp = false, hasState = false;
    sockaddr_in udp;
    bool tunnelled = false;         // a web connection: no UDP, UP and DOWN frames
    uint32_t stateSeq = 0;
    NetCharState state;

    // Doing the physics (source.h)
    uint32_t speed = 0;             // what the device says it manages (0: it won't)
    uint32_t sourceSeq = 0;
    double sourceSince = 0, sourceHeard = 0, sourceSlow = 0, barred = 0;

    const char *drop = nullptr;     // why this client is being removed
};

static std::vector<Client*> clients;
static std::vector<unsigned char> place;
static std::string placeName;
static uint64_t placeHash;
static int maxPlayers = 12;
static std::string ticketKey;                   // from the lobby: players must bring its tickets
static std::map<std::string, long> usedTickets; // nonce -> when it may be forgotten
static std::vector<std::string> reports;         // lines for the lobby
static int randomFd = -1;
static volatile sig_atomic_t stopping = 0;

static void onSignal(int) { stopping = 1; }

static void setNonBlocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

static void send(Client *c, int type, const NetWriter &w) { netFrame(c->out, type, w); }

static void writeJoin(NetWriter &w, const Client *c) {
    w.u8(c->id);
    w.str(c->name);
    for (int i = 0; i < NET_COLORS; i++) w.u16(c->colors[i]);
    w.str(c->face);
}

static void reject(Client *c, const char *why) {
    NetWriter w;
    w.str(why);
    send(c, NET_REJECT, w);
    c->drop = why;
}

static void handleHello(Client *c, NetReader &r) {
    uint32_t magic = r.u32();
    unsigned version = r.u16();
    if (!r.ok || magic != NET_MAGIC) { c->drop = "not a LegacyBLOX client"; return; }
    if (version != NET_VERSION) { reject(c, "The server runs a different version"); return; }
    std::string name = netCleanName(r.str());
    for (int i = 0; i < NET_COLORS; i++) c->colors[i] = (int)r.u16();
    c->face = netCleanFace(r.str());
    size_t len = r.u16();
    std::string text = r.ok && len <= r.left() && len <= 512 ? std::string((const char *)r.p, len) : std::string();
    if (!r.ok) { c->drop = "bad hello"; return; }
    Ticket ticket;
    if (!ticketKey.empty()) {
        long t = (long)time(nullptr);
        for (std::map<std::string, long>::iterator it = usedTickets.begin(); it != usedTickets.end();)
            if (it->second < t) usedTickets.erase(it++);
            else ++it;
        if (!ticketRead(ticketKey, text, ticket) || usedTickets.count(ticket.nonce)) {
            reject(c, "Join through the server's list of places");
            return;
        }
        usedTickets[ticket.nonce] = t + TICKET_LIFE + 1;
        name = netCleanName(ticket.name);
        c->user = ticket.user;
        if (c->user) {                          // an account's look is the account's
            sscanf(ticket.colors.c_str(), "%d %d %d %d %d %d", &c->colors[0], &c->colors[1], &c->colors[2],
                   &c->colors[3], &c->colors[4], &c->colors[5]);
            c->face = netCleanFace(ticket.face);
            for (size_t i = 0; i < clients.size(); i++)
                if (clients[i] != c && clients[i]->user == c->user && !clients[i]->drop) clients[i]->drop = "signed in again";
        }
    }

    bool used[NET_MAX_PLAYERS + 1] = {false};
    int count = 0;
    for (size_t i = 0; i < clients.size(); i++)
        if (clients[i]->id && !clients[i]->drop) { used[clients[i]->id] = true; count++; }
    if (count >= maxPlayers) { reject(c, "The server is full"); return; }

    // Names are unique: Player, Player2, ...
    c->name = name;
    for (int n = 2;; n++) {
        bool taken = false;
        for (size_t i = 0; i < clients.size(); i++)
            if (clients[i] != c && clients[i]->id && !strcasecmp(clients[i]->name.c_str(), c->name.c_str())) taken = true;
        if (!taken) break;
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "%d", n);
        c->name = name.substr(0, NET_NAME_MAX - strlen(suffix)) + suffix;
    }
    for (c->id = 1; used[c->id]; c->id++) {}
    if (read(randomFd, &c->token, 8) != 8) { c->drop = "no random numbers"; return; }
    c->stage = STAGE_LOADING;

    NetWriter w;
    w.u8(c->id);
    w.u64(c->token);
    w.str(c->name);
    w.str(placeName);
    w.u32((uint32_t)place.size());
    w.u64(placeHash);
    send(c, NET_WELCOME, w);
    logLine("%s is joining from %s", c->name.c_str(), inet_ntoa(c->address));
}

static void broadcastWorld() {
    std::vector<unsigned char> changes, pushes;
    simChanges(changes);
    simSourcePushes(pushes);
    if (changes.empty() && pushes.empty()) return;
    for (size_t i = 0; i < clients.size(); i++)
        if (clients[i]->stage == STAGE_PLAYING && !clients[i]->drop) {
            clients[i]->out.insert(clients[i]->out.end(), changes.begin(), changes.end());
            if (clients[i]->id == simSource.player)
                clients[i]->out.insert(clients[i]->out.end(), pushes.begin(), pushes.end());
        }
}

static void report(const char *what, const Client *c) {
    if (!c->user) return;
    char line[48];
    snprintf(line, sizeof(line), "%s %d\n", what, c->user);
    reports.push_back(line);
}

static void handleReady(Client *c) {
    report("join", c);
    // A character for the newcomer, everyone else up to date, then the whole
    // difference from the place file for the newcomer.
    simAddPlayer(c->id, c->name, c->user);
    broadcastWorld();
    c->stage = STAGE_PLAYING;
    simSnapshot(c->out);
    for (std::map<uint32_t, std::vector<unsigned char> >::iterator it = simLoops.begin(); it != simLoops.end(); ++it)
        c->out.insert(c->out.end(), it->second.begin(), it->second.end());
    // Tell the newcomer who is here, and everyone about the newcomer.
    for (size_t i = 0; i < clients.size(); i++) {
        Client *o = clients[i];
        if (o == c || o->stage != STAGE_PLAYING || o->drop) continue;
        NetWriter there, joined;
        writeJoin(there, o);
        send(c, NET_JOIN, there);
        writeJoin(joined, c);
        send(o, NET_JOIN, joined);
    }
    logLine("%s is in the game", c->name.c_str());
}

// Where a character is, from its device. False if late, repeated or bad.
static bool deviceState(Client *c, NetReader &r) {
    uint32_t seq = r.u32();
    NetCharState s;
    if (!netReadState(r, s) || (c->hasState && (int32_t)(seq - c->stateSeq) <= 0)) return false;
    c->hasState = true;
    c->stateSeq = seq;
    c->state = s;
    c->heard = now();
    if (c->stage == STAGE_PLAYING) simPlayerState(c->id, s);
    return true;
}

// Where the assemblies are, from the device doing the physics.
static void deviceSourced(Client *c, NetReader &r) {
    uint32_t seq = r.u32(), ack = r.u32();
    unsigned percent = r.u8(), count = r.u8();
    if (!r.ok || c->stage != STAGE_PLAYING || c->id != simSource.player || count > NET_SOURCE_PACKET ||
        ack > simSource.push) return;
    // (packets may pass each other: only much older ones are dropped)
    if ((int32_t)(seq - c->sourceSeq) < -64) return;
    if ((int32_t)(seq - c->sourceSeq) > 0) c->sourceSeq = seq;
    double t = now();
    c->heard = c->sourceHeard = t;
    if (percent >= 60) c->sourceSlow = 0;
    else if (!c->sourceSlow) c->sourceSlow = t;
    for (unsigned i = 0; i < count && simSource.arrived.size() < SOURCE_ARRIVED_MOST; i++) {
        SimArrived a;
        a.ack = ack;
        if (!repReadBody(r, a.body)) return;
        simSource.arrived.push_back(a);
    }
}

static void sourceTell(Client *c, bool on) {
    NetWriter w;
    w.u8(on);
    send(c, NET_SOURCE, w);
}

// Which device does the physics, if any: one clearly faster than the server,
// signed in (its word is taken), that keeps up.
static void sourceChoose(uint32_t ownSpeed, double t) {
    Client *now_ = nullptr, *best = nullptr;
    for (size_t i = 0; i < clients.size(); i++) {
        Client *c = clients[i];
        if (c->drop || c->stage != STAGE_PLAYING) continue;
        if (c->id == simSource.player) now_ = c;
        if (c->user && c->hasUdp && c->speed > ownSpeed + ownSpeed / 5 && t > c->barred && (!best || c->speed > best->speed))
            best = c;
    }
    if (now_) {
        // Silent (its game is in the background, say) or too slow
        bool quiet = t - now_->sourceSince > 4 && t - now_->sourceHeard > 1.5;
        bool slow = t - now_->sourceSince > 6 && now_->sourceSlow && t - now_->sourceSlow > 3;
        bool better = best && best != now_ && best->speed > now_->speed + now_->speed / 2 && t - now_->sourceSince > 15;
        if (!quiet && !slow && !better) return;
        if (!better) now_->barred = t + 60;
        sourceTell(now_, false);
        logLine("%s stops doing the physics%s", now_->name.c_str(), quiet ? " (silent)" : slow ? " (too slow)" : "");
        simSourceStop();
        if (best == now_) return;
    } else if (simSource.player) {
        simSourceStop();
    }
    if (!best || t <= best->barred) return;
    simSourceStart(best->id);
    best->sourceSince = best->sourceHeard = t;
    best->sourceSlow = 0;
    sourceTell(best, true);
    logLine("%s does the physics now", best->name.c_str());
}

static void handleFrame(Client *c, int type, const unsigned char *p, size_t n) {
    NetReader r(p, n);
    if (c->stage == STAGE_HELLO) {
        if (type == NET_HELLO) handleHello(c, r);
        else c->drop = "no hello";
        return;
    }
    switch (type) {
        case NET_WANT_PLACE:
            if (c->stage == STAGE_LOADING && !c->placeAsked) c->placeAsked = c->sendingPlace = true;
            break;
        case NET_READY:
            if (c->stage == STAGE_LOADING) handleReady(c);
            break;
        case NET_SPEED: {
            uint32_t speed = r.u32();
            if (r.ok) c->speed = speed;
            break;
        }
        case NET_PONG: {
            uint32_t sent = r.u32();
            float rtt = (float)(((uint32_t)(uint64_t)(now() * 1000) - sent) / 1000.0);
            if (r.ok && rtt >= 0 && rtt < 60) c->ping = c->ping < 0 ? rtt : c->ping * 0.8f + rtt * 0.2f;
            break;
        }
        case NET_TOOL: {
            int tool = r.u8();
            float v[6];
            for (int i = 0; i < 6; i++) v[i] = repFloat(r);
            if (r.ok && c->stage == STAGE_PLAYING) simTool(c->id, tool, v3(v[0], v[1], v[2]), v3(v[3], v[4], v[5]));
            break;
        }
        case NET_CHAT: {
            std::string text = netCleanChat(r.str());
            double t = now();
            // At most five messages in ten seconds
            if (!r.ok || c->stage != STAGE_PLAYING || text.empty() || t - c->chatTimes[0] < 10) break;
            memmove(c->chatTimes, c->chatTimes + 1, 4 * sizeof(double));
            c->chatTimes[4] = t;
            NetWriter w;
            w.u8(c->id);
            w.str(text);
            for (size_t i = 0; i < clients.size(); i++)
                if (clients[i]->stage == STAGE_PLAYING && !clients[i]->drop) send(clients[i], NET_CHATTED, w);
            logLine("%s says: %s", c->name.c_str(), text.c_str());
            simChatted(c->id, text);
            break;
        }
        case NET_CLICK: {
            unsigned serial = r.u16();
            unsigned element = r.u8();
            double t = now();
            if (!r.ok || c->stage != STAGE_PLAYING || serial != c->guiSerial || t - c->lastClick < 0.1) break;
            c->lastClick = t;
            // The list is made again so a button that has gone since is not used
            std::vector<GuiElem> list;
            simGui(c->id, list);
            NetWriter w;
            guiWrite(w, list);
            if (w.data == c->guiSent && element < list.size() &&
                (list[element].kind == GUI_BUTTON || list[element].kind == GUI_IMAGEBUTTON ||
                 list[element].kind == GUI_TOOL || list[element].kind == GUI_TOOL_ON)) simClick(c->id, list[element].node);
            break;
        }
        case NET_UP: {
            int what = r.u8();
            uint64_t token = r.u64();
            if (token != c->token || c->stage == STAGE_HELLO) break;
            if (what == NET_STATE && deviceState(c, r)) c->tunnelled = c->hasUdp = true;
            else if (what == NET_SOURCED) deviceSourced(c, r);
            break;
        }
        case NET_RESET:
            if (c->stage == STAGE_PLAYING) simReset(c->id);
            break;
        default:
            c->drop = "unknown message";
    }
}

static void readClient(Client *c) {
    unsigned char buf[4096];
    for (int reads = 0; reads < 4; reads++) {
        ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
        if (n == 0) { c->drop = "left"; break; }
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) c->drop = "connection lost";
            break;
        }
        c->in.insert(c->in.end(), buf, buf + n);
        c->heard = now();
    }
    size_t pos = 0;
    int type;
    const unsigned char *p;
    size_t len;
    while (c->drop == nullptr || !strcmp(c->drop, "left")) {
        int got = netNextFrame(c->in, &pos, &type, &p, &len);
        if (got < 0) { c->drop = "bad data"; break; }
        if (!got) break;
        handleFrame(c, type, p, len);
    }
    c->in.erase(c->in.begin(), c->in.begin() + pos);
}

static void writeClient(Client *c) {
    // Feed the place file in as the connection takes it
    while (c->sendingPlace && c->out.size() < 32 * 1024) {
        size_t n = place.size() - c->placeSent;
        if (n > NET_CHUNK) n = NET_CHUNK;
        NetWriter w;
        w.bytes(place.data() + c->placeSent, n);
        send(c, NET_PLACE, w);
        c->placeSent += n;
        if (c->placeSent >= place.size()) c->sendingPlace = false;
    }
    if (c->out.empty()) return;
    ssize_t n = ::send(c->fd, c->out.data(), c->out.size(), MSG_NOSIGNAL);
    if (n > 0) {
        c->out.erase(c->out.begin(), c->out.begin() + n);
        c->heard = c->stage == STAGE_LOADING ? now() : c->heard;     // a slow download is not idle
    } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
        c->drop = "connection lost";
    }
}

static void acceptClient(int listener) {
    sockaddr_in from;
    socklen_t len = sizeof(from);
    int fd = accept(listener, (sockaddr *)&from, &len);
    if (fd < 0) return;
    int same = 0;
    for (size_t i = 0; i < clients.size(); i++)
        if (clients[i]->address.s_addr == from.sin_addr.s_addr) same++;
    // (the lobby passes web players on from this machine, and counts them itself)
    bool passedOn = !ticketKey.empty() && (ntohl(from.sin_addr.s_addr) >> 24) == 127;
    if (clients.size() >= MAX_CONNECTIONS || (same >= MAX_PER_ADDRESS && !passedOn)) { close(fd); return; }
    setNonBlocking(fd);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    Client *c = new Client;
    c->fd = fd;
    c->address = from.sin_addr;
    c->connected = c->heard = now();
    clients.push_back(c);
}

// A packet for a player: by UDP, or inside their connection (left out while
// that is behind, as only the newest matters)
static void sendPacket(int udp, Client *c, const NetWriter &w) {
    if (!c->tunnelled) sendto(udp, w.data.data(), w.data.size(), 0, (sockaddr *)&c->udp, sizeof(c->udp));
    else if (c->out.size() < 24 * 1024) send(c, NET_DOWN, w);
}

static void readUdp(int udp) {
    unsigned char buf[2048];
    for (int i = 0; i < 256; i++) {
        sockaddr_in from;
        socklen_t len = sizeof(from);
        ssize_t n = recvfrom(udp, buf, sizeof(buf), 0, (sockaddr *)&from, &len);
        if (n < 0) return;
        NetReader r(buf, n);
        int what = r.u8();
        if (what != NET_STATE && what != NET_SOURCED) continue;
        uint64_t token = r.u64();
        for (size_t k = 0; k < clients.size(); k++) {
            Client *c = clients[k];
            // The secret token (given over TCP) says who this is. Not the address:
            // some mobile networks send TCP and UDP from different ones.
            if (c->stage == STAGE_HELLO || c->token != token) continue;
            if (what == NET_SOURCED) deviceSourced(c, r);
            else if (deviceState(c, r)) { c->udp = from; c->hasUdp = true; }
            break;
        }
    }
}

static void sendSnapshots(int udp, double start) {
    for (size_t i = 0; i < clients.size(); i++) {
        Client *to = clients[i];
        if (to->stage != STAGE_PLAYING || !to->hasUdp) continue;
        NetWriter w;
        w.u8(NET_SNAPSHOT);
        w.u32((uint32_t)((now() - start) * 1000));
        w.u16(to->ping < 0 ? 0 : (unsigned)(to->ping * 1000));
        size_t countAt = w.data.size();
        w.u8(0);
        int count = 0;
        for (size_t k = 0; k < clients.size(); k++) {
            Client *c = clients[k];
            if (c == to || c->stage != STAGE_PLAYING || !c->hasState) continue;
            w.u8(c->id);
            netWriteState(w, c->state);
            count++;
        }
        w.data[countAt] = (unsigned char)count;
        sendPacket(udp, to, w);
    }
}

// Each player's screen GUI, whenever it has changed.
static void sendGui() {
    for (size_t i = 0; i < clients.size(); i++) {
        Client *c = clients[i];
        if (c->stage != STAGE_PLAYING || c->drop || !simFindPlayer(c->id)) continue;
        std::vector<GuiElem> list;
        simGui(c->id, list);
        NetWriter body;
        guiWrite(body, list);
        if (body.data == c->guiSent || (list.empty() && c->guiSent.empty())) continue;
        c->guiSent = body.data;
        c->guiSerial = (c->guiSerial + 1) & 0xFFFF;
        NetWriter w;
        w.u16(c->guiSerial);
        w.bytes(body.data.data(), body.data.size());
        send(c, NET_GUI, w);
    }
}

// Health, walk speed and being moved by a script, to the players concerned.
static void sendSelf() {
    for (size_t i = 0; i < clients.size(); i++) {
        Client *c = clients[i];
        SimPlayer *p = c->stage == STAGE_PLAYING && !c->drop ? simFindPlayer(c->id) : nullptr;
        if (!p) continue;
        if (p->selfDirty && p->humanoid) {
            NetWriter w;
            w.f32(p->humanoid->health); w.f32(p->humanoid->maxHealth); w.f32(p->humanoid->walkSpeed);
            w.u8(p->held ? NET_SELF_HOLDING : 0);
            send(c, NET_SELF, w);
            p->selfDirty = false;
        }
        if (p->teleported) {
            NetWriter w;
            w.f32(p->teleportTo.x); w.f32(p->teleportTo.y); w.f32(p->teleportTo.z);
            send(c, NET_TELEPORT, w);
            p->teleported = false;
        }
    }
}

static void sendBodies(int udp, double start) {
    static std::vector<RepBody> bodies;
    simBodies(bodies);
    const size_t each = 32;         // keeps a packet under a safe size
    for (size_t at = 0; at < bodies.size(); at += each) {
        size_t n = bodies.size() - at < each ? bodies.size() - at : each;
        NetWriter w;
        w.u8(NET_BODIES);
        w.u32((uint32_t)((now() - start) * 1000));
        w.u8((unsigned)n);
        for (size_t i = 0; i < n; i++) repWriteBody(w, bodies[at + i]);
        for (size_t i = 0; i < clients.size(); i++) {
            Client *c = clients[i];
            if (c->stage == STAGE_PLAYING && c->hasUdp && c->id != simSource.player)
                sendPacket(udp, c, w);
        }
    }
}

static void removeDropped() {
    for (size_t i = 0; i < clients.size();) {
        Client *c = clients[i];
        if (!c->drop) { i++; continue; }
        writeClient(c);                 // a last chance for a rejection to arrive
        close(c->fd);
        if (c->id) logLine("%s: %s", c->name.c_str(), c->drop);
        clients.erase(clients.begin() + i);
        if (c->stage == STAGE_PLAYING) {
            report("leave", c);
            if (c->id == simSource.player) simSourceStop();
            simRemovePlayer(c->id);
            NetWriter w;
            w.u8(c->id);
            for (size_t k = 0; k < clients.size(); k++)
                if (clients[k]->stage == STAGE_PLAYING) send(clients[k], NET_LEAVE, w);
        }
        delete c;
    }
}


#include "lobby.h"

static bool loadPlace(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Can't open %s\n", path); return false; }
    unsigned char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && place.size() <= NET_MAX_PLACE) place.insert(place.end(), buf, buf + n);
    fclose(f);
    if (place.size() > NET_MAX_PLACE) { fprintf(stderr, "%s is over %u MB\n", path, NET_MAX_PLACE >> 20); return false; }
    if (place.size() < 8 || memcmp(place.data(), "<roblox", 7) || place[7] == '!') {
        fprintf(stderr, "%s is not an XML place file\n", path);
        return false;
    }
    std::string name = path;
    name = name.substr(name.find_last_of('/') + 1);
    name = name.substr(0, name.rfind('.'));
    placeName = netCleanText(name, 64);
    if (placeName.empty()) placeName = "Place";
    placeHash = netHash(place.data(), place.size());
    return true;
}

static std::string absolutePath(const char *p) {
    char cwd[1024];
    return p[0] == '/' || !getcwd(cwd, sizeof(cwd)) ? std::string(p) : std::string(cwd) + "/" + p;
}

// A path relative to the folder this program is in.
static std::string besideProgram(const char *relative) {
    char self[1024];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    std::string dir(self, n > 0 ? n : 0);
    return dir.substr(0, dir.rfind('/')) + "/" + relative;
}

static int usage() {
    fprintf(stderr, "Usage: legacyblox-server [--name TEXT] [--port N] [--max-players N] [--max-instances N] [--empty-close SECONDS]\n"
                    "                       [--bind ADDRESS] [--web-port N] [--web-bind ADDRESS] [--sync-rate N] [--sim-rate N]\n"
                    "                       [--threads N] [--device-physics]\n"
                    "                       [--web-requests] place.rbxl | folder ...\n"
                    "Published places go into the first folder given.\n");
    return 2;
}

int main(int argc, char **argv) {
    int port = NET_PORT, syncRate = 5, simRate = 30;
    const char *bindTo = nullptr, *path = nullptr;
    std::vector<const char*> paths;
    bool instance = false;
    const char *serverName = nullptr, *dataDir = "legacyblox-data", *phpDir = nullptr;
    int maxInstances = 8;
    // (a core is left for the network and the rest of the machine)
    int physicsThreads = threadsCores() > 4 ? 4 : threadsCores() > 1 ? threadsCores() - 1 : 1;
    bool devicePhysics = false, webRequests = false;
    double emptyClose = LOBBY_EMPTY_CLOSE;
    int webPort = 0;
    const char *webBind = "127.0.0.1";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--name") && i + 1 < argc) serverName = argv[++i];
        else if (!strcmp(argv[i], "--data") && i + 1 < argc) dataDir = argv[++i];
        else if (!strcmp(argv[i], "--php-dir") && i + 1 < argc) phpDir = argv[++i];
        else if (!strcmp(argv[i], "--max-players") && i + 1 < argc) maxPlayers = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bind") && i + 1 < argc) bindTo = argv[++i];
        else if (!strcmp(argv[i], "--sync-rate") && i + 1 < argc) syncRate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sim-rate") && i + 1 < argc) simRate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--threads") && i + 1 < argc) physicsThreads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--device-physics")) devicePhysics = true;
        else if (!strcmp(argv[i], "--web-requests")) webRequests = true;
        else if (!strcmp(argv[i], "--max-instances") && i + 1 < argc) maxInstances = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--empty-close") && i + 1 < argc) emptyClose = atof(argv[++i]);
        else if (!strcmp(argv[i], "--web-port") && i + 1 < argc) webPort = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--web-bind") && i + 1 < argc) webBind = argv[++i];
        else if (!strcmp(argv[i], "--instance")) instance = true;       // started by a lobby
        else if (argv[i][0] != '-') paths.push_back(argv[i]);
        else return usage();
    }
    if (paths.empty() || port <= 0 || port > 65535 || maxPlayers < 1 || maxPlayers > NET_MAX_PLAYERS ||
        syncRate < 1 || syncRate > 30 || simRate < 5 || simRate > 60 || maxInstances < 1 || maxInstances > 64 ||
        physicsThreads < 1 || physicsThreads > THREADS_MOST) return usage();
    DIR *folder = opendir(paths[0]);
    bool lobby = !instance;                 // instances are started by the lobby
    if (folder) closedir(folder);
    if (!lobby) {
        path = paths[0];
        threadsUse(physicsThreads);
        if (webRequests) { scriptHttpStart = httpStart; scriptHttpPoll = httpPoll; }
        if (!loadPlace(path)) return 1;
        srand((unsigned)(time(nullptr) ^ getpid()));
        if (!simLoad(path)) { fprintf(stderr, "Can't load %s\n", path); return 1; }
        randomFd = open("/dev/urandom", O_RDONLY);
        if (randomFd < 0) { perror("/dev/urandom"); return 1; }
    }

    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bindTo && inet_pton(AF_INET, bindTo, &addr.sin_addr) != 1) return usage();

    int listener = socket(AF_INET, SOCK_STREAM, 0), udp = socket(AF_INET, SOCK_DGRAM, 0), one = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (listener < 0 || udp < 0 || bind(listener, (sockaddr *)&addr, sizeof(addr)) || listen(listener, 8) ||
        (!lobby && bind(udp, (sockaddr *)&addr, sizeof(addr)))) {
        perror("Can't listen");
        return 1;
    }
    setNonBlocking(listener);
    setNonBlocking(udp);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);

    if (lobby) {
        close(udp);
        static Lobby l;
        for (size_t i = 0; i < paths.size(); i++) {
            lobbyAddPlaces(l, paths[i]);
            if (!l.placesDir.empty()) continue;
            if (DIR *dir = opendir(paths[i])) { l.placesDir = paths[i]; closedir(dir); }
        }
        // (an empty folder is fine: places can be published into it)
        if (l.places.empty() && l.placesDir.empty()) { fprintf(stderr, "No XML place files found\n"); return 1; }
        l.port = port; l.maxPlayers = maxPlayers; l.maxInstances = maxInstances; l.emptyClose = emptyClose;
        l.syncRate = syncRate; l.simRate = simRate; l.bind = bindTo; l.self = "/proc/self/exe";
        l.threads = physicsThreads; l.devicePhysics = devicePhysics; l.webRequests = webRequests;
        if (serverName) l.name = netCleanText(serverName, 40);
        std::string fingerprint;
        if (!tlsServe(dataDir, fingerprint)) { fprintf(stderr, "Can't set up encryption in %s\n", dataDir); return 1; }
        unsigned char key[32];
        randomFd = open("/dev/urandom", O_RDONLY);
        if (randomFd < 0 || read(randomFd, key, sizeof(key)) != sizeof(key)) { perror("/dev/urandom"); return 1; }
        fcntl(randomFd, F_SETFD, FD_CLOEXEC);
        l.ticketKey = tlsHex(key, sizeof(key));
        l.dataDir = absolutePath(dataDir);
        l.phpDir = phpDir ? std::string(phpDir) : besideProgram("../../Server/php");
        struct stat st;
        l.accounts = !stat((l.phpDir + "/api.php").c_str(), &st) &&
                     !system("php -r 'exit(extension_loaded(\"pdo_sqlite\") && defined(\"PASSWORD_ARGON2ID\") ? 0 : 1);' >/dev/null 2>&1");
        logLine("Key fingerprint: %s", fingerprint.substr(0, 32).c_str());
        logLine("Accounts: %s", l.accounts ? "on" : "off (needs php-cli with SQLite and Argon2)");
        char info[160];
        snprintf(info, sizeof(info), "%d place%s on port %d, up to %d servers of %d players", (int)l.places.size(),
                 l.places.size() == 1 ? "" : "s", port, maxInstances, maxPlayers);
        logLine("Lobby: %s", info);
        for (size_t i = 0; i < l.places.size(); i++) logLine("  %s", l.places[i].name.c_str());
        if (webPort) {
            sockaddr_in at;
            memset(&at, 0, sizeof(at));
            at.sin_family = AF_INET;
            at.sin_port = htons(webPort);
            if (webPort > 65535 || inet_pton(AF_INET, webBind, &at.sin_addr) != 1) return usage();
            l.web = socket(AF_INET, SOCK_STREAM, 0);
            setsockopt(l.web, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
            if (l.web < 0 || bind(l.web, (sockaddr *)&at, sizeof(at)) || listen(l.web, 8)) { perror("Can't listen for the web"); return 1; }
            setNonBlocking(l.web);
            fcntl(l.web, F_SETFD, FD_CLOEXEC);
            char number[16];
            snprintf(number, sizeof(number), "%d", webPort);
            logLine("Web (WebSocket) connections on %s port %s, for a tunnel or proxy", webBind, number);
        }
        return lobbyRun(l, listener);
    }
    // For the lobby that started us: ready, and later how many are playing
    int reported = -1;
    if (instance) {
        if (const char *k = getenv("LB_TICKET_KEY")) ticketKey = k;
        if (ticketKey.empty()) { fprintf(stderr, "Instances are started by the lobby\n"); return 1; }
    }
    if (instance && write(LOBBY_REPORT_FD, "ready\n", 6) != 6) return 1;

    char info[160];
    snprintf(info, sizeof(info), "\"%s\" (%.1f MB) on port %d, up to %d players", placeName.c_str(),
             place.size() / 1048576.0, port, maxPlayers);
    logLine("Serving %s", info);

    double nextGui = 0;

    double start = now(), nextSnapshot = start, nextSim = start, nextChanges = start, nextBodies = start;
    bool profile = getenv("OB_PROFILE") != nullptr;
    double busy = 0, worst = 0, reportAt = start + 5;
    int steps = 0;
    uint32_t ownSpeed = devicePhysics ? physicsScore(threadsCount()) : 0;
    if (devicePhysics) {
        char speed[32];
        snprintf(speed, sizeof(speed), "%u", ownSpeed);
        logLine("A faster device may do the physics (this server measures %s)", speed);
    }
    double nextSource = 0, nextSave = 0;
    while (!stopping) {
        std::vector<pollfd> fds;
        pollfd l = {listener, POLLIN, 0}, u = {udp, POLLIN, 0};
        fds.push_back(l);
        fds.push_back(u);
        for (size_t i = 0; i < clients.size(); i++) {
            pollfd p = {clients[i]->fd, (short)(POLLIN | ((clients[i]->out.empty() && !clients[i]->sendingPlace) ? 0 : POLLOUT)), 0};
            fds.push_back(p);
        }
        double due = nextSnapshot < nextSim ? nextSnapshot : nextSim;
        int wait = (int)((due - now()) * 1000);
        if (poll(fds.data(), fds.size(), wait < 0 ? 0 : wait + 1) < 0 && errno != EINTR) break;

        // Clients first: the list matches fds until someone new is accepted
        for (size_t i = 0; i < clients.size(); i++) {
            if (fds[i + 2].revents & (POLLIN | POLLERR | POLLHUP)) readClient(clients[i]);
            if (!clients[i]->drop && (fds[i + 2].revents & POLLOUT)) writeClient(clients[i]);
        }
        if (fds[1].revents & POLLIN) readUdp(udp);
        if (fds[0].revents & POLLIN) acceptClient(listener);

        double t = now();
        if (t >= nextSim) {
            double work = now();
            simStep(1.0f / simRate);
            sendSelf();
            if (t >= nextGui) { nextGui = t + 0.1; sendGui(); }
            if (!simSoundsOut.empty()) {
                for (size_t i = 0; i < clients.size(); i++)
                    if (clients[i]->stage == STAGE_PLAYING && !clients[i]->drop)
                        clients[i]->out.insert(clients[i]->out.end(), simSoundsOut.begin(), simSoundsOut.end());
                simSoundsOut.clear();
            }
            if (t >= nextChanges) {
                nextChanges += 1.0 / CHANGE_RATE;
                if (nextChanges < t) nextChanges = t + 1.0 / CHANGE_RATE;
                broadcastWorld();
            }
            if (t >= nextBodies) {
                nextBodies += 1.0 / syncRate;
                if (nextBodies < t) nextBodies = t + 1.0 / syncRate;
                sendBodies(udp, start);
            }
            work = now() - work;
            busy += work;
            if (work > worst) worst = work;
            steps++;
            nextSim += 1.0 / simRate;
            if (nextSim < now() - 0.25) nextSim = now();     // too slow: drop time rather than spiral
        }
        if (profile && t >= reportAt) {
            printf("sim: %.1f steps/s, %.1f%% of a core, worst step %.1f ms, %d bodies awake, %d players\n",
                   steps / 5.0, busy * 20, worst * 1000, physicsAwakeCount(), (int)simPlayers.size());
            fflush(stdout);
            busy = worst = 0;
            steps = 0;
            reportAt = t + 5;
        }
        if (devicePhysics && t >= nextSource) {
            nextSource = t + 0.25;
            sourceChoose(ownSpeed, t);
        }
        if (t >= nextSnapshot) {
            nextSnapshot += 1.0 / NET_SEND_RATE;
            if (nextSnapshot < t) nextSnapshot = t + 1.0 / NET_SEND_RATE;
            sendSnapshots(udp, start);
        }
        for (size_t i = 0; i < clients.size(); i++) {
            Client *c = clients[i];
            if (c->drop) continue;
            double quiet = t - c->heard;
            if (c->stage == STAGE_HELLO && t - c->connected > HELLO_TIMEOUT) c->drop = "no hello";
            else if (c->stage == STAGE_LOADING && quiet > LOADING_TIMEOUT) c->drop = "timed out while loading";
            else if (c->stage == STAGE_PLAYING && quiet > PLAYING_TIMEOUT) c->drop = "timed out";
            else if (c->out.size() > OUT_LIMIT) c->drop = "not receiving";
            else if (c->stage == STAGE_PLAYING && t >= c->nextPing) {
                c->nextPing = t + 2;
                NetWriter w;
                w.u32((uint32_t)(uint64_t)(t * 1000));
                send(c, NET_PING, w);
            }
        }
        removeDropped();
        if (t >= nextSave) {
            nextSave = t + 30;
            for (size_t i = 0; i < simPlayers.size(); i++) simSaveData(*simPlayers[i]);
        }
        if (instance) {
            while (!reports.empty()) {
                if (write(LOBBY_REPORT_FD, reports[0].data(), reports[0].size()) != (ssize_t)reports[0].size()) break;
                reports.erase(reports.begin());
            }
            int players = 0;
            for (size_t i = 0; i < clients.size(); i++) players += clients[i]->id != 0;
            if (players != reported) {
                char line[32];
                int n = snprintf(line, sizeof(line), "players %d\n", players);
                if (write(LOBBY_REPORT_FD, line, n) != n) break;        // the lobby is gone
                reported = players;
            }
        }
    }
    logLine("Stopping");
    for (size_t i = 0; i < simPlayers.size(); i++) simSaveData(*simPlayers[i]);
    for (size_t i = 0; i < clients.size(); i++) { close(clients[i]->fd); delete clients[i]; }
    return 0;
}
