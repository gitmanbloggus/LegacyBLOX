/*
    SpotLight, PointLight and DirectionalLight objects.

    The nearest few light what is drawn (fixed-function lights 2 and up). Parts
    are lit at their corners only, so a spotlight on a large floor wouldn't show:
    each spotlight also paints a soft pool of light on whatever it shines at.

    Included by game.h.
*/

#ifndef _RENDER_LIGHTS_H_
#define _RENDER_LIGHTS_H_

#define LIGHTS_MOST     4       // lighting the drawing at once
#define LIGHTS_POOLS    12      // pools of light drawn
#define LIGHTS_LOOK     0.5     // seconds between searches of the world for lights

static struct {
    std::vector<LightNode*> all;
    double next = 0;
    GLuint pool = 0;
} gameLights;

static void lightsFind(Node *n) {
    if (LightNode *l = nodeKind(n) == K_LIGHT ? static_cast<LightNode*>(n) : nullptr) gameLights.all.push_back(l);
    for (size_t i = 0; i < n->children.size(); i++) lightsFind(n->children[i]);
}

// A new world, or one a script has taken lights from
static void lightsForget() {
    gameLights.all.clear();
    gameLights.next = 0;
}

// Where a light is and the way it shines: out of a face of the part it is in
static bool lightsPlace(const LightNode *l, V3 &at, V3 &way) {
    const Part *p = l->parent ? dynamic_cast<const Part*>(l->parent) : nullptr;
    if (!p) {
        at = v3(0, 0, 0);
        way = v3norm(v3(-0.3f, -1, -0.2f));
        return l->kind == LIGHT_DIRECTIONAL;
    }
    int axis = l->face % 3;
    float sign = l->face < 3 ? 1.0f : -1.0f;
    way = v3mul(partAxis(p, axis), sign);
    at = v3add(v3(p->cf.X, p->cf.Y, p->cf.Z), v3mul(way, partHalf(p, axis) + 0.05f));
    return true;
}

// The nearest solid surface along a ray: how far, and which way it faces
static bool lightsHit(V3 from, V3 way, float range, const Part *own, float &distance, V3 &normal) {
    float t = collideRaycast(from, way, range, [&](const CollideShape &s) { return s.part == own || !s.part; });
    if (t >= range) return false;
    distance = t;
    V3 near = v3add(from, v3mul(way, t - 0.02f));
    normal = v3mul(way, -1);
    bool found = false;
    collideForEachNear(near, 0.1f, [&](const CollideShape &s) {
        V3 n; float depth;
        if (found || s.part == own || !collideSphere(s, near, 0.1f, &n, &depth)) return;
        normal = n;
        found = true;
    });
    return true;
}

static void lightsPoolTexture() {
    if (gameLights.pool && textureCache.count("#pool")) return;
    std::vector<unsigned char> px(64 * 64 * 4);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 31.5f, dy = (y - 31.5f) / 31.5f, r = sqrtf(dx * dx + dy * dy);
            float v = r >= 1 ? 0 : r < 0.6f ? 1 : (1 - r) / 0.4f;
            unsigned char *c = &px[(y * 64 + x) * 4];
            c[0] = c[1] = c[2] = 255;
            c[3] = (unsigned char)(v * 255);
        }
    gameLights.pool = textureUploadFmt(px.data(), 64, 64, false, GL_RGBA, false);
    textureCache["#pool"] = decltype(textureCache)::mapped_type();     // forgotten with the GL context
}

static void lightsOne(GLenum light, GLenum what, float value) {
    GLfloat v[4] = {value, 0, 0, 0};
    glLightfv(light, what, v);
}

// Set the lights for drawing, with the camera applied.
static void lightsApply(Node *world, V3 eye) {
    double now = platformTime();
    if (now >= gameLights.next) {
        gameLights.next = now + LIGHTS_LOOK;
        gameLights.all.clear();
        if (world) lightsFind(world);
    }
    // Sunlights first, then the nearest
    std::vector<std::pair<float, LightNode*> > order;
    for (size_t i = 0; i < gameLights.all.size(); i++) {
        LightNode *l = gameLights.all[i];
        V3 at, way;
        if (!l->enabled || l->brightness <= 0 || !lightsPlace(l, at, way)) continue;
        V3 d = v3sub(at, eye);
        float key = l->kind == LIGHT_DIRECTIONAL ? -1.0f : fmaxf(0, v3len(d) - l->range);
        order.push_back(std::make_pair(key, l));
    }
    std::sort(order.begin(), order.end());
    for (int i = 0; i < LIGHTS_MOST; i++) {
        GLenum which = GL_LIGHT2 + i;
        if (i >= (int)order.size()) { glDisable(which); continue; }
        LightNode *l = order[i].second;
        V3 at, way;
        lightsPlace(l, at, way);
        GLfloat colour[4], black[4] = {0, 0, 0, 1};
        for (int k = 0; k < 3; k++) colour[k] = l->color[k] * l->brightness * (l->kind == LIGHT_DIRECTIONAL ? 0.7f : 1.0f);
        colour[3] = 1;
        GLfloat position[4] = {at.x, at.y, at.z, 1};
        if (l->kind == LIGHT_DIRECTIONAL) {        // (towards the light)
            position[0] = -way.x; position[1] = -way.y; position[2] = -way.z; position[3] = 0;
        }
        glEnable(which);
        glLightfv(which, GL_AMBIENT, black);
        glLightfv(which, GL_DIFFUSE, colour);
        glLightfv(which, GL_SPECULAR, black);
        glLightfv(which, GL_POSITION, position);
        bool spot = l->kind == LIGHT_SPOT;
        GLfloat direction[3] = {way.x, way.y, way.z};
        glLightfv(which, GL_SPOT_DIRECTION, direction);
        lightsOne(which, GL_SPOT_CUTOFF, spot ? clamp(l->angle * 0.5f, 1.0f, 90.0f) : 180.0f);
        lightsOne(which, GL_SPOT_EXPONENT, spot ? 2.0f : 0.0f);
        float reach = fmaxf(l->range, 1.0f);
        lightsOne(which, GL_CONSTANT_ATTENUATION, 1.0f);
        lightsOne(which, GL_LINEAR_ATTENUATION, 0.0f);
        lightsOne(which, GL_QUADRATIC_ATTENUATION, l->kind == LIGHT_DIRECTIONAL ? 0.0f : 8.0f / (reach * reach));
    }
}

// The spotlights' pools: after everything solid is drawn.
static void lightsPools() {
    int drawn = 0;
    for (size_t i = 0; i < gameLights.all.size() && drawn < LIGHTS_POOLS; i++) {
        LightNode *l = gameLights.all[i];
        V3 at, way, normal;
        float distance;
        if (l->kind != LIGHT_SPOT || !l->enabled || l->brightness <= 0 || !lightsPlace(l, at, way)) continue;
        if (!lightsHit(at, way, l->range, static_cast<const Part*>(l->parent), distance, normal)) continue;
        float radius = distance * tanf(clamp(l->angle, 1.0f, 150.0f) * 0.5f * (float)M_PI / 180.0f);
        if (radius < 0.2f) continue;
        radius = fminf(radius, 60.0f);
        V3 middle = v3add(at, v3add(v3mul(way, distance), v3mul(normal, 0.06f)));
        V3 side = v3norm(v3cross(normal, fabsf(normal.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0)));
        V3 up = v3cross(normal, side);
        if (!drawn++) {
            lightsPoolTexture();
            glDisable(GL_LIGHTING);
            glEnable(GL_TEXTURE_2D);
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);          // adds light
            glDepthMask(GL_FALSE);
            glDisable(GL_CULL_FACE);
            glBindTexture(GL_TEXTURE_2D, gameLights.pool);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glEnableClientState(GL_VERTEX_ARRAY);
            glEnableClientState(GL_TEXTURE_COORD_ARRAY);
            glDisableClientState(GL_NORMAL_ARRAY);
            glEnableClientState(GL_COLOR_ARRAY);
        }
        float v[4][3], uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        for (int c = 0; c < 4; c++) {
            V3 p = v3add(middle, v3add(v3mul(side, (uv[c][0] * 2 - 1) * radius), v3mul(up, (uv[c][1] * 2 - 1) * radius)));
            v[c][0] = p.x; v[c][1] = p.y; v[c][2] = p.z;
        }
        float strength = fminf(l->brightness * 0.45f, 0.9f) * fmaxf(0.15f, 1 - distance / fmaxf(l->range, 1.0f) * 0.6f);
        unsigned char tint[4][4];
        for (int c = 0; c < 4; c++) {
            for (int k = 0; k < 3; k++) tint[c][k] = (unsigned char)(clamp(l->color[k], 0.0f, 1.0f) * 255);
            tint[c][3] = (unsigned char)(strength * 255);
        }
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, tint);
        glVertexPointer(3, GL_FLOAT, 0, v);
        glTexCoordPointer(2, GL_FLOAT, 0, uv);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    if (!drawn) return;
    glDisableClientState(GL_COLOR_ARRAY);
    glDepthMask(GL_TRUE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_CULL_FACE);
}

#endif // _RENDER_LIGHTS_H_
