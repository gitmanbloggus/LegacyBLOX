/*
    Web requests for place scripts: httpStart(url [, data]) and httpPoll(id).

    Kept narrow, because places come from other people and a server runs their
    scripts: http and https only, on ports 80 and 443, never to this machine or
    the networks around it (checked on the address actually connected to), no
    redirects, small answers, a time limit, and a few at a time.

    A name is looked up on a thread of its own; everything else moves along each
    time a script asks how it is getting on. Included after tls.h.
*/

#ifndef _NET_HTTP_H_
#define _NET_HTTP_H_

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <vector>

#include "tls.h"

#define HTTP_AT_ONCE        4
#define HTTP_A_MINUTE       60
#define HTTP_TIME_LIMIT     10.0
#define HTTP_ANSWER_MOST    (64 * 1024)
#define HTTP_SEND_MOST      (8 * 1024)

struct HttpJob {
    int id = 0;
    std::string host, path, post;
    int port = 80;
    bool secure = false, posting = false;
    // Filled by the looking-up thread, which then raises `looked`
    sockaddr_in address;
    bool found = false;
    volatile int looked = 0;
    int fd = -1;
    TlsLink *tls = nullptr;
    bool connected = false, done = false, ok = false;
    std::string out, in, body;
    size_t sent = 0;
    double started = 0;
};

static std::vector<HttpJob*> httpJobs;

// Not this machine, not a private or special network
static bool httpPublic(uint32_t a) {        // host byte order
    if ((a >> 24) == 0 || (a >> 24) == 10 || (a >> 24) == 127 || a >= 0xE0000000u) return false;
    if ((a >> 22) == (0x64400000u >> 22)) return false;                             // 100.64/10
    if ((a >> 16) == 0xA9FE || (a >> 16) == 0xC0A8) return false;                  // 169.254, 192.168
    if ((a >> 20) == 0xAC1) return false;                                           // 172.16/12
    if ((a >> 8) == 0xC00000 || (a >> 17) == (0xC6120000u >> 17)) return false;    // 192.0.0, 198.18/15
    return true;
}

static void *httpLookUp(void *what) {
    HttpJob *j = (HttpJob *)what;
    addrinfo hints, *list = nullptr;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (!getaddrinfo(j->host.c_str(), nullptr, &hints, &list) && list) {
        j->address = *(sockaddr_in *)list->ai_addr;
        j->found = true;
    }
    if (list) freeaddrinfo(list);
    __sync_add_and_fetch(&j->looked, 1);
    return nullptr;
}

static bool httpParse(const std::string &url, HttpJob &j) {
    size_t at;
    if (!url.compare(0, 7, "http://")) at = 7;
    else if (!url.compare(0, 8, "https://")) { at = 8; j.secure = true; j.port = 443; }
    else return false;
    size_t slash = url.find_first_of("/?", at);
    std::string host = url.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
    size_t colon = host.find(':');
    if (colon != std::string::npos) {
        j.port = atoi(host.c_str() + colon + 1);
        host.erase(colon);
        if (j.port != 80 && j.port != 443) return false;
    }
    if (host.empty() || host.size() > 200) return false;
    for (size_t i = 0; i < host.size(); i++)
        if (!isalnum((unsigned char)host[i]) && host[i] != '.' && host[i] != '-') return false;
    j.host = host;
    j.path = slash == std::string::npos || url[slash] != '/' ? "/" : "";
    for (size_t i = slash == std::string::npos ? url.size() : slash; i < url.size() && j.path.size() < 2000; i++) {
        unsigned char c = url[i];
        if (c > 32 && c < 127) j.path += (char)c;
        else {
            char e[8];
            snprintf(e, sizeof(e), "%%%02X", c);
            j.path += e;
        }
    }
    return true;
}

// Returns a number to ask after, or 0 (with why).
static int httpStart(const std::string &url, const std::string *post, const char **why) {
    static int next = 1;
    static std::vector<double> times;
    double t = platformTime();
    while (!times.empty() && times.front() < t - 60) times.erase(times.begin());
    // Ones nobody came back for
    for (size_t i = 0; i < httpJobs.size();) {
        HttpJob *j = httpJobs[i];
        if (t - j->started < HTTP_TIME_LIMIT * 3 || !__sync_add_and_fetch(&j->looked, 0)) { i++; continue; }
        tlsClose(j->tls);
        if (j->fd >= 0) close(j->fd);
        delete j;
        httpJobs.erase(httpJobs.begin() + i);
    }
    if (httpJobs.size() >= HTTP_AT_ONCE || times.size() >= HTTP_A_MINUTE) { *why = "too many web requests"; return 0; }
    if (post && post->size() > HTTP_SEND_MOST) { *why = "too much to send"; return 0; }
    HttpJob *j = new HttpJob;
    if (!httpParse(url, *j)) { delete j; *why = "not a web address this can use"; return 0; }
    if (post) { j->posting = true; j->post = *post; }
    j->id = next++;
    j->started = t;
    pthread_t thread;
    pthread_attr_t detached;
    pthread_attr_init(&detached);
    pthread_attr_setdetachstate(&detached, PTHREAD_CREATE_DETACHED);
    bool ok = !pthread_create(&thread, &detached, httpLookUp, j);
    pthread_attr_destroy(&detached);
    if (!ok) { delete j; *why = "can't start"; return 0; }
    times.push_back(t);
    httpJobs.push_back(j);
    return j->id;
}

static void httpFinish(HttpJob &j) {
    j.done = true;
    size_t head = j.in.find("\r\n\r\n");
    if (head == std::string::npos || j.in.compare(0, 7, "HTTP/1.")) return;
    int status = atoi(j.in.c_str() + 9);
    j.ok = status >= 200 && status < 300;
    j.body = j.in.substr(head + 4);
}

static void httpStep(HttpJob &j) {
    if (platformTime() - j.started > HTTP_TIME_LIMIT) { j.done = true; return; }
    if (!__sync_add_and_fetch(&j.looked, 0)) return;
    if (j.fd < 0) {
        if (!j.found || !httpPublic(ntohl(j.address.sin_addr.s_addr))) { j.done = true; return; }
        j.address.sin_port = htons(j.port);
        j.fd = socket(AF_INET, SOCK_STREAM, 0);
        if (j.fd < 0) { j.done = true; return; }
        fcntl(j.fd, F_SETFL, fcntl(j.fd, F_GETFL, 0) | O_NONBLOCK);
        fcntl(j.fd, F_SETFD, FD_CLOEXEC);
        if (connect(j.fd, (sockaddr *)&j.address, sizeof(j.address)) && errno != EINPROGRESS) { j.done = true; return; }
        // (HTTP/1.0: the answer comes whole and the connection then closes)
        j.out = std::string(j.posting ? "POST " : "GET ") + j.path + " HTTP/1.0\r\nHost: " + j.host +
                "\r\nUser-Agent: LegacyBLOX\r\nConnection: close\r\n";
        if (j.posting) {
            char length[32];
            snprintf(length, sizeof(length), "%u", (unsigned)j.post.size());
            bool json = !j.post.empty() && (j.post[0] == '{' || j.post[0] == '[');
            j.out += std::string("Content-Type: ") + (json ? "application/json" : "text/plain") +
                     "\r\nContent-Length: " + length + "\r\n";
        }
        j.out += "\r\n" + j.post;
    }
    if (!j.connected) {
        pollfd p = {j.fd, POLLOUT, 0};
        if (poll(&p, 1, 0) <= 0) return;
        int error = 0;
        socklen_t len = sizeof(error);
        if (getsockopt(j.fd, SOL_SOCKET, SO_ERROR, &error, &len) || error) { j.done = true; return; }
        j.connected = true;
        if (j.secure && !(j.tls = tlsOpenWeb(j.fd, j.host))) { j.done = true; return; }
    }
    if (j.tls) {
        int ready = tlsHandshake(j.tls);
        if (ready < 0) j.done = true;
        if (ready <= 0) return;
    }
    while (j.sent < j.out.size()) {
        const unsigned char *from = (const unsigned char *)j.out.data() + j.sent;
        int n = j.tls ? tlsWrite(j.tls, from, j.out.size() - j.sent)
                      : (int)send(j.fd, from, j.out.size() - j.sent, MSG_NOSIGNAL);
        if (!j.tls && n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) n = 0;
        if (n < 0) { j.done = true; return; }
        if (!n) return;
        j.sent += n;
    }
    for (int reads = 0; reads < 64; reads++) {
        unsigned char buf[4096];
        int n;
        if (j.tls) n = tlsRead(j.tls, buf, sizeof(buf));
        else {
            ssize_t got = recv(j.fd, buf, sizeof(buf), 0);
            n = got > 0 ? (int)got : got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
        }
        if (n < 0) { httpFinish(j); return; }
        if (!n) return;
        j.in.append((const char *)buf, n);
        if (j.in.size() > HTTP_ANSWER_MOST) { j.done = true; return; }
    }
}

// True once it is over (or unknown); then ok and body, and the number is spent.
static bool httpPoll(int id, bool &ok, std::string &body) {
    ok = false;
    body.clear();
    for (size_t i = 0; i < httpJobs.size(); i++) {
        HttpJob *j = httpJobs[i];
        if (j->id != id) continue;
        httpStep(*j);
        // (the job stays while the looking-up thread may still write to it)
        if (!j->done || !__sync_add_and_fetch(&j->looked, 0)) return false;
        ok = j->ok;
        body = j->body;
        tlsClose(j->tls);
        if (j->fd >= 0) close(j->fd);
        delete j;
        httpJobs.erase(httpJobs.begin() + i);
        return true;
    }
    return true;
}

#endif // _NET_HTTP_H_
