/*
 * host/actfast.c against the game's own functions as this build's
 * translation has them, on the host and on 32-bit big-endian PowerPC under
 * qemu-ppc.
 *
 * The translated functions are copied from generated/wii-all into the test's
 * folder, never into the repository, with every function they call but those
 * the test stands in for. A stand-in logs its call and answers from the case's
 * own random numbers.
 *
 * Guest memory is two windows with the same contents. Each case runs the
 * translation in the first and the native code in the second, then compares
 * the memory, esp, the kept registers, the return value and the log. The
 * image's addresses are moved into the window by rt_reloc_delta.
 *
 * The scans' cases run the whole translated function around each loop, with
 * its hook set and not set. The items' cases run frames in a row, with the
 * game's own packet handlers changing the containers between them.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "actfast.h"
#include "build.h"
#include "guest.h"
#include "runtime.h"
#include "wii_actfast_test.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

enum {
	WINDOW = 0x02000000u,
	DELTA = 0xf1000000u, /* 0x10000000 is at 0x01000000 */
	HEAP = 0x00200000u,
	ESP0 = 0x00f00000u,
	FAKE = 0x7f000000u, /* code addresses the test answers for */
};
#define IMG(a) ((uint32_t)((a) + DELTA))

static unsigned char *g_win[2];
static long g_checks, g_fail;
static int g_bench;
static int g_quiet; /* differences are expected: not counted */

/* ---- random numbers ---- */

static uint64_t g_rng = 0x9e3779b97f4a7c15ull;
static uint64_t g_stub; /* the stand-ins' own, the same for both runs */

static uint32_t step(uint64_t *s)
{
	*s ^= *s << 13;
	*s ^= *s >> 7;
	*s ^= *s << 17;
	return (uint32_t)(*s >> 29);
}

static uint32_t rnd(void)
{
	return step(&g_rng);
}

static uint32_t rn(uint32_t n)
{
	return rnd() % n;
}

static uint32_t stub_rn(uint32_t n)
{
	return step(&g_stub) % n;
}

static uint32_t f2u(float f)
{
	uint32_t u;

	memcpy(&u, &f, 4);
	return u;
}

static uint32_t coord(void)
{
	return f2u((float)(int32_t)(rn(40000) - 20000) / 100.0f);
}

/* ---- the log of calls ---- */

struct ev {
	uint32_t v[6];
};
enum { EV_MAX = 20000 };
static struct ev g_ev[2][EV_MAX];
static int g_nev[2], g_side;

static void ev(uint32_t id, uint32_t a, uint32_t b, uint32_t c, uint32_t d,
	       uint32_t e)
{
	const struct ev x = { { id, a, b, c, d, e } };

	if (g_bench)
		return;
	if (g_nev[g_side] < EV_MAX)
		g_ev[g_side][g_nev[g_side]] = x;
	g_nev[g_side]++;
}

static void fail(const char *fmt, ...)
{
	va_list ap;

	if (g_quiet || g_fail++ >= 12)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

/* ---- what the runtime gives the module ---- */

void rt_log(const char *fmt, ...)
{
	(void)fmt;
}

void rt_fatal(Guest *g, uint32_t a, const char *t)
{
	(void)g;
	fprintf(stderr, "%08x: %s\n", a, t);
	exit(2);
}

static uint64_t g_now;
uint64_t rt_monotonic_ns(void)
{
	return g_now += 1000;
}

static long g_safepoints[2];
void rt_safepoint(void)
{
	g_safepoints[g_side]++;
}

static Guest *g_cur;
static uint32_t call_guest(uint32_t fn, uint32_t ecx, unsigned int n,
			   const uint32_t *args)
{
	Guest *g = g_cur, saved = *g;
	uint32_t eax;
	unsigned int i;

	g->esp -= 4 * n + 4;
	for (i = 0; i < n; i++)
		wr32(g->esp + 4 + 4 * i, args[i]);
	g->ecx = ecx;
	if (fn == IMG(0x100fbd70))
		f_100fbd70(g);
	else if (fn == IMG(0x1021a6f0))
		f_1021a6f0(g);
	else
		rt_fatal(g, fn, "the native code called another function");
	eax = g->eax;
	*g = saved;
	return eax;
}

uint32_t guest_call(uint32_t fn, unsigned int n, const uint32_t *args)
{
	return call_guest(fn, 0, n, args);
}

uint32_t guest_thiscall(uint32_t fn, uint32_t self, unsigned int n,
			const uint32_t *args)
{
	return call_guest(fn, self, n, args);
}

/* ---- the stand-ins ---- */

static void (*g_mutate)(void);

/*
 * Logs the call and leaves ecx and edx with values nothing may use. pop: the
 * bytes of arguments the callee takes off.
 */
static uint32_t stand_in(Guest *g, uint32_t id, unsigned int pop,
			 unsigned int args)
{
	uint32_t a[4] = { 0 };
	unsigned int i;

	for (i = 0; i < args && i < 4; i++)
		a[i] = rt_arg(g, i);
	ev(id, g->ecx, a[0], a[1], a[2], a[3]);
	g->ecx = stub_rn(1u << 30);
	g->edx = stub_rn(1u << 30);
	g->esp += 4 + pop;
	if (g_mutate && !g_bench)
		g_mutate();
	return stub_rn(1u << 30);
}

/* args: how many of the arguments are values, not addresses in a frame */
#define STUB(a, pop, args, ret)                                      \
	void f_##a(Guest *g)                                         \
	{                                                            \
		const uint32_t r = stand_in(g, 0x##a##u, pop, args); \
		(void)r;                                             \
		g->eax = (ret);                                      \
	}
#define MOSTLY (r % 8 != 0)
#define RARELY (r % 8 == 0)

/* AtelIdle */
static uint32_t g_control;
STUB(10093fa0, 0, 0, 1)
STUB(1001e590, 4, 1, r)
STUB(10021490, 8, 2, r)
STUB(10093bc0, 0, 0, 1)
STUB(1008a9f0, 0, 0, r)
STUB(10123980, 0, 1, r)
STUB(100aeaf0, 0, 0, r)
STUB(100880e0, 0, 0, r)
STUB(100ae830, 0, 0, MOSTLY)
STUB(100971b0, 0, 0, r)
STUB(1008ec40, 0, 0, r)
STUB(10092710, 0, 0, r)
STUB(10095470, 0, 0, r)
STUB(1008af10, 0, 0, r)
STUB(1008af80, 0, 0, r)
STUB(100b3590, 0, 0, RARELY ? 0xffffffffu : r)
STUB(100bced0, 0, 0, RARELY)
STUB(1008e7b0, 0, 0, r)
STUB(10037a00, 0, 0, r)
STUB(100ae750, 0, 0, r)
STUB(10077dc0, 0, 0, r)
STUB(100981f0, 0, 0, r)
STUB(10077eb0, 0, 0, r)
STUB(10096aa0, 0, 0, r)
STUB(10093c40, 0, 0, r)
STUB(10093c60, 0, 0, r)
STUB(100978f0, 0, 0, r)
STUB(100a3af0, 0, 0, r)
STUB(1009f0e0, 0, 0, r)
STUB(100995a0, 0, 0, r)
STUB(10087030, 0, 0, r)
STUB(100870d0, 0, 0, r)
STUB(100871c0, 0, 0, r)
STUB(100fbef0, 0, 0, r & 0x7ffu)
STUB(100fbf10, 0, 1, r)
STUB(10123650, 0, 4, RARELY)

/* the display list */
STUB(10095b90, 0, 1, 1 + r % 40)
STUB(10086e70, 0, 0, RARELY)
STUB(1002c700, 4, 1, r & 1)
STUB(100c4140, 0, 0, r & 1)
STUB(101ca870, 0, 0, g_control)
STUB(10095fe0, 0, 1, r & 1)
STUB(10096010, 0, 1, r & 1)
STUB(10095bb0, 0, 1, r)
STUB(10095be0, 0, 1, r)
STUB(10095c40, 0, 1, r)
STUB(10095ca0, 0, 1, r)
STUB(1008f550, 0, 0, r)
STUB(10095f00, 0, 2, r & 1)
STUB(10095e50, 0, 2, r & 1)

/* the compass */
static uint32_t g_sprites, g_marker;
STUB(1021d340, 0, 0, r)
STUB(1021dc10, 0, 0, r)
STUB(1021dd40, 0, 0, r)
STUB(100ad5b0, 0, 0, 1)
STUB(1021e120, 8, 2, r)
STUB(1021ec20, 0, 2, r)
STUB(1011fb60, 80, 4, r)
STUB(1011f750, 20, 4, r)
STUB(10081360, 0, 0, HEAP + 0x100)
STUB(10098010, 4, 1, MOSTLY)
STUB(100f90b0, 0, 0, g_marker)
STUB(101c6f90, 0, 1, g_sprites)
STUB(1008a6f0, 0, 0, r)
STUB(101c7ae0, 0, 0, r)

/* the party */
STUB(1030fe90, 0, 0, r)
STUB(100dbda0, 0, 0, r)
STUB(100e9130, 0, 1, r)

/* the items */
#define ITEMS_BASE IMG(0x104ddb28)

void f_100fbd70(Guest *g)
{
	const uint32_t base = rd32(ITEMS_BASE), bits = rt_arg(g, 0);

	ev(0x100fbd70, bits, 0, 0, 0, 0);
	if (base)
		wr32(base + 0x3c2ec, rd32(base + 0x3c2ec) | bits);
	rt_return(g, base != 0, 0);
}

/* The game copies new items to the menu here, when the count changed. */
void f_1021a2b0(Guest *g)
{
	const uint32_t now = rd32(rd32(ITEMS_BASE) + 0x198c0);

	if (rd32(g->ecx + 0x14) != now) {
		ev(0x1021a2b0, g->ecx, now, 0, 0, 0);
		wr32(g->ecx + 0x14, now);
	}
	rt_return(g, 1, 0);
}

void f_1021a6f0(Guest *g)
{
	ev(0x1021a6f0, g->ecx, rt_arg(g, 0), rt_arg(g, 1), rt_arg(g, 2), 0);
	wr32(g->ecx + 0xc, stub_rn(16));
	rt_return(g, stub_rn(2), 12);
}

void rt_call_indirect(Guest *g, uint32_t t)
{
	if (t == FAKE + 0x1bc) { /* the control actor's position */
		ev(1, g->ecx, 0, 0, 0, 0);
		rt_return(g, HEAP + 0x400, 0);
		return;
	}
	rt_fatal(g, t, "an indirect call the test does not know");
}

/* ---- one call in each window ---- */

/* The bytes a case can change, compared after it. */
static uint32_t g_area[12][2];
static int g_nareas;

static void area(uint32_t at, uint32_t n)
{
	g_area[g_nareas][0] = at;
	g_area[g_nareas++][1] = n;
}

/* A new case: both windows alike in the areas, from the first. */
static void copy_over(void)
{
	int i;

	for (i = 0; i < g_nareas; i++)
		memcpy(g_win[1] + g_area[i][0], g_win[0] + g_area[i][0],
		       g_area[i][1]);
}

/* A write to both windows. */
static void both32(uint32_t a, uint32_t v)
{
	rt_guest_base = g_win[1];
	wr32(a, v);
	rt_guest_base = g_win[0];
	wr32(a, v);
}

static void both8(uint32_t a, uint8_t v)
{
	g_win[0][a] = v;
	g_win[1][a] = v;
}

static const GuestFn k_none;
static GuestFn *const k_slot[] = {
	&rt_wrap_act_adpcm,   &rt_wrap_act_items,   &rt_wrap_act_find,
	&rt_hook_act_atel1,   &rt_hook_act_atel2,   &rt_hook_act_target,
	&rt_hook_act_compass, &rt_hook_act_bucket1, &rt_hook_act_bucket2,
	&rt_hook_act_bucket3, &rt_hook_act_bucket4, &rt_hook_act_bucket5,
	&rt_hook_act_party,
};
static GuestFn g_set[ARRAY_SIZE(k_slot)];

/* The game's code in the first window, the native in the second. */
static void side(int native)
{
	unsigned int i;

	g_side = native;
	rt_guest_base = g_win[native];
	for (i = 0; i < ARRAY_SIZE(k_slot); i++)
		*k_slot[i] = native ? g_set[i] : k_none;
}

struct call {
	const char *name;
	GuestFn game, native;
	uint32_t ecx, args[6];
	unsigned int nargs, pop;
	uint32_t eax; /* the bits of eax compared */
	int regs; /* ecx and edx compared too */
	int st0; /* a float is returned */
	uint32_t ret; /* the native's eax */
};

static void setup_regs(Guest *g, const struct call *c, uint64_t r)
{
	unsigned int i;

	memset(g, 0, sizeof(*g));
	g->eax = (uint32_t)r;
	g->ecx = c->ecx;
	g->edx = (uint32_t)(r >> 9);
	g->ebx = (uint32_t)(r >> 17);
	g->ebp = (uint32_t)(r >> 21);
	g->esi = (uint32_t)(r >> 25);
	g->edi = (uint32_t)(r >> 30);
	g->esp = ESP0;
	g->top = (uint32_t)(r >> 40) & 7;
	g->fcw = 0x27f;
	for (i = 0; i < 8; i++)
		g->st[i] = (double)i + 0.5;
	wr32(ESP0, 0xfeedf00d);
	for (i = 0; i < 8; i++)
		wr32(ESP0 + 4 + 4 * i, i < c->nargs ? c->args[i] : 0x55555555);
}

static void compare(struct call *c, const Guest *a, const Guest *b)
{
	int i;
	uint32_t o;

	if (g_bench)
		return;
	g_checks++;
	if ((a->eax ^ b->eax) & c->eax)
		fail("%s: eax %08x, native %08x", c->name, a->eax, b->eax);
	if (c->regs && (a->ecx != b->ecx || a->edx != b->edx))
		fail("%s: ecx, edx %08x %08x, native %08x %08x", c->name,
		     a->ecx, a->edx, b->ecx, b->edx);
	if (a->esp != b->esp || a->esp != ESP0 + 4 + c->pop)
		fail("%s: esp %08x, native %08x", c->name, a->esp, b->esp);
	if (a->ebx != b->ebx || a->ebp != b->ebp || a->esi != b->esi ||
	    a->edi != b->edi)
		fail("%s: a kept register differs", c->name);
	if (a->fcw != b->fcw || a->top != b->top)
		fail("%s: the x87's control word or top differs", c->name);
	if (c->st0 && memcmp(&a->st[a->top & 7], &b->st[a->top & 7], 8))
		fail("%s: st0 differs", c->name);
	if (g_nev[0] != g_nev[1] || g_nev[0] > EV_MAX)
		fail("%s: %d calls out, native %d", c->name, g_nev[0],
		     g_nev[1]);
	else if (memcmp(g_ev[0], g_ev[1], sizeof(g_ev[0][0]) * g_nev[0]))
		fail("%s: a call out differs", c->name);
	for (i = 0; i < g_nareas; i++) {
		const unsigned char *p = g_win[0] + g_area[i][0],
				    *q = g_win[1] + g_area[i][0];

		if (!memcmp(p, q, g_area[i][1]))
			continue;
		for (o = 0; p[o] == q[o]; o++)
			;
		fail("%s: memory at %08x: %02x, native %02x", c->name,
		     g_area[i][0] + o, p[o], q[o]);
	}
}

static void run(struct call *c)
{
	const uint64_t r = (uint64_t)rnd() << 32 | rnd(), seed = rnd() | 1u;
	Guest g[2];
	int s;

	for (s = 0; s < 2; s++) {
		side(s);
		g_nev[s] = 0;
		g_stub = seed * 0x9e3779b97f4a7c15ull;
		g_cur = &g[s];
		setup_regs(&g[s], c, r);
		(s ? c->native : c->game)(&g[s]);
	}
	side(0);
	compare(c, &g[0], &g[1]);
	c->ret = g[1].eax;
}

static void random_fill(uint32_t at, uint32_t n)
{
	uint32_t i;

	for (i = 0; i < n; i++)
		g_win[0][at + i] = (unsigned char)rnd();
}

/* ---- adpcm ---- */

static const int32_t k_filters[16][2] = {
	{ 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 },
};

static void adpcm_case(struct call *c)
{
	const uint32_t src = HEAP, dst = HEAP + 0x20000, st = HEAP + 0x60000;
	const uint32_t blocks = 1 + rn(40);
	uint32_t i;

	g_nareas = 0;
	area(HEAP, 0x61000);
	area(IMG(FFXI_ACT_ADPCM_COEF), 128);
	random_fill(src, 0x3000);
	for (i = 0; i < 16; i++) {
		wr32(IMG(FFXI_ACT_ADPCM_COEF) + 8 * i,
		     i < 5 ? (uint32_t)k_filters[i][0] : rnd());
		wr32(IMG(FFXI_ACT_ADPCM_COEF) + 8 * i + 4,
		     i < 5 ? (uint32_t)k_filters[i][1] : rnd());
	}
	for (i = 0; i < 4; i++)
		wr32(st + 4 * i, rn(4) ? rn(65536) - 32768 : rnd());
	*c = (struct call){ .name = "adpcm",
			    .game = f_102448f0_body,
			    .native = rt_wrap_act_adpcm,
			    .nargs = 6,
			    .eax = ~0u,
			    .regs = 1 };
	c->args[0] = rn(8) ? 1 + rn(2) : rn(4);
	c->args[1] = rn(4) ? 16 : 2 + rn(70);
	c->args[2] = src;
	c->args[3] = dst;
	c->args[4] = st;
	c->args[5] =
		blocks * c->args[1] * 2 * (c->args[0] < 2 ? 1 : c->args[0]);
	switch (rn(16)) {
	case 0: /* part of a block more, or nothing to make */
		c->args[5] = rn(2000) - 40;
		break;
	case 1: /* over its own source, history or table */
		c->args[3] = src + rn(400);
		break;
	case 2:
		c->args[3] = st - rn(64);
		break;
	case 3:
		c->args[3] = IMG(FFXI_ACT_ADPCM_COEF) + 120 - 4 * rn(8);
		c->args[5] = 8;
		break;
	default:
		break;
	}
}

static void adpcm_cases(int n)
{
	struct call c;

	while (n--) {
		adpcm_case(&c);
		copy_over();
		rt_lock_contended = rn(2);
		side(1);
		c.native = rt_wrap_act_adpcm;
		run(&c);
		rt_lock_contended = 0;
	}
	g_checks++;
	if (actfast_st.adpcm < 100 || actfast_st.adpcm_game < 10 ||
	    !g_safepoints[1])
		fail("adpcm: too few cases of a kind");
}

/* ---- items ---- */

enum {
	BASE0 = HEAP + 0x1000, /* the zone's memory, and the next zone's */
	BASE1 = HEAP + 0x50000,
	BASE_N = 0x40e00,
	LISTS = HEAP + 0xa0000, /* the menu's 18 containers */
	LIST_N = 0x1400,
	PACKET = HEAP + 0xf00,
	CONTS = 18,
};

static uint32_t list_at(uint32_t i)
{
	return LISTS + i * LIST_N;
}

/* A packet through the game's own handler, in both windows. */
static void packet(GuestFn fn)
{
	struct call c = { .name = "packet",
			  .game = fn,
			  .native = fn,
			  .nargs = 3,
			  .args = { rd32(ITEMS_BASE), 0, PACKET } };

	run(&c);
}

static void packet_random(void)
{
	uint32_t i;

	for (i = 0; i < 0x40; i += 4)
		both32(PACKET + i, rnd());
}

static void packet_item(void)
{
	const uint8_t cont = (uint8_t)rn(CONTS), slot = (uint8_t)rn(81);
	const uint32_t id = rn(3) ? 1 + rn(60000) : 0;

	packet_random();
	switch (rn(3)) {
	case 0:
		both32(PACKET + 4, rn(3) ? 1 + rn(99) : 0);
		both8(PACKET + 8, cont);
		both8(PACKET + 9, slot);
		packet(f_100ec0d0);
		break;
	case 1:
		both32(PACKET + 8, id);
		both8(PACKET + 10, cont);
		both8(PACKET + 11, slot);
		packet(f_100ec130);
		break;
	default:
		both32(PACKET + 12, id);
		both8(PACKET + 14, cont);
		both8(PACKET + 15, slot);
		packet(f_100ec210);
		break;
	}
}

static void packet_done(void)
{
	packet_random();
	both8(PACKET + 4, (uint8_t)(rn(8) ? 1 : rn(256)));
	packet(f_100ec2a0);
}

static void packet_sizes(void)
{
	uint32_t i;

	packet_random();
	for (i = 0; i < CONTS; i++)
		both8(PACKET + 4 + i, (uint8_t)(rn(8) ? rn(82) : rn(256)));
	packet(f_100ec080);
}

/* A new zone: memory of zeros, sometimes where the last zone's was. */
static void new_zone(void)
{
	const uint32_t base = rn(2) ? BASE0 : BASE1;

	memset(g_win[0] + base, 0, BASE_N);
	memset(g_win[1] + base, 0, BASE_N);
	both32(ITEMS_BASE, base);
}

static void items_frame(int c0, int n)
{
	struct call c = { .name = "items",
			  .game = f_1021a3f0_body,
			  .eax = 0xff };
	int i;

	for (i = c0; i < n; i++) {
		side(1);
		c.native = rt_wrap_act_items;
		c.ecx = list_at((uint32_t)i);
		run(&c);
	}
}

static void items_setup(void)
{
	uint32_t i;

	side(0);
	g_nareas = 0;
	area(HEAP, 0xc0000);
	area(IMG(0x10632000), 0x100);
	area(ITEMS_BASE, 4);
	area(IMG(0x10360000), 0x40);
	memset(g_win[0] + HEAP, 0, 0xc0000);
	/* the containers whose packets start a menu early */
	for (i = 0; i < 9; i++) {
		g_win[0][IMG(0x10360028) + i] =
			(unsigned char)(i < 8 ? i : 255);
		g_win[0][IMG(0x1036001c) + i] =
			(unsigned char)(i < 5 ? i : 255);
	}
	for (i = 0; i < CONTS; i++) {
		wr32(list_at(i), i);
		wr8(list_at(i) + 4, 1);
		wr8(list_at(i) + 5, 1);
	}
	wr32(IMG(0x10632084), list_at(0));
	for (i = 0; i < 8; i++)
		wr32(IMG(0x106320a4) + 4 * i, list_at(i + 5));
	copy_over();
	new_zone();
}

static void items_cases(int frames)
{
	const struct actfast_stats s0 = actfast_st;
	int f, k;

	items_setup();
	for (f = 0; f < frames; f++) {
		if (rn(60) == 0)
			new_zone();
		if (rn(40) == 0)
			packet_sizes();
		if (rn(10) == 0)
			for (k = (int)rn(12); k >= 0; k--)
				packet_item();
		if (rn(6) == 0)
			packet_done();
		/* the menu's own changes to its header */
		if (rn(10) == 0) {
			const uint32_t l = list_at(rn(CONTS));

			switch (rn(4)) {
			case 0:
				both8(l + 4, (uint8_t)(rn(3) ? 1 : 0));
				break;
			case 1:
				both8(l + 5, (uint8_t)rn(2));
				break;
			case 2:
				both8(l + 6, (uint8_t)rn(2));
				break;
			default:
				both32(l + 8, rn(82));
				break;
			}
		}
		items_frame(0, CONTS);
	}
	g_checks++;
	if (actfast_st.items_gated - s0.items_gated < (uint32_t)frames ||
	    actfast_st.items == actfast_st.items_gated)
		fail("items: too few skipped, or too few walked");
	if (actfast_st.items_late != s0.items_late)
		fail("items: %u late without a change behind its back",
		     actfast_st.items_late);
	printf("items: %d frames, %u calls, %u skipped, %u of those checked\n",
	       frames, actfast_st.items - s0.items,
	       actfast_st.items_gated - s0.items_gated,
	       actfast_st.items_checked - s0.items_checked);
}

/*
 * A change with no packet, which nothing in the game makes: the gate misses
 * it, and the check must find it within its round.
 */
static void items_late_case(void)
{
	const uint32_t late = actfast_st.items_late;
	uint32_t base;
	int i;

	items_setup();
	for (i = 0; i < CONTS; i++)
		both8(rd32(ITEMS_BASE) + 0x19889 + (uint32_t)i, 81);
	do
		packet_done();
	while (!(rd32(rd32(ITEMS_BASE) + 0x3c2ec) & 0x800));
	for (i = 0; i < 3; i++)
		items_frame(0, CONTS);
	base = rd32(ITEMS_BASE);
	both32(base + 0x9860 + 3 * 0xdec + 4 * 0x2c, 77);
	both32(base + 0x9860 + 3 * 0xdec + 4 * 0x2c + 0x28, 1);
	g_quiet = 1;
	for (i = 0; i < 37 && actfast_st.items_late == late; i++)
		items_frame(0, CONTS);
	g_quiet = 0;
	g_checks++;
	if (actfast_st.items_late != late + 1)
		fail("items: the check did not find the change");
}

/* ---- the scans ---- */

enum {
	ACTORS = 0x900,
	ACTOR0 = HEAP + 0x10000,
	ACTOR_N = 0x400,
	ACTOR_MAX = 256,
	ZONE = HEAP + 0x60000, /* the zone's memory */
	ZONE_N = 0x41000,
};
#define TABLE IMG(FFXI_ACTOR_TABLE)
#define BUCKETS IMG(FFXI_ACT_BUCKETS)

static uint32_t actor(uint32_t i)
{
	return ACTOR0 + i * ACTOR_N;
}

static void actor_random(uint32_t a)
{
	random_fill(a, ACTOR_N);
	wr32(a + 4, coord());
	wr32(a + 8, coord());
	wr32(a + 0xc, coord());
	wr32(a + 0x78, 0x1000000 + rn(300));
	wr32(a + 0xa0, rn(4) ? actor(rn(ACTOR_MAX)) : 0);
	wr32(a + 0xe8, 0);
	if (rn(3))
		wr32(a + 0x124, rd32(a + 0x124) & ~0x1000u);
	if (rn(3))
		wr32(a + 0x170, rn(8));
	if (rn(3))
		wr32(a + 0x1d0, rd32(a + 0x1d0) | 1);
}

/* Tables from empty to full, most as a zone has them. */
static void scan_tables(uint32_t in_use)
{
	uint32_t i, k;

	memset(g_win[0] + TABLE, 0, 4 * ACTORS);
	memset(g_win[0] + BUCKETS, 0, 4 * 0x400);
	for (i = 0; i < ACTOR_MAX; i++)
		actor_random(actor(i));
	for (i = 0; i < in_use; i++) {
		k = rn(4) ? rn(ACTORS) : 0x400 + rn(64);
		wr32(TABLE + 4 * k, actor(rn(ACTOR_MAX)));
	}
	if (rn(4) == 0)
		wr32(TABLE + 4 * (ACTORS - 1), actor(1));
	if (rn(4) == 0)
		wr32(TABLE, actor(2));
	/* the distance lists: each actor in one */
	for (i = 0; i < ACTOR_MAX && i < in_use; i++) {
		k = rn(3) ? rn(200) : rn(0x400);
		wr32(actor(i) + 0xe8, rd32(BUCKETS + 4 * k));
		wr32(BUCKETS + 4 * k, actor(i));
	}
}

/* A stand-in changes an entry ahead of or behind the loop. */
static void scan_mutate(void)
{
	const uint32_t r = stub_rn(1u << 20);

	if (r % 40 == 0)
		wr32(TABLE + 4 * stub_rn(ACTORS), 0);
	else if (r % 40 == 1)
		wr32(TABLE + 4 * stub_rn(ACTORS), actor(stub_rn(ACTOR_MAX)));
	else if (r % 2000 == 2)
		wr8(IMG(0x10487689), 1);
}

static void scan_world(void)
{
	static const uint32_t k_use[] = { 0,  1,  5,   30,  60,
					  80, 80, 100, 400, 3000 };
	const uint32_t ctl = rn(ACTORS), dev = HEAP + 0x800;

	g_nareas = 0;
	area(HEAP, 0x51000);
	area(ZONE, ZONE_N);
	area(IMG(0x1047d000), 0xd000);
	area(IMG(0x10358f00), 0x100);
	area(IMG(0x10454700), 0x200);
	area(IMG(0x105764e4), 4);
	area(ITEMS_BASE, 4);
	area(IMG(0x1062e42c), 4);
	random_fill(HEAP, 0x1000);
	random_fill(IMG(0x1047d000), 0xd000);
	random_fill(IMG(0x10358f00), 0x100);
	scan_tables(k_use[rn(ARRAY_SIZE(k_use))]);
	wr16(IMG(FFXI_ACT_CONTROL), (uint16_t)ctl);
	if (rn(8))
		wr32(TABLE + 4 * ctl, actor(0));
	else
		wr32(TABLE + 4 * ctl, 0);
	g_control = rd32(TABLE + 4 * ctl);
	/* what the functions reach before their loops */
	wr32(ITEMS_BASE, ZONE);
	memset(g_win[0] + ZONE, 0, ZONE_N);
	wr32(ZONE + 0x3c2ec, 1);
	wr32(IMG(0x1045474c), HEAP + 0x700);
	wr32(HEAP + 0x700 + 0x50, dev);
	wr32(HEAP + 0x700 + 0x28, f2u((float)rn(400) / 100.0f));
	wr32(dev + 0x2c, coord());
	wr32(dev + 0x24, coord());
	wr32(IMG(0x10454878), HEAP + 0x600);
	wr32(HEAP + 0x600, 0x60);
	wr32(IMG(0x105764e4), HEAP + 0x500);
	wr32(IMG(0x1062e42c), HEAP + 0x480);
	wr32(HEAP + 0x480 + 0x18, 0);
	wr8(IMG(0x10487689), 0);
	wr32(IMG(0x104833c0), 100);
	wr8(IMG(0x1047e680), (uint8_t)rn(3));
}

static void atel_case(void)
{
	struct call c = { .name = "AtelIdle",
			  .game = f_10096450,
			  .native = f_10096450 };

	scan_world();
	/* the control actor is needed before the loops */
	if (!g_control) {
		g_control = actor(0);
		wr32(TABLE + 4 * (uint32_t)rd16(IMG(FFXI_ACT_CONTROL)),
		     g_control);
	}
	copy_over();
	run(&c);
}

static void display_case(void)
{
	struct call c = { .name = "display list",
			  .game = f_10095710_body,
			  .native = f_10095710_body };

	scan_world();
	if (rn(4))
		wr32(IMG(0x10358f4c), 0xffffffff);
	copy_over();
	run(&c);
}

static void target_case(void)
{
	struct call c = { .name = "nearest target",
			  .game = f_1021cf60,
			  .native = f_1021cf60,
			  .nargs = 2,
			  .pop = 8,
			  .st0 = 1 };

	scan_world();
	c.args[0] = rn(4) ? HEAP + 0x40 : 0;
	c.args[1] = HEAP + 0x60;
	copy_over();
	run(&c);
}

static void compass_case(void)
{
	const uint32_t self = HEAP + 0x80;
	struct call c = { .name = "compass",
			  .game = f_1021e2e0,
			  .native = f_1021e2e0,
			  .ecx = self };
	uint32_t i;

	scan_world();
	wr8(self + 0xd, 1);
	wr32(self + 0x20, rn(256));
	wr32(self + 0x24, f2u((float)rn(100) / 100.0f));
	wr32(self + 0x30, f2u((float)rn(200) / 100.0f));
	wr32(self + 0x34, f2u(10.0f + (float)rn(200)));
	wr32(self + 0x38, f2u((float)rn(100)));
	/* the control actor, its method and its position */
	wr32(HEAP + 0x100, HEAP + 0x200);
	wr32(HEAP + 0x200 + 0x1bc, FAKE + 0x1bc);
	for (i = 0; i < 3; i++)
		wr32(HEAP + 0x400 + 4 * i, coord());
	g_marker = rn(3) ? 0 : HEAP + 0x440;
	wr32(HEAP + 0x440, 1);
	for (i = 1; i < 4; i++)
		wr32(HEAP + 0x440 + 4 * i, coord());
	g_sprites = rn(3) ? HEAP + 0x460 : 0;
	wr32(HEAP + 0x460, HEAP + 0x470);
	wr8(self + 0xe, 0);
	for (i = 0; i < 3; i++)
		wr32(HEAP + 0x470 + 4 * i, i < 2 ? HEAP + 0x900 : 0);
	copy_over();
	run(&c);
}

static void find_case(void)
{
	struct call c = { .name = "find actor",
			  .game = f_10086df0_body,
			  .nargs = 1,
			  .eax = ~0u,
			  .regs = 1 };

	scan_world();
	side(1);
	c.native = rt_wrap_act_find;
	side(0);
	c.args[0] = 0x1000000 + rn(320);
	copy_over();
	run(&c);
}

static void party_case(void)
{
	const uint32_t base = ZONE;
	struct call c = { .name = "party",
			  .game = f_100e8780,
			  .native = f_100e8780,
			  .nargs = 1,
			  .eax = ~0u };
	uint32_t i;

	scan_world();
	random_fill(base + 0x57d0, 0x4100);
	for (i = 0; i < 0x40; i++)
		wr32(base + 0x952c + 4 * i, rn(5) ? 0 : rnd());
	for (i = 0; i < 2; i++)
		wr8(base + 0x952c + 100 * i, (uint8_t)rn(4));
	copy_over();
	c.args[0] = rn(6);
	run(&c);
	c.game = f_100e8870;
	c.native = f_100e8870;
	c.nargs = 0;
	for (i = 0; i < 24 && c.ret; i++)
		run(&c);
}

static void many(const char *name, void (*one)(void), int n)
{
	const long c0 = g_checks, f0 = g_fail;
	const uint32_t s0 = actfast_st.scan_skipped;
	long out = 0;

	while (n--) {
		one();
		out += g_nev[0];
	}
	printf("%s: %ld compared, %ld calls out, %u entries skipped, %ld failures\n",
	       name, g_checks - c0, out, actfast_st.scan_skipped - s0,
	       g_fail - f0);
}

/* ---- the cost of a call ---- */

static struct call g_bc;

static void bench_setup(const char *what)
{
	uint32_t i;

	if (!strcmp(what, "adpcm")) {
		do
			adpcm_case(&g_bc);
		while (g_bc.args[0] != 2);
		g_bc.args[1] = 16;
		g_bc.args[3] = HEAP + 0x20000;
		g_bc.args[5] = 0x2000;
	} else if (!strcmp(what, "items")) {
		items_setup();
		for (i = 0; i < 400; i++)
			packet_item();
		packet_sizes();
		packet_done();
		packet_done();
		items_frame(0, CONTS);
		items_frame(0, CONTS);
		g_bc = (struct call){ .game = f_1021a3f0_body,
				      .ecx = list_at(3) };
	} else {
		scan_world();
		scan_tables(80);
		wr16(IMG(FFXI_ACT_CONTROL), 0x410);
		g_control = actor(0);
		wr32(TABLE + 4 * 0x410, g_control);
		wr8(IMG(0x1047e680), 0);
		wr32(IMG(0x10358f4c), 0xffffffff);
		if (!strcmp(what, "atel"))
			g_bc = (struct call){ .game = f_10096450 };
		else if (!strcmp(what, "display"))
			g_bc = (struct call){ .game = f_10095710_body };
		else if (!strcmp(what, "target"))
			g_bc = (struct call){ .game = f_1021cf60,
					      .nargs = 2,
					      .args = { HEAP + 0x40,
							HEAP + 0x60 } };
		else if (!strcmp(what, "find"))
			g_bc = (struct call){ .game = f_10086df0_body,
					      .nargs = 1,
					      .args = { 0x2000000 } };
		else if (!strcmp(what, "party"))
			g_bc = (struct call){ .game = f_100e8870 };
		else {
			compass_case();
			scan_tables(80);
			g_marker = 0;
			g_bc = (struct call){ .game = f_1021e2e0,
					      .ecx = HEAP + 0x80 };
		}
	}
	copy_over();
}

static int bench(const char *way, const char *what, long n)
{
	const int native = !strcmp(way, "native");
	struct timespec a, b;
	GuestFn fn;
	Guest g;
	long i;

	side(0);
	g_bench = 1;
	bench_setup(what);
	g_mutate = NULL;
	side(native);
	fn = g_bc.game;
	if (native && fn == f_102448f0_body)
		fn = rt_wrap_act_adpcm;
	else if (native && fn == f_1021a3f0_body)
		fn = rt_wrap_act_items;
	else if (native && fn == f_10086df0_body)
		fn = rt_wrap_act_find;
	g_cur = &g;
	clock_gettime(CLOCK_MONOTONIC, &a);
	for (i = 0; i < n; i++) {
		setup_regs(&g, &g_bc, 0x123456789abcdefull);
		if (fn == f_100e8870)
			wr32(ZONE + 0x97f4, 1);
		fn(&g);
	}
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("%.0f ns\n", (double)(b.tv_sec - a.tv_sec) * 1e9 +
				    (double)(b.tv_nsec - a.tv_nsec));
	return 0;
}

int main(int argc, char **argv)
{
	const int quick = argc > 1 && !strcmp(argv[1], "quick");
	const long seed = argc == 2 ? atol(argv[1]) : 0;
	const int n = quick ? 1 : 10;
	unsigned int i;

	/* a number as the argument: other cases */
	g_rng += (uint64_t)seed * 0x2545f4914f6cdd1dull;
	rt_reloc_delta = DELTA;
	for (i = 0; i < 2; i++) {
		g_win[i] = calloc(1, WINDOW);
		if (!g_win[i])
			return 2;
		rt_guest_base = g_win[i];
		wr32(IMG(FFXI_ACT_ITEMS_TRUE), 0x00c301b0); /* mov al, 1; ret */
	}

	/* off: no slot is set */
	unsetenv("FFXI_ACTFAST");
	actfast_setup();
	for (i = 0; i < ARRAY_SIZE(k_slot); i++) {
		g_checks++;
		if (*k_slot[i])
			fail("slot %u is set while off", i);
	}
	setenv("FFXI_ACTFAST", "scan,adpcm", 1);
	actfast_setup();
	g_checks++;
	if (rt_wrap_act_items || !rt_hook_act_party || !rt_wrap_act_adpcm)
		fail("a list of parts sets the wrong slots");
	setenv("FFXI_ACTFAST", "1", 1);
	actfast_setup();
	for (i = 0; i < ARRAY_SIZE(k_slot); i++) {
		g_set[i] = *k_slot[i];
		g_checks++;
		if (!g_set[i])
			fail("slot %u is not set while on", i);
	}
	if (argc == 5 && !strcmp(argv[1], "--bench-run"))
		return bench(argv[2], argv[3], atol(argv[4]));

	adpcm_cases(400 * n);
	printf("adpcm: %u native, %u to the game, %ld failures\n",
	       actfast_st.adpcm, actfast_st.adpcm_game, g_fail);
	items_cases(150 * n);
	items_late_case();
	g_mutate = scan_mutate;
	many("AtelIdle", atel_case, 40 * n);
	many("display list", display_case, 40 * n);
	many("compass", compass_case, 40 * n);
	g_mutate = NULL;
	many("nearest target", target_case, 40 * n);
	many("find actor", find_case, 40 * n);
	many("party", party_case, 40 * n);
	g_checks++;
	if (!actfast_st.scan_skipped)
		fail("a part never ran");

	/* off again, then the dry check: the game's results, nothing late */
	side(1);
	actfast_set(0);
	for (i = 0; i < ARRAY_SIZE(k_slot); i++) {
		g_checks++;
		if (*k_slot[i])
			fail("slot %u is set after off", i);
	}
	setenv("FFXI_ACTFAST", "dry", 1);
	actfast_setup();
	for (i = 0; i < ARRAY_SIZE(k_slot); i++)
		g_set[i] = *k_slot[i];
	g_checks++;
	if (actfast_set(0) != -2 || !rt_wrap_act_items || rt_wrap_act_adpcm)
		fail("the dry check does not hold its slots");
	items_cases(60 * n);

	if (g_fail) {
		printf("actfast-test: %ld of %ld checks FAILED\n", g_fail,
		       g_checks);
		return 1;
	}
	printf("actfast-test: %ld checks passed\n", g_checks);
	return 0;
}
