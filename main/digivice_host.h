// SPDX-License-Identifier: GPL-3.0-or-later
/* (TamaNest 2026-12-30) What Rurounik's Digivice session (digivice_session.inc, from his R71-R78 tree) takes from the
 * rest of his firmware, for TamaNest's main.c: the worker states and helpers of his Tamagezi session, his PCM
 * streamer (tamagezi_audio.inc, his file unchanged), the Nano type (not ported: always NULL here) and the Digimon
 * link. The board-to-board Digivice link is not ported yet (it needs his newer link code, which also changes the
 * Digimon Color battles): the contact never opens, the keys pass straight through. */
#pragma once
enum { TG_RUN, TG_PAUSE, TG_STOP, TG_PARKED, TG_DONE };
static inline unsigned tg_get(const unsigned *p) { return __atomic_load_n(p,__ATOMIC_ACQUIRE); }
static inline void tg_put(unsigned *p,unsigned v) { __atomic_store_n(p,v,__ATOMIC_RELEASE); }

typedef struct Nano Nano;            /* not ported */
#define NANO_SAVE ".nano.sav"
static inline bool nano_save(Nano *n,const char *p) { (void)n; (void)p; return false; }
static inline bool nano_load(Nano *n,const char *p) { (void)n; (void)p; return false; }
static inline void nano_reset(Nano *n) { (void)n; }

typedef struct { Dmc *dmc; Digivice *dv; } DcGuest;
static inline void dv_host_radio_step(DcWire *w,DcGuest g,DmcPins pins,int64_t now) { (void)w; (void)g; (void)pins; (void)now; }
static inline uint8_t dv_host_wire_keys(DcWire *w,uint8_t keys,int64_t now,uint8_t confirm,uint8_t cancel)
{ (void)w; (void)now; (void)confirm; (void)cancel; return keys; }
#define dc_radio_step(w,g,p,n) dv_host_radio_step(w,g,p,n)
#define dc_wire_keys(w,k,n,c,x) dv_host_wire_keys(w,k,n,c,x)
