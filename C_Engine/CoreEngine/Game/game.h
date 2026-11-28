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

// Needs a GL context (textures are uploaded here).
static void gameInit(Node *dataModel, Node *characterModel) {
    contentInit();
    texturesInit();
    if (LightingNode *l = dataModel ? findLighting(dataModel) : nullptr) gameLighting = *l;
    gameLighting.children.clear();

    physicsBuild(dataModel);        // marks parts of free assemblies as simulated
    collideBuild(dataModel);        // static collision skips simulated parts
    physicsSyncParts();             // dynamic collision shapes
    physicsSettleOnLoad();
    batchBuild(dataModel);          // static geometry skips simulated parts

    gameMovingParts.clear();
    for (size_t i = 0; i < physics.bodies.size(); i++)
        for (size_t k = 0; k < physics.bodies[i].parts.size(); k++)
            gameMovingParts.push_back(physics.bodies[i].parts[k].part);

    characterSetModel(characterModel);
    characterSpawn(dataModel);
    if (const char *yaw = getenv("OB_CAMYAW")) player.camYaw = atof(yaw);   // debug: starting camera angle
}

static void gameUpdate(Node *dataModel, float moveX, float moveZ, bool jumpHeld,
                       float camYawDelta, float camPitchDelta, float zoomDelta, float dt) {
    physicsUpdate(dt);
    characterUpdate(dataModel, moveX, moveZ, jumpHeld, dt);
    characterCamera(camYawDelta, camPitchDelta, zoomDelta);
}

// Call with the camera already applied to the modelview matrix.
static void gameRender() {
    float eye[3] = {player.camEye.x, player.camEye.y, player.camEye.z};
    skyDraw(eye);
    gameApplyLights();
    batchDrawWorld(eye);
    drawPartsBatched(gameMovingParts);
    characterRender();
}

#endif // _GAME_H_
