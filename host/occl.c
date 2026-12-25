/*
 * The game's side of the hidden character test (occl.h). The sums are in
 * occl_core.h, the depth copies in gfx_gx_occl.c.
 *
 * The PC client kept the PS2's test, but moved it: OnMove clips an actor by
 * the view alone, and OnDraw draws the box's rectangle at the box's depth
 * into a small target and counts the pixels that pass (0x1006c110). Each
 * actor is tested every fourth frame, or at once when +0x9f8 is set. The
 * answer is kept at +0x9f4. At 0 OnDraw takes its hidden path: it sets the
 * hidden bit and returns before the mesh and the shadow.
 *
 * A frame here:
 *
 *   OnMove   the game puts the box on the screen: +0x8f8 to +0x917
 *   OnDraw   occl_probe asks for this frame's depth, and answers from the
 *            frames before
 *   the end of the scene copies the depth
 */
#include "occl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "runtime.h"

struct occl_stats occl_st;

#if (defined(FFXI_WII) || defined(OCCL_TEST)) &&                              \
	defined(FFXI_WRAP_PROBE_TEST) && defined(FFXI_WRAP_DISPOBJ_ONDRAW) && \
	defined(FFXI_ACTOR_TABLE) && defined(FFXI_REF_PLAYER) &&              \
	defined(FFXI_REF_TARGET) && defined(FFXI_POSE_CAMERA) &&              \
	defined(FFXI_FX_FULL) && defined(FFXI_SCENE_DEV)
#define HAVE_OCCL 1
#endif

#ifdef HAVE_OCCL
#include "gfx_gx_occl.h"

enum {
	PROBE_TEST = 0x1006c110, /* the build these offsets are of */
	ON_DRAW = 0x100cbb20,
	RET_ON_DRAW = 0x100cc3cd, /* the test's return into OnDraw */
	FIRST_PERSON = 0x10485d10, /* XiControlActor::is_first_person_view */
	TRACKS = 64
};

/* The offsets of an actor. */
enum {
	A_CASTER = 0x68, /* effects attached to it, as caster or target */
	A_TARGET = 0x6c,
	A_PREV_HIDE = 0xb0,
	A_HIDE = 0xb2,
	A_ALPHA_BASE = 0x59c,
	A_ALPHA_NEAR = 0x664,
	A_KZ_STATUS = 0x6a4, /* 0x10: posed at least once */
	A_PROBE = 0x8f0,
	A_BOX_MIN = 0x8f8, /* x, y, the nearest corner's depth */
	A_BOX_MAX = 0x908,
	A_TEST_NOW = 0x9f8
};

static int g_on, g_dry;
static uint32_t g_frame = 1;
static struct occl_track g_track[TRACKS];

/* This frame's, found at its first test. */
static struct {
	uint32_t frame, player, target;
	int waiting; /* for the last scene's answers */
	int all; /* nobody is hidden this frame */
	int have_eye;
	float eye[3], step, w, h;
} g_now;

static struct occl_track *track_of(uint32_t actor, int make)
{
	struct occl_track *t, *old = g_track;

	for (t = g_track; t < g_track + TRACKS; t++) {
		if (t->actor == actor)
			return t;
		if (g_frame - t->used > g_frame - old->used)
			old = t;
	}
	if (!make)
		return NULL;
	memset(old, 0, sizeof(*old));
	old->actor = actor;
	return old;
}

static void answer(uint32_t actor, uint32_t frame, int hidden)
{
	struct occl_track *t = track_of(actor, 0);

	occl_st.answers++;
	occl_st.behind += hidden;
	if (t)
		occl_note(t, frame, hidden);
}

/* The actor a reference names, as the game's GetControlActor finds it. */
static uint32_t ref_actor(uint32_t ref)
{
	uint32_t i = rd32(ref + RD + 4), id = rd32(ref + RD + 8), b;

	if (i >= 0x900 || !id)
		return 0;
	b = rd32(FFXI_ACTOR_TABLE + RD + 4 * i);
	return b && rd32(b + 0x78) == id ? rd32(b + 0xa0) : 0;
}

/*
 * A player drawn see-through, as when the camera is close. Its depth is in the
 * buffer, but the others show through it. In first person it is not drawn.
 */
static int see_through(uint32_t player)
{
	if (rd8(FIRST_PERSON + RD))
		return 0;
	return rdf32(player + A_ALPHA_NEAR) < 0.8f ||
	       rdf32(player + A_ALPHA_BASE) < 1.0f;
}

static void camera_step(void)
{
	uint32_t scene = rd32(FFXI_POSE_CAMERA + RD),
		 cam = scene ? rd32(scene + 0x50) : 0;
	float e[3], d = 0.0f;
	int i;

	if (!cam) {
		g_now.have_eye = 0;
		g_now.all = 1;
		return;
	}
	for (i = 0; i < 3; i++) {
		e[i] = rdf32(cam + 0x44 + 4 * i);
		d += (e[i] - g_now.eye[i]) * (e[i] - g_now.eye[i]);
		g_now.eye[i] = e[i];
	}
	/* Over 2 yalms in a frame is a cut. The old depth says nothing. */
	if (!g_now.have_eye || !(d <= 4.0f)) {
		occl_st.jumps++;
		memset(g_track, 0, sizeof(g_track));
		d = 0.0f;
	}
	g_now.have_eye = 1;
	g_now.step = sqrtf(d);
}

static void frame_begin(void)
{
	uint32_t dev, mode;

	if (g_now.frame == g_frame) {
		if (g_now.waiting)
			g_now.waiting = !gfx_occl_answers(answer);
		return;
	}
	g_now.frame = g_frame;
	g_now.waiting = !gfx_occl_answers(answer);
	g_now.player = ref_actor(FFXI_REF_PLAYER);
	g_now.target = ref_actor(FFXI_REF_TARGET);
	g_now.all = !g_now.player || rd8(FFXI_FX_FULL + RD) ||
		    see_through(g_now.player);
	camera_step();
	/* The size the game's rectangles are of. */
	dev = rd32(FFXI_SCENE_DEV + RD);
	mode = dev + 0x98 + 24 * rd8(dev + 0x158);
	g_now.w = (float)rd32(mode + 8);
	g_now.h = (float)rd32(mode + 12);
}

static int exempt(uint32_t actor)
{
	return g_now.all || actor == g_now.player || actor == g_now.target;
}

static void ask(uint32_t actor, int keen)
{
	struct occl_box b;

	b.x0 = rdf32(actor + A_BOX_MIN) / g_now.w;
	b.y0 = rdf32(actor + A_BOX_MIN + 4) / g_now.h;
	b.x1 = rdf32(actor + A_BOX_MAX) / g_now.w;
	b.y1 = rdf32(actor + A_BOX_MAX + 4) / g_now.h;
	b.z = rdf32(actor + A_BOX_MIN + 8);
	b.step = g_now.step;
	b.frame = g_frame;
	gfx_occl_ask(actor, &b, keen);
}

int occl_probe(Guest *g)
{
	uint32_t actor;
	struct occl_track *t;
	uint64_t t0;
	int hidden = 0;

	/* Nine arguments and two saved registers above the return address. */
	if (!g_on || rd32(g->esp + 48) - RD != RET_ON_DRAW)
		return 0;
	t0 = rt_monotonic_ns();
	actor = g->ecx - A_PROBE;
	occl_st.probes++;
	frame_begin();
	if (exempt(actor)) {
		occl_st.exempt++;
	} else {
		t = track_of(actor, 1);
		t->used = g_frame;
		hidden = occl_is_hidden(t, g_frame);
		ask(actor, hidden);
		/* Again next frame, not at the actor's turn in four. */
		if (t->run)
			wr8(actor + A_TEST_NOW, 1);
	}
	occl_st.hidden += hidden;
	occl_st.ns += rt_monotonic_ns() - t0;
	return hidden && !g_dry;
}

/*
 * An actor hidden for some frames is left out of OnDraw, as the PS2's SysDraw
 * leaves it out. Every fourth frame the game's own path runs, for what it
 * checks before its test.
 */
static int leave_out(uint32_t actor)
{
	struct occl_track *t = track_of(actor, 0);

	if (!t || !t->run || !((g_frame + (actor >> 4)) & 3))
		return 0;
	frame_begin();
	if (!occl_is_hidden(t, g_frame) || exempt(actor) ||
	    rd32(actor + A_CASTER) || rd32(actor + A_TARGET) ||
	    !(rd32(actor + A_KZ_STATUS) & 0x10))
		return 0;
	t->used = g_frame;
	ask(actor, 1);
	wr8(actor + A_TEST_NOW, 1);
	wr8(actor + A_PREV_HIDE, 1);
	wr8(actor + A_HIDE, rd8(actor + A_HIDE) | 1);
	return 1;
}

static void on_draw(Guest *g)
{
	uint64_t t0 = rt_monotonic_ns();
	int out = leave_out(g->ecx);

	occl_st.ns += rt_monotonic_ns() - t0;
	if (!out) {
		RT_NEXT(dispobj_ondraw, on_draw, g);
		return;
	}
	occl_st.undrawn++;
	rt_return(g, g->eax, 0);
}

int occl_set(int on)
{
	const uint32_t test = FFXI_WRAP_PROBE_TEST;
	const uint32_t draw = FFXI_WRAP_DISPOBJ_ONDRAW;

	if (test != PROBE_TEST || draw != ON_DRAW)
		return -1;
	g_dry = on == -2;
	g_on = on ? gfx_occl_set(1) : 0;
	if (g_on && on > 1)
		g_on = 2;
	memset(g_track, 0, sizeof(g_track));
	g_now.have_eye = 0;
	RT_WRAP_IF(dispobj_ondraw, g_on == 2, RT_ORDER_LATE, on_draw);
	return occl_get();
}

int occl_get(void)
{
	return g_on && g_dry ? -2 : g_on;
}

void occl_setup(void)
{
	const char *e = getenv("FFXI_OCCL");

	if (!e || !*e || !strcmp(e, "0"))
		return;
	occl_set(!strcmp(e, "dry") ? -2 : atoi(e) > 1 ? 2 : 1);
	rt_log("[occl] characters behind scenery: %s\n",
	       !g_on	? "off, not in this build or no memory" :
	       g_dry	? "counted, all drawn (FFXI_OCCL=dry)" :
	       g_on > 1 ? "not drawn, OnDraw left out (FFXI_OCCL=2)" :
			  "not drawn (FFXI_OCCL=1)");
}

static void log_line(double s, uint32_t frames)
{
	const struct gfx_occl_stats *c = &gfx_occl_st;
	const double f = frames ? frames : 1;

	rt_log("[occl] %.1f s, %u frames: tests %u (never hidden %u), hidden %u, OnDraw left out %u; answers %u, behind %u; not tested: off screen %u, cut %u, near %u, no room %u, late %u; camera jumps %u; a frame: %.1f copies, %.1f KB, %.0f tiles, %.3f ms\n",
	       s, frames, occl_st.probes, occl_st.exempt, occl_st.hidden,
	       occl_st.undrawn, occl_st.answers, occl_st.behind,
	       c->why[OCCL_OFF], c->why[OCCL_CUT], c->why[OCCL_NEAR],
	       c->why[OCCL_FULL], c->late, occl_st.jumps, c->copies / f,
	       c->bytes / 1024.0 / f, c->tiles / f,
	       (double)occl_st.ns / 1e6 / f);
}

void occl_frame(void)
{
	static uint64_t since;
	static uint32_t from;
	uint64_t now;

	if (!g_on)
		return;
	g_frame++;
	now = rt_monotonic_ns();
	if (!since || now - since < 5000000000ull) {
		if (!since) {
			since = now;
			from = g_frame;
		}
		return;
	}
	log_line((double)(now - since) / 1e9, g_frame - from);
	since = now;
	from = g_frame;
	memset(&occl_st, 0, sizeof(occl_st));
	memset(&gfx_occl_st, 0, sizeof(gfx_occl_st));
}
#else
int occl_set(int on)
{
	(void)on;
	return -1;
}

int occl_get(void)
{
	return -1;
}

void occl_setup(void)
{
}

int occl_probe(Guest *g)
{
	(void)g;
	return 0;
}

void occl_frame(void)
{
}
#endif
