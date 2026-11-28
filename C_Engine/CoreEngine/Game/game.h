/*
    OpenBLOX game loop glue: builds the physics, collision and render data for
    a loaded place, spawns the character, and runs a frame.
*/

#ifndef _GAME_H_
#define _GAME_H_

#include "shapes.h"
#include "collide.h"
#include "physics.h"
#include "../Render/batch.h"
#include "character.h"
#ifdef OB_SCRIPTS
#include "../Script/script.h"
#endif

static std::vector<Part*> gameMovingParts;
static LightingNode gameLighting;      // copied from the place's Lighting (defaults if none)

static LightingNode *findLighting(Node *n) {
    if (LightingNode *l = dynamic_cast<LightingNode*>(n)) return l;
    for (size_t i = 0; i < n->children.size(); i++)
        if (LightingNode *l = findLighting(n->children[i])) return l;
    return nullptr;
}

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

#ifdef OB_SCRIPTS
static void gameStartScripts(Node *dataModel, Node *characterModel);
#endif

static void gameInit(Node *dataModel, Node *characterModel) {
    gameInitContent();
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

    characterSetModel(characterModel);
    characterSpawn(gameWorld);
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

#ifdef OB_SCRIPTS
static Node *gameCharacterModel = nullptr;     // the character as an instance in Workspace (for scripts)
static HumanoidNode *gameHumanoid = nullptr;
static std::vector<Part*> gameTouchingBefore;
static float gameRespawnTimer = 0;
static float gameRebuildTimer = 0;

// Scripts changed the static world: bake it again (render and collision).
static void gameRebuildStatic() {
    gameFreeBuffers();
    collideQuiet = batchQuiet = true;
    collideBuild(gameWorld);
    physicsSyncParts();
    batchBuild(gameWorld);
    collideQuiet = batchQuiet = false;
}

static void gameTeleportCharacter(double x, double y, double z) {
    player.pos = v3((float)x, (float)y - CHAR_TORSO_HEIGHT, (float)z);
    player.vel = v3(0, 0, 0);
}

static void markSimulated(Node *n) {
    if (Part *p = dynamic_cast<Part*>(n)) p->simulated = true;     // never baked into the static world
    for (size_t i = 0; i < n->children.size(); i++) markSimulated(n->children[i]);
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
    PlayerNode *pl = new PlayerNode;
    snprintf(pl->name, sizeof(pl->name), "%s", "Player");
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
    snprintf(model->name, sizeof(model->name), "Player");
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
    gameCharacterModel = model;
    gameTouchingBefore.clear();
    scriptCharacter = model;
    scriptTeleportCharacter = gameTeleportCharacter;

    scriptInit(dataModel, gameWorld);
    scriptRunAll();
    pl->SetParent(players);                     // after the scripts started, as in 2007 solo play
    fireEvent(players, EV_CHILD_ADDED, pl);
    fireEvent(players, EV_PLAYER_ADDED, pl);
    scriptWorldDirty = false;                   // the first bake happens below anyway
}

// Touched events, death and respawn, script time, and world rebuilds.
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

    scriptStep(dt);

    if (gameHumanoid && gameHumanoid->health <= 0) {
        if ((gameRespawnTimer += dt) >= 5.0f) {         // 2007: respawn about five seconds after dying
            gameRespawnTimer = 0;
            gameHumanoid->health = gameHumanoid->maxHealth;
            characterSpawn(gameWorld);
        }
    }

    if (scriptWorldDirty && (gameRebuildTimer += dt) >= 0.25f) {
        gameRebuildTimer = 0;
        scriptWorldDirty = false;
        gameRebuildStatic();
    }
}
#endif

// Free everything gameInit() built, and the place itself.
static void gameUnload(Node *dataModel) {
#ifdef OB_SCRIPTS
    scriptShutdown();
    gameCharacterModel = nullptr;
    gameHumanoid = nullptr;
#endif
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
    batchDrawOpaque(eye);
    drawPartsBatched(gameMovingParts);
    if (renderSky) skyDraw(eye);    // only where nothing opaque was drawn
    characterRender();
    batchDrawTransparent();
}

#endif // _GAME_H_
