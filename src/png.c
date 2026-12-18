/*
 * Screenshots as PNG files: SDL's own writer (SDL 3.4). RGB565 is widened
 * as c * 255 / 31 (and / 63), as before: the smoke test's pictures stay
 * the same.
 */
#include <stdlib.h>
#include "emu_internal.h"

bool emu_write_png_rgb(const char *path, const void *rgb, int width, int height, int pitch)
{
    SDL_Surface *s = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGB24, (void *)rgb, pitch);
    if (s == NULL) {
        return false;
    }
    bool ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    if (!ok) {
        remove(path);
    }
    return ok;
}

bool emu_write_png(const char *path, const uint16_t *pixels, int width, int height)
{
    uint8_t *rgb = malloc((size_t)width * height * 3);
    if (rgb == NULL) {
        return false;
    }
    for (int y = 0; y < height; y++) {
        const uint16_t *src = pixels + (size_t)y * width;
        uint8_t *row = rgb + (size_t)y * width * 3;
        for (int x = 0; x < width; x++) {
            uint16_t c = src[x];
            row[x * 3] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
            row[x * 3 + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            row[x * 3 + 2] = (uint8_t)((c & 31) * 255 / 31);
        }
    }
    bool ok = emu_write_png_rgb(path, rgb, width, height, width * 3);
    free(rgb);
    return ok;
}
