/*
    The lobby: one server for many places.

    It lists the places, and sends each player who picks one to an instance: a
    separate server process running that place on its own port, so a place that
    crashes takes nothing else with it. The fullest instance with room is
    chosen. A new one is started when there is none; as soon as the last one
    with room fills up, another is started to take its place. Instances left
    empty are closed.

    An instance tells the lobby that it is ready, and how many are playing,
    through a pipe.

    Accounts allowed to (api.php: publishers and admins) can publish places into
    the places folder. A publisher replaces only their own; an admin any. What
    was there before is kept beside it as Name.rbxl.prev. Instances running the
    old version take no one new and close once empty.
*/

#ifndef _LOBBY_H_
#define _LOBBY_H_

#include "../CoreEngine/Net/web.h"
#include <algorithm>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <list>
#include <map>
#include <set>
#include "../CoreEngine/Net/ticket.h"

#define LOBBY_REPORT_FD     3
#define LOBBY_RESERVE       30.0    // seconds a sent player's place is held until they arrive
#define LOBBY_EMPTY_CLOSE   60.0    // an empty instance closes after this long
#define LOBBY_START_LIMIT   120.0   // an instance that isn't ready by now has failed
#define LOBBY_QUIET_LIMIT   30.0    // a visitor that stops answering pings has gone
#define LOBBY_RETRY         10.0    // after a failed start
#define LOBBY_API_RUNNING   4       // account requests handled at once
#define LOBBY_API_QUEUE     64
#define LOBBY_API_TIMEOUT   20.0
#define LOBBY_API_BURST     40      // requests from one address in ten seconds
#define LOBBY_UPLOADS       2       // places being received at once (each held in memory)
#define LOBBY_UPLOAD_LIMIT  600.0   // an upload that takes longer is dropped
#define LOBBY_API_PUBLISH   -1      // ApiCall request: may this account publish?

struct LobbyPlace {
    std::string path, name, description, owner;
    std::vector<unsigned char> picture;
    uint64_t pictureHash = 0;
    uint32_t modified = 0;
    double failedAt = -1e9;
};

struct Instance {
    int place, port, number;        // number: "Server 1" of its place
    pid_t pid;
    int fd;                         // its reports
    std::string line;
    bool ready = false, closing = false;
    int players = 0;
    bool stale = false;             // its place has been published anew since
    std::vector<double> reserved;   // expiry times
    std::set<int> users;            // accounts playing
    double started, emptySince;
};

// A place being published
struct Upload {
    int state = 0;                  // 0: none, 1: asking the accounts, 2: receiving
    std::string name, description, owner;
    bool admin = false;
    uint32_t placeSize = 0, pictureSize = 0;
    std::vector<unsigned char> data;
    double started = 0;
};

struct Visitor {
    int fd;
    TlsLink *tls = nullptr;
    int serial = 0;
    std::string name, colors, face;     // from HELLO, for guests
    std::string token;                  // sent with PICK
    Ticket who;                         // filled before sending them on
    int checking = 0;                   // 1: asking the accounts who they are, 2: known
    in_addr address;
    std::vector<unsigned char> in, out;
    double connected, heard, nextList = 0;
    bool hello = false;
    int picked = -1;                // waiting for an instance of this place
    int wanted = 0;                 // that one in particular (its port), or 0 for any
    int viewing = -1;
    int picture = -1;               // being sent
    size_t pictureSent = 0;
    bool sent = false;              // redirected: close once it has gone out
    const char *drop = nullptr;
    // A web connection (WebSocket, from a tunnel or proxy on this machine)
    bool web = false, upgraded = false;
    std::vector<unsigned char> webIn, wire;
    Upload publish;
    int relay = -1;                 // the instance this one is passed on to
    std::vector<unsigned char> up;  // waiting to go to it
};

struct Lobby {
    int web = -1;                   // its listening socket
    std::vector<LobbyPlace> places;
    std::list<Instance> instances;
    std::vector<Visitor*> visitors;
    int port = NET_PORT, maxPlayers = 12, maxInstances = 8, syncRate = 5, simRate = 30;
    int threads = 1;                // each instance's, for physics
    bool devicePhysics = false;     // instances may have a player's device do the physics
    bool webRequests = false;       // place scripts may reach the web
    double emptyClose = LOBBY_EMPTY_CLOSE;
    std::string name = "LegacyBLOX server";
    std::string dataDir, phpDir, ticketKey;
    std::string placesDir;          // where published places go (empty: none can)
    bool accounts = false;
    int serial = 0;
    const char *bind = nullptr, *self = nullptr;
};

// One request being answered by api.php.
struct ApiCall {
    int visitor, request;           // request 0: the lobby's own "who is this?"
    std::string input, output;
    pid_t pid = 0;
    int in = -1, out = -1;
    size_t written = 0;
    double started = 0;
};

static std::list<ApiCall> apiCalls;
static std::map<uint32_t, std::vector<double> > apiRates;      // by address

static int lobbyLoad(const Instance &i) { return i.players + (int)i.reserved.size(); }

// Returns the new instance's port, or 0.
static int lobbyStart(Lobby &l, int place) {
    int running = 0;
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) running++;
    if (running >= l.maxInstances || now() - l.places[place].failedAt < LOBBY_RETRY) return 0;
    int number = 1;
    for (bool taken = true; taken;) {
        taken = false;
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
            if (i->place == place && i->number == number) { taken = true; number++; }
    }
    int port = l.port + 1;
    for (bool taken = true; taken;) {
        taken = false;
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
            if (i->port == port) { taken = true; port++; }
    }
    if (port > 65535) return 0;
    int report[2];
    if (pipe(report)) return 0;
    char portText[16], maxText[16], syncText[16], simText[16], threadText[16];
    snprintf(threadText, sizeof(threadText), "%d", l.threads);
    snprintf(portText, sizeof(portText), "%d", port);
    snprintf(maxText, sizeof(maxText), "%d", l.maxPlayers);
    snprintf(syncText, sizeof(syncText), "%d", l.syncRate);
    snprintf(simText, sizeof(simText), "%d", l.simRate);
    std::vector<const char*> args;
    args.push_back("legacyblox-server");
    args.push_back("--instance");
    args.push_back("--port"); args.push_back(portText);
    args.push_back("--max-players"); args.push_back(maxText);
    args.push_back("--sync-rate"); args.push_back(syncText);
    args.push_back("--sim-rate"); args.push_back(simText);
    args.push_back("--threads"); args.push_back(threadText);
    if (l.devicePhysics) args.push_back("--device-physics");
    if (l.webRequests) args.push_back("--web-requests");
    if (l.bind) { args.push_back("--bind"); args.push_back(l.bind); }
    args.push_back(l.places[place].path.c_str());
    args.push_back(nullptr);
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        setenv("LB_TICKET_KEY", l.ticketKey.c_str(), 1);
        prctl(PR_SET_PDEATHSIG, SIGTERM);           // no instance outlives its lobby
        if (getppid() != parent) _exit(1);
        if (report[1] != LOBBY_REPORT_FD) dup2(report[1], LOBBY_REPORT_FD);
        for (int fd = LOBBY_REPORT_FD + 1; fd < 1024; fd++) close(fd);
        // Its output goes to a log of its own
        char logName[64];
        snprintf(logName, sizeof(logName), "instance-%d.log", port);
        int out = open(logName, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out >= 0) { dup2(out, 1); dup2(out, 2); if (out > LOBBY_REPORT_FD) close(out); }
        execv(l.self, (char *const *)args.data());
        _exit(127);
    }
    close(report[1]);
    if (pid < 0) { close(report[0]); return 0; }
    setNonBlocking(report[0]);
    Instance i;
    i.place = place; i.port = port; i.number = number; i.pid = pid; i.fd = report[0];
    i.started = i.emptySince = now();
    l.instances.push_back(i);
    char what[200];
    snprintf(what, sizeof(what), "Starting \"%s\" on port %d", l.places[place].name.c_str(), port);
    logLine("%s", what);
    return port;
}

// Is there an instance of the place that can take one more (or will, once ready)?
static Instance *lobbyRoom(Lobby &l, int place) {
    Instance *best = nullptr;
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) {
        if (i->place != place || i->closing || i->stale || lobbyLoad(*i) >= l.maxPlayers) continue;
        // The fullest that is ready, else one still starting
        if (!best || (i->ready && !best->ready) || (i->ready == best->ready && lobbyLoad(*i) > lobbyLoad(*best))) best = &*i;
    }
    return best;
}

static void lobbyReports(Lobby &l) {
    double t = now();
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end();) {
        char buf[256];
        ssize_t n;
        bool gone = false;
        while ((n = read(i->fd, buf, sizeof(buf))) > 0) i->line.append(buf, n);
        if (n == 0) gone = true;
        size_t end;
        while ((end = i->line.find('\n')) != std::string::npos) {
            std::string line = i->line.substr(0, end);
            i->line.erase(0, end + 1);
            if (line == "ready") i->ready = true;
            else if (!line.compare(0, 5, "join ")) i->users.insert(atoi(line.c_str() + 5));
            else if (!line.compare(0, 6, "leave ")) i->users.erase(atoi(line.c_str() + 6));
            else if (!line.compare(0, 8, "players ")) {
                int players = atoi(line.c_str() + 8);
                // Those who arrived no longer need their place held
                for (int k = i->players; k < players && !i->reserved.empty(); k++) i->reserved.erase(i->reserved.begin());
                i->players = players;
            }
        }
        while (!i->reserved.empty() && i->reserved.front() < t) i->reserved.erase(i->reserved.begin());
        if (lobbyLoad(*i) > 0) i->emptySince = t;
        if (!i->ready && t - i->started > LOBBY_START_LIMIT && !i->closing) { kill(i->pid, SIGKILL); i->closing = true; }
        if (gone) {
            int status = 0;
            close(i->fd);
            waitpid(i->pid, &status, 0);
            char what[200];
            snprintf(what, sizeof(what), "\"%s\" on port %d has closed%s", l.places[i->place].name.c_str(), i->port,
                     i->closing ? "" : " unexpectedly");
            logLine("%s", what);
            if (!i->ready) l.places[i->place].failedAt = t;
            i = l.instances.erase(i);
        } else {
            ++i;
        }
    }
    // Close instances nobody needs: empty for a while, unless it is the one
    // place left to join while others of its place are full.
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) {
        if (i->closing || !i->ready || lobbyLoad(*i) > 0 || t - i->emptySince < (i->stale ? 5.0 : l.emptyClose)) continue;
        bool othersBusy = false, otherRoom = false;
        for (std::list<Instance>::iterator o = l.instances.begin(); o != l.instances.end(); ++o) {
            if (o == i || o->place != i->place || o->closing) continue;
            if (lobbyLoad(*o) > 0) othersBusy = true;
            if (lobbyLoad(*o) < l.maxPlayers) otherRoom = true;
        }
        if (othersBusy && !otherRoom && !i->stale) continue;
        kill(i->pid, SIGTERM);
        i->closing = true;
    }
}

static void lobbyList(Lobby &l, Visitor &v) {
    NetWriter w;
    w.str(l.name);
    w.u8(l.accounts);
    w.u8((unsigned)l.places.size());
    for (size_t p = 0; p < l.places.size(); p++) {
        int players = 0, servers = 0;
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
            if (i->place == (int)p && !i->closing) { players += i->players; servers++; }
        w.str(l.places[p].name);
        w.u32(l.places[p].modified);
        w.u16(players);
        w.u8(servers);
        w.u8(l.maxPlayers);
        w.u64(l.places[p].pictureHash);
    }
    netFrame(v.out, NET_PLACES, w);
}

static void lobbyDetails(Lobby &l, Visitor &v) {
    if (v.viewing < 0) return;
    const LobbyPlace &p = l.places[v.viewing];
    NetWriter w;
    w.u8(v.viewing);
    w.u16((unsigned)p.description.size());
    w.bytes(p.description.data(), p.description.size());
    std::vector<std::pair<int, const Instance*> > list;
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        if (i->place == v.viewing && !i->closing && !i->stale) list.push_back(std::make_pair(i->number, &*i));
    std::sort(list.begin(), list.end());
    if (list.size() > NET_MAX_LISTED_INSTANCES) list.resize(NET_MAX_LISTED_INSTANCES);
    w.u8((unsigned)list.size());
    for (size_t k = 0; k < list.size(); k++) {
        w.u16(list[k].second->port);
        w.u16(list[k].first);
        w.u8(list[k].second->players);
        w.u8(list[k].second->ready ? 0 : NET_INSTANCE_STARTING);
    }
    netFrame(v.out, NET_DETAILS, w);
}

// The picture goes out in pieces as the connection takes it.
static void lobbyPicture(Lobby &l, Visitor &v) {
    while (v.picture >= 0 && v.out.size() < 32 * 1024) {
        const std::vector<unsigned char> &data = l.places[v.picture].picture;
        size_t n = data.size() - v.pictureSent;
        if (n > NET_CHUNK) n = NET_CHUNK;
        NetWriter w;
        w.u8(v.picture);
        w.u32((uint32_t)data.size());
        w.u32((uint32_t)v.pictureSent);
        w.bytes(data.data() + v.pictureSent, n);
        netFrame(v.out, NET_PICTURE, w);
        v.pictureSent += n;
        if (v.pictureSent >= data.size()) v.picture = -1;
    }
}

static void lobbyReject(Visitor &v, const char *why) {
    NetWriter w;
    w.str(why);
    netFrame(v.out, NET_REJECT, w);
    v.drop = why;
}

static void lobbySorry(Visitor &v, const char *why) {
    NetWriter w;
    w.str(why);
    netFrame(v.out, NET_SORRY, w);
    v.picked = -1;
    v.wanted = 0;
    v.checking = 0;
}

static Instance *lobbyByPort(Lobby &l, int port) {
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        if (i->port == port && !i->closing) return &*i;
    return nullptr;
}

static const char *lobbyWhyNot(Lobby &l, int place) {
    return now() - l.places[place].failedAt < LOBBY_RETRY ? "That place failed to start" : "No more servers can be started";
}

// ---- accounts: each request is one run of api.php -------------------------------------

static std::string apiEscape(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == '\\') r += "\\\\";
        else if (s[i] == '\t') r += "\\t";
        else if (s[i] == '\n') r += "\\n";
        else if (s[i] != '\r') r += s[i];
    return r;
}

// What api.php is told besides the request: the address, who is playing where
// ("userid,port,place;") and whose the places are ("owner,place;").
static std::string apiContext(Lobby &l, in_addr address) {
    std::string online, owners;
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        for (std::set<int>::iterator u = i->users.begin(); u != i->users.end(); ++u) {
            char head[48];
            snprintf(head, sizeof(head), "%d,%d,", *u, i->port);
            online += head + l.places[i->place].name + ";";
        }
    for (size_t p = 0; p < l.places.size(); p++)
        if (!l.places[p].owner.empty()) owners += l.places[p].owner + "," + l.places[p].name + ";";
    return std::string(inet_ntoa(address)) + "\t" + apiEscape(online) + "\t" + apiEscape(owners) + "\n";
}

static void apiReply(Visitor &v, int request, const std::string &text) {
    size_t at = 0;
    do {
        size_t n = text.size() - at > 12000 ? 12000 : text.size() - at;
        NetWriter w;
        w.u16(request);
        w.u8(at + n < text.size());
        w.bytes(text.data() + at, n);
        netFrame(v.out, NET_API_REPLY, w);
        at += n;
    } while (at < text.size());
}

static bool apiAllowed(uint32_t address) {
    std::vector<double> &times = apiRates[address];
    double t = now();
    while (!times.empty() && times.front() < t - 10) times.erase(times.begin());
    if (times.size() >= LOBBY_API_BURST) return false;
    times.push_back(t);
    if (apiRates.size() > 4096) apiRates.clear();
    return true;
}

static void publishAnswer(Visitor &v, int state, const std::string &text) {
    NetWriter w;
    w.u8(state);
    w.str(text);
    netFrame(v.out, NET_PUBLISHED, w);
    if (state != NET_PUBLISH_SEND) v.publish = Upload();
}

static void apiQueue(Lobby &l, Visitor &v, int request, const std::string &line) {
    int mine = 0;
    for (std::list<ApiCall>::iterator c = apiCalls.begin(); c != apiCalls.end(); ++c) mine += c->visitor == v.serial;
    if (!l.accounts || apiCalls.size() >= LOBBY_API_QUEUE || mine >= 8 || !apiAllowed(v.address.s_addr)) {
        if (request > 0) apiReply(v, request, l.accounts ? "error\tThe server is busy. Try again.\n" : "error\tThis server has no accounts\n");
        else if (request == LOBBY_API_PUBLISH) publishAnswer(v, NET_PUBLISH_REFUSED, l.accounts ? "The server is busy. Try again." : "This server has no accounts");
        else v.drop = "too many requests";
        return;
    }
    ApiCall c;
    c.visitor = v.serial;
    c.request = request;
    c.input = apiContext(l, v.address) + line + "\n";
    apiCalls.push_back(c);
}

static bool apiSpawn(Lobby &l, ApiCall &c) {
    int in[2], out[2];
    if (pipe(in)) return false;
    if (pipe(out)) { close(in[0]); close(in[1]); return false; }
    std::string script = l.phpDir + "/api.php";
    pid_t pid = fork();
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        for (int fd = 3; fd < 1024; fd++) close(fd);
        setenv("LB_DATA", l.dataDir.c_str(), 1);
        execlp("php", "php", script.c_str(), (char *)nullptr);
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    if (pid < 0) { close(in[1]); close(out[0]); return false; }
    c.pid = pid;
    c.in = in[1];
    c.out = out[0];
    setNonBlocking(c.in);
    setNonBlocking(c.out);
    c.started = now();
    return true;
}

static Visitor *lobbyVisitor(Lobby &l, int serial) {
    for (size_t i = 0; i < l.visitors.size(); i++)
        if (l.visitors[i]->serial == serial && !l.visitors[i]->drop) return l.visitors[i];
    return nullptr;
}

static void lobbySorry(Visitor &v, const char *why);

// The answer to "who is this?" for a player about to be sent on.
static void apiWho(Visitor &v, const std::string &text) {
    std::vector<std::string> f;
    size_t line = text.find('\n');
    if (text.compare(0, 3, "ok\n") || line == std::string::npos) {
        lobbySorry(v, "Please sign in again");
        v.checking = 0;
        return;
    }
    size_t at = line + 1, end = text.find('\n', at);
    std::string row = text.substr(at, end - at);
    for (size_t tab = 0, from = 0; tab != std::string::npos; from = tab + 1) {
        tab = row.find('\t', from);
        f.push_back(row.substr(from, tab == std::string::npos ? tab : tab - from));
    }
    if (f.size() < 4) { lobbySorry(v, "The server had a problem"); v.checking = 0; return; }
    v.who.user = atoi(f[0].c_str());
    v.who.name = netCleanName(f[1]);
    v.who.colors = f[2];
    v.who.face = netCleanFace(f[3]);
    v.checking = 2;
}

// The place of that name, whatever its capitals, or -1.
static int publishFind(Lobby &l, const std::string &name) {
    for (size_t p = 0; p < l.places.size(); p++)
        if (!strcasecmp(l.places[p].name.c_str(), name.c_str())) return (int)p;
    return -1;
}

// Why this upload can't go up (nullptr: it can).
static const char *publishWhyNot(Lobby &l, const Upload &u) {
    int at = publishFind(l, u.name);
    if (at < 0) return l.places.size() >= NET_MAX_PLACES ? "The server has no room for another place" : nullptr;
    if (!u.admin && strcasecmp(l.places[at].owner.c_str(), u.owner.c_str()))
        return "Another player's place has that name";
    return nullptr;
}

// The accounts' answer to "may they publish?"
static void publishAllowed(Lobby &l, Visitor &v, const std::string &text) {
    if (v.publish.state != 1) return;
    size_t line = text.find('\n');
    if (text.compare(0, 3, "ok\n") || line == std::string::npos) {
        std::string why = "The server had a problem";
        if (!text.compare(0, 6, "error\t")) why = netCleanText(text.substr(6, line == std::string::npos ? line : line - 6), 120);
        publishAnswer(v, NET_PUBLISH_REFUSED, why);
        return;
    }
    // role, name
    std::string row = text.substr(line + 1, text.find('\n', line + 1) - line - 1);
    size_t tab = row.find('\t');
    if (tab == std::string::npos) { publishAnswer(v, NET_PUBLISH_REFUSED, "The server had a problem"); return; }
    v.publish.admin = atoi(row.c_str()) >= 2;
    v.publish.owner = netCleanName(row.substr(tab + 1));
    if (const char *why = publishWhyNot(l, v.publish)) { publishAnswer(v, NET_PUBLISH_REFUSED, why); return; }
    v.publish.state = 2;
    v.publish.started = now();
    v.publish.data.reserve(v.publish.placeSize + v.publish.pictureSize);
    publishAnswer(v, NET_PUBLISH_SEND, "");
}

// Written beside the file and then moved over it, so it is never half there.
static bool publishWrite(const std::string &path, const void *data, size_t n) {
    std::string beside = path + ".new";
    FILE *f = fopen(beside.c_str(), "wb");
    bool ok = f && fwrite(data, 1, n, f) == n;
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(beside.c_str(), path.c_str()) == 0;
    if (!ok) unlink(beside.c_str());
    return ok;
}

static void lobbyExtras(LobbyPlace &p);

// All of it has arrived: put it up.
static void publishFinish(Lobby &l, Visitor &v) {
    Upload &u = v.publish;
    if (const char *why = publishWhyNot(l, u)) { publishAnswer(v, NET_PUBLISH_REFUSED, why); return; }
    const unsigned char *d = u.data.data();
    if (u.placeSize < 16 || memcmp(d, "<roblox", 7) || d[7] == '!') {
        publishAnswer(v, NET_PUBLISH_REFUSED, "That isn't a place the server can open");
        return;
    }
    int at = publishFind(l, u.name);
    bool fresh = at < 0;
    LobbyPlace p;
    p.name = fresh ? u.name : l.places[at].name;
    p.path = fresh ? l.placesDir + "/" + u.name + ".rbxl" : l.places[at].path;
    // (a file the lobby didn't list is left alone)
    if (fresh && !access(p.path.c_str(), F_OK)) {
        publishAnswer(v, NET_PUBLISH_REFUSED, "The server already has a file of that name");
        return;
    }
    std::string base = p.path.substr(0, p.path.rfind('.'));
    if (!fresh) {                   // what was there is kept
        std::string before = p.path + ".prev";
        unlink(before.c_str());
        if (link(p.path.c_str(), before.c_str())) logLine("%s", "Couldn't keep the old version of a place");
    }
    if (!publishWrite(p.path, d, u.placeSize)) {
        publishAnswer(v, NET_PUBLISH_REFUSED, "The server couldn't save it");
        return;
    }
    if (fresh) publishWrite(base + ".owner", u.owner.data(), u.owner.size());
    static const unsigned char png[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    if (u.pictureSize >= 8 && !memcmp(d + u.placeSize, png, 8)) publishWrite(base + ".png", d + u.placeSize, u.pictureSize);
    if (!u.description.empty()) publishWrite(base + ".txt", u.description.data(), u.description.size());
    lobbyExtras(p);
    if (fresh) {
        l.places.push_back(p);
    } else {
        // (anyone part way through the old picture starts again later)
        for (size_t i = 0; i < l.visitors.size(); i++)
            if (l.visitors[i]->picture == at) l.visitors[i]->picture = -1;
        l.places[at] = p;
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
            if (i->place == at) i->stale = true;
    }
    char what[200];
    snprintf(what, sizeof(what), "%s published \"%s\" (%u KB)", u.owner.c_str(), p.name.c_str(), u.placeSize / 1024);
    logLine("%s", what);
    publishAnswer(v, NET_PUBLISH_DONE, p.name);
    v.nextList = 0;
}

static void apiStep(Lobby &l) {
    int running = 0;
    for (std::list<ApiCall>::iterator c = apiCalls.begin(); c != apiCalls.end(); ++c) running += c->pid != 0;
    for (std::list<ApiCall>::iterator c = apiCalls.begin(); c != apiCalls.end();) {
        bool done = false;
        if (!c->pid) {
            if (running >= LOBBY_API_RUNNING) { ++c; continue; }
            if (!apiSpawn(l, *c)) { c->output = "error\tThe server had a problem\n"; done = true; }
            else running++;
        }
        if (c->pid) {
            if (c->in >= 0) {
                ssize_t n = write(c->in, c->input.data() + c->written, c->input.size() - c->written);
                if (n > 0) c->written += n;
                if (c->written >= c->input.size() || (n < 0 && errno != EAGAIN && errno != EINTR)) { close(c->in); c->in = -1; }
            }
            char buf[4096];
            ssize_t n;
            while ((n = read(c->out, buf, sizeof(buf))) > 0)
                if (c->output.size() < NET_API_REPLY_MAX) c->output.append(buf, n);
            bool late = now() - c->started > LOBBY_API_TIMEOUT;
            if (n == 0 || late) {
                if (c->in >= 0) close(c->in);
                close(c->out);
                if (late) kill(c->pid, SIGKILL);
                waitpid(c->pid, nullptr, 0);
                if (late || (c->output.compare(0, 2, "ok") && c->output.compare(0, 5, "error"))) {
                    logLine("%s", "An account request failed (is php-cli with SQLite installed?)");
                    c->output = "error\tThe server had a problem\n";
                }
                running--;
                done = true;
            }
        }
        if (!done) { ++c; continue; }
        if (Visitor *v = lobbyVisitor(l, c->visitor)) {
            if (c->request > 0) apiReply(*v, c->request, c->output);
            else if (c->request == LOBBY_API_PUBLISH) publishAllowed(l, *v, c->output);
            else apiWho(*v, c->output);
        }
        c = apiCalls.erase(c);
    }
}

// A guest: "Guest_1234", with the colours and face they brought.
static void lobbyGuest(Visitor &v) {
    unsigned r = 0;
    if (read(randomFd, &r, sizeof(r)) != sizeof(r)) r = rand();
    char name[24];
    snprintf(name, sizeof(name), "Guest_%04u", r % 10000);
    v.who = Ticket();
    v.who.name = name;
    v.who.colors = v.colors;
    v.who.face = v.face;
    v.checking = 2;
}

static std::string lobbyTicket(Lobby &l, Visitor &v) {
    unsigned char nonce[8];
    if (read(randomFd, nonce, sizeof(nonce)) != sizeof(nonce)) return std::string();
    v.who.nonce = tlsHex(nonce, sizeof(nonce));
    return ticketMake(l.ticketKey, v.who);
}

// Send waiting players on, starting instances as needed.
static void lobbyMatch(Lobby &l) {
    for (size_t k = 0; k < l.visitors.size(); k++) {
        Visitor &v = *l.visitors[k];
        if (v.drop || v.picked < 0 || v.sent) continue;
        // First: who are they?
        if (v.checking == 0) {
            if (v.token.empty()) {
                if (v.who.name.empty()) lobbyGuest(v);
                else v.checking = 2;
            } else {
                v.checking = 1;
                apiQueue(l, v, 0, "whoami\t" + apiEscape(v.token));
            }
        }
        if (v.checking != 2) continue;
        Instance *i;
        if (v.wanted == NET_NEW_INSTANCE) {             // another one, just for them to begin with
            v.wanted = lobbyStart(l, v.picked);
            if (!v.wanted) lobbySorry(v, lobbyWhyNot(l, v.picked));
            continue;
        }
        if (v.wanted) {
            i = lobbyByPort(l, v.wanted);
            if (!i || i->place != v.picked || i->stale) { lobbySorry(v, "That server has closed"); continue; }
            if (lobbyLoad(*i) >= l.maxPlayers) { lobbySorry(v, "That server is full"); continue; }
        } else {
            i = lobbyRoom(l, v.picked);
            if (!i) {
                if (!lobbyStart(l, v.picked)) lobbySorry(v, lobbyWhyNot(l, v.picked));
                continue;
            }
        }
        if (!i->ready) continue;
        i->reserved.push_back(now() + LOBBY_RESERVE);
        std::string ticket = lobbyTicket(l, v);
        NetWriter w;
        w.u16(i->port);
        w.u16((unsigned)ticket.size());
        w.bytes(ticket.data(), ticket.size());
        netFrame(v.out, NET_REDIRECT, w);
        v.sent = true;
        // That was the last room: have the next one ready
        if (!lobbyRoom(l, v.picked)) lobbyStart(l, v.picked);
    }
    // The same when it filled with players who came straight to its port
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        if (!i->closing && !i->stale && i->players >= l.maxPlayers && !lobbyRoom(l, i->place)) { lobbyStart(l, i->place); break; }
}

static void lobbyFrames(Lobby &l, Visitor &v) {
    size_t pos = 0;
    int type;
    const unsigned char *p;
    size_t len;
    while (!v.drop) {
        int got = netNextFrame(v.in, &pos, &type, &p, &len);
        if (got < 0) { v.drop = "bad data"; break; }
        if (!got) break;
        NetReader r(p, len);
        if (!v.hello) {
            uint32_t magic = r.u32();
            unsigned version = r.u16();
            if (type != NET_HELLO || !r.ok || magic != NET_MAGIC) v.drop = "not a LegacyBLOX client";
            else if (version != NET_VERSION) lobbyReject(v, "The server runs a different version");
            else {
                v.name = netCleanName(r.str());
                int colors[NET_COLORS];
                for (int i = 0; i < NET_COLORS; i++) colors[i] = (int)r.u16();
                v.face = netCleanFace(r.str());
                char text[64];
                snprintf(text, sizeof(text), "%d %d %d %d %d %d", colors[0], colors[1], colors[2], colors[3], colors[4], colors[5]);
                v.colors = text;
                if (!r.ok) v.drop = "bad hello";
                else v.hello = true;
            }
        } else if (type == NET_PICK) {
            unsigned place = r.u8();
            int wanted = r.u16();
            std::string token = r.str();
            if (!r.ok || place >= l.places.size() || v.picked >= 0 || token.size() > NET_TOKEN_MAX) v.drop = "bad choice";
            else {
                // A guest keeps their name while connected
                if (!token.empty() || v.who.user) v.who = Ticket();
                v.token = token;
                v.checking = 0;
                v.picked = (int)place;
                v.wanted = wanted;
            }
        } else if (type == NET_PUBLISH) {
            std::string token = r.str(), name = netCleanPlaceName(r.str());
            size_t len = r.u16();
            if (!r.ok || len > NET_MAX_DESCRIPTION || len > r.left() || token.size() > NET_TOKEN_MAX) { v.drop = "bad request"; break; }
            std::string description;
            for (size_t i = 0; i < len; i++) {
                unsigned c = r.u8();
                if (c == '\n' || (c >= 32 && c < 127)) description += (char)c;
            }
            uint32_t placeSize = r.u32(), pictureSize = r.u32();
            if (!r.ok || v.publish.state) { v.drop = "bad request"; break; }
            int busy = 0;
            for (size_t i = 0; i < l.visitors.size(); i++) busy += l.visitors[i]->publish.state != 0;
            const char *why = l.placesDir.empty() ? "This server doesn't take new places" :
                              token.empty() ? "Sign in to publish" : name.empty() ? "Give the place a name" :
                              placeSize > NET_MAX_PLACE ? "The place is too big (32 MB at most)" :
                              pictureSize > NET_MAX_PICTURE ? "The picture is too big" :
                              busy >= LOBBY_UPLOADS ? "Others are publishing. Try again in a minute." : nullptr;
            if (why) { publishAnswer(v, NET_PUBLISH_REFUSED, why); continue; }
            v.publish.state = 1;
            v.publish.name = name;
            v.publish.description = description;
            v.publish.placeSize = placeSize;
            v.publish.pictureSize = pictureSize;
            v.publish.started = now();
            apiQueue(l, v, LOBBY_API_PUBLISH, "publisher\t" + apiEscape(token));
        } else if (type == NET_PUBLISH_DATA) {
            Upload &u = v.publish;
            if (u.state != 2) continue;         // refused since it was sent
            if (len > (size_t)u.placeSize + u.pictureSize - u.data.size()) { v.drop = "bad data"; break; }
            u.data.insert(u.data.end(), p, p + len);
            if (u.data.size() == (size_t)u.placeSize + u.pictureSize) publishFinish(l, v);
        } else if (type == NET_API) {
            int request = r.u16();
            std::string line((const char *)r.p, r.left());
            if (!r.ok || !request || line.empty() || line.size() > NET_API_MAX || line.find('\n') != std::string::npos ||
                line.find('\0') != std::string::npos) v.drop = "bad request";
            else apiQueue(l, v, request, line);
        } else if (type == NET_VIEW) {
            unsigned place = r.u8();
            if (!r.ok || (place != 255 && place >= l.places.size())) v.drop = "bad choice";
            else { v.viewing = place == 255 ? -1 : (int)place; lobbyDetails(l, v); }
        } else if (type == NET_WANT_PICTURE) {
            unsigned place = r.u8();
            if (!r.ok || place >= l.places.size()) v.drop = "bad choice";
            else if (!l.places[place].picture.empty()) { v.picture = (int)place; v.pictureSent = 0; }
        } else if (type != NET_PONG) {
            v.drop = "unknown message";
        }
    }
    v.in.erase(v.in.begin(), v.in.begin() + pos);
}

// A web visitor's first words: "GET path" asking for a WebSocket.
static void lobbyUpgrade(Lobby &l, Visitor &v) {
    static const char ending[] = "\r\n\r\n";
    std::vector<unsigned char>::iterator end = std::search(v.webIn.begin(), v.webIn.end(), ending, ending + 4);
    if (end == v.webIn.end()) { if (v.webIn.size() > WS_MAX_HEAD) v.drop = "bad request"; return; }
    std::string head(v.webIn.begin(), end + 2);
    v.webIn.erase(v.webIn.begin(), end + 4);
    std::string key = wsHeader(head, "Sec-WebSocket-Key");
    size_t space = head.find(' ', 4);
    if (head.compare(0, 4, "GET ") || space == std::string::npos || key.empty() || key.size() > 64 ||
        strcasecmp(wsHeader(head, "Upgrade").c_str(), "websocket")) {
        static const char sorry[] = "HTTP/1.1 426 Upgrade Required\r\nContent-Length: 31\r\nConnection: close\r\n\r\n"
                                    "This is a LegacyBLOX server.\r\n\r\n";
        v.wire.insert(v.wire.end(), sorry, sorry + sizeof(sorry) - 1);
        v.sent = true;
        return;
    }
    std::string path = head.substr(4, space - 4);
    // Who it really is, as the tunnel says; only believed from this machine
    in_addr real;
    if ((ntohl(v.address.s_addr) >> 24) == 127) {
        std::string from = wsHeader(head, "CF-Connecting-IP");
        if (!from.empty() && inet_pton(AF_INET, from.c_str(), &real) == 1) v.address = real;
        else if (!from.empty()) v.address.s_addr = htonl(0x0A000000u | (netHash((const unsigned char *)from.data(), from.size()) & 0xFFFFFF));
    }
    int same = 0;
    for (size_t i = 0; i < l.visitors.size(); i++)
        if (l.visitors[i]->address.s_addr == v.address.s_addr) same++;
    if (same > MAX_PER_ADDRESS) { v.drop = "too many connections"; return; }
    if (path.compare(0, 10, "/instance/") == 0) {
        Instance *i = lobbyByPort(l, atoi(path.c_str() + 10));
        if (!i || !i->ready) { v.drop = "no such server"; return; }
        sockaddr_in to;
        memset(&to, 0, sizeof(to));
        to.sin_family = AF_INET;
        to.sin_port = htons(i->port);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (l.bind) inet_pton(AF_INET, l.bind, &to.sin_addr);
        v.relay = socket(AF_INET, SOCK_STREAM, 0);
        if (v.relay < 0) { v.drop = "no socket"; return; }
        setNonBlocking(v.relay);
        fcntl(v.relay, F_SETFD, FD_CLOEXEC);
        if (connect(v.relay, (sockaddr *)&to, sizeof(to)) && errno != EINPROGRESS) { v.drop = "can't reach that server"; return; }
    }
    std::string answer = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                         wsAccept(key) + "\r\n\r\n";
    v.wire.insert(v.wire.end(), answer.begin(), answer.end());
    v.upgraded = true;
}

// Read what a web visitor has sent, and what its instance has for it.
static void lobbyWebReceive(Lobby &l, Visitor &v, double t) {
    unsigned char buf[4096];
    for (int reads = 0; reads < 16 && !v.drop && v.up.size() < 64 * 1024; reads++) {
        ssize_t n = recv(v.fd, buf, sizeof(buf), 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) v.drop = "left";
        if (n <= 0) break;
        v.webIn.insert(v.webIn.end(), buf, buf + n);
        v.heard = t;
        if (!v.upgraded && !v.sent) lobbyUpgrade(l, v);
        if (v.upgraded && !v.drop) {
            std::vector<unsigned char> ping;
            int got = wsDecode(v.webIn, v.relay >= 0 ? v.up : v.in, ping, true);
            if (got) v.drop = got > 0 ? "left" : "bad data";
            if (!ping.empty() && v.wire.size() < 64 * 1024) wsEncode(v.wire, 10, ping.data(), ping.size(), nullptr);
            if (v.relay < 0) lobbyFrames(l, v);
        }
    }
    if (v.relay < 0 || v.drop) return;
    while (!v.up.empty()) {
        ssize_t n = send(v.relay, v.up.data(), v.up.size(), MSG_NOSIGNAL);
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && errno != ENOTCONN) v.drop = "that server closed";
        if (n <= 0) break;
        v.up.erase(v.up.begin(), v.up.begin() + n);
    }
    // Only as much as the player is keeping up with: the instance holds the rest
    for (int reads = 0; reads < 32 && !v.drop && v.wire.size() < 128 * 1024; reads++) {
        ssize_t n = recv(v.relay, buf, sizeof(buf), 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && errno != ENOTCONN))
            v.drop = "that server closed";
        if (n <= 0) break;
        wsEncode(v.wire, 2, buf, (size_t)n, nullptr);
    }
}

static void lobbyWebTransmit(Visitor &v) {
    if (v.upgraded && !v.out.empty() && v.wire.size() < 64 * 1024) {
        wsEncode(v.wire, 2, v.out.data(), v.out.size(), nullptr);
        v.out.clear();
    }
    while (!v.wire.empty()) {
        ssize_t n = send(v.fd, v.wire.data(), v.wire.size(), MSG_NOSIGNAL);
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) v.drop = "left";
        if (n <= 0) break;
        v.wire.erase(v.wire.begin(), v.wire.begin() + n);
    }
}

static int lobbyRun(Lobby &l, int listener) {
    double nextPing = 0;
    while (!stopping) {
        std::vector<pollfd> fds;
        pollfd first = {listener, POLLIN, 0};
        fds.push_back(first);
        for (size_t i = 0; i < l.visitors.size(); i++) {
            bool more = !l.visitors[i]->out.empty() || !l.visitors[i]->wire.empty() || l.visitors[i]->picture >= 0;
            pollfd p = {l.visitors[i]->fd, (short)(POLLIN | (more ? POLLOUT : 0)), 0};
            fds.push_back(p);
        }
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) {
            pollfd p = {i->fd, POLLIN, 0};
            fds.push_back(p);
        }
        for (std::list<ApiCall>::iterator c = apiCalls.begin(); c != apiCalls.end(); ++c)
            if (c->pid) { pollfd p = {c->out, POLLIN, 0}; fds.push_back(p); }
        if (l.web >= 0) { pollfd p = {l.web, POLLIN, 0}; fds.push_back(p); }
        for (size_t i = 0; i < l.visitors.size(); i++) {
            Visitor &v = *l.visitors[i];
            if (v.relay < 0) continue;
            pollfd p = {v.relay, (short)((v.wire.size() < 128 * 1024 ? POLLIN : 0) | (v.up.empty() ? 0 : POLLOUT)), 0};
            fds.push_back(p);
        }
        if (poll(fds.data(), fds.size(), apiCalls.empty() ? 200 : 20) < 0 && errno != EINTR) break;
        double t = now();
        for (size_t i = 0; i < l.visitors.size(); i++) {
            Visitor &v = *l.visitors[i];
            if (v.web) { lobbyWebReceive(l, v, t); continue; }
            if (fds[i + 1].revents & (POLLIN | POLLOUT | POLLERR | POLLHUP)) {
                int ready = tlsHandshake(v.tls);
                if (ready < 0) v.drop = "no secure connection";
                if (ready <= 0) continue;
                unsigned char buf[2048];
                for (int reads = 0; reads < 64 && !v.drop; reads++) {
                    int n = tlsRead(v.tls, buf, sizeof(buf));
                    if (n < 0) v.drop = "left";
                    if (n <= 0) break;
                    v.in.insert(v.in.end(), buf, buf + n);
                    v.heard = t;
                    lobbyFrames(l, v);
                }
            }
        }
        if (fds[0].revents & POLLIN) {
            sockaddr_in from;
            socklen_t len = sizeof(from);
            int fd = accept(listener, (sockaddr *)&from, &len);
            int same = 0;
            for (size_t i = 0; i < l.visitors.size(); i++)
                if (l.visitors[i]->address.s_addr == from.sin_addr.s_addr) same++;
            if (fd >= 0 && (l.visitors.size() >= MAX_CONNECTIONS || same >= MAX_PER_ADDRESS)) close(fd);
            else if (fd >= 0) {
                setNonBlocking(fd);
                Visitor *v = new Visitor;
                v->fd = fd;
                v->tls = tlsOpen(fd, true);
                v->serial = ++l.serial;
                if (!v->tls) { close(fd); delete v; continue; }
                v->address = from.sin_addr;
                v->connected = v->heard = t;
                l.visitors.push_back(v);
            }
        }
        if (l.web >= 0) {
            sockaddr_in from;
            socklen_t len = sizeof(from);
            int fd = accept(l.web, (sockaddr *)&from, &len);
            // (all may come from the tunnel's address: who they are is known at the upgrade)
            if (fd >= 0 && l.visitors.size() >= MAX_CONNECTIONS) close(fd);
            else if (fd >= 0) {
                setNonBlocking(fd);
                fcntl(fd, F_SETFD, FD_CLOEXEC);
                Visitor *v = new Visitor;
                v->fd = fd;
                v->web = true;
                v->serial = ++l.serial;
                v->address = from.sin_addr;
                v->connected = v->heard = t;
                l.visitors.push_back(v);
            }
        }
        lobbyReports(l);
        apiStep(l);
        lobbyMatch(l);
        bool ping = t >= nextPing;
        if (ping) nextPing = t + 2;
        for (size_t i = 0; i < l.visitors.size();) {
            Visitor &v = *l.visitors[i];
            if (!v.drop) {
                if (v.relay >= 0) { if (t - v.heard > LOBBY_QUIET_LIMIT) v.drop = "done"; }
                else if (!v.hello && t - v.connected > HELLO_TIMEOUT) v.drop = "no hello";
                else if (t - v.heard > LOBBY_QUIET_LIMIT || (v.sent && v.out.empty() && v.wire.empty() && t > v.nextList)) v.drop = "done";
                else if (v.hello && !v.sent) {
                    if (ping) { NetWriter w; w.u32(0); netFrame(v.out, NET_PING, w); }
                    if (t >= v.nextList) { lobbyList(l, v); lobbyDetails(l, v); v.nextList = t + 3; }
                    lobbyPicture(l, v);
                }
                if (v.out.size() > 256 * 1024) v.drop = "not receiving";
                if (v.publish.state && t - v.publish.started > LOBBY_UPLOAD_LIMIT) publishAnswer(v, NET_PUBLISH_REFUSED, "That took too long");
            }
            if (v.web && !v.drop) lobbyWebTransmit(v);
            while (v.tls && v.tls->connected && !v.out.empty()) {
                int n = tlsWrite(v.tls, v.out.data(), v.out.size());
                if (n < 0) v.drop = "left";
                if (n <= 0) break;
                v.out.erase(v.out.begin(), v.out.begin() + n);
            }
            if (v.drop) {
                tlsClose(v.tls);
                close(v.fd);
                if (v.relay >= 0) close(v.relay);
                delete l.visitors[i];
                l.visitors.erase(l.visitors.begin() + i);
            } else {
                i++;
            }
        }
    }
    logLine("Stopping");
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) kill(i->pid, SIGTERM);
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) waitpid(i->pid, nullptr, 0);
    for (size_t i = 0; i < l.visitors.size(); i++) { tlsClose(l.visitors[i]->tls); close(l.visitors[i]->fd); delete l.visitors[i]; }
    for (std::list<ApiCall>::iterator c = apiCalls.begin(); c != apiCalls.end(); ++c)
        if (c->pid) { kill(c->pid, SIGKILL); waitpid(c->pid, nullptr, 0); }
    return 0;
}

static bool lobbyReadFile(const std::string &path, std::vector<unsigned char> &out, size_t limit) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    unsigned char buf[4096];
    size_t n;
    out.clear();
    while (out.size() <= limit && (n = fread(buf, 1, sizeof(buf), f)) > 0) out.insert(out.end(), buf, buf + n);
    fclose(f);
    return true;
}

// Name.png (or .jpg) and Name.txt beside Name.rbxl: its picture and description.
static void lobbyExtras(LobbyPlace &p) {
    std::string base = p.path.substr(0, p.path.rfind('.'));
    static const char *types[3] = {".png", ".jpg", ".jpeg"};
    for (int i = 0; i < 3 && p.picture.empty(); i++) {
        std::vector<unsigned char> data;
        if (!lobbyReadFile(base + types[i], data, NET_MAX_PICTURE) || data.empty()) continue;
        if (data.size() > NET_MAX_PICTURE) {
            fprintf(stderr, "%s%s is over 1 MB: not used\n", base.c_str(), types[i]);
            continue;
        }
        p.picture.swap(data);
        p.pictureHash = netHash(p.picture.data(), p.picture.size());
    }
    std::vector<unsigned char> text;
    if (lobbyReadFile(base + ".txt", text, NET_MAX_DESCRIPTION * 2)) {
        for (size_t i = 0; i < text.size() && p.description.size() < NET_MAX_DESCRIPTION; i++)
            if (text[i] == '\n' || (text[i] >= 32 && text[i] < 127)) p.description += (char)text[i];
        while (!p.description.empty() && (p.description[p.description.size() - 1] == '\n')) p.description.erase(p.description.size() - 1);
    }
    std::vector<unsigned char> owner;      // Name.owner: whose place it is, for profiles
    if (lobbyReadFile(base + ".owner", owner, 64))
        for (size_t i = 0; i < owner.size() && p.owner.size() < NET_NAME_MAX; i++)
            if (isalnum(owner[i]) || owner[i] == '_') p.owner += (char)owner[i];
    struct stat st;
    if (!stat(p.path.c_str(), &st)) p.modified = (uint32_t)st.st_mtime;
}

// The XML place files in a folder (or the one file).
static void lobbyAddPlaces(Lobby &l, const char *path) {
    std::vector<std::string> files;
    if (DIR *dir = opendir(path)) {
        while (struct dirent *e = readdir(dir)) {
            const char *dot = strrchr(e->d_name, '.');
            if (dot && (!strcasecmp(dot, ".rbxl") || !strcasecmp(dot, ".rbxlx")))
                files.push_back(std::string(path) + "/" + e->d_name);
        }
        closedir(dir);
        std::sort(files.begin(), files.end());
    } else {
        files.push_back(path);
    }
    for (size_t i = 0; i < files.size() && l.places.size() < NET_MAX_PLACES; i++) {
        FILE *f = fopen(files[i].c_str(), "rb");
        char head[8] = {0};
        bool xml = f && fread(head, 1, 8, f) == 8 && !memcmp(head, "<roblox", 7) && head[7] != '!';
        if (f) fclose(f);
        if (!xml) { fprintf(stderr, "Skipping %s: not an XML place file\n", files[i].c_str()); continue; }
        LobbyPlace p;
        p.path = files[i];
        std::string name = files[i].substr(files[i].find_last_of('/') + 1);
        p.name = netCleanText(name.substr(0, name.rfind('.')), 64);
        if (p.name.empty()) p.name = "Place";
        lobbyExtras(p);
        l.places.push_back(p);
    }
}

#endif // _LOBBY_H_
