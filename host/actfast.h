/*
 * Small per-frame routines of the actors, the menus' items and the sound
 * decoder as native code. FFXI_ACTFAST:
 *
 *   0 or unset  the game's own
 *   1           every part below
 *   a list      only the named parts, as in "scan,items"
 *   dry         items only: the game's code runs, and each call the gate
 *               would have skipped is checked for a change
 *
 * The parts:
 *
 *   adpcm  the 4-bit sound decoder
 *   items  KmItem::Proc, which walks 81 slots of each container every frame
 *   scan   loops over the 2,304-entry actor table and two lists like it:
 *          runs of empty entries are skipped at once
 */
#pragma once

#include "guest.h"

/* At the start: reads FFXI_ACTFAST and sets the wraps and hooks. */
void actfast_setup(void);
/* Every part on or off between frames. -1: this build has none. -2: dry. */
int actfast_set(int on);
int actfast_get(void);
/* At each present: the [actfast] line every 5 s while a part is on. */
void actfast_frame(void);

struct actfast_stats {
	uint32_t adpcm, adpcm_game; /* calls native, and left to the game */
	uint32_t items, items_gated; /* native calls, and those skipped */
	uint32_t items_checked; /* skips that were checked for a change */
	uint32_t items_late; /* checks that found one */
	uint32_t scans, scan_skipped; /* hook calls, empty entries skipped */
};
extern struct actfast_stats actfast_st;

/* The translation's wrap and hook slots this module uses. */
extern GuestFn rt_wrap_act_adpcm, rt_wrap_act_find, rt_wrap_act_items;
extern const GuestFn rt_orig_act_adpcm, rt_orig_act_items;
extern GuestFn rt_hook_act_atel1, rt_hook_act_atel2, rt_hook_act_bucket1,
	rt_hook_act_bucket2, rt_hook_act_bucket3, rt_hook_act_bucket4,
	rt_hook_act_bucket5, rt_hook_act_compass, rt_hook_act_party,
	rt_hook_act_target;
