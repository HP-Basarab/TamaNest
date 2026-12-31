/* Pokemon mini: waking a game from its own sleep (2026-12-31, a player: "times out to a blank screen and will not work
 * again unless RESTART ROM"). Found on the Mac with Pokemon Breeder mini (PokeMini core, scratchpad pmhost): asleep,
 * the game only wakes from the console's POWER button pressed TWICE - a first press held ~0.4 s or more lights the
 * screen only while held, a second press then wakes it - and the second press must come while the game looks at its
 * buttons, so after a long sleep a fixed pattern can miss. So: POWER held 500 ms, released 250 ms, tapped 150 ms, then
 * up to 600 ms to see the screen stay on; else again, at most PMW_TRIES times. Never pressed while the screen is on
 * (POWER then switches the game off). Times are game time. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define PMW_TRIES 6
typedef struct { uint8_t st, tries; uint32_t t; } PmWake;   /* st 0 idle, 1 hold, 2 gap, 3 tap, 4 check */
static inline void pmw_start(PmWake *w) { w->st = 1; w->tries = 0; w->t = 0; }
static inline bool pmw_busy(const PmWake *w) { return w->st != 0; }
/* one step of `us` game time; returns the POWER state to give the game (0x80 pressed, 0 released) */
static inline uint8_t pmw_step(PmWake *w, uint32_t us, bool display_on)
{
    w->t += us;
    switch (w->st) {
    case 1: if (w->t >= 500000u) { w->st = 2; w->t = 0; } return w->st == 1 ? 0x80 : 0;
    case 2: if (w->t >= 250000u) { w->t = 0; w->st = display_on ? 4 : 3; } return w->st == 3 ? 0x80 : 0;
    case 3: if (w->t >= 150000u) { w->st = 4; w->t = 0; } return w->st == 3 ? 0x80 : 0;
    case 4:
        if (w->t >= 600000u) {
            if (display_on) { w->st = 0; return 0; }               /* awake */
            if (++w->tries >= PMW_TRIES) { w->st = 0; return 0; }   /* gave up */
            w->st = 1; w->t = 0; return 0x80;
        }
        return 0;
    }
    return 0;
}
