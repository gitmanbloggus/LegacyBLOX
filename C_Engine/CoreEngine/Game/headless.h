/*
    What the game logic expects of the renderer, for the server, which draws nothing.
*/

#ifndef _HEADLESS_H_
#define _HEADLESS_H_

#include <vector>

struct BatchWorld {
    float drawDistance = 0;
    int lastChunksDrawn = 0, lastTriangles = 0;
};

static BatchWorld batchWorld;
static bool batchQuiet = false;

static inline void batchHidePart(Part *) {}
static inline void batchBuild(Node *) {}

#endif // _HEADLESS_H_
