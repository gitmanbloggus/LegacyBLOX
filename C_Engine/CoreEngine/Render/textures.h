/*
    OpenBLOX textures and the content folder

    The content folder comes from an original 2007-2009 client (it is not part
    of this repository). It is looked for in $OB_CONTENT, then ./content.
    rbxasset://path URLs resolve to <content>/path. Anything else (web asset
    ids) cannot be loaded offline and is skipped.

    Images are decoded with stb_image and uploaded with mipmaps. Without a
    content folder everything still works with plain colours.
*/

#ifndef _TEXTURES_H_
#define _TEXTURES_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <string>
#include <map>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO_WRITE
#include "../../ThirdParty/stb/stb_image.h"

#ifndef GL_GENERATE_MIPMAP
#define GL_GENERATE_MIPMAP 0x8191
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

static char contentDir[1024] = "";
static std::map<std::string, GLuint> textureCache;

static bool fileExists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// Find a content folder that has the client's textures.
static bool contentInit() {
    const char *candidates[2] = { getenv("OB_CONTENT"), "content" };
    for (int i = 0; i < 2; i++) {
        if (!candidates[i] || !candidates[i][0]) continue;
        char probe[1200];
        snprintf(probe, sizeof(probe), "%s/textures/Surfaces.png", candidates[i]);
        if (fileExists(probe)) {
            snprintf(contentDir, sizeof(contentDir), "%s", candidates[i]);
            print_message("Content: %s\n", contentDir);
            return true;
        }
    }
    print_message("Content: no client content folder found (set OB_CONTENT); using plain colours.\n");
    return false;
}

// rbxasset://textures/face.png -> <content>/textures/face.png. Returns false for web assets.
static bool contentResolve(const char *url, char *out, size_t outSize) {
    if (!contentDir[0] || !url) return false;
    const char *prefix = "rbxasset://";
    size_t pl = strlen(prefix);
    if (strncasecmp(url, prefix, pl) != 0) return false;
    snprintf(out, outSize, "%s/%s", contentDir, url + pl);
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
    return true;
}

// Upload pixels as a texture. format: GL_RGBA (rgba bytes), GL_LUMINANCE (one byte
// per texel) or GL_RGB with type GL_UNSIGNED_SHORT_5_6_5 (16-bit, from rgba bytes).
static GLuint textureUploadFmt(const unsigned char *rgba, int w, int h, bool repeat, GLenum format, bool mipmaps) {
    std::vector<unsigned char> conv;
    GLenum type = GL_UNSIGNED_BYTE;
    const void *data = rgba;
    if (format == GL_LUMINANCE) {
        conv.resize(w * h);
        for (int i = 0; i < w * h; i++) conv[i] = rgba[i * 4];
        data = conv.data();
    } else if (format == GL_RGB) {
        conv.resize(w * h * 2);
        unsigned short *o = (unsigned short *)conv.data();
        for (int i = 0; i < w * h; i++)
            o[i] = (unsigned short)(((rgba[i*4] >> 3) << 11) | ((rgba[i*4+1] >> 2) << 5) | (rgba[i*4+2] >> 3));
        type = GL_UNSIGNED_SHORT_5_6_5;
        data = conv.data();
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmaps ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, mipmaps ? GL_TRUE : GL_FALSE);
    glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, type, data);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static GLuint textureUpload(const unsigned char *rgba, int w, int h, bool repeat) {
    return textureUploadFmt(rgba, w, h, repeat, GL_RGBA, true);
}

// Halve an RGBA image (box filter) until it is at most maxSize wide and high.
static void imageShrink(unsigned char *px, int *w, int *h, int maxSize) {
    while ((*w > maxSize || *h > maxSize) && *w > 1 && *h > 1) {
        int nw = *w / 2, nh = *h / 2;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    int s = px[((2*y) * *w + 2*x) * 4 + c] + px[((2*y) * *w + 2*x+1) * 4 + c] +
                            px[((2*y+1) * *w + 2*x) * 4 + c] + px[((2*y+1) * *w + 2*x+1) * 4 + c];
                    px[(y * nw + x) * 4 + c] = (unsigned char)((s + 2) / 4);
                }
        *w = nw; *h = nh;
    }
}

// Load a whole image file (cached). Returns 0 if it can't be loaded.
static GLuint textureLoad(const char *path, bool repeat) {
    std::string key = std::string(path) + (repeat ? "#r" : "#c");
    std::map<std::string, GLuint>::iterator it = textureCache.find(key);
    if (it != textureCache.end()) return it->second;
    int w, h, n;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    GLuint tex = 0;
    if (px) {
        tex = textureUpload(px, w, h, repeat);
        stbi_image_free(px);
    } else {
        print_message("Texture: can't load %s\n", path);
    }
    textureCache[key] = tex;
    return tex;
}

// Texture for an rbxasset:// URL (decals), or 0.
static GLuint textureForUrl(const char *url) {
    char path[1300];
    if (!contentResolve(url, path, sizeof(path))) return 0;
    return textureLoad(path, false);
}

// ---------------------------------------------------------------------------
// Surface textures: textures/Surfaces.png (uploaded as 8-bit greyscale) is a 64-pixel-wide strip of 64x64
// tiles, two tiles per surface type, each tile covering 2x2 studs:
// studs, inlet, weld, glue, universal.

enum SurfaceMaterial { MAT_SMOOTH = 0, MAT_STUDS, MAT_INLET, MAT_WELD, MAT_GLUE, MAT_UNIVERSAL, MAT_COUNT };

static GLuint surfaceTex[MAT_COUNT];
static GLuint spawnTex, faceTex;
static GLuint skyTex[6];    // ft bk lf rt up dn

static void texturesInit() {
    memset(surfaceTex, 0, sizeof(surfaceTex));
    spawnTex = faceTex = 0;
    memset(skyTex, 0, sizeof(skyTex));
    if (!contentDir[0]) return;

    char path[1300];
    snprintf(path, sizeof(path), "%s/textures/Surfaces.png", contentDir);
    int w, h, n;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    if (px && w == 64 && h >= 640) {
        const int firstTile[MAT_COUNT] = {-1, 0, 2, 4, 6, 8};
        for (int m = 1; m < MAT_COUNT; m++)
            surfaceTex[m] = textureUploadFmt(px + firstTile[m] * 64 * 64 * 4, 64, 64, true, GL_LUMINANCE, true);
    } else {
        print_message("Texture: %s is missing or not the expected 64x640 strip\n", path);
    }
    if (px) stbi_image_free(px);

    snprintf(path, sizeof(path), "%s/textures/SpawnLocation.png", contentDir);
    spawnTex = textureLoad(path, false);
    snprintf(path, sizeof(path), "%s/textures/face.png", contentDir);
    faceTex = textureLoad(path, false);

    const char *sides[6] = {"ft", "bk", "lf", "rt", "up", "dn"};
    for (int i = 0; i < 6; i++) {
        snprintf(path, sizeof(path), "%s/sky/null_plainsky512_%s.jpg", contentDir, sides[i]);
        // The sky covers the whole screen: 256 pixels in 16-bit colour, no mipmaps.
        unsigned char *sky = stbi_load(path, &w, &h, &n, 4);
        if (sky) {
            imageShrink(sky, &w, &h, 256);
            skyTex[i] = textureUploadFmt(sky, w, h, false, GL_RGB, false);
            stbi_image_free(sky);
        }
    }
}

static inline int surfaceMaterial(int surfaceType) {
    switch (surfaceType) {
        case SURF_STUDS:     return MAT_STUDS;
        case SURF_INLET:     return MAT_INLET;
        case SURF_WELD:      return MAT_WELD;
        case SURF_GLUE:      return MAT_GLUE;
        case SURF_SPAWN_OLD: return MAT_UNIVERSAL;   // 5 is "Universal" in 2008+ places
        default:             return MAT_SMOOTH;      // smooth, hinges and motors
    }
}

#endif // _TEXTURES_H_
