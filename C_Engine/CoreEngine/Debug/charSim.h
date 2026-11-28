// Debug: run the character headless with scripted input and print its state.
// OB_CHARSIM=1 ./main place.rbxl
// Script (60 Hz): stand 1 s, walk forward 2 s, jump while walking, turn the
// camera 90 degrees and walk 2 s, then stand 1 s.
#include <stdlib.h>
#include <time.h>
static void charSimIfAsked(Node *dataModel) {
    if (!getenv("OB_CHARSIM")) return;
    const float dt = 1.0f / 60.0f;
    double simMs = 0;
    for (int f = 0; f <= 6 * 60; f++) {
        float t = f * dt;
        float moveZ = (t >= 1 && t < 5) ? -1.0f : 0.0f;   // forward
        bool jumpKey = (t >= 2.0f && t < 2.05f);
        float yawDelta = (t >= 3 && t < 3 + dt) ? 90.0f : 0.0f;
        clock_t c0 = clock();
        gameUpdate(dataModel, 0, moveZ, jumpKey, yawDelta, 0, 0, dt);
        simMs += (clock() - c0) * 1000.0 / CLOCKS_PER_SEC;
        if (f % 15 == 0)
            printf("t=%.2f pos=(%.2f, %.2f, %.2f) vel=(%.1f, %.1f, %.1f) grounded=%d ff=%.1f yaw=%.0f awake=%d cam=%.1f\n",
                t, player.pos.x, player.pos.y, player.pos.z, player.vel.x, player.vel.y, player.vel.z,
                player.grounded, player.forcefield, player.yaw, physicsAwakeCount(),
                v3len(v3sub(player.camEye, player.camTarget)));
    }
    for (size_t i = 0; i < physics.bodies.size(); i++) {          // bodies still awake at the end
        Body &b = physics.bodies[i];
        if (b.removed || b.asleep) continue;
        printf("awake %zu parts=%zu pos=(%.1f,%.1f,%.1f) v=%.2f w=%.2f sz=%.1fx%.1fx%.1f sh=%d\n", i, b.parts.size(),
            b.pos.x, b.pos.y, b.pos.z, v3len(b.vel), v3len(b.angVel),
            b.parts[0].part->scale.x, b.parts[0].part->scale.y, b.parts[0].part->scale.z, b.parts[0].part->shape);
    }
    printf("average update: %.3f ms per frame\n", simMs / (6 * 60 + 1));
    exit(0);
}
