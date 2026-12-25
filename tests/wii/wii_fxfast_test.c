/*
 * host/fxfast.c against the game's own functions as the translation has
 * them. Both start from the same guest memory. Then the memory, registers,
 * x87 top and the calls to the stand-ins must match. Two NaNs are equal.
 * Usage: wii_fxfast_test <FFXiMain.unpacked.dll> [cases] [function] [side]
 * A side is game, native, lean (level 2) or none. It runs that side alone
 * on a usual list, checks nothing, and leaves the speed to an instruction
 * counter.
 */
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "fxfast.h"
#include "guest.h"
#include "runtime.h"
#include "wii_fxfast_test.h"

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

enum {
	HEAP = 0x11000000,
	SYS = HEAP,
	MATHO = HEAP + 0x1000,
	VIEW = HEAP + 0x2000,
	LIST = HEAP + 0x2200,
	BUCKETS = HEAP + 0x2400,
	VTX = HEAP + 0x3000,
	KEYS = HEAP + 0x5000,
	GENS = HEAP + 0x6000, /* four of 0x800, lists included */
	ELEM = HEAP + 0x8000,
	VT = HEAP + 0x9000,
	HEAP_N = 0xa000,
	STACK = HEAP + 0x10000,
	STACK_N = 0x4000,
	ESP0 = STACK + 0x3000,
	DATA = 0x1034d000,
	DATA_N = 0x678000,
	FAKE = 0x7f000000,
};

static uint64_t rng_s = 0x9e3779b97f4a7c15ull, stub_s;
static uint32_t step_of(uint64_t *s)
{
	*s ^= *s << 13;
	*s ^= *s >> 7;
	*s ^= *s << 17;
	return (uint32_t)(*s >> 32);
}
static uint32_t rn(uint32_t n)
{
	return step_of(&rng_s) % n;
}
static uint32_t sn(uint32_t n)
{
	return step_of(&stub_s) % n;
}

static const char *g_who = "setup"; /* the side that runs */
static uint32_t g_log[4096], g_nlog;
static void note(uint32_t v)
{
	if (g_nlog < 4096)
		g_log[g_nlog] = v;
	g_nlog++;
}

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
	printf("fatal %08x %s, %s\n", a, t, g_who);
	fflush(stdout);
	_exit(2);
}
uint64_t rt_monotonic_ns(void)
{
	return 0;
}
GuestFn rt_lookup_any(uint32_t a)
{
	unsigned int lo = 0, hi = fx_fn_count;

	while (lo < hi) {
		const unsigned int m = (lo + hi) / 2;

		if (fx_fns[m].a == a)
			return fx_fns[m].f;
		if (fx_fns[m].a < a)
			lo = m + 1;
		else
			hi = m;
	}
	return NULL;
}

/* A stand-in: logs itself, this and n arguments, then pops them. */
static void stand(Guest *g, uint32_t id, unsigned int n, int pops)
{
	note(id);
	note(g->ecx);
	for (unsigned int i = 0; i < n; i++)
		note(rt_arg(g, i));
	g->eax = sn(4);
	g->esp += 4 + (pops ? n * 4 : 0);
}
#define STAND(a, n, pops)                    \
	void f_##a(Guest *g)                 \
	{                                    \
		stand(g, 0x##a##u, n, pops); \
	}
STAND(10073930, 1, 1)
STAND(10043e20, 1, 1)
STAND(10043fb0, 0, 0)
STAND(10043d50, 5, 1)
STAND(103112c6, 0, 0)
STAND(100536a0, 1, 1)
STAND(10053c70, 0, 0)
STAND(10053a90, 2, 1)
#define RARE(a)                                                \
	void f_##a(Guest *g)                                   \
	{                                                      \
		rt_fatal(g, 0x##a##u, "a rare code's helper"); \
	}
RARE(10014e10)
RARE(100219b0)
RARE(10191f80)
RARE(100add60)
RARE(1018a8e0)
RARE(1018a7f0)
RARE(1018a510)
RARE(1018a2f0)
RARE(1018a4c0)
RARE(1002c700)
RARE(10063a40)
RARE(1003c5e0)
RARE(1004e440)
void f_10002d80(Guest *g)
{
	note(0x10002d80);
	fpush(g, sn(2) ? 1.0 : 0.3f);
	g->esp += 4;
}
/* The maker of an element, which can stop its generator. */
void f_1004e6e0(Guest *g)
{
	const uint32_t gen = g->ecx;

	stand(g, 0x1004e6e0, 1, 1);
	if (!sn(6))
		wr32(gen + 0xd8, rd32(gen + 0xd8) & ~0x800u);
}
void f_1004e530(Guest *g)
{
	const uint32_t el = rt_arg(g, 0);

	stand(g, 0x1004e530, 1, 1);
	if (sn(2))
		wr32(el + 0x110, rd32(el + 0x114));
}
void f_1018a020(Guest *g)
{
	stand(g, 0x1018a020, 1, 1);
	fpush(g, sn(300));
}
void f_1004a680(Guest *g)
{
	for (uint32_t i = 0; i < 16; i++)
		note(rd32(rt_arg(g, 0) + i * 4));
	g->ecx = 0;
	stand(g, 0x1004a680, 4, 0);
}
void f_10043f40(Guest *g)
{
	stand(g, 0x10043f40, 0, 0);
	g->eax = VTX;
}
/* The elements' own methods, by slot. */
void rt_call_indirect(Guest *g, uint32_t t)
{
	GuestFn f;

	if (t >= FAKE) {
		const uint32_t slot = t - FAKE;

		if (slot == 0x44) {
			stand(g, t, 0, 0);
			fpush(g, sn(3) ? (double)sn(60) - 1 : 0);
		} else {
			stand(g, t, slot != 0x40, 1);
		}
		return;
	}
	f = rt_lookup_any(t);
	if (!f)
		rt_fatal(g, t, "no such function");
	f(g);
}

static float val(void)
{
	static const float p[] = { 0,	  1,   -1,  0.5f, 0.25f, 2,   3.2f,
				   -3.2f, 100, -40, 0.1f, 7.3f,	 255, 0.003f };
	const uint32_t k = rn(200);

	if (k == 0)
		return NAN;
	if (k == 1)
		return INFINITY;
	if (k < 60)
		return p[rn(14)];
	return (float)((int32_t)rn(20001) - 10000) / (float)(1 + rn(3000));
}
static void fill(uint32_t a, uint32_t n)
{
	for (uint32_t i = 0; i < n; i += 4)
		wrf32(a + i, val());
}
static uint32_t curve(void)
{
	return KEYS + 0x800 + rn(8) * 4;
}
static uint32_t gen_at(uint32_t i)
{
	return GENS + i * 0x800;
}

static void make_elem(void)
{
	static const uint32_t bits[] = {
		1u << 0, 1u << 1,  1u << 2,  1u << 3,  1u << 6,	 1u << 7,
		1u << 9, 1u << 17, 1u << 18, 1u << 22, 1u << 27, 1u << 29
	};
	uint32_t st = 0;

	fill(ELEM, 0x400);
	wr32(ELEM, VT);
	for (uint32_t i = 0; i < 0x60; i += 4)
		wr32(VT + i, FAKE + i);
	if (rn(4)) {
		wr32(VT + 0x40, 0x100448d0);
		wr32(VT + 0x44, 0x10045b10);
	}
	for (uint32_t i = 0; i < 12; i++)
		st |= rn(3) ? 0 : bits[i];
	wr32(ELEM + 0x10c, st);
	wr32(ELEM + 0xfc, rn(20) ? GENS + 0x7f0 : 0);
	wr32(ELEM + 0x100, rn(4) ? 0 : GENS + 0xff0);
	wr32(ELEM + 0x108, rn(4) ? 0 : KEYS + 0x900);
	wr32(ELEM + 0x164, rn(3) ? GENS + 0x17f0 : 0);
	wrf32(ELEM + 0x114, rn(8) ? (float)(20 + rn(200)) : 0);
	wrf32(ELEM + 0x110, rn(6) ? (float)(4 + rn(16)) : rn(2) ? 1.5f : 999);
	wrf32(ELEM + 0x118, (float)rn(9) - 2);
	wrf32(ELEM + 0x11c, (float)rn(4) / 2);
	wrf32(ELEM + 0x138, rn(5) ? 1.0f : 0.0f);
	wr16(ELEM + 0x176, 0x1e0);
	wr8(ELEM + 0x179, !rn(8));
	wr8(ELEM + 0x187, rn(2));
	wr32(ELEM + 0x34 + 0x14, !rn(8));
	/* Work slots: a curve, flags and a first value, or three speeds. */
	for (uint32_t i = 0; i < 16; i++) {
		const uint32_t w = ELEM + 0x1e0 + i * 16;

		if (i & 1) {
			wr32(w, rn(8) ? curve() : 0);
			wr32(w + 4, rn(2) | rn(2) << 4 | rn(6) << 5);
			wrf32(w + 8, (float)rn(100) / 25);
		}
	}
	/* Codes 0x44 and 0x6a write through the third word. */
	wr32(ELEM + 0x1e0 + 15 * 16 + 8, rn(3) ? KEYS + 0x980 : 0);
}

static uint64_t g_seen[2]; /* the codes the element lists held */

static void make_gen(uint32_t i)
{
	static const uint32_t init[] = { 1, 2, 8, 0x1f, 0x11 };
	const uint32_t inits = rn(4) ? 5 : 1 + rn(5);
	static const uint32_t speeds[] = { 2,	 3,    5,    6,	   8,
					   9,	 0xb,  0xc,  0x26, 0x29,
					   0x2a, 0x2b, 0x2c, 0x2f };
	const uint32_t gen = gen_at(i);
	uint32_t p = gen + 0x100;

	fill(gen, 0x7f0);
	wr32(gen + 0x7f0, gen);
	wr32(gen + 0x18, rn(2) << 18 | (rn(4) ? 0 : 1 + rn(3)));
	wr32(gen + 0x14, KEYS);
	wr32(gen + 0x34, rn(0x20) | (rn(3) ? 0 : rn(16)) << 24);
	wr32(gen + 0x9c, !rn(5));
	wr32(gen + 0xa0, rn(2) ? KEYS + 0x800 : 0);
	wr32(gen + 0xa4, rn(2) ? KEYS + 0xa00 : 0);
	wrf32(gen + 0xd0, rn(4) ? (float)(50 + rn(200)) : 0);
	wrf32(gen + 0xc8, (float)rn(260));
	wrf32(gen + 0xcc, (float)rn(12) - 6);
	wr32(gen + 0xd4, rn(4) | rn(5) << 16);
	wr32(gen + 0xd8, rn(rn(3) ? 5 : 40) | (rn(3) ? 0 : 0x200) |
				 (rn(4) ? 0 : 0x400) | rn(2) << 11 |
				 (rn(6) ? 0 : 1u << 29));
	wr32(gen + 0xdc, (rn(12) ? 0 : 1) | rn(4) << 16 | rn(2) << 24 |
				 (rn(8) ? 0 : 1u << 23));
	wr32(gen + 0xe4, p);
	for (uint32_t k = 0; k < inits; k++, p += 0x24) {
		wr32(p, init[k] | 9u << 8);
		if (!k)
			wr32(p + 0x20, (rn(3) ? 30u : 0u) << 16);
	}
	wr32(p, 0);
	p = gen + 0x240;
	wr32(gen + 0xe0, rn(8) ? p : 0);
	for (uint32_t k = rn(5); k--; p += 0x1c) {
		wr32(p, (4 + rn(20)) | 7u << 8);
		wr32(p + 4, rn(8) ? curve() : 0);
		wr32(p + 0xc, rn(2));
		if ((rd8(p)) == 0x0a) {
			wrf32(p + 4, (float)rn(3) * 40);
			wrf32(p + 8, (float)rn(20));
		}
	}
	wr32(p, 0);
	p = gen + 0x300;
	wr32(gen + 0xe8, p);
	wr32(p, 0x0e | 1u << 8);
	p += 4;
	for (uint32_t k = rn(9); k--; p += 0x18) {
		uint32_t code = 1 + rn(0x6e), slot = rn(7) * 2 + 1;

		while (code == 0x34 || code == 0x33 || code == 0x46 ||
		       code == 0x45 || code == 0x4e || code == 0x4f ||
		       code == 0x50 || code == 0x53 || code == 0x5f ||
		       code == 0x60 || code == 0x69 || code == 0x64)
			code = 1 + rn(0x6e);
		for (uint32_t j = 0; j < 14; j++)
			if (speeds[j] == code)
				slot--;
		if ((code == 0x51 || code == 0x25) && i == 3)
			code = 1;
		if (code == 0x51)
			wr32(p + 4, GENS + 0x1ff0);
		if (code == 0x2c)
			wrf32(p + 4, 0.9f);
		if (code == 0x44 || code == 0x6a)
			slot = 15;
		/* Limits the stand-in's distances can meet. */
		if (code == 0x2e || code == 0x48 || code == 0x6e) {
			float lim = (float)rn(9) - 1;

			for (uint32_t j = 4; j < 0x14; j += 4) {
				wrf32(p + j, lim);
				lim += (float)rn(20);
			}
			if (code == 0x2e)
				wr32(p + 0xc, rn(2));
		}
		wr32(p, code | 6u << 8 | slot * 4 << 13);
		if (!i)
			g_seen[code >> 6] |= 1ull << (code & 63);
	}
	wr32(p, 0);
}

static void make_world(void)
{
	static const float steps[] = { 1, 2, 3.06f, 0.5f, 12 };

	for (uint32_t i = 0; i < 0x1000; i += 4)
		wrf32(SYS + i, (float)rn(200) / 50 - 2);
	wrf32(SYS + 0xeb0, steps[rn(5)]);
	wrf32(SYS + 0xeac, 1.5f);
	wr32(MATHO, 0x1032a368);
	for (uint32_t i = 0; i < 32; i++)
		wr32(MATHO + 0xa10 + i * 4, MATHO + 0x10 + i * 0x40);
	wr32(MATHO + 0xa90, rn(6));
	wr32(VIEW + 0x50, VIEW + 0x80);
	fill(VIEW + 0x80, 0x100);
	for (uint32_t i = 0; i < 8; i++) {
		const uint32_t kf = KEYS + i * 0x100, n = 1 + rn(5);

		wr32(KEYS + 0x800 + i * 4, kf);
		for (uint32_t k = 0; k <= n; k++) {
			wrf32(kf + 0x30 + k * 8, (float)k / (float)n);
			wrf32(kf + 0x34 + k * 8, (float)rn(400) / 100 - 1);
		}
		if (n > 1 && !rn(3))
			wr32(kf + 0x38, 0);
		if (!rn(4))
			wrf32(kf + 0x34, 0.001f);
		if (!rn(9))
			for (uint32_t k = 0; k <= n; k++)
				wrf32(kf + 0x34 + k * 8, 0.001f);
	}
	fill(KEYS + 0x900, 0x200);
	wr32(LIST + 4, BUCKETS);
	wr32(LIST + 8, 8);
	wrf32(LIST + 0xc, 0);
	wrf32(LIST + 0x10, 100);
	wrf32(LIST + 0x14, 0.08f);
	memset(GUEST_PTR(BUCKETS), 0, 0x800);
	for (uint32_t i = 0; i < 6; i++) {
		const uint32_t b = BUCKETS + rn(9) * 32,
			       t = BUCKETS + 0x400 + i * 32;

		wrf32(t, (float)rn(100));
		wr32(t + 4, rd32(b + 4));
		wr32(b + 4, t);
	}
	/* fmod reports nothing: its error path needs Windows. */
	wr32(0x1097d900, 1);
	wr32(0x10479df8, SYS);
	wr32(0x1047adcc, MATHO);
	wr32(0x1045474c, VIEW);
	wr32(0x10479ae4, LIST);
	wr32(0x104799f0, VTX + 0x1000);
	wr32(0x10627d60, rn(2) * 40);
	wrf32(0x10627d6c, (float)rn(1000) / 1000);
	for (uint32_t i = 0; i < 4; i++)
		make_gen(i);
	make_elem();
	memset(GUEST_PTR(STACK), 0, STACK_N);
}

/* 0 when a and b hold the same words, two NaNs being the same. */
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

static const struct {
	const char *name;
	uint32_t at, args;
} g_fnv[] = {
	{ "ElemIdle", 0x1004a790, 1 },	{ "Idle", 0x10049500, 1 },
	{ "SysIdle", 0x10054030, 0 },	{ "ExecTag", 0x100448f0, 0 },
	{ "OnMove", 0x10045850, 0 },	{ "VuOnMove", 0x100458f0, 0 },
	{ "VumOnMove", 0x100459c0, 0 }, { "Ring", 0x1003d450, 5 },
};

static void run(unsigned int fn, Guest *g, uint64_t seed)
{
	memset(g, 0, sizeof(*g));
	g->ebx = 1;
	g->esi = 2;
	g->edi = 3;
	g->ebp = 4;
	g->esp = ESP0;
	g->fcw = 0x27f;
	g->ecx = fn < 3 ? gen_at(0) : ELEM;
	if (fn == 2)
		g->ecx = VIEW + 0x180;
	stub_s = seed;
	g_nlog = 0;
	rt_lookup_any(g_fnv[fn].at)(g);
}

static void args(unsigned int fn)
{
	wr32(ESP0 + 4, fn == 1 && rn(2) ? 0 : ELEM);
	if (fn == 2) {
		wr32(VIEW + 0x180, VT);
		wr32(VT + 0x18, FAKE + 0x18);
		wr32(VIEW + 0x180 + 0x14, !rn(6));
		wr32(VIEW + 0x180 + 0x38, GENS + 0x7f0);
	}
	if (fn != 7)
		return;
	wrf32(ESP0 + 4, val());
	wr32(ESP0 + 8, 1 + rn(4));
	wr32(ESP0 + 0xc, 1 + rn(30));
	wr32(ESP0 + 0x10, VIEW + 0x1a0);
	wr32(ESP0 + 0x14, VIEW + 0x1c0);
	for (uint32_t i = 0; i < 4; i++) {
		wr32(VIEW + 0x1a0 + i * 4, step_of(&rng_s));
		wrf32(VIEW + 0x1c0 + i * 4, (float)rn(100) / 100 * (float)i);
	}
}

static int load(const char *path)
{
	static const uint32_t sec[3][3] = { { 0x10001000, 0x2c3400, 0x325600 },
					    { 0x10327000, 0x400, 0x26000 },
					    { DATA, 0x26400, 0x85000 } };
	FILE *f = fopen(path, "rb");
	int ok = f != NULL;

	for (int i = 0; ok && i < 3; i++)
		ok = !fseek(f, (long)sec[i][1], SEEK_SET) &&
		     fread(GUEST_PTR(sec[i][0]), 1, sec[i][2], f) == sec[i][2];
	if (f)
		fclose(f);
	return ok;
}

/*
 * The game's data is too large to copy for each case. Its pages are read-only
 * until something writes one. The handler then keeps the page as it was.
 */
enum { PAGE = 0x1000, PAGES = DATA_N / PAGE };
static uint8_t *g_was, *g_game; /* the data before, and after the game's run */
static uint8_t g_dirty[PAGES];

static void on_write(int sig, siginfo_t *si, void *ctx)
{
	const uintptr_t at = (uintptr_t)si->si_addr - (uintptr_t)rt_guest_base;
	const uint32_t page = (uint32_t)(at - DATA) / PAGE;

	(void)sig;
	(void)ctx;
	if (at < DATA || at >= DATA + DATA_N || g_dirty[page]) {
		printf("wild access at %lx, %s\n", (unsigned long)at, g_who);
		fflush(stdout);
		_exit(3);
	}
	memcpy(g_was + page * PAGE, GUEST_PTR(DATA + page * PAGE), PAGE);
	g_dirty[page] = 1;
	mprotect(GUEST_PTR(DATA + page * PAGE), PAGE, PROT_READ | PROT_WRITE);
}

static void data_watch(void)
{
	memset(g_dirty, 0, sizeof(g_dirty));
	mprotect(GUEST_PTR(DATA), DATA_N, PROT_READ);
}

/* Keeps the game's result and puts the data back as it was. */
static void data_undo(void)
{
	for (uint32_t i = 0; i < PAGES; i++) {
		if (!g_dirty[i])
			continue;
		memcpy(g_game + i * PAGE, GUEST_PTR(DATA + i * PAGE), PAGE);
		memcpy(GUEST_PTR(DATA + i * PAGE), g_was + i * PAGE, PAGE);
		g_dirty[i] = 2;
	}
}

/* 1 when the native run left other data than the game's. */
static int data_differ(uint32_t *at)
{
	for (uint32_t i = 0; i < PAGES; i++) {
		const uint8_t *old = (g_dirty[i] == 2 ? g_game : g_was);

		if (g_dirty[i] &&
		    differ(old + i * PAGE, GUEST_PTR(DATA + i * PAGE), PAGE,
			   at)) {
			*at += DATA + i * PAGE;
			return 1;
		}
	}
	return 0;
}

static void list_print(uint32_t p)
{
	while (rd8(p)) {
		printf(" %x", rd8(p));
		p += (rd32(p) >> 8 & 0x1fu) * 4;
	}
}

/* What level 2 leaves out: the world matrix and the spare ones it used. */
static void forget_world(uint8_t *heap)
{
	memset(heap + (ELEM - HEAP) + 0xa0, 0, 0x40);
	memset(heap + (MATHO - HEAP) + 0x10, 0, 0x800);
}

/* One case: the game's function and the native one from the same state. */
static const char *compare(unsigned int fn, int level, uint32_t *at, int say)
{
	static uint8_t h0[HEAP_N], h1[HEAP_N], s0[STACK_N], s1[STACK_N];
	static uint32_t log1[4096];
	const uint64_t seed = rng_s | 1;
	const uint32_t top = ESP0 + 0x18 - STACK;
	uint32_t nlog;
	Guest a, b;

	memcpy(h0, GUEST_PTR(HEAP), HEAP_N);
	memcpy(s0, GUEST_PTR(STACK), STACK_N);
	data_watch();
	fxfast_set(0);
	g_who = "the game's";
	run(fn, &a, seed);
	nlog = g_nlog;
	memcpy(log1, g_log, sizeof(log1));
	memcpy(h1, GUEST_PTR(HEAP), HEAP_N);
	memcpy(s1, GUEST_PTR(STACK), STACK_N);

	data_undo();
	memcpy(GUEST_PTR(HEAP), h0, HEAP_N);
	memcpy(GUEST_PTR(STACK), s0, STACK_N);
	fxfast_set(level);
	g_who = "native";
	run(fn, &b, seed);

	if (level == 2) {
		forget_world(h1);
		forget_world(GUEST_PTR(HEAP));
	}
	for (uint32_t i = 0; i < 4096 && (i < nlog || i < g_nlog); i++)
		if (i >= nlog || i >= g_nlog ||
		    differ((uint8_t *)&log1[i], (uint8_t *)&g_log[i], 4, at)) {
			*at = i;
			if (say)
				printf("  call word %u of %u, %u: the game's %x, native %x\n",
				       i, nlog, g_nlog, i < nlog ? log1[i] : 0,
				       i < g_nlog ? g_log[i] : 0);
			return "calls";
		}
	if (differ(h1, GUEST_PTR(HEAP), HEAP_N, at)) {
		*at += HEAP;
		if (say)
			printf("  native %08x\n", rd32(*at));
		return "memory";
	}
	if (a.esp != b.esp || a.ebx != b.ebx || a.esi != b.esi ||
	    a.edi != b.edi || a.ebp != b.ebp || a.top != b.top ||
	    a.fcw != b.fcw ||
	    (fn && fn != 2 && fn != 7 && (a.eax ^ b.eax) & 0xff))
		return "registers";
	if (memcmp(s1 + top, GUEST_PTR(STACK + top), STACK_N - top))
		return "stack";
	if (data_differ(at))
		return "globals";
	return NULL;
}

/* An element that ages, falls, turns, grows and changes colour. */
static void usual_list(void)
{
	static const uint8_t codes[] = { 0x02, 0x03, 0x14, 0x15, 0x16,
					 0x18, 0x19, 0x1a, 0x1b };
	uint32_t p = gen_at(0) + 0x304;

	for (uint32_t i = 0; i < sizeof(codes); i++, p += 0x18)
		wr32(p, codes[i] | 6u << 8 |
				(i < 2 ? 0 : (i % 7 * 2 + 1) * 4) << 13);
	wr32(p, 0);
	fill(gen_at(0) + 0x320, 12);
	for (uint32_t i = 0; i < 8; i++)
		wr32(ELEM + 0x1f0 + i * 32, KEYS + 0x800 + i * 4);
	wrf32(ELEM + 0x110, 10);
	wrf32(ELEM + 0x114, 60);
}

/* The cases through one side, for an instruction count. */
static int bench(const char *name, const char *side, long cases)
{
	const int lean = !strcmp(side, "lean");
	const int level = lean ? 2 : !strcmp(side, "native");
	unsigned int fn = 0;

	while (fn < 8 && strcmp(name, g_fnv[fn].name))
		fn++;
	if (fn == 8 || fxfast_set(level))
		return 2;
	while (cases--) {
		const uint64_t seed = rng_s | 1;
		Guest g;

		make_world();
		usual_list();
		args(fn);
		if (strcmp(side, "none"))
			run(fn, &g, seed);
	}
	return 0;
}

/* The game's interpreter with the dry check around it. */
static int dry(long cases)
{
	setenv("FFXI_FXFAST_DRY", "1", 1);
	fxfast_set(0);
	fxfast_setup();
	for (long c = 0; c < cases; c++) {
		Guest g;

		make_world();
		args(0);
		run(0, &g, 1);
	}
	printf("checked against the game: %u of %ld compared, %u differ\n",
	       fxfast_dry_calls(), cases, fxfast_dry_bad());
	return fxfast_dry_bad() || !fxfast_dry_calls();
}

int main(int argc, char **argv)
{
	struct sigaction sa = { .sa_flags = SA_SIGINFO };
	long cases = 20000, bad = 0, seen = 0;

	if (argc > 2)
		cases = atol(argv[2]);
	g_was = malloc(DATA_N);
	g_game = malloc(DATA_N);
	rt_guest_base = mmap(NULL, 0x12000000, PROT_READ | PROT_WRITE,
			     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
			     0);
	if (rt_guest_base == MAP_FAILED || argc < 2 || !load(argv[1])) {
		printf("fxfast-test: no memory or no image\n");
		return 2;
	}
	sa.sa_sigaction = on_write;
	sigaction(SIGSEGV, &sa, NULL);
	fxfast_setup();
	if (argc > 4)
		return bench(argv[3], argv[4], cases);
	for (unsigned int k = 0; k < 10; k++) {
		/* The last two are OnMove and VuOnMove at level 2. */
		const unsigned int fn = k < 8 ? k : k - 4;
		const int level = k < 8 ? 1 : 2;
		long fails = 0;

		if (argc > 3 && strcmp(argv[3], g_fnv[fn].name))
			continue;
		for (long c = 0; c < cases; c++) {
			uint32_t at = 0;
			const char *why;

			mprotect(GUEST_PTR(DATA), DATA_N,
				 PROT_READ | PROT_WRITE);
			make_world();
			args(fn);
			why = compare(fn, level, &at, fails < 3);
			seen++;
			if (!why || fails++ >= 3)
				continue;
			printf("%s case %ld: %s at %x, codes", g_fnv[fn].name,
			       c, why, at);
			list_print(gen_at(0) + 0x300);
			printf(" /");
			list_print(gen_at(0) + 0x240);
			printf("\n");
		}
		printf("%-9s level %d: %ld cases, %ld differ\n", g_fnv[fn].name,
		       level, cases, fails);
		bad += fails;
	}
	printf("codes seen %016llx %016llx\nfxfast-test: %ld checks, %ld failed\n",
	       (unsigned long long)g_seen[1], (unsigned long long)g_seen[0],
	       seen, bad);
	mprotect(GUEST_PTR(DATA), DATA_N, PROT_READ | PROT_WRITE);
	if (argc <= 3)
		bad += dry(cases);
	return bad != 0;
}
