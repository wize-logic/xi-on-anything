/*
 * The effects' drawing as native code (host/fxdraw.h). The fx_list wrap is
 * the walk of the depth-sorted list (10055330, YmSortElem::SysDraw on the
 * PS2). By the game's names it holds:
 *  - 10045e80, an element's draw: colour, states, projection, OnDraw;
 *  - 100465f0 and 10047100, the states before and after OnDraw;
 *  - 10045b50, YmElem::GetScreenMatrix;
 *  - 1003e940, YmMmdElem::OnDraw: sprites;
 *  - 100409b0, YmVumElem::OnDraw: map models (10181e90) and the effects'
 *    own meshes (10040030).
 *
 * The game sets about 80 device states an element and puts them back after
 * it. Here a state waits until something draws, and only its last value goes
 * to the device. Everything not drawn natively is called with the device up
 * to date, so each draw sees the state the game gives it. The draws
 * themselves stay the game's (1000ca00).
 *
 * Elements that are lit, need the frame's own alpha or are of another kind
 * run the game's 10045e80.
 */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif
#include "fxdraw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/portable/gthread.h"
#include "../runtime/portable/gwin.h"
#include "../runtime/portable/winapi/d3d8.h"
#include "build.h"
#include "fxdraw_core.h"
#include "runtime.h"

/* The addresses below are the 2025-11-12 image's. */
#if defined(FFXI_WRAP_FX_LIST)
#if FFXI_WRAP_FX_LIST == 0x10055330u
#define HAVE_FXDRAW 1
#endif
#endif

#if defined(HAVE_FXDRAW)

/* Hooks inside the game's walk. While one is set, the game walks. */
#if defined(FFXI_HOOK_FX_DRAW)
extern GuestFn rt_hook_fx_draw;
#else
#define rt_hook_fx_draw NULL
#endif
#if defined(FFXI_HOOK_CULL_TEST2)
extern GuestFn rt_hook_cull_test2;
#else
#define rt_hook_cull_test2 NULL
#endif

#define A_(a) ((uint32_t)(a) + RD)

/* The game's globals. */
enum {
	G_GFX = 0x104544bc, /* the device's wrapper */
	G_VIEW = 0x1045474c,
	G_SYS = 0x10479df8,
	G_COLOUR = 0x10479a5c,
	G_MATERIAL = 0x10479a78,
	G_FOG_END = 0x10479a2c,
	G_FOG_COLOUR = 0x10479a30,
	G_FOG_START = 0x10479a48,
	G_MATH = 0x1047adcc,
	G_IDENT_MADE = 0x1047ac28,
	G_MAP = 0x105fd17c, /* the map's renderer */
	G_ZBIAS_AFTER = 0x105ece58,
	G_ZBIAS = 0x10627728,
	G_ENV = 0x10627d5c,
	G_RING = 0x104799fc, /* vertices written at each draw, 24 bytes each */
	G_D3DX_MUL = 0x103ca2cc,
};

/* The game's functions and tables this file knows. */
enum {
	AT_TASK_DRAW = 0x100553b0, /* a list node's callback: slot 0x2c */
	AT_DEPTH = 0x100552b0, /* that of the list's own 500 or so: empty */
	AT_ELEM_DRAW = 0x10045e80,
	AT_PRE_DRAW_NONE = 0x100368c0,
	AT_ONDRAW_SPRITE = 0x1003e940,
	AT_ONDRAW_MODEL = 0x100409b0,
	AT_ONDRAW_LAMP = 0x10056210,
	AT_ONDRAW_SHIMMER = 0x10042500,
	AT_ONDRAW_NONE = 0x100470f0,
	AT_MATH_VT = 0x1032a368,
	AT_D3DX_MUL = 0x102f243b,
};

enum {
	SYS_VIEW = 0xb50,
	SYS_VIEW_FIXED = 0xb90,
	SYS_VIEW_X = 0xd10,
	SYS_VIEW_Y = 0xd50,
	SYS_VIEW_XY = 0xc10,
	SYS_SCREEN = 0xb10, /* the projection to the screen */
	SYS_GFX = 0xdc8,
	SYS_DEVICE = 0xebc,
	GFX_DEVICE = 0xc,
	GFX_SCENE = 0x194, /* the world's target as a texture */
	GFX_TWICE = 0x828, /* each draw may be made for two targets */
	GFX_WORLD = 0x93c, /* copies of the last transforms */
	GFX_TABLE_FOG = 0x92d,
	GFX_VERTEX_FOG = 0x92e,
	GFX_RANGE_FOG = 0x92f,
	GFX_SEEN = 0x97c,
	GFX_PROJ = 0x9bc,
	MATH_IDENT = 0x810,
	MATH_ROT_X = 0x850,
	MATH_POOL = 0xa10, /* spare matrices, and how many are taken */
	MATH_TAKEN = 0xa90,
	MAP_VIEW_PROJ = 0x38e5c,
	MAP_PRIMS = 0x38d48,
	MAP_PROJ_WAS = 0x39550, /* the projection an element's draw puts back */
	MAP_NEARER = 0x39594, /* added to both planes for effects */
	MAP_BY_PLANES = 0x39598, /* depth offsets: 1 so, 0 by ZBIAS */
};

/* YmElem. */
enum {
	E_POS = 0x54,
	E_LOCAL = 0x60,
	E_WORLD = 0xa0,
	E_RGB = 0xf8,
	E_DOC = 0xfc,
	E_ATTACH = 0x100,
	E_MODEL = 0x104,
	E_REF = 0x108,
	E_STATUS = 0x10c,
	E_U = 0x120,
	E_ZOFS = 0x128,
	E_CLIP_ALPHA = 0x134,
	E_ALPHA = 0x138,
	E_MODE = 0x16c,
	E_FRAME = 0x170,
	E_MAP_MODEL = 0x179,
	E_HIDDEN = 0x17a,
	E_UV_SET = 0x17b,
	E_TRANS = 0x188,
	E_AMOUNT = 0x194, /* a shimmer's offset */
};

#define ST_BILLBOARD 0x1u
#define ST_CAM_OFF 0x4u
#define ST_ANGLE_OFF 0x8u
#define ST_KEEP_Z 0x1000u
#define ST_ROTX_OFF 0x2000u
#define ST_ROTY_OFF 0x4000u
#define ST_LIT 0x10000u
#define ST_WORLD 0x20000u
#define ST_NO_ZOFS (1u << 22 | 1u << 27)
#define ST_NO_FOG (1u << 25)
#define ST_PLAIN (1u << 28)

/* The game's functions this file calls. */
enum fxd_fn {
	FN_AMBIENT,
	FN_FOG,
	FN_DENSITY,
	FN_DRAW,
	FN_RING_TAKE,
	FN_RING_LOCK,
	FN_RING_DONE,
	FN_COUNT
};
static const uint32_t g_fn_at[FN_COUNT] = { 0x1018a110, 0x1018a150, 0x10002d80,
					    0x1000ca00, 0x10043e20, 0x10043f40,
					    0x10043fb0 };
static GuestFn g_fn[FN_COUNT];

static int g_on;
static int g_shimmer = 1; /* FFXI_FXDRAW_SHIMMER=0: the game's */
static struct FxDrawStats g_st;

/* ---- states that wait for a draw ---- */

/* A render state's index, or a texture stage state's past them. */
#define TSS(stage, type) (256u + (stage) * 32u + (type))
enum { STATES = 256 + 4 * 32 };

struct fxd_set {
	uint16_t i, v;
};

/* A matrix the device gets: words, or where the guest has them. */
struct fxd_xf {
	union {
		uint32_t w[16];
		float f[16];
	};
	uint32_t at;
	uint32_t held; /* the device has the matrix at this address */
	int waits;
};
enum { XF_SEEN, XF_PROJ, XF_WORLD, XF_TEX, XFS };
#define AT_NEARER 1u /* no guest address: g_w.nearer */

static struct {
	uint32_t val[STATES];
	/* The epoch: the device holds val. One more: val waits. */
	uint32_t at[STATES];
	uint32_t epoch;
	uint16_t wait[STATES];
	unsigned int waits;
	struct fxd_xf xf[XFS];
	float nearer[16]; /* the projection with its planes moved */
	uint32_t tex, vs, vb, stride;
	uint8_t tex_waits, tex_held, vs_waits, vs_held;
	uint8_t vb_waits, vb_held, mat_waits, mat_held;
	/* The fog and ambient light of the last element's document. */
	uint32_t env_doc, ambient;
	uint8_t fog_held, ambient_held;
} g_w;

/* The game touched the device: nothing is known about it any more. */
static void fxd_forget(void)
{
	g_w.epoch += 2;
	if (g_w.epoch < 2) {
		memset(g_w.at, 0, sizeof(g_w.at));
		g_w.epoch = 2;
	}
	for (unsigned int i = 0; i < XFS; i++)
		g_w.xf[i].held = 0;
	g_w.tex_held = g_w.vs_held = g_w.vb_held = g_w.mat_held = 0;
	g_w.fog_held = g_w.ambient_held = 0;
}

static inline void fxd_want(unsigned int i, uint32_t v)
{
	g_st.asked++;
	if (g_w.val[i] == v && g_w.at[i] >= g_w.epoch)
		return;
	g_w.val[i] = v;
	if (g_w.at[i] != g_w.epoch + 1u) {
		g_w.at[i] = g_w.epoch + 1u;
		g_w.wait[g_w.waits++] = (uint16_t)i;
	}
}

static inline void fxd_all(const struct fxd_set *s, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		fxd_want(s[i].i, s[i].v);
}
#define ALL(list) fxd_all(list, sizeof(list) / sizeof((list)[0]))

/* The guest's matrix at m, which keeps its words until the walk ends. */
static inline void fxd_xf_at(unsigned int which, uint32_t m)
{
	g_w.xf[which].at = m;
	g_w.xf[which].waits = 1;
	g_st.asked++;
}

static inline void fxd_xf_words(unsigned int which)
{
	g_w.xf[which].at = 0;
	g_w.xf[which].waits = 1;
	g_st.asked++;
}

static inline void fxd_texture(uint32_t tex)
{
	g_st.asked++;
	/* The device refuses what is no object of its own. */
	if (tex && ((tex & 7u) || !gwin_is_committed(tex)))
		return;
	if (g_w.tex != tex)
		g_w.tex_held = 0;
	g_w.tex = tex;
	g_w.tex_waits = !g_w.tex_held;
}

static inline void fxd_shader(uint32_t vs)
{
	g_st.asked++;
	if (g_w.vs != vs)
		g_w.vs_held = 0;
	g_w.vs = vs;
	g_w.vs_waits = !g_w.vs_held;
}

static inline void fxd_stream(uint32_t vb, uint32_t stride)
{
	g_st.asked++;
	if (g_w.vb != vb || g_w.stride != stride)
		g_w.vb_held = 0;
	g_w.vb = vb;
	g_w.stride = stride;
	g_w.vb_waits = !g_w.vb_held;
}

static inline void fxd_material(void)
{
	g_st.asked++;
	g_w.mat_waits = !g_w.mat_held;
}

static void fxd_flush_xf(unsigned int which)
{
	static const uint16_t type[XFS] = { 2, 3, 0x100, 0x10 };
	struct fxd_xf *x = &g_w.xf[which];
	const uint32_t gfx = rd32(A_(G_GFX));

	x->waits = 0;
	if (x->at) {
		if (x->held == x->at)
			return;
		if (x->at == AT_NEARER)
			memcpy(x->w, g_w.nearer, sizeof(x->w));
		else
			fxd_words(x->w, x->at, 16);
	}
	x->held = x->at;
	/* The wrapper's copy. The projection is set past the wrapper. */
	if (which == XF_SEEN)
		fxd_store(gfx + GFX_SEEN, x->w, 16);
	else if (which == XF_WORLD)
		fxd_store(gfx + GFX_WORLD, x->w, 16);
	d3d8_host_transform(type[which], x->w);
	g_st.set++;
}

/* The device as the game would have it now. */
static void fxd_flush(void)
{
	for (unsigned int k = 0; k < g_w.waits; k++) {
		const unsigned int i = g_w.wait[k];

		g_w.at[i] = g_w.epoch;
		if (i < 256)
			d3d8_host_rs(i, g_w.val[i]);
		else
			d3d8_host_tss((i - 256) >> 5, i & 31u, g_w.val[i]);
	}
	g_st.set += g_w.waits;
	g_w.waits = 0;
	for (unsigned int i = 0; i < XFS; i++)
		if (g_w.xf[i].waits)
			fxd_flush_xf(i);
	if (g_w.tex_waits)
		d3d8_host_texture(0, g_w.tex);
	if (g_w.vs_waits)
		d3d8_host_vs(g_w.vs);
	if (g_w.vb_waits)
		d3d8_host_stream(0, g_w.vb, g_w.stride);
	if (g_w.mat_waits) {
		uint32_t w[17];

		fxd_words(w, A_(G_MATERIAL), 17);
		d3d8_host_material(w);
	}
	g_st.set += g_w.tex_waits + g_w.vs_waits + g_w.vb_waits + g_w.mat_waits;
	g_w.tex_held |= g_w.tex_waits;
	g_w.vs_held |= g_w.vs_waits;
	g_w.vb_held |= g_w.vb_waits;
	g_w.mat_held |= g_w.mat_waits;
	g_w.tex_waits = g_w.vs_waits = g_w.vb_waits = g_w.mat_waits = 0;
}

/* ---- the walk ---- */

struct fxd {
	Guest *g;
	uint32_t sys, gfx, math, map;
	uint32_t frame; /* the stack for calls, below the game's own frames */
	int by_planes;
	float nearer; /* added to the planes, 0 with ZBIAS */
	int nearer_ok; /* g_w.nearer is this view's */
	uint32_t shimmers; /* drawn from the walk's copy of the picture */
	double cot; /* of the view's angle, for the depth offset */
	float angle;
	int angle_ok;
};

static inline void push(Guest *g, uint32_t v)
{
	g->esp -= 4;
	wr32(g->esp, v);
}

/* A game's function: ret is its return address, args[0] the first. */
static void fxd_call(struct fxd *f, enum fxd_fn fn, uint32_t self, uint32_t ret,
		     const uint32_t *args, unsigned int n)
{
	Guest *g = f->g;

	g->esp = f->frame;
	while (n--)
		push(g, args[n]);
	push(g, A_(ret));
	g->ecx = self;
	g_fn[fn](g);
}

static inline uint32_t deref(uint32_t handle)
{
	return handle ? rd32(handle) : 0;
}

/* YmGenerater's reference matrix, or the element's own (10047200). */
static uint32_t fxd_ref(uint32_t e)
{
	const uint32_t own = rd32(e + E_REF), att = rd32(e + E_ATTACH);

	if (own)
		return own;
	return rd32(deref(att ? att : rd32(e + E_DOC)) + 0xa4);
}

/* YmElem::GetPreCalcCamera (10045a60). */
static uint32_t fxd_camera(const struct fxd *f, uint32_t st)
{
	static const uint16_t at[4] = { SYS_VIEW_FIXED, SYS_VIEW_X, SYS_VIEW_Y,
					SYS_VIEW_XY };

	if (st & ST_ANGLE_OFF)
		return f->math + MATH_IDENT;
	return f->sys + at[st / ST_ROTX_OFF & 3u];
}

static inline void fxd_copy(uint32_t to, uint32_t from, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		wr32(to + 4u * i, rd32(from + 4u * i));
}

/* A spare matrix. The caller is done with it before the game runs. */
static inline uint32_t fxd_spare(const struct fxd *f)
{
	return rd32(f->math + MATH_POOL + 4u * rd32(f->math + MATH_TAKEN));
}

/* A billboard's matrix: turned to face the view, and never too thin. */
static void fxd_billboard(const struct fxd *f, uint32_t e, uint32_t st)
{
	const uint32_t w = e + E_WORLD;
	const int upright = (st & ST_CAM_OFF) && (st & ST_ANGLE_OFF);
	float z;

	if (upright) {
		static const float flip[16] = { 1, 0, 0, 0, 0, -1, 0, 0,
						0, 0, 1, 0, 0, 0,  0, 1 };
		const uint32_t m = fxd_spare(f);

		fxd_copy(w, e + E_LOCAL, 16);
		fxd_copy(w + 0x30, e + E_TRANS, 3);
		for (unsigned int i = 0; i < 16; i++)
			wrf32(m + 4u * i, flip[i]);
		fxd_product(w, m, w);
	} else {
		static float s, c;
		const uint32_t m = f->math + MATH_ROT_X;

		if (c == 0.0f) {
			s = (float)sin((double)3.1415920257568359375f);
			c = (float)cos((double)3.1415920257568359375f);
		}
		wrf32(m + 0x18, s);
		wrf32(m + 0x24, -s);
		wrf32(m + 0x28, c);
		wrf32(m + 0x14, c);
		fxd_product(w, e + E_LOCAL, m);
		fxd_copy(w + 0x30, e + E_TRANS, 3);
	}
	z = rdf32(w + 0x38);
	if (fabsf(z) < 0.2f) {
		if (z != 0.0f) {
			const double k = (double)0.2f / z;

			wrf32(w + 0x38, (float)-(k * z));
			wrf32(w, (float)(k * rdf32(w)));
			wrf32(w + 0x14, (float)(k * rdf32(w + 0x14)));
			wrf32(w + 0x30, (float)(k * rdf32(w + 0x30)));
			wrf32(w + 0x34, (float)-(k * rdf32(w + 0x34)));
		}
	} else if (upright) {
		wr32(w + 0x38, rd32(w + 0x38) ^ 0x80000000u);
		wr32(w + 0x34, rd32(w + 0x34) ^ 0x80000000u);
	}
}

/* YmElem::GetScreenMatrix: the element's world matrix. */
static void fxd_world(const struct fxd *f, uint32_t e, uint32_t st)
{
	const uint32_t w = e + E_WORLD;
	uint32_t cam;

	if (((st & ST_BILLBOARD) && !(st & 0x1c0u)) ||
	    ((st & ST_CAM_OFF) && (st & ST_ANGLE_OFF))) {
		fxd_billboard(f, e, st);
		return;
	}
	cam = fxd_camera(f, st);
	if (st & ST_CAM_OFF) {
		fxd_copy(w, e + E_LOCAL, 16);
		fxd_copy(w + 0x30, e + E_POS, 3);
		fxd_product(w, w, cam);
		return;
	}
	if (st & ST_WORLD) {
		fxd_copy(w, e + E_LOCAL, 16);
	} else {
		uint32_t ref = 0;

		if (!(st & (ST_ROTX_OFF | ST_ROTY_OFF)))
			ref = fxd_ref(e);
		if (ref) {
			const uint32_t m = fxd_spare(f);

			fxd_copy(m, ref, 12);
			wr32(m + 0x30, 0);
			wr32(m + 0x34, 0);
			wr32(m + 0x38, 0);
			wr32(m + 0x3c, 0x3f800000u);
			fxd_product(w, e + E_LOCAL, m);
			fxd_product(w, w, cam);
		} else {
			fxd_product(w, e + E_LOCAL, cam);
		}
	}
	fxd_copy(w + 0x30, e + E_TRANS, 3);
}

/* The fog of the element's document (1018a150, 100462e0 and what follows). */
static void fxd_fog(struct fxd *f, uint32_t doc, int black)
{
	if (!g_w.fog_held || g_w.env_doc != doc) {
		const uint32_t a[5] = { A_(G_FOG_COLOUR), A_(G_FOG_END),
					A_(G_FOG_START), 0, doc };

		fxd_call(f, FN_FOG, rd32(A_(G_ENV)), 0x10046e44, a, 5);
		if (g_w.env_doc != doc)
			g_w.ambient_held = 0;
		g_w.env_doc = doc;
		g_w.fog_held = 1;
	}
	fxd_want(0x24, rd32(A_(G_FOG_START)));
	fxd_want(0x25, rd32(A_(G_FOG_END)));
	fxd_want(0x1c, 1);
	if (rd8(f->gfx + GFX_TABLE_FOG)) {
		fxd_want(0x8c, 0);
		fxd_want(0x23, 3);
		fxd_want(0x30, 0);
	} else if (rd8(f->gfx + GFX_VERTEX_FOG)) {
		fxd_want(0x8c, 3);
		fxd_want(0x23, 0);
		fxd_want(0x30, rd8(f->gfx + GFX_RANGE_FOG) != 0);
	}
	fxd_want(0x22, black ? 0 : rd32(A_(G_FOG_COLOUR)));
}

static uint32_t fxd_ambient(struct fxd *f, uint32_t doc)
{
	const uint32_t at = f->frame + 0x10;
	const uint32_t a[3] = { at, 0, doc };

	if (!g_w.ambient_held || g_w.env_doc != doc) {
		fxd_call(f, FN_AMBIENT, rd32(A_(G_ENV)), 0x10046fb1, a, 3);
		if (g_w.env_doc != doc)
			g_w.fog_held = 0;
		g_w.env_doc = doc;
		g_w.ambient_held = 1;
		g_w.ambient = rd32(at);
	}
	return g_w.ambient;
}

/* Blending by the element's mode. 1 when it adds light: the fog is black. */
static int fxd_blend(uint32_t mode)
{
	uint32_t src = 5, dst;

	switch (mode & 0xffu) {
	case 0x00:
		src = 2;
		dst = 1;
		break;
	case 0x03:
	case 0x44:
	case 0x64:
		dst = 6;
		break;
	case 0x46:
	case 0x47:
		src = 1;
		dst = 6;
		break;
	case 0x48:
	case 0x49:
	case 0x68:
		dst = 2;
		break;
	default:
		return 0;
	}
	fxd_want(0x13, src);
	fxd_want(0x14, dst);
	if ((mode & 0xffu) == 0x64 || (mode & 0xffu) == 0x68) {
		const uint32_t a = mode >> 7 & ~1u;

		wr8(A_(G_COLOUR) + 3, (uint8_t)(a > 0xff ? 0xff : a));
	}
	return (mode & 0xffu) == 0x48;
}

static double fxd_view_cot(struct fxd *f, uint32_t view)
{
	const float angle = rdf32(view + 0x2f4);

	if (!f->angle_ok || f->angle != angle) {
		const double a = atan2(192.0, (double)angle);

		f->angle = angle;
		f->angle_ok = angle == angle;
		f->cot = fxd_cot((float)(a + a));
	}
	return f->cot;
}

static inline float fxd_aspect(uint32_t view)
{
	return (float)(1.0 /
		       ((double)rdf32(view + 0x2f0) * rdf32(view + 0x2e8)));
}

/* A plane of the view, moved for effects. */
static inline float fxd_plane(const struct fxd *f, float at)
{
	return (float)((double)at + f->nearer);
}

/*
 * An element's draw keeps the device's projection and sets one with its
 * planes moved (10046cd2). Every element keeps the same one until the game
 * has the device.
 */
static void fxd_nearer(struct fxd *f)
{
	const uint32_t was = f->map + MAP_PROJ_WAS;
	const struct fxd_xf *x = &g_w.xf[XF_PROJ];

	if (x->waits ? x->at != was : x->held != was) {
		uint32_t w[16];

		d3d8_host_get_transform(3, w);
		fxd_store(was, w, 16);
	}
	if (!f->nearer_ok) {
		const uint32_t v = rd32(A_(G_VIEW));

		fxd_persp(g_w.nearer, fxd_view_cot(f, v), fxd_aspect(v),
			  fxd_plane(f, rdf32(v + 0x2dc)),
			  fxd_plane(f, rdf32(v + 0x2e0)));
		f->nearer_ok = 1;
	}
	fxd_xf_at(XF_PROJ, AT_NEARER);
}

/* The states before OnDraw (100465f0) of an unlit element. */
static void fxd_before(struct fxd *f, uint32_t e, uint32_t st)
{
	static const struct fxd_set fixed[] = {
		{ 0x0f, 1 },	   { 0x18, 0x60 },    { 0x07, 1 },
		{ 0x89, 0 },	   { 0x16, 1 },	      { 0x17, 4 },
		{ 0x19, 8 },	   { TSS(0, 24), 0 }, { TSS(0, 11), 0 },
		{ TSS(0, 16), 2 }, { TSS(0, 17), 2 }, { TSS(1, 24), 0 },
		{ TSS(1, 11), 0 }, { TSS(1, 16), 2 }, { TSS(1, 17), 2 },
		{ TSS(2, 24), 0 }, { TSS(2, 11), 0 }, { TSS(2, 16), 2 },
		{ TSS(2, 17), 2 }, { TSS(3, 24), 0 }, { TSS(3, 11), 0 },
		{ TSS(3, 16), 2 }, { TSS(3, 17), 2 },
	};
	int black;

	fxd_xf_at(XF_SEEN, f->math + MATH_IDENT);
	fxd_want(0x1b, 1);
	black = fxd_blend(rd16(e + E_MODE));
	fxd_world(f, e, st);
	fxd_words(g_w.xf[XF_WORLD].w, e + E_WORLD, 16);
	fxd_xf_words(XF_WORLD);
	ALL(fixed);
	fxd_want(0x0e, (st & ST_KEEP_Z) != 0);
	if (f->by_planes)
		fxd_nearer(f);
	else
		fxd_want(0x2f, rd32(A_(G_ZBIAS)));
	if (st & ST_NO_FOG) {
		fxd_want(0x1c, 0);
		fxd_want(0x30, 0);
	} else {
		const uint32_t doc = deref(rd32(e + E_DOC));
		const uint32_t id = doc ? rd32(doc + 0xc4) : 0;

		fxd_fog(f, id, black);
		fxd_want(0x8b, fxd_ambient(f, id));
		fxd_material();
	}
}

/* The states after OnDraw (10047100). */
static void fxd_after(struct fxd *f)
{
	static const struct fxd_set list[] = {
		{ 137, 1 }, { 28, 0 }, { 48, 0 },  { 22, 1 },
		{ 171, 1 }, { 19, 2 }, { 20, 1 },  { 27, 0 },
		{ 15, 1 },  { 25, 8 }, { 24, 96 }, { 7, 1 },
		{ 14, 1 },  { 23, 4 }, { 29, 0 },  { 141, 1 },
	};

	fxd_xf_at(XF_SEEN, f->sys + SYS_VIEW);
	ALL(list);
	if (f->by_planes)
		fxd_xf_at(XF_PROJ, f->map + MAP_PROJ_WAS);
	else
		fxd_want(0x2f, 0);
}

/*
 * A projection that moves an element by its depth offset, or draws an
 * upright billboard at the interface's angle. 0 leaves the frame's own.
 */
static int fxd_project(struct fxd *f, uint32_t e, uint32_t st)
{
	const uint32_t v = rd32(A_(G_VIEW));
	const float ofs = rdf32(e + E_ZOFS);
	const float near = rdf32(v + 0x2dc), far = rdf32(v + 0x2e0);
	float *m = g_w.xf[XF_PROJ].f;

	if (!(st & ST_NO_ZOFS) && ofs != 0.0f) {
		const float z = fabsf(rdf32(e + E_WORLD + 0x38));

		if (!(z > 32.0f)) {
			const double t = 1.0 - (double)z * 0.03125;
			double s = t * t;

			s = s * t;
			s = s * (double)0.03f;
			s = s * ofs;
			fxd_persp(m, fxd_view_cot(f, v), fxd_aspect(v),
				  fxd_plane(f, (float)(near - s)),
				  fxd_plane(f, (float)(far - s)));
			fxd_xf_words(XF_PROJ);
		}
		return 1;
	}
	if (!(st & ST_BILLBOARD) || (st & 0x1c0u) || !(st & ST_CAM_OFF) ||
	    !(st & ST_ANGLE_OFF))
		return 0;
	fxd_persp(m, fxd_cot((float)(2.0 * atan2(192.0, 350.0))), fxd_aspect(v),
		  fxd_plane(f, near), fxd_plane(f, far));
	fxd_xf_words(XF_PROJ);
	return 1;
}

/* A texture resource's object: the one swapped in, else its own. */
static inline uint32_t fxd_object(uint32_t res)
{
	const uint32_t t = rd32(res + 0x40);

	return t ? t : rd32(res + 0x44);
}

/* DrawPrimitive through the game's wrapper. */
static void fxd_draw(struct fxd *f, uint32_t ret, uint32_t prim, uint32_t start,
		     uint32_t count)
{
	const uint32_t a[3] = { prim, start, count };

	fxd_flush();
	g_st.draws++;
	fxd_call(f, FN_DRAW, f->gfx, ret, a, 3);
	/* Drawing for two targets sets the projection from the copy. */
	if (rd8(f->gfx + GFX_TWICE))
		fxd_forget();
}

static inline int fxd_is(unsigned int i, uint32_t v)
{
	return g_w.at[i] >= g_w.epoch && g_w.val[i] == v;
}

/* Alpha zero, blended, depth not written: the draw changes nothing. */
static int fxd_faded(const struct fxd *f)
{
	return g_on > 1 && !rd8(f->gfx + GFX_TWICE) &&
	       !(rd32(A_(G_COLOUR)) >> 24) && fxd_is(0x0e, 0) &&
	       fxd_is(0x1b, 1) && fxd_is(0x13, 5) &&
	       (fxd_is(0x14, 6) || fxd_is(0x14, 2));
}

/* Triangles of an effect's mesh (10043d50). */
static void fxd_triangles(struct fxd *f, uint32_t mesh, uint32_t start,
			  uint32_t count)
{
	if (!rd32(mesh + 4))
		return;
	fxd_shader(rd32(mesh + 0x18));
	fxd_stream(rd32(mesh + 4), rd32(mesh + 0x20));
	if (fxd_faded(f))
		g_st.faded++;
	else
		fxd_draw(f, 0x10043e12, 4, rd32(mesh + 0xc) + start, count);
}

/* The texture's matrix: moved by the element's u and v. */
static void fxd_move_texture(uint32_t e)
{
	uint32_t *t = g_w.xf[XF_TEX].w;

	memset(t, 0, 64);
	t[0] = t[5] = t[10] = t[15] = 0x3f800000u;
	fxd_words(t + 8, e + E_U, 2);
	fxd_xf_words(XF_TEX);
	fxd_want(TSS(0, 24), 2);
}

static void fxd_still_texture(const struct fxd *f)
{
	fxd_xf_at(XF_TEX, f->math + MATH_IDENT);
	fxd_want(TSS(0, 24), 0);
}

/* ---- sprites ---- */

static void fxd_sprite(struct fxd *f, uint32_t e, uint32_t st)
{
	static const struct fxd_set head[] = {
		{ TSS(0, 1), 5 }, { TSS(0, 2), 1 }, { TSS(0, 3), 2 },
		{ TSS(0, 5), 1 }, { TSS(1, 1), 5 }, { TSS(1, 2), 1 },
		{ TSS(1, 3), 3 }, { TSS(1, 5), 1 }, { TSS(1, 6), 3 },
		{ TSS(2, 1), 1 }, { TSS(2, 4), 1 }, { 0x89, 0 },
		{ 0x1c, 0 },	  { 0x30, 0 },	    { 0x0e, 0 },
	};
	const uint32_t handle = rd32(e + E_MODEL), model = deref(handle);
	const uint32_t mesh = rd32(model + 0x3c);
	const int32_t frames = (int16_t)rd16(model + 0x32);
	uint32_t key, res;

	if (!mesh)
		return;
	if ((int32_t)rd16(e + E_FRAME) >= frames)
		wr16(e + E_FRAME, 0);
	key = rd32(model + 0x44) + 4u * rd16(e + E_FRAME);
	res = rd32(model + 0x38);
	fxd_texture(res ? fxd_object(res) : 0);
	ALL(head);
	if (st & ST_PLAIN) {
		fxd_want(TSS(0, 4), 2);
	} else {
		fxd_want(TSS(0, 4), 5);
		fxd_want(TSS(0, 6), 2);
	}
	fxd_want(TSS(1, 4), rd8(e + E_MODE) == 0x40 ? 3 : 6);
	fxd_want(0x3c, rd32(A_(G_COLOUR)));
	fxd_triangles(f, mesh, (uint32_t)(int32_t)(int16_t)rd16(key + 2),
		      (uint32_t)((int32_t)(int16_t)rd16(key) * 2));
}

/* ---- the shimmer of heat (YmDistProgElem::OnDraw, 10042500) ---- */

/*
 * A small diamond that shows the picture behind it a little off its place. The
 * game first draws that patch of the world's target into another target and
 * comes back: two turns of the target each, and a crowd's spells make 300 a
 * frame. The PS2 reads the frame buffer as it is. Here the walk's shimmers
 * share one copy of the picture, so one does not show another behind it.
 */
static void fxd_shimmer(struct fxd *f, uint32_t e)
{
	static const struct fxd_set states[] = {
		{ TSS(0, 11), 0 }, { TSS(0, 24), 0 }, { TSS(0, 13), 3 },
		{ TSS(0, 14), 3 }, { TSS(0, 16), 2 }, { TSS(0, 17), 2 },
		{ TSS(0, 18), 0 }, { TSS(0, 1), 5 },  { TSS(0, 2), 2 },
		{ TSS(0, 3), 1 },  { TSS(0, 4), 6 },  { TSS(0, 5), 0 },
		{ TSS(0, 6), 3 },  { TSS(1, 1), 1 },  { TSS(1, 4), 1 },
		{ 0x0f, 0 },	   { 0x2f, 0 },	      { 0x1b, 1 },
		{ 0x07, 1 },	   { 0x89, 0 },	      { 0x1d, 0 },
		{ 0x1c, 0 },	   { 0x30, 0 },	      { 0x13, 5 },
		{ 0x14, 6 },
	};
	/* the middle and the way round it */
	static const int8_t at[6][2] = { { 0, 0 }, { -1, 0 }, { 0, -1 },
					 { 1, 0 }, { 0, 1 },  { -1, 0 } };
	const uint32_t scene = rd32(f->gfx + GFX_SCENE);
	const uint32_t ring = rd32(A_(G_RING));
	const uint32_t six = 6;
	union {
		uint32_t u[16];
		float f[16];
	} world, screen, vtx;
	float *const w = world.f, *const p = screen.f, *const v = vtx.f;
	uint32_t to;

	if (!scene || !ring || !rd32(ring + 4))
		return;
	fxd_words(world.u, e + E_WORLD, 16);
	fxd_words(screen.u, f->sys + SYS_SCREEN, 16);
	fxd_call(f, FN_RING_TAKE, ring, 0x10042936, &six, 1);
	fxd_call(f, FN_RING_LOCK, ring, 0x10042941, NULL, 0);
	to = f->g->eax;
	if (!to)
		return;
	for (unsigned int i = 0; i < 6; i++, to += 24) {
		float c[3], q[4], k;

		for (int r = 0; r < 3; r++)
			c[r] = at[i][0] * w[r] + at[i][1] * w[4 + r] +
			       w[12 + r];
		for (int r = 0; r < 4; r++)
			q[r] = c[0] * p[r] + c[1] * p[4 + r] + c[2] * p[8 + r] +
			       p[12 + r];
		k = q[3] != 0.0f ? 1.0f / fabsf(q[3]) : 1.0f;
		v[0] = at[i][0];
		v[1] = at[i][1];
		v[2] = 0.0f;
		v[4] = (q[0] * k + 1.0f) * 0.5f;
		v[5] = (1.0f - q[1] * k) * 0.5f;
		v[3] = 0.0f;
		fxd_store(to, vtx.u, 6);
		wr32(to + 12, i ? 0x808080u : rd32(A_(G_COLOUR)));
	}
	fxd_call(f, FN_RING_DONE, ring, 0x10042a12, NULL, 0);
	w[12] += rdf32(e + E_AMOUNT);
	w[13] += rdf32(e + E_AMOUNT);
	memcpy(g_w.xf[XF_WORLD].w, world.u, sizeof(world.u));
	fxd_xf_words(XF_WORLD);
	if (!f->shimmers++)
		d3d8_host_scene_hold(1);
	fxd_texture(scene);
	ALL(states);
	fxd_want(0x3c, 0x80808080u);
	fxd_shader(rd32(ring + 0x18));
	fxd_stream(rd32(ring + 4), rd32(ring + 0x20));
	fxd_draw(f, 0x10043dee, 6, rd32(ring + 0xc), 4);
}

/* ---- the effects' own meshes ---- */

/* YmD3m: the textures of the parts, 0x10 apart. The first holds the mesh. */
static uint32_t fxd_mesh_parts(uint32_t model)
{
	const unsigned int type = rd8(model + 0x30) & 0xfu;
	const unsigned int textured = rd8(model + 0x34);
	const unsigned int n = textured + rd8(model + 0x35);

	if (type < 5 || type > 7)
		return model + 0x40;
	if (type == 7 && !textured)
		return model + 0x38;
	return model + 0x38 + (n & ~3u) * 2 + (n & 3u ? 6 : 0);
}

/* 10040030 */
static void fxd_mesh(struct fxd *f, uint32_t e, uint32_t st)
{
	static const struct fxd_set bare[] = {
		{ TSS(0, 1), 5 }, { TSS(0, 2), 1 }, { TSS(0, 3), 3 },
		{ TSS(0, 4), 6 }, { TSS(0, 5), 0 }, { TSS(0, 6), 3 },
		{ TSS(1, 1), 1 }, { TSS(1, 4), 1 },
	};
	static const struct fxd_set head[] = {
		{ TSS(0, 1), 5 },  { TSS(0, 2), 1 },  { TSS(0, 3), 2 },
		{ TSS(0, 5), 0 },  { TSS(0, 13), 1 }, { TSS(0, 14), 1 },
		{ TSS(1, 1), 5 },  { TSS(1, 2), 1 },  { TSS(1, 3), 3 },
		{ TSS(1, 4), 6 },  { TSS(1, 5), 1 },  { TSS(1, 6), 3 },
		{ TSS(1, 16), 2 }, { TSS(1, 17), 2 }, { TSS(2, 1), 1 },
		{ TSS(2, 4), 1 },
	};
	static const struct fxd_set by_alpha[] = {
		{ TSS(0, 1), 2 },  { TSS(0, 2), 1 }, { TSS(0, 4), 5 },
		{ TSS(0, 5), 1 },  { TSS(0, 6), 2 }, { TSS(0, 16), 2 },
		{ TSS(0, 17), 2 }, { TSS(1, 1), 3 }, { TSS(1, 3), 3 },
		{ TSS(1, 4), 6 },  { TSS(1, 5), 1 }, { TSS(1, 6), 3 },
		{ TSS(2, 1), 1 },  { TSS(2, 4), 1 }, { 0x13, 9 },
		{ 0x14, 5 },
	};
	static const struct fxd_set rest[] = {
		{ TSS(0, 1), 5 }, { TSS(0, 2), 1 }, { TSS(0, 3), 3 },
		{ TSS(0, 4), 6 }, { TSS(0, 5), 1 }, { TSS(0, 6), 3 },
		{ TSS(1, 1), 1 }, { TSS(1, 4), 1 },
	};
	const uint32_t model = rd32(rd32(e + E_MODEL));
	const uint32_t colour = rd32(A_(G_COLOUR)), mode = rd8(e + E_MODE);
	const int moved = (rd8(e + E_UV_SET) & 3) != 0;
	uint32_t parts, mesh, start = 0;
	unsigned int textured;

	if (!model)
		return;
	parts = fxd_mesh_parts(model);
	mesh = rd32(parts + 4);
	if (!mesh)
		return;
	textured = rd8(model + 0x34);
	fxd_want(0x3c, mode == 0x44 && colour >> 24 >= 0x7f ?
			       colour | 0xff000000u :
			       colour);
	if (!textured) {
		fxd_texture(0);
		ALL(bare);
		if (mode == 0x44)
			fxd_want(TSS(0, 4), 5);
		fxd_triangles(f, mesh, 0, rd16(model + 0x36));
		return;
	}
	ALL(head);
	if (st & ST_PLAIN) {
		fxd_want(TSS(0, 4), 2);
	} else {
		fxd_want(TSS(0, 4), 5);
		fxd_want(TSS(0, 6), 2);
	}
	if (moved)
		fxd_move_texture(e);
	if (mode == 0x49) {
		ALL(by_alpha);
		fxd_want(0x3c, colour | 0xffffffu);
	}
	for (unsigned int i = 0; i < textured; i++, parts += 0x10) {
		const uint32_t res = rd32(parts);
		const uint32_t n = rd16(model + 0x38 + 2 * i);

		fxd_texture(res ? fxd_object(res) : 0);
		fxd_triangles(f, mesh, start, n);
		start += 3 * n;
	}
	if (rd8(model + 0x35)) {
		ALL(rest);
		fxd_triangles(f, mesh, start, rd16(model + 0x36) - start / 3);
	}
	if (moved)
		fxd_still_texture(f);
}

/* ---- map models ---- */

enum { WAY_NONE = -1, WAY_TEXTURE, WAY_PLAIN };

static void fxd_model_way(int way, int own_light)
{
	static const struct fxd_set lit[] = {
		{ TSS(0, 1), 4 }, { TSS(0, 2), 2 }, { TSS(0, 3), 3 },
		{ TSS(1, 1), 6 }, { TSS(1, 2), 1 }, { TSS(1, 3), 0 },
		{ TSS(0, 4), 5 }, { TSS(0, 5), 2 }, { TSS(0, 6), 3 },
		{ TSS(1, 4), 6 }, { TSS(1, 5), 1 }, { TSS(1, 6), 0 },
		{ TSS(2, 1), 1 }, { TSS(2, 4), 1 },
	};
	static const struct fxd_set own[] = {
		{ TSS(0, 1), 4 }, { TSS(0, 2), 2 }, { TSS(0, 3), 1 },
		{ TSS(1, 1), 6 }, { TSS(1, 2), 1 }, { TSS(1, 3), 3 },
		{ TSS(0, 4), 6 }, { TSS(0, 5), 0 }, { TSS(0, 6), 3 },
		{ TSS(1, 4), 1 }, { TSS(2, 1), 1 }, { TSS(2, 4), 1 },
	};
	static const struct fxd_set plain[] = {
		{ TSS(0, 1), 5 }, { TSS(0, 2), 1 }, { TSS(0, 3), 3 },
		{ TSS(0, 4), 6 }, { TSS(0, 5), 1 }, { TSS(0, 6), 3 },
		{ TSS(1, 1), 1 }, { TSS(1, 4), 1 },
	};

	if (way == WAY_PLAIN)
		ALL(plain);
	else if (own_light)
		ALL(own);
	else
		ALL(lit);
}

/* The parts of a map model (10181e90's loops). */
static void fxd_model_parts(struct fxd *f, uint32_t model, int own_light)
{
	static const struct fxd_set done[] = {
		{ TSS(0, 1), 5 },
		{ TSS(0, 2), 2 },
		{ TSS(0, 3), 1 },
		{ TSS(1, 1), 1 },
	};
	static const struct fxd_set last[] = {
		{ TSS(0, 4), 6 },
		{ TSS(0, 5), 0 },
		{ TSS(0, 6), 2 },
		{ TSS(1, 4), 1 },
	};
	const int32_t groups = (int32_t)rd32(model + 0x44);
	const int skip = fxd_faded(f);
	uint32_t group = rd32(model + 0x60);
	int way = WAY_NONE;

	for (int32_t i = 0; i < groups; i++, group += 0x24) {
		const int32_t n = (int32_t)rd32(group);
		uint32_t part = rd32(group + 4);

		for (int32_t k = 0; k < n; k++, part += 0xc0) {
			const uint32_t vb = rd32(part + 0x28);
			const uint32_t res = rd32(part + 4);
			const uint32_t prims = rd32(part + 0x18);
			const int want = res ? WAY_TEXTURE : WAY_PLAIN;

			if (!vb)
				continue;
			if (way != want)
				fxd_model_way(want, own_light);
			way = want;
			fxd_texture(res ? fxd_object(res) : 0);
			wr32(f->map + MAP_PRIMS,
			     rd32(f->map + MAP_PRIMS) + prims);
			fxd_stream(vb, rd32(model + 0x24));
			if (skip)
				g_st.faded++;
			else
				fxd_draw(f, 0x10182376, rd32(model + 0x2c), 0,
					 prims);
		}
	}
	if (way != WAY_TEXTURE || groups <= 0)
		ALL(done);
	ALL(last);
	if (!f->by_planes)
		fxd_want(0x2f, rd32(A_(G_ZBIAS_AFTER)));
}

static int fxd_model_hidden(const struct fxd *f, uint32_t e, uint32_t model)
{
	float world[16], proj[16], m[16];

	fxd_load(world, e + E_WORLD, 16);
	fxd_load(proj, f->map + MAP_VIEW_PROJ, 16);
	fxd_mul(m, world, proj);
	return fxd_hidden(m, model + 0x70);
}

static void fxd_model(struct fxd *f, uint32_t e, uint32_t st)
{
	const uint32_t model = rd32(e + E_MODEL);
	const int moved = (rd8(e + E_UV_SET) & 3) != 0;
	float *w = g_w.xf[XF_WORLD].f;

	fxd_want(TSS(0, 11), 0);
	if (moved)
		fxd_move_texture(e);
	else
		fxd_still_texture(f);
	fxd_want(0x3c, rd32(A_(G_COLOUR)));
	if (fxd_model_hidden(f, e, model)) {
		g_st.culled++;
	} else {
		for (unsigned int i = 0; i < 4; i++)
			w[12 + i] = (float)((double)w[12 + i] +
					    rdf32(model + 0xe0 + 4u * i));
		fxd_xf_words(XF_WORLD);
		fxd_shader(rd32(model + 0x20));
		fxd_want(TSS(0, 13), 1);
		fxd_want(TSS(0, 14), 1);
		if (rd32(model + 0x60))
			fxd_model_parts(f, model,
					rd8(e + E_MODE) == 0x64 ||
						(st & ST_PLAIN));
	}
	if (moved)
		fxd_still_texture(f);
}

/* ---- an element ---- */

/* The game's own code with the device up to date. */
static void fxd_game(struct fxd *f, uint32_t self, uint32_t target,
		     uint32_t ret, enum FxDrawWhy why)
{
	Guest *g = f->g;

	fxd_flush();
	g->esp = f->frame;
	push(g, self);
	push(g, A_(ret));
	g->ecx = self;
	rt_call_indirect(g, target);
	fxd_forget();
	f->nearer_ok = 0;
	g_st.game++;
	g_st.why[why]++;
	if (why == FXD_NODE)
		g_st.other = (target == A_(AT_TASK_DRAW) ?
				      rd32(rd32(self) + 0x2c) :
				      target) -
			     RD;
}

/* 100409b0's tests. */
static int fxd_model_shown(struct fxd *f, uint32_t e)
{
	const uint32_t doc = deref(rd32(e + E_DOC));

	if (!rd32(e + E_MODEL))
		return 0;
	if (!(rd8(doc + 0xde) & 0x80))
		return 1;
	fxd_call(f, FN_DENSITY, 0, 0x100409dc, NULL, 0);
	return fpop(f->g) != 0.0;
}

static void fxd_on_draw(struct fxd *f, uint32_t e, uint32_t st, uint32_t slot)
{
	Guest *g = f->g;

	if (slot == A_(AT_ONDRAW_SPRITE)) {
		if (rd32(e + E_MODEL))
			fxd_sprite(f, e, st);
	} else if (slot == A_(AT_ONDRAW_MODEL)) {
		if (!fxd_model_shown(f, e))
			return;
		if (rd8(e + E_MAP_MODEL))
			fxd_model(f, e, st);
		else
			fxd_mesh(f, e, st);
	} else if (slot == A_(AT_ONDRAW_SHIMMER)) {
		fxd_shimmer(f, e);
	} else if (slot == A_(AT_ONDRAW_LAMP)) {
		/* Fills the map's list of lamps, not the device. */
		g->esp = f->frame;
		push(g, A_(0x10046137));
		g->ecx = e;
		rt_call_indirect(g, slot);
	}
}

/* The state blocks natively set exist once the game has drawn one. */
static int fxd_made(uint32_t flag, uint32_t bit, uint32_t block)
{
	return (rd8(A_(flag)) & bit) && rd32(A_(block)) != 0xffffffffu;
}

static int fxd_sprite_made(uint32_t e, uint32_t st)
{
	const int plain = (st & ST_PLAIN) != 0;

	if (!fxd_made(0x10479814, plain ? 1 : 2,
		      plain ? 0x10479808 : 0x10479818))
		return 0;
	return rd8(e + E_MODE) != 0x40 || fxd_made(0x10479814, 4, 0x10479828);
}

static int fxd_mesh_made(uint32_t e, uint32_t st)
{
	const uint32_t model = deref(rd32(e + E_MODEL));
	const uint32_t mode = rd8(e + E_MODE), at = 0x10479879;

	if (!model)
		return 1;
	if (!rd8(model + 0x34))
		return fxd_made(at, 1, 0x104798f8) &&
		       (mode != 0x44 || fxd_made(at, 2, 0x10479850));
	if (!(st & ST_PLAIN ? fxd_made(at, 4, 0x104798ac) :
			      fxd_made(at, 8, 0x104798b8)))
		return 0;
	return (mode != 0x49 || fxd_made(at, 0x10, 0x104798a0)) &&
	       (!rd8(model + 0x35) || fxd_made(at, 0x20, 0x10479844));
}

static enum FxDrawWhy fxd_other(uint32_t slot)
{
	g_st.other = slot - RD;
	return FXD_KIND;
}

/* FXD_OURS when the element's draw is all here. */
static enum FxDrawWhy fxd_why(uint32_t e, uint32_t st, uint32_t vt)
{
	const uint32_t slot = rd32(vt + 0x48);
	const uint32_t mode = rd8(e + E_MODE);
	const uint32_t att = rd32(e + E_ATTACH);
	int made = 1;

	/* Without a generator the game turns the last matrix once more. */
	if (rd32(e + E_REF) && !deref(att ? att : rd32(e + E_DOC)))
		return FXD_ORPHAN;
	if (st & ST_LIT)
		return FXD_LIT;
	if (mode == 0x41 || mode == 0x42 || mode == 0x43 || mode == 0x62)
		return FXD_BLEND;
	if (rd32(vt + 0x4c) != A_(AT_PRE_DRAW_NONE))
		return fxd_other(slot);
	if (slot == A_(AT_ONDRAW_SPRITE))
		made = fxd_sprite_made(e, st);
	else if (slot == A_(AT_ONDRAW_MODEL))
		made = rd8(e + E_MAP_MODEL) ?
			       fxd_made(0x104798f4, 1, 0x1047986c) :
			       fxd_mesh_made(e, st);
	else if (slot == A_(AT_ONDRAW_SHIMMER) && g_shimmer)
		made = rd32(A_(G_RING)) != 0;
	else if (slot != A_(AT_ONDRAW_LAMP) && slot != A_(AT_ONDRAW_NONE))
		return fxd_other(slot);
	return made ? FXD_OURS : FXD_BLOCKS;
}

/* 10045e80 */
static void fxd_elem(struct fxd *f, uint32_t e)
{
	const uint32_t vt = rd32(e), st = rd32(e + E_STATUS);
	const uint32_t slot = rd32(vt + 0x48);
	const float k =
		(float)((double)rdf32(e + E_ALPHA) * rdf32(e + E_CLIP_ALPHA));

	const enum FxDrawWhy why = rd8(e + E_HIDDEN) ? FXD_OURS :
						       fxd_why(e, st, vt);

	d3d8_host_effect(slot != A_(AT_ONDRAW_MODEL) || !rd8(e + E_MAP_MODEL));

	if (why) {
		fxd_game(f, e, A_(AT_TASK_DRAW), 0x1005534d, why);
		return;
	}
	g_st.elems++;
	wr32(A_(G_COLOUR), fxd_fade(rd32(e + E_RGB), k));
	if (rd8(e + E_HIDDEN))
		return;
	fxd_want(0xab, 1);
	fxd_before(f, e, st);
	if (fxd_project(f, e, st)) {
		fxd_on_draw(f, e, st, slot);
		fxd_xf_at(XF_PROJ, f->gfx + GFX_PROJ);
	} else {
		fxd_on_draw(f, e, st, slot);
	}
	fxd_after(f);
}

/* FXD_OURS, or why the game walks the list itself. */
static enum FxDrawWhy fxd_begin(struct fxd *f, Guest *g)
{
	f->g = g;
	f->frame = g->esp - 0x200u;
	f->sys = rd32(A_(G_SYS));
	f->gfx = rd32(A_(G_GFX));
	f->math = rd32(A_(G_MATH));
	f->map = rd32(A_(G_MAP));
	f->angle_ok = f->nearer_ok = 0;
	f->shimmers = 0;
	if (rt_hook_fx_draw || rt_hook_cull_test2)
		return FXD_LIST_HOOK;
	if (!f->sys || !f->gfx || !f->math || !f->map ||
	    rd32(f->math) != A_(AT_MATH_VT) ||
	    rd32(f->sys + SYS_GFX) != f->gfx ||
	    rd32(f->sys + SYS_DEVICE) != rd32(f->gfx + GFX_DEVICE))
		return FXD_LIST_SETUP;
	if (rd32(A_(G_D3DX_MUL)) != A_(AT_D3DX_MUL))
		return FXD_LIST_MATRIX;
	if (!(rd8(A_(G_IDENT_MADE)) & 1) ||
	    !fxd_made(0x10479a34, 1, 0x10479a08) ||
	    !fxd_made(0x10479a14, 1, 0x10479a6c))
		return FXD_LIST_BLOCKS;
	f->by_planes = rd8(f->map + MAP_BY_PLANES) != 0;
	f->nearer = f->by_planes ? rdf32(f->map + MAP_NEARER) : 0.0f;
	return FXD_OURS;
}

/* The list (10055330): a node is next, callback and argument at +4. */
static void fxd_walk(struct fxd *f)
{
	Guest *g = f->g;
	const uint32_t list = g->ecx, nodes = rd32(list + 4), esp0 = g->esp;
	const uint32_t bx = g->ebx, bp = g->ebp, si = g->esi, di = g->edi;
	uint32_t node = nodes ? nodes + (rd32(list + 8) << 5) : 0, n = 0;

	g_st.lists++;
	fxd_forget();
	while (node) {
		const uint32_t next = rd32(node + 4), fn = rd32(node + 8);
		const uint32_t e = rd32(node + 0xc);

		if (fn == A_(AT_TASK_DRAW) &&
		    rd32(rd32(e) + 0x2c) == A_(AT_ELEM_DRAW)) {
			fxd_elem(f, e);
			d3d8_host_effect(0);
		} else if (fn != A_(AT_DEPTH))
			fxd_game(f, e, fn, 0x1005534d, FXD_NODE);
		wr32(node + 0x14, 0);
		node = next;
		if (!(++n & 15) && rt_load32_relaxed(&rt_lock_contended))
			rt_safepoint();
	}
	if (f->shimmers) {
		/* the picture is no texture of the draws that follow */
		fxd_texture(0);
		d3d8_host_scene_hold(0);
		g_st.shimmers += f->shimmers;
	}
	fxd_flush();
	g->esp = esp0 + 4u;
	g->ebx = bx;
	g->ebp = bp;
	g->esi = si;
	g->edi = di;
}

#if defined(XI_WII_GAME_TEST)
/*
 * The dry check, in the game test's client only (FFXI_FXDRAW_DRY=1). The game
 * walks a list, all it wrote is put back, and the native walk runs. The
 * device's state at every draw and after the walk, and guest memory, must
 * match. 2 walks the game's way twice: what differs then is the check's fault.
 */
enum { DRY_DRAWS = 4000, DRY_NODES = 4000, DRY_AREAS = 8 + 2 * DRY_NODES };

/* In a saved state (d3d8.c's struct D3d8Saved). */
enum { DRY_TSS_AT = 1024, DRY_TEX_AT = 2048, DRY_LIGHTS_AT = 3772 };

/* Kinds of draw, beside the primitive. */
enum { DRY_INDEXED = 0x100, DRY_UP = 0x200 };

struct dry_walk {
	uint32_t n, draw[DRY_DRAWS][3];
	uint32_t ours[DRY_DRAWS]; /* g_st.draws at each */
	uint32_t elem[DRY_DRAWS]; /* its element, 0 for a native draw */
	uint8_t *dev, *mem;
};

static struct {
	int on;
	struct dry_walk was, game, native, *now;
	struct {
		uint32_t at, n;
	} area[DRY_AREAS];
	uint32_t areas, bytes, room;
	uint32_t lists, draws, bad, left;
	uint32_t actor, with_actor; /* in this list, and lists that differ so */
	uint32_t drawn; /* g_st.draws before the native walk */
	uint32_t esp;
	Guest *g;
	size_t lights; /* where a saved state has them */
} g_dry;

static void dry_area(uint32_t at, uint32_t n)
{
	g_dry.area[g_dry.areas].at = at;
	g_dry.area[g_dry.areas++].n = n;
	g_dry.bytes += n;
}

/* What a walk may write. The spare matrices are the first area. */
static int dry_areas(const struct fxd *f, uint32_t list)
{
	const uint32_t nodes = rd32(list + 4);
	uint32_t node = nodes ? nodes + (rd32(list + 8) << 5) : 0;

	g_dry.areas = g_dry.bytes = 0;
	dry_area(f->math, 0xa94);
	dry_area(f->sys, 0xec0);
	dry_area(f->gfx, 0xa00);
	dry_area(f->map, 0x39600);
	/* Up to a texture the game frees and makes again as it needs. */
	dry_area(A_(0x10479000), 0x1fa0);
	dry_area(A_(0x105fd000), 0x8000);
	for (; node; node = rd32(node + 4)) {
		const uint32_t e = rd32(node + 0xc);
		uint32_t n = 0x1b4;

		if (g_dry.areas + 2 > DRY_AREAS)
			return 0;
		dry_area(node, 0x18);
		if (!gwin_is_committed(e))
			continue;
		if (rd32(rd32(e) + 0x2c) != A_(AT_ELEM_DRAW))
			n = 0x1000; /* an actor, say */
		if (gwin_is_committed(e + n))
			dry_area(e, n);
	}
	return 1;
}

static void dry_memory(uint8_t *mem, int back)
{
	for (uint32_t i = 0; i < g_dry.areas; mem += g_dry.area[i++].n) {
		uint8_t *guest = GUEST_PTR(g_dry.area[i].at);

		memcpy(back ? guest : mem, back ? mem : guest, g_dry.area[i].n);
	}
}

/* Finds the lights in a saved state: one is set to words found nowhere else. */
static size_t dry_lights(void)
{
	const size_t n = d3d8_state_bytes();
	uint8_t *was = malloc(n), *with = malloc(n);
	uint32_t mark[26];
	size_t at = 0;

	if (was && with) {
		for (uint32_t i = 0; i < 26; i++)
			mark[i] = 0x3f8a5c01u + i * 0x1357u;
		d3d8_state_save(was);
		d3d8_host_light(0, mark);
		d3d8_state_save(with);
		d3d8_state_load(was);
		while (at + sizeof(mark) <= n &&
		       memcmp(with + at, mark, sizeof(mark)))
			at += 4;
	}
	free(was);
	free(with);
	return at;
}

/*
 * The device without what no draw can show: a directional light's position,
 * which the game leaves as its stack held it, and textures past the last
 * stage in use.
 */
static void dry_save(uint8_t *to)
{
	int off = 0;

	d3d8_state_save(to);
	if (g_dry.lights != DRY_LIGHTS_AT)
		return;
	for (uint32_t i = 0; i < 8; i++) {
		uint8_t *light = to + DRY_LIGHTS_AT + (size_t)i * 108;
		uint32_t type, op;

		memcpy(&type, light, 4);
		if (type == 3)
			memset(light + 13 * 4, 0, 12);
		memcpy(&op, to + DRY_TSS_AT + (size_t)i * 128 + 4, 4);
		off |= op == 1;
		if (off)
			memset(to + DRY_TEX_AT + (size_t)i * 4, 0, 4);
	}
}

/* The walk's argument to what draws now, by its return address. */
static uint32_t dry_elem(void)
{
	for (uint32_t at = g_dry.g->esp; at <= g_dry.esp; at += 4)
		if (rd32(at) == A_(0x1005534d))
			return rd32(at + 4);
	return 0;
}

static void dry_note(uint32_t what, uint32_t start, uint32_t count)
{
	struct dry_walk *w = g_dry.now;
	const uint32_t e = dry_elem();

	/* An actor in the list draws less the second time in a frame. */
	if (e && rd32(rd32(e) + 0x48) == A_(0x100d60b0)) {
		g_dry.actor = 1;
		return;
	}
	if (w->n < DRY_DRAWS) {
		w->draw[w->n][0] = what;
		w->draw[w->n][1] = start;
		w->draw[w->n][2] = count;
		w->ours[w->n] = g_st.draws;
		w->elem[w->n] = e;
		dry_save(w->dev + (size_t)w->n * d3d8_state_bytes());
	}
	w->n++;
}

static void dry_draw(uint32_t prim, uint32_t start, uint32_t count, int site)
{
	(void)site;
	dry_note(prim, start, count);
}

static void dry_indexed(uint32_t prim, uint32_t start, uint32_t count)
{
	dry_note(prim | DRY_INDEXED, start, count);
}

/* The vertices may be on the stack: their sum stands for them. */
static void dry_up(uint32_t prim, uint32_t count, uint32_t data,
		   uint32_t stride)
{
	const uint32_t n = prim == 4 ? count * 3 : count + 2;
	uint32_t sum = 2166136261u;

	for (uint32_t i = 0; i < n * stride; i++)
		sum = (sum ^ rd8(data + i)) * 16777619u;
	dry_note(prim | DRY_UP, sum, count);
}

static void dry_begin(struct dry_walk *w)
{
	g_dry.now = w;
	w->n = 0;
	d3d8_set_dp_trace(dry_draw, 0, 0);
	d3d8_set_draw_trace(dry_indexed);
	d3d8_set_up_trace(dry_up);
}

static void dry_end(struct dry_walk *w)
{
	d3d8_set_dp_trace(NULL, 0, 0);
	d3d8_set_draw_trace(NULL);
	d3d8_set_up_trace(NULL);
	dry_save(w->dev + (size_t)DRY_DRAWS * d3d8_state_bytes());
	dry_memory(w->mem, 0);
}

static int dry_room(void)
{
	struct dry_walk *w[3] = { &g_dry.was, &g_dry.game, &g_dry.native };
	const size_t dev = (size_t)(DRY_DRAWS + 1) * d3d8_state_bytes();

	if (g_dry.room >= g_dry.bytes)
		return 1;
	g_dry.room = 0;
	for (int i = 0; i < 3; i++) {
		if (!w[i]->dev)
			w[i]->dev = malloc(dev);
		free(w[i]->mem);
		w[i]->mem = malloc(g_dry.bytes);
		if (!w[i]->dev || !w[i]->mem)
			return 0;
	}
	g_dry.room = g_dry.bytes;
	return 1;
}

static uint32_t rd32_at(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/*
 * A draw's arguments differ. The game's own draws from a buffer it fills each
 * time start further on at the second walk.
 */
static int dry_args(uint32_t i)
{
	const uint32_t *a = g_dry.game.draw[i], *b = g_dry.native.draw[i];
	const uint32_t *ours = g_dry.native.ours;

	if (a[0] != b[0] || a[2] != b[2])
		return 1;
	return a[1] != b[1] &&
	       ((a[0] & DRY_UP) || ours[i] != (i ? ours[i - 1] : g_dry.drawn));
}

/*
 * A texture differs at a draw of the game's own. Some of its elements take
 * turns with a few textures they draw to. 1 when it is taken out of both.
 */
static int dry_ring(size_t state, const char *what)
{
	const size_t at = state + DRY_TEX_AT + (size_t)(what[4] - '0') * 4;

	if (strncmp(what, "tex[", 4))
		return 0;
	memset(g_dry.game.dev + at, 0, 4);
	memset(g_dry.native.dev + at, 0, 4);
	return 1;
}

/* The first difference between the walks. 0: none. */
static int dry_differ(char *what, size_t n)
{
	const struct dry_walk *a = &g_dry.game, *b = &g_dry.native;
	const size_t one = d3d8_state_bytes();
	size_t off = g_dry.area[0].n;
	char state[80];

	for (uint32_t i = 0; i <= DRY_DRAWS; i++) {
		if (i < DRY_DRAWS && i >= a->n && i >= b->n)
			continue;
		if (i < DRY_DRAWS && (i >= a->n || i >= b->n)) {
			snprintf(what, n, "%u draws, native %u, %x here", a->n,
				 b->n, (i < a->n ? a : b)->draw[i][0]);
			return 1;
		}
		if (i < DRY_DRAWS && dry_args(i)) {
			const uint32_t e = a->elem[i];

			snprintf(
				what, n,
				"draw %u by %08x, status %08x, mode %02x: %x %x %u, native %x %x %u",
				i, e ? rd32(rd32(e) + 0x48) : 0,
				e ? rd32(e + E_STATUS) : 0,
				e ? rd8(e + E_MODE) : 0, a->draw[i][0],
				a->draw[i][1], a->draw[i][2], b->draw[i][0],
				b->draw[i][1], b->draw[i][2]);
			return 1;
		}
		while (d3d8_state_diff(a->dev + i * one, b->dev + i * one,
				       state, sizeof(state))) {
			if (i < DRY_DRAWS && b->elem[i] &&
			    dry_ring(i * one, state))
				continue;
			snprintf(what, n, "draw %u of %u: %s", i, a->n, state);
			return 1;
		}
	}
	for (uint32_t i = 1; i < g_dry.areas; off += g_dry.area[i++].n)
		for (uint32_t k = 0; k < g_dry.area[i].n; k += 4)
			if (memcmp(a->mem + off + k, b->mem + off + k, 4)) {
				snprintf(what, n,
					 "memory at %08x+%x: %08x, native %08x",
					 g_dry.area[i].at, k,
					 rd32_at(a->mem + off + k),
					 rd32_at(b->mem + off + k));
				return 1;
			}
	return 0;
}

static void dry_list(struct fxd *f)
{
	Guest *g = f->g;
	const Guest was = *g;
	char what[200];

	if (!g_dry.lights)
		g_dry.lights = dry_lights();
	if (!dry_areas(f, g->ecx) || !dry_room()) {
		g_dry.left++;
		fxd_walk(f);
		return;
	}
	d3d8_state_save(g_dry.was.dev);
	dry_memory(g_dry.was.mem, 0);
	g_dry.g = g;
	g_dry.esp = g->esp;
	g_dry.actor = 0;
	dry_begin(&g_dry.game);
	rt_orig_fx_list(g);
	dry_end(&g_dry.game);

	d3d8_state_load(g_dry.was.dev);
	dry_memory(g_dry.was.mem, 1);
	*g = was;
	g_dry.drawn = g_st.draws;
	dry_begin(&g_dry.native);
	if (g_dry.on == 2)
		rt_orig_fx_list(g);
	else
		fxd_walk(f);
	dry_end(&g_dry.native);

	g_dry.lists++;
	g_dry.draws += g_dry.game.n;
	if (!dry_differ(what, sizeof(what)))
		return;
	if (g_dry.actor)
		g_dry.with_actor++;
	else if (g_dry.bad++ < 12)
		rt_log("[fxdraw] dry: list %u: %s\n", g_dry.lists, what);
}
#endif

static void list_wrap(Guest *g)
{
	struct fxd f;
	const enum FxDrawWhy why = fxd_begin(&f, g);

	if (why) {
		g_st.why[why]++;
		RT_NEXT(fx_list, list_wrap, g);
		return;
	}
#if defined(XI_WII_GAME_TEST)
	if (g_dry.on) {
		dry_list(&f);
		return;
	}
#endif
	fxd_walk(&f);
}

#include "anmfast.inc"

/* 0 when the translation lacks one of the game's functions. */
static int fxd_resolve(void)
{
	for (unsigned int i = 0; i < FN_COUNT; i++) {
		g_fn[i] = rt_lookup_any(g_fn_at[i] + RD);
		if (!g_fn[i] && i < FN_RING_TAKE)
			return 0;
		if (!g_fn[i])
			g_shimmer = 0;
	}
	return 1;
}
#endif

int fxdraw_set(int on)
{
#if defined(HAVE_FXDRAW)
	if (on && !fxd_resolve())
		return -1;
	g_on = on < 0 ? 0 : on > 2 ? 2 : on;
	RT_WRAP_IF(fx_list, g_on, RT_ORDER_NORMAL, list_wrap);
	anm_set(g_on);
	return g_on;
#else
	(void)on;
	return -1;
#endif
}

void fxdraw_setup(void)
{
	const char *v = getenv("FFXI_FXDRAW");

	if (v && v[0] >= '1' && v[0] <= '2')
		fxdraw_set(v[0] - '0');
#if defined(HAVE_FXDRAW)
	v = getenv("FFXI_FXDRAW_SHIMMER");
	g_shimmer = !v || !*v || atoi(v) > 0;
#endif
#if defined(HAVE_FXDRAW) && defined(XI_WII_GAME_TEST)
	v = getenv("FFXI_FXDRAW_DRY");
	g_dry.on = v && v[0] >= '1' && v[0] <= '2' ? v[0] - '0' : 0;
#endif
}

int fxdraw_get(void)
{
#if defined(HAVE_FXDRAW)
	return g_on;
#else
	return 0;
#endif
}

void fxdraw_stats(struct FxDrawStats *out)
{
#if defined(HAVE_FXDRAW)
	*out = g_st;
#else
	memset(out, 0, sizeof(*out));
#endif
}

#if defined(HAVE_FXDRAW)
/* What went to the game since old, by reason. */
static void fxd_reasons(const struct FxDrawStats *old, char *to, size_t n)
{
	static const char *const name[FXD_WHYS] = {
		[FXD_NODE] = "other node",
		[FXD_LIT] = "lit",
		[FXD_BLEND] = "frame's alpha",
		[FXD_KIND] = "other class",
		[FXD_ORPHAN] = "no generator",
		[FXD_BLOCKS] = "no state block",
		[FXD_LIST_HOOK] = "lists hooked",
		[FXD_LIST_SETUP] = "lists without setup",
		[FXD_LIST_MATRIX] = "lists before the matrix product",
		[FXD_LIST_BLOCKS] = "lists before the state blocks",
	};
	size_t at = 0;

	to[0] = 0;
	for (unsigned int i = FXD_OURS + 1; i < FXD_WHYS; i++) {
		const uint32_t k = g_st.why[i] - old->why[i];

		if (k && at < n)
			at += (size_t)snprintf(to + at, n - at, "%s %u %s",
					       at ? "," : "", k, name[i]);
	}
	if (!at)
		snprintf(to, n, " none");
	else if (g_st.other && at < n)
		snprintf(to + at, n - at, ", last %08x", g_st.other);
	g_st.other = 0;
}
#endif

void fxdraw_frame(void)
{
#if defined(HAVE_FXDRAW)
	static uint64_t since;
	static struct FxDrawStats old;
	const uint64_t now = g_on ? rt_monotonic_ns() : 0;
	const uint32_t lists = g_st.lists - old.lists;
	const double n = lists ? lists : 1;
	char why[300];

	if (!g_on || now - since < 5000000000ull)
		return;
	since = now;
	fxd_reasons(&old, why, sizeof(why));
	rt_log("[fxdraw] a list: %.1f elements, %.1f the game's, %.1f draws, %.1f off screen, %.1f faded, %.1f shimmers, %.0f of %.0f states set; %u lists, left to the game:%s\n",
	       (g_st.elems - old.elems) / n, (g_st.game - old.game) / n,
	       (g_st.draws - old.draws) / n, (g_st.culled - old.culled) / n,
	       (g_st.faded - old.faded) / n, (g_st.shimmers - old.shimmers) / n,
	       (g_st.set - old.set) / n, (g_st.asked - old.asked) / n, lists,
	       why);
	old = g_st;
#if defined(XI_WII_GAME_TEST)
	if (g_dry.on)
		rt_log("[fxdraw] dry: %u lists, %u draws, %u lists differ, %u more with an actor, %u too long\n",
		       g_dry.lists, g_dry.draws, g_dry.bad, g_dry.with_actor,
		       g_dry.left);
#endif
#endif
}
