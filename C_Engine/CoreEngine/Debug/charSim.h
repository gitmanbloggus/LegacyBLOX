// Debug: run the character headless with scripted input and print its state.
// OB_CHARSIM=1 ./main place.rbxl
// Script (60 Hz): stand 1 s, walk forward 2 s, jump while walking, turn the
// camera 90 degrees and walk 2 s, then stand 1 s.
#include <stdlib.h>
static void charSimIfAsked(Node *dataModel) {
    if (!getenv("OB_CHARSIM")) return;
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f <= 6 * 60; f++) {
        float t = f * dt;
        float moveZ = (t >= 1 && t < 5) ? -1.0f : 0.0f;   // forward
        bool jumpKey = (t >= 2.0f && t < 2.05f);
        float yawDelta = (t >= 3 && t < 3 + dt) ? 90.0f : 0.0f;
        characterCamera(yawDelta, 0, 0);
        characterUpdate(dataModel, 0, moveZ, jumpKey, dt);
        if (f % 15 == 0)
            printf("t=%.2f pos=(%.2f, %.2f, %.2f) vel=(%.1f, %.1f, %.1f) grounded=%d ff=%.1f yaw=%.0f\n",
                t, player.pos.x, player.pos.y, player.pos.z, player.vel.x, player.vel.y, player.vel.z,
                player.grounded, player.forcefield, player.yaw);
    }
    exit(0);
}
