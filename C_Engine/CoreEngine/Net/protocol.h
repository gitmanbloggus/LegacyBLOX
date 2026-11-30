/*
    LegacyBLOX network protocol, shared by the game and the server.

    TCP carries what must arrive: joining, the place file, who is in the game.
    UDP, on the same port, carries character positions: only the newest matters.

    TCP frames: u16 length of the payload, u8 type, payload. All numbers are
    little-endian; strings are a u8 length and that many bytes.

    client                              server
      HELLO name, colours, face   -->
                                  <--   WELCOME id, token, place name/size/hash
      WANT_PLACE (if not cached)  -->
                                  <--   PLACE chunks
      READY (place loaded)        -->
                                  <--   JOIN for everyone there (and to them)
      UDP STATE                   -->
                                  <--   UDP SNAPSHOT of everyone
                                  <--   PING          (answered with PONG)
                                  <--   WORLD         what differs from the place file, then changes
                                  <--   UDP BODIES    where the moving parts are
                                  <--   SELF, TELEPORT
                                  <--   GUI           your screen GUI, when it changes
      TOOL, RESET, CHAT, CLICK    -->
                                  <--   CHATTED       to everyone, the speaker too

    The server's port is a lobby, reached over TLS (tls.h): it answers HELLO
    with PLACES (again every few seconds). VIEW and WANT_PICTURE ask about a
    place; API asks about accounts and friends; PICK is answered with REDIRECT
    to the port of an instance running the place, with a ticket (ticket.h), or
    with SORRY. The game then joins the instance as above, without TLS, giving
    the ticket at the end of its HELLO (starting one first if need be).

    Over the web (wss://, web.h) the same frames travel in WebSocket messages on
    the lobby's web port, which a proxy such as a Cloudflare tunnel reaches:
    path "/" is the lobby, "/instance/PORT" is passed on to that instance. UP
    and DOWN frames carry what would have gone by UDP.

    A player's device may be asked to do the physics (Server/source.h): it says
    how fast it is (SPEED), the server answers SOURCE, tells it what was done to
    assemblies (PUSH), and it sends where they are by UDP (SOURCED).

    Publishing a place (the editor): PUBLISH says what is coming and who from;
    the lobby asks the accounts whether they may, and answers PUBLISHED "send";
    the place file and then its picture follow in PUBLISH_DATA frames, and a
    last PUBLISHED says whether it is up.
*/

#ifndef _NET_PROTOCOL_H_
#define _NET_PROTOCOL_H_

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

#define NET_MAGIC        0x584C424Cu    // "LBLX"
#define NET_VERSION      7
#define NET_PORT         53640          // the classic Roblox port
#define NET_MAX_PLAYERS  32
#define NET_NAME_MAX     20
#define NET_CHAT_MAX     120
#define NET_TOKEN_MAX    64
#define NET_API_MAX      4096           // one request to the accounts
#define NET_API_REPLY_MAX (64u * 1024)
#define NET_FACE_MAX     48
#define NET_COLORS       6
#define NET_MAX_PLACE    (32u * 1024 * 1024)
#define NET_CHUNK        8192           // place file bytes per frame
#define NET_MAX_FRAME    16384
#define NET_MAX_PLACES   64             // listed by a lobby
#define NET_MAX_PICTURE  (1024u * 1024)
#define NET_MAX_DESCRIPTION 2000
#define NET_MAX_LISTED_INSTANCES 64
#define NET_ANY_INSTANCE 0              // PICK: the fullest with room
#define NET_NEW_INSTANCE 0xFFFF         // PICK: start another
#define NET_SEND_RATE    15             // character updates and snapshots per second
#define NET_SOURCE_RATE  12             // times a second the physics source reports
#define NET_SOURCE_PACKET 32            // assemblies in one packet
#define NET_PLACE_NAME_MAX 48           // of a published place

// A whole state, or a velocity to add
enum NetPush { PUSH_SET, PUSH_ADD };

enum NetPublish { NET_PUBLISH_SEND, NET_PUBLISH_DONE, NET_PUBLISH_REFUSED };

enum NetMessage {
    // client to server
    NET_HELLO = 1, NET_WANT_PLACE, NET_READY, NET_PONG,
    NET_TOOL,       // u8 tool, ray origin and direction (6 f32)
    NET_RESET,      // reset my character
    NET_CHAT,       // something I say (a string)
    NET_PICK,       // u8 place, u16 instance, sign-in token (empty: a guest): join it (lobby)
    NET_VIEW,       // u8 place (255: none): send its DETAILS, and again as they change (lobby)
    NET_WANT_PICTURE, // u8 place (lobby)
    NET_API,        // u16 request, then its tab-separated line (accounts, lobby)
    NET_CLICK,      // u16 which GUI list, u8 element: I tapped that button
    NET_UP,         // what a direct connection sends by UDP (a web connection has none)
    NET_PUBLISH,    // sign-in token, place name, u16-length description, u32 place size, u32 picture size (lobby)
    NET_PUBLISH_DATA, // the next bytes of the place, then of the picture (PNG) (lobby)
    NET_SPEED,      // u32 how fast this device does physics: it could do the server's
    // server to client
    NET_WELCOME = 32, NET_REJECT, NET_PLACE, NET_JOIN, NET_LEAVE, NET_PING,
    NET_WORLD,      // changes to the world (replicate.h)
    NET_SELF,       // my health, max health, walk speed (f32), u8 flags
    NET_TELEPORT,   // a script moved me: feet position (3 f32)
    NET_CHATTED,    // u8 player, what they said
    NET_SOUND,      // u32 key, u8 flags, u8 volume (percent), the sound's address
    NET_EXPLOSION,  // position (3 f32), radius (f32)
    NET_PLACES,     // server name, u8 accounts offered, u8 count, then per place: name, u32 file
                    // time, u16 players, u8 servers, u8 max players, u64 picture hash (0: none) (lobby)
    NET_REDIRECT,   // u16 port, ticket (u16 length): join the server there (lobby)
    NET_DETAILS,    // u8 place, u16-length description, u8 count, then per instance:
                    // u16 id, u16 number, u8 players, u8 flags (lobby)
    NET_PICTURE,    // u8 place, u32 size, u32 offset, bytes (lobby)
    NET_SORRY,      // why a PICK failed; the lobby connection stays (lobby)
    NET_API_REPLY,  // u16 request, u8 more to come, text (accounts, lobby)
    NET_GUI,        // u16 which list, then your GUI (guiwire.h)
    NET_DOWN,       // what a direct connection receives by UDP
    NET_PUBLISHED,  // u8 NetPublish, then why or what (lobby)
    NET_SOURCE,     // u8: you do the physics now (1), or no longer (0)
    NET_PUSH,       // u32 number, u8 count, then per assembly: u8 NetPush, body (replicate.h)
    // UDP
    NET_STATE = 64, NET_SNAPSHOT, NET_BODIES,
    NET_SOURCED,    // from the source: u64 token, u32 sequence, u32 last push taken, u8 percent of
                    // real time simulated, u8 count, bodies
};

struct NetWriter {
    std::vector<unsigned char> data;
    void u8(unsigned v) { data.push_back((unsigned char)v); }
    void u16(unsigned v) { u8(v & 255); u8((v >> 8) & 255); }
    void u32(uint32_t v) { u16(v & 65535); u16(v >> 16); }
    void u64(uint64_t v) { u32((uint32_t)v); u32((uint32_t)(v >> 32)); }
    void f32(float v) { uint32_t u; memcpy(&u, &v, 4); u32(u); }
    void bytes(const void *p, size_t n) { const unsigned char *c = (const unsigned char *)p; data.insert(data.end(), c, c + n); }
    void str(const std::string &s) { size_t n = s.size() > 255 ? 255 : s.size(); u8((unsigned)n); bytes(s.data(), n); }
};

// Reading past the end gives zeros and clears ok: check it once at the end.
struct NetReader {
    const unsigned char *p, *end;
    bool ok = true;
    NetReader(const void *d, size_t n) : p((const unsigned char *)d), end((const unsigned char *)d + n) {}
    unsigned u8() { if (p >= end) { ok = false; return 0; } return *p++; }
    unsigned u16() { unsigned a = u8(); return a | (u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | ((uint32_t)u16() << 16); }
    uint64_t u64() { uint64_t a = u32(); return a | ((uint64_t)u32() << 32); }
    float f32() { uint32_t u = u32(); float v; memcpy(&v, &u, 4); return v; }
    std::string str() {
        size_t n = u8();
        if ((size_t)(end - p) < n) { ok = false; p = end; return std::string(); }
        std::string s((const char *)p, n);
        p += n;
        return s;
    }
    size_t left() const { return (size_t)(end - p); }
};

// Append one TCP frame to a send buffer.
static void netFrame(std::vector<unsigned char> &out, int type, const NetWriter &w) {
    out.push_back((unsigned char)(w.data.size() & 255));
    out.push_back((unsigned char)(w.data.size() >> 8));
    out.push_back((unsigned char)type);
    out.insert(out.end(), w.data.begin(), w.data.end());
}

// Take the next whole frame from a receive buffer, starting at *pos.
// Returns 1 with a frame, 0 if more bytes are needed, -1 if the data is bad.
static int netNextFrame(const std::vector<unsigned char> &in, size_t *pos, int *type,
                        const unsigned char **payload, size_t *len) {
    if (in.size() - *pos < 3) return 0;
    size_t n = in[*pos] | (in[*pos + 1] << 8);
    if (n > NET_MAX_FRAME) return -1;
    if (in.size() - *pos < 3 + n) return 0;
    *type = in[*pos + 2];
    *payload = in.data() + *pos + 3;
    *len = n;
    *pos += 3 + n;
    return 1;
}

// ---- values from the other side are never trusted ------------------------------

// Player names: letters, digits and _.
static std::string netCleanName(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size() && r.size() < NET_NAME_MAX; i++) {
        char c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') r += c;
    }
    return r.empty() ? "Player" : r;
}

// A face is "classic", "none" or a plain file name: it becomes part of a path.
static std::string netCleanFace(const std::string &s) {
    if (s.empty() || s.size() > NET_FACE_MAX || s[0] == '.') return "classic";
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '.' || c == ' ')) return "classic";
    }
    return s;
}

// Chat: printable characters, at most NET_CHAT_MAX of them.
static std::string netCleanChat(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size() && r.size() < NET_CHAT_MAX; i++)
        if (s[i] >= 32 && s[i] < 127) r += s[i];
    return r;
}

// A published place's name: it becomes a file name.
static std::string netCleanPlaceName(const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size() && r.size() < NET_PLACE_NAME_MAX; i++) {
        char c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '(' || c == ')' || (c == ' ' && !r.empty() && r[r.size() - 1] != ' ')) r += c;
    }
    while (!r.empty() && r[r.size() - 1] == ' ') r.erase(r.size() - 1);
    return r;
}

// Text shown on screen (place names, reasons): printable characters only.
static std::string netCleanText(const std::string &s, size_t max) {
    std::string r;
    for (size_t i = 0; i < s.size() && r.size() < max; i++)
        if (s[i] >= 32 && s[i] < 127 && s[i] != '/' && s[i] != '\\') r += s[i];
    return r;
}

// FNV-1a, to tell whether a cached place file is the server's (not a security check).
static uint64_t netHash(const unsigned char *p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

// ---- a character, as sent over UDP ---------------------------------------------

#define NET_FLAG_FORCEFIELD 1
#define NET_FLAG_DEAD       2

#define NET_SELF_HOLDING    1       // the move tool is holding a part
#define NET_SOUND_PLAY      1       // else stop
#define NET_SOUND_LOOP      2
#define NET_INSTANCE_STARTING 1

struct NetCharState {
    float x = 0, y = 0, z = 0;      // feet
    float yaw = 0;                  // degrees
    float walkPhase = 0, walkAmount = 0, airAmount = 0;
    unsigned flags = 0;
};

static void netWriteState(NetWriter &w, const NetCharState &s) {
    w.f32(s.x); w.f32(s.y); w.f32(s.z); w.f32(s.yaw);
    w.f32(s.walkPhase); w.f32(s.walkAmount); w.f32(s.airAmount);
    w.u8(s.flags);
}

// False if the data is short or holds impossible numbers.
static bool netReadState(NetReader &r, NetCharState &s) {
    s.x = r.f32(); s.y = r.f32(); s.z = r.f32(); s.yaw = r.f32();
    s.walkPhase = r.f32(); s.walkAmount = r.f32(); s.airAmount = r.f32();
    s.flags = r.u8();
    const float v[7] = {s.x, s.y, s.z, s.yaw, s.walkPhase, s.walkAmount, s.airAmount};
    for (int i = 0; i < 7; i++) {
        uint32_t bits;
        memcpy(&bits, &v[i], 4);
        if ((bits & 0x7f800000u) == 0x7f800000u) return false;     // inf or NaN (works with -ffast-math)
        if (v[i] > 1e6f || v[i] < -1e6f) return false;
    }
    return r.ok;
}

#endif // _NET_PROTOCOL_H_
