/*
 * Characters hidden behind scenery left out, as on the PS2. FFXI_OCCL:
 *
 *   0 or unset  the game's test always says visible
 *   1           the test is answered from last frame's depth: a hidden actor
 *               has no mesh, no ground shadow, no name and, with
 *               FFXI_PS2_POSE, no pose
 *   2           the same, and OnDraw is not run for a hidden actor on three
 *               frames of four: its lights are left out too
 *   dry         everything is tested and counted, nothing is hidden
 *
 * Never hidden: the player, their target, everyone during an event, and what
 * the game itself never tests (its two flags of an actor).
 */
#pragma once

#include "guest.h"

/* At the start: reads FFXI_OCCL and sets the OnDraw wrap. */
void occl_setup(void);
/* 0, 1, 2 or -2 for dry, between frames. -1: this build has none. */
int occl_set(int on);
int occl_get(void);

/*
 * The wrap of the game's test (0x1006c110) asks this first. Returns 1 when
 * the call is an actor's and the actor is hidden: the test's answer is 0.
 */
int occl_probe(Guest *g);

/* At each present: a new frame, and the [occl] line every 5 s. */
void occl_frame(void);

struct occl_stats {
	uint32_t probes, exempt, hidden; /* the game's tests of actors */
	uint32_t undrawn; /* OnDraw calls left out */
	uint32_t answers, behind; /* answers in, and those that said hidden */
	uint32_t jumps; /* frames the camera jumped */
	uint64_t ns;
};
extern struct occl_stats occl_st;

extern GuestFn rt_wrap_dispobj_ondraw;
extern const GuestFn rt_orig_dispobj_ondraw;
