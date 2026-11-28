/*
    OpenBLOX DS Time
*/

#include <time.h>

clock_t get_clock_time() {
    return clock();
}

double deltaTimeCalc() {
#if !defined(NO_SDL) && !defined(WII_BUILD)
    // Wall-clock seconds. clock() counts CPU time, which stalls while waiting for vsync.
    double currentTime = SDL_GetTicks() / 1000.0;
    double dt = currentTime - previousTime;
#else
    double currentTime = get_clock_time();
    double dt = (currentTime - previousTime)/(CLOCKS_PER_SEC*2);
#endif
    previousTime = currentTime;
    if (dt > 0.1) dt = 0.1;     // don't jump after a stall (e.g. loading)
    return dt;
}
