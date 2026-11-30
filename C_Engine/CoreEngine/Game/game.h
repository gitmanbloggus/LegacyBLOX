/*
    OpenBLOX game loop glue: builds the physics, collision and render data for
    a loaded place, spawns the character, and runs a frame.
*/

#ifndef _GAME_H_
#define _GAME_H_

#ifndef OB_SERVER
#include "shapes.h"
#endif
#include "collide.h"
#include "physics.h"
#ifdef OB_SERVER
#include "headless.h"
#else
#include "../Render/batch.h"
#endif
#include "character.h"
#ifdef OB_SCRIPTS
#include "../Script/script.h"
#include "../Net/guiwire.h"
#if !defined(OB_SERVER)
#include "../Render/lights.h"
#endif
#endif

static std::vector<Part*> gameMovingParts;
static LightingNode gameLighting;      // copied from the place's Lighting (defaults if none)

static LightingNode *findLighting(Node *n) {
    if (LightingNode *l = dynamic_cast<LightingNode*>(n)) return l;
    for (size_t i = 0; i < n->children.size(); i++)
        if (LightingNode *l = findLighting(n->children[i])) return l;
    return nullptr;
}

#ifndef OB_SERVER
// Sun and ambient from the place's Lighting. Call after the camera is applied,
// so the lights stay fixed in the world.
static void gameApplyLights() {
    const LightingNode &L = gameLighting;
    // Sun position: hour angle from noon, sun due south at noon (+Z), west is -X.
    float h = (L.timeOfDay - 12.0f) * 15.0f * (float)M_PI / 180.0f;
    float lat = L.latitude * (float)M_PI / 180.0f;
    V3 sun = v3norm(v3(-sinf(h), cosf(lat) * cosf(h), sinf(lat) * cosf(h)));
    float day = clamp(sun.y * 4.0f, 0.0f, 1.0f);     // fade out as the sun sets

    GLfloat zero[4] = {0, 0, 0, 1};
    GLfloat ambient[4], sunColor[4], skyColor[4];
    if (L.v9 && !L.hasAmbient) {
        // Old lighting: hemisphere between the bottom and top ambient colours,
        // plus the spot light as the sun.
        for (int i = 0; i < 3; i++) {
            ambient[i] = (L.topAmbient[i] + L.bottomAmbient[i]) * 0.5f * 0.75f;
            skyColor[i] = (L.topAmbient[i] - L.bottomAmbient[i]) * 0.5f;
            sunColor[i] = L.spotLight[i] * 0.55f * day;
        }
    } else {
        for (int i = 0; i < 3; i++) {
            ambient[i] = L.ambient[i] * 0.9f;
            skyColor[i] = 0.12f;
            sunColor[i] = 0.6f * L.brightness * day;
        }
    }
    ambient[3] = sunColor[3] = skyColor[3] = 1;

    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
    GLfloat sunPos[4] = {sun.x, sun.y, sun.z, 0};
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, sunPos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, zero);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, sunColor);
    glLightfv(GL_LIGHT0, GL_SPECULAR, sunColor);
    GLfloat upPos[4] = {0, 1, 0, 0};
    glEnable(GL_LIGHT1);
    glLightfv(GL_LIGHT1, GL_POSITION, upPos);
    glLightfv(GL_LIGHT1, GL_AMBIENT, zero);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, skyColor);
    glLightfv(GL_LIGHT1, GL_SPECULAR, zero);
}
#endif

// Only Workspace is the live world, as in Roblox. Other services (Lighting,
// ServerStorage, ...) hold parts that scripts copy in later; maps and disasters
// in 2008+ places are often stored there. Files without a Workspace (models,
// very old places) use the whole tree.
static Node *gameWorld = nullptr;

static Node *findWorkspace(Node *dataModel) {
    for (size_t i = 0; i < dataModel->children.size(); i++)
        if (!strcmp(dataModel->children[i]->type, "Workspace")) return dataModel->children[i];
    return nullptr;
}

#ifndef OB_SERVER
// Find the content folder and upload the shared textures (once; needs a GL context).
static bool gameContentReady = false;
static void gameInitContent() {
    if (gameContentReady) return;
    contentInit();
    texturesInit();
    gameContentReady = true;
}

// The GL context was lost and recreated (Android pauses): every texture and
// buffer id is gone. Upload the shared textures again and rebuild the world's
// GPU buffers from the loaded place.
static void gameReloadGL() {
    textureCache.clear();
    gameContentReady = false;
    gameInitContent();
    if (gameWorld) batchBuild(gameWorld);   // the old buffer ids are simply forgotten
}
#endif

static bool gameHideCharacter = false;          // it is dead: in pieces
static char gamePlayerName[24] = "Player";      // set by the avatar editor
static void (*gameDrawOthers)() = nullptr;      // other players, in an online game
static void (*gameDrawEffects)() = nullptr;     // particles, after everything else
// Online the server runs the scripts and decides what happens to the world.
static bool gameRemote = false;
// Character models in the world: never part of the physics, collision or replication.
static std::vector<Node*> gameCharacters;
static bool gameInCharacter(Node *n) {
    for (; n; n = n->parent)
        for (size_t i = 0; i < gameCharacters.size(); i++) if (n == gameCharacters[i]) return true;
    return false;
}

#ifdef OB_SCRIPTS
static void gameStartScripts(Node *dataModel, Node *characterModel);
#endif

#define REMOTE_MAX_AWAKE 12     // handhelds online: the server's corrections carry the rest

static void gameInit(Node *dataModel, Node *characterModel) {
#if defined(OB_SCRIPTS) && !defined(OB_SERVER)
    lightsForget();
#endif
    physicsFollow = gameRemote;
    physicsMaxAwake = gameRemote && PHYS_MAX_AWAKE ? REMOTE_MAX_AWAKE : PHYS_MAX_AWAKE;
#ifndef OB_SERVER
    gameInitContent();
#endif
    gameLighting = LightingNode();
    if (LightingNode *l = dataModel ? findLighting(dataModel) : nullptr) gameLighting = *l;
    gameLighting.children.clear();

    gameWorld = dataModel ? findWorkspace(dataModel) : nullptr;
    if (!gameWorld) gameWorld = dataModel;
    else print_message("World: Workspace (%d top-level items; other services are not part of the world)\n",
                       (int)gameWorld->children.size());

    physicsBuild(gameWorld);        // marks parts of free assemblies as simulated
    collideBuild(gameWorld);        // static collision skips simulated parts
    physicsSyncParts();             // dynamic collision shapes
    physicsSettleOnLoad();
    batchBuild(gameWorld);          // static geometry skips simulated parts

    gameMovingParts.clear();
    for (size_t i = 0; i < physics.bodies.size(); i++)
        for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
            gameMovingParts.push_back(physics.bodies[i].parts[k].part);

#ifdef OB_SERVER
    (void)characterModel;
    player.active = false;                      // players come and go; there is no local one
#else
    characterSetModel(characterModel);
    characterSpawn(gameWorld);
#endif
#ifdef OB_SCRIPTS
    if (dataModel) gameStartScripts(dataModel, characterModel);
#endif
    if (const char *yaw = getenv("OB_CAMYAW")) player.camYaw = atof(yaw);       // debug: starting camera angle
    if (const char *pitch = getenv("OB_CAMPITCH")) player.camPitch = atof(pitch);
}

static void deleteTree(Node *n) {
    for (size_t i = 0; i < n->children.size(); i++) deleteTree(n->children[i]);
    delete n;
}

static void gameFreeBuffers() {
#ifdef OB_GLES     // GPU buffers only exist on OpenGL ES builds
    for (size_t i = 0; i < batchWorld.chunks.size(); i++) {
        for (int m = 0; m < MAT_COUNT; m++)
            if (batchWorld.chunks[i].opaque.vbo[m]) glDeleteBuffers(1, &batchWorld.chunks[i].opaque.vbo[m]);
    }
    for (int m = 0; m < MAT_COUNT; m++)
        if (batchWorld.transLists.vbo[m]) glDeleteBuffers(1, &batchWorld.transLists.vbo[m]);
#endif
}

// The six parts of a character: name, size, centre from the feet (facing +Z)
static const struct { const char *name; float size[3], at[3]; int color; } gameBody[6] = {
    {"Torso", {2, 2, 1}, {0, 3, 0}, 23}, {"Head", {2, 1, 1}, {0, 4.5f, 0}, 24},
    {"Left Arm", {1, 2, 1}, {1.5f, 3, 0}, 24}, {"Right Arm", {1, 2, 1}, {-1.5f, 3, 0}, 24},
    {"Left Leg", {1, 2, 1}, {0.5f, 1, 0}, 119}, {"Right Leg", {1, 2, 1}, {-0.5f, 1, 0}, 119},
};

// Where one of them is for a character standing at `feet`
static void gamePosePart(Part *q, int i, V3 feet, float yaw) {
    float a = yaw * (float)M_PI / 180.0f, c = cosf(a), s = sinf(a);
    const float *at = gameBody[i].at;
    q->cf.X = feet.x + c * at[0] + s * at[2];
    q->cf.Y = feet.y + at[1];
    q->cf.Z = feet.z - s * at[0] + c * at[2];
    // (a body's front is its -Z side, so lookVector points where it faces)
    q->cf.R00 = -c; q->cf.R01 = 0; q->cf.R02 = -s;
    q->cf.R10 = 0; q->cf.R11 = 1; q->cf.R12 = 0;
    q->cf.R20 = s; q->cf.R21 = 0; q->cf.R22 = -c;
}

#ifdef OB_SCRIPTS
static Node *gameCharacterModel = nullptr;     // the character as an instance in Workspace (for scripts)
static Part *gamePosedTorso = nullptr;         // its torso, as last put where the player is
static HumanoidNode *gameHumanoid = nullptr;
static std::vector<Part*> gameTouchingBefore;
static float gameRespawnTimer = 0, gameRegenTimer = 0;
static PlayerNode *gameLocalPlayer = nullptr;

// Parts scripts are changing: drawn and collided live every frame instead of
// baked, so a moving or flickering part costs nothing extra. Parts that scripts
// have left alone for a few seconds are baked back in (one rebuild, at most every
// SCRIPTED_REBAKE_GAP seconds); parts that keep changing (rising water) stay live.
#define SCRIPTED_SETTLE_TIME 3.0
#define SCRIPTED_REBAKE_GAP 10.0
// Hundreds of live parts (a map arriving) are very slow on a phone, and baking
// them is quick by comparison: don't wait as long.
#define SCRIPTED_CROWD 200
#define SCRIPTED_CROWD_SETTLE 0.7
#define SCRIPTED_CROWD_GAP 2.0
static std::vector<Part*> gameScriptedParts;
static double gameLastRebake = -1e9;

// Scripts changed the static world: bake it again (render and collision).
static void gameRebuildStatic() {
    gameFreeBuffers();
    collideQuiet = batchQuiet = true;
    collideBuild(gameWorld);
    physicsSyncParts();
    batchBuild(gameWorld);
    collideQuiet = batchQuiet = false;
}

// A script changed the sun or the ambient light (the server doesn't draw it)
static void gameLightingChanged(LightingNode *l) {
    gameLighting = *l;
    gameLighting.children.clear();
}

static void gameTeleportCharacter(double x, double y, double z) {
    player.seat = nullptr;
    player.standingOn = nullptr;
    player.ride = v3(0, 0, 0);
    player.pos = v3((float)x, (float)y - CHAR_TORSO_HEIGHT, (float)z);
    player.vel = v3(0, 0, 0);
}

static void markSimulated(Node *n) {
    if (Part *p = dynamic_cast<Part*>(n)) p->simulated = true;     // never baked into the static world
    for (size_t i = 0; i < n->children.size(); i++) markSimulated(n->children[i]);
}

static void gameMakeScripted(Node *n) {
    if (std::find(gameCharacters.begin(), gameCharacters.end(), n) != gameCharacters.end()) return;
    if (Part *p = dynamic_cast<Part*>(n)) {
        p->scriptChangedAt = scripts.time;
        if (!p->scriptDynamic && !p->simulated) {       // physics parts are already live
            p->scriptDynamic = true;
            p->simulated = true;                        // the static bake skips it from now on
            batchHidePart(p);
            collideRemovePart(p);
            gameScriptedParts.push_back(p);
        }
    }
    for (size_t i = 0; i < n->children.size(); i++) gameMakeScripted(n->children[i]);
}

static void gameScriptChanged(Node *n) {
    gameMakeScripted(n);
}

static bool gameInWorld(Node *n) {
    for (; n; n = n->parent) if (n == gameWorld) return true;
    return false;
}

// Every frame: collision shapes for the scripted parts; bake them back once settled.
static void gameUpdateScriptedParts() {
    collideWorld.scripted.clear();
    // Parts scripts took out of Workspace (lightning bolts, old maps) leave the list.
    for (size_t i = 0; i < gameScriptedParts.size();) {
        if (!gameInWorld(gameScriptedParts[i])) {
            gameScriptedParts[i]->scriptDynamic = false;
            gameScriptedParts[i]->simulated = false;
            gameScriptedParts[i] = gameScriptedParts.back();
            gameScriptedParts.pop_back();
        } else {
            i++;
        }
    }
    if (gameScriptedParts.empty()) return;
    bool crowd = gameScriptedParts.size() > SCRIPTED_CROWD;
    double settle = crowd ? SCRIPTED_CROWD_SETTLE : SCRIPTED_SETTLE_TIME;
    if (scripts.time - gameLastRebake >= (crowd ? SCRIPTED_CROWD_GAP : SCRIPTED_REBAKE_GAP)) {
        // Bake back the parts scripts have stopped changing
        size_t settled = 0;
        for (size_t i = 0; i < gameScriptedParts.size(); i++)
            if (scripts.time - gameScriptedParts[i]->scriptChangedAt >= settle) settled++;
        if (settled > (crowd ? SCRIPTED_CROWD / 2 : 0)) {
            double t0 = platformTime();
            std::vector<Part*> still;
            for (size_t i = 0; i < gameScriptedParts.size(); i++) {
                Part *p = gameScriptedParts[i];
                if (scripts.time - p->scriptChangedAt >= settle) {
                    p->scriptDynamic = false;
                    p->simulated = false;
                } else {
                    still.push_back(p);
                }
            }
            gameScriptedParts.swap(still);
            gameRebuildStatic();
            gameLastRebake = scripts.time;
            print_message("Scripts settled: %d parts baked back in %.0f ms, %d still live\n", (int)settled,
                          (platformTime() - t0) * 1000, (int)gameScriptedParts.size());
        }
    }
    for (size_t i = 0; i < gameScriptedParts.size(); i++) {
        Part *p = gameScriptedParts[i];
        if (!p->canCollide || p->transparency >= 1.0f) continue;
        CollideShape sh;
        collideShapeFromPart(sh, p, p->cf);
        collideWorld.scripted.push_back(sh);
    }
}

// ---- changes to the world's structure (scripts and building tools) ------------

static std::vector<Part*> gameRemoved, gameSeeds, gameFresh;
static bool gameStructDirty = false;
// Scripts can change joints every frame (disasters): act on them at most this often.
#ifdef OB_GLES
#define STRUCTURE_GAP 0.2
#else
#define STRUCTURE_GAP 0.1
#endif
static double gameLastStructure = -1e9;

static void gameCollectBodyParts(Node *n, std::vector<Part*> &out) {
    if (std::find(gameCharacters.begin(), gameCharacters.end(), n) != gameCharacters.end()) return;    // characters are not part of the physics
    if (Part *p = dynamic_cast<Part*>(n)) out.push_back(p);
    for (size_t i = 0; i < n->children.size(); i++) gameCollectBodyParts(n->children[i], out);
}

// Note a change; gameApplyStructure() acts on them all together once a frame.
static void gameStructureChanged(Node *n, int change) {
    if (change != STRUCT_REMOVED && gameInCharacter(n)) return;
    std::vector<Part*> parts;
    gameCollectBodyParts(n, parts);
    if (parts.empty()) return;
    bool any = false;
    for (size_t i = 0; i < parts.size(); i++) {
        Part *p = parts[i];
        switch (change) {
            case STRUCT_ADDED:      // clones copy these from where they came from
                p->simulated = p->scriptDynamic = false;
                gameFresh.push_back(p);
                break;
            case STRUCT_REMOVED:    gameRemoved.push_back(p); break;
            case STRUCT_MAKE_JOINTS: gameFresh.push_back(p); break;
            case STRUCT_BREAK_JOINTS:
                if (!physics.joints.count(p) || physics.joints[p].empty()) continue;    // nothing to break
                physicsBreakJoints(p, gameSeeds);
                gameSeeds.push_back(p);
                break;
            default:
                if (!p->anchored) gameFresh.push_back(p);     // moved: joins what it touches now
                gameSeeds.push_back(p);
                break;
        }
        any = true;
    }
    if (any) gameStructDirty = true;
}

// A part starts being moved by the physics.
static void gameMakeMoving(Part *p) {
    if (p->scriptDynamic) {
        p->scriptDynamic = false;
        gameScriptedParts.erase(std::remove(gameScriptedParts.begin(), gameScriptedParts.end(), p), gameScriptedParts.end());
    }
    batchHidePart(p);
    collideRemovePart(p);
    p->simulated = true;
}

// A part that was moving comes to a stop for good (anchored).
static void gameMakeStill(Part *p) {
    p->simulated = false;
    p->velocity.x = p->velocity.y = p->velocity.z = 0;
    gameMakeScripted(p);        // drawn live until the next rebake
}

static void gameApplyStructure() {
    if (!gameStructDirty) return;
    gameStructDirty = false;
    std::vector<Part*> removed, fresh, seeds;
    removed.swap(gameRemoved); fresh.swap(gameFresh); seeds.swap(gameSeeds);

    // Removed and put back in the same frame counts as there
    std::vector<Part*> gone, added;
    for (size_t i = 0; i < removed.size(); i++) if (!gameInWorld(removed[i])) gone.push_back(removed[i]);
    for (size_t i = 0; i < fresh.size(); i++) if (gameInWorld(fresh[i])) added.push_back(fresh[i]);
    std::sort(added.begin(), added.end());
    added.erase(std::unique(added.begin(), added.end()), added.end());
    for (size_t i = 0; i < gone.size(); i++) gone[i]->simulated = gone[i]->scriptDynamic = false;
    for (size_t i = 0; i < gone.size(); i++)
        gameScriptedParts.erase(std::remove(gameScriptedParts.begin(), gameScriptedParts.end(), gone[i]), gameScriptedParts.end());

    std::vector<Part*> all;
    if (!added.empty()) gameCollectBodyParts(gameWorld, all);
    // Faces hidden against a removed part show again: draw its neighbours live
    for (size_t i = 0; i < gone.size(); i++) {
        collideRemovePart(gone[i]);
        batchHidePart(gone[i]);
        std::vector<Part*> &near = physics.joints[gone[i]];
        for (size_t k = 0; k < near.size(); k++)
            if (!near[k]->simulated && gameInWorld(near[k])) gameMakeScripted(near[k]);
    }
    double t0 = platformTime();
    physicsRestructure(all, gone, seeds, added, gameInWorld, gameMakeMoving, gameMakeStill);
    physicsSyncParts();
    gameMovingParts.clear();
    for (size_t i = 0; i < physics.bodies.size(); i++)
        for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
            gameMovingParts.push_back(physics.bodies[i].parts[k].part);
    double ms = (platformTime() - t0) * 1000;
    if (ms > 8 || scriptLogDirty)
        print_message("Physics: rebuilt in %.1f ms (%d removed, %d added), %d moving bodies\n", ms, (int)gone.size(),
                      (int)added.size(), (int)physics.bodies.size());
}

// The 2007 character's Health script: one percent of the maximum back each second.
static void gameRegenerate(HumanoidNode *h, float &timer, float dt) {
    if ((timer += dt) < 1) return;
    float s = timer;
    timer = 0;
    if (!h || h->health <= 0 || h->health >= h->maxHealth) return;
    float health = h->health + 0.01f * s * h->maxHealth;
    h->health = health * 1.05f < h->maxHealth ? health : h->maxHealth;
}

static void (*gameExplodeOthers)(V3 at, float radius) = nullptr;      // the server's players
static void (*gameExploded)(V3 at, float radius) = nullptr;           // to show or tell of it

enum GameTool { TOOL_NONE, TOOL_HAMMER, TOOL_CLONE, TOOL_MOVE };

#ifdef OB_SCRIPTS
#include "npc.h"
#include "tools.h"
#endif

// An Explosion: breaks joints and throws loose parts, and kills characters in range.
static void gameExplode(ExplosionNode *e) {
    V3 at = v3(e->pos[0], e->pos[1], e->pos[2]);
    float r = e->radius;
    std::vector<Part*> all, thrown;
    gameCollectBodyParts(gameWorld, all);
    for (size_t i = 0; i < all.size(); i++) {
        Part *p = all[i];
        V3 d = v3sub(v3(p->cf.X, p->cf.Y, p->cf.Z), at);
        if (v3len(d) > r + fminf(fabsf(p->scale.x), fabsf(p->scale.z)) * 0.5f) continue;
        physicsBreakJoints(p, gameSeeds);
        gameSeeds.push_back(p);
#ifdef OB_SCRIPTS
        fireEventHit(e, p, v3len(d));
#endif
        if (!p->anchored) { p->pushed = 60; thrown.push_back(p); }
        gameStructDirty = true;
    }
    gameApplyStructure();
    for (size_t i = 0; i < thrown.size(); i++) {
        Body *b = physicsBodyOf(thrown[i]);
        if (!b) continue;
        V3 away = v3norm(v3sub(v3(thrown[i]->cf.X, thrown[i]->cf.Y, thrown[i]->cf.Z), at));
        b->vel = v3add(b->vel, v3mul(away, 50.0f * fminf(e->pressure / 500000.0f, 4.0f)));
        b->vel.y += 20;
        b->asleep = false;
    }
    V3 body = v3sub(v3(player.pos.x, player.pos.y + CHAR_TORSO_HEIGHT, player.pos.z), at);
    if (gameHumanoid && player.forcefield <= 0 && v3len(body) < r && gameHumanoid->health > 0) {
        gameHumanoid->health = 0;
        fireEvent(gameHumanoid, EV_DIED, nullptr);
    }
#ifdef OB_SCRIPTS
    for (size_t i = 0; i < gameWalkers.size(); i++) {      // characters in range die
        Part *t = gameWalkers[i]->parent ? findPartNamed(gameWalkers[i]->parent, "Torso") : nullptr;
        if (t && v3len(v3sub(v3(t->cf.X, t->cf.Y, t->cf.Z), at)) < r) gameWalkers[i]->health = 0;
    }
#endif
    if (gameExplodeOthers) gameExplodeOthers(at, r);
    if (gameExploded) gameExploded(at, r);
}

// What StarterGui holds, copied into a player's PlayerGui (starting its scripts).
static void gameGiveGui(Node *player) {
    Node *starter = findChildOfType(scripts.game, "StarterGui"), *holder = findChildNamed(player, "PlayerGui");
    for (size_t i = 0; starter && holder && i < starter->children.size(); i++) {
        Node *copy = cloneTree(starter->children[i]);
        copy->parent = nullptr;
        setParent(copy, holder);
    }
}

// Players service, the local player and its character model, then the scripts.
static void gameStartScripts(Node *dataModel, Node *characterModel) {
    Node *players = findChildOfType(dataModel, "Players");
    if (!players) {
        players = new Node;
        snprintf(players->name, sizeof(players->name), "Players");
        snprintf(players->type, sizeof(players->type), "Players");
        players->parent = nullptr;
        players->SetParent(dataModel);
    }
    gameCharacters.clear();
    gameRemoved.clear(); gameSeeds.clear(); gameFresh.clear();
    gameStructDirty = false;
    gameLastStructure = -1e9;
    gameTouchingBefore.clear();
#ifdef OB_SERVER
    (void)characterModel;
    if (!findChildOfType(dataModel, "Players")) {
        Node *players = new Node;
        snprintf(players->name, sizeof(players->name), "Players");
        snprintf(players->type, sizeof(players->type), "Players");
        players->parent = nullptr;
        players->SetParent(dataModel);
    }
    scriptInit(dataModel, gameWorld);
    scriptOnPartsChanged = gameScriptChanged;
    scriptOnStructure = gameStructureChanged;
    scriptOnExplosion = gameExplode;
    scriptOnLighting = gameLightingChanged;
    scriptOnWalk = gameWalk;
    gameHeld.clear();
    guiAddTools = gameToolbar;
    gameWalkers.clear();
    gameFallen.clear();
    scriptRunAll();
}
#else
    PlayerNode *pl = new PlayerNode;
    snprintf(pl->name, sizeof(pl->name), "%s", gamePlayerName);
    snprintf(pl->type, sizeof(pl->type), "Player");
    pl->parent = nullptr;
    const char *holders[2] = {"Backpack", "PlayerGui"};
    for (int i = 0; i < 2; i++) {
        Node *h = new Node;
        snprintf(h->name, sizeof(h->name), "%s", holders[i]);
        snprintf(h->type, sizeof(h->type), "%s", holders[i]);
        h->parent = nullptr;
        h->SetParent(pl);
    }

    Node *model = characterModel ? cloneTree(characterModel) : new Node;
    // The character file is a whole model file: use its Model if it has one
    if (characterModel && model->children.size() == 1 && !dynamic_cast<Part*>(model->children[0])) {
        Node *inner = model->children[0];
        inner->Reparent(nullptr);
        delete model;
        model = inner;
    }
    snprintf(model->name, sizeof(model->name), "%s", gamePlayerName);
    snprintf(model->type, sizeof(model->type), "Model");
    markSimulated(model);
    gameHumanoid = dynamic_cast<HumanoidNode*>(findChildOfType(model, "Humanoid"));
    if (!gameHumanoid) {
        gameHumanoid = new HumanoidNode;
        snprintf(gameHumanoid->name, sizeof(gameHumanoid->name), "Humanoid");
        snprintf(gameHumanoid->type, sizeof(gameHumanoid->type), "Humanoid");
        gameHumanoid->parent = nullptr;
        gameHumanoid->SetParent(model);
    }
    model->parent = nullptr;
    model->SetParent(gameWorld);
    pl->character = model;
    gameLocalPlayer = pl;
    gameCharacterModel = model;
    gameCharacters.push_back(model);
    scriptCharacter = model;
    gamePosedTorso = nullptr;
    scriptTeleportCharacter = gameTeleportCharacter;

    scriptInit(dataModel, gameWorld);
    scriptOnPartsChanged = gameScriptChanged;
    scriptOnStructure = gameStructureChanged;
    scriptOnExplosion = gameExplode;
    scriptOnLighting = gameLightingChanged;
    scriptOnWalk = gameWalk;
    gameHeld.clear();
    guiAddTools = gameToolbar;
    gameWalkers.clear();
    gameFallen.clear();
    if (!gameRemote) scriptRunAll();            // online, the server runs them
    pl->SetParent(players);                     // after the scripts started, as in 2007 solo play
    fireEvent(players, EV_CHILD_ADDED, pl);
    fireEvent(players, EV_PLAYER_ADDED, pl);
    gameLocalPlayer = pl;
    if (!gameRemote) { gameGiveGui(pl); gameGiveTools(pl); }
}
#endif

// Touched events, death and respawn, script time, and world rebuilds.
#ifndef OB_SERVER
// The character's parts in the Workspace go where the player is, so that
// scripts see where it stands and how fast it moves.
// The torso as last posed: a script that has since moved or pushed it (in a
// step, or answering a click) moves or pushes the player.
static CFrame gamePosedAt;
static V3 gamePosedVel;

static void gameReadCharacter() {
    Part *torso = gameCharacterModel ? dynamic_cast<Part*>(findChildNamed(gameCharacterModel, "Torso")) : nullptr;
    if (!torso || torso != gamePosedTorso) return;
    V3 moved = v3(torso->cf.X - gamePosedAt.X, torso->cf.Y - gamePosedAt.Y, torso->cf.Z - gamePosedAt.Z);
    V3 vel = v3(torso->velocity.x, torso->velocity.y, torso->velocity.z);
    if (v3len(moved) > 0.5f) gameTeleportCharacter(torso->cf.X, torso->cf.Y, torso->cf.Z);
    else if (v3len(v3sub(vel, gamePosedVel)) > 1.0f) player.vel = vel;
    gamePosedTorso = nullptr;       // taken into account
}

static void gamePoseCharacter() {
    gamePosedTorso = nullptr;
    for (int i = 0; gameCharacterModel && i < 6; i++)
        if (Part *q = dynamic_cast<Part*>(findChildNamed(gameCharacterModel, gameBody[i].name))) {
            gamePosePart(q, i, player.pos, player.yaw);
            q->velocity.x = player.vel.x; q->velocity.y = player.vel.y; q->velocity.z = player.vel.z;
            if (!strcmp(gameBody[i].name, "Torso")) { gamePosedTorso = q; gamePosedAt = q->cf; gamePosedVel = player.vel; }
        }
}

static void gameScriptUpdate(float dt) {
    if (!scripts.L) return;
    Part *hit = gameCharacterModel ? dynamic_cast<Part*>(findChildNamed(gameCharacterModel, "Left Leg")) : nullptr;
    if (!hit && gameCharacterModel) hit = dynamic_cast<Part*>(findChildNamed(gameCharacterModel, "Torso"));
    for (size_t i = 0; i < characterTouching.size(); i++) {
        Part *p = characterTouching[i];
        if (std::find(gameTouchingBefore.begin(), gameTouchingBefore.end(), p) == gameTouchingBefore.end())
            fireEvent(p, EV_TOUCHED, hit);
    }
    gameTouchingBefore = characterTouching;

    // What a script did since last time, then show the scripts where the player is
    gameReadCharacter();
    gamePoseCharacter();
    double s0 = platformTime();
    scriptStep(dt);
    gameReadCharacter();
    gamePoseCharacter();
    if (gameStructDirty && scripts.time - gameLastStructure >= STRUCTURE_GAP) {
        gameLastStructure = scripts.time;
        gameApplyStructure();
    }
    player.walkSpeed = gameHumanoid ? gameHumanoid->walkSpeed : CHAR_WALK_SPEED;
    if (scriptLogDirty) {
        double ms = (platformTime() - s0) * 1000;
        if (ms > 8) print_message("Scripts: slow step %.1f ms\n", ms);
    }

    if (player.fell && !gameRemote) {
        if (!gameHumanoid) characterSpawn(gameWorld);
        else if (gameHumanoid->health > 0) {
            gameHumanoid->health = 0;
            fireEvent(gameHumanoid, EV_DIED, nullptr);
        }
    }
    if (!gameRemote) gameRegenerate(gameHumanoid, gameRegenTimer, dt);
    if (!gameRemote && gameHumanoid && gameHumanoid->health <= 0) {
        if ((gameRespawnTimer += dt) >= 5.0f) {         // 2007: respawn about five seconds after dying
            gameRespawnTimer = 0;
            gameHumanoid->health = gameHumanoid->maxHealth;
            characterSpawn(gameWorld);
            if (gameLocalPlayer) gameGiveTools(gameLocalPlayer);
        }
    }

    if (player.seat && !gameInWorld(player.seat)) player.seat = nullptr;     // its map is gone
    if (!gameRemote) gameUpdateWalkers(dt);
    if (!gameRemote && gameLocalPlayer) gamePoseHeld(gameLocalPlayer, player.pos, player.yaw, dt);
    gameUpdateScriptedParts();
}
#endif

#ifndef OB_SERVER
// The local player's PlayerGui (solo play; online the server sends it)
static Node *gamePlayerGui() {
    return scripts.L && gameLocalPlayer ? findChildNamed(gameLocalPlayer, "PlayerGui") : nullptr;
}

// Reset: the character dies and comes back, as in Roblox.
static void gameKillCharacter() {
    if (!gameHumanoid || gameHumanoid->health <= 0) { if (!gameHumanoid) characterSpawn(gameWorld); return; }
    gameHumanoid->health = 0;
    fireEvent(gameHumanoid, EV_DIED, nullptr);
}
#endif

// ---- building tools (the 2006 HopperBins) --------------------------------------

static Part *gameHeldPart = nullptr;        // picked up by the move tool

static void gameFindTools(Node *n, std::vector<int> &out) {
    if (HopperNode *h = dynamic_cast<HopperNode*>(n)) {
        int t = h->command == "Hammer" ? TOOL_HAMMER : h->command == "Clone" ? TOOL_CLONE :
                (h->command == "GameTool" || h->command == "Grab") ? TOOL_MOVE : TOOL_NONE;
        if (t != TOOL_NONE && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    for (size_t i = 0; i < n->children.size(); i++) gameFindTools(n->children[i], out);
}

// The first part along a ray, with the distance to it.
static Part *gamePickPart(V3 o, V3 dir, float *dist) {
    Part *best = nullptr;
    float bestT = 1000.0f;
    const std::vector<CollideShape> *lists[3] = {&collideWorld.shapes, &collideWorld.dynamic, &collideWorld.scripted};
    for (int l = 0; l < 3; l++) {
        for (size_t i = 0; i < lists[l]->size(); i++) {
            const CollideShape &s = (*lists[l])[i];
            if (!s.part || s.part->transparency >= 1.0f || s.part == gameHeldPart) continue;
            float t = collideRayShape(s, o, dir, bestT);
            if (t >= 0 && t < bestT) { bestT = t; best = s.part; }
        }
    }
    if (dist) *dist = bestT;
    return best;
}

// Use a tool on what is under a ray from the camera.
static void gameUseTool(int tool, V3 o, V3 dir) {
    if (!gameWorld) return;
    float t;
    Part *p = gamePickPart(o, dir, &t);
    if (!p) return;
    if (tool == TOOL_MOVE && gameHeldPart) {
        // Put the held part down on the surface that was tapped, on the stud grid
        Part *held = gameHeldPart;
        gameHeldPart = nullptr;
        if (!gameInWorld(held)) return;
        float lo[3], hi[3];
        partBounds(held, lo, hi);
        V3 at = v3add(o, v3mul(dir, t));
        held->cf.X = roundf(at.x - dir.x * 0.05f);
        held->cf.Z = roundf(at.z - dir.z * 0.05f);
        float top = at.y;
        float tlo[3], thi[3];
        partBounds(p, tlo, thi);
        if (at.y > thi[1] - 0.15f) top = thi[1] - 0.05f;       // landed on its top
        held->cf.Y = top + (hi[1] - lo[1]) * 0.5f - 0.05f;
        held->velocity.x = held->velocity.y = held->velocity.z = 0;
        markDirty(held, "Move");
        gameStructureChanged(held, STRUCT_CHANGED);
        gameFresh.push_back(held);
    } else {
        if (p->locked || gameInCharacter(p)) return;
        if (tool == TOOL_HAMMER) {
            setParent(p, nullptr);
        } else if (tool == TOOL_CLONE) {
            Part *c = static_cast<Part*>(cloneTree(p));
            float lo[3], hi[3];
            partBounds(p, lo, hi);
            c->cf.Y += hi[1] - lo[1] - 0.1f;
            setParent(c, p->parent);
        } else if (tool == TOOL_MOVE) {
            gameHeldPart = p;
        }
    }
    gameApplyStructure();
}
#endif

// Free everything gameInit() built, and the place itself.
static void gameUnload(Node *dataModel) {
#ifdef OB_SCRIPTS
    scriptShutdown();
    gameScriptedParts.clear();
    gameHeldPart = nullptr;
    gameRemoved.clear(); gameSeeds.clear(); gameFresh.clear();
    gameCharacterModel = nullptr;
    gameHumanoid = nullptr;
    gameLocalPlayer = nullptr;
#endif
    gameCharacters.clear();
    gameRemote = false;
    gameFreeBuffers();
    float drawDistance = batchWorld.drawDistance;
    batchWorld = BatchWorld();
    batchWorld.drawDistance = drawDistance;
    physics = PhysicsWorld();
    collideWorld = CollideWorld();
    gameMovingParts.clear();
    player.active = false;
    gameWorld = nullptr;
    if (dataModel) deleteTree(dataModel);
}

#ifndef OB_SERVER
static void gameUpdate(Node *dataModel, float moveX, float moveZ, bool jumpHeld,
                       float camYawDelta, float camPitchDelta, float zoomDelta, float dt) {
    physicsFocus = player.pos;
    physicsUpdate(dt);
    (void)dataModel;
    bool dead = false;
#ifdef OB_SCRIPTS
    dead = gameHumanoid && gameHumanoid->health <= 0;
#endif
    if (dead) { moveX = moveZ = 0; jumpHeld = false; }
#if defined(OB_SCRIPTS) && !defined(OB_SERVER)
    gameReadCharacter();            // (a click's handlers may have moved the torso)
#endif
    characterUpdate(gameWorld, moveX, moveZ, jumpHeld, dt);
#ifdef OB_SCRIPTS
    gameScriptUpdate(dt);
#endif
    characterCamera(camYawDelta, camPitchDelta, zoomDelta);
}

// Call with the camera already applied to the modelview matrix.
static void gameRender() {
    float eye[3] = {player.camEye.x, player.camEye.y, player.camEye.z};
    gameApplyLights();
#ifdef OB_SCRIPTS
    lightsApply(gameWorld, player.camEye);
#endif
    batchDrawOpaque(eye);
    drawPartsBatched(gameMovingParts);
#ifdef OB_SCRIPTS
    drawPartsBatched(gameScriptedParts);
#endif
    if (renderSky) skyDraw(eye);    // only where nothing opaque was drawn
    if (!gameHideCharacter) characterRender();
    if (gameDrawOthers) gameDrawOthers();
#ifdef OB_SCRIPTS
    lightsPools();
#endif
    batchDrawTransparent();
    if (gameDrawEffects) gameDrawEffects();
}

#endif

#endif // _GAME_H_
