/* Animated GIF writer for TamaNest's RECORD GIF (2026-12-27, Discord request: short clips of the game).
 *
 * Frames are the game picture as RGB565 (one 16-bit value per game pixel, rows `pitch` values apart). The GIF gets one
 * global colour table: the exact colours when the whole clip uses 256 or fewer, otherwise 256 colours picked from the
 * clip itself (median cut, weighted by how many pixels have each colour; each colour then shown as its nearest, no
 * dithering; the even 6 x 7 x 6 cube if there is no room for that). (2026-12-29: until then an even 6 x 7 x 6 cube, which made Pendulum Color clips - up to ~900 colours a
 * picture - look wrong.) Each game pixel becomes a `sc` x `sc` block. Frames after the first only
 * carry the rectangle that changed ("do not dispose"), so a pet moving on a still room stays small. Repeats forever.
 * LZW: the usual GIF variable-length codes (9..12 bits, a clear code when the table is full), with a hash table instead
 * of a full tree so it needs only ~30 KB. Written through a .tmp file that is renamed at the end. */
#include "gif_out.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef GIF_HOST
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define GIF_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define GIF_YIELD() vTaskDelay(1)
#else
#define GIF_ALLOC(n) malloc(n)
#define GIF_YIELD() do { } while (0)
#endif

#define HSIZE 5003                                  /* hash table size (prime, > 4096 codes) */

typedef struct {
    FILE *f;
    uint8_t blk[256];                               /* data sub-block being filled (blk[0] = length) */
    uint32_t acc; int bits;                         /* bit accumulator */
    int32_t *htab; uint16_t *ctab;                  /* LZW: key (prefix << 8 | byte) + 1, and its code */
    bool ok;
} Gw;

static void put(Gw *g, const void *p, size_t n) { if (g->ok && fwrite(p, 1, n, g->f) != n) g->ok = false; }
static void put16(Gw *g, unsigned v) { uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; put(g, b, 2); }
static void blk_byte(Gw *g, uint8_t v)
{
    g->blk[++g->blk[0]] = v;
    if (g->blk[0] == 255) { put(g, g->blk, 256); g->blk[0] = 0; }
}
static void code_out(Gw *g, unsigned code, int size)
{
    g->acc |= (uint32_t)code << g->bits; g->bits += size;
    while (g->bits >= 8) { blk_byte(g, (uint8_t)g->acc); g->acc >>= 8; g->bits -= 8; }
}
static void blk_end(Gw *g)
{
    if (g->bits > 0) { blk_byte(g, (uint8_t)g->acc); g->acc = 0; g->bits = 0; }
    if (g->blk[0]) put(g, g->blk, (size_t)g->blk[0] + 1);
    g->blk[0] = 0;
    uint8_t z = 0; put(g, &z, 1);                   /* block terminator */
}

/* LZW-compress the index pixels of one image (rectangle rx, ry, rw, rh of frame idx, each pixel sc x sc) */
static void lzw_image(Gw *g, const uint8_t *idx, int iw, int rx, int ry, int rw, int rh, int sc)
{
    enum { MIN = 8, CLEAR = 256, EOI = 257 };
    uint8_t m = MIN; put(g, &m, 1);
    for (int i = 0; i < HSIZE; i++) g->htab[i] = -1;
    int size = MIN + 1, next = EOI + 1, ent = -1;
    code_out(g, CLEAR, size);
    for (int y = 0; y < rh * sc; y++) {
        const uint8_t *row = idx + (size_t)(ry + y / sc) * iw + rx;
        for (int x = 0; x < rw * sc; x++) {
            const int c = row[x / sc];
            if (ent < 0) { ent = c; continue; }
            const int32_t key = (ent << 8 | c) + 1;
            int h = (int)(((uint32_t)key * 2654435761u) % HSIZE);
            while (g->htab[h] != -1 && g->htab[h] != key) h = h + 1 == HSIZE ? 0 : h + 1;
            if (g->htab[h] == key) { ent = g->ctab[h]; continue; }
            code_out(g, (unsigned)ent, size);
            if (next < 4096) {
                g->htab[h] = key; g->ctab[h] = (uint16_t)next++;
                if (next > (1 << size) && size < 12) size++;
            } else {                                /* table full: start again */
                code_out(g, CLEAR, size);
                for (int i = 0; i < HSIZE; i++) g->htab[i] = -1;
                size = MIN + 1; next = EOI + 1;
            }
            ent = c;
        }
    }
    if (ent >= 0) code_out(g, (unsigned)ent, size);
    code_out(g, EOI, size);
    blk_end(g);
}

static inline uint16_t fix(uint16_t c, bool bgr, bool inv)
{
    if (bgr) c = (uint16_t)((c >> 11) | (c & 0x07E0) | ((c & 0x1F) << 11));
    if (inv) c = (uint16_t)~c;
    return c;
}

/* ---- median cut: 256 colours for a clip with more ---- */
static int mc_r(uint16_t c) { return ((c >> 11) & 31) * 255 / 31; }
static int mc_g(uint16_t c) { return ((c >> 5) & 63) * 255 / 63; }
static int mc_b(uint16_t c) { return (c & 31) * 255 / 31; }
static int mc_ch(uint16_t c, int k) { return k == 0 ? mc_r(c) : k == 1 ? mc_g(c) : mc_b(c); }
static void mc_sort(uint16_t *a, int n, int k)      /* by channel k (shell sort: no recursion, no extra memory) */
{
    for (int gap = n / 2; gap > 0; gap /= 2)
        for (int i = gap; i < n; i++) {
            const uint16_t t = a[i]; const int v = mc_ch(t, k);
            int j = i;
            while (j >= gap && mc_ch(a[j - gap], k) > v) { a[j] = a[j - gap]; j -= gap; }
            a[j] = t;
        }
}
/* cols[0..nc): the clip's colours, cnt[c] how many pixels have colour c; fills pal (256 x RGB) and map[c] for those colours */
static void median_cut(uint16_t *cols, int nc, const uint16_t *cnt, uint8_t *pal, uint8_t *map)
{
    typedef struct { int a, n; uint32_t w; } Box;
    Box box[256];
    int nb = 1;
    box[0] = (Box){ 0, nc, 0 };
    for (int i = 0; i < nc; i++) box[0].w += cnt[cols[i]];
    while (nb < 256) {
        int bi = -1; uint64_t best = 0; int bk = 0;
        for (int i = 0; i < nb; i++) {              /* the box to split: most pixels x widest channel */
            if (box[i].n < 2) continue;
            int lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
            for (int j = box[i].a; j < box[i].a + box[i].n; j++)
                for (int k = 0; k < 3; k++) { const int v = mc_ch(cols[j], k); if (v < lo[k]) lo[k] = v; if (v > hi[k]) hi[k] = v; }
            int k = 0; for (int q = 1; q < 3; q++) if (hi[q] - lo[q] > hi[k] - lo[k]) k = q;
            const uint64_t sc = (uint64_t)box[i].w * (uint64_t)(hi[k] - lo[k] + 1);
            if (hi[k] > lo[k] && sc > best) { best = sc; bi = i; bk = k; }
        }
        if (bi < 0) break;                          /* every box is one colour */
        Box *b = &box[bi];
        mc_sort(cols + b->a, b->n, bk);
        uint32_t half = b->w / 2, acc = 0; int m = 0;   /* the pixel-weighted middle (never an empty side) */
        while (m < b->n - 1 && acc + cnt[cols[b->a + m]] <= half) acc += cnt[cols[b->a + m++]];
        if (m == 0) { m = 1; acc = cnt[cols[b->a]]; }
        box[nb] = (Box){ b->a + m, b->n - m, b->w - acc };
        b->n = m; b->w = acc;
        nb++;
        if (!(nb & 31)) GIF_YIELD();               /* (a long clip of many colours: let the idle task run) */
    }
    for (int i = 0; i < nb; i++) {                  /* each box's pixel-weighted average */
        uint64_t r = 0, g = 0, bl = 0, w = 0;
        for (int j = box[i].a; j < box[i].a + box[i].n; j++) {
            const uint64_t c = cnt[cols[j]] ? cnt[cols[j]] : 1;
            r += c * (uint64_t)mc_r(cols[j]); g += c * (uint64_t)mc_g(cols[j]); bl += c * (uint64_t)mc_b(cols[j]); w += c;
        }
        pal[i * 3] = (uint8_t)((r + w / 2) / w); pal[i * 3 + 1] = (uint8_t)((g + w / 2) / w); pal[i * 3 + 2] = (uint8_t)((bl + w / 2) / w);
    }
    for (int j = 0; j < nc; j++) {                  /* every colour shown as its nearest palette colour */
        const int r = mc_r(cols[j]), g = mc_g(cols[j]), b = mc_b(cols[j]);
        int bi = 0; int32_t bd = 0x7FFFFFFF;
        for (int i = 0; i < nb; i++) {
            const int dr = r - pal[i * 3], dg = g - pal[i * 3 + 1], db = b - pal[i * 3 + 2];
            const int32_t d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
            if (d < bd) { bd = d; bi = i; }
        }
        map[cols[j]] = (uint8_t)bi;
        if (!(j & 4095)) GIF_YIELD();
    }
}

bool gif_write_src(const char *path, int w, int h, int pitch, int sc, gif_frame_fn get, void *ctx, const uint16_t *delay_cs, int n,
                   bool bgr, bool inv, void (*progress)(int pct))
{
    if (n <= 0 || w <= 0 || h <= 0) return false;
    Gw g = { 0 }; g.ok = true;
    uint8_t *map = GIF_ALLOC(65536);                /* RGB565 -> colour index */
    uint8_t *seen = GIF_ALLOC(65536 / 8);
    uint8_t *cur = GIF_ALLOC((size_t)w * h), *prev = GIF_ALLOC((size_t)w * h);
    g.htab = GIF_ALLOC(HSIZE * sizeof(int32_t)); g.ctab = GIF_ALLOC(HSIZE * sizeof(uint16_t));
    uint8_t *pal = GIF_ALLOC(768);
    bool ok = map && seen && cur && prev && g.htab && g.ctab && pal;
    char tmp[160]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (ok) {
        /* the colour table: exact when the clip has 256 colours or fewer */
        memset(seen, 0, 65536 / 8); memset(pal, 0, 768);
        int nc = 0;
        for (int k = 0; k < n && nc <= 256; k++) {
            const uint16_t *fr = get(ctx, k);
            if (!fr) { ok = false; break; }
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                const uint16_t c = fix(fr[y * pitch + x], bgr, inv);
                if (!(seen[c >> 3] & (1 << (c & 7)))) {
                    seen[c >> 3] |= (uint8_t)(1 << (c & 7));
                    if (nc < 256) { map[c] = (uint8_t)nc; pal[nc * 3] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
                                    pal[nc * 3 + 1] = (uint8_t)(((c >> 5) & 63) * 255 / 63); pal[nc * 3 + 2] = (uint8_t)((c & 31) * 255 / 31); }
                    nc++;
                }
            }
            if (!(k & 15)) GIF_YIELD();
        }
        if (ok && nc > 256) {                       /* too many: 256 picked from the clip (median cut) */
            /* counts in 16 bits (they only weigh the colours) and a list of exactly the colours used: ~130 KB of PSRAM,
             * not 384; without it the even 6 x 7 x 6 cube as before, so the clip is still written */
            uint16_t *cnt = GIF_ALLOC(65536 * sizeof(uint16_t)), *cols = NULL;
            int m = 0;
            if (cnt) {
                memset(cnt, 0, 65536 * sizeof(uint16_t));
                for (int k = 0; k < n && ok; k++) {
                    const uint16_t *fr = get(ctx, k);
                    if (!fr) { ok = false; break; }
                    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint16_t *q = &cnt[fix(fr[y * pitch + x], bgr, inv)]; if (*q < 0xFFFF) (*q)++; }
                    if (!(k & 15)) GIF_YIELD();
                }
                for (int c = 0; c < 65536; c++) m += cnt[c] != 0;
                cols = GIF_ALLOC((size_t)m * sizeof(uint16_t));
            }
            if (ok && cnt && cols) {
                m = 0;
                for (int c = 0; c < 65536; c++) if (cnt[c]) cols[m++] = (uint16_t)c;
                memset(pal, 0, 768);
                median_cut(cols, m, cnt, pal, map);
            } else if (ok) {                        /* (no room for that: the even cube) */
                for (int r = 0; r < 6; r++) for (int gg = 0; gg < 7; gg++) for (int b = 0; b < 6; b++) {
                    const int i = r * 42 + gg * 6 + b;
                    pal[i * 3] = (uint8_t)(r * 255 / 5); pal[i * 3 + 1] = (uint8_t)(gg * 255 / 6); pal[i * 3 + 2] = (uint8_t)(b * 255 / 5);
                }
                for (int c = 0; c < 65536; c++) {
                    const int r = (((c >> 11) & 31) * 5 + 15) / 31, gg = (((c >> 5) & 63) * 6 + 31) / 63, b = ((c & 31) * 5 + 15) / 31;
                    map[c] = (uint8_t)(r * 42 + gg * 6 + b);
                }
            }
            free(cnt); free(cols);
        }
        if (ok) { g.f = fopen(tmp, "wb"); ok = g.f != NULL; }
    }
    if (ok) {
        static char vbuf[4096];
        setvbuf(g.f, vbuf, _IOFBF, sizeof vbuf);
        put(&g, "GIF89a", 6);
        put16(&g, (unsigned)(w * sc)); put16(&g, (unsigned)(h * sc));
        const uint8_t lsd[3] = { 0xF7, 0, 0 };      /* global table, 8 bits, 256 entries */
        put(&g, lsd, 3); put(&g, pal, 768);
        static const uint8_t loop[19] = { 0x21, 0xFF, 0x0B, 'N','E','T','S','C','A','P','E','2','.','0', 0x03, 0x01, 0x00, 0x00, 0x00 };
        put(&g, loop, sizeof loop);
        for (int k = 0; k < n && g.ok; k++) {
            const uint16_t *fr = get(ctx, k);
            if (!fr) { g.ok = false; break; }
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) cur[y * w + x] = map[fix(fr[y * pitch + x], bgr, inv)];
            int x0 = 0, y0 = 0, x1 = w - 1, y1 = h - 1;
            if (k) {                                /* only the rectangle that changed */
                x0 = w; y0 = h; x1 = -1; y1 = -1;
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (cur[y * w + x] != prev[y * w + x]) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
                if (x1 < 0) { x0 = y0 = x1 = y1 = 0; }   /* (nothing changed: one pixel, keeps the frame's delay) */
            }
            const unsigned d = delay_cs[k] < 2 ? 2 : delay_cs[k];
            const uint8_t gce[8] = { 0x21, 0xF9, 0x04, 0x04, (uint8_t)d, (uint8_t)(d >> 8), 0x00, 0x00 };   /* do not dispose */
            put(&g, gce, 8);
            uint8_t id[10] = { 0x2C, (uint8_t)(x0 * sc), (uint8_t)((x0 * sc) >> 8), (uint8_t)(y0 * sc), (uint8_t)((y0 * sc) >> 8),
                               (uint8_t)((x1 - x0 + 1) * sc), (uint8_t)(((x1 - x0 + 1) * sc) >> 8),
                               (uint8_t)((y1 - y0 + 1) * sc), (uint8_t)(((y1 - y0 + 1) * sc) >> 8), 0x00 };
            put(&g, id, 10);
            lzw_image(&g, cur, w, x0, y0, x1 - x0 + 1, y1 - y0 + 1, sc);
            uint8_t *t = prev; prev = cur; cur = t;
            if (progress) progress((k + 1) * 100 / n);
            GIF_YIELD();
        }
        uint8_t end = 0x3B; put(&g, &end, 1);
        ok = g.ok;
        if (fclose(g.f) != 0) ok = false;
    }
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
    free(map); free(seen); free(cur); free(prev); free(g.htab); free(g.ctab); free(pal);
    return ok;
}
typedef struct { uint16_t *const *frames; } ArrSrc;
static const uint16_t *arr_get(void *ctx, int k) { return ((ArrSrc *)ctx)->frames[k]; }
bool gif_write(const char *path, int w, int h, int pitch, int sc, uint16_t *const *frames, const uint16_t *delay_cs, int n,
               bool bgr, bool inv, void (*progress)(int pct))
{
    ArrSrc a = { frames };
    return gif_write_src(path, w, h, pitch, sc, arr_get, &a, delay_cs, n, bgr, inv, progress);
}
