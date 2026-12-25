/*
 * The effects' idle and move side as native code: a generator's tick, an
 * element's tick, the element interpreter's usual codes and the ring's
 * vertices. Off by default.
 *  - FFXI_FXFAST=1 turns it on, the same as the game's bit for bit.
 *  - FFXI_FXFAST=2 also leaves out a matrix that each draw makes again.
 *  - FFXI_FXFAST_DRY=1 runs the game's element interpreter and compares.
 */
#pragma once

#include <stdint.h>

#include "guest.h"

/* At the start (host64.c): reads the variables and sets the wraps. */
void fxfast_setup(void);
/*
 * 1 or 2 native, 0 the game's. -1: this build has no wraps. -2: the dry
 * check is on.
 */
int fxfast_set(int on);
int fxfast_get(void);
/* The dry check's differences and the calls it compared. */
unsigned int fxfast_dry_bad(void);
unsigned int fxfast_dry_calls(void);
/* At each present (host64.c): the [fxfast] line every 5 s while it is on. */
void fxfast_frame(void);

/* The translation's slots for the wraps. */
extern GuestFn rt_wrap_fx_sysidle, rt_wrap_fx_idle, rt_wrap_fx_exec;
extern GuestFn rt_wrap_fx_move, rt_wrap_fx_move_vu, rt_wrap_fx_move_vum;
extern GuestFn rt_wrap_fx_elem_idle, rt_wrap_fx_ring;
extern const GuestFn rt_orig_fx_sysidle, rt_orig_fx_idle, rt_orig_fx_exec;
extern const GuestFn rt_orig_fx_move, rt_orig_fx_move_vu, rt_orig_fx_move_vum;
extern const GuestFn rt_orig_fx_elem_idle, rt_orig_fx_ring;
