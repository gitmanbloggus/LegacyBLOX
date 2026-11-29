/*
    OpenBLOX bitmap fonts: the client's G3D fonts (content/fonts/arial.fnt, ...)

    File layout (G3D GFont version 1, zlib-compressed BinaryOutput):
      uint32 uncompressed size, then zlib data:
        int32  version (1)
        uint16 advance width of each of the 128 ASCII characters
        uint16 baseline
        uint16 texture width (1024)
        1024 x 512 bytes of coverage: a 16 x 8 grid of 64 x 64 cells, one
        character per cell, drawn centred in its cell.
*/

#ifndef _UI_FONT_H_
#define _UI_FONT_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

// stb_image (already included by textures.h) brings a zlib decoder:
// stbi_zlib_decode_malloc_guesssize_headerflag.

struct UiFont {
    GLuint tex = 0;
    int texW = 0, texH = 0;
    int cellW = 0, cellH = 0;
    int baseline = 0;
    unsigned short advance[128];
    bool ok = false;
};

// A font file already in memory.
static bool fontRead(UiFont &f, const unsigned char *file, size_t size) {
    f.ok = false;
    if (size < 8) return false;

    int outLen = 0;
    char *data = stbi_zlib_decode_malloc_guesssize_headerflag((const char *)file + 4, (int)size - 4,
                                                             1 << 20, &outLen, 1);
    if (!data) return false;
    const unsigned char *d = (const unsigned char *)data;
    int version = d[0] | (d[1] << 8) | (d[2] << 16) | (d[3] << 24);
    const int header = 4 + 128 * 2 + 4;
    if (version != 1 || outLen < header) { free(data); return false; }
    for (int i = 0; i < 128; i++) f.advance[i] = d[4 + i * 2] | (d[5 + i * 2] << 8);
    f.baseline = d[260] | (d[261] << 8);
    f.texW = d[262] | (d[263] << 8);
    if (f.texW <= 0) f.texW = 1024;
    f.texH = (outLen - header) / f.texW;
    f.cellW = f.texW / 16;
    f.cellH = f.texH / 8;

    glGenTextures(1, &f.tex);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, f.texW, f.texH, 0, GL_ALPHA, GL_UNSIGNED_BYTE, d + header);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(data);
    f.ok = true;
    return true;
}

static bool fontLoad(UiFont &f, const char *path) {
    f.ok = false;
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    std::vector<unsigned char> file;
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) file.insert(file.end(), buf, buf + n);
    fclose(fp);
    return fontRead(f, file.data(), file.size());
}

#include "font_builtin.h"

// The client's font, or ours if there is none.
static void fontLoadDefault(UiFont &f, const char *content) {
    char path[1200];
    snprintf(path, sizeof(path), "%s/fonts/arial.fnt", content);
    if (!content[0] || !fontLoad(f, path)) fontRead(f, fontBuiltIn, sizeof(fontBuiltIn));
}

// Width of a string at a given pixel height.
static float fontTextWidth(const UiFont &f, const char *s, float size) {
    if (!f.ok) return strlen(s) * size * 0.5f;
    float scale = size / f.cellH;
    float w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        w += (c < 128 ? f.advance[c] : f.advance['?']) * scale;
    }
    return w;
}

#endif // _UI_FONT_H_
