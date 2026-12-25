/*
 * The drawing of effects (particles, glows, smoke, water) as native code:
 * the walk of the depth-sorted list and each element's draw. FFXI_FXDRAW=1
 * turns it on, 2 also leaves out the draws of fully faded elements. Off by
 * default.
 */
#pragma once

#include <stdint.h>

#include "guest.h"

/* At the start (host64.c): reads the variable and sets the wrap. */
void fxdraw_setup(void);
/* 2, 1 native, 0 the game's. -1: this build has no wrap. */
int fxdraw_set(int on);
int fxdraw_get(void);
/* At each present (host64.c): the [fxdraw] line every 5 s while it is on. */
void fxdraw_frame(void);

/* Why the game draws an element, or a whole list, itself. */
enum FxDrawWhy {
	FXD_OURS,
	FXD_NODE, /* another kind of node, as a lens flare */
	FXD_LIT,
	FXD_BLEND, /* needs the frame's own alpha */
	FXD_KIND, /* another class's draw */
	FXD_ORPHAN, /* its generator is gone */
	FXD_BLOCKS, /* a state block the game has yet to make */
	FXD_LIST_HOOK,
	FXD_LIST_SETUP, /* an object is missing or not the known one */
	FXD_LIST_MATRIX, /* D3DX has yet to pick its matrix product */
	FXD_LIST_BLOCKS,
	FXD_WHYS
};

/* Counts since the start. */
struct FxDrawStats {
	uint32_t lists, elems, game, draws, culled, faded, shimmers;
	uint32_t asked, set; /* device states: the game's, those sent on */
	uint32_t why[FXD_WHYS];
	uint32_t other; /* the last FXD_NODE's or FXD_KIND's function */
};
void fxdraw_stats(struct FxDrawStats *out);

/* The translation's slot for the wrap. */
extern GuestFn rt_wrap_fx_list;
extern const GuestFn rt_orig_fx_list;
