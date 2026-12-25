/* Every function of the unit by address, for calls through a pointer. */
#pragma once

#include "guest.h"

struct ps2load_fn {
	uint32_t a;
	GuestFn f;
};
extern const struct ps2load_fn g_ps2load_fns[];
extern const unsigned int g_ps2load_fn_count;
