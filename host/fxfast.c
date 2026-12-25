/*
 * The effects' idle and move side as native code (host/fxfast.h). A generator
 * (YmGenerater) makes elements (YmElem). Each has a list of codes that run
 * once a frame. The wraps, by the game's names:
 *  - fx_sysidle, fx_idle: YmGenerater's SysIdle and Idle, with GetCode and
 *    the key frame curves (YmKeyFrame) inline;
 *  - fx_exec, fx_elem_idle: YmElem's ExecTag and YmGenerater's ElemIdle, the
 *    interpreter of an element's idle codes;
 *  - fx_move, fx_move_vu, fx_move_vum: YmElem's OnMove, VuOnMove and
 *    VumOnMove, with CalcTrans, CalcMatrix and the draw list's insertion;
 *  - fx_ring: the vertices of a ring element.
 *
 * Everything with a state of its own stays the game's: making and ending
 * elements, clipping, tracking, the random numbers and the matrix object. It
 * is called in the game's order with the game's stack addresses.
 *
 * A list holding a rare code runs in the game's interpreter from the start.
 * Code 0x65 is one of them, for the particle_op hook in host/ps2fix.c. No
 * other code needs that hook.
 */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif
#include "fxfast.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "fxfast_core.h"
#include "runtime.h"

#if defined(FFXI_WRAP_FX_SYSIDLE) && defined(FFXI_WRAP_FX_IDLE) &&       \
	defined(FFXI_WRAP_FX_EXEC) && defined(FFXI_WRAP_FX_ELEM_IDLE) && \
	defined(FFXI_WRAP_FX_MOVE) && defined(FFXI_WRAP_FX_MOVE_VU) &&   \
	defined(FFXI_WRAP_FX_MOVE_VUM) && defined(FFXI_WRAP_FX_RING)
/* The addresses below are the 2025-11-12 image's. */
#if FFXI_WRAP_FX_IDLE == 0x10049500u && FFXI_WRAP_FX_ELEM_IDLE == 0x1004a790u
#define HAVE_FXFAST 1
#endif
#endif

#if defined(HAVE_FXFAST)

/* The game's globals. */
enum {
	G_SYS = 0x10479df8, /* the system object */
	G_MATH = 0x1047adcc, /* the matrix object */
	G_VIEW = 0x1045474c,
	G_ENV = 0x10627d5c,
	G_TIME = 0x10627d6c, /* the time of day, 0 to 1 */
	G_RES = 0x1047af78,
	G_LIST = 0x10479ae4, /* the depth-sorted draw list */
	G_LISTED = 0x10479ae0,
	G_VTX = 0x104799f0,
	G_RINGS = 0x10627d60,
	NO_CLIP = 0x10351728,
	ELEM_IS_NEVER = 0x100448d0,
	ELEM_DISTANCE = 0x10045b10,
};

enum {
	SYS_VIEW = 0xb50, /* world to view */
	SYS_VIEW_FIXED = 0xb90,
	SYS_STEP_RAW = 0xeac,
	SYS_STEP = 0xeb0, /* the frame's step */
	MATH_POOL = 0xa10, /* spare matrices, and how many are taken */
	MATH_TAKEN = 0xa90,
};

/* The matrix object's methods, by vtable offset. */
enum {
	M_SCALE_VEC = 0x1c,
	M_MUL3 = 0x20,
	M_MUL = 0x24,
	M_DOT = 0x38,
	M_APPLY = 0x50,
	M_ROT = 0x58,
	M_ROT_ZYX = 0x6c,
	M_LENGTH = 0x94,
	M_IDENTITY = 0xc4,
};

/* YmElem. */
enum {
	E_TASK = 0x34,
	E_POS = 0x54,
	E_LOCAL = 0x60,
	E_ROT = 0xe0,
	E_SCALE = 0xec,
	E_RGB = 0xf8,
	E_DOC = 0xfc,
	E_ATTACH = 0x100,
	E_MODEL = 0x104,
	E_REF = 0x108,
	E_STATUS = 0x10c,
	E_LIFE = 0x110,
	E_ORG_LIFE = 0x114,
	E_ANIM_WAIT = 0x118,
	E_ANIM_STEP = 0x11c,
	E_U = 0x120,
	E_V = 0x124,
	E_ZOFS = 0x128,
	E_DEPTH = 0x12c,
	E_ALPHA = 0x138,
	E_CHILD = 0x164,
	E_ANIM = 0x170,
	E_WORK = 0x176,
	E_LIVE = 0x178,
	E_UNLISTED = 0x179,
	E_UV_SET = 0x17b,
	E_CLIPPED = 0x17f,
	E_REFRESH = 0x187,
	E_TRANS = 0x188,
	E_MORPH = 0x194,
	E_LIGHT = 0x1a0,
	E_SPEC_RGB = 0x1ac,
	E_VOLUME = 0x1be,
};

/* YmGenerater. */
enum {
	N_FIT_POS = 0x78,
	N_FIT_MODEL = 0x84,
	N_ATTACH = 0xa0,
	N_REF = 0xa4,
	N_CNT = 0xc8,
	N_WAIT = 0xcc,
	N_HOWLONG = 0xd0,
	N_RND = 0xd4,
	N_INTERVAL = 0xd6,
	N_FLAGS = 0xd8,
	N_PAUSE = 0xdc,
	N_GEN_TAG = 0xe0,
	N_INIT_TAG = 0xe4,
	N_IDLE_TAG = 0xe8,
};

#define NF_NUM 0x1ffu
#define NF_TRACKING 0x200u
#define NF_NEVER 0x400u
#define NF_ACTIVE 0x800u
#define NF_VU 0x20000000u

/* The game's functions this file calls. */
enum fx_fn {
	FN_GENERATE,
	FN_DENSITY,
	FN_RANDOM,
	FN_ELEM_DIE,
	FN_TRACK,
	FN_TRACK_TAG,
	FN_SLEEP,
	FN_CLIP_RANGE,
	FN_CLIP_BOX,
	FN_RELEASE,
	FN_FMOD,
	FN_POW,
	FN_ROT_AHEAD,
	FN_SCREEN,
	FN_WORLD,
	FN_VTX_OPEN,
	FN_VTX_LOCK,
	FN_VTX_UNLOCK,
	FN_VTX_DRAW,
	FN_COUNT
};
static const uint32_t g_fn_at[FN_COUNT] = {
	0x1004e6e0, 0x10002d80, 0x1006bd70, 0x1004e530, 0x10053be0,
	0x10053a90, 0x100536a0, 0x1018a020, 0x1004a680, 0x10073930,
	0x103116fa, 0x10310ad0, 0x10044fa0, 0x10045730, 0x10045b50,
	0x10043e20, 0x10043f40, 0x10043fb0, 0x10043d50,
};
static GuestFn g_fn[FN_COUNT];

struct fx_stats {
	uint32_t idles, idles_game, ticks, ticks_game, rings;
};
static struct fx_stats g_st, g_st0;
static int g_on, g_dry, g_lean;
static uint32_t g_dry_calls, g_dry_bad;

/* ---- calls ---- */

static inline void push(Guest *g, uint32_t v)
{
	g->esp -= 4;
	wr32(g->esp, v);
}

static inline void pushf(Guest *g, float v)
{
	g->esp -= 4;
	wrf32(g->esp, v);
}

/* ret is the game's return address for the same call. */
static inline void call(Guest *g, enum fx_fn fn, uint32_t self, uint32_t ret)
{
	g->ecx = self;
	push(g, ret + RD);
	g_fn[fn](g);
}

static inline void vcall(Guest *g, uint32_t self, uint32_t slot, uint32_t ret)
{
	const uint32_t target = rd32(rd32(self) + slot);

	g->ecx = self;
	push(g, ret + RD);
	rt_call_indirect(g, target);
}

static inline uint32_t math(void)
{
	return rd32(G_MATH + RD);
}

/* A method of the matrix object with three pointers. */
static inline void math3(Guest *g, uint32_t slot, uint32_t a, uint32_t b,
			 uint32_t c, uint32_t ret)
{
	push(g, c);
	push(g, b);
	push(g, a);
	vcall(g, math(), slot, ret);
}

static inline uint32_t deref(uint32_t handle)
{
	return handle ? rd32(handle) : 0;
}

static inline float step(void)
{
	return rdf32(rd32(G_SYS + RD) + SYS_STEP);
}

/* The pool of matrices is a stack: a slot's address stays in place. */
static inline uint32_t matrix_take(void)
{
	const uint32_t m = math(), n = rd32(m + MATH_TAKEN);

	wr32(m + MATH_TAKEN, n + 1u);
	return rd32(m + n * 4u + MATH_POOL);
}

static inline void matrix_give(uint32_t slot)
{
	const uint32_t m = math(), n = rd32(m + MATH_TAKEN) - 1u;

	wr32(m + MATH_TAKEN, n);
	wr32(m + n * 4u + MATH_POOL, slot);
}

/*
 * The remainder of x by y > 0, with x's sign. Infinities and NaNs go to the
 * game's own, which has an error path.
 */
static double fx_mod(Guest *g, double x, double y)
{
	if (fabs(x) < y)
		return x;
	if (isfinite(x))
		return fmod(x, y);
	fpush(g, x);
	fpush(g, y);
	call(g, FN_FMOD, 0, 0x1003dce2);
	return fpop(g);
}

/* ---- the lists of codes ---- */

/* A code's word: the code, its size in words, its index in the work area. */
static inline uint32_t tag_next(uint32_t p, uint32_t w)
{
	return w & 0xffu ? p + (w >> 8 & 0x1fu) * 4u : 0;
}

static uint32_t tag_find(uint32_t p, uint32_t code)
{
	while (p) {
		const uint32_t w = rd32(p);

		if ((w & 0xffu) == code)
			return p;
		p = tag_next(p, w);
	}
	return 0;
}

/* Code 0x51 goes on in another generator's list. */
static inline uint32_t junction(uint32_t p)
{
	const uint32_t gen = deref(rd32(p + 4u));

	return gen ? rd32(gen + N_IDLE_TAG) : 0;
}

static inline int gen_never(uint32_t gen)
{
	if (rd32(gen + N_FLAGS) & NF_NEVER)
		return 1;
	return rd16(rd32(gen + N_INIT_TAG) + 0x22u) == 0;
}

/* ---- YmGenerater::Idle ---- */

struct gen_run {
	Guest *g;
	uint32_t gen, elem, frame;
	uint32_t init_code, init_tag; /* the last code looked up */
	float t;
	int clipped;
};

/* YmGenerater::GetCode. The list keeps its shape while the codes run. */
static uint32_t gen_init_tag(struct gen_run *r, uint32_t code)
{
	if (r->init_code != code) {
		r->init_code = code;
		r->init_tag = tag_find(rd32(r->gen + N_INIT_TAG), code);
	}
	return r->init_tag;
}

/* Code 0x0a: near and far limits. Returns 1 when the generator is outside. */
static int gen_clip_range(struct gen_run *r, uint32_t p)
{
	Guest *g = r->g;
	const uint32_t in = r->frame + 0x44u, out = r->frame + 0x50u;
	const uint32_t rot = gen_init_tag(r, 1), ref = rd32(r->gen + N_REF);
	const float far = rdf32(p + 4u);
	uint32_t eye;
	float d;
	int hit;

	for (uint32_t i = 0; i < 12; i += 4)
		wr32(in + i, rd32(rot + 0x14u + i));
	if (ref)
		math3(g, M_APPLY, out, ref, in, 0x100495ea);
	else
		for (uint32_t i = 0; i < 12; i += 4)
			wr32(out + i, rd32(in + i));
	eye = rd32(rd32(G_VIEW + RD) + 0x50u) + 0x44u;
	for (uint32_t i = 0; i < 12; i += 4)
		wrf32(in + i, (float)((double)rdf32(eye + i) - rdf32(out + i)));
	push(g, in);
	push(g, in);
	vcall(g, math(), M_DOT, 0x10049643);
	d = (float)sqrt(fpop(g));
	if (far == 0.0f) {
		push(g, 0);
		call(g, FN_CLIP_RANGE, rd32(G_ENV + RD), 0x10049666);
		hit = fpop(g) < d;
	} else {
		hit = d > far;
	}
	if (d < rdf32(p + 8u))
		hit = 1;
	r->clipped = hit;
	if (hit && rd8(p + 0xcu) & 1u) {
		push(g, 0);
		call(g, FN_SLEEP, r->gen, 0x100496c7);
	}
	return hit;
}

/* Code 0x15: a box against the view. Returns 1 when it is outside. */
static int gen_clip_box(struct gen_run *r, uint32_t p, uint32_t m)
{
	Guest *g = r->g;
	const uint32_t taken = matrix_take(), gen = r->gen;
	const uint32_t shape = deref(rd32(p + 4u));
	const uint32_t flags = rd32(p + 0x18u) >> 1;
	uint32_t init, h;

	push(g, m);
	vcall(g, math(), M_IDENTITY, 0x100744c1);
	wr32(m, rd32(p + 0xcu));
	wr32(m + 0x14u, rd32(p + 0x10u));
	wr32(m + 0x28u, rd32(p + 0x14u));
	init = rd32(gen + N_INIT_TAG);
	wr32(m + 0x30u, rd32(init + 0x14u));
	wr32(m + 0x34u, rd32(init + 0x18u));
	wr32(m + 0x38u, rd32(init + 0x1cu));
	wr32(m + 0x3cu, fx_bits(1.0f));
	h = rd32(gen + N_ATTACH);
	if (h && rd32(h)) {
		const uint32_t at = rd32(h) + 0x40u;

		for (uint32_t i = 0; i < 12; i += 4)
			wrf32(m + 0x30u + i, (float)((double)rdf32(at + i) +
						     rdf32(m + 0x30u + i)));
	}
	if (rd32(gen + N_REF))
		math3(g, M_MUL, m, m, rd32(gen + N_REF), 0x100497ac);
	math3(g, M_MUL, m, m, rd32(G_SYS + RD) + SYS_VIEW, 0x100497c6);
	push(g, r->elem ? r->elem + E_CLIPPED : 0);
	push(g, flags & ~0xfeu); /* the game masks the low byte alone */
	push(g, shape ? shape + 0x40u : NO_CLIP + RD);
	push(g, m);
	call(g, FN_CLIP_BOX, 0, 0x100497ef);
	g->esp = r->frame;
	matrix_give(taken);
	if (g->eax & 0xffu)
		return 0;
	r->clipped = 1;
	return 1;
}

/* Codes 4 and 0x17: how often and how many, from a curve. */
static void gen_rate(struct gen_run *r, uint32_t p, float t, int from)
{
	const uint32_t gen = r->gen, h = rd32(p + 4u);
	uint32_t wait, num, flags;
	double v = 0.0;

	if (h && from)
		v = fx_curve_from(h, rd8(p + 0xcu), t, rdf32(p + 0x10u));
	else if (h)
		v = fx_curve(h, rd8(p + 0xcu), t);
	if (!(v > 0.0)) {
		wrf32(gen + N_WAIT, 32767.0f);
		return;
	}
	wait = fx_ftol(60.0 / v);
	num = fx_ftol(v * FX_60TH);
	if (wait > 0x7fffu)
		wait = 0x7fffu;
	flags = rd32(gen + N_FLAGS);
	wr16(gen + N_INTERVAL, (uint16_t)wait);
	wr32(gen + N_FLAGS, (flags & ~NF_NUM) | (num & NF_NUM));
	if ((float)(int32_t)wait < rdf32(gen + N_WAIT))
		wrf32(gen + N_WAIT, (float)(int32_t)wait);
}

/* A curve's value into an init code's field, as the next element's start. */
static void gen_key(struct gen_run *r, uint32_t p, uint32_t code, uint32_t at,
		    int angle)
{
	double v = fx_curve(rd32(p + 4u), rd8(p + 0xcu), r->t);
	const uint32_t tag = gen_init_tag(r, code);

	if (angle)
		v = fx_wrap(fx_mod(r->g, (float)v, 2.0) * FX_PI_LOW, FX_PI_LOW,
			    FX_2PI_LOW);
	if (tag)
		wrf32(tag + at, (float)v);
}

/* Codes 0x0e to 0x10, the turns that track, are the game's. */
static int gen_list_ok(uint32_t p)
{
	while (p) {
		const uint32_t w = rd32(p), code = w & 0xffu;

		if (code - 0xeu <= 2u)
			return 0;
		p = tag_next(p, w);
	}
	return 1;
}

static void gen_codes(struct gen_run *r, uint32_t m)
{
	Guest *g = r->g;
	uint32_t p = rd32(r->gen + N_GEN_TAG), w;

	for (; p; p = tag_next(p, w)) {
		w = rd32(p);
		switch (w & 0xffu) {
		case 0x04:
			if (r->t != 0.0f)
				gen_rate(r, p, r->t, 1);
			break;
		case 0x05:
			gen_key(r, p, 8, 4, 0);
			break;
		case 0x06:
			gen_key(r, p, 0x1f, 4, 0);
			break;
		case 0x07:
			gen_key(r, p, 0x1f, 8, 0);
			break;
		case 0x08:
			gen_key(r, p, 0x1f, 0x18, 1);
			break;
		case 0x09:
			gen_key(r, p, 0x1f, 0x1c, 1);
			break;
		case 0x0a:
			if (gen_clip_range(r, p))
				return;
			break;
		case 0x0b:
			gen_key(r, p, 1, 0x14, 0);
			break;
		case 0x0c:
			gen_key(r, p, 1, 0x18, 0);
			break;
		case 0x0d:
			gen_key(r, p, 1, 0x1c, 0);
			break;
		case 0x11:
			wr32(r->gen + N_FLAGS,
			     rd32(r->gen + N_FLAGS) | NF_TRACKING);
			if (!rd32(r->gen + N_REF))
				break;
			push(g, rd32(r->gen + N_REF));
			push(g, p);
			call(g, FN_TRACK_TAG, r->gen, 0x1004a365);
			break;
		case 0x12:
			gen_key(r, p, 2, 4, 0);
			break;
		case 0x13:
			gen_key(r, p, 2, 8, 0);
			break;
		case 0x14:
			gen_key(r, p, 2, 0xc, 0);
			break;
		case 0x15:
			if (gen_clip_box(r, p, m))
				return;
			break;
		case 0x17:
			gen_rate(r, p, rdf32(G_TIME + RD), 0);
			break;
		default:
			break;
		}
	}
}

static void gen_make(struct gen_run *r, uint32_t ret)
{
	push(r->g, r->elem);
	call(r->g, FN_GENERATE, r->gen, ret);
}

/* The elements due at this tick. */
static void gen_spawn(struct gen_run *r)
{
	Guest *g = r->g;
	const uint32_t gen = r->gen;
	const uint32_t active = rd32(gen + N_FLAGS) & NF_ACTIVE;
	float dt = step(), density, left;
	double wait;

	call(g, FN_DENSITY, g->ecx, 0x1004a469);
	density = (float)fpop(g);
	if (rd8(gen + 0xdeu) & 2u)
		wait = (double)step() * density;
	else
		wait = dt > 10.0f ? 10.0f : dt;
	wait = rdf32(gen + N_WAIT) - wait;
	wrf32(gen + N_WAIT, (float)wait);
	if (!(wait < 0.0))
		return;
	left = rdf32(gen + N_HOWLONG);
	do {
		const int live = !active || rd32(gen + N_FLAGS) & NF_ACTIVE;
		uint32_t rnd = 0;
		float gap;

		if (!r->clipped && live) {
			if (rd32(gen + N_FLAGS) & NF_VU) {
				gen_make(r, 0x1004a4ea);
			} else {
				for (int32_t i = 0;; i++) {
					const uint32_t num =
						rd32(gen + N_FLAGS) & NF_NUM;
					double n = (double)(int32_t)num;

					if (rd8(gen + 0xdeu) & 1u)
						n = n * density *
						    0.30000001192092896;
					if (i > (int32_t)fx_ftol(n))
						break;
					gen_make(r, 0x1004a5b3);
				}
			}
		}
		if (rd16(gen + N_RND)) {
			push(g, (uint32_t)(int32_t)(int16_t)rd16(gen + N_RND));
			call(g, FN_RANDOM, g->ecx, 0x1004a4f7);
			g->esp = r->frame;
			rnd = g->eax;
		}
		rnd += (uint32_t)(int32_t)(int16_t)rd16(gen + N_INTERVAL) + 1u;
		gap = (float)(int32_t)rnd;
		wait = (double)(int32_t)rnd + rdf32(gen + N_WAIT);
		wrf32(gen + N_WAIT, (float)wait);
		left = (float)((double)left - gap);
		if (rdf32(gen + N_HOWLONG) != 0.0f &&
		    left <= rdf32(gen + N_CNT))
			break;
	} while (wait < 0.0);
}

/*
 * esp is at the return address, the element above it, as at the entry.
 * Returns al, or -1 with nothing done when the list has a rare code.
 */
static int gen_idle(Guest *g, uint32_t gen, uint32_t elem)
{
	const uint32_t esp0 = g->esp;
	const float howlong = rdf32(gen + N_HOWLONG);
	struct gen_run r = { g, gen, elem, esp0 - 0x5cu, 0, 0, 0.0f, 0 };
	uint32_t m;
	double end;
	int al;

	if (rd8(gen + N_PAUSE) & 1u)
		return 0;
	if (!gen_list_ok(rd32(gen + N_GEN_TAG)))
		return -1;
	r.init_code = ~0u;
	if (howlong != 0.0f) {
		const double t =
			1.0 - ((double)howlong - rdf32(gen + N_CNT)) / howlong;

		r.t = t > 1.0 ? 1.0f : (float)t;
	}
	g->esp = r.frame;
	m = matrix_take();
	gen_codes(&r, m);
	if (rdf32(gen + N_HOWLONG) != 0.0f &&
	    rdf32(gen + N_HOWLONG) <= rdf32(gen + N_CNT)) {
		wrf32(gen + N_CNT,
		      (float)((double)step() + rdf32(gen + N_CNT)));
		matrix_give(m);
		g->esp = esp0;
		return 1;
	}
	if (!gen_never(gen))
		gen_spawn(&r);
	else if (!rd32(gen + 0x9cu))
		gen_make(&r, 0x1004a438);
	end = (double)step() + rdf32(gen + N_CNT);
	wrf32(gen + N_CNT, (float)end);
	al = rdf32(gen + N_HOWLONG) != 0.0f && end >= rdf32(gen + N_HOWLONG);
	matrix_give(m);
	g->esp = esp0;
	return al;
}

/* Idle as another native routine calls it. Returns al. */
static uint32_t call_gen_idle(Guest *g, uint32_t gen, uint32_t elem,
			      uint32_t ret)
{
	const uint32_t esp = g->esp;
	int al;

	push(g, elem);
	push(g, ret + RD);
	g_st.idles++;
	al = gen_idle(g, gen, elem);
	if (al < 0) {
		g_st.idles_game++;
		g->ecx = gen;
		rt_orig_fx_idle(g);
		al = (int)(g->eax & 0xffu);
	}
	g->esp = esp;
	return (uint32_t)al;
}

static void idle_wrap(Guest *g)
{
	int al;

	g_st.idles++;
	al = gen_idle(g, g->ecx, rt_arg(g, 0));
	if (al < 0) {
		g_st.idles_game++;
		RT_NEXT(fx_idle, idle_wrap, g);
		return;
	}
	rt_return(g, (uint32_t)al, 4);
}

/* A generator's place in the frame's tasks: its Idle, and its end. */
static void sysidle_wrap(Guest *g)
{
	const uint32_t self = g->ecx, esp0 = g->esp;
	uint32_t gen = deref(rd32(self + 0x38u));

	if (gen && rd8(gen + N_PAUSE) & 1u)
		goto out;
	if (rd32(self + 0x14u))
		goto out;
	g->esp = esp0 - 4u;
	if (!call_gen_idle(g, gen, 0, 0x10054073))
		goto out;
	wr8(self + 0x3cu, 1);
	gen = deref(rd32(self + 0x38u));
	if (rd16(gen + 0x18u) & 0x7fffu)
		goto out;
	push(g, 1);
	vcall(g, self, 0x18, 0x10054099);
	gen = deref(rd32(self + 0x38u));
	if (!(rd8(gen + 0x1au) >> 2 & 1u))
		goto out;
	gen = deref(rd32(self + 0x38u));
	push(g, rd32(gen + 0x14u));
	call(g, FN_RELEASE, rd32(G_RES + RD), 0x100540c9);
out:
	g->esp = esp0 + 4u;
}

/* ---- YmGenerater::ElemIdle ---- */

struct elem_run {
	Guest *g;
	uint32_t gen, el, work, frame;
	float t; /* the element's age, 0 to 1 */
	float dt;
};

static inline float work_curve(uint32_t w, float t)
{
	return (float)fx_curve(rd32(w), rd8(w + 4u), t);
}

static inline double work_curve_from(uint32_t w, float t)
{
	return fx_curve_from(rd32(w), rd8(w + 4u), t, rdf32(w + 8u));
}

/* An angle curve counts half turns. */
static double angle_from(struct elem_run *r, uint32_t w)
{
	float v;

	if (!rd32(w))
		return 0.0;
	v = (float)work_curve_from(w, r->t);
	return fx_wrap(fx_mod(r->g, v, 2.0) * FX_PI, FX_PI_LOW, FX_2PI_LOW);
}

static double angle_of(struct elem_run *r, uint32_t w, float t)
{
	if (!rd32(w))
		return 0.0;
	return fx_wrap(fx_mod(r->g, work_curve(w, t), 2.0) * FX_PI, FX_PI,
		       FX_2PI);
}

static inline void refresh(struct elem_run *r)
{
	wr8(r->el + E_REFRESH, 1);
}

/* dst += speed * the frame's step */
static inline void advance(struct elem_run *r, uint32_t dst, uint32_t speed)
{
	for (uint32_t i = 0; i < 12; i += 4)
		wrf32(dst + i, (float)((double)r->dt * rdf32(speed + i) +
				       rdf32(dst + i)));
}

static void rgb_advance(struct elem_run *r, uint32_t src)
{
	const uint32_t c = r->el + E_RGB;

	/* The colour's bytes are blue first, the speeds red first. */
	for (uint32_t i = 0; i < 3; i++)
		wr8(c + 2u - i,
		    fx_rgb_step(rd8(c + 2u - i), (int16_t)rd16(src + 2u * i),
				r->dt));
	wr8(c + 3u, fx_rgb_step(rd8(c + 3u), (int16_t)rd16(src + 6u), r->dt));
}

static void scroll_set(struct elem_run *r, uint32_t axis, double v)
{
	const uint32_t set = r->el + E_UV_SET;

	wrf32(r->el + E_U + axis * 4u, (float)v);
	wr8(set, (uint8_t)(rd8(set) | 1u << axis));
}

/* Code 0x0d: the shape's next picture. */
static void shape_animate(struct elem_run *r)
{
	const uint32_t el = r->el;
	uint16_t n;
	float wait, rate;
	double t;

	if (!rd32(el + E_MODEL))
		return;
	wait = (float)((double)rdf32(el + E_ANIM_WAIT) - r->dt);
	wrf32(el + E_ANIM_WAIT, wait);
	rate = rdf32(el + E_ANIM_STEP);
	if (!(wait < 0.0f) || rate == 0.0f)
		return;
	n = rd16(el + E_ANIM);
	t = wait;
	do {
		t = t + rate;
		n++;
	} while (t < 0.0);
	wrf32(el + E_ANIM_WAIT, (float)t);
	wr16(el + E_ANIM, n);
}

/* A looping curve's time: the day's, or the age n times over. */
static float loop_time(struct elem_run *r, uint32_t flags)
{
	const uint32_t n = flags >> 5 & 0x1ffu;

	if (flags & 0x10u)
		return rdf32(G_TIME + RD);
	if (!n)
		return r->t;
	return (float)fx_mod(r->g, (double)(int32_t)n * r->t, 1.0);
}

/* The element's own test for a kind of code (vtable +0x30). */
static int elem_takes(struct elem_run *r, uint32_t kind, uint32_t ret)
{
	push(r->g, kind);
	vcall(r->g, r->el, 0x30, ret);
	return (r->g->eax & 0xffu) != 0;
}

/* YmElem::GetCameraDistance: 0 behind the camera. */
static double elem_distance(struct elem_run *r, uint32_t ret)
{
	Guest *g = r->g;

	if (rd32(rd32(r->el) + 0x44u) != ELEM_DISTANCE + RD) {
		vcall(g, r->el, 0x44, ret);
		return fpop(g);
	}
	if (rdf32(r->el + E_TRANS + 8u) > 0.0f)
		return 0.0;
	push(g, r->el + E_TRANS);
	vcall(g, math(), M_LENGTH, 0x10045b42);
	return fpop(g);
}

static inline double fade(float d, float from, float to)
{
	return 1.0 - ((double)d - from) / ((double)to - from);
}

static inline void alpha_times(struct elem_run *r, double k)
{
	wrf32(r->el + E_ALPHA, (float)(k * rdf32(r->el + E_ALPHA)));
}

static void alpha_out(struct elem_run *r, uint32_t kill)
{
	wr32(r->el + E_ALPHA, 0);
	if (kill & 1u)
		wrf32(r->el + E_LIFE, 1.0f);
}

/* Codes 0x2e and 0x48: fade with the distance. */
static void range_alpha(struct elem_run *r, uint32_t p, int both)
{
	const double dist = elem_distance(r, 0x1004ae69);
	const float d = (float)dist;
	const float a = rdf32(p + 4u), b = rdf32(p + 8u);
	float c, e;

	if (dist == 0.0) {
		wr32(r->el + E_ALPHA, 0);
		return;
	}
	if (!both) {
		if (d < 0.0f) {
			alpha_out(r, rd8(p + 0xcu));
		} else if (!(d < a)) {
			if (d > b)
				alpha_out(r, rd8(p + 0xcu));
			else
				alpha_times(r, fade(d, a, b));
		}
		return;
	}
	c = rdf32(p + 0xcu);
	e = rdf32(p + 0x10u);
	if (d < a)
		alpha_out(r, rd8(p + 0x14u));
	else if (d < b)
		alpha_times(r, fade(d, b, a));
	else if (d < c)
		return;
	else if (!(d < e))
		alpha_out(r, rd8(p + 0x14u));
	else
		alpha_times(r, fade(d, c, e));
}

/* Code 0x6e: blend two shapes with the distance. */
static void range_morph(struct elem_run *r, uint32_t p)
{
	const double dist = elem_distance(r, 0x1004af98);
	const float d = (float)dist;
	float m = 0.0f;

	if (dist == 0.0)
		return;
	if (!(d < rdf32(p + 4u))) {
		if (d < rdf32(p + 8u))
			m = (float)fade(d, rdf32(p + 8u), rdf32(p + 4u));
		else if (d < rdf32(p + 0xcu))
			m = 1.0f;
		else if (d < rdf32(p + 0x10u))
			m = (float)fade(d, rdf32(p + 0xcu), rdf32(p + 0x10u));
	}
	if (!elem_takes(r, 0xf, 0x1004b032))
		return;
	wrf32(r->el + E_MORPH, m);
	wrf32(r->el + E_MORPH + 4u, (float)(1.0 - m));
}

/* Codes 0x29 to 0x2b: a sine push along, up or across the heading. */
static void turbulence(struct elem_run *r, uint32_t p, uint32_t w,
		       uint32_t axis)
{
	const uint32_t el = r->el, pos = el + E_POS;
	double s = (double)rdf32(el + E_ORG_LIFE) - rdf32(el + E_LIFE);
	double turn;

	s = s * rdf32(p + 4u);
	s = s * FX_60TH;
	s = s + rdf32(p + 8u);
	s = sin(s) * rdf32(w + axis * 4u);
	s = s * r->dt;
	if (axis == 1) {
		wrf32(pos + 4u, (float)(s + rdf32(pos + 4u)));
		return;
	}
	turn = rdf32(w + 0xcu);
	wrf32(pos + axis * 4u, (float)(cos(turn) * s + rdf32(pos + axis * 4u)));
	wrf32(pos + 8u - axis * 4u,
	      (float)(sin(turn) * s + rdf32(pos + 8u - axis * 4u)));
}

/* pow through the CRT's own, which few pairs ask for each frame. */
static double fx_pow(Guest *g, float x, float y)
{
	static struct {
		uint32_t x, y;
		double v;
		int set;
	} memo[16];
	const uint32_t xb = fx_bits(x), yb = fx_bits(y);
	const unsigned int i = (xb ^ xb >> 11 ^ xb >> 19) & 15u;

	if (!memo[i].set || memo[i].x != xb || memo[i].y != yb) {
		fpush(g, x);
		fpush(g, y);
		call(g, FN_POW, g->ecx, 0x1004c4f6);
		memo[i].v = fpop(g);
		memo[i].x = xb;
		memo[i].y = yb;
		memo[i].set = 1;
	}
	return memo[i].v;
}

/* Codes 0x0f to 0x11 and 0x6b to 0x6d: a place on a curve. */
static void key_pos(struct elem_run *r, uint32_t w, float t, uint32_t axis)
{
	const double v = fx_curve_from(rd32(w), rd8(w + 4u), t, 0.0f);

	wrf32(r->el + E_POS + axis * 4u, (float)((double)rdf32(w + 8u) + v));
}

/* Codes 0x30 to 0x32: a curve into code 2's speed. */
static void key_speed(struct elem_run *r, uint32_t w, uint32_t axis)
{
	const uint32_t tag = tag_find(rd32(r->gen + N_IDLE_TAG), 2);
	uint32_t at;
	double v;

	if (!tag)
		return;
	at = r->work + (rd32(tag) >> 13 & 0x3fu) * 4u + axis * 4u;
	v = work_curve_from(w, r->t);
	wrf32(at, (float)((double)rdf32(w + 8u) + v));
}

/* Codes 0x1e to 0x22: a morph weight on a looping curve. */
static void key_morph(struct elem_run *r, uint32_t w, uint32_t i)
{
	static const uint32_t ret[5] = { 0x1004ccdc, 0x1004cda0, 0x1004ce64,
					 0x1004cf1c, 0x1004cfd4 };
	float t;

	if (!elem_takes(r, 0xf, ret[i]))
		return;
	t = loop_time(r, rd32(w + 4u));
	wrf32(r->el + E_MORPH + i * 4u, (float)work_curve_from(w, t));
}

/* Code 0x3f: alpha on the day's curve, or on it n times over. */
static void key_time_alpha(struct elem_run *r, uint32_t w)
{
	const uint32_t n = rd32(w + 4u) >> 5 & 0x1ffu;
	float t = rdf32(G_TIME + RD);

	if (n)
		t = (float)fx_mod(r->g, (float)((double)t * (float)n), 1.0);
	alpha_times(r, work_curve(w, t));
}

static void key_rot_speed(struct elem_run *r, uint32_t at, double v, double pi,
			  double turn)
{
	const float a = (float)((double)r->dt * v + rdf32(at));

	wrf32(at, fx_wrap_stored(a, pi, turn));
	refresh(r);
}

/* A colour byte from a curve of 0 to 1. */
static inline uint8_t key_byte(struct elem_run *r, uint32_t w)
{
	return fx_byte(work_curve_from(w, r->t) * 255.0);
}

/* The day's curves round before the byte is taken. */
static inline uint8_t key_time_byte(uint32_t w)
{
	const float t = rdf32(G_TIME + RD);

	return fx_byte((float)(fx_curve(rd32(w), rd8(w + 4u), t) * 255.0));
}

/* Codes left to the game: the bits of 0x00 to 0x7f. */
static const uint32_t g_rare[4] = {
	0,
	1u << 0x06 | 1u << 0x0f | 1u << 0x13 | 1u << 0x14,
	1u << 0x05 | 1u << 0x06 | 1u << 0x0e | 1u << 0x0f | 1u << 0x10 |
		1u << 0x13 | 1u << 0x1f,
	1u << 0x00 | 1u << 0x04 | 1u << 0x05 | 1u << 0x09,
};
/* Codes the dry check leaves out: they call the game or write elsewhere. */
static const uint32_t g_calls[4] = {
	1u << 0x1e | 1u << 0x1f,
	1u << 0x00 | 1u << 0x01 | 1u << 0x02 | 1u << 0x04 | 1u << 0x05 |
		1u << 0x0c | 1u << 0x0e,
	1u << 0x03 | 1u << 0x04 | 1u << 0x08,
	1u << 0x0a | 1u << 0x0e,
};

static inline int code_in(const uint32_t *set, uint32_t code)
{
	return code < 0x80u && set[code >> 5] >> (code & 31u) & 1u;
}

/* 1: this file can run the list. 2: and it calls nothing of the game's. */
static int elem_list_kind(uint32_t p)
{
	int kind = 2;

	for (int hops = 0; p;) {
		const uint32_t w = rd32(p), code = w & 0xffu;

		if (code == 0x51u) {
			const uint32_t to = junction(p);

			if (to) {
				if (++hops > 8)
					return 0;
				p = to;
				continue;
			}
		}
		if (code_in(g_rare, code))
			return 0;
		if (code_in(g_calls, code))
			kind = 1;
		p = tag_next(p, w);
	}
	return kind;
}

static void elem_code(struct elem_run *r, uint32_t p, uint32_t word)
{
	Guest *g = r->g;
	const uint32_t el = r->el, code = word & 0xffu;
	const uint32_t w = r->work + (word >> 13 & 0x3fu) * 4u;
	uint32_t h, i;

	switch (code) {
	case 0x01:
		advance(r, el + E_POS, p + 4u);
		break;
	case 0x02:
		for (i = 0; i < 12; i += 4) {
			const float v = (float)((double)r->dt * rdf32(w + i));

			wrf32(el + E_POS + i,
			      (float)((double)v + rdf32(el + E_POS + i)));
		}
		break;
	case 0x03:
		if (!(rd32(r->gen + N_FLAGS) & NF_VU))
			advance(r, w, p + 4u);
		break;
	case 0x04:
		advance(r, el + E_ROT, p + 4u);
		refresh(r);
		break;
	case 0x05:
		advance(r, el + E_ROT, w);
		refresh(r);
		break;
	case 0x06:
	case 0x09:
		advance(r, w, p + 4u);
		refresh(r);
		break;
	case 0x07:
		advance(r, el + E_SCALE, p + 4u);
		refresh(r);
		break;
	case 0x08:
		advance(r, el + E_SCALE, w);
		refresh(r);
		break;
	case 0x0a:
		rgb_advance(r, p + 4u);
		break;
	case 0x0b:
		rgb_advance(r, w);
		break;
	case 0x0c: {
		const double dt = rdf32(rd32(G_SYS + RD) + SYS_STEP_RAW);

		for (i = 0; i < 8; i += 2) {
			const int16_t v = (int16_t)rd16(p + 4u + i);

			wr16(w + i,
			     (uint16_t)(rd16(w + i) + fx_ftol(dt * (double)v)));
		}
		break;
	}
	case 0x0d:
		shape_animate(r);
		break;
	case 0x0e: {
		const float org = rdf32(el + E_ORG_LIFE);

		r->t = org == 0.0f ?
			       0.0f :
			       (float)(1.0 - (double)rdf32(el + E_LIFE) / org);
		wrf32(r->frame + 0x14u, r->t);
		break;
	}
	case 0x0f:
	case 0x10:
	case 0x11:
		key_pos(r, w, r->t, code - 0x0fu);
		break;
	case 0x12:
	case 0x13:
	case 0x14:
		wrf32(el + E_ROT + (code - 0x12u) * 4u,
		      (float)angle_from(r, w));
		refresh(r);
		break;
	case 0x15:
	case 0x16:
	case 0x17:
		wrf32(el + E_SCALE + (code - 0x15u) * 4u,
		      (float)work_curve_from(w, r->t));
		refresh(r);
		break;
	case 0x18:
	case 0x19:
	case 0x1a:
		wr8(el + E_RGB + 2u - (code - 0x18u), key_byte(r, w));
		break;
	case 0x1b:
		wr8(el + E_RGB + 3u, key_byte(r, w));
		break;
	case 0x1c:
	case 0x1d:
		scroll_set(r, code - 0x1cu,
			   fx_mod(g, (float)work_curve_from(w, r->t), 2.0));
		break;
	case 0x1e:
	case 0x1f:
	case 0x20:
	case 0x21:
	case 0x22:
		key_morph(r, w, code - 0x1eu);
		break;
	case 0x24: {
		const float v = (float)work_curve_from(w, r->t);

		pushf(g, v);
		vcall(g, el, 0x34, 0x1004c559);
		break;
	}
	case 0x25:
		h = rd32(el + E_CHILD);
		if (rdf32(el + E_LIFE) != 0.0f && h)
			call_gen_idle(g, rd32(h), el, 0x1004b40f);
		break;
	case 0x27:
	case 0x28:
		i = code - 0x27u;
		scroll_set(r, i,
			   (double)r->dt * rdf32(p + 4u) +
				   rdf32(el + E_U + i * 4u));
		break;
	case 0x29:
	case 0x2a:
	case 0x2b:
		turbulence(r, p, w, code - 0x29u);
		break;
	case 0x2c: {
		const float k = (float)fx_pow(g, rdf32(p + 4u), r->dt);

		pushf(g, k);
		push(g, w);
		vcall(g, math(), M_SCALE_VEC, 0x1004c510);
		break;
	}
	case 0x2e:
	case 0x48:
		range_alpha(r, p, code == 0x48u);
		break;
	case 0x30:
	case 0x31:
	case 0x32:
		key_speed(r, w, code - 0x30u);
		break;
	case 0x35:
	case 0x36:
	case 0x37:
		wrf32(el + E_MORPH + 8u + (code - 0x35u) * 4u,
		      (float)angle_from(r, w));
		break;
	case 0x38:
	case 0x39:
	case 0x3a:
		wr8(el + E_SPEC_RGB + 2u - (code - 0x38u), key_byte(r, w));
		break;
	case 0x3b:
		wr8(el + E_SPEC_RGB + 3u, key_byte(r, w));
		break;
	case 0x3c:
	case 0x3d:
	case 0x3e:
		wr8(el + E_RGB + 2u - (code - 0x3cu), key_time_byte(w));
		break;
	case 0x3f:
		key_time_alpha(r, w);
		break;
	case 0x40:
	case 0x41:
	case 0x42:
		wrf32(el + E_SCALE + (code - 0x40u) * 4u,
		      work_curve(w, rdf32(G_TIME + RD)));
		refresh(r);
		break;
	case 0x43:
		if (!elem_takes(r, 0xe, 0x1004d494))
			break;
		{
			const double v = fx_curve(rd32(w), rd8(w + 4u),
						  rdf32(G_TIME + RD));
			const float f = (float)(v * 127.0);

			/* Rounded by adding 2^23. */
			wr16(el + E_VOLUME,
			     (uint16_t)fx_bits((float)((double)f + 8388608.0)));
		}
		break;
	case 0x44:
	case 0x6a:
		if (deref(rd32(w)) && rd32(w + 8u))
			wrf32(rd32(w + 8u) + (code == 0x44u ? 4u : 0xcu),
			      work_curve(w, r->t));
		break;
	case 0x49:
		wrf32(el + E_LIGHT, work_curve(w, rdf32(G_TIME + RD)));
		break;
	case 0x4a:
	case 0x4b:
	case 0x4c:
		wr8(el + E_SPEC_RGB + 2u - (code - 0x4au), key_time_byte(w));
		break;
	case 0x4d:
		wr8(el + E_SPEC_RGB + 3u, key_time_byte(w));
		break;
	case 0x54:
	case 0x55:
		i = code - 0x54u;
		scroll_set(r, i,
			   fx_mod(g,
				  (double)r->dt * work_curve(w, r->t) +
					  rdf32(el + E_U + i * 4u),
				  2.0));
		break;
	case 0x56:
	case 0x57:
	case 0x58:
		key_rot_speed(r, el + E_ROT + (code - 0x56u) * 4u,
			      angle_of(r, w, r->t), FX_PI_LOW, FX_2PI_LOW);
		break;
	case 0x59: {
		const double v = (double)rdf32(el + E_DEPTH) * rdf32(p + 4u) +
				 rdf32(p + 8u);

		wrf32(el + E_ROT + 8u, (float)(fx_mod(g, v, FX_2PI) - FX_PI));
		refresh(r);
		break;
	}
	case 0x5a: {
		double v = (double)rdf32(el + E_DEPTH) - rdf32(p + 0x10u);

		if (v > 0.0) {
			v = v * rdf32(p + 0x14u);
			for (i = 0; i < 12; i += 4)
				wrf32(el + E_SCALE + i,
				      (float)(v + rdf32(p + 4u + i)));
		} else {
			for (i = 0; i < 12; i += 4)
				wr32(el + E_SCALE + i, rd32(p + 4u + i));
		}
		refresh(r);
		break;
	}
	case 0x5b:
		wrf32(el + E_LIGHT, (float)work_curve_from(w, r->t));
		break;
	case 0x5c:
		wrf32(el + E_LIGHT - 4u, (float)work_curve_from(w, r->t));
		break;
	case 0x5d:
	case 0x5e:
		wrf32(el + E_LIGHT + 4u + (code - 0x5du) * 4u,
		      work_curve(w, r->t));
		break;
	case 0x61:
	case 0x62:
	case 0x63:
		key_rot_speed(r, el + E_ROT + (code - 0x61u) * 4u,
			      angle_of(r, w, rdf32(G_TIME + RD)), FX_PI,
			      FX_2PI);
		break;
	case 0x66:
	case 0x67:
	case 0x68:
		/* angle_of leaves nothing past pi for a second turn. */
		wrf32(el + E_ROT + (code - 0x66u) * 4u,
		      (float)angle_of(r, w, rdf32(G_TIME + RD)));
		refresh(r);
		break;
	case 0x6b:
	case 0x6c:
	case 0x6d:
		key_pos(r, w, rdf32(G_TIME + RD), code - 0x6bu);
		break;
	case 0x6e:
		range_morph(r, p);
		break;
	default:
		break;
	}
}

/* esp is at the return address, as at the entry. */
static void elem_idle_run(Guest *g, uint32_t gen, uint32_t el)
{
	const uint32_t esp0 = g->esp, frame = esp0 - 0x208u;
	struct elem_run r = { .g = g, .gen = gen, .el = el, .frame = frame };
	uint32_t p, m;

	r.work = el + (uint32_t)(int32_t)(int16_t)rd16(el + E_WORK);
	r.dt = step();
	/*
	 * The age is set by code 0x0e. The game reads its stack until then,
	 * where the last element left its own.
	 */
	r.t = rdf32(frame + 0x14u);
	g->esp = frame;
	m = matrix_take();
	wrf32(el + E_ALPHA, 1.0f);
	p = rd32(gen + N_IDLE_TAG);
	while (p) {
		const uint32_t w = rd32(p);

		if ((w & 0xffu) == 0x51u) {
			const uint32_t to = junction(p);

			if (to) {
				p = to;
				continue;
			}
		}
		elem_code(&r, p, w);
		g->esp = frame;
		p = tag_next(p, w);
	}
	matrix_give(m);
	g->esp = esp0;
}

/* ElemIdle as ExecTag calls it. */
static void call_elem_idle(Guest *g, uint32_t gen, uint32_t el)
{
	const uint32_t esp = g->esp;

	push(g, el);
	push(g, 0x10044a07 + RD);
	g_st.ticks++;
	if (elem_list_kind(rd32(gen + N_IDLE_TAG))) {
		elem_idle_run(g, gen, el);
	} else {
		g_st.ticks_game++;
		g->ecx = gen;
		rt_orig_fx_elem_idle(g);
	}
	g->esp = esp;
}

static void elem_idle_wrap(Guest *g)
{
	const uint32_t gen = g->ecx;

	g_st.ticks++;
	if (!elem_list_kind(rd32(gen + N_IDLE_TAG))) {
		g_st.ticks_game++;
		RT_NEXT(fx_elem_idle, elem_idle_wrap, g);
		return;
	}
	elem_idle_run(g, gen, rt_arg(g, 0));
	rt_return(g, 1, 4);
}

/* What an element's codes can write, its work area included. */
enum { DRY_SPAN = 0x400 };

/*
 * The dry check: the native code first, its result kept and undone, then the
 * game's. The game's result stays.
 */
static void elem_idle_dry(Guest *g)
{
	static uint8_t before[DRY_SPAN], mine[DRY_SPAN];
	const uint32_t gen = g->ecx, el = rt_arg(g, 0);
	const uint32_t work = (uint32_t)(int32_t)(int16_t)rd16(el + E_WORK);
	const uint32_t age = g->esp - 0x208u + 0x14u, old = rd32(age);
	const uint32_t span = work + 0x110u;

	if (span > DRY_SPAN || elem_list_kind(rd32(gen + N_IDLE_TAG)) != 2) {
		RT_NEXT(fx_elem_idle, elem_idle_dry, g);
		return;
	}
	memcpy(before, GUEST_PTR(el), span);
	elem_idle_run(g, gen, el);
	memcpy(mine, GUEST_PTR(el), span);
	memcpy(GUEST_PTR(el), before, span);
	wr32(age, old);
	g->ecx = gen;
	RT_NEXT(fx_elem_idle, elem_idle_dry, g);
	g_dry_calls++;
	if (!memcmp(mine, GUEST_PTR(el), span))
		return;
	if (g_dry_bad++ >= 5)
		return;
	for (uint32_t i = 0; i < span; i++)
		if (mine[i] != rd8(el + i)) {
			fprintf(stderr,
				"[fxfast] dry: element %08x differs at +%x, codes at %08x\n",
				el, i, rd32(gen + N_IDLE_TAG));
			break;
		}
}

/* ---- YmElem ---- */

/* The generator the element follows. */
static inline uint32_t elem_owner(uint32_t el)
{
	const uint32_t at = rd32(el + E_ATTACH);

	return deref(at ? at : rd32(el + E_DOC));
}

/* YmElem::GetRefMatrix */
static uint32_t elem_ref(uint32_t el)
{
	const uint32_t m = rd32(el + E_REF);

	return m ? m : rd32(elem_owner(el) + N_REF);
}

/* YmElem::GetFitPosScale and GetFitModelScale */
static uint32_t elem_fit_pos(uint32_t el)
{
	const uint32_t m = rd32(el + E_REF);

	return m ? m + 0x40u : elem_owner(el) + N_FIT_POS;
}

static uint32_t elem_fit_model(uint32_t el)
{
	const uint32_t m = rd32(el + E_REF);

	return m ? m + 0x50u : elem_owner(el) + N_FIT_MODEL;
}

static inline void copy3(uint32_t to, uint32_t from)
{
	for (uint32_t i = 0; i < 12; i += 4)
		wr32(to + i, rd32(from + i));
}

/* to = pos * the reference's scale */
static void fit_pos(uint32_t el, uint32_t to)
{
	const uint32_t k = elem_fit_pos(el);

	for (uint32_t i = 0; i < 12; i += 4)
		wrf32(to + i,
		      (float)((double)rdf32(el + E_POS + i) * rdf32(k + i)));
}

static void elem_delete(Guest *g, uint32_t el, uint32_t ret)
{
	push(g, 1);
	vcall(g, el, 0x18, ret);
}

/*
 * YmElem::ExecTag: one tick of life, tracking, then the codes. Returns 1 when
 * the element is gone. esp is at the return address, as at the entry.
 */
static int exec_tag(Guest *g, uint32_t el)
{
	const uint32_t esp0 = g->esp;
	const uint32_t gen = deref(rd32(el + E_DOC));
	int track = 1, gone = 0;

	g->esp = esp0 - 12u;
	wr8(el + E_LIVE, 1);
	if (rdf32(el + E_ORG_LIFE) != 0.0f) {
		const double life = (double)rdf32(el + E_LIFE) - step();
		const uint32_t target = rd32(rd32(el) + 0x40u);

		wrf32(el + E_LIFE, (float)life);
		if (life < 1.0) {
			uint32_t child;

			if (!gen) {
				elem_delete(g, el, 0x100449a5);
				gone = 1;
				goto out;
			}
			push(g, el);
			call(g, FN_ELEM_DIE, gen, 0x10044955);
			if (!(rdf32(el + E_LIFE) < 1.0f))
				goto alive;
			wr8(el + E_LIVE, 0);
			if (!(rd32(el + E_STATUS) >> 29 & 1u)) {
				elem_delete(g, el, 0x100449d4);
				gone = 1;
				goto out;
			}
			wr32(el + E_LIFE, 0);
			child = rd32(el + E_CHILD);
			if (child &&
			    (rd16(rd32(child) + 0x18u) & 0x7fffu) <= 1u) {
				elem_delete(g, el, 0x100449a5);
				gone = 1;
				goto out;
			}
			wr8(el + E_LIVE, 1);
		}
alive:
		if (target == ELEM_IS_NEVER + RD) {
			track = gen && gen_never(gen);
		} else {
			vcall(g, el, 0x40, 0x100449b9);
			track = (g->eax & 0xffu) != 0;
		}
	}
	if (track && gen && rd32(gen + N_FLAGS) & NF_TRACKING) {
		const uint32_t ref = elem_ref(el);

		if (ref) {
			push(g, ref);
			call(g, FN_TRACK, gen, 0x100449fb);
		}
	}
	if (gen) {
		call_elem_idle(g, gen, el);
	} else {
		for (uint32_t i = 0; i < 12; i += 4) {
			wr32(el + E_POS + i, 0);
			wr32(el + E_TRANS + i, 0);
		}
	}
out:
	g->esp = esp0;
	return gone;
}

/* YmElem::GetWorldPos into to, which is on the stack at esp + 0x10. */
static void world_pos(Guest *g, uint32_t el, uint32_t to)
{
	const uint32_t esp = g->esp, at = esp - 0x14u, ref = elem_ref(el);

	if (ref && rd32(el + E_DOC)) {
		fit_pos(el, at);
		g->esp = esp - 0x1cu;
		math3(g, M_APPLY, at, ref, at, 0x10044adc);
		g->esp = esp;
		copy3(to, at);
	} else {
		copy3(to, el + E_POS);
	}
}

/* YmElem::CalcTrans: the place in view space and the depth to sort by. */
static void calc_trans(Guest *g, uint32_t el)
{
	const uint32_t esp0 = g->esp, trans = el + E_TRANS, pos = el + E_POS;
	const uint32_t status = rd32(el + E_STATUS);
	const uint32_t doc = rd32(el + E_DOC), gen = deref(doc);
	double depth;
	float zofs, z;

	g->esp = esp0 - 0x1cu;
	if (status >> 2 & 1u) {
		if (status >> 3 & 1u) {
			copy3(trans, pos);
			if (gen && rd8(gen + 0xdfu) & 1u &&
			    rdf32(trans + 8u) < 0.6000000238418579f)
				wrf32(trans + 8u, 0.6000000238418579f);
		} else {
			math3(g, M_APPLY, trans,
			      rd32(G_SYS + RD) + SYS_VIEW_FIXED, pos,
			      0x10044dd6);
		}
	} else if (status >> 17 & 1u) {
		const uint32_t ref = gen ? elem_ref(el) : 0;
		const uint32_t at = g->esp + 0x10u;
		const int up = !(status & 1u) || status & 0x1c0u;

		for (uint32_t i = 0; i < 12; i += 4)
			wr32(at + i, ref ? rd32(ref + 0x30u + i) : 0);
		math3(g, M_APPLY, trans, rd32(G_SYS + RD) + SYS_VIEW, at,
		      0x10044e57);
		wrf32(trans, (float)((double)rdf32(pos) + rdf32(trans)));
		if (up)
			wrf32(trans + 4u, (float)((double)rdf32(pos + 4u) +
						  rdf32(trans + 4u)));
		else
			wrf32(trans + 4u, (float)((double)rdf32(trans + 4u) -
						  rdf32(pos + 4u)));
		wrf32(trans + 8u,
		      (float)((double)rdf32(pos + 8u) + rdf32(trans + 8u)));
	} else {
		const uint32_t at = g->esp + 0x10u;

		world_pos(g, el, at);
		math3(g, M_APPLY, trans, rd32(G_SYS + RD) + SYS_VIEW, at,
		      0x10044edf);
	}
	g->esp = esp0;
	zofs = rdf32(el + E_ZOFS);
	z = rdf32(trans + 8u);
	if (status >> 22 & 1u)
		depth = zofs;
	else if (status >> 2 & 1u && status >> 3 & 1u &&
		 fabsf(zofs) > 0.029999999329447746f)
		depth = (1.0 - zofs) - z;
	else
		depth = (double)zofs - z;
	if (status >> 27 & 1u)
		depth = ((double)zofs - z) + 400.0;
	wrf32(el + E_DEPTH, (float)depth);
	wr32(el + E_DEPTH + 4u, 0);
	wr32(el + 0x13cu, rd32(trans + 8u));
}

/* YmElem::CalcMatrix: scale and turn, only when something changed them. */
static void calc_matrix(Guest *g, uint32_t el)
{
	const uint32_t esp0 = g->esp, local = el + E_LOCAL;
	const uint32_t scale = el + E_SCALE, status = rd32(el + E_STATUS);
	const uint32_t gen = deref(rd32(el + E_DOC));
	const int due = rd8(el + E_REFRESH) ||
			(!rd32(el + E_REF) && rd32(gen + N_REF));
	const int fit = gen && rd8(gen + 0x37u) & 0xfu;
	const int scale_last = status >> 1 & 1u;
	uint32_t m, k;

	wr8(el + E_REFRESH, 0);
	if (!due)
		return;
	g->esp = esp0 - 0xcu;
	push(g, local);
	vcall(g, math(), M_IDENTITY, 0x100744c1);
	k = fit ? elem_fit_model(el) : 0;
	if (!scale_last)
		for (uint32_t i = 0; i < 3; i++) {
			const uint32_t to = local + i * 0x14u, a = i * 4u;

			if (fit)
				wrf32(to, (float)((double)rdf32(scale + a) *
						  rdf32(k + a)));
			else
				wr32(to, rd32(scale + a));
		}
	m = matrix_take();
	push(g, rd32(el + E_ROT + 8u));
	push(g, rd32(el + E_ROT + 4u));
	push(g, rd32(el + E_ROT));
	push(g, m);
	if (status >> 9 & 1u)
		vcall(g, math(), M_ROT_ZYX, 0x10044c41);
	else
		vcall(g, math(), M_ROT, 0x10044c46);
	math3(g, M_MUL3, local, local, m, 0x10044c54);
	if (scale_last) {
		push(g, m);
		vcall(g, math(), M_IDENTITY, 0x100744c1);
		for (uint32_t i = 0; i < 3; i++) {
			const uint32_t to = m + i * 0x14u, a = i * 4u;
			double v = rdf32(scale + a);

			if (fit)
				v = v * rdf32(k + a);
			wrf32(to, (float)(v * rdf32(to)));
		}
		math3(g, M_MUL3, local, local, m, 0x10044cf5);
	}
	matrix_give(m);
	g->esp = esp0;
}

/* The draw list keeps buckets by depth, each with its nearest elements last. */
static void list_add(uint32_t list, uint32_t task)
{
	const float lo = rdf32(list + 0xcu), hi = rdf32(list + 0x10u);
	float d = rdf32(task), key = d;
	uint32_t at, next;
	int32_t i;

	if (!isfinite(d))
		return;
	if (rd32(task + 0x14u)) {
		wr32(task + 0x14u, rd32(task + 0x14u) + 1u);
		return;
	}
	if (d < lo)
		key = lo;
	else if (d > hi)
		key = hi;
	key = (float)((double)key - lo);
	i = (int32_t)(fx_bits((float)((double)key * rdf32(list + 0x14u) +
				      8388608.0)) -
		      0x4affffffu);
	if (i > (int32_t)rd32(list + 8u))
		i = (int32_t)rd32(list + 8u);
	at = rd32(list + 4u) + ((uint32_t)i << 5);
	next = rd32(at + 4u);
	while (next && !(rdf32(next) < key)) {
		at = next;
		next = rd32(at + 4u);
	}
	wr32(task + 0x10u, at);
	wr32(task + 4u, next);
	if (next)
		wr32(next + 0x10u, task);
	wr32(at + 4u, task);
	wr32(task + 0x14u, rd32(task + 0x14u) + 1u);
	wr32(G_LISTED + RD, rd32(G_LISTED + RD) + 1u);
}

/*
 * The world matrix when the element will draw, then its place in the list.
 * Every drawing routine makes that matrix again before it reads it, and the
 * PS2's OnMove does not make it, so lean leaves it out.
 */
static void elem_list(Guest *g, uint32_t el)
{
	const uint32_t gen = deref(rd32(el + E_DOC));

	if (!rd8(el + E_UNLISTED) && gen && !(rd8(gen + 0xdeu) & 0x80u)) {
		if (rd32(el + E_STATUS) >> 18 & 1u) {
			call(g, FN_SCREEN, el, 0x100458cf);
			if (!(g->eax & 0xffu))
				return;
		} else if (!g_lean) {
			const uint32_t esp = g->esp;

			g->esp = esp - 0x20u;
			call(g, FN_WORLD, el, 0x1004577a);
			g->esp = esp;
		}
	}
	if (!(rdf32(el + E_ALPHA) >= 0.009999999776482582f)) {
		wrf32(el + E_ALPHA, 1.0f);
		return;
	}
	wr32(el + E_TASK, rd32(el + E_DEPTH));
	list_add(rd32(G_LIST + RD), el + E_TASK);
}

/* YmElem::CalcRotAhead turns an element to its path or the camera. */
static void rot_ahead(Guest *g, uint32_t el, const uint32_t *old, uint32_t ret)
{
	const uint32_t mode = rd32(el + E_STATUS) >> 6 & 7u;

	if (!deref(rd32(el + E_DOC)) || !mode || mode > 3)
		return;
	push(g, old[2]);
	push(g, old[1]);
	push(g, old[0]);
	call(g, FN_ROT_AHEAD, el, ret);
}

static inline int elem_paused(uint32_t el)
{
	const uint32_t gen = deref(rd32(el + E_DOC));

	return gen && rd8(gen + N_PAUSE) & 1u;
}

/* ExecTag from a move, whose frame is at esp. */
static int move_exec(Guest *g, uint32_t el, uint32_t ret)
{
	int gone;

	push(g, ret + RD);
	gone = exec_tag(g, el);
	g->esp += 4u;
	return gone;
}

static void move_trans(Guest *g, uint32_t el)
{
	g->esp -= 4u;
	calc_trans(g, el);
	g->esp += 4u;
}

static void move_matrix(Guest *g, uint32_t el)
{
	g->esp -= 4u;
	calc_matrix(g, el);
	g->esp += 4u;
}

static void exec_wrap(Guest *g)
{
	rt_return(g, (uint32_t)exec_tag(g, g->ecx), 0);
}

static void move_wrap(Guest *g)
{
	const uint32_t el = g->ecx, esp0 = g->esp;
	uint32_t old[3], al = 1;

	for (uint32_t i = 0; i < 3; i++)
		old[i] = rd32(el + E_POS + i * 4u);
	g->esp = esp0 - 0x18u;
	if (move_exec(g, el, 0x1004586f))
		goto out;
	al = 0;
	move_trans(g, el);
	if (rdf32(el + E_ALPHA) == 0.0f) {
		wrf32(el + E_ALPHA, 1.0f);
		goto out;
	}
	move_matrix(g, el);
	rot_ahead(g, el, old, 0x100458c8);
	elem_list(g, el);
out:
	g->esp = esp0;
	rt_return(g, al, 0);
}

static void move_vu_wrap(Guest *g)
{
	const uint32_t el = g->ecx, esp0 = g->esp;
	uint32_t al = 1;

	g->esp = esp0 - 4u;
	if (move_exec(g, el, 0x100458f8) || elem_paused(el))
		goto out;
	al = 0;
	move_trans(g, el);
	if (rdf32(el + E_ALPHA) == 0.0f)
		goto out;
	move_matrix(g, el);
	if (elem_ref(el))
		fit_pos(el, el + E_LOCAL + 0x30u);
	else
		copy3(el + E_LOCAL + 0x30u, el + E_POS);
	elem_list(g, el);
out:
	g->esp = esp0;
	rt_return(g, al, 0);
}

static void move_vum_wrap(Guest *g)
{
	const uint32_t el = g->ecx, esp0 = g->esp;
	uint32_t old[3], al = 1;

	if (elem_paused(el))
		goto out;
	for (uint32_t i = 0; i < 3; i++)
		old[i] = rd32(el + E_POS + i * 4u);
	g->esp = esp0 - 0x18u;
	if (move_exec(g, el, 0x10045a0a))
		goto out;
	al = 0;
	move_trans(g, el);
	if (rdf32(el + E_ALPHA) == 0.0f)
		goto out;
	move_matrix(g, el);
	rot_ahead(g, el, old, 0x10045a50);
out:
	g->esp = esp0;
	rt_return(g, al, 0);
}

/* ---- the ring ---- */

enum { RING_MAX = 64, RING_KINDS = 4 };

/* The sines around a circle of n parts, kept for the last few n. */
struct ring_turn {
	int32_t n;
	double s[RING_MAX], c[RING_MAX];
};

static const struct ring_turn *ring_turn(int32_t n)
{
	static struct ring_turn kept[RING_KINDS];
	static unsigned int at;
	struct ring_turn *k;

	for (unsigned int i = 0; i < RING_KINDS; i++)
		if (kept[i].n == n)
			return &kept[i];
	k = &kept[at++ % RING_KINDS];
	k->n = n;
	for (int32_t i = 1; i < n; i++) {
		const double a = (double)i * FX_2PI_LOW / n;

		k->s[i] = sin(a);
		k->c[i] = cos((double)(float)a);
	}
	return k;
}

/* One edge of a band: its height, its radius and its colour. */
struct ring_edge {
	float y, r;
	uint32_t rgb;
};

static void ring_edge(struct ring_edge *e, float k, const float *rad,
		      uint32_t col, float size)
{
	const double inv = 1.0 - (double)k;
	const float inner = (float)inv;
	float a = (float)((inv * rad[0] + (double)k * rad[1]) *
			  1.570796012878418);

	e->r = (float)(cos(a) * size);
	e->y = (float)-(sin(a) * size);
	e->rgb = fx_rgb_add(fx_rgb_scale(rd32(col), inner),
			    fx_rgb_scale(rd32(col + 4u), k));
}

static inline uint32_t ring_vertex(uint32_t p, float x, float y, float z,
				   uint32_t rgb)
{
	wrf32(p, x);
	wrf32(p + 4u, y);
	wrf32(p + 8u, z);
	wr32(p + 12u, rgb);
	return p + 16u;
}

/* KO_DrawRing: bands between radii, each cut fine enough to look round. */
static void ring_wrap(Guest *g)
{
	const uint32_t esp0 = g->esp;
	const float size = rdf32(esp0 + 4u);
	const int32_t radii = (int32_t)rd32(esp0 + 8u);
	const int32_t parts = (int32_t)rd32(esp0 + 0xcu);
	const uint32_t cols = rd32(esp0 + 0x10u), rads = rd32(esp0 + 0x14u);
	const struct ring_turn *turn;

	if (parts > RING_MAX) {
		RT_NEXT(fx_ring, ring_wrap, g);
		return;
	}
	g_st.rings++;
	turn = parts > 1 ? ring_turn(parts) : NULL;
	g->esp = esp0 - 0x4cu;
	for (int32_t band = 0; band < (int32_t)((uint32_t)radii - 1u); band++) {
		const uint32_t col = cols + (uint32_t)band * 4u;
		const float rad[2] = { rdf32(rads + (uint32_t)band * 4u),
				       rdf32(rads + (uint32_t)band * 4u + 4u) };
		int32_t cuts = (int32_t)fx_ftol(((double)rad[1] - rad[0]) *
						12.048192977905273);
		struct ring_edge a, b = { 0 };

		if (!cuts)
			cuts = 1;
		if (cuts > 0)
			ring_edge(&b, (float)(0.0 / cuts), rad, col, size);
		for (int32_t i = 0; i < cuts; i++) {
			uint32_t p;

			a = b;
			ring_edge(&b, (float)((double)(i + 1) / (float)cuts),
				  rad, col, size);
			push(g, (uint32_t)parts * 2u + 2u);
			call(g, FN_VTX_OPEN, rd32(G_VTX + RD), 0x1003d5d8);
			call(g, FN_VTX_LOCK, rd32(G_VTX + RD), 0x1003d5e3);
			p = g->eax;
			p = ring_vertex(p, 0.0f, a.y, a.r, a.rgb);
			p = ring_vertex(p, 0.0f, b.y, b.r, b.rgb);
			for (int32_t n = 1; n < parts; n++) {
				const double s = turn->s[n], c = turn->c[n];

				p = ring_vertex(p, (float)(a.r * s), a.y,
						(float)(a.r * c), a.rgb);
				p = ring_vertex(p, (float)(b.r * s), b.y,
						(float)(b.r * c), b.rgb);
			}
			p = ring_vertex(p, 0.0f, a.y, a.r, a.rgb);
			ring_vertex(p, 0.0f, b.y, b.r, b.rgb);
			call(g, FN_VTX_UNLOCK, rd32(G_VTX + RD), 0x1003d6e1);
			if ((int32_t)rd32(G_RINGS + RD) > 0x14) {
				push(g, ~0u);
				push(g, 0);
				push(g, 5);
				push(g, (uint32_t)parts * 2u);
				push(g, 0);
				call(g, FN_VTX_DRAW, rd32(G_VTX + RD),
				     0x1003d702);
			} else {
				wr32(G_RINGS + RD, rd32(G_RINGS + RD) + 1u);
			}
		}
	}
	g->esp = esp0 + 4u;
}

/* ---- the switch ---- */

static void fx_install(void)
{
	RT_WRAP_IF(fx_sysidle, g_on, RT_ORDER_NORMAL, sysidle_wrap);
	RT_WRAP_IF(fx_idle, g_on, RT_ORDER_NORMAL, idle_wrap);
	RT_WRAP_IF(fx_exec, g_on, RT_ORDER_NORMAL, exec_wrap);
	RT_WRAP_IF(fx_elem_idle, g_on, RT_ORDER_NORMAL, elem_idle_wrap);
	RT_WRAP_IF(fx_elem_idle, g_dry, RT_ORDER_NORMAL, elem_idle_dry);
	RT_WRAP_IF(fx_move, g_on, RT_ORDER_NORMAL, move_wrap);
	RT_WRAP_IF(fx_move_vu, g_on, RT_ORDER_NORMAL, move_vu_wrap);
	RT_WRAP_IF(fx_move_vum, g_on, RT_ORDER_NORMAL, move_vum_wrap);
	RT_WRAP_IF(fx_ring, g_on, RT_ORDER_NORMAL, ring_wrap);
}

/* 0 when the translation lacks one of the game's functions. */
static int fx_resolve(void)
{
	for (unsigned int i = 0; i < FN_COUNT; i++) {
		g_fn[i] = rt_lookup_any(g_fn_at[i] + RD);
		if (!g_fn[i])
			return 0;
	}
	return 1;
}

static int env_level(const char *name)
{
	const char *v = getenv(name);

	return v && (v[0] == '1' || v[0] == '2') ? v[0] - '0' : 0;
}
#endif

void fxfast_setup(void)
{
#if defined(HAVE_FXFAST)
	const int level = env_level("FFXI_FXFAST");

	if (env_level("FFXI_FXFAST_DRY"))
		g_dry = fx_resolve();
	else if (level)
		g_on = fx_resolve();
	g_lean = g_on && level == 2;
	fx_install();
#endif
}

int fxfast_set(int on)
{
#if defined(HAVE_FXFAST)
	if (g_dry)
		return -2;
	if (on && !fx_resolve())
		return -1;
	g_on = on != 0;
	g_lean = on == 2;
	fx_install();
	return 0;
#else
	(void)on;
	return -1;
#endif
}

int fxfast_get(void)
{
#if defined(HAVE_FXFAST)
	return g_dry ? -2 : g_on + g_lean;
#else
	return 0;
#endif
}

unsigned int fxfast_dry_bad(void)
{
#if defined(HAVE_FXFAST)
	return g_dry_bad;
#else
	return 0;
#endif
}

unsigned int fxfast_dry_calls(void)
{
#if defined(HAVE_FXFAST)
	return g_dry_calls;
#else
	return 0;
#endif
}

void fxfast_frame(void)
{
#if defined(HAVE_FXFAST)
	static uint64_t since;
	uint64_t now;

	if (!g_on && !g_dry)
		return;
	now = rt_monotonic_ns();
	if (now - since < 5000000000ull)
		return;
	since = now;
	if (g_dry)
		fprintf(stderr, "[fxfast] dry: %u compared, %u differ\n",
			g_dry_calls, g_dry_bad);
	else
		fprintf(stderr,
			"[fxfast] generators %u (%u the game's), elements %u (%u the game's), rings %u\n",
			g_st.idles - g_st0.idles,
			g_st.idles_game - g_st0.idles_game,
			g_st.ticks - g_st0.ticks,
			g_st.ticks_game - g_st0.ticks_game,
			g_st.rings - g_st0.rings);
	g_st0 = g_st;
#endif
}
