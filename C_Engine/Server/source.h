/*
    A player's device doing the physics (--device-physics).

    One device at a time, the "source", simulates every loose assembly and sends
    back where they are; the server takes those places instead of simulating, and
    passes them on to everyone else as usual. The server still runs the scripts,
    so whatever it does to an assembly itself (a script or explosion pushes it,
    another player walks into it, it is new) goes to the source as a PUSH: the
    whole state, or just a change of velocity. Until the source says it has taken
    a push, what it reports for that assembly is out of date and ignored.

    Included by sim.h.
*/

#ifndef _SERVER_SOURCE_H_
#define _SERVER_SOURCE_H_

#define SOURCE_PENDING      0xFFFFFFFFu     // changed here, not told yet
#define SOURCE_ARRIVED_MOST 4000            // states waiting for the next step
#define SOURCE_PUSH_BODIES  200             // in one frame

// An assembly (named by its first part) as the source is believed to have it
struct SimSent {
    V3 pos, vel, angVel;
    M3 R;
    uint32_t hold = 0;              // the push it must have taken (0: none)
};

struct SimPending {
    int kind;
    V3 vel, angVel;                 // PUSH_ADD: what to add
};

struct SimArrived {
    uint32_t ack;                   // the last push the source had taken
    RepBody body;
};

static struct {
    int player = 0;                 // 0: the server does the physics
    uint32_t push = 0;              // the number of the last PUSH frame
    std::unordered_map<Part*, SimSent> sent;
    std::unordered_map<Part*, SimPending> pending;
    std::vector<SimArrived> arrived;
} simSource;

static bool gameBodyState(const Body &b, RepBody &r);       // sim.h

static void simSourceForget() {
    simSource.sent.clear();         // so every assembly is told in full
    simSource.pending.clear();
    simSource.arrived.clear();
}

static void simSourceStart(int player) {
    simSourceForget();
    simSource.player = player;
}

static void simSourceStop() {
    if (!simSource.player) return;
    simSourceForget();
    simSource.player = 0;
}

static void simSourceNote(SimSent &s, const Body &b) {
    s.pos = b.pos; s.R = b.R; s.vel = b.vel; s.angVel = b.angVel;
}

// What has been done to assemblies since the source was last told or heard
static void simSourceDetect() {
    if (simSource.sent.size() > physics.bodies.size() * 2 + 64) {
        simSource.sent.clear();     // mostly assemblies that are gone
        simSource.pending.clear();
    }
    for (size_t i = 0; i < physics.bodies.size(); i++) {
        const Body &b = physics.bodies[i];
        if (b.removed || b.parts.empty()) continue;
        Part *key = b.parts[0].part;
        std::unordered_map<Part*, SimSent>::iterator it = simSource.sent.find(key);
        bool set = it == simSource.sent.end(), add = false;
        if (!set) {
            const SimSent &s = it->second;
            set = v3len(v3sub(b.pos, s.pos)) > 0.001f;
            for (int r = 0; r < 3 && !set; r++)
                for (int c = 0; c < 3; c++) set |= fabsf(b.R.m[r][c] - s.R.m[r][c]) > 0.001f;
            add = !set && (v3len(v3sub(b.vel, s.vel)) > 0.05f || v3len(v3sub(b.angVel, s.angVel)) > 0.05f);
        }
        if (!set && !add) continue;
        std::unordered_map<Part*, SimPending>::iterator p = simSource.pending.find(key);
        if (set) {
            SimPending whole = {PUSH_SET, v3(0, 0, 0), v3(0, 0, 0)};
            simSource.pending[key] = whole;
        } else {
            if (p == simSource.pending.end()) {
                SimPending more = {PUSH_ADD, v3(0, 0, 0), v3(0, 0, 0)};
                p = simSource.pending.insert(std::make_pair(key, more)).first;
            }
            if (p->second.kind == PUSH_ADD) {
                p->second.vel = v3add(p->second.vel, v3sub(b.vel, it->second.vel));
                p->second.angVel = v3add(p->second.angVel, v3sub(b.angVel, it->second.angVel));
            }
        }
        SimSent &s = simSource.sent[key];
        simSourceNote(s, b);
        s.hold = SOURCE_PENDING;
    }
}

// Put assemblies where the source reports them.
static void simSourceApply(const std::unordered_map<uint32_t, std::pair<int, int> > &where) {
    bool moved = false;
    for (size_t i = 0; i < simSource.arrived.size(); i++) {
        const RepBody &s = simSource.arrived[i].body;
        std::unordered_map<uint32_t, std::pair<int, int> >::const_iterator it = where.find(s.id);
        if (it == where.end()) continue;
        Body &b = physics.bodies[it->second.first];
        if (b.removed) continue;
        SimSent &rec = simSource.sent[b.parts[0].part];
        if (rec.hold && (rec.hold == SOURCE_PENDING || simSource.arrived[i].ack < rec.hold)) continue;
        rec.hold = 0;
        const BodyPart &bp = b.parts[it->second.second];
        M3 R;
        repQuatToMat(s.q, R.m);
        b.R = m3mulm(R, m3transpose(bp.localR));
        m3orthonormalize(b.R);
        b.pos = v3sub(v3(s.pos[0], s.pos[1], s.pos[2]), m3mul(b.R, bp.localP));
        b.vel = v3(s.vel[0], s.vel[1], s.vel[2]);
        b.angVel = v3(s.angVel[0], s.angVel[1], s.angVel[2]);
        b.asleep = (s.flags & REP_BODY_ASLEEP) != 0;
        b.sleepTimer = b.restTimer = 0;
        b.restPos = b.pos;
        bodyUpdateWorldInertia(b);
        if (b.pos.y < PHYS_FALLEN_HEIGHT) {         // as in physicsIntegrate
            b.removed = true;
            for (size_t k = 0; k < b.parts.size(); k++) b.parts[k].part->transparency = 1.0f;
        }
        simSourceNote(rec, b);
        moved = true;
    }
    simSource.arrived.clear();
    if (moved) physicsSyncParts();
}

// NET_PUSH frames for what is waiting. Call straight after sending the world's
// changes, so that the source has what they speak of.
static void simSourcePushes(std::vector<unsigned char> &out) {
    if (!simSource.player || simSource.pending.empty()) return;
    NetWriter list;
    int count = 0;
    auto flush = [&]() {
        if (!count) return;
        NetWriter w;
        w.u32(simSource.push);
        w.u8(count);
        w.bytes(list.data.data(), list.data.size());
        netFrame(out, NET_PUSH, w);
        list.data.clear();
        count = 0;
    };
    for (size_t i = 0; i < physics.bodies.size() && !simSource.pending.empty(); i++) {
        const Body &b = physics.bodies[i];
        if (b.removed || b.parts.empty()) continue;
        std::unordered_map<Part*, SimPending>::iterator it = simSource.pending.find(b.parts[0].part);
        if (it == simSource.pending.end()) continue;
        RepBody r;
        if (!gameBodyState(b, r)) continue;
        if (it->second.kind == PUSH_ADD) {
            r.vel[0] = it->second.vel.x; r.vel[1] = it->second.vel.y; r.vel[2] = it->second.vel.z;
            r.angVel[0] = it->second.angVel.x; r.angVel[1] = it->second.angVel.y; r.angVel[2] = it->second.angVel.z;
        }
        if (!count) simSource.push++;
        list.u8(it->second.kind);
        repWriteBody(list, r);
        simSource.sent[b.parts[0].part].hold = simSource.push;
        simSource.pending.erase(it);
        if (++count >= SOURCE_PUSH_BODIES) flush();
    }
    flush();
}

#endif // _SERVER_SOURCE_H_
