/*
    OpenBLOX PC Includes
*/

#ifndef NO_SDL
    #include <SDL/SDL.h>
#endif


#include <GL/gl.h>
#include <GL/glu.h>
#include <stdio.h>
#include <unistd.h>

#include "pc_function_debug.h"
#include "pc_function_opnGL.h"
#include "pc_function_time.h"

float maxPartDist = 256;

// The PC build has a player character (CoreEngine/Game/character.h).
#ifndef WII_BUILD
    #define OB_CHARACTER 1
#endif

char filePathForProgram[1024];
const char* platformName = "Desktop";

void systemStart()  {
    printf("Starting Engine.\n");
    platSingleApp = 0;
    startEngine = 1;

    #ifndef WII_BUILD
        if (getcwd(filePathForProgram, sizeof(filePathForProgram)) != NULL) {
            printf("Current working directory: %s\n", filePathForProgram);
        } else {
            perror("getcwd() error");
        }
        printf("Done with init startup, resuming.\n");
    #else
        wiiInit();

        if (!fatInitDefault()) {
            printf("fatInitDefault failure: terminating\n");
            startEngine = 0;
        }
        sprintf(filePathForProgram, "sd:/");
    #endif
}

bool keyboard[2048] = { false };
unsigned char key_w = 0;
unsigned char key_s = 0;
unsigned char key_a = 0;
unsigned char key_d = 0;
unsigned char key_q = 0;
unsigned char key_e = 0;


void processInput() {
    #ifndef WII_BUILD
        const Uint8 *state = SDL_GetKeyState(NULL);
        
        for (int i = 0; i < 2048; ++i) {
            keyboard[i] = state[i] ? true : false;
        }

        key_w = keyboard[SDLK_w];
        key_s = keyboard[SDLK_s];
        key_a = keyboard[SDLK_a];
        key_d = keyboard[SDLK_d];
        key_q = keyboard[SDLK_q];
        key_e = keyboard[SDLK_e];
    #else
        WPAD_ScanPads();
        u32 pressed = WPAD_ButtonsDown(0);

        key_w = ( pressed & WPAD_BUTTON_UP );
        key_s = ( pressed & WPAD_BUTTON_DOWN );
        key_a = ( pressed & WPAD_BUTTON_LEFT );
        key_d = ( pressed & WPAD_BUTTON_RIGHT );
        key_q = ( pressed & WPAD_BUTTON_B );
        key_e = ( pressed & WPAD_BUTTON_A );
    #endif

    vertical_axis = (key_s ? 1.0f : 0.0f) - (key_w ? 1.0f : 0.0f);
    horizontal_axis = (key_d ? 1.0f : 0.0f) - (key_a ? 1.0f : 0.0f);
    fly_vertical_axis = (key_q ? 1.0f : 0.0f) - (key_e ? 1.0f : 0.0f);

    #ifdef OB_CHARACTER
        // Character controls: WASD walk, Space jump, arrows or right-drag
        // orbit the camera, I/O zoom in/out, F1 toggles the debug free camera.
        static bool f1WasDown = false;
        if (keyboard[SDLK_F1] && !f1WasDown) freecam = !freecam;
        f1WasDown = keyboard[SDLK_F1];

        jump = keyboard[SDLK_SPACE];
        look_horizontal_axis = (keyboard[SDLK_RIGHT] ? 1.0f : 0.0f) - (keyboard[SDLK_LEFT] ? 1.0f : 0.0f);
        look_vertical_axis = (keyboard[SDLK_UP] ? 1.0f : 0.0f) - (keyboard[SDLK_DOWN] ? 1.0f : 0.0f);
        zoom_axis = (keyboard[SDLK_o] ? 1.0f : 0.0f) - (keyboard[SDLK_i] ? 1.0f : 0.0f);

        int mdx, mdy;
        Uint8 buttons = SDL_GetRelativeMouseState(&mdx, &mdy);
        if (buttons & SDL_BUTTON(SDL_BUTTON_RIGHT)) {
            mouse_look_x = mdx * 0.4f;
            mouse_look_y = mdy * 0.4f;
        } else {
            mouse_look_x = mouse_look_y = 0;
        }
        if (!freecam) return;
    #endif

    camera_x += (horizontal_axis*64) * deltaTime;
    camera_y += (fly_vertical_axis*64) * deltaTime;
    camera_z += (vertical_axis*64) * deltaTime;
}
