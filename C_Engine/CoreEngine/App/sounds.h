/*
    When the game makes a noise: the 2007 character's sounds (its "Sound"
    script), the interface, tools and joining.
*/

#ifndef _SOUNDS_H_
#define _SOUNDS_H_

#define SOUND_PATH "rbxasset://sounds/"
// Voices the game replaces or stops by name (script sounds use numbers below these)
#define SOUND_KEY_RUN   0xF0000001u
#define SOUND_KEY_FALL  0xF0000002u
#define SOUND_KEY_UI    0xF0000003u

static struct {
    bool wasGrounded = true, running = false, wasDead = false;
    float airTime = 0;
} soundState;

static void soundsReset() {
    audioStopAll();
    soundState.wasGrounded = true;
    soundState.running = soundState.wasDead = false;
    soundState.airTime = 0;
}

static void soundClick() { audioPlay(SOUND_PATH "clickfast.wav", 0.5f, false, SOUND_KEY_UI); }

// Once a frame in the game: footsteps, jumping, falling, dying.
static void soundsCharacter(float dt, bool dead, bool moving) {
    if (dead) {
        if (!soundState.wasDead) {
            audioStop(SOUND_KEY_RUN);
            audioStop(SOUND_KEY_FALL);
            audioPlay(SOUND_PATH "uuhhh.wav");
        }
        soundState.wasDead = true;
        soundState.running = false;
        return;
    }
    soundState.wasDead = false;
    bool grounded = player.grounded || player.climbing;
    if (soundState.wasGrounded && !grounded && player.vel.y > 30) audioPlay(SOUND_PATH "button.wav");   // a jump
    soundState.airTime = grounded ? 0 : soundState.airTime + dt;
    if (soundState.airTime > 0.7f && soundState.airTime - dt <= 0.7f && player.vel.y < -30)
        audioPlay(SOUND_PATH "swoosh.wav", 0.8f, false, SOUND_KEY_FALL);
    if (grounded && !soundState.wasGrounded) audioStop(SOUND_KEY_FALL);
    // The ground contact flickers while walking over seams: don't restart the loop for that
    bool running = moving && soundState.airTime < 0.15f && dt > 0;
    if (running && !soundState.running) audioPlay(SOUND_PATH "bfsl-minifigfoots1.mp3", 0.7f, true, SOUND_KEY_RUN);
    if (!running && soundState.running) audioStop(SOUND_KEY_RUN);
    soundState.running = running;
    soundState.wasGrounded = grounded;
}

static void soundsTool(int tool) {
    audioPlay(tool == 1 ? SOUND_PATH "collide.wav" : tool == 2 ? SOUND_PATH "pageturn.wav" : SOUND_PATH "snap.wav");
}

static void soundsJoined() { audioPlay(SOUND_PATH "electronicpingshort.wav", 0.5f); }

#endif // _SOUNDS_H_
