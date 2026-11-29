/*
    WebSockets (RFC 6455), for reaching a server through a web proxy such as a
    Cloudflare tunnel: the same stream of frames as a direct connection, carried
    in binary messages. Shared by the game and the server.
*/

#ifndef _NET_WEB_H_
#define _NET_WEB_H_

#include <ctype.h>
#include <string>
#include <vector>

#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>

#define WS_MAX_MESSAGE (1u << 20)
#define WS_MAX_HEAD    8192

static std::string wsBase64(const unsigned char *p, size_t n) {
    unsigned char out[128];
    size_t length = 0;
    if (mbedtls_base64_encode(out, sizeof(out), &length, p, n)) return std::string();
    return std::string((const char *)out, length);
}

// What a server answers a Sec-WebSocket-Key with
static std::string wsAccept(const std::string &key) {
    std::string all = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    unsigned char hash[20] = {0};
    mbedtls_sha1((const unsigned char *)all.data(), all.size(), hash);
    return wsBase64(hash, sizeof(hash));
}

// A header's value in an HTTP request or answer ("" if it has none); names in
// any case.
static std::string wsHeader(const std::string &head, const char *name) {
    size_t at = head.find("\r\n"), len = strlen(name);
    while (at != std::string::npos && at + 2 < head.size()) {
        at += 2;
        size_t end = head.find("\r\n", at);
        if (end == std::string::npos) break;
        if (end - at > len && head[at + len] == ':' && !strncasecmp(head.c_str() + at, name, len)) {
            size_t a = at + len + 1, b = end;
            while (a < b && isspace((unsigned char)head[a])) a++;
            while (b > a && isspace((unsigned char)head[b - 1])) b--;
            return head.substr(a, b - a);
        }
        at = end;
    }
    return std::string();
}

// One message of `op` (2: binary, 8: close, 10: pong) onto the end of `out`.
// A client's messages are masked with four random bytes, a server's are not.
static void wsEncode(std::vector<unsigned char> &out, int op, const unsigned char *data, size_t n, const unsigned char *mask) {
    out.push_back((unsigned char)(0x80 | op));
    unsigned char masked = mask ? 0x80 : 0;
    if (n < 126) {
        out.push_back((unsigned char)(masked | n));
    } else if (n < 65536) {
        out.push_back(masked | 126);
        out.push_back((unsigned char)(n >> 8)); out.push_back((unsigned char)n);
    } else {
        out.push_back(masked | 127);
        for (int i = 7; i >= 0; i--) out.push_back((unsigned char)((unsigned long long)n >> (8 * i)));
    }
    size_t start = out.size();
    if (mask) { out.insert(out.end(), mask, mask + 4); start += 4; }
    out.insert(out.end(), data, data + n);
    for (size_t i = 0; mask && i < n; i++) out[start + i] ^= mask[i & 3];
}

// Take the complete messages from the front of `in`: their contents go onto
// `payload`, a ping's contents into `ping` (to be sent back as a pong). 0: carry
// on, 1: the other side closed, -1: not WebSocket data. `fromClient`: messages
// must be masked.
static int wsDecode(std::vector<unsigned char> &in, std::vector<unsigned char> &payload, std::vector<unsigned char> &ping,
                    bool fromClient) {
    size_t at = 0;
    int result = 0;
    while (result == 0 && in.size() - at >= 2) {
        const unsigned char *p = in.data() + at;
        size_t have = in.size() - at, head = 2;
        int op = p[0] & 15;
        bool final = (p[0] & 0x80) != 0, masked = (p[1] & 0x80) != 0;
        unsigned long long n = p[1] & 127;
        if ((p[0] & 0x70) || masked != fromClient) { result = -1; break; }
        if (n == 126) {
            if (have < 4) break;
            n = (unsigned)(p[2] << 8 | p[3]);
            head = 4;
        } else if (n == 127) {
            if (have < 10) break;
            n = 0;
            for (int i = 0; i < 8; i++) n = n << 8 | p[2 + i];
            head = 10;
        }
        if (n > WS_MAX_MESSAGE || (op >= 8 && (n > 125 || !final))) { result = -1; break; }
        size_t mask = head;
        if (masked) head += 4;
        if (have < head + n) break;
        if (op == 8) result = 1;
        else if (op == 0 || op == 1 || op == 2 || op == 9) {
            std::vector<unsigned char> &to = op == 9 ? ping : payload;
            size_t start = to.size();
            if (op == 9) { to.clear(); start = 0; }
            to.insert(to.end(), p + head, p + head + n);
            for (size_t i = 0; masked && i < n; i++) to[start + i] ^= p[mask + (i & 3)];
        } else if (op != 10) result = -1;
        at += head + (size_t)n;
    }
    in.erase(in.begin(), in.begin() + at);
    return result;
}

#endif // _NET_WEB_H_
