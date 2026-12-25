/* What wii_xlat_diff.c gives the translations it runs, and asks of them. */
#pragma once
#include "runtime.h"

/* An indirect call: returns what the callee would, or ends the run. */
void xd_indirect(struct Guest *g, uint32_t target);
/* The translation stopped at an address. Does not return. */
void xd_fatal(uint32_t at);
/* 64 turns of a loop. Ends the run after too many. */
void xd_turn(void);

/* In each translation: its guest window, and its functions. */
void xd_init(unsigned char *base, const RtEntry **table, unsigned int *count);
