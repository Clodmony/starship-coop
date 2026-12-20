#include "avatar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stb_image.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// A picture file bigger than this is refused before it is read into memory.
#define AVATAR_FILE_MAX (32u * 1024u * 1024u)

static bool sHas[COOP_AVATAR_PLAYERS];
static uint8_t sRgb[COOP_AVATAR_PLAYERS][COOP_AVATAR_BYTES];
_Alignas(16) static uint16_t sTex[COOP_AVATAR_PLAYERS][COOP_AVATAR_SIZE * COOP_AVATAR_SIZE];

static void Avatar_Error(char* err, size_t cap, const char* text) {
    if ((err != NULL) && (cap > 0)) {
        snprintf(err, cap, "%s", text);
    }
}

// The whole file into memory; NULL on failure (missing, empty or too large).
static unsigned char* Avatar_ReadFile(const char* path, size_t* sizeOut) {
    FILE* file = NULL;
    unsigned char* data;
    long length;
    size_t got;

    *sizeOut = 0;
#if defined(_WIN32)
    {
        wchar_t wide[1024];

        if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, (int) (sizeof(wide) / sizeof(wide[0]))) <= 0) {
            return NULL;
        }
        file = _wfopen(wide, L"rb");
    }
#else
    file = fopen(path, "rb");
#endif
    if (file == NULL) {
        return NULL;
    }
    if ((fseek(file, 0, SEEK_END) != 0) || ((length = ftell(file)) <= 0) ||
        ((unsigned long) length > AVATAR_FILE_MAX) || (fseek(file, 0, SEEK_SET) != 0)) {
        fclose(file);
        return NULL;
    }
    data = malloc((size_t) length);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    got = fread(data, 1, (size_t) length, file);
    fclose(file);
    if (got != (size_t) length) {
        free(data);
        return NULL;
    }
    *sizeOut = (size_t) length;
    return data;
}

// Centre square of the source, scaled down to the avatar size with a box filter (each destination pixel is the
// average of the source pixels under it; a source smaller than the avatar falls back to its nearest pixel).
static void Avatar_Fit(const unsigned char* pixels, int width, int height, uint8_t* out) {
    int side = (width < height) ? width : height;
    int ox = (width - side) / 2;
    int oy = (height - side) / 2;
    int x, y;

    for (y = 0; y < COOP_AVATAR_SIZE; y++) {
        int y0 = oy + (y * side) / COOP_AVATAR_SIZE;
        int y1 = oy + ((y + 1) * side) / COOP_AVATAR_SIZE;
        int yy;

        if (y1 <= y0) {
            y1 = y0 + 1;
        }
        if (y1 > height) {
            y1 = height;
        }
        for (x = 0; x < COOP_AVATAR_SIZE; x++) {
            int x0 = ox + (x * side) / COOP_AVATAR_SIZE;
            int x1 = ox + ((x + 1) * side) / COOP_AVATAR_SIZE;
            unsigned int r = 0, g = 0, b = 0, count = 0;
            int xx;
            uint8_t* dst = out + ((size_t) y * COOP_AVATAR_SIZE + x) * 3;

            if (x1 <= x0) {
                x1 = x0 + 1;
            }
            if (x1 > width) {
                x1 = width;
            }
            for (yy = y0; yy < y1; yy++) {
                for (xx = x0; xx < x1; xx++) {
                    const unsigned char* src = pixels + ((size_t) yy * width + xx) * 3;

                    r += src[0];
                    g += src[1];
                    b += src[2];
                    count++;
                }
            }
            if (count != 0) {
                dst[0] = (uint8_t) (r / count);
                dst[1] = (uint8_t) (g / count);
                dst[2] = (uint8_t) (b / count);
            } else {
                dst[0] = dst[1] = dst[2] = 0;
            }
        }
    }
}

bool CoopAvatar_LoadFile(const char* path, uint8_t* rgbOut, char* err, size_t errCap) {
    unsigned char* fileData;
    unsigned char* pixels;
    size_t fileSize = 0;
    int width = 0, height = 0, channels = 0;

    if ((err != NULL) && (errCap > 0)) {
        err[0] = '\0';
    }
    if ((path == NULL) || (path[0] == '\0') || (rgbOut == NULL)) {
        Avatar_Error(err, errCap, "Type the path of a picture file first.");
        return false;
    }
    fileData = Avatar_ReadFile(path, &fileSize);
    if (fileData == NULL) {
        Avatar_Error(err, errCap, "Could not open that picture file. Check the path.");
        return false;
    }
    pixels = stbi_load_from_memory(fileData, (int) fileSize, &width, &height, &channels, 3);
    free(fileData);
    if ((pixels == NULL) || (width <= 0) || (height <= 0)) {
        if (pixels != NULL) {
            stbi_image_free(pixels);
        }
        Avatar_Error(err, errCap, "Could not read that picture. Use a PNG, JPG, BMP or GIF file.");
        return false;
    }
    Avatar_Fit(pixels, width, height, rgbOut);
    stbi_image_free(pixels);
    if ((err != NULL) && (errCap > 0)) {
        err[0] = '\0';
    }
    return true;
}

void CoopAvatar_Set(int32_t index, const uint8_t* rgb, bool present) {
    int i;

    if ((index < 0) || (index >= COOP_AVATAR_PLAYERS)) {
        return;
    }
    if (!present || (rgb == NULL)) {
        if (sHas[index]) {
            sHas[index] = false;
            memset(sRgb[index], 0, sizeof(sRgb[index]));
            memset(sTex[index], 0, sizeof(sTex[index]));
        }
        return;
    }
    if (sHas[index] && (memcmp(sRgb[index], rgb, COOP_AVATAR_BYTES) == 0)) {
        return;
    }
    memcpy(sRgb[index], rgb, COOP_AVATAR_BYTES);
    sHas[index] = true;
    for (i = 0; i < COOP_AVATAR_SIZE * COOP_AVATAR_SIZE; i++) {
        unsigned int r = sRgb[index][i * 3 + 0];
        unsigned int g = sRgb[index][i * 3 + 1];
        unsigned int b = sRgb[index][i * 3 + 2];
        unsigned int r5 = (r * 31u + 127u) / 255u;
        unsigned int g5 = (g * 31u + 127u) / 255u;
        unsigned int b5 = (b * 31u + 127u) / 255u;

        // N64 RGBA16: R bits 15..11, G bits 10..6, B bits 5..1, A bit 0 (always opaque here).
        sTex[index][i] = (uint16_t) ((r5 << 11) | (g5 << 6) | (b5 << 1) | 1u);
    }
}

void CoopAvatar_ClearAll(void) {
    int i;

    for (i = 0; i < COOP_AVATAR_PLAYERS; i++) {
        CoopAvatar_Set(i, NULL, false);
    }
}

bool CoopAvatar_Has(int32_t index) {
    return (index >= 0) && (index < COOP_AVATAR_PLAYERS) && sHas[index];
}

const uint8_t* CoopAvatar_Rgb(int32_t index) {
    return CoopAvatar_Has(index) ? sRgb[index] : NULL;
}

const uint16_t* CoopAvatar_Tex(int32_t index) {
    return CoopAvatar_Has(index) ? sTex[index] : NULL;
}
