/*
    OpenBLOX place library: play counts, last-played times and thumbnails.

    Kept in $HOME/.legacyblox/:
      places.txt        one line per place: <plays> <last played, unix time> <name>
      thumbs/<name>.obt a snapshot of the place, taken a couple of seconds after
                        it is first entered: "OBT1", width, height (uint16 LE),
                        then RGB565 pixels, top row first.
*/

#ifndef _LIBRARY_H_
#define _LIBRARY_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <string>
#include <map>
#include <vector>

#define THUMB_W 160
#define THUMB_H 90

struct PlaceStats {
    int plays = 0;
    long lastPlayed = 0;
};

static std::map<std::string, PlaceStats> placeStats;

static std::string libraryDir() {
    const char *home = getenv("HOME");
    return std::string(home ? home : ".") + "/.legacyblox";
}

static void libraryLoad() {
    placeStats.clear();
    FILE *f = fopen((libraryDir() + "/places.txt").c_str(), "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        int plays;
        long last;
        int consumed = 0;
        if (sscanf(line, "%d %ld %n", &plays, &last, &consumed) < 2 || consumed <= 0) continue;
        std::string name = line + consumed;
        while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
        placeStats[name].plays = plays;
        placeStats[name].lastPlayed = last;
    }
    fclose(f);
}

static void librarySave() {
    mkdir(libraryDir().c_str(), 0755);
    FILE *f = fopen((libraryDir() + "/places.txt").c_str(), "w");
    if (!f) return;
    for (std::map<std::string, PlaceStats>::iterator it = placeStats.begin(); it != placeStats.end(); ++it)
        fprintf(f, "%d %ld %s\n", it->second.plays, it->second.lastPlayed, it->first.c_str());
    fclose(f);
}

static void libraryPlayed(const std::string &name) {
    PlaceStats &s = placeStats[name];
    s.plays++;
    s.lastPlayed = (long)time(nullptr);
    librarySave();
}

static std::string thumbPath(const std::string &name) {
    std::string safe;
    for (size_t i = 0; i < name.size(); i++) {
        char c = name[i];
        safe += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') ? c : '_';
    }
    return libraryDir() + "/thumbs/" + safe + ".obt";
}

// Upload RGB565 thumbnail pixels as a texture (resampled to a power of two).
static UiImage thumbUpload(const unsigned short *px, int w, int h) {
    std::vector<unsigned char> rgba(w * h * 4);
    for (int i = 0; i < w * h; i++) {
        unsigned short v = px[i];
        rgba[i * 4 + 0] = (unsigned char)(((v >> 11) & 31) * 255 / 31);
        rgba[i * 4 + 1] = (unsigned char)(((v >> 5) & 63) * 255 / 63);
        rgba[i * 4 + 2] = (unsigned char)((v & 31) * 255 / 31);
        rgba[i * 4 + 3] = 255;
    }
    std::vector<unsigned char> pot = imageResample(rgba.data(), w, h, 128, 64);
    UiImage img;
    img.tex = textureUploadFmt(pot.data(), 128, 64, false, GL_RGB, false);
    img.w = w; img.h = h;
    return img;
}

static UiImage thumbLoad(const std::string &name) {
    UiImage img;
    FILE *f = fopen(thumbPath(name).c_str(), "rb");
    if (!f) return img;
    unsigned char hdr[8];
    if (fread(hdr, 1, 8, f) == 8 && !memcmp(hdr, "OBT1", 4)) {
        int w = hdr[4] | (hdr[5] << 8), h = hdr[6] | (hdr[7] << 8);
        if (w > 0 && h > 0 && w <= 1024 && h <= 1024) {
            std::vector<unsigned short> px(w * h);
            if (fread(px.data(), 2, px.size(), f) == px.size()) img = thumbUpload(px.data(), w, h);
        }
    }
    fclose(f);
    return img;
}

// Snapshot the current frame (call before the UI is drawn over it), save it
// as the place's thumbnail and return it as a texture.
static UiImage thumbCapture(const std::string &name, int screenW, int screenH) {
    std::vector<unsigned char> frame(screenW * screenH * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, screenW, screenH, GL_RGBA, GL_UNSIGNED_BYTE, frame.data());
    // Crop the middle to 16:9, flip (GL rows go bottom-up) and shrink.
    int cw = screenW, ch = screenW * 9 / 16;
    if (ch > screenH) { ch = screenH; cw = screenH * 16 / 9; }
    int x0 = (screenW - cw) / 2, y0 = (screenH - ch) / 2;
    std::vector<unsigned char> crop(cw * ch * 4);
    for (int y = 0; y < ch; y++)
        memcpy(&crop[y * cw * 4], &frame[((screenH - 1 - (y0 + y)) * screenW + x0) * 4], cw * 4);
    std::vector<unsigned char> small = imageResample(crop.data(), cw, ch, THUMB_W, THUMB_H);
    std::vector<unsigned short> px(THUMB_W * THUMB_H);
    for (int i = 0; i < THUMB_W * THUMB_H; i++)
        px[i] = (unsigned short)(((small[i * 4] >> 3) << 11) | ((small[i * 4 + 1] >> 2) << 5) | (small[i * 4 + 2] >> 3));

    mkdir(libraryDir().c_str(), 0755);
    mkdir((libraryDir() + "/thumbs").c_str(), 0755);
    if (FILE *f = fopen(thumbPath(name).c_str(), "wb")) {
        unsigned char hdr[8] = {'O', 'B', 'T', '1', THUMB_W & 255, THUMB_W >> 8, THUMB_H & 255, THUMB_H >> 8};
        fwrite(hdr, 1, 8, f);
        fwrite(px.data(), 2, px.size(), f);
        fclose(f);
    }
    return thumbUpload(px.data(), THUMB_W, THUMB_H);
}

#endif // _LIBRARY_H_
