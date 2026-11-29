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
*/

#ifndef _LOBBY_H_
#define _LOBBY_H_

#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <list>

#define LOBBY_REPORT_FD     3
#define LOBBY_RESERVE       30.0    // seconds a sent player's place is held until they arrive
#define LOBBY_EMPTY_CLOSE   60.0    // an empty instance closes after this long
#define LOBBY_START_LIMIT   120.0   // an instance that isn't ready by now has failed
#define LOBBY_QUIET_LIMIT   30.0    // a visitor that stops answering pings has gone
#define LOBBY_RETRY         10.0    // after a failed start

struct LobbyPlace {
    std::string path, name, description;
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
    std::vector<double> reserved;   // expiry times
    double started, emptySince;
};

struct Visitor {
    int fd;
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
};

struct Lobby {
    std::vector<LobbyPlace> places;
    std::list<Instance> instances;
    std::vector<Visitor*> visitors;
    int port = NET_PORT, maxPlayers = 12, maxInstances = 8, syncRate = 5, simRate = 30;
    double emptyClose = LOBBY_EMPTY_CLOSE;
    std::string name = "LegacyBLOX server";
    const char *bind = nullptr, *self = nullptr;
};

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
    char portText[16], maxText[16], syncText[16], simText[16];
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
    if (l.bind) { args.push_back("--bind"); args.push_back(l.bind); }
    args.push_back(l.places[place].path.c_str());
    args.push_back(nullptr);
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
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
        if (i->place != place || i->closing || lobbyLoad(*i) >= l.maxPlayers) continue;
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
        if (i->closing || !i->ready || lobbyLoad(*i) > 0 || t - i->emptySince < l.emptyClose) continue;
        bool othersBusy = false, otherRoom = false;
        for (std::list<Instance>::iterator o = l.instances.begin(); o != l.instances.end(); ++o) {
            if (o == i || o->place != i->place || o->closing) continue;
            if (lobbyLoad(*o) > 0) othersBusy = true;
            if (lobbyLoad(*o) < l.maxPlayers) otherRoom = true;
        }
        if (othersBusy && !otherRoom) continue;
        kill(i->pid, SIGTERM);
        i->closing = true;
    }
}

static void lobbyList(Lobby &l, Visitor &v) {
    NetWriter w;
    w.str(l.name);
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
        if (i->place == v.viewing && !i->closing) list.push_back(std::make_pair(i->number, &*i));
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
}

static Instance *lobbyByPort(Lobby &l, int port) {
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        if (i->port == port && !i->closing) return &*i;
    return nullptr;
}

static const char *lobbyWhyNot(Lobby &l, int place) {
    return now() - l.places[place].failedAt < LOBBY_RETRY ? "That place failed to start" : "No more servers can be started";
}

// Send waiting players on, starting instances as needed.
static void lobbyMatch(Lobby &l) {
    for (size_t k = 0; k < l.visitors.size(); k++) {
        Visitor &v = *l.visitors[k];
        if (v.drop || v.picked < 0 || v.sent) continue;
        Instance *i;
        if (v.wanted == NET_NEW_INSTANCE) {             // another one, just for them to begin with
            v.wanted = lobbyStart(l, v.picked);
            if (!v.wanted) lobbySorry(v, lobbyWhyNot(l, v.picked));
            continue;
        }
        if (v.wanted) {
            i = lobbyByPort(l, v.wanted);
            if (!i || i->place != v.picked) { lobbySorry(v, "That server has closed"); continue; }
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
        NetWriter w;
        w.u16(i->port);
        netFrame(v.out, NET_REDIRECT, w);
        v.sent = true;
        // That was the last room: have the next one ready
        if (!lobbyRoom(l, v.picked)) lobbyStart(l, v.picked);
    }
    // The same when it filled with players who came straight to its port
    for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i)
        if (!i->closing && i->players >= l.maxPlayers && !lobbyRoom(l, i->place)) { lobbyStart(l, i->place); break; }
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
            else v.hello = true;
        } else if (type == NET_PICK) {
            unsigned place = r.u8();
            int wanted = r.u16();
            if (!r.ok || place >= l.places.size() || v.picked >= 0) v.drop = "bad choice";
            else { v.picked = (int)place; v.wanted = wanted; }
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

static int lobbyRun(Lobby &l, int listener) {
    double nextPing = 0;
    while (!stopping) {
        std::vector<pollfd> fds;
        pollfd first = {listener, POLLIN, 0};
        fds.push_back(first);
        for (size_t i = 0; i < l.visitors.size(); i++) {
            bool more = !l.visitors[i]->out.empty() || l.visitors[i]->picture >= 0;
            pollfd p = {l.visitors[i]->fd, (short)(POLLIN | (more ? POLLOUT : 0)), 0};
            fds.push_back(p);
        }
        for (std::list<Instance>::iterator i = l.instances.begin(); i != l.instances.end(); ++i) {
            pollfd p = {i->fd, POLLIN, 0};
            fds.push_back(p);
        }
        if (poll(fds.data(), fds.size(), 200) < 0 && errno != EINTR) break;
        double t = now();
        for (size_t i = 0; i < l.visitors.size(); i++) {
            Visitor &v = *l.visitors[i];
            if (fds[i + 1].revents & (POLLIN | POLLERR | POLLHUP)) {
                unsigned char buf[1024];
                ssize_t n = recv(v.fd, buf, sizeof(buf), 0);
                if (n > 0) { v.in.insert(v.in.end(), buf, buf + n); v.heard = t; }
                else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) v.drop = "left";
                if (!v.drop) lobbyFrames(l, v);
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
                v->address = from.sin_addr;
                v->connected = v->heard = t;
                l.visitors.push_back(v);
            }
        }
        lobbyReports(l);
        lobbyMatch(l);
        bool ping = t >= nextPing;
        if (ping) nextPing = t + 2;
        for (size_t i = 0; i < l.visitors.size();) {
            Visitor &v = *l.visitors[i];
            if (!v.drop) {
                if (!v.hello && t - v.connected > HELLO_TIMEOUT) v.drop = "no hello";
                else if (t - v.heard > LOBBY_QUIET_LIMIT || (v.sent && v.out.empty() && t > v.nextList)) v.drop = "done";
                else if (v.hello && !v.sent) {
                    if (ping) { NetWriter w; w.u32(0); netFrame(v.out, NET_PING, w); }
                    if (t >= v.nextList) { lobbyList(l, v); lobbyDetails(l, v); v.nextList = t + 3; }
                    lobbyPicture(l, v);
                }
                if (v.out.size() > 256 * 1024) v.drop = "not receiving";
            }
            if (!v.out.empty()) {
                ssize_t n = ::send(v.fd, v.out.data(), v.out.size(), MSG_NOSIGNAL);
                if (n > 0) v.out.erase(v.out.begin(), v.out.begin() + n);
                else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) v.drop = "left";
            }
            if (v.drop) {
                close(v.fd);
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
    for (size_t i = 0; i < l.visitors.size(); i++) { close(l.visitors[i]->fd); delete l.visitors[i]; }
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
