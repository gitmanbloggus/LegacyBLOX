#include <stdio.h>

#include "./importantIncludes.h"
#include "./CoreEngine/Debug/dumpTree.h"
#ifdef OB_CHARACTER
    #include "./CoreEngine/Game/character.h"
    #include "./CoreEngine/Debug/charSim.h"
#endif
Node *dataModel, *characterModel;

int main(int argc, char *argv[])
{
    // Enable printing debug info
    enableDebugConsole(1);
    systemStart();

    if (startEngine) {
        print_message("Start engine done, now loading data.\n");
        currentLanguageCode=0;

        // Print hello and platform
        print_message("%s: %s\n%s: %s\n",
                strings_debug[STRING_CURRENT_LANGUAGE][currentLanguageCode], locale_names[currentLanguageCode],
                strings_debug[STRING_CURRENT_PLATFORM][currentLanguageCode], strings_platform[platformNameLoc][currentLanguageCode]);
        
        print_message("Start to load.\n");

        if ( 1/*platSingleApp*/) {
            print_message("Loading...\n");
            loadFiles(&dataModel, &characterModel, argc, argv);
            print_message("Done.\n");
            obDumpIfAsked(dataModel);
        }

        #ifdef OB_CHARACTER
            collideBuild(dataModel);
            characterSetModel(characterModel);
            characterSpawn(dataModel);
            charSimIfAsked(dataModel);
        #endif

        initOpenGL();
        perspectiveModeGL();

        while(isGameRunning) {
            processInput();
            #ifdef OB_CHARACTER
                if (!freecam) {
                    characterUpdate(dataModel, horizontal_axis, vertical_axis, jump, deltaTime);
                    characterCamera((look_horizontal_axis * 120.0f * deltaTime) + mouse_look_x,
                                    (look_vertical_axis * 90.0f * deltaTime) + mouse_look_y,
                                    zoom_axis * 30.0f * deltaTime);
                }
            #endif
            gameRenderLoop();
            TPE_worldStep(&world);

            deltaTime = deltaTimeCalc();
        }

        return 0;
    } else {
        print_message("ERROR, ENGINE KILLED.\n\nIf you need help, look at:\n\nhttps://github.com/EGAMatsu/OpenBLOX/blob/main/README.md\n\nfor help, else join the discord:\nWf2bbU5z5J");
        while(1) {
            // Do nothing.
        }
    }
}

float test = 0;
void gameRenderLoop() {
    setupLighting();
    start3DFrame();
        test += 45*deltaTime;
        test = fmod(test, 360);
        /*scale_rotate_translate(1,1,1, -90,180,0, 0,0,0);
        scale_rotate_translate(1,1,1, 0,0,0, camera_x,camera_y,camera_z);*/
        #ifdef OB_CHARACTER
        if (!freecam) {
            // The projection already turns 180 degrees about Y (it looks down +Z),
            // so undo that before a standard look-at.
            glRotatef(180, 0, 1, 0);
            gluLookAt(player.camEye.x, player.camEye.y, player.camEye.z,
                      player.camTarget.x, player.camTarget.y, player.camTarget.z,
                      0, 1, 0);
            renderWorld(dataModel);
            characterRender();
        } else
        #endif
        {
            scale_rotate_translate(1,1,1, camera_rx, camera_ry, 0, 0,0,0);
            scale_rotate_translate(1,1,1, 0, 0, 0, camera_x,camera_y,camera_z);
            renderWorld(dataModel);
        }
    endFrame();
}
