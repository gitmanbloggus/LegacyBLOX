/*
    World replication, shared by the server and the game.

    Both load the same place file and number its objects the same way (depth
    first, from 1). The server then sends what changes:

      CREATE id parent object    a new object, or one entering the world
      UPDATE id object           its properties changed
      MOVE   id parent           it has a new parent
      REMOVE id                  it left the world
      JOINTS id others           the parts a part is now joined to
      BODY   body                where a moving assembly is (reliably, on joining)

    Several operations share a NET_WORLD frame. Moving assemblies are then kept
    in step by NET_BODIES packets over UDP. A body is named by one of its parts
    and gives that part's position and rotation.

    Objects are the parts, decals, meshes, messages and humanoids a player can
    see; everything else is sent as a name and a class.
*/

#ifndef _NET_REPLICATE_H_
#define _NET_REPLICATE_H_

#include "protocol.h"

#define REP_MAX_JOINTS   3500       // ids per JOINTS operation (it must fit a frame)
#define REP_FRAME_FILL   12000      // start a new NET_WORLD frame past this size

enum RepOp { REP_CREATE = 1, REP_UPDATE, REP_MOVE, REP_REMOVE, REP_JOINTS, REP_BODY };
enum RepClass { REP_NODE = 1, REP_PART, REP_SPAWN, REP_DECAL, REP_MESH, REP_TEXT, REP_HUMANOID, REP_LIGHT };

// Write an object's properties. Returns where its CFrame is in the data (or -1):
// the server leaves that out when comparing moving parts.
static int repWriteObject(NetWriter &w, Node *n) {
    Part *p = dynamic_cast<Part*>(n);
    SpawnLocation *sp = p ? dynamic_cast<SpawnLocation*>(n) : nullptr;
    Decal *d = p ? nullptr : dynamic_cast<Decal*>(n);
    Mesh *m = p || d ? nullptr : dynamic_cast<Mesh*>(n);
    TextNode *t = p || d || m ? nullptr : dynamic_cast<TextNode*>(n);
    HumanoidNode *h = p || d || m || t ? nullptr : dynamic_cast<HumanoidNode*>(n);
    LightNode *lamp = p || d || m || t || h ? nullptr : dynamic_cast<LightNode*>(n);
    int cls = sp ? REP_SPAWN : p ? REP_PART : d ? REP_DECAL : m ? REP_MESH : t ? REP_TEXT : h ? REP_HUMANOID :
              lamp ? REP_LIGHT : REP_NODE;
    w.u8(cls);
    w.str(n->name);
    w.str(n->type);
    int cfAt = -1;
    if (p) {
        w.u16(p->color);
        w.f32(p->transparency);
        w.u8(p->shape);
        w.u8(p->partMode);
        w.f32(p->scale.x); w.f32(p->scale.y); w.f32(p->scale.z);
        for (int i = 0; i < 6; i++) w.u8(p->surface[i]);
        w.u8((p->anchored ? 1 : 0) | (p->canCollide ? 2 : 0) | (p->truss ? 4 : 0) | (p->locked ? 8 : 0));
        w.f32(p->velocity.x); w.f32(p->velocity.y); w.f32(p->velocity.z);
        cfAt = (int)w.data.size();
        const float *c = &p->cf.X;
        for (int i = 0; i < 12; i++) w.f32(c[i]);
        if (sp) { w.u16(sp->teamColor); w.u8(sp->neutral); w.u16(sp->forcefieldDuration); }
    } else if (d) {
        w.u8(d->face);
        w.f32(d->transparency);
        w.str(d->texture);
    } else if (m) {
        w.u8(m->meshType);
        w.f32(m->meshScale.x); w.f32(m->meshScale.y); w.f32(m->meshScale.z);
        w.f32(m->offset.x); w.f32(m->offset.y); w.f32(m->offset.z);
    } else if (t) {
        w.str(t->text);             // at most 255 characters
    } else if (h) {
        w.f32(h->health); w.f32(h->maxHealth); w.f32(h->walkSpeed);
    } else if (lamp) {
        w.u8(lamp->kind);
        for (int i = 0; i < 3; i++) w.f32(lamp->color[i]);
        w.f32(lamp->brightness); w.f32(lamp->range); w.f32(lamp->angle);
        w.u8(lamp->face); w.u8(lamp->enabled);
    }
    return cfAt;
}

// A number from the network that the physics and drawing can live with.
static float repFloat(NetReader &r) {
    float v = r.f32();
    uint32_t bits;
    memcpy(&bits, &v, 4);
    if ((bits & 0x7f800000u) == 0x7f800000u || v > 1e7f || v < -1e7f) { r.ok = false; return 0; }
    return v;
}

static void repCopy(char *to, size_t size, const std::string &from) { snprintf(to, size, "%s", from.c_str()); }

// A decal's image must be a file in the content folder: no climbing out of it.
static std::string repCleanTexture(const std::string &s) {
    return s.find("..") != std::string::npos ? std::string() : s;
}

// Read an object's properties into n (when it is of the same class), or into a
// new one. Returns nullptr for bad data.
static Node *repReadObject(NetReader &r, Node *n) {
    int cls = r.u8();
    std::string name = r.str(), type = r.str();
    if (!r.ok || cls < REP_NODE || cls > REP_LIGHT) return nullptr;
    bool fresh = !n;
    if (fresh) {
        switch (cls) {
            case REP_PART:     n = new Part; break;
            case REP_SPAWN:    n = new SpawnLocation; break;
            case REP_DECAL:    n = new Decal; break;
            case REP_MESH:     n = new Mesh; break;
            case REP_TEXT:     n = new TextNode; break;
            case REP_HUMANOID: n = new HumanoidNode; break;
            case REP_LIGHT:    n = new LightNode; break;
            default:           n = new Node; break;
        }
        n->parent = nullptr;
    }
    repCopy(n->name, sizeof(n->name), name);
    repCopy(n->type, sizeof(n->type), type);
    if (cls == REP_PART || cls == REP_SPAWN) {
        Part *p = dynamic_cast<Part*>(n);
        if (!p) return nullptr;
        p->color = r.u16();
        p->transparency = repFloat(r);
        p->shape = r.u8();
        p->partMode = r.u8();
        p->scale.x = repFloat(r); p->scale.y = repFloat(r); p->scale.z = repFloat(r);
        for (int i = 0; i < 6; i++) { int s = r.u8(); p->surface[i] = s <= SURF_ROTATE_P ? s : 0; }
        unsigned f = r.u8();
        p->anchored = f & 1; p->canCollide = (f & 2) != 0; p->truss = (f & 4) != 0; p->locked = (f & 8) != 0;
        p->velocity.x = repFloat(r); p->velocity.y = repFloat(r); p->velocity.z = repFloat(r);
        float *c = &p->cf.X;
        for (int i = 0; i < 12; i++) c[i] = repFloat(r);
        if (cls == REP_SPAWN) {
            SpawnLocation *sp = dynamic_cast<SpawnLocation*>(n);
            if (!sp) return nullptr;
            sp->teamColor = r.u16(); sp->neutral = r.u8() != 0; sp->forcefieldDuration = r.u16();
        }
        // The size limits Roblox has, so a bad part can't fill the collision grid
        float *s = &p->scale.x;
        for (int i = 0; i < 3; i++) if (!(fabsf(s[i]) <= 4096.0f)) s[i] = 4096.0f;
        if (p->shape > SHAPE_CORNERWEDGE) p->shape = SHAPE_BLOCK;
    } else if (cls == REP_DECAL) {
        Decal *d = dynamic_cast<Decal*>(n);
        if (!d) return nullptr;
        d->face = r.u8() % 6;
        d->transparency = repFloat(r);
        repCopy(d->texture, sizeof(d->texture), repCleanTexture(r.str()));
    } else if (cls == REP_MESH) {
        Mesh *m = dynamic_cast<Mesh*>(n);
        if (!m) return nullptr;
        m->meshType = r.u8();
        m->meshScale.x = repFloat(r); m->meshScale.y = repFloat(r); m->meshScale.z = repFloat(r);
        m->offset.x = repFloat(r); m->offset.y = repFloat(r); m->offset.z = repFloat(r);
    } else if (cls == REP_TEXT) {
        TextNode *t = dynamic_cast<TextNode*>(n);
        if (!t) return nullptr;
        t->text = r.str();
    } else if (cls == REP_HUMANOID) {
        HumanoidNode *h = dynamic_cast<HumanoidNode*>(n);
        if (!h) return nullptr;
        h->health = repFloat(r); h->maxHealth = repFloat(r); h->walkSpeed = repFloat(r);
    } else if (cls == REP_LIGHT) {
        LightNode *l = dynamic_cast<LightNode*>(n);
        if (!l) return nullptr;
        l->kind = r.u8() % 3;
        for (int i = 0; i < 3; i++) l->color[i] = repFloat(r);
        l->brightness = repFloat(r); l->range = repFloat(r); l->angle = repFloat(r);
        l->face = r.u8() % 6;
        l->enabled = r.u8() != 0;
    }
    if (!r.ok) { if (fresh) delete n; return nullptr; }
    return n;
}

// ---- moving assemblies ---------------------------------------------------------

#define REP_BODY_ASLEEP  1
#define REP_BODY_SIZE    34         // bytes

struct RepBody {
    uint32_t id = 0;                // the part that stands for the body
    float pos[3];                   // that part's centre
    float q[4];                     // and rotation (x, y, z, w)
    float vel[3], angVel[3];        // of the whole body
    unsigned flags = 0;
};

static int repQuantise(float v, float scale) {
    float s = v * scale;
    return s > 32767 ? 32767 : s < -32767 ? -32767 : (int)s;
}

static void repWriteBody(NetWriter &w, const RepBody &b) {
    w.u32(b.id);
    for (int i = 0; i < 3; i++) w.f32(b.pos[i]);
    for (int i = 0; i < 4; i++) w.u16((uint16_t)(int16_t)repQuantise(b.q[i], 32767));
    for (int i = 0; i < 3; i++) w.u16((uint16_t)(int16_t)repQuantise(b.vel[i], 50));
    // Spin in quarter radians per second (saturating at 127), with the flags
    unsigned packed = 0;
    for (int i = 0; i < 3; i++) {
        int v = (int)(b.angVel[i] * 4);
        v = v > 511 ? 511 : v < -511 ? -511 : v;
        packed |= (unsigned)(v + 512) << (i * 10);
    }
    w.u32(packed | (b.flags & 3u) << 30);
}

static bool repReadBody(NetReader &r, RepBody &b) {
    b.id = r.u32();
    for (int i = 0; i < 3; i++) b.pos[i] = repFloat(r);
    float n = 0;
    for (int i = 0; i < 4; i++) { b.q[i] = (int16_t)r.u16() / 32767.0f; n += b.q[i] * b.q[i]; }
    for (int i = 0; i < 3; i++) b.vel[i] = (int16_t)r.u16() / 50.0f;
    uint32_t packed = r.u32();
    for (int i = 0; i < 3; i++) b.angVel[i] = ((int)((packed >> (i * 10)) & 1023) - 512) / 4.0f;
    b.flags = packed >> 30;
    if (!r.ok || n < 0.5f) return false;
    n = sqrtf(n);
    for (int i = 0; i < 4; i++) b.q[i] /= n;
    return true;
}

// Rotation matrices (row, column) and quaternions (x, y, z, w)
static void repMatToQuat(const float m[3][3], float q[4]) {
    float t = m[0][0] + m[1][1] + m[2][2];
    if (t > 0) {
        float s = sqrtf(t + 1) * 2;
        q[3] = s / 4; q[0] = (m[2][1] - m[1][2]) / s; q[1] = (m[0][2] - m[2][0]) / s; q[2] = (m[1][0] - m[0][1]) / s;
        return;
    }
    int i = m[1][1] > m[0][0] ? 1 : 0;
    if (m[2][2] > m[i][i]) i = 2;
    int j = (i + 1) % 3, k = (i + 2) % 3;
    float s = sqrtf(1 + m[i][i] - m[j][j] - m[k][k]) * 2;
    if (!(s > 1e-6f)) { q[0] = q[1] = q[2] = 0; q[3] = 1; return; }
    q[i] = s / 4; q[j] = (m[j][i] + m[i][j]) / s; q[k] = (m[k][i] + m[i][k]) / s; q[3] = (m[k][j] - m[j][k]) / s;
}

static void repQuatToMat(const float q[4], float m[3][3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0][0] = 1 - 2 * (y * y + z * z); m[0][1] = 2 * (x * y - z * w); m[0][2] = 2 * (x * z + y * w);
    m[1][0] = 2 * (x * y + z * w); m[1][1] = 1 - 2 * (x * x + z * z); m[1][2] = 2 * (y * z - x * w);
    m[2][0] = 2 * (x * z - y * w); m[2][1] = 2 * (y * z + x * w); m[2][2] = 1 - 2 * (x * x + y * y);
}

#endif // _NET_REPLICATE_H_
