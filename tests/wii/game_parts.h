/*
 * What host64.c takes from the console in a be-game build, which has the
 * Wii's native game parts but no pager and no GX (game_parts.c).
 */
#pragma once

#include "guest.h"
#include "gxchars.h"
#include "mmu_wii.h"

int xi_ps2_limits(void); /* host/modern.c */
int xi_chars_cap_mode(void);
uint8_t gwin_kind(uint32_t ea); /* runtime/portable/gwin.c */

extern GuestFn rt_wrap_res_find, rt_wrap_res_next, rt_wrap_res_under;
extern GuestFn rt_wrap_res_prev;
extern const GuestFn rt_orig_res_find, rt_orig_res_next, rt_orig_res_under;
extern const GuestFn rt_orig_res_prev;
