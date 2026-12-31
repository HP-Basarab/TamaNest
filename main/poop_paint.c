/* POOP COLOUR for the colour Tamagotchis (2026-12-31). See poop_paint.h. */
#include "poop_paint.h"
#include <string.h>

/* checksums (FNV-1a) of the pixels of the first frame: the brown big pile, the brown small pile, and the yellow big pile
 * (= the start of the iD's combined picture). Checked on every COLOUR TMGC ROM on the Mac (scratchpad poop/find.py):
 * 4 pictures each (8 in the 8 MB Plus Color / Hexagontchi files, which hold the 4 MB ROM twice; iD L: a fifth copy). */
static const uint32_t POOP_PX[] = { 0xfec3a83cu, 0x3eb5053eu, 0x52110a2cu };

static const uint8_t *const *s_b;
static uint32_t s_sz;
static inline uint8_t rd(uint32_t o)
{
    if (o >= s_sz) return 0xFF;
    const uint8_t *p = s_b[o >> 16];
    return p ? p[o & 0xFFFF] : 0xFF;
}
int poop_find(const uint8_t *const blk[128], uint32_t size, uint32_t *at, int max)
{
    s_b = blk; s_sz = size;
    int n = 0;
    for (uint32_t b = 0; b < 128 && (b << 16) < size && n < max; b++) {
        const uint8_t *p = blk[b];
        if (!p) continue;
        for (uint32_t i = 0; i + 2 < 0x10000 && n < max; i++) {
            if (p[i] != 0xFF || p[i + 1] != 0x07 || p[i + 2] != 0xE0) continue;   /* "k ff | 07e0 = the see-through colour" */
            const uint32_t s = (b << 16) + i - 5;
            if ((b << 16) + i < 5) continue;
            const uint32_t k = rd(s + 4), w = rd(s), h = rd(s + 1), c = rd(s + 2) | rd(s + 3) << 8;
            if (k < 1 || k > 8 || w < 10 || w > 24 || h < 10 || h > 24 || c < 3 || c > 64) continue;
            const uint32_t px = s + 6 + 2 * c, len = c > 16 ? w * h : h * ((w + 1) / 2);
            uint32_t hs = 0x811c9dc5u;
            for (uint32_t j = 0; j < len; j++) hs = (hs ^ rd(px + j)) * 0x01000193u;
            for (size_t m = 0; m < sizeof POOP_PX / sizeof POOP_PX[0]; m++) if (hs == POOP_PX[m]) { at[n++] = s; break; }
        }
    }
    return n;
}
/* brightness -> pink (the Digimon PINK POOP's steps, components/dmc/dmc.cpp pinkify): the dark outline stays dark, the dark
 * brown body becomes hot pink, light parts go towards white */
static uint16_t pink565(uint16_t c)
{
    const int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3, l = (r * 299 + g * 587 + b * 114) / 1000;
    static const int P[6][4] = { { 0, 60, 10, 40 }, { 22, 110, 22, 70 }, { 35, 232, 90, 156 }, { 88, 255, 150, 200 }, { 212, 255, 226, 240 }, { 255, 255, 255, 255 } };
    int k = 0; while (k < 4 && l > P[k + 1][0]) k++;
    const int t = P[k + 1][0] - P[k][0] ? (l - P[k][0]) * 256 / (P[k + 1][0] - P[k][0]) : 0;
    int o[3];
    for (int j = 0; j < 3; j++) { int v = P[k][j + 1] + (P[k + 1][j + 1] - P[k][j + 1]) * t / 256; o[j] = v < 0 ? 0 : v > 255 ? 255 : v; }
    return (uint16_t)((o[0] >> 3) << 11 | (o[1] >> 2) << 5 | o[2] >> 3);
}
bool poop_colours(uint8_t *pic, const uint8_t *orig, uint32_t at, int mode)
{
    const uint32_t c = orig[2] | orig[3] << 8;
    if ((at & 0xFFFF) + 6 + 2 * c > 0x10000) return false;
    for (uint32_t i = 0; i < c; i++) {
        const uint8_t *s = orig + 6 + 2 * i; uint8_t *d = pic + 6 + 2 * i;
        uint16_t v = (uint16_t)(s[0] << 8 | s[1]);              /* stored big-endian, blue and red the other way round */
        if (mode == 1 && v != 0x07E0) {
            const uint16_t shown = (uint16_t)(((v & 31) << 11) | (v & 0x7E0) | (v >> 11));
            const uint16_t p = pink565(shown);
            v = (uint16_t)(((p & 31) << 11) | (p & 0x7E0) | (p >> 11));
            if (v == 0x07E0) v = 0x07E1;                        /* (never the see-through colour) */
        }
        d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v;
    }
    return true;
}
