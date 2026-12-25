/*
 * The depth a character is tested against (host/occl.c): strips of GX's depth
 * buffer copied out when the frame's scene is done, and read the frame after.
 * Nothing waits for the GPU. A copy it has not finished gives no answer yet.
 */
#pragma once

#include <stdint.h>

#include "gfx.h"
#include "occl_core.h"

struct gfx_occl_stats {
	uint32_t asks, why[OCCL_WHYS]; /* the asks, by what became of them */
	uint32_t scenes, copies, bytes; /* scenes copied, copies, their bytes */
	uint32_t late; /* scenes whose answers the next scene's copy dropped */
	uint32_t tiles; /* cache lines read */
};
extern struct gfx_occl_stats gfx_occl_st;

/* Takes or gives back the 64 KB. Returns whether it is on. */
int gfx_occl_set(int on);

/*
 * Asks about a box of the frame being drawn. keen: the actor is hidden now,
 * so it is served first.
 */
void gfx_occl_ask(uint32_t actor, const struct occl_box *box, int keen);

/* gfx_scene_done calls this with the size of the scene's target. */
void gfx_occl_scene(uint32_t w, uint32_t h, const GfxScene *s);

/*
 * Gives the last scene's answers, once, when the GPU is done with the copy.
 * Returns 0 while it is not. Every ask gets one: hidden is 0 for a box that
 * could not be tested.
 */
typedef void (*gfx_occl_fn)(uint32_t actor, uint32_t frame, int hidden);
int gfx_occl_answers(gfx_occl_fn fn);

#if !defined(FFXI_WII)
/* The test's GPU (tests/wii/wii_occl_test.c). */
void copy_begin(void *mem, uint32_t bytes);
void copy_strip(void *to, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
uint32_t copy_end(void);
int copy_done(uint32_t fence);
#endif
