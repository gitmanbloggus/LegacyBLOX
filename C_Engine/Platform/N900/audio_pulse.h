/*
    Sound output for the N900 and PC builds: a thread that writes the mixer to
    PulseAudio's simple API, opened at runtime so that nothing extra is linked.
    Without it the game is silent.
*/

#ifndef _AUDIO_PULSE_H_
#define _AUDIO_PULSE_H_

#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>

// From <pulse/simple.h>
struct PulseSpec { int format; uint32_t rate; uint8_t channels; };
struct PulseAttr { uint32_t maxlength, tlength, prebuf, minreq, fragsize; };
#define PULSE_S16LE    3
#define PULSE_PLAYBACK 1

typedef void *(*PulseNew)(const char *, const char *, int, const char *, const char *, const PulseSpec *,
                          const void *, const PulseAttr *, int *);
typedef int (*PulseWrite)(void *, const void *, size_t, int *);
typedef void (*PulseFree)(void *);

static struct {
    void *stream = nullptr;
    PulseWrite write = nullptr;
    PulseFree free = nullptr;
    pthread_t thread;
    volatile bool running = false;
} pulse;

static void *pulseThread(void *) {
    int16_t block[512];
    int idle = 0;
    while (pulse.running) {
        // After a moment of silence, stop writing: it saves the phone's battery
        if (audioMix(block, 512)) idle = 0;
        else if (++idle > 8) { usleep(20000); continue; }
        int error;
        if (pulse.write(pulse.stream, block, sizeof(block), &error) < 0) break;
    }
    return nullptr;
}

static void audioStart() {
    void *lib = dlopen("libpulse-simple.so.0", RTLD_NOW);
    if (!lib) return;
    PulseNew create = (PulseNew)dlsym(lib, "pa_simple_new");
    pulse.write = (PulseWrite)dlsym(lib, "pa_simple_write");
    pulse.free = (PulseFree)dlsym(lib, "pa_simple_free");
    if (!create || !pulse.write || !pulse.free) return;
    PulseSpec spec = {PULSE_S16LE, AUDIO_RATE, 1};
    PulseAttr attr = {(uint32_t)-1, 4096, 1024, (uint32_t)-1, (uint32_t)-1};     // about 0.1 s buffered
    int error = 0;
    pulse.stream = create(nullptr, "LegacyBLOX", PULSE_PLAYBACK, nullptr, "game", &spec, nullptr, &attr, &error);
    if (!pulse.stream) { print_message("Sound: PulseAudio refused (%d)\n", error); return; }
    pulse.running = true;
    if (pthread_create(&pulse.thread, nullptr, pulseThread, nullptr)) pulse.running = false;
}

static void audioShutdown() {
    if (!pulse.running) return;
    pulse.running = false;
    pthread_join(pulse.thread, nullptr);
    pulse.free(pulse.stream);
}

#endif // _AUDIO_PULSE_H_
