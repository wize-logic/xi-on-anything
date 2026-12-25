/*
 * host/fxdraw.c against the game's own walk of the effects' list, as the
 * translation has it. Both start from the same guest memory and device. The
 * device here records its whole state at every draw and every call of a
 * stand-in. Those, the state at the end, guest memory and the registers must
 * match. FFXI_FXDRAW=2 may leave out draws, but only invisible ones.
 * Usage: wii_fxdraw_test <FFXiMain.unpacked.dll> [cases]
 *        wii_fxdraw_test <FFXiMain.unpacked.dll> bench game|native <walks>
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "d3d8.h"
#include "fxdraw.h"
#include "fxdraw_core.h"
#include "guest.h"
#include "gwin.h"
#include "runtime.h"

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum {
	HEAP = 0x11000000,
	SYS = HEAP,
	MATHO = HEAP + 0x1000,
	VIEW = HEAP + 0x2000,
	GFX = HEAP + 0x3000,
	DEV = HEAP + 0x4000,
	ENV = HEAP + 0x5000, /* four of 0x400 */
	LIST = HEAP + 0x6000,
	BLOCKS = HEAP + 0x6040, /* the list of state blocks */
	NODES = HEAP + 0x6100,
	GENS = HEAP + 0x7000, /* eight of 0x200, handles at +0x1f0 */
	TEXS = HEAP + 0x8000, /* sixteen of 0x80 */
	SPRITES = HEAP + 0x9000, /* eight of 0x200 */
	MODELS = HEAP + 0xa000, /* eight of 0x800 */
	ELEMS = HEAP + 0xf000, /* forty of 0x200 */
	DEPTHS = HEAP + 0x14000, /* a long list's nodes, 0x20 each */
	MAPR = HEAP + 0x20000, /* the map's renderer */
	HEAP_N = 0x60000,
	STACK = HEAP + 0x70000,
	STACK_N = 0x4000,
	ESP0 = STACK + 0x3000,
	DATA = 0x1034d000,
	DATA_N = 0x678000,
	FAKE = 0x7f000000, /* the device's methods, by vtable offset */
	FAKE_NODE = FAKE + 0x1000,
	EMPTY_NODE = 0x100552b0, /* the list's own nodes, one a depth */
};

static uint64_t g_rng = 0x9e3779b97f4a7c15ull, g_stub_rng, g_density_rng;
static uint32_t step_of(uint64_t *s)
{
	*s ^= *s << 13;
	*s ^= *s >> 7;
	*s ^= *s << 17;
	return (uint32_t)(*s >> 32);
}
static uint32_t rn(uint32_t n)
{
	return step_of(&g_rng) % n;
}

void rt_safepoint(void)
{
}
void rt_log(const char *fmt, ...)
{
	(void)fmt;
}
static const char *g_who = "setup";
void rt_fatal(Guest *g, uint32_t a, const char *t)
{
	(void)g;
	printf("fatal %08x %s, %s\n", a, t, g_who);
	fflush(stdout);
	_exit(2);
}
uint64_t rt_monotonic_ns(void)
{
	return 0;
}

/* ---- the device ---- */

struct Dev {
	uint32_t rs[256], tss[8][32], xf[4][16], mat[17];
	uint32_t light[8][26], on[8], tex[8], vb, stride, vs;
};
enum { SEEN = 256 }; /* records kept of a run */
struct Rec {
	uint32_t what, args[6];
	struct Dev dev;
};
struct Run {
	struct Dev dev;
	struct Rec rec[SEEN];
	unsigned int n;
};
static struct Run g_run[2], *g_r = &g_run[0];
static int g_bench;

static struct {
	uint8_t rs[256], tss[8][32];
	struct Dev dev;
} g_block[16];
static uint32_t g_blocks, g_recording;

static void record(uint32_t what, const uint32_t *args, unsigned int n)
{
	struct Rec *r = &g_r->rec[g_r->n];

	if (g_bench || g_r->n >= SEEN)
		return;
	g_r->n++;
	memset(r->args, 0, sizeof(r->args));
	r->what = what;
	memcpy(r->args, args, n * 4);
	r->dev = g_r->dev;
}

static int xf_slot(uint32_t type)
{
	return type == 2 ? 0 : type == 3 ? 1 : type == 0x100 ? 2 : 3;
}

void d3d8_host_rs(uint32_t i, uint32_t v)
{
	g_r->dev.rs[i] = v;
}
void d3d8_host_tss(uint32_t stage, uint32_t type, uint32_t v)
{
	g_r->dev.tss[stage][type] = v;
}
void d3d8_host_transform(uint32_t type, const uint32_t w[16])
{
	memcpy(g_r->dev.xf[xf_slot(type)], w, 64);
}
void d3d8_host_get_transform(uint32_t type, uint32_t w[16])
{
	memcpy(w, g_r->dev.xf[xf_slot(type)], 64);
}
void d3d8_host_texture(uint32_t stage, uint32_t tex)
{
	g_r->dev.tex[stage] = tex;
}
void d3d8_host_effect(int on)
{
	(void)on;
}
static int g_hold;
void d3d8_host_scene_hold(int on)
{
	g_hold = on;
}
void d3d8_host_vs(uint32_t vs)
{
	g_r->dev.vs = vs;
}
void d3d8_host_stream(uint32_t st, uint32_t vb, uint32_t stride)
{
	(void)st;
	g_r->dev.vb = vb;
	g_r->dev.stride = stride;
}
void d3d8_host_material(const uint32_t w[17])
{
	memcpy(g_r->dev.mat, w, 68);
}
int gwin_is_committed(uint32_t a)
{
	return a >= HEAP && a < HEAP + HEAP_N;
}

static void words(uint32_t *to, uint32_t from, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		to[i] = rd32(from + 4 * i);
}

/* The device's methods: arguments from the second, the first is itself. */
static void method(Guest *g, uint32_t off)
{
	const uint32_t a = rt_arg(g, 1), b = rt_arg(g, 2), c = rt_arg(g, 3);
	struct Dev *d = &g_r->dev;
	unsigned int n = 3;

	g->eax = 0;
	switch (off) {
	case 0x94:
		words(d->xf[xf_slot(a)], b, 16);
		break;
	case 0x98:
		for (unsigned int i = 0; i < 16; i++)
			wr32(b + 4 * i, d->xf[xf_slot(a)][i]);
		break;
	case 0xa8:
		words(d->mat, a, 17);
		n = 2;
		break;
	case 0xb0:
		words(d->light[a], b, 26);
		/* A directional light's position is what the stack held. */
		if (d->light[a][0] == 3)
			memset(&d->light[a][13], 0, 12);
		break;
	case 0xb8:
		d->on[a] = b;
		break;
	case 0xc8:
		if (g_recording)
			g_block[g_blocks].rs[a] = 1,
			g_block[g_blocks].dev.rs[a] = b;
		else
			d->rs[a] = b;
		break;
	case 0xd0:
		g_recording = 1;
		memset(&g_block[g_blocks], 0, sizeof(g_block[0]));
		n = 1;
		break;
	case 0xd4:
		g_recording = 0;
		wr32(a, ++g_blocks);
		n = 2;
		break;
	case 0xd8:
		for (unsigned int i = 0; i < 256; i++) {
			if (g_block[a - 1].rs[i])
				d->rs[i] = g_block[a - 1].dev.rs[i];
			if (g_block[a - 1].tss[i >> 5][i & 31])
				d->tss[i >> 5][i & 31] =
					g_block[a - 1].dev.tss[i >> 5][i & 31];
		}
		n = 2;
		break;
	case 0xf4:
		if (!b || (!(b & 7) && gwin_is_committed(b)))
			d->tex[a] = b;
		break;
	case 0xfc:
		if (g_recording)
			g_block[g_blocks].tss[a][b] = 1,
			g_block[g_blocks].dev.tss[a][b] = c;
		else
			d->tss[a][b] = c;
		n = 4;
		break;
	case 0x118: {
		/* Who called the wrapper, when it draws for one target. */
		const uint32_t at = rd32(g->esp + 0x20);
		const uint32_t w[4] = {
			a, b, c,
			at >> 16 == 0x1018 || at >> 16 == 0x1004 ? at : 0
		};

		record(off, w, 4);
		n = 4;
		break;
	}
	case 0x130:
		d->vs = a;
		n = 2;
		break;
	case 0x14c:
		d->vb = b;
		d->stride = c;
		n = 4;
		break;
	default:
		rt_fatal(g, off, "a call to the device");
	}
	g->esp += 4 + 4 * n;
}
#define METHOD(off)                    \
	static void m_##off(Guest *g)  \
	{                              \
		method(g, 0x##off##u); \
	}
METHOD(94)
METHOD(98)
METHOD(a8)
METHOD(b0)
METHOD(b8)
METHOD(c8)
METHOD(d0)
METHOD(d4)
METHOD(d8)
METHOD(f4)
METHOD(fc)
METHOD(118)
METHOD(130)
METHOD(14c)
static const struct {
	uint32_t off;
	GuestFn f;
} g_methods[] = {
	{ 0x94, m_94 },	  { 0x98, m_98 },   { 0xa8, m_a8 }, { 0xb0, m_b0 },
	{ 0xb8, m_b8 },	  { 0xc8, m_c8 },   { 0xd0, m_d0 }, { 0xd4, m_d4 },
	{ 0xd8, m_d8 },	  { 0xf4, m_f4 },   { 0xfc, m_fc }, { 0x118, m_118 },
	{ 0x130, m_130 }, { 0x14c, m_14c },
};

/* ---- the game's functions that stay out ---- */

/* Logs itself and the device, sometimes changes the device, pops n. */
static void stand(Guest *g, uint32_t id, unsigned int n)
{
	uint32_t w[4] = { g->ecx };

	for (unsigned int i = 0; i < n; i++)
		w[1 + i] = rt_arg(g, i);
	record(id, w, 1 + n);
	for (unsigned int k = step_of(&g_stub_rng) % 4; k--;) {
		const uint32_t v = step_of(&g_stub_rng);

		g_r->dev.rs[v & 0xff] = v >> 24;
		g_r->dev.tss[v >> 8 & 3][v >> 10 & 31] = v >> 28;
		g_r->dev.xf[v >> 16 & 3][v >> 18 & 15] = v;
		if (v >> 30 == 1)
			g_r->dev.tex[0] = g_r->dev.vb = g_r->dev.vs = v;
		if (v >> 30 == 2)
			g_r->dev.mat[v & 15] = v;
	}
	g->eax = g->ecx = g->edx = 0;
	g->esp += 4 + 4 * n;
}
#define STAND(a, n)                    \
	void f_##a(Guest *g)           \
	{                              \
		stand(g, 0x##a##u, n); \
	}
STAND(10046360, 1)
STAND(10040f70, 0)
STAND(100410c0, 0)
STAND(10009d00, 3)
STAND(1000a170, 2)
static void f_1003ec80(Guest *g)
{
	stand(g, 0x1003ec80, 0);
}
static void a_node(Guest *g)
{
	g->ecx = 0;
	stand(g, FAKE_NODE, 1);
	g->esp -= 4; /* cdecl */
}
void f_103112c6(Guest *g)
{
	g->esp += 4;
}
/* The effects' density by distance: on the x87 stack. */
void f_10002d80(Guest *g)
{
	fpush(g, step_of(&g_density_rng) % 3 ? 1.0 : 0.0);
	g->esp += 4;
}
/* Whether to draw for two targets, and those. */
void f_1000c8e0(Guest *g)
{
	wr32(rt_arg(g, 0), 1);
	wr32(rt_arg(g, 1), 2);
	g->eax = rd8(g->ecx + 0x828) == 2;
	g->esp += 12;
}

static GuestFn find(uint32_t a)
{
	if (a == FAKE_NODE)
		return a_node;
	if (a == 0x1003ec80)
		return f_1003ec80;
	for (unsigned int i = 0; i < ARRAY_SIZE(g_methods); i++)
		if (FAKE + g_methods[i].off == a)
			return g_methods[i].f;
	for (unsigned int i = 0; i < fxd_fn_count; i++)
		if (fxd_fns[i].a == a)
			return fxd_fns[i].f;
	return NULL;
}
GuestFn rt_lookup_any(uint32_t a)
{
	static struct {
		uint32_t a;
		GuestFn f;
	} kept[4096];
	const uint32_t k = (a ^ a >> 12) & 4095;

	if (kept[k].a != a) {
		kept[k].a = a;
		kept[k].f = find(a);
	}
	return kept[k].f;
}
void rt_call_indirect(Guest *g, uint32_t a)
{
	const GuestFn f = rt_lookup_any(a);

	if (!f)
		rt_fatal(g, a, "a call to an address with no function");
	f(g);
}

/* ---- a scene ---- */

static void fill(uint32_t at, uint32_t n, float span)
{
	for (uint32_t i = 0; i < n; i += 4)
		wrf32(at + i, ((float)rn(2001) / 1000 - 1) * span);
}

static void matrix(uint32_t at, float span)
{
	fill(at, 64, 1);
	fill(at + 0x30, 12, span);
	wrf32(at + 0xc, 0);
	wrf32(at + 0x1c, 0);
	wrf32(at + 0x2c, 0);
	wrf32(at + 0x3c, 1);
}

static void call_game(Guest *g, GuestFn f, uint32_t self, uint32_t arg)
{
	g->esp = ESP0;
	g->esp -= 4;
	wr32(g->esp, arg);
	g->esp -= 4;
	wr32(g->esp, 0);
	g->ecx = self;
	f(g);
}

/*
 * The state blocks as the game makes them at its first draws, less one. Past
 * them, BLOCKS_N is the identity matrix.
 */
enum { BLOCKS_N = 12 };
static void make_blocks(uint32_t skip)
{
	static const struct {
		uint32_t flag, bit, block, list, maker;
	} made[] = {
		{ 0x10479a34, 1, 0x10479a08, 0x103515a8, 0x1006ada0 },
		{ 0x104798f4, 1, 0x1047986c, 0x103508dc, 0x1006ada0 },
		{ 0x10479814, 1, 0x10479808, 0x1034fed8, 0x1006ada0 },
		{ 0x10479814, 2, 0x10479818, 0x1034ffb0, 0x1006ada0 },
		{ 0x10479814, 4, 0x10479828, 0x10350094, 0x1006ada0 },
		{ 0x10479a14, 1, 0x10479a6c, 0x10351678, 0x1006ad10 },
		{ 0x10479879, 1, 0x104798f8, 0x10350358, 0x1006ada0 },
		{ 0x10479879, 2, 0x10479850, 0x103503c4, 0x1006ada0 },
		{ 0x10479879, 4, 0x104798ac, 0x103503e0, 0x1006ada0 },
		{ 0x10479879, 8, 0x104798b8, 0x103504b8, 0x1006ada0 },
		{ 0x10479879, 16, 0x104798a0, 0x103505a0, 0x1006ada0 },
		{ 0x10479879, 32, 0x10479844, 0x10350658, 0x1006ada0 },
	};
	Guest g;

	memset(&g, 0, sizeof(g));
	g.fcw = 0x27f;
	g_blocks = 0;
	wr8(0x1047ac28, 0);
	for (uint32_t i = 0; i < ARRAY_SIZE(made); i++) {
		wr8(made[i].flag, 0);
		wr32(made[i].block, 0);
	}
	for (uint32_t i = 0; i < ARRAY_SIZE(made); i++) {
		if (i == skip)
			continue;
		wr8(made[i].flag, (uint8_t)(rd8(made[i].flag) | made[i].bit));
		wr32(made[i].block, ~0u);
		call_game(&g, rt_lookup_any(made[i].maker), made[i].block,
			  made[i].list);
	}
	if (skip != BLOCKS_N)
		call_game(&g, rt_lookup_any(0x1006ceb0), MATHO, MATHO + 0x10);
}

static uint32_t a_texture(void)
{
	return rn(6) ? TEXS + rn(16) * 0x80 : 0;
}

/* A mesh of an effect: up to three textured parts, and a bare one. */
static void make_mesh(uint32_t at)
{
	const uint32_t textured = rn(4), bare = rn(2), n = textured + bare;
	const uint32_t type = rn(9);
	uint32_t parts = at + 0x40, all = rn(50);

	wr8(at + 0x30, (uint8_t)(type | rn(16) << 4));
	wr8(at + 0x34, (uint8_t)textured);
	wr8(at + 0x35, (uint8_t)bare);
	if (type >= 5 && type <= 7 && (type != 7 || textured))
		parts = at + 0x38 + (n == 4 ? 8 : n ? 6 : 0);
	else if (type == 7)
		parts = at + 0x38;
	for (uint32_t i = 0; i < textured; i++) {
		const uint32_t k = rn(90);

		wr16(at + 0x38 + 2 * i, (uint16_t)k);
		all += k;
	}
	wr16(at + 0x36, (uint16_t)all);
	for (uint32_t i = 0; i < textured; i++)
		wr32(parts + i * 0x10, a_texture());
	wr32(parts + 4, rn(12) ? at + 0xa0 : 0);
	wr32(at + 0xa4, rn(12) ? at : 0);
	wr32(at + 0xac, rn(500));
	wr32(at + 0xb8, 0x142);
	wr32(at + 0xc0, 24);
}

static void make_things(void)
{
	for (uint32_t i = 0; i < 16; i++) {
		const uint32_t t = TEXS + i * 0x80;

		wr32(t + 0x40, rn(4) ? 0 : TEXS + rn(256) * 8);
		wr32(t + 0x44, rn(20) ? TEXS + rn(256) * 8 : 0x123);
	}
	for (uint32_t i = 0; i < 8; i++) {
		const uint32_t s = SPRITES + i * 0x200, m = MODELS + i * 0x800,
			       n = GENS + i * 0x200;

		wr32(n + 0x1f0, rn(12) ? n : 0);
		wr32(n + 0xc4, rn(3));
		wr32(n + 0xa4, rn(3) ? 0 : n + 0x100);
		wr8(n + 0xde, rn(5) ? 0 : 0x80);
		matrix(n + 0x100, 5);
		wr32(s + 0x1f0, s);
		wr16(s + 0x32, (uint16_t)(1 + rn(6)));
		wr32(s + 0x38, a_texture());
		wr32(s + 0x3c, rn(12) ? s + 0x100 : 0);
		wr32(s + 0x44, s + 0x180);
		wr32(s + 0x104, rn(12) ? s + 8 : 0);
		wr32(s + 0x10c, rn(500));
		wr32(s + 0x118, 0x142);
		wr32(s + 0x120, 24);
		for (uint32_t k = 0; k < 8; k++)
			wr32(s + 0x180 + k * 4, (1 + rn(9)) | rn(90) << 16);
		wr32(m, rn(12) ? m + 0x700 : 0);
		make_mesh(m + 0x700);
		wr32(m + 0x20, 0x152);
		wr32(m + 0x24, 36);
		wr32(m + 0x2c, 4 + rn(2));
		wr32(m + 0x44, rn(4));
		wr32(m + 0x60, rn(9) ? m + 0x100 : 0);
		for (uint32_t k = 0; k < 8; k++)
			fill(m + 0x70 + k * 12, 12, rn(2) ? 4 : 0.5f);
		fill(m + 0xe0, 16, 1);
		wr32(m + 0xec, rn(4) ? 0 : 0x3f000000);
		for (uint32_t k = 0; k < 3; k++) {
			const uint32_t part = m + 0x200 + k * 0x180;

			wr32(m + 0x100 + k * 0x24, rn(3));
			wr32(m + 0x104 + k * 0x24, part);
			for (uint32_t p = 0; p < 2; p++) {
				wr32(part + p * 0xc0 + 4, a_texture());
				wr32(part + p * 0xc0 + 0x18, rn(400));
				wr32(part + p * 0xc0 + 0x28,
				     rn(8) ? m + 8 * rn(4) : 0);
			}
		}
	}
	for (uint32_t i = 0; i < 4; i++) {
		const uint32_t v = ENV + i * 0x400;

		fill(v, 0x400, 1);
		wr32(v + 4, i < 3 ? v + 0x400 : 0);
		wr32(v + 8, i);
		wr32(v + 0x14, v + 0x200);
		wr32(v + 0x18, v + 0x280);
		wr32(v + 0x1c, v + 0x300);
	}
}

static uint32_t flags(void)
{
	static const uint8_t bits[] = { 0,  2,	3,  6,	7,  8,	12, 13,
					14, 17, 18, 22, 25, 27, 28 };
	uint32_t st = 0;

	for (unsigned int i = 0; i < sizeof(bits); i++)
		if (!rn(4))
			st |= 1u << bits[i];
	if (!rn(16))
		st |= 0x10000;
	if (rn(3) == 0)
		st |= 0xd;
	return st;
}

static void make_elem(uint32_t e, uint32_t vt, uint32_t model)
{
	static const uint8_t modes[] = { 0,    3,    0x40, 0x44, 0x46,
					 0x47, 0x48, 0x49, 0x64, 0x68,
					 0x44, 0x48, 0x7f, 0x05 };
	static const uint8_t rare[] = { 0x41, 0x42, 0x43, 0x62 };

	fill(e, 0x200, 1);
	wr32(e, vt);
	fill(e + 0x54, 12, 20);
	matrix(e + 0x60, 20);
	fill(e + 0x188, 12, rn(4) ? 20 : 0.3f);
	if (!rn(20))
		wrf32(e + 0x190, 0);
	wr32(e + 0xf8, rn(65536) | rn(65536) << 16);
	if (!rn(6)) /* a mesh's alpha is full from 0x7f */
		wr8(e + 0xfb, (uint8_t)(0x7e + rn(3)));
	wr32(e + 0xfc, rn(20) ? GENS + 0x1f0 + rn(8) * 0x200 : 0);
	wr32(e + 0x100, rn(4) ? 0 : GENS + 0x1f0 + rn(8) * 0x200);
	wr32(e + 0x104, rn(20) ? model : 0);
	wr32(e + 0x108, rn(6) ? 0 : GENS + 0x100 + rn(8) * 0x200);
	wr32(e + 0x10c, flags());
	if (!rn(2))
		wr32(e + 0x128, 0);
	wrf32(e + 0x134, rn(3) ? 1.0f : (float)rn(5) / 4);
	wrf32(e + 0x138, rn(3) ? 1.0f : (float)rn(9) / 4 - 0.25f);
	wr16(e + 0x16c, (uint16_t)(rn(40) ? modes[rn(sizeof(modes))] :
					    rare[rn(sizeof(rare))]) |
				rn(256) << 8);
	wr16(e + 0x170, (uint16_t)rn(8));
	wr8(e + 0x179, rn(6) != 0);
	wr8(e + 0x17a, !rn(12));
	wr8(e + 0x17b, (uint8_t)(rn(2) ? 0 : rn(8)));
	wr32(e + 0x1ac, rn(256));
	wr8(e + 0x1b0, rn(4) != 0);
}

static uint32_t some_elem(uint32_t e, uint32_t kind)
{
	static const uint32_t vts[] = {
		0x10329238, /* CMoD3aElem: sprites */
		0x10328d80, /* map models */
		0x10329758, /* CMoPointLightProgElem */
		0x10328930, /* CYySoundElem: draws nothing */
		0x103291d8, /* CMoD3aLightmapElem */
		0x10328d20, /* CMoD3mSpecularElem */
	};
	const uint32_t model = kind ? MODELS + rn(8) * 0x800 :
				      SPRITES + 0x1f0 + rn(8) * 0x200;

	make_elem(e, vts[kind], model);
	return e;
}

static void make_world(void)
{
	const uint32_t n = rn(24), plain = rn(3);

	memset(GUEST_PTR(HEAP), 0, HEAP_N);
	memset(GUEST_PTR(STACK), 0, STACK_N);
	fill(SYS + 0xb50, 0x240, 3);
	matrix(SYS + 0xb50, 30);
	matrix(SYS + 0xb90, 30);
	matrix(SYS + 0xc10, 30);
	matrix(SYS + 0xd10, 30);
	matrix(SYS + 0xd50, 30);
	wr32(SYS + 0xdc8, GFX);
	wr32(SYS + 0xebc, DEV);
	wr32(DEV, DEV + 0x100);
	for (uint32_t i = 0; i < 0x200; i += 4)
		wr32(DEV + 0x100 + i, FAKE + i);
	wr32(GFX + 0xc, DEV);
	wr8(GFX + 0x828, (uint8_t)(rn(6) ? 0 : 1 + rn(2)));
	fill(GFX + 0x93c, 0xc0, 2);
	wr8(GFX + 0x92d, (uint8_t)rn(2));
	wr8(GFX + 0x92e, (uint8_t)rn(2));
	wr8(GFX + 0x92f, (uint8_t)rn(2));
	wr32(MATHO, 0x1032a368);
	for (uint32_t i = 0; i < 32; i++)
		wr32(MATHO + 0xa10 + i * 4, MATHO + 0x10 + i * 0x40);
	fill(MATHO + 0x10, 0x800, 1);
	for (uint32_t i = 0; i < 16; i++)
		wrf32(MATHO + 0x810 + i * 4, i % 5 ? 0 : 1);
	matrix(MATHO + 0x850, 0);
	matrix(MATHO + 0x890, 0);
	wr32(MATHO + 0xa90, rn(6));
	wrf32(VIEW + 0x2dc, 0.5f);
	wrf32(VIEW + 0x2e0, 500);
	wrf32(VIEW + 0x2e8, 1.0f + (float)rn(4) / 8);
	wrf32(VIEW + 0x2f0, 0.75f);
	wrf32(VIEW + 0x2f4, 280);
	fill(MAPR + 0x38e5c, 64, 1);
	if (rn(2)) {
		/* A real one: most of the boxes are in view. */
		matrix(MAPR + 0x38e5c, 0);
		wrf32(MAPR + 0x38e5c + 0x2c, 1);
		wrf32(MAPR + 0x38e5c + 0x3c, 0.5f);
	}
	wr8(MAPR + 0x39598, rn(5) != 0);
	wrf32(MAPR + 0x39594, rn(5) ? 0.0003f : 0.01f);
	make_things();
	wr32(LIST + 4, rn(30) ? NODES : 0);
	wr32(LIST + 8, 40);
	for (uint32_t i = 0, at = NODES + 40 * 32; i <= n; i++) {
		const uint32_t node = i < n ? NODES + i * 32 : 0;

		if (!i) {
			/* The head is a node too, drawn first. */
			wr32(at + 8, rn(4) ? EMPTY_NODE : 0x100553b0);
			wr32(at + 0xc, some_elem(ELEMS, plain ? rn(4) : rn(6)));
		}
		wr32(at + 4, node);
		at = node;
		if (!node)
			break;
		wr32(at + 0x14, 1);
		wr32(at + 8, !rn(4)	     ? EMPTY_NODE :
			     rn(20) || plain ? 0x100553b0 :
					       FAKE_NODE);
		wr32(at + 0xc,
		     some_elem(ELEMS + 0x200 * (i + 1), plain ? rn(4) : rn(6)));
	}
	wr32(0x104544bc, GFX);
	wr32(0x1045474c, VIEW);
	wr32(0x10479df8, SYS);
	wr32(0x10479e44, BLOCKS);
	wr32(0x1047adcc, MATHO);
	wr32(0x105fd17c, MAPR);
	wr32(0x105ece58, rn(5));
	wr32(0x10627728, rn(5));
	wr32(0x10627d5c, ENV);
	wr32(0x103ca2cc, 0x102f243b);
	fill(0x10479a78, 68, 1);
	/* The device before the walk. */
	for (uint32_t i = 0; i < 256; i++)
		g_run[0].dev.rs[i] = rn(9);
	for (uint32_t i = 0; i < 256; i++)
		g_run[0].dev.tss[i >> 5][i & 31] = rn(4);
	for (uint32_t i = 0; i < 64; i++)
		g_run[0].dev.xf[i >> 4][i & 15] = rn(1u << 30);
	make_blocks(rn(12) ? BLOCKS_N + 1 : rn(BLOCKS_N + 1));
}

/* ---- the comparison ---- */

static int differ(const uint8_t *a, const uint8_t *b, uint32_t n, uint32_t *at)
{
	if (!memcmp(a, b, n))
		return 0;
	for (uint32_t i = 0; i < n; i += 4) {
		uint32_t x = 0, y = 0;

		for (uint32_t k = 4; k--;) {
			x = x << 8 | a[i + k];
			y = y << 8 | b[i + k];
		}
		if (x != y &&
		    ((x << 1) <= 0xff000000u || (y << 1) <= 0xff000000u)) {
			*at = i;
			return 1;
		}
	}
	return 0;
}

static int same_dev(const struct Dev *a, const struct Dev *b, char *why)
{
	const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b;

	for (uint32_t i = 0; i < sizeof(*a) / 4; i++)
		if (x[i] != y[i] && ((x[i] << 1) <= 0xff000000u ||
				     (y[i] << 1) <= 0xff000000u)) {
			sprintf(why, "state word %#x: %08x, native %08x", i,
				x[i], y[i]);
			return 0;
		}
	return 1;
}

static int invisible(const struct Rec *r)
{
	const uint32_t *rs = r->dev.rs;

	return r->what == 0x118 && !(rs[0x3c] >> 24) && !rs[0x0e] &&
	       rs[0x1b] == 1 && rs[0x13] == 5 &&
	       (rs[0x14] == 6 || rs[0x14] == 2);
}

/* 0 when the native run made the game's records. */
static int records(int level, uint32_t *left, char *why)
{
	const struct Run *a = &g_run[0], *b = &g_run[1];
	unsigned int k = 0;

	for (unsigned int i = 0; i < a->n; i++) {
		const struct Rec *x = &a->rec[i], *y = &b->rec[k];
		char w[120] = "";

		if (k < b->n && x->what == y->what &&
		    !memcmp(x->args, y->args, sizeof(x->args)) &&
		    same_dev(&x->dev, &y->dev, w)) {
			k++;
			continue;
		}
		if (level > 1 && invisible(x)) {
			++*left;
			continue;
		}
		if (k < b->n && x->what == y->what && w[0])
			sprintf(why, "record %u of %u (%x): %s", i, a->n,
				x->what, w);
		else
			sprintf(why,
				"record %u: %x (%x %x %x %x), native %x (%x %x %x %x)",
				i, x->what, x->args[0], x->args[1], x->args[2],
				x->args[3], k < b->n ? y->what : 0, y->args[0],
				y->args[1], y->args[2], y->args[3]);
		return 1;
	}
	if (k != b->n) {
		sprintf(why, "%u draws and calls, native %u", a->n, b->n);
		return 1;
	}
	if (!same_dev(&a->dev, &b->dev, why + 12)) {
		memcpy(why, "at the end: ", 12);
		return 1;
	}
	return 0;
}

static void walk(Guest *g, GuestFn f, uint64_t seed)
{
	memset(g, 0, sizeof(*g));
	g->ebx = 1;
	g->esi = 2;
	g->edi = 3;
	g->ebp = 4;
	g->esp = ESP0;
	g->fcw = 0x27f;
	g->ecx = LIST;
	g_stub_rng = g_density_rng = seed;
	f(g);
}

static const char *regs(const Guest *a, const Guest *b)
{
	return a->ebx != b->ebx ? "ebx" :
	       a->esi != b->esi ? "esi" :
	       a->edi != b->edi ? "edi" :
	       a->ebp != b->ebp ? "ebp" :
	       a->esp != b->esp ? "esp" :
	       a->top != b->top ? "top" :
	       a->fcw != b->fcw ? "fcw" :
				  NULL;
}

/*
 * The heap, then the game's data: the parts the walk is known to write, and
 * in every 64th case all of it.
 */
struct Span {
	uint32_t at, n;
};
static const struct Span g_some[] = {
	{ HEAP, STACK + STACK_N - HEAP },
	{ 0x10479000, 0x2000 },
	{ 0x105fd000, 0x8000 },
};
static const struct Span g_all[] = {
	{ HEAP, STACK + STACK_N - HEAP },
	{ DATA, DATA_N },
	{ 0, 0 },
};
static const struct Span *g_span = g_all;
static uint8_t *g_was, *g_game;

static void keep(uint8_t *to)
{
	for (int i = 0; i < 3; to += g_span[i++].n)
		memcpy(to, GUEST_PTR(g_span[i].at), g_span[i].n);
}
static void back(const uint8_t *from)
{
	for (int i = 0; i < 3; from += g_span[i++].n)
		memcpy(GUEST_PTR(g_span[i].at), from, g_span[i].n);
}

/* Free matrices and the stack below the walk hold what calls left there. */
static void clear_dead(void)
{
	const uint32_t taken = rd32(MATHO + 0xa90);

	memset(GUEST_PTR(MATHO + 0x10 + taken * 0x40), 0, (32 - taken) * 0x40);
	memset(GUEST_PTR(STACK), 0, ESP0 - STACK);
}

static void show_list(void)
{
	uint32_t node = rd32(LIST + 4) ? NODES + 40 * 32 : 0;

	printf("  guards %02x %02x %02x %02x, two targets %u\n",
	       rd8(0x10479a34), rd8(0x104798f4), rd8(0x10479814),
	       rd8(0x10479a14), rd8(GFX + 0x828));
	for (; node; node = rd32(node + 4)) {
		const uint32_t e = rd32(node + 0xc);

		printf("  %08x status %08x mode %04x hidden %u listed %u colour %08x\n",
		       rd32(node + 8) == FAKE_NODE ? 0 : rd32(e),
		       rd32(e + 0x10c), rd16(e + 0x16c), rd8(e + 0x17a),
		       !rd8(e + 0x179), rd32(e + 0xf8));
	}
}

static int one_case(uint32_t no, int level, uint32_t *left)
{
	const uint64_t seed = g_rng | 1;
	const uint8_t *game;
	const char *reg;
	Guest a, b;
	char why[240] = "";
	uint32_t blocks, at = 0;
	int bad;

	keep(g_was);
	g_run[0].n = g_run[1].n = 0;
	g_run[1].dev = g_run[0].dev;
	blocks = g_blocks;
	g_r = &g_run[0];
	g_who = "the game's";
	walk(&a, rt_orig_fx_list, seed);
	clear_dead();
	keep(g_game);
	back(g_was);
	g_blocks = blocks;
	g_r = &g_run[1];
	g_who = "native";
	walk(&b, rt_wrap_fx_list, seed);
	clear_dead();
	g_who = "setup";
	reg = regs(&a, &b);
	bad = records(level, left, why);
	game = g_game;
	for (int i = 0; i < 3 && !bad; game += g_span[i++].n)
		if (differ(game, GUEST_PTR(g_span[i].at), g_span[i].n, &at)) {
			sprintf(why, "memory at %08x", g_span[i].at + at);
			bad = 1;
		}
	if (!bad && reg) {
		sprintf(why, "register %s", reg);
		bad = 1;
	}
	if (bad) {
		printf("case %u, FFXI_FXDRAW=%d: %s\n", no, level, why);
		back(g_was);
		show_list();
	}
	return bad;
}

/* A town's list: sprites, models of two parts, lamps, all shown. */
static void bench(int native, uint32_t walks)
{
	Guest g;

	g_rng = 12345;
	make_world();
	make_blocks(BLOCKS_N + 1);
	wr8(MAPR + 0x39598, 1);
	wr8(GFX + 0x828, 0);
	matrix(MAPR + 0x38e5c, 0);
	wrf32(MAPR + 0x38e5c + 0x2c, 1);
	wrf32(MAPR + 0x38e5c + 0x3c, 100);
	for (uint32_t i = 0; i < 8; i++) {
		const uint32_t m = MODELS + i * 0x800, s = SPRITES + i * 0x200;

		wr32(GENS + i * 0x200 + 0x1f0, GENS + i * 0x200);
		wr8(GENS + i * 0x200 + 0xde, 0);
		wr32(s + 0x3c, s + 0x100);
		wr32(s + 0x104, s + 8);
		wr32(s + 0x38, TEXS + i * 0x80);
		wr32(m + 0x44, 1);
		wr32(m + 0x60, m + 0x100);
		wr32(m + 0x100, 2);
		for (uint32_t p = 0; p < 2; p++) {
			wr32(m + 0x200 + p * 0xc0 + 4, TEXS + i * 0x80);
			wr32(m + 0x200 + p * 0xc0 + 0x28, m + 8);
		}
	}
	/* The game's 513 depths, an element after every 13th. */
	wr32(LIST + 4, DEPTHS);
	wr32(LIST + 8, 512);
	for (uint32_t i = 0; i <= 512; i++) {
		wr32(DEPTHS + i * 32 + 4, i ? DEPTHS + (i - 1) * 32 : 0);
		wr32(DEPTHS + i * 32 + 8, EMPTY_NODE);
	}
	for (uint32_t i = 0; i < 38; i++) {
		const uint32_t at = DEPTHS + (512 - i * 13) * 32;
		const uint32_t e = ELEMS + 0x200 * i;

		some_elem(e, i < 20 ? 0 : i < 33 ? 1 : 2);
		wr32(e + 0x10c, i % 3 ? 0x2 : 0xb);
		wr32(e + 0xfc, GENS + 0x1f0);
		wr32(e + 0x100, 0);
		wr32(e + 0x104, i < 20 ? SPRITES + 0x1f0 + i % 8 * 0x200 :
					 MODELS + i % 8 * 0x800);
		wr32(e + 0x108, 0);
		wr32(e + 0x128, i % 4 ? 0 : 0x3f000000);
		wr16(e + 0x16c, i % 3 ? 0x44 : 0x48);
		wr8(e + 0x179, 1);
		wr8(e + 0x17a, 0);
		wr8(e + 0x1b0, 1);
		wr32(NODES + i * 32 + 4, rd32(at + 4));
		wr32(NODES + i * 32 + 8, 0x100553b0);
		wr32(NODES + i * 32 + 0xc, e);
		wr32(at + 4, NODES + i * 32);
	}
	g_bench = 1;
	fxdraw_set(native);
	for (uint32_t i = 0; i < walks; i++)
		walk(&g, native ? rt_wrap_fx_list : rt_orig_fx_list, 1);
}

static void load(const char *path)
{
	FILE *f = fopen(path, "rb");
	uint8_t head[0x400];
	uint32_t pe, n, at;

	if (!f || fread(head, 1, sizeof(head), f) != sizeof(head)) {
		printf("cannot read %s\n", path);
		exit(2);
	}
#define LE32(o)                                               \
	(head[o] | head[(o) + 1] << 8 | head[(o) + 2] << 16 | \
	 (uint32_t)head[(o) + 3] << 24)
	pe = LE32(0x3c);
	n = head[pe + 6];
	at = pe + 24 + (uint32_t)(head[pe + 20] | head[pe + 21] << 8);
	for (; n--; at += 40) {
		const uint32_t va = LE32(at + 12), raw = LE32(at + 16),
			       off = LE32(at + 20);

		if (fseek(f, (long)off, SEEK_SET) ||
		    fread(GUEST_PTR(0x10000000 + va), 1, raw, f) != raw) {
			printf("cannot read a section of %s\n", path);
			exit(2);
		}
	}
	fclose(f);
}

/* ---- the shape of an animated model (host/anmfast.inc) ---- */

enum {
	ANM_MODEL = HEAP + 0x30000,
	ANM_ASKED = HEAP + 0x3f000,
	ANM_SHOWN = HEAP + 0x3f020,
	ANM_BLOCK = HEAP + 0x40000,
	ANM_POINTS = 90,
	ANM_BYTES = ANM_POINTS * 0x24,
};

/* the block both get: its bytes the same before, and none past its end */
static uint32_t g_anm_asked;
static uint32_t anm_block(uint32_t bytes)
{
	g_anm_asked = bytes;
	for (uint32_t i = 0; i < ANM_BYTES + 64; i += 4)
		wr32(ANM_BLOCK + i, 0x5a5a0000u + i);
	return ANM_BLOCK;
}
void f_10028450(Guest *g)
{
	g->eax = anm_block(rt_arg(g, 0));
	g->ecx = g->edx = 0;
	g->esp += 4;
}
uint32_t guest_call(uint32_t fn, unsigned int n, const uint32_t *args)
{
	if (fn != 0x10028450 || n != 2 || args[1] != 4)
		exit(2);
	return anm_block(args[0]);
}

static float anm_float(void)
{
	return ((float)rn(20001) - 10000.0f) / (float)(1 + rn(900));
}

static uint32_t anm_run(int native, uint32_t *words)
{
	Guest g;
	uint32_t n = 0;

	memset(&g, 0, sizeof(g));
	g.fcw = 0x27f;
	g.esp = ESP0;
	g.ecx = ANM_MODEL;
	wr32(ESP0 + 4, ANM_ASKED);
	wr32(ESP0 + 8, ANM_SHOWN);
	g_anm_asked = 0;
	fxdraw_set(native);
	rt_lookup_any(0x1003f6b0)(&g);
	words[n++] = g.eax;
	words[n++] = g.esp;
	words[n++] = g_anm_asked;
	for (uint32_t i = 0; i < 5; i++)
		words[n++] = rd32(ANM_ASKED + 4 * i);
	for (uint32_t i = 0; i < ANM_BYTES + 64; i += 4)
		words[n++] = rd32(ANM_BLOCK + i);
	return n;
}

static uint32_t anm_cases(uint32_t total)
{
	static uint32_t w[2][16 + (ANM_BYTES + 64) / 4];
	uint32_t bad = 0;

	for (uint32_t c = 0; c < total; c++) {
		const uint32_t frames = 1 + rn(5), places = rn(ANM_POINTS + 1),
			       normals = rn(ANM_POINTS + 1), kind = rn(4);
		uint32_t at = ANM_MODEL + 0x50, n, asked[5];

		wr8(ANM_MODEL + 0x32, (uint8_t)(frames | rn(2) << 7));
		wr16(ANM_MODEL + 0x34, (uint16_t)places);
		wr16(ANM_MODEL + 0x36, (uint16_t)normals);
		for (uint32_t k = 0; k < frames; k++) {
			for (uint32_t i = 0; i < 3 * places; i++, at += 4)
				wrf32(at, anm_float());
			for (uint32_t i = 0; i < normals; i++, at += 4)
				wr32(at, step_of(&g_rng));
		}
		for (uint32_t k = 0; k < 5; k++) {
			wrf32(ANM_ASKED + 4 * k,
			      kind == 0 || (kind == 1 && k) ?
				      0.0f :
				      (float)rn(1001) / 1000.0f);
			wrf32(ANM_SHOWN + 4 * k, (float)rn(4) / 3.0f);
			asked[k] = rd32(ANM_ASKED + 4 * k);
		}
		n = anm_run(0, w[0]);
		for (uint32_t k = 0; k < 5; k++)
			wr32(ANM_ASKED + 4 * k, asked[k]);
		anm_run(1, w[1]);
		for (uint32_t i = 0; i < n; i++) {
			if (w[0][i] == w[1][i])
				continue;
			if (bad++ < 4)
				printf("a shape's word %u: %08x, the game's %08x (%u frames, %u places, %u normals)\n",
				       i, w[1][i], w[0][i], frames, places,
				       normals);
			break;
		}
	}
	printf("fxdraw-test: %u shapes between frames, %u different\n", total,
	       bad);
	return bad;
}

int main(int argc, char **argv)
{
	const uint32_t size = STACK + STACK_N - 0x10000000 + 0x10000;
	uint32_t total, bad = 0, left = 0, seen = 0, most = 0;
	struct FxDrawStats st;
	void *low;

	if (argc < 2)
		return 2;
#if defined(MAP_NORESERVE)
	rt_guest_base = mmap(NULL, 0x80000000u, PROT_NONE,
			     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
			     0);
#endif
	if (rt_guest_base == MAP_FAILED ||
	    mprotect(rt_guest_base + 0x10000000, size,
		     PROT_READ | PROT_WRITE)) {
		printf("no room for the guest\n");
		return 2;
	}
	low = rt_guest_base; /* the game reads through null handles */
	if (mprotect(low, 0x10000, PROT_READ))
		return 2;
	load(argv[1]);
	if (argc > 4 && !strcmp(argv[2], "bench")) {
		bench(!strcmp(argv[3], "native"), (uint32_t)atoi(argv[4]));
		return 0;
	}
	total = argc > 2 ? (uint32_t)atoi(argv[2]) : 20000;
	g_was = malloc(g_all[0].n + DATA_N);
	g_game = malloc(g_all[0].n + DATA_N);
	for (uint32_t i = 0; i < total && bad < 8; i++) {
		const int level = 1 + (i & 1);

		if (fxdraw_set(level) != level) {
			printf("no wrap\n");
			return 2;
		}
		g_span = i % 64 ? g_some : g_all;
		make_world();
		bad += (uint32_t)one_case(i, level, &left);
		seen += g_run[0].n;
		if (g_run[0].n > most)
			most = g_run[0].n;
	}
	fxdraw_stats(&st);
	printf("fxdraw-test: %u cases, %u records (%u at most), %u elements native, %u calls left to the game, %u draws, %u models off screen, %u invisible draws left out, %u of %u states set\n",
	       total, seen, most, st.elems, st.game, st.draws, st.culled, left,
	       st.set, st.asked);
	bad += anm_cases(total / 10);
	printf("fxdraw-test: %s\n", bad ? "FAILED" : "passed");
	return bad != 0;
}
