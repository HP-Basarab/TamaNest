#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Animated GIF (RECORD GIF). frames: n pictures of w x h RGB565 game pixels, rows pitch values apart; delay_cs: each
 * frame's time in 1/100 s; sc: size of a game pixel in the GIF; bgr / inv: the game LCD's colour order / inversion.
 * progress (may be NULL) gets 0..100. Writes path via path.tmp. */
bool gif_write(const char *path, int w, int h, int pitch, int sc, uint16_t *const *frames, const uint16_t *delay_cs, int n,
               bool bgr, bool inv, void (*progress)(int pct));
