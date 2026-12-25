/*
 * The depth copies behind host/occl.c (gfx_gx_occl.h).
 *
 * A copy is a rectangle of the EFB's depth as a Z16 texture: the high 16 of
 * its 24 bits in 4x4 tiles of 32 bytes. With the game's near plane of 0.1
 * yalms a step of 16 bits is 0.015 yalms at 10 yalms and 0.4 at 50.
 *
 * libogc sends the copies, then wl_gx_invalidate_shadow has the next draw
 * send its state again: a depth copy rewrites the PE control register from
 * libogc's own idea of it.
 */
#include "gfx_gx_occl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"

#if defined(FFXI_WII)
#include <malloc.h>
#include <ogc/gx.h>

#include "wl/platform/platform.h"
#include "wl/platform/wii/gx_wii_internal.h"

static void copy_begin(void *mem, uint32_t bytes)
{
	wl_gpu_buffer_invalidate(mem, bytes);
	wl_gx_wii_copy_filter(false);
}

static void copy_strip(void *to, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	GX_SetTexCopySrc((u16)x, (u16)y, (u16)w, (u16)h);
	GX_SetTexCopyDst((u16)w, (u16)h, GX_TF_Z16, GX_FALSE);
	GX_CopyTex(to, GX_FALSE);
}

static uint32_t copy_end(void)
{
	GX_PixModeSync();
	wl_gx_wii_copy_filter(true);
	wl_gx_wii_note_commands();
	wl_gx_invalidate_shadow();
	return wl_gx_fence();
}

static int copy_done(uint32_t fence)
{
	return wl_gx_fence_passed(fence);
}
#else
#include <malloc.h>
#endif

/* The EFB. The game's world is 512x512 of it, whatever the picture's size. */
enum { EFB_W = 640, EFB_H = 528 };

struct gfx_occl_stats gfx_occl_st;

struct ask {
	uint32_t actor;
	int keen;
	struct occl_box box;
};

struct sent {
	uint32_t actor, frame;
	int ok;
	struct occl_plan plan;
};

static struct {
	uint8_t *mem;
	uint32_t nask, nsent, fence;
	struct occl_order order;
	struct ask ask[OCCL_ASKS];
	struct sent sent[OCCL_ASKS];
} g_oc;

int gfx_occl_set(int on)
{
	g_oc.nask = 0;
	if (on && !g_oc.mem) {
		g_oc.mem = (uint8_t *)memalign(32, OCCL_BYTES);
		if (!g_oc.mem)
			rt_log("[occl] no memory for the depth\n");
	}
	/* The block stays: the GPU may still be writing it. */
	return on && g_oc.mem;
}

void gfx_occl_ask(uint32_t actor, const struct occl_box *box, int keen)
{
	struct ask *a;

	if (!g_oc.mem)
		return;
	/* A frame with no scene leaves its asks behind. */
	if (g_oc.nask && g_oc.ask[0].box.frame != box->frame)
		g_oc.nask = 0;
	gfx_occl_st.asks++;
	if (g_oc.nask == OCCL_ASKS) {
		gfx_occl_st.why[OCCL_FULL]++;
		return;
	}
	a = &g_oc.ask[g_oc.nask++];
	a->actor = actor;
	a->keen = !!keen;
	a->box = *box;
}

static float word_float(uint32_t u)
{
	float f;

	memcpy(&f, &u, 4);
	return f;
}

/*
 * Strips one below the other are one copy: the tiles lie the same way. x, y:
 * where the scene starts in the EFB.
 */
static void copy_plan(const struct occl_plan *p, uint32_t x, uint32_t y)
{
	const uint32_t strip = p->w / 4u * OCCL_TILE;
	uint32_t i, n;

	for (i = 0; i < p->strips; i += n) {
		for (n = 1; i + n < p->strips; n++)
			if (p->y[i + n] != p->y[i] + 4 * n)
				break;
		copy_strip(g_oc.mem + p->at + i * strip, x + p->x, y + p->y[i],
			   p->w, 4 * n);
		gfx_occl_st.copies++;
	}
}

static uint32_t plan_one(const struct ask *a, struct sent *s,
			 const struct occl_view *v, uint32_t at)
{
	enum occl_why why = occl_plan(&a->box, v, &s->plan);

	if (why == OCCL_OK && at + s->plan.bytes > OCCL_BYTES)
		why = OCCL_FULL;
	gfx_occl_st.why[why]++;
	s->actor = a->actor;
	s->frame = a->box.frame;
	s->ok = why == OCCL_OK;
	s->plan.at = at;
	return s->ok ? s->plan.bytes : 0;
}

/*
 * The hidden actors first, as one without an answer is drawn. Then the
 * others, from another one each frame, so that all get their turn.
 */
static uint32_t plan_all(const struct occl_view *v)
{
	const uint32_t n = g_oc.nask, turn = g_oc.ask[0].box.frame;
	uint32_t i, k, at = 0;
	int keen;

	g_oc.nsent = 0;
	for (keen = 1; keen >= 0; keen--)
		for (k = 0; k < n; k++) {
			i = (k + turn) % n;
			if (g_oc.ask[i].keen == keen)
				at += plan_one(&g_oc.ask[i],
					       &g_oc.sent[g_oc.nsent++], v, at);
		}
	g_oc.nask = 0;
	return at;
}

void gfx_occl_scene(uint32_t w, uint32_t h, const GfxScene *s)
{
	const uint32_t x = s->vp[0] & ~1u, y = s->vp[1] & ~1u;
	struct occl_view v;
	uint32_t i, bytes;

	if (!g_oc.nask)
		return;
	/*
	 * The box's depths are Direct3D's before the viewport, so only a
	 * viewport of all depths can be compared with them.
	 */
	if (word_float(s->vp[4]) != 0.0f || word_float(s->vp[5]) != 1.0f ||
	    w > EFB_W || h > EFB_H || s->vp[0] + s->vp[2] > w ||
	    s->vp[1] + s->vp[3] > h || s->proj[11] == 0.0f) {
		static int told;

		if (!told++)
			rt_log("[occl] this scene's depth cannot be read: %u x %u at %u, %u of %u x %u, depths %g to %g, w by %g\n",
			       (unsigned int)s->vp[2], (unsigned int)s->vp[3],
			       (unsigned int)s->vp[0], (unsigned int)s->vp[1],
			       (unsigned int)w, (unsigned int)h,
			       (double)word_float(s->vp[4]),
			       (double)word_float(s->vp[5]),
			       (double)s->proj[11]);
		g_oc.nask = 0;
		return;
	}
	if (g_oc.nsent)
		gfx_occl_st.late++;
	/* The scene may be less than its target: 512x384 of 512x512. */
	v.w = s->vp[2] & ~3u;
	v.h = s->vp[3] & ~3u;
	v.focal = 0.5f * fmaxf(fabsf(s->proj[5]) * (float)v.h,
			       fabsf(s->proj[0]) * (float)v.w);
	v.za = s->proj[10] / s->proj[11];
	v.zb = s->proj[14] / fabsf(s->proj[11]);
	bytes = plan_all(&v);
	g_oc.fence = 0;
	if (!bytes)
		return;
	gfx_occl_st.scenes++;
	gfx_occl_st.bytes += bytes;
	copy_begin(g_oc.mem, bytes);
	for (i = 0; i < g_oc.nsent; i++)
		if (g_oc.sent[i].ok)
			copy_plan(&g_oc.sent[i].plan, x, y);
	g_oc.fence = copy_end();
}

int gfx_occl_answers(gfx_occl_fn fn)
{
	uint32_t i, n = g_oc.nsent;

	if (!n)
		return 1;
	if (g_oc.fence && !copy_done(g_oc.fence))
		return 0;
	g_oc.nsent = 0;
	for (i = 0; i < n; i++) {
		const struct sent *s = &g_oc.sent[i];
		int hidden = 0;

		if (s->ok && !g_oc.order.known) {
			occl_order_vote(&g_oc.order, g_oc.mem + s->plan.at,
					s->plan.bytes);
			if (g_oc.order.known)
				rt_log("[occl] depths come %s byte first\n",
				       g_oc.order.votes > 0 ? "high" : "low");
		}
		if (s->ok && g_oc.order.known)
			hidden = occl_hidden(&s->plan, g_oc.mem,
					     g_oc.order.votes < 0,
					     &gfx_occl_st.tiles);
		fn(s->actor, s->frame, hidden);
	}
	return 1;
}
