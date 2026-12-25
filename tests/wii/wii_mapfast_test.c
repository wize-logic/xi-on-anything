/*
 * The map's box and line tests: host/mapfast.c against the game's own
 * functions as this build's translation has them, on the host and on 32-bit
 * big-endian PowerPC under qemu-ppc.
 *
 * Guest memory is a flat window with the image's addresses moved into it. The
 * test stands in for the functions that draw a model or look at an actor. It
 * logs their calls with the stack and the registers they get, and they answer
 * from a seed, so both runs hear the same.
 *
 * Each case runs the translation and the native code on the same memory. It
 * compares all of the scene's memory, the stack above the arguments, esp, the
 * callee-saved registers, the x87 top and control word, the result and the
 * logged calls. Two NaNs are equal.
 *
 *  - box: boxes and matrices of a camera, whole numbers that land on a plane,
 *    and random words.
 *  - tree: random trees whose draws change the view now and then.
 *  - face, state, ray, near, ground: grids of placed meshes. The lines are
 *    random, straight down, through corners and edges, along a triangle's
 *    plane, or start or end on one.
 *
 * Level 2 has the lines again, with most of them repeated on a map that
 * changes as the game's does: doors open, close and move, a second part comes
 * and goes, and the memory is freed and used for another map. Then a crowd
 * stands and walks in a made up town, and in a real map when one is given.
 *
 * Then the dry check over the same, and faults that must be caught. Usage:
 * wii_mapfast_test [cases [MAP]],
 * --bench game|native|kept KIND n, or
 * --crowd game|native|kept stand|walk FRAMES [MAP].
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "build.h"
#include "guest.h"
#include "mapfast.h"
#include "runtime.h"
#include "wii_mapfast_test.h"

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

#if defined(MAPFAST_MUTATE)
int mapfast_mut;
#endif

/* The game's block free, which the test runs by itself. */
GuestFn rt_hook_heap_free;

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

void rt_safepoint(void)
{
}

void rt_log(const char *fmt, ...)
{
	(void)fmt;
}

void rt_fatal(Guest *g, uint32_t a, const char *t)
{
	(void)g;
	fprintf(stderr, "%s %08x %s\n", __func__, a, t);
	exit(2);
}

uint64_t rt_monotonic_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

enum {
	MEM = 0x01000000,
	MAP = 0x00900000, /* the renderer or the collision map */
	MAP_N = 0x39600,
	SCENE = 0x00940000,
	SCENE_N = 0x000c0000,
	STACK = 0x00b00000,
	ESP0 = 0x00b10000,
	STACK_ABOVE = 0x100,
	POINTS = 0x00b20000, /* the line's ends and the answer */
	POINTS_N = 0x40,
};

enum { K_BOX, K_TREE, K_FACE, K_STATE, K_RAY, K_NEAR, K_GROUND, K_COUNT };
static const char *const k_name[K_COUNT] = {
	"box", "tree", "face", "state", "ray", "near", "ground",
};
static const GuestFn k_fn[K_COUNT] = { f_101802e0, f_1017afe0, f_101690c0,
				       f_10168a00, f_10169900, f_10167ae0,
				       f_10168270 };
static const unsigned int k_args[K_COUNT] = { 2, 3, 3, 3, 3, 3, 3 };

static uint64_t rng_s = 0x9e3779b97f4a7c15ull;

static uint64_t rng(void)
{
	rng_s ^= rng_s << 13;
	rng_s ^= rng_s >> 7;
	rng_s ^= rng_s << 17;
	return rng_s;
}

static unsigned int rn(unsigned int n)
{
	return (unsigned int)(rng() >> 33) % n;
}

static double rd_(double lo, double hi)
{
	return lo + (hi - lo) * (double)(rng() >> 12) * 0x1p-52;
}

static long g_checks, g_fail;
static int g_quiet;
static int g_kind; /* the case under way */
static long g_case;

static void fail(const char *fmt, ...)
{
	va_list ap;

	if (g_fail++ >= 12 || g_quiet)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

/* ---- what the test stands in for ---- */

struct event {
	uint32_t id, esp, ecx, w[12];
};
enum { EVENTS = 4096 };
static struct event g_ev[EVENTS];
static unsigned int g_nev;
static uint64_t g_stub;
static uint32_t g_mode, g_rent, g_actors;
static int g_view_moves;

static unsigned int stub_rn(unsigned int n)
{
	g_stub ^= g_stub << 13;
	g_stub ^= g_stub >> 7;
	g_stub ^= g_stub << 17;
	return (unsigned int)(g_stub >> 33) % n;
}

/* Logs a call with its return address, n arguments and three registers. */
static void stub(Guest *g, uint32_t id, unsigned int n, unsigned int pops,
		 int regs)
{
	if (g_nev < EVENTS) {
		struct event *e = &g_ev[g_nev];

		memset(e, 0, sizeof(*e));
		e->id = id;
		e->esp = g->esp;
		/* 3 to 5 do not read ecx, so the game leaves anything. */
		e->ecx = id >= 3 && id <= 5 ? 0 : g->ecx;
		for (unsigned int i = 0; i <= n; ++i)
			e->w[i] = rd32(g->esp + 4 * i);
		if (regs) {
			e->w[8] = g->ebx;
			e->w[9] = g->esi;
			e->w[10] = g->edi;
		}
		if (regs > 1)
			e->w[11] = g->ebp;
	}
	g_nev++;
	g->esp += 4 + 4 * pops;
	g->eax = 0xabcd0000u | stub_rn(65536);
	g->ecx = stub_rn(65536);
	g->edx = stub_rn(65536);
}

static void draw(Guest *g, uint32_t id)
{
	const uint32_t self = g->ecx;

	stub(g, id, 3, 3, 2);
	if (g_view_moves && !stub_rn(4))
		wrf32(self + (stub_rn(2) ? 0x38edc : 0x38fdc) + 4 * stub_rn(16),
		      (float)stub_rn(100) - 50.0f);
}

void f_1017b0f0(Guest *g)
{
	draw(g, 1);
}

void f_1017c550(Guest *g)
{
	draw(g, 2);
}

void f_10191fc0(Guest *g)
{
	stub(g, 3, 1, 0, 0);
	g->eax = (g->eax & ~0xffu) | g_mode;
}

void f_101d4330(Guest *g)
{
	stub(g, 4, 0, 0, 0);
	g->eax = (g->eax & ~0xffu) | g_rent;
}

void f_10085050(Guest *g)
{
	stub(g, 5, 0, 0, 0);
	g->eax = g_actors;
}

void f_10085080(Guest *g)
{
	const uint32_t actor = g->ecx;

	stub(g, 6, 0, 0, 1);
	g->eax = actor - 1;
}

void f_1002c700(Guest *g)
{
	stub(g, 7, 1, 1, 1);
	g->eax = (g->eax & ~0xffu) | !!stub_rn(3);
}

void f_100c4900(Guest *g)
{
	const uint32_t a = rd32(g->esp + 4), b = rd32(g->esp + 8);

	stub(g, 8, 2, 2, 1);
	for (uint32_t i = 0; i < 4; ++i) {
		wr32(a + 4 * i, stub_rn(1000));
		wr32(b + 4 * i, stub_rn(1000));
	}
	if (!stub_rn(3))
		g->eax = 0;
}

void f_1016ad00(Guest *g)
{
	const uint32_t best = rd32(g->esp + 4), from = rd32(g->esp + 12);
	const uint32_t to = rd32(g->esp + 16), out = rd32(g->esp + 28);

	stub(g, 9, 7, 7, 1);
	g->eax = (g->eax & ~0xffu) | stub_rn(2);
	if (g->eax & 1) {
		wrf32(best, rdf32(best) * 0.5f);
		wr32(out, rd32(from));
		wr32(out + 4, rd32(to + 4));
		wr32(g->ecx + 0, 0);
	}
}

GuestFn rt_lookup(uint32_t a)
{
	switch (a) {
	case 0x1017b0f0u:
		return f_1017b0f0;
	case 0x1017c550u:
		return f_1017c550;
	case 0x10191fc0u:
		return f_10191fc0;
	case 0x101d4330u:
		return f_101d4330;
	case 0x10085050u:
		return f_10085050;
	case 0x10085080u:
		return f_10085080;
	case 0x1002c700u:
		return f_1002c700;
	case 0x100c4900u:
		return f_100c4900;
	case 0x1016ad00u:
		return f_1016ad00;
	default:
		return NULL;
	}
}

/* ---- scenes ---- */

static uint32_t g_top; /* the scene's end */

static uint32_t take(uint32_t n)
{
	const uint32_t at = g_top;

	g_top += (n + 15u) & ~15u;
	if (g_top > SCENE + SCENE_N) {
		fprintf(stderr, "the scene is too large\n");
		exit(2);
	}
	return at;
}

static void clear_scene(void)
{
	memset(rt_guest_base + MAP, 0, MAP_N);
	memset(rt_guest_base + SCENE, 0, SCENE_N);
	g_top = SCENE;
}

/* a x b, for points as rows */
static void mul(const double *a, const double *b, double *to)
{
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c) {
			double s = 0.0;

			for (int i = 0; i < 4; ++i)
				s += a[4 * r + i] * b[4 * i + c];
			to[4 * r + c] = s;
		}
}

static void put_mat(uint32_t at, const double *m)
{
	for (uint32_t i = 0; i < 16; ++i)
		wrf32(at + 4 * i, (float)m[i]);
}

/* A turn about y, then x, and a step. */
static void turn(double *m, double yaw, double pitch, const double *step)
{
	const double cy = cos(yaw), sy = sin(yaw);
	const double cx = cos(pitch), sx = sin(pitch);
	const double r[16] = { cy,	-sy * sx, -sy * cx, 0,
			       0,	cx,	  -sx,	    0,
			       sy,	cy * sx,  cy * cx,  0,
			       step[0], step[1],  step[2],  1 };

	memcpy(m, r, sizeof(r));
}

/* A camera among boxes that reach 200 from the middle. */
static void view_matrix(double *m)
{
	const double eye[3] = { rd_(-150, 150), rd_(-20, 20), rd_(-150, 150) };
	const double none[3] = { 0, 0, 0 };
	const double f = rd_(0.8, 2.5), far_ = rd_(100, 400);
	double move[16], look[16], proj[16] = { 0 }, a[16];
	const double back[3] = { -eye[0], -eye[1], -eye[2] };

	turn(move, 0, 0, back);
	turn(look, rd_(-3.14, 3.14), rd_(-0.6, 0.6), none);
	proj[0] = f;
	proj[5] = f * rd_(1.0, 1.8);
	proj[10] = far_ / (far_ - 0.5);
	proj[11] = 1.0;
	proj[14] = -0.5 * proj[10];
	mul(move, look, a);
	mul(a, proj, m);
}

/* The eight corners of a box, in the game's order: x fastest. */
static void put_box(uint32_t at, const double *lo, const double *hi)
{
	for (uint32_t i = 0; i < 8; ++i) {
		wrf32(at + 12 * i, (float)(i & 1 ? hi[0] : lo[0]));
		wrf32(at + 12 * i + 4, (float)(i & 2 ? hi[1] : lo[1]));
		wrf32(at + 12 * i + 8, (float)(i & 4 ? hi[2] : lo[2]));
	}
}

static uint32_t odd_word(void)
{
	static const uint32_t odd[] = {
		0,	     0x80000000u, 1u,	       0x80000001u,
		0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00001u,
		0x7f7fffffu, 0xff7fffffu, 0x00800000u, 0x3f800000u,
	};

	return rn(3) ? odd[rn(ARRAY_SIZE(odd))] : (uint32_t)rng();
}

static void box_values(uint32_t at)
{
	double lo[3], hi[3];

	for (int i = 0; i < 3; ++i) {
		lo[i] = rd_(-200, 200) * (i == 1 ? 0.1 : 1.0);
		hi[i] = lo[i] + rd_(0, rn(2) ? 10 : 80);
	}
	put_box(at, lo, hi);
}

/* stdcall arguments, and the registers a call must keep */
static void enter(Guest *g, uint32_t self, uint32_t a, uint32_t b, uint32_t c)
{
	memset(g, 0, sizeof(*g));
	g->esp = ESP0;
	g->eax = 0x11111111u;
	g->ecx = self;
	g->edx = 0x22222222u;
	g->ebx = 0x33333333u;
	g->ebp = 0x44444444u;
	g->esi = 0x55555555u;
	g->edi = 0x66666666u;
	g->fcw = 0x027f;
	g->top = rn(8);
	wr32(ESP0, 0x12345678u);
	wr32(ESP0 + 4, a);
	wr32(ESP0 + 8, b);
	wr32(ESP0 + 12, c);
}

static void case_box(Guest *g)
{
	const uint32_t mat = SCENE, box = SCENE + 64;
	const unsigned int way = rn(8);
	double m[16];

	if (way < 5) {
		view_matrix(m);
		put_mat(mat, m);
		box_values(box);
	} else {
		/* Small whole numbers: many corners lie on a plane. */
		for (uint32_t i = 0; i < 16; ++i)
			wrf32(mat + 4 * i, (float)((int)rn(5) - 2));
		for (uint32_t i = 0; i < 24; ++i)
			wrf32(box + 4 * i, (float)((int)rn(7) - 3));
	}
	if (way == 7)
		for (unsigned int i = rn(6) + 1; i; --i)
			wr32(SCENE + 4 * rn(40), odd_word());
	/* A plane's last bit: move one coordinate by a few steps. */
	if (way == 4)
		for (uint32_t i = 0; i < 24; ++i)
			wr32(box + 4 * i, rd32(box + 4 * (i % 12)) + rn(3) - 1);
	enter(g, MAP, mat, box, 0);
}

static uint32_t make_node(int depth, double x, double z, double size)
{
	const uint32_t node = take(0x78);
	double lo[3] = { x, rd_(-20, 0), z };
	double hi[3] = { x + size, rd_(0, 20), z + size };

	put_box(node, lo, hi);
	if (depth && rn(8)) {
		for (uint32_t i = 0; i < 4; ++i)
			if (rn(6))
				wr32(node + 0x68 + 4 * i,
				     make_node(depth - 1,
					       x + (i & 1 ? size / 2 : 0),
					       z + (i & 2 ? size / 2 : 0),
					       size / 2));
		return node;
	}
	if (rn(10)) {
		const uint32_t n = rn(5), list = take(4 * n + 4);

		wr32(node + 0x60, list);
		wr32(node + 0x64, n);
		for (uint32_t i = 0; i < n; ++i) {
			const uint32_t model = take(0x10);

			wr32(list + 4 * i, model);
			wr8(model + 8, (uint8_t)rn(4));
			wr8(model + 0xf, (uint8_t)!rn(4));
		}
	}
	return node;
}

static void case_tree(Guest *g)
{
	double m[16];
	uint32_t node;

	clear_scene();
	view_matrix(m);
	put_mat(MAP + 0x38edc, m);
	if (rn(2))
		view_matrix(m);
	put_mat(MAP + 0x38fdc, m);
	wr32(MAP + 0x3949c, rn(4));
	wr32(MAP + 0x38d40, rn(4) ? rn(8) : 0x1fc + rn(8));
	node = make_node((int)rn(5), -200, -200, 400);
	g_view_moves = !rn(3);
	enter(g, MAP, (uint32_t)rng(), node, rn(3) ? 0 : 1);
}

/* A mesh of triangles, as the map has it, and where its corners are. */
struct mesh {
	uint32_t at, points, normals, tris;
	unsigned int n;
};

static void make_mesh(struct mesh *me, unsigned int n, double size)
{
	const unsigned int kind = rn(4);

	me->at = take(0x10);
	me->points = take(36 * n);
	me->normals = take(12 * n);
	me->tris = take(8 * n);
	me->n = n;
	wr32(me->at, me->points);
	wr32(me->at + 4, me->normals);
	wr32(me->at + 8, me->tris);
	wr16(me->at + 0xc, (uint16_t)n);
	wr16(me->at + 0xe, (uint16_t)rn(2));
	for (unsigned int t = 0; t < n; ++t) {
		const double x = rd_(-size, size), z = rd_(-size, size);
		const double y = rd_(-4, 4), s = rd_(0.2, 5);
		double p[3][3], e[2][3], c[3], len;
		uint32_t w[4];

		for (int i = 0; i < 3; ++i) {
			p[i][0] = x + (i == 1 ? s : rd_(-0.3, 0.3) * s);
			p[i][1] = y + rd_(-1, 1) * (kind == 0 ? 0 : 0.3 * s);
			p[i][2] = z + (i == 2 ? s : rd_(-0.3, 0.3) * s);
			if (kind == 2) { /* a wall */
				double h = p[i][1];

				p[i][1] = p[i][2] - z + y;
				p[i][2] = z + (h - y) * 0.2;
			}
			if (kind == 3)
				for (int k = 0; k < 3; ++k)
					p[i][k] = floor(p[i][k]);
		}
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 3; ++k) {
				wrf32(me->points + 36 * t + 12 * (uint32_t)i +
					      4 * (uint32_t)k,
				      (float)p[i][k]);
				p[i][k] = (float)p[i][k];
			}
		for (int k = 0; k < 3; ++k) {
			e[0][k] = p[1][k] - p[0][k];
			e[1][k] = p[2][k] - p[0][k];
		}
		c[0] = e[0][1] * e[1][2] - e[0][2] * e[1][1];
		c[1] = e[0][2] * e[1][0] - e[0][0] * e[1][2];
		c[2] = e[0][0] * e[1][1] - e[0][1] * e[1][0];
		len = sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
		if (!rn(12))
			len = -len;
		if (!rn(40))
			len *= rd_(0.01, 3);
		for (int k = 0; k < 3; ++k)
			wrf32(me->normals + 12 * t + 4 * (uint32_t)k,
			      len == 0.0 ? 0.0f : (float)(-c[k] / len));
		if (!rn(8)) /* a normal that is not the triangle's */
			for (int k = 0; k < 3; ++k)
				wrf32(me->normals + 12 * t + 4 * (uint32_t)k,
				      (float)rd_(-1, 1));
		w[0] = 3 * t;
		w[1] = 3 * t + 1;
		w[2] = 3 * t + 2;
		if (rn(2)) { /* the other way round, and its normal */
			w[1] = 3 * t + 2;
			w[2] = 3 * t + 1;
			for (uint32_t k = 0; k < 3; ++k)
				wrf32(me->normals + 12 * t + 4 * k,
				      -rdf32(me->normals + 12 * t + 4 * k));
		}
		w[3] = t;
		for (uint32_t i = 0; i < 4; ++i)
			wr16(me->tris + 8 * t + 2 * i,
			     (uint16_t)(w[i] | rn(2) << 15 |
					(i == 1 || i == 2 ?
						 rn(3) ? 0 : 0x4000u :
						 0)));
	}
}

enum { PLACES = 48 };
static struct {
	struct mesh me;
	uint32_t at;
	double m[16];
} g_pl[PLACES];
static unsigned int g_npl;
static int g_cells;

static void put_place(uint32_t at, unsigned int i, double x, double z)
{
	const double step[3] = { x, rd_(-3, 3), z };
	const double none[3] = { 0, 0, 0 };
	const double back[3] = { -step[0], -step[1], -step[2] };
	const double yaw = rn(2) ? 0 : rd_(-3.14, 3.14);
	const double pitch = rn(3) ? 0 : rd_(-1.5, 1.5);
	const double scale = rn(3) ? 1 : rd_(0.4, 2.5);
	double inv[16], a[16], b[16];

	turn(g_pl[i].m, yaw, pitch, step);
	for (int k = 0; k < 12; ++k)
		g_pl[i].m[k] *= scale;
	/* The turn's transpose undoes it. */
	turn(a, yaw, pitch, none);
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c)
			b[4 * c + r] =
				a[4 * r + c] * (r < 3 && c < 3 ? 1 / scale : 1);
	turn(a, 0, 0, back);
	mul(a, b, inv);
	put_mat(at, g_pl[i].m);
	put_mat(at + 0x40, inv);
	for (uint32_t r = 0; r < 3; ++r)
		for (uint32_t c = 0; c < 3; ++c)
			wrf32(at + 0x80 + 12 * r + 4 * c,
			      (float)(g_pl[i].m[4 * r + c] / scale));
	for (uint32_t k = 0xa4; k < 0xb4; k += 4)
		wr32(at + k, (uint32_t)rng());
	wrf32(at + 0xb4, rn(8) ? -40.0f : (float)rd_(-8, 8));
	wrf32(at + 0xb8, rn(8) ? 40.0f : (float)rd_(-8, 8));
	wr32(at + 0xbc, rn(10));
	g_pl[i].at = at;
}

/* The game frees the scene's memory, or a block beside it. */
static void free_block(int scene)
{
	const uint32_t head = scene ? SCENE - 0x20 : SCENE - 0x40;
	Guest g;

	wr32(head + 4, 1);
	wr32(head + 8, scene ? SCENE + SCENE_N : SCENE - 0x20);
	memset(&g, 0, sizeof(g));
	g.esp = STACK + 0x100;
	wr32(g.esp + 4, head);
	if (rt_hook_heap_free)
		rt_hook_heap_free(&g);
}

/* The blocks of doors, and the ends of chains cut short. */
enum { DOORS = 256, CUTS = 8 };
static uint32_t g_door[DOORS], g_cut[CUTS][2];
static unsigned int g_ndoor, g_doors, g_ncut;

/*
 * A grid whose cells share a few placed meshes. A third of them belong to
 * doors, whose blocks do not share with the map's own.
 */
static void make_map(int cells, unsigned int places, unsigned int tris)
{
	/* The same places in memory for each map, as after a real free. */
	const unsigned int most = tris ? places : 3;
	const int sparse = !tris && rn(3) < (mapfast_get() > 1 ? 2u : 1u);
	uint32_t grid, blocks;

	free_block(1);
	clear_scene();
	grid = take((uint32_t)(4 * cells * cells));
	blocks = take((uint32_t)(cells * cells) * 3 * (8 * most + 8));
	g_cells = cells;
	g_npl = places;
	g_doors = tris ? 0 : places / 3;
	g_ndoor = g_ncut = 0;
	for (unsigned int i = 0; i < places; ++i) {
		make_mesh(&g_pl[i].me, tris ? tris : 1 + rn(12), 6);
		put_place(take(0xc0), i, rd_(-2.0 * cells, 2.0 * cells),
			  rd_(-2.0 * cells, 2.0 * cells));
	}
	wr32(MAP + 4, rn(10));
	wrf32(MAP + 0x40, 2.0f * (float)cells);
	wrf32(MAP + 0x44, 2.0f * (float)cells);
	wr32(MAP + 0x48, (uint32_t)cells);
	wr32(MAP + 0x4c, (uint32_t)cells);
	wr32(MAP + 0x60, grid);
	wr8(MAP + 0x34139, (uint8_t)!rn(3));
	wr8(MAP + 0x3413a, (uint8_t)!rn(3));
	for (int c = 0; c < cells * cells; ++c) {
		uint32_t link = grid + 4 * (uint32_t)c;

		for (unsigned int b = tris   ? 1 :
				      sparse ? !rn(8) :
					       rn(4);
		     b; --b) {
			const unsigned int n = tris ? places : rn(4);
			const uint32_t at = blocks + (3 * (uint32_t)c + b - 1) *
							     (8 * most + 8);
			const int door = g_doors && !rn(3);

			wr32(link, at);
			wr32(at, n | (tris || rn(8) ? 0 : 0x2000u) |
					 (door ? 0x800u : 0) |
					 (uint32_t)rn(2) << 12 |
					 (uint32_t)rn(2) << 14);
			if (door && g_ndoor < DOORS)
				g_door[g_ndoor++] = at;
			for (unsigned int i = 0; i < n; ++i) {
				const unsigned int p =
					tris ? i :
					door ? places - 1 - rn(g_doors) :
					       rn(places - g_doors);

				wr32(at + 4 + 8 * i, g_pl[p].at);
				wr32(at + 8 + 8 * i,
				     tris || rn(12) ? g_pl[p].me.at : 0);
			}
			link = at + 4 + 8 * n;
		}
	}
}

/* What the game does to a map in use. */
static void stir(void)
{
	const unsigned int way = rn(9);

	if (way < 2 && g_ndoor) { /* a door opens or closes */
		const uint32_t at = g_door[rn(g_ndoor)];

		wr32(at, rd32(at) ^ 0x2000u);
	} else if (way == 2 && g_doors) { /* a door moves */
		const unsigned int p = g_npl - 1 - rn(g_doors);

		put_place(g_pl[p].at, p, rd_(-2.0 * g_cells, 2.0 * g_cells),
			  rd_(-2.0 * g_cells, 2.0 * g_cells));
	} else if (way < 8 && rn(2) && g_ncut) { /* a map part comes back */
		--g_ncut;
		wr32(g_cut[g_ncut][0], g_cut[g_ncut][1]);
	} else if (way < 8 && g_ncut < CUTS) { /* and goes */
		uint32_t link, at;
		int tries = 20;

		do {
			link = rd32(MAP + 0x60) +
			       4 * rn((unsigned int)(g_cells * g_cells));
			at = rd32(link);
		} while (!at && --tries);

		while (at && rn(2)) {
			link = at + 4 + 8 * (rd32(at) & 0x7ffu);
			at = rd32(link);
		}
		if (at) {
			g_cut[g_ncut][0] = link;
			g_cut[g_ncut++][1] = at;
			wr32(link, 0);
		}
	} else if (way == 8) { /* another area is skipped */
		wr32(MAP + 4, rd32(g_pl[rn(g_npl)].at + 0xbc));
	}
	free_block(0);
}

/* A point of a triangle of the scene, in the world. */
static void aim(double *to, unsigned int p, unsigned int t, double u, double v)
{
	double q[3] = { 0, 0, 0 };
	const double k[3] = { 1 - u - v, u, v };

	for (uint32_t i = 0; i < 3; ++i)
		for (uint32_t c = 0; c < 3; ++c)
			q[c] += k[i] * rdf32(g_pl[p].me.points + 36 * t +
					     12 * i + 4 * c);
	for (int c = 0; c < 3; ++c)
		to[c] = q[0] * g_pl[p].m[c] + q[1] * g_pl[p].m[4 + c] +
			q[2] * g_pl[p].m[8 + c] + g_pl[p].m[12 + c];
}

/* A share of an edge: a corner, the inside, or where the game's test turns. */
static double share(void)
{
	static const double at[] = { 0, 0, 0, 1, 0.5, 0.25, 0.3, 1e-7, -1e-7 };

	if (!rn(3))
		return -pow(10, rd_(-6, -3));
	return at[rn(ARRAY_SIZE(at))];
}

static int g_along; /* lines along a plane alone */
static int g_aimed; /* lines through a triangle alone */

static void make_line(int plain)
{
	const unsigned int p = rn(g_npl), t = rn(g_pl[p].me.n);
	const unsigned int way = plain	 ? 0 :
				 g_along ? 9 :
				 g_aimed ? 5 + rn(2) :
					   rn(10);
	const double wide = 2.0 * g_cells + (plain ? -1 : 1);
	double a[3], b[3], c[3];

	aim(c, p, t, share(), share());
	if (way < 3) {
		a[0] = rd_(-wide, wide);
		a[1] = rd_(-6, 6);
		a[2] = rd_(-wide, wide);
		b[0] = a[0];
		b[1] = plain ? a[1] + 40 : a[1] + rd_(-40, 40);
		b[2] = a[2];
	} else if (way < 5) {
		for (int i = 0; i < 3; ++i) {
			a[i] = rd_(-10, 10);
			b[i] = rd_(-10, 10);
		}
	} else if (way < 7) { /* through c */
		const double s = rd_(0, 4), e = rd_(0, 4);

		for (int i = 0; i < 3; ++i) {
			const double d = way == 5 ? i == 1 : rd_(-1, 1);

			a[i] = c[i] - s * d;
			b[i] = c[i] + e * d;
		}
	} else if (way < 9) { /* one end on the triangle */
		for (int i = 0; i < 3; ++i) {
			const double d = c[i] + rd_(-5, 5);

			a[i] = way == 7 ? c[i] : d;
			b[i] = way == 7 ? d : c[i];
		}
	} else { /* along its plane */
		aim(a, p, t, rd_(-1, 1), rd_(-1, 1));
		aim(b, p, t, rd_(-1, 2), rd_(-1, 2));
	}
	for (uint32_t i = 0; i < 3; ++i) {
		wrf32(POINTS + 4 * i, (float)a[i]);
		wrf32(POINTS + 0x10 + 4 * i, (float)b[i]);
	}
}

static void enter_line(Guest *g)
{
	uint32_t out = POINTS + 0x20;

	if (!rn(8))
		out = POINTS + (rn(2) ? 0x10 : 0);
	enter(g, MAP, POINTS, POINTS + 0x10, out);
	/* What an earlier call left where f_10168a00 keeps its flag. */
	wr8(ESP0 - 0xb5, (uint8_t)(rn(3) ? 0 : rn(256)));
	g_mode = !rn(4);
	g_rent = !rn(4);
	g_actors = rn(4);
	wr32(0x1062e42cu + RD, rn(5) ? 0x00abcdef : 0);
}

/* At level 2 most lines come again, and the map is used for longer. */
static void case_line(Guest *g)
{
	const int again = mapfast_get() > 1;

	if (!g_npl || !rn(again ? 60 : 20))
		make_map(3 + (int)rn(5), 2 + rn(12), 0);
	g_aimed = again && rn(3);
	if (!again || !rn(4))
		make_line(0);
	else if (!rn(8)) /* the same start, another end */
		wrf32(POINTS + 0x14, (float)rd_(-20, 20));
	if (again && !rn(4))
		stir();
	if (!rn(60))
		wr32(POINTS + 4 * rn(7), odd_word());
	enter_line(g);
}

/* ---- the comparison ---- */

struct state {
	Guest g;
	unsigned char *map, *scene, *stack, *points;
	unsigned int nev;
	struct event ev[EVENTS];
};
static struct state g_in, g_game, g_native;

static void state_new(struct state *s)
{
	s->map = malloc(MAP_N);
	s->scene = malloc(SCENE_N);
	s->stack = malloc(ESP0 + STACK_ABOVE - STACK);
	s->points = malloc(POINTS_N);
}

static void state_get(struct state *s, const Guest *g)
{
	s->g = *g;
	memcpy(s->map, rt_guest_base + MAP, MAP_N);
	memcpy(s->scene, rt_guest_base + SCENE, g_top - SCENE);
	memcpy(s->stack, rt_guest_base + STACK, ESP0 + STACK_ABOVE - STACK);
	memcpy(s->points, rt_guest_base + POINTS, POINTS_N);
	s->nev = g_nev;
	memcpy(s->ev, g_ev,
	       sizeof(g_ev[0]) * (g_nev < EVENTS ? g_nev : EVENTS));
}

static void state_put(const struct state *s, Guest *g)
{
	*g = s->g;
	memcpy(rt_guest_base + MAP, s->map, MAP_N);
	memcpy(rt_guest_base + SCENE, s->scene, g_top - SCENE);
	memcpy(rt_guest_base + STACK, s->stack, ESP0 + STACK_ABOVE - STACK);
	memcpy(rt_guest_base + POINTS, s->points, POINTS_N);
	g_nev = 0;
}

static uint32_t word(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	       (uint32_t)p[3] << 24;
}

static int is_nan(uint32_t w)
{
	return (w & 0x7fffffffu) > 0x7f800000u;
}

/* The first word that differs, two NaNs being equal; n when none does. */
static uint32_t differs(const unsigned char *a, const unsigned char *b,
			uint32_t n)
{
	if (!memcmp(a, b, n))
		return n;
	for (uint32_t i = 0; i < n; i += 4)
		if (word(a + i) != word(b + i) &&
		    !(is_nan(word(a + i)) && is_nan(word(b + i))))
			return i;
	return n;
}

/* Counts a check; a and b are what the two gave. */
static void want(int ok, const char *what, uint32_t at, uint32_t a, uint32_t b)
{
	if (!ok)
		fail("%s %ld: %s+%x: game %08x, native %08x", k_name[g_kind],
		     g_case, what, at, a, b);
}

static void same_bytes(const unsigned char *a, const unsigned char *b,
		       uint32_t n, const char *what)
{
	const uint32_t at = differs(a, b, n);

	if (at != n)
		want(0, what, at, word(a + at), word(b + at));
}

static void compare(void)
{
	const Guest *a = &g_game.g, *b = &g_native.g;
	const uint32_t above = ESP0 + 16 - STACK;
	const uint32_t all = g_kind == K_BOX ? ~0u : 0xffu;
	const unsigned int calls = g_game.nev;

	g_checks++;
	if (g_kind != K_TREE)
		want(!((a->eax ^ b->eax) & all), "eax", 0, a->eax, b->eax);
	want(a->esp == ESP0 + 4 + 4 * k_args[g_kind], "the game's esp", 0,
	     a->esp, b->esp);
	want(a->esp == b->esp, "esp", 0, a->esp, b->esp);
	want(a->ebx == b->ebx, "ebx", 0, a->ebx, b->ebx);
	want(a->ebp == b->ebp, "ebp", 0, a->ebp, b->ebp);
	want(a->esi == b->esi, "esi", 0, a->esi, b->esi);
	want(a->edi == b->edi, "edi", 0, a->edi, b->edi);
	want(a->top == b->top, "x87 top", 0, a->top, b->top);
	want(a->fcw == b->fcw, "x87 control", 0, a->fcw, b->fcw);
	same_bytes(g_game.map, g_native.map, MAP_N, "map");
	same_bytes(g_game.scene, g_native.scene, g_top - SCENE, "scene");
	same_bytes(g_game.points, g_native.points, POINTS_N, "points");
	same_bytes(g_game.stack + above, g_native.stack + above,
		   STACK_ABOVE - 16, "stack");
	want(calls == g_native.nev && calls <= EVENTS, "calls", 0, calls,
	     g_native.nev);
	for (unsigned int i = 0; i < calls && i < EVENTS; ++i)
		if (memcmp(&g_game.ev[i], &g_native.ev[i],
			   sizeof(struct event)))
			want(0, "call", i, g_game.ev[i].id, g_native.ev[i].id);
}

static const GuestFn *orig_of(int kind)
{
	static const GuestFn *const at[K_COUNT] = {
		&rt_orig_map_box,	&rt_orig_map_tree,
		&rt_orig_map_ray_face,	&rt_orig_map_ray_state,
		&rt_orig_map_ray,	&rt_orig_map_ray_near,
		&rt_orig_map_ray_ground
	};

	return at[kind];
}

/* A call both ways. Memory is left as the native code left it. */
static void both(Guest *g)
{
	const uint64_t seed = rng() | 1;

	g_nev = 0;
	state_get(&g_in, g);
	g_stub = seed;
	(*orig_of(g_kind))(g);
	state_get(&g_game, g);
	state_put(&g_in, g);
	g_stub = seed;
	(*k_fn[g_kind])(g);
	state_get(&g_native, g);
	compare();
}

/* One case. */
static void one(void)
{
	Guest g;

	if (g_kind == K_BOX)
		case_box(&g);
	else if (g_kind == K_TREE)
		case_tree(&g);
	else
		case_line(&g);
	if (!rn(8))
		mapfast_frame();
	both(&g);
	/* The scene is used again: as it was. */
	state_put(&g_in, &g);
}

struct seen {
	long yes, calls;
};

/* kind K_COUNT: the line tests, a few cases of one and then another. */
static struct seen run(int kind, long cases)
{
	struct seen s = { 0, 0 };

	g_npl = 0;
	if (kind == K_BOX) {
		clear_scene();
		g_top = SCENE + 0x100;
	}
	for (long n = 0; n < cases; ++n) {
		if (kind < K_COUNT)
			g_kind = kind;
		else if (!n || !rn(8))
			g_kind = K_FACE + (int)rn(K_COUNT - K_FACE);
		g_case = n;
		one();
		s.yes += (g_game.g.eax & 0xff) != 0;
		s.calls += g_game.nev;
	}
	return s;
}

/* ---- a crowd in a town ---- */

enum {
	MEN = 15,
	TOWN = 24, /* cells a side */
	ZONE = 0x02000000,
	ZONE_N = 0x00400000,
	ZONE_WORDS = 11,
};

/*
 * A real map, when one is given: the words below, then its memory as the game
 * has it once loaded, for the address ZONE. All little-endian.
 */
enum {
	Z_MAGIC, /* "COL1" */
	Z_BASE,
	Z_SIZE,
	Z_ORIGIN_X,
	Z_ORIGIN_Z,
	Z_CELLS_X,
	Z_CELLS_Z,
	Z_CELLS,
	Z_WIDE_GROUND,
	Z_WIDE_NEAR,
};
static uint32_t g_zone[ZONE_WORDS];

static uint32_t zone_sum(void)
{
	uint32_t sum = 0;

	for (uint32_t i = 0; i < g_zone[Z_SIZE]; i += 4)
		sum = sum * 31 + rd32(ZONE + i);
	return sum;
}

static void read_zone(const char *path)
{
	unsigned char head[4 * ZONE_WORDS];
	FILE *f = fopen(path, "rb");
	int ok = f && fread(head, sizeof(head), 1, f) == 1;

	for (int i = 0; ok && i < ZONE_WORDS; ++i)
		g_zone[i] = word(head + 4 * i);
	ok = ok && g_zone[Z_MAGIC] == 0x314c4f43u && g_zone[Z_BASE] == ZONE &&
	     g_zone[Z_SIZE] <= ZONE_N &&
	     fread(rt_guest_base + ZONE, g_zone[Z_SIZE], 1, f) == 1;
	if (f)
		fclose(f);
	if (!ok) {
		fprintf(stderr, "%s is not a map\n", path);
		exit(2);
	}
}

static double town_height(double x, double z)
{
	return 1.5 * sin(0.2 * x) + cos(0.15 * z);
}

/* A placed mesh of n triangles given in the world, for the pair at to. */
static void put_mesh(uint32_t to, double (*p)[3][3], unsigned int n, double x,
		     double z)
{
	const uint32_t pl = take(0xc0), at = take(0x10);
	const uint32_t points = take(36 * n), normals = take(12 * n);
	const uint32_t tris = take(8 * n);

	put_place(pl, 0, x, z);
	wrf32(pl + 0xb4, -40.0f);
	wrf32(pl + 0xb8, 40.0f);
	wr32(pl + 0xbc, 0);
	wr32(to, pl);
	wr32(to + 4, at);
	wr32(at, points);
	wr32(at + 4, normals);
	wr32(at + 8, tris);
	wr16(at + 0xc, (uint16_t)n);
	wr16(at + 0xe, 0);
	for (uint32_t t = 0; t < n; ++t) {
		double q[3][3], e[2][3], c[3], len = 0;

		for (uint32_t i = 0; i < 3; ++i)
			for (uint32_t k = 0; k < 3; ++k) {
				double v = rdf32(pl + 0x70 + 4 * k);

				for (uint32_t r = 0; r < 3; ++r)
					v += p[t][i][r] *
					     rdf32(pl + 0x40 + 16 * r + 4 * k);
				q[i][k] = (float)v;
				wrf32(points + 36 * t + 12 * i + 4 * k,
				      (float)v);
			}
		for (int k = 0; k < 3; ++k) {
			e[0][k] = q[1][k] - q[0][k];
			e[1][k] = q[2][k] - q[0][k];
		}
		for (int k = 0; k < 3; ++k) {
			c[k] = e[0][(k + 1) % 3] * e[1][(k + 2) % 3] -
			       e[0][(k + 2) % 3] * e[1][(k + 1) % 3];
			len += c[k] * c[k];
		}
		for (uint32_t k = 0; k < 3; ++k)
			wrf32(normals + 12 * t + 4 * k,
			      (float)(-c[k] / sqrt(len)));
		for (uint32_t i = 0; i < 4; ++i)
			wr16(tris + 8 * t + 2 * i,
			     (uint16_t)(i < 3 ? 3 * t + i : t));
	}
}

/* Uneven ground, and in some cells a wall or a heap of things on it. */
static void make_town(void)
{
	uint32_t grid;

	free_block(1);
	clear_scene();
	g_npl = 0;
	grid = take(4 * TOWN * TOWN);
	wr32(MAP + 4, ~0u);
	wrf32(MAP + 0x40, 2.0f * TOWN);
	wrf32(MAP + 0x44, 2.0f * TOWN);
	wr32(MAP + 0x48, TOWN);
	wr32(MAP + 0x4c, TOWN);
	wr32(MAP + 0x60, grid);
	wr8(MAP + 0x34139, 1);
	wr8(MAP + 0x3413a, 0);
	for (int c = 0; c < TOWN * TOWN; ++c) {
		const double x = 4.0 * (c % TOWN) - 2.0 * TOWN;
		const double z = 4.0 * (int)(c / TOWN) - 2.0 * TOWN;
		const unsigned int things = rn(3) ? 0 : 2 + rn(14);
		const uint32_t at = take(4 + 16 + 4);
		double p[16][3][3];

		wr32(grid + 4 * (uint32_t)c, at);
		wr32(at, things ? 2 : 1);
		for (unsigned int t = 0; t < 8; ++t) {
			const double u = x + 2 * (t >> 1 & 1);
			const double v = z + 2 * (t >> 2);
			const double s = t & 1 ? -2 : 2;

			for (int i = 0; i < 3; ++i) {
				p[t][i][0] =
					u + (t & 1 ? 2 : 0) + (i == 2 ? s : 0);
				p[t][i][2] =
					v + (t & 1 ? 2 : 0) + (i == 1 ? s : 0);
				p[t][i][1] =
					town_height(p[t][i][0], p[t][i][2]);
			}
		}
		put_mesh(at + 4, p, 8, x + 2, z + 2);
		if (!things)
			continue;
		for (unsigned int t = 0; t < things; ++t) {
			const double u = x + rd_(0, 4), v = z + rd_(0, 4);
			const double h = town_height(u, v);

			for (int i = 0; i < 3; ++i) {
				p[t][i][0] = u + rd_(-1, 1);
				p[t][i][1] = h - rd_(0, 3);
				p[t][i][2] = v + rd_(-1, 1);
			}
		}
		put_mesh(at + 12, p, things, x + 2, z + 2);
	}
}

/* Asks one line test. check: both ways. 1 and to[1] on a hit. */
static int ask(int kind, const double *a, const double *b, double *to,
	       int check)
{
	Guest g;

	for (uint32_t i = 0; i < 3; ++i) {
		wrf32(POINTS + 4 * i, (float)a[i]);
		wrf32(POINTS + 0x10 + 4 * i, (float)b[i]);
	}
	enter(&g, MAP, POINTS, POINTS + 0x10, POINTS + 0x20);
	wr8(ESP0 - 0xb5, 0);
	g_mode = 1;
	g_kind = kind;
	g_case++;
	g_nev = 0;
	if (check)
		both(&g);
	else
		(*k_fn[kind])(&g);
	if (!(g.eax & 0xff))
		return 0;
	if (to)
		to[1] = rdf32(POINTS + 0x24);
	return 1;
}

/* The game's line for the ground: from above the feet to 40 below them. */
static int ground(int kind, double *at, double above, int check)
{
	const double a[3] = { at[0], at[1] - above, at[2] };
	const double b[3] = { at[0], at[1] + 40, at[2] };

	return ask(kind, a, b, at, check);
}

struct man {
	double at[3], step[2];
};

/* A place with ground for all, and a way for each to go. */
static void gather(struct man *men)
{
	const uint32_t grid = rd32(MAP + 0x60), nx = rd32(MAP + 0x48);
	const uint32_t nz = rd32(MAP + 0x4c);
	const double ox = rdf32(MAP + 0x40), oz = rdf32(MAP + 0x44);

	for (;;) {
		const unsigned int x = rn(nx), z = rn(nz);
		double mid[3] = { 4.0 * x + 2 - ox, -38, 4.0 * z + 2 - oz };
		int n = 0;

		if (!rd32(grid + 4 * (nx * z + x)) ||
		    !ground(K_FACE, mid, 2, 0))
			continue;
		for (int tries = 0; n < MEN && tries < 200; ++tries) {
			const double turn_ = rd_(-3.14, 3.14);

			men[n].at[0] = mid[0] + rd_(-8, 8);
			men[n].at[1] = mid[1] - 2;
			men[n].at[2] = mid[2] + rd_(-8, 8);
			men[n].step[0] = 0.25 * cos(turn_);
			men[n].step[1] = 0.25 * sin(turn_);
			if (ground(K_FACE, men[n].at, 2, 0))
				++n;
		}
		if (n == MEN)
			return;
	}
}

static void ground_again(const struct man *m)
{
	double at[3];

	memcpy(at, m->at, sizeof(at));
	ground(K_FACE, at, 2, 1);
}

/*
 * The ground under a man goes, as with a map part, and comes back. Then his
 * area is skipped for once.
 */
static void lose_ground(const struct man *m)
{
	const uint32_t x = (uint32_t)((m->at[0] + rdf32(MAP + 0x40)) / 4);
	const uint32_t z = (uint32_t)((m->at[2] + rdf32(MAP + 0x44)) / 4);
	const uint32_t cell = rd32(MAP + 0x60) + 4 * (rd32(MAP + 0x48) * z + x);
	const uint32_t block = rd32(cell), area = rd32(MAP + 4);

	wr32(cell, 0);
	ground_again(m);
	wr32(cell, block);
	ground_again(m);
	if (!block)
		return;
	wr32(MAP + 4, rd32(rd32(block + 4) + 0xbc));
	ground_again(m);
	wr32(MAP + 4, area);
	ground_again(m);
}

/*
 * Each asks for the ground every frame. The first also stands for the player:
 * the tests of the map part, the camera and the feet.
 */
static long crowd(struct man *men, int walk, long frames, int check)
{
	const long was = g_case;

	for (long f = 0; f < frames; ++f) {
		double eye[3], back[3];

		mapfast_frame();
		for (int i = 0; i < MEN; ++i) {
			struct man *m = &men[i];

			if (walk && f % 64 == 63) {
				m->step[0] = -m->step[0];
				m->step[1] = -m->step[1];
			}
			if (walk) {
				m->at[0] += m->step[0];
				m->at[2] += m->step[1];
			}
			ground(K_FACE, m->at, 2, check);
		}
		memcpy(eye, men[0].at, sizeof(eye));
		ground(K_GROUND, eye, 0.5, check);
		ground(K_STATE, eye, 0.51, check);
		memcpy(eye, men[0].at, sizeof(eye));
		eye[1] -= 1.5;
		back[0] = eye[0] - 24 * men[0].step[0];
		back[1] = eye[1] - 2;
		back[2] = eye[2] - 24 * men[0].step[1];
		ask(K_RAY, eye, back, NULL, check);
	}
	return g_case - was;
}

/* The town, or the real map. */
static void enter_town(const char *zone)
{
	if (!zone) {
		make_town();
		return;
	}
	free_block(1);
	clear_scene();
	g_npl = 0;
	read_zone(zone);
	wr32(MAP + 4, ~0u);
	wr32(MAP + 0x40, g_zone[Z_ORIGIN_X]);
	wr32(MAP + 0x44, g_zone[Z_ORIGIN_Z]);
	wr32(MAP + 0x48, g_zone[Z_CELLS_X]);
	wr32(MAP + 0x4c, g_zone[Z_CELLS_Z]);
	wr32(MAP + 0x60, g_zone[Z_CELLS]);
	wr8(MAP + 0x34139, (uint8_t)g_zone[Z_WIDE_GROUND]);
	wr8(MAP + 0x3413a, (uint8_t)g_zone[Z_WIDE_NEAR]);
}

static void crowds(const char *zone, int places)
{
	struct man men[MEN];
	uint32_t sum;
	long n = 0;

	enter_town(zone);
	sum = zone ? zone_sum() : 0;
	g_case = 0;
	for (int i = 0; i < places; ++i) {
		gather(men);
		n += crowd(men, 0, 6, 1);
		for (int m = 0; m < MEN; ++m)
			lose_ground(&men[m]);
		n += crowd(men, 1, 70, 1);
	}
	if (zone && sum != zone_sum())
		fail("the map was written to");
	if (!g_quiet)
		printf("standing and walking in %s: %ld lines\n",
		       zone ? "the map" : "a town", n);
}

/* ---- the cost ---- */

static int level_of(const char *way)
{
	return !strcmp(way, "game") ? 0 : !strcmp(way, "native") ? 1 : 2;
}

static int crowd_cost(const char *way, const char *what, long frames,
		      const char *zone)
{
	struct man men[MEN];
	uint64_t t0;
	long n;

	mapfast_set(level_of(way));
	enter_town(zone);
	gather(men);
	t0 = rt_monotonic_ns();
	n = crowd(men, !strcmp(what, "walk"), frames, 0);
	printf("%ld lines, %.1f ns each\n", n,
	       (double)(rt_monotonic_ns() - t0) / (double)n);
	return 0;
}

static int bench(const char *way, const char *what, long n)
{
	int kind = 0;
	uint64_t t0;
	long yes = 0;
	struct {
		uint32_t w[16];
	} line[64];
	Guest g;

	while (kind < K_COUNT && strcmp(what, k_name[kind]))
		kind++;
	if (kind == K_COUNT)
		return 2;
	mapfast_set(level_of(way));
	clear_scene();
	if (kind == K_BOX) {
		double m[16];

		view_matrix(m);
		put_mat(SCENE, m);
		for (uint32_t i = 0; i < 64; ++i)
			box_values(SCENE + 0x40 + 0x60 * i);
	} else if (kind == K_TREE) {
		double m[16];

		view_matrix(m);
		put_mat(MAP + 0x38fdc, m);
		make_node(4, -200, -200, 400);
	} else {
		make_map(5, 8, 24);
		for (unsigned int i = 0; i < 64; ++i) {
			make_line(1);
			for (uint32_t k = 0; k < 16; ++k)
				line[i].w[k] = rd32(POINTS + 4 * k);
		}
		wr8(MAP + 0x34139, 0);
		wr8(MAP + 0x3413a, 0);
	}
	g_mode = 1;
	t0 = rt_monotonic_ns();
	for (long i = 0; i < n; ++i) {
		if (kind == K_BOX) {
			enter(&g, MAP, SCENE,
			      SCENE + 0x40 + 0x60 * (uint32_t)(i & 63), 0);
		} else if (kind == K_TREE) {
			wr32(MAP + 0x38d40, 0);
			enter(&g, MAP, 0, SCENE, 0);
		} else {
			for (uint32_t k = 0; k < 7; ++k)
				wr32(POINTS + 4 * k, line[i & 63].w[k]);
			enter(&g, MAP, POINTS, POINTS + 0x10, POINTS + 0x20);
			wr8(ESP0 - 0xb5, 0);
		}
		g_nev = 0;
		(*k_fn[kind])(&g);
		if (g.eax & 0xff)
			yes++;
	}
	printf("%.1f ns a call, %ld of %ld yes\n",
	       (double)(rt_monotonic_ns() - t0) / (double)n, yes, n);
	return 0;
}

int main(int argc, char **argv)
{
	static const long part[K_COUNT] = { 8, 1, 4, 4, 4, 2, 2 };
	const char *zone = argc > 2 ? argv[2] : NULL;
	long cases = 20000;

	if (argc > 1)
		cases = atol(argv[1]);

	rt_guest_base = calloc(ZONE + ZONE_N + 16, 1);
	rt_reloc_delta = 0u - 0x10000000u;
	/* The image's constants, which the translation reads. */
	wrf32(FFXI_MAP_RAY_EPS + RD, -0.0001f);
	wrf32(0x103275d8u + RD, 0.0f);
	wrf32(0x1032761cu + RD, 1.0f);
	wrf32(0x10327ce4u + RD, 0.25f);
	wrf32(0x103283f0u + RD, -1.0f);
	mapfast_setup();
	if (argc == 5 && !strcmp(argv[1], "--bench"))
		return bench(argv[2], argv[3], atol(argv[4]));
	if (argc >= 5 && !strcmp(argv[1], "--crowd"))
		return crowd_cost(argv[2], argv[3], atol(argv[4]), argv[5]);
	state_new(&g_in);
	state_new(&g_game);
	state_new(&g_native);

	if (mapfast_set(1)) {
		puts("no wraps in this build");
		return 1;
	}
	for (int k = 0; k < K_COUNT; ++k) {
		const struct seen s = run(k, cases * part[k]);

		printf("%s: %ld cases, %ld yes, %ld calls out\n", k_name[k],
		       cases * part[k], s.yes, s.calls);
	}
	g_along = 1;
	run(K_FACE, 8 * cases);
	printf("face: %ld lines along a triangle's plane\n", 8 * cases);
	g_along = 0;
	mapfast_set(2);
	if (mapfast_get() != 2)
		fail("level 2 cannot be had");
	for (int k = K_FACE; k <= K_COUNT; ++k)
		run(k, 4 * cases);
	printf("level 2: %ld lines, most of them repeated\n",
	       4 * cases * (K_COUNT + 1 - K_FACE));
	g_along = 1;
	run(K_COUNT, 4 * cases);
	g_along = 0;
	crowds(NULL, 1 + (int)(cases / 2000));
	if (zone)
		crowds(zone, 1 + (int)(cases / 500));
	/* The dry check runs both itself and must find nothing. */
	setenv("FFXI_MAPFAST", "2", 1);
	setenv("FFXI_MAPFAST_DRY", "1", 1);
	mapfast_setup();
	for (int k = 0; k < K_COUNT; ++k)
		if (k != K_RAY)
			run(k, cases / 4);
	printf("dry: %u compared, %u different\n", mapfast_dry_calls(),
	       mapfast_dry_bad());
	if (!mapfast_dry_calls() || mapfast_dry_bad())
		fail("dry: the check failed");
#if defined(MAPFAST_MUTATE)
	setenv("FFXI_MAPFAST_DRY", "0", 1);
	setenv("FFXI_MAPFAST", "1", 1);
	mapfast_setup();
	for (mapfast_mut = 1; mapfast_mut <= 12; ++mapfast_mut) {
		static const int in[] = { K_BOX,   K_FACE,  K_FACE,  K_TREE,
					  K_RAY,   K_FACE,  K_COUNT, K_COUNT,
					  K_COUNT, K_COUNT, K_COUNT, K_COUNT };
		const int kind = in[mapfast_mut - 1];
		const long was = g_fail;

		mapfast_set(mapfast_mut > 6 ? 2 : 1);
		g_quiet = 1;
		g_along = mapfast_mut == 6;
		/* Few lines come that close to a plane. */
		if (mapfast_mut == 10 || mapfast_mut == 12)
			crowds(NULL, 8);
		else if (kind == K_COUNT && cases > 5000)
			run(kind, 80000);
		else if (kind == K_COUNT)
			run(kind, 16 * cases);
		else if (g_along)
			run(kind, 8 * cases * part[kind]);
		else
			run(kind, cases * part[kind]);
		g_quiet = 0;
		printf("fault %d: %ld caught\n", mapfast_mut, g_fail - was);
		if (g_fail == was)
			fail("fault %d not caught", mapfast_mut);
		else
			g_fail = was;
	}
#endif
	if (g_fail)
		printf("mapfast-test: %ld FAILURES in %ld checks\n", g_fail,
		       g_checks);
	else
		printf("mapfast-test: %ld checks passed\n", g_checks);
	return g_fail != 0;
}
