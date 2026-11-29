/*
    Effects: explosions, the Fire, Smoke and Sparkles objects, and characters
    falling to pieces when they die (as in Roblox, where death breaks the
    joints). Particles are billboards textured with the client's images.
*/

#ifndef _EFFECTS_H_
#define _EFFECTS_H_

#ifdef OB_GLES
#define EFFECT_MAX_PARTICLES 220
#else
#define EFFECT_MAX_PARTICLES 600
#endif
#define EFFECT_MAX_EMITTERS  8
#define EFFECT_MAX_CHUNKS    72
#define EFFECT_CHUNK_LIFE    4.5f

enum ParticleKind { FX_FLAME, FX_SMOKE, FX_SPARK, FX_SPARKLE, FX_KINDS };

struct UiVtx3 { float x, y, z, u, v; unsigned char c[4]; };

struct Particle {
    V3 pos, vel;
    float age, life, size0, size1, lift;        // lift: upward acceleration (negative falls)
    unsigned char rgba[4];
    int kind;
};

struct Chunk {                  // a piece of a character that died
    Node *node;                 // its own copy of the part
    Xform at;
    V3 vel, spin;               // spin: radians per second about each axis
    float age, radius;
    bool resting;
};

static struct {
    std::vector<Particle> particles;
    std::vector<Chunk> chunks;
    std::vector<std::pair<Part*, int> > emitters;      // parts with Fire/Smoke/Sparkles near the camera
    double nextScan = 0, carry = 0;
    GLuint tex[FX_KINDS] = {0, 0, 0, 0};
    bool texturesTried = false;
} fx;

static float fxRand(float lo, float hi) { return lo + (hi - lo) * (rand() & 1023) / 1023.0f; }

static void effectsClear() {
    fx.particles.clear();
    for (size_t i = 0; i < fx.chunks.size(); i++) deleteTree(fx.chunks[i].node);
    fx.chunks.clear();
    fx.emitters.clear();
    fx.nextScan = 0;
}

// The GL context was lost
static void effectsReloadGL() { fx.texturesTried = false; }

static void fxAdd(int kind, V3 pos, V3 vel, float life, float size0, float size1, float lift, int r, int g, int b, int a) {
    if (fx.particles.size() >= EFFECT_MAX_PARTICLES) return;
    Particle p = {pos, vel, 0, life, size0, size1, lift,
                  {(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a}, kind};
    fx.particles.push_back(p);
}

static V3 fxDirection() {
    V3 d = v3(fxRand(-1, 1), fxRand(-1, 1), fxRand(-1, 1));
    return v3len(d) > 0.05f ? v3norm(d) : v3(0, 1, 0);
}

// The 2007 explosion: a burst of flame, flying sparks, then smoke.
static void effectsExplode(V3 at, float radius) {
    float r = clamp(radius, 2.0f, 40.0f);
    for (int i = 0; i < 28; i++) {
        V3 d = fxDirection();
        fxAdd(FX_FLAME, v3add(at, v3mul(d, r * 0.15f)), v3mul(d, r * fxRand(0.6f, 2.2f)), fxRand(0.35f, 0.8f), r * 0.5f, r * 1.1f, 4,
              255, (int)fxRand(110, 200), 60, 255);
    }
    for (int i = 0; i < 22; i++) {
        V3 d = fxDirection();
        d.y = fabsf(d.y);
        fxAdd(FX_SPARK, at, v3mul(d, fxRand(20, 55)), fxRand(0.5f, 1.3f), 1.2f, 0.4f, -60, 255, 210, 120, 255);
    }
    for (int i = 0; i < 10; i++) {
        V3 d = fxDirection();
        fxAdd(FX_SMOKE, v3add(at, v3mul(d, r * 0.4f)), v3mul(d, r * 0.4f), fxRand(1.2f, 2.4f), r * 0.6f, r * 1.4f, 5, 110, 105, 100, 190);
    }
}

// A character falls apart: each body part flies off on its own.
static void effectsBreak(const std::vector<CharPart> &parts, V3 pos, float yaw, V3 push) {
    float y = yaw * (float)M_PI / 180.0f, cy = cosf(y), sy = sinf(y);
    Xform root = {{{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}, {pos.x, pos.y, pos.z}};
    for (size_t i = 0; i < parts.size(); i++) {
        if (fx.chunks.size() >= EFFECT_MAX_CHUNKS) { deleteTree(fx.chunks[0].node); fx.chunks.erase(fx.chunks.begin()); }
        Chunk c;
        c.node = cloneTree(parts[i].part);
        c.at = xformMul(root, parts[i].local);
        V3 out = v3sub(v3(c.at.pos[0], c.at.pos[1], c.at.pos[2]), v3(pos.x, pos.y + 2.5f, pos.z));
        c.vel = v3add(push, v3add(v3mul(out, fxRand(1, 3)), v3(fxRand(-3, 3), fxRand(2, 12), fxRand(-3, 3))));
        c.spin = v3(fxRand(-4, 4), fxRand(-3, 3), fxRand(-4, 4));
        Part *p = static_cast<Part*>(c.node);
        c.radius = fminf(fabsf(p->scale.x), fminf(fabsf(p->scale.y), fabsf(p->scale.z))) * 0.5f;
        if (c.radius < 0.4f) c.radius = 0.4f;
        c.age = 0;
        c.resting = false;
        fx.chunks.push_back(c);
    }
}

static void fxScan(Node *n, V3 near) {
    for (size_t i = 0; i < n->children.size(); i++) {
        Node *c = n->children[i];
        if (n->type[0] && (c->type[0] == 'F' || c->type[0] == 'S')) {
            int kind = !strcmp(c->type, "Fire") ? FX_FLAME : !strcmp(c->type, "Smoke") ? FX_SMOKE :
                       !strcmp(c->type, "Sparkles") ? FX_SPARKLE : -1;
            Part *p = kind >= 0 ? dynamic_cast<Part*>(n) : nullptr;
            if (p && fx.emitters.size() < EFFECT_MAX_EMITTERS &&
                v3len(v3sub(v3(p->cf.X, p->cf.Y, p->cf.Z), near)) < 150)
                fx.emitters.push_back(std::make_pair(p, kind));
        }
        fxScan(c, near);
    }
}

static void effectsUpdate(float dt) {
    if (!gameWorld || dt <= 0) return;
    // Which parts are burning or sparkling: looked for once a second
    double now = platformTime();
    if (now >= fx.nextScan) {
        fx.nextScan = now + 1;
        fx.emitters.clear();
        fxScan(gameWorld, player.camTarget);
    }
    fx.carry += dt * 12;            // particles per emitter this frame
    int spawn = (int)fx.carry;
    fx.carry -= spawn;
    for (size_t i = 0; i < fx.emitters.size(); i++) {
        Part *p = fx.emitters[i].first;
        if (!gameInWorld(p)) continue;
        int kind = fx.emitters[i].second;
        for (int k = 0; k < (spawn > 3 ? 3 : spawn); k++) {
            float hx = fabsf(p->scale.x) * 0.4f, hz = fabsf(p->scale.z) * 0.4f;
            V3 at = v3(p->cf.X + fxRand(-hx, hx), p->cf.Y + fabsf(p->scale.y) * 0.4f, p->cf.Z + fxRand(-hz, hz));
            if (kind == FX_FLAME)
                fxAdd(FX_FLAME, at, v3(fxRand(-1, 1), fxRand(3, 7), fxRand(-1, 1)), fxRand(0.4f, 0.9f), 2.6f, 0.6f, 3, 236, 139, 70, 220);
            else if (kind == FX_SMOKE)
                fxAdd(FX_SMOKE, at, v3(fxRand(-1, 1), fxRand(4, 8), fxRand(-1, 1)), fxRand(1.5f, 2.8f), 2, 6, 1, 180, 180, 180, 120);
            else
                fxAdd(FX_SPARKLE, v3add(at, v3mul(fxDirection(), 2)), v3mul(fxDirection(), 2), fxRand(0.4f, 1.0f), 0.9f, 0.2f, 0,
                      144, 130, 255, 255);
        }
    }
    for (size_t i = 0; i < fx.particles.size();) {
        Particle &p = fx.particles[i];
        if ((p.age += dt) >= p.life) { fx.particles[i] = fx.particles.back(); fx.particles.pop_back(); continue; }
        p.vel = v3mul(p.vel, 1.0f / (1.0f + 1.5f * dt));
        p.vel.y += p.lift * dt;
        p.pos = v3add(p.pos, v3mul(p.vel, dt));
        i++;
    }
    for (size_t i = 0; i < fx.chunks.size();) {
        Chunk &c = fx.chunks[i];
        if ((c.age += dt) >= EFFECT_CHUNK_LIFE) { deleteTree(c.node); fx.chunks.erase(fx.chunks.begin() + i); continue; }
        i++;
        if (c.resting) continue;
        int steps = (int)(v3len(c.vel) * dt / 0.3f) + 1;
        if (steps > 12) steps = 12;
        float h = dt / steps;
        for (int s = 0; s < steps; s++) {
            c.vel.y -= CHAR_GRAVITY * 0.7f * h;
            V3 at = v3add(v3(c.at.pos[0], c.at.pos[1], c.at.pos[2]), v3mul(c.vel, h));
            collideForEachNear(at, c.radius, [&](const CollideShape &shape) {
                V3 n; float depth;
                if (!collideSphere(shape, at, c.radius, &n, &depth)) return;
                at = v3add(at, v3mul(n, depth));
                float into = v3dot(c.vel, n);
                if (into < 0) c.vel = v3sub(c.vel, v3mul(n, into * 1.3f));     // bounce a little
                c.vel = v3mul(c.vel, 0.9f);
                c.spin = v3mul(c.spin, 0.85f);
                if (n.y > 0.7f && v3len(c.vel) < 2) c.resting = true;
            });
            c.at.pos[0] = at.x; c.at.pos[1] = at.y; c.at.pos[2] = at.z;
        }
        // Turn each axis about the spin vector
        for (int a = 0; a < 3; a++) {
            V3 ax = v3(c.at.ax[a][0], c.at.ax[a][1], c.at.ax[a][2]);
            ax = v3norm(v3add(ax, v3mul(v3cross(c.spin, ax), dt)));
            c.at.ax[a][0] = ax.x; c.at.ax[a][1] = ax.y; c.at.ax[a][2] = ax.z;
        }
    }
}

// Drawn after the world, in its coordinates.
static void effectsDraw() {
    for (size_t i = 0; i < fx.chunks.size(); i++) drawPartAt(static_cast<Part*>(fx.chunks[i].node), fx.chunks[i].at);
    if (fx.particles.empty()) return;
    if (!fx.texturesTried) {
        static const char *names[FX_KINDS] = {"explosion.png", "Smoke.png", "spark.png", "sparkle.png"};
        for (int k = 0; k < FX_KINDS; k++)
            fx.tex[k] = textureForUrl((std::string("rbxasset://textures/") + names[k]).c_str());
        fx.texturesTried = true;
    }
    V3 fwd = v3norm(v3sub(player.camTarget, player.camEye));
    V3 right = v3norm(v3cross(fwd, v3(0, 1, 0))), up = v3cross(right, fwd);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    static std::vector<UiVtx3> verts;
    // Smoke covers; the rest glow
    static const int order[FX_KINDS] = {FX_SMOKE, FX_FLAME, FX_SPARK, FX_SPARKLE};
    for (int o = 0; o < FX_KINDS; o++) {
        int kind = order[o];
        verts.clear();
        for (size_t i = 0; i < fx.particles.size(); i++) {
            const Particle &p = fx.particles[i];
            if (p.kind != kind) continue;
            float t = p.age / p.life, half = (p.size0 + (p.size1 - p.size0) * t) * 0.5f;
            unsigned char a = (unsigned char)(p.rgba[3] * (1 - t));
            V3 r = v3mul(right, half), u = v3mul(up, half);
            V3 c[4] = {v3sub(v3sub(p.pos, r), u), v3sub(v3add(p.pos, r), u), v3add(v3add(p.pos, r), u), v3add(v3sub(p.pos, r), u)};
            static const int idx[6] = {0, 1, 2, 0, 2, 3};
            static const float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            for (int k = 0; k < 6; k++) {
                int q = idx[k];
                UiVtx3 v = {c[q].x, c[q].y, c[q].z, uv[q][0], uv[q][1], {p.rgba[0], p.rgba[1], p.rgba[2], a}};
                verts.push_back(v);
            }
        }
        if (verts.empty()) continue;
        glBlendFunc(GL_SRC_ALPHA, kind == FX_SMOKE ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, sizeof(UiVtx3), &verts[0].x);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(UiVtx3), verts[0].c);
        if (fx.tex[kind]) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, fx.tex[kind]);
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
            glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            glTexCoordPointer(2, GL_FLOAT, sizeof(UiVtx3), &verts[0].u);
        }
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)verts.size());
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisable(GL_TEXTURE_2D);
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
#ifdef OB_GLES
    glEnable(GL_CULL_FACE);
#endif
}

#endif // _EFFECTS_H_
