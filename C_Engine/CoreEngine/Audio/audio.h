/*
    OpenBLOX sound: a small software mixer for the client content's effects.

    Clips are WAV files (8 or 16 bit PCM) converted once to 22050 Hz mono. The
    platform pulls the mix: on Android a Java AudioTrack thread calls
    audioMix(); the N900 and PC builds run a thread that writes it to PulseAudio
    (audio_pulse.h). MP3 files, and the one ADPCM file, are converted to PCM WAV
    when the content is prepared (tools/convert_sounds.sh).
*/

#ifndef _AUDIO_H_
#define _AUDIO_H_

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#define AUDIO_RATE        22050
#define AUDIO_VOICES      10
#define AUDIO_MAX_SECONDS 120       // longer files are cut

struct AudioVoice {
    const std::vector<int16_t> *clip = nullptr;
    size_t at = 0;
    int volume = 256;
    bool loop = false;
    uint32_t key = 0;               // to stop or replace it; 0: anonymous
};

static pthread_mutex_t audioLock = PTHREAD_MUTEX_INITIALIZER;
static AudioVoice audioVoices[AUDIO_VOICES];
static std::map<std::string, std::vector<int16_t> > audioClips;    // empty: can't be played
static bool audioEnabled = true;

static uint32_t audioLE(const unsigned char *p, int n) {
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

// A PCM WAV file's samples, mixed to mono at AUDIO_RATE.
static bool audioReadWav(const char *path, std::vector<int16_t> &out) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char head[12], chunk[8];
    bool ok = fread(head, 1, 12, f) == 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4);
    int channels = 0, bits = 0;
    uint32_t rate = 0;
    while (ok && fread(chunk, 1, 8, f) == 8) {
        uint32_t size = audioLE(chunk + 4, 4);
        if (!memcmp(chunk, "fmt ", 4)) {
            unsigned char fmt[16];
            ok = size >= 16 && fread(fmt, 1, 16, f) == 16 && audioLE(fmt, 2) == 1;
            if (!ok) break;
            channels = audioLE(fmt + 2, 2); rate = audioLE(fmt + 4, 4); bits = audioLE(fmt + 14, 2);
            fseek(f, size - 16 + (size & 1), SEEK_CUR);
        } else if (!memcmp(chunk, "data", 4)) {
            ok = (bits == 8 || bits == 16) && channels >= 1 && channels <= 8 && rate >= 1000 && rate <= 192000;
            if (!ok) break;
            size_t frame = channels * bits / 8, most = (size_t)AUDIO_MAX_SECONDS * rate * frame;
            if (size > most) size = (uint32_t)most;
            std::vector<unsigned char> data(size);
            if (size) size = (uint32_t)fread(&data[0], 1, size, f);
            size_t frames = size / frame, n = (size_t)((double)frames * AUDIO_RATE / rate);
            std::vector<int> mono(frames);
            for (size_t i = 0; i < frames; i++) {
                int sum = 0;
                for (int c = 0; c < channels; c++) {
                    const unsigned char *p = &data[i * frame + c * bits / 8];
                    sum += bits == 8 ? (p[0] - 128) * 256 : (int16_t)audioLE(p, 2);
                }
                mono[i] = sum / channels;
            }
            out.resize(n);
            double step = (double)rate / AUDIO_RATE;
            for (size_t i = 0; i < n; i++) {
                double at = i * step;
                size_t a = (size_t)at, b = a + 1 < frames ? a + 1 : a;
                float k = (float)(at - a);
                out[i] = (int16_t)(mono[a] + (mono[b] - mono[a]) * k);
            }
            fclose(f);
            return !out.empty();
        } else if (fseek(f, size + (size & 1), SEEK_CUR)) {
            break;
        }
    }
    fclose(f);
    return false;
}

// The clip for a sound's address (rbxasset://sounds/...), or nullptr.
static const std::vector<int16_t> *audioClip(const std::string &url) {
    std::map<std::string, std::vector<int16_t> >::iterator it = audioClips.find(url);
    if (it == audioClips.end()) {
        if (audioClips.size() > 128) return nullptr;
        std::vector<int16_t> samples;
        char path[1300];
        if (url.find("..") == std::string::npos && contentResolve(url.c_str(), path, sizeof(path))) {
            if (!audioReadWav(path, samples)) {
                std::string wav = path;                 // the converted copy
                size_t dot = wav.rfind('.');
                if (dot != std::string::npos) audioReadWav((wav.substr(0, dot) + ".wav").c_str(), samples);
            }
        }
        it = audioClips.insert(std::make_pair(url, samples)).first;
    }
    return it->second.empty() ? nullptr : &it->second;
}

static void audioStop(uint32_t key) {
    pthread_mutex_lock(&audioLock);
    for (int i = 0; i < AUDIO_VOICES; i++)
        if (audioVoices[i].key == key) audioVoices[i].clip = nullptr;
    pthread_mutex_unlock(&audioLock);
}

static void audioStopAll() {
    pthread_mutex_lock(&audioLock);
    for (int i = 0; i < AUDIO_VOICES; i++) audioVoices[i].clip = nullptr;
    pthread_mutex_unlock(&audioLock);
}

// Play a sound. A key replaces whatever plays under it.
static void audioPlay(const std::string &url, float volume = 1, bool loop = false, uint32_t key = 0) {
    if (!audioEnabled) return;
    const std::vector<int16_t> *clip = audioClip(url);
    if (!clip) return;
    int v = (int)(volume * 256);
    pthread_mutex_lock(&audioLock);
    int use = -1;
    for (int i = 0; i < AUDIO_VOICES && use < 0; i++) if (key && audioVoices[i].clip && audioVoices[i].key == key) use = i;
    for (int i = 0; i < AUDIO_VOICES && use < 0; i++) if (!audioVoices[i].clip) use = i;
    for (int i = 0; i < AUDIO_VOICES && use < 0; i++) if (!audioVoices[i].loop) use = i;
    if (use >= 0) {
        AudioVoice &a = audioVoices[use];
        a.clip = clip; a.at = 0; a.volume = v < 0 ? 0 : v > 512 ? 512 : v; a.loop = loop; a.key = key;
    }
    pthread_mutex_unlock(&audioLock);
}

static void audioSetEnabled(bool on) {
    if (!on) audioStopAll();
    audioEnabled = on;
}

// The next n samples. False (and silence) when nothing is playing.
static bool audioMix(int16_t *out, int n) {
    int32_t mix[1024];
    bool any = false;
    memset(out, 0, n * sizeof(int16_t));
    pthread_mutex_lock(&audioLock);
    for (int done = 0; done < n; done += 1024) {
        int part = n - done < 1024 ? n - done : 1024;
        memset(mix, 0, part * sizeof(int32_t));
        for (int i = 0; i < AUDIO_VOICES; i++) {
            AudioVoice &a = audioVoices[i];
            if (!a.clip) continue;
            any = true;
            const int16_t *s = &(*a.clip)[0];
            size_t len = a.clip->size();
            for (int k = 0; k < part; k++) {
                if (a.at >= len) {
                    if (!a.loop) { a.clip = nullptr; break; }
                    a.at = 0;
                }
                mix[k] += (s[a.at++] * a.volume) >> 8;
            }
        }
        for (int k = 0; k < part; k++) out[done + k] = (int16_t)(mix[k] > 32767 ? 32767 : mix[k] < -32768 ? -32768 : mix[k]);
    }
    pthread_mutex_unlock(&audioLock);
    return any;
}

#endif // _AUDIO_H_
