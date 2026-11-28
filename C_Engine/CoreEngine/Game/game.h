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

static void gameInit(Node *dataModel, Node *characterModel) {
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
    batchDrawWorld(eye);
    drawPartsBatched(gameMovingParts);
    characterRender();
}

#endif // _GAME_H_
