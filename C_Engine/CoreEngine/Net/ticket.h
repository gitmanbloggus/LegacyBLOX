/*
    Join tickets: the lobby, which knows who is signed in, tells the instance a
    player is sent to. The ticket is signed with a key only the two share, works
    once and expires after a minute.

        expiry|nonce|user id|name|colours|face|signature
    user id 0 is a guest, who brings their own colours and face.
*/

#ifndef _NET_TICKET_H_
#define _NET_TICKET_H_

#include <stdlib.h>
#include <time.h>
#include <string>
#include <vector>

#include "tls.h"

#define TICKET_LIFE 60

struct Ticket {
    int user = 0;
    std::string name, colors, face, nonce;
};

static std::string ticketMake(const std::string &key, const Ticket &t) {
    char head[96];
    snprintf(head, sizeof(head), "%ld|%s|%d|", (long)time(nullptr) + TICKET_LIFE, t.nonce.c_str(), t.user);
    std::string body = head + t.name + "|" + t.colors + "|" + t.face;
    return body + "|" + tlsHmac(key, body);
}

// False unless the signature is ours and it has not expired.
static bool ticketRead(const std::string &key, const std::string &text, Ticket &t) {
    size_t last = text.rfind('|');
    if (last == std::string::npos || key.empty()) return false;
    std::string body = text.substr(0, last), sign = text.substr(last + 1), want = tlsHmac(key, body);
    if (sign.size() != want.size()) return false;
    unsigned char differ = 0;
    for (size_t i = 0; i < want.size(); i++) differ |= sign[i] ^ want[i];     // same time whatever differs
    if (differ) return false;
    std::vector<std::string> f;
    size_t at = 0;
    for (size_t bar; (bar = body.find('|', at)) != std::string::npos; at = bar + 1) f.push_back(body.substr(at, bar - at));
    f.push_back(body.substr(at));
    if (f.size() != 6 || atol(f[0].c_str()) < (long)time(nullptr)) return false;
    t.nonce = f[1]; t.user = atoi(f[2].c_str()); t.name = f[3]; t.colors = f[4]; t.face = f[5];
    return true;
}

#endif // _NET_TICKET_H_
