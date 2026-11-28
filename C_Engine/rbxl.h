// Place/model loader
// - XML (.rbxl/.rbxm) is read by the streaming loader in rbxl_xmlstream.h
// - Binary files go to parseRBXMb() in rbxlb.h

// Limitations:
// - No refs (properties of type Instance will not be filled)
// - No support for "Complex" types (hopefully these are only present in '05 models)

#include <stdio.h>
#include "CoreEngine/Node/nodes.h"
#include <dirent.h>

#include <vector>

#define parseRBXL(f) parseRBXMf(f, true)
#define parseRBXM(f) parseRBXMf(f, false)
Node *parseRBXMf(FILE *f, bool place);

#include "rbxlb.h" // parseRBXMb()

// Token (enum) system
// TODO make enums not hardcoded(how?)
static const char *tokenPropNames[] = {
    "shape",
    "Controller",
    "Type",
    "Constraint",
    "SurfaceInput",
    "PostureXML",
};

static const char *tokenTables[][50] = {
    { "Ball", "Block", "Cylinder", "Wedge", "CornerWedge", NULL }, // shape
    { "None", "Player", "KeyboardLeft", "KeyboardRight", "Joypad1", "Joypad2", "Chase", "Flee", NULL }, //Controller
    { "Smooth", "Glue", "Weld", "Studs", "Inlet", "Universal", "Hinge", "Motor", "SteppingMotor", "Unjoinable", "SmoothNoOutlines", "Bumps", "Spawn", NULL }, // Type
    { "None", "Hinge", "Motor", "SteppingMotor", NULL }, //Constraint
    { "NoInput", "LeftTread", "RightTread", "Steer", "Throttle", "Updown", "Action1", "Action2", "Action3", "Action4", "Action5", "Sin", "Constant", NULL }, // SurfaceInput
    { "Stand", NULL } // PostureXML
};

static void xmlserialize_token(int *val, char *prop, char *propName)
{
    int size = sizeof(tokenPropNames) / sizeof(char *);

    char *endptr;
    unsigned long asNumber = strtoul(prop, &endptr, 10);

    if (endptr != prop)
    {
        *val = asNumber;
        return;
    }

    printf("serialize_token: prop %s, propName %s, asNumber %ld.\n", prop, propName, asNumber);

    if (strstr(propName, "SurfaceInput"))
    {
        propName = "SurfaceInput";
    }
    else if (strstr(propName, "Surface"))
    {
        propName = "Type";
    }
    else if (strstr(propName, "Constraint"))
    {
        propName = "Constraint";
    }

    int index = -1;
    for (int i = 0; i < size; i++)
    {
        if (!strcmp(propName, tokenPropNames[i])) index = i;
    }

    for (int i = 0; ; i++)
    {
        if (tokenTables[index][i] == NULL) break;
        if (!strcmp(tokenTables[index][i], prop)) *val = i;
    }

    if (*val == 0 && index == -1 && strlen(prop) > 1)
    {
        print_message("token not serialized: %s (propname %s)\n", prop, propName);
    }
}

#include "rbxl_xmlstream.h" // parseRBXMxStream()

Node *parseRBXMf(FILE *f, bool place)
{
    fseek(f, 0, SEEK_SET);
    char sign[8];
    fread(sign, 8, 1, f);
    fseek(f, 0, SEEK_SET);

    if (!strncmp(sign, "<roblox!", 8))
    {
        // This is guaranteed a binary file
        return parseRBXMb(f, place);
    }

    print_message("Streaming XML data model.\n");
    Node *dataModel = parseRBXMxStream(f);
    print_message("done\n");
    return dataModel;
}

static int crop, cropCurrent;
static bool fileIsSelected;

#ifdef NDS_BUILD
void levelLoaderMenu(Node **dataModel, Node **character);
#else
void levelLoaderMenu(Node **dataModel, Node **character, int argc, char **argv);
#endif

void loadFiles(Node **dataModel, Node **character, int argc, char **argv)  {
#ifdef NDS_BUILD
    levelLoaderMenu(dataModel, character);
#else
    levelLoaderMenu(dataModel, character, argc, argv);
#endif
}

