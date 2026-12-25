/* The game's effect functions by address, made by tools/build_wii.py. */
#pragma once

#include "guest.h"

struct FxFn {
	uint32_t a;
	GuestFn f;
};
extern const struct FxFn fx_fns[];
extern const unsigned int fx_fn_count;
