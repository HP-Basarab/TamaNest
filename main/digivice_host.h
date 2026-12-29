// SPDX-License-Identifier: GPL-3.0-or-later
/* (TamaNest 2026-12-30) What Rurounik's Digivice session (digivice_session.inc, from his R71-R78 tree) takes from the
 * rest of his firmware, for TamaNest's main.c: the worker states and helpers of his Tamagezi session, his PCM
 * streamer (tamagezi_audio.inc, his file unchanged) and the Nano type (not ported: always NULL here). The
 * board-to-board link is his R78 one (dmc_link.h, mix_now.c, mix_air.c), shared with Digimon Color / Pendulum Color. */
#pragma once
enum { TG_RUN, TG_PAUSE, TG_STOP, TG_PARKED, TG_DONE };
static inline unsigned tg_get(const unsigned *p) { return __atomic_load_n(p,__ATOMIC_ACQUIRE); }
static inline void tg_put(unsigned *p,unsigned v) { __atomic_store_n(p,v,__ATOMIC_RELEASE); }

typedef struct Nano Nano;            /* not ported */
#define NANO_SAVE ".nano.sav"
static inline bool nano_save(Nano *n,const char *p) { (void)n; (void)p; return false; }
static inline bool nano_load(Nano *n,const char *p) { (void)n; (void)p; return false; }
static inline void nano_reset(Nano *n) { (void)n; }

