/*
 * host/heap_spill.inc with the game's own block makers and free:
 * tools/build_wii.py heap-spill-test, on the host and (--be) on big-endian
 * PowerPC. The translated functions are copied from generated/wii-all into the
 * test's folder and never into the repository.
 *
 * Small heaps take a random run of allocations and frees until the Data and
 * Elem heaps are full. Every block must keep its bytes, the live counts must
 * match a walk, and Extend must keep room for its own largest ask. A bigger
 * Data heap then checks the free block over 1 MB that is followed for the PS2's
 * memory alert.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "funcs.h"
#include "gthread.h"
#include "guest.h"
#include "plat.h"
#include "runtime.h"

/* mcbfast.inc has a test of its own. */
static uint32_t mcbfast_free_over(uint32_t head, uint32_t bytes, int *known)
{
	(void)head;
	(void)bytes;
	*known = 0;
	return 0;
}

#define HAVE_HEAP_LOG 1
#include "heap_spill.inc"

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;
static uint64_t g_ms = 1000;
static uint32_t g_errors;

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
	return g_ms * 1000000ull;
}
/* The game's error report. */
void f_100180f0(Guest *g)
{
	g_errors += rt_arg(g, 0) == 0x7d2;
	g->esp += 4;
}

#define CHECK(c)                                                        \
	do {                                                            \
		if (!(c)) {                                             \
			fprintf(stderr, "%s:%d: FAILED %s\n", __FILE__, \
				__LINE__, #c);                          \
			exit(1);                                        \
		}                                                       \
	} while (0)

enum {
	MEM = 0x10500000u, /* past the image's addresses; mostly untouched */
	STACK = 0x00100000u,
	DATA = 0x00200000u,
	ELEM = 0x00500000u,
	EXT = 0x00700000u,
	DATA2 = 0x01000000u,
	KINDS_AT = 0x10028f3cu, /* the allocator's jump table */
	OWN_MAX = 2900u << 10, /* Extend's own largest ask */
	N = 6000,
};
#define DATA_BYTES (1u << 20)
#define ELEM_BYTES (512u << 10)
#define EXT_BYTES (8u << 20)
#define DATA2_BYTES (12u << 20)

static Guest g_guest;
static struct {
	uint32_t at, size;
} g_block[N];

uint32_t guest_call(uint32_t fn, unsigned int n, const uint32_t *args)
{
	Guest *g = &g_guest;
	uint32_t esp = g->esp;

	g->esp -= 4u * n + 4u;
	wr32(g->esp, 0xdeadbeefu);
	for (unsigned int i = 0; i < n; ++i)
		wr32(g->esp + 4u + 4u * i, args[i]);
	if (fn == 0x10028de0u)
		f_10028de0(g);
	else if (fn == 0x100288b0u)
		f_100288b0(g);
	else if (fn == FFXI_WRAP_MCB_UPPER)
		rt_wrap_mcb_upper(g);
	else if (fn == FFXI_WRAP_MCB_LOWER)
		rt_wrap_mcb_lower(g);
	else
		rt_fatal(g, fn, "not a function of the test");
	g->esp = esp;
	return g->eax;
}

static void heap_free_hook(Guest *g)
{
	uint32_t b = rd32(g->esp + 4u);

	if (rd32(b + 4u))
		heap_live_freed(b);
}

/* At the free's ret, eax is the merged free block. */
static void heap_freed_hook(Guest *g)
{
	uint32_t m = g->eax;

	if (m && !rd32(m + 4u))
		big_freed(m, rd32(m + 8u));
}

/* One free block between the heap's first header and its last. */
static void heap_make(uint32_t k, uint32_t at, uint32_t bytes)
{
	uint32_t tail = at + bytes - 0x20u;

	memset(rt_guest_base + at, 0, bytes);
	wr32(FFXI_HEAP_RANGES + 8u * k, at);
	wr32(FFXI_HEAP_RANGES + 8u * k + 4u, tail);
	wr32(at + 8u, tail);
	wr32(at + 0x10u, tail);
	wr32(tail + 4u, 1);
	wr32(tail + 0xcu, at);
	wr32(tail + 0x14u, at);
}

static uint32_t ask(uint32_t size, uint32_t kind)
{
	uint32_t p = guest_call(0x10028de0u, 2, (uint32_t[]){ size, kind });

	if (p)
		memset(rt_guest_base + p, (int)(p >> 5 & 0xff), size);
	return p;
}

static void give(uint32_t p)
{
	guest_call(0x100288b0u, 1, &p);
}

static void counts_match(void)
{
	for (int k = 0; k < HEAPS_LIVE; ++k) {
		double mb[4];
		int32_t off;

		heap_walk(k, mb);
		off = (int32_t)(g_live[k].bytes - g_live[k].blocks * 0x20u) -
		      (int32_t)(mb[0] * 1048576.0);
		/* a walk leaves the headers out of the count */
		if (abs(off) > (int)(g_live[k].blocks * 0x20u) + 64)
			fprintf(stderr, "heap %d: counted off by %d\n", k, off);
		CHECK(abs(off) <= (int)(g_live[k].blocks * 0x20u) + 64);
	}
}

static uint32_t rn(uint32_t n)
{
	static uint32_t s = 12345;

	s = s * 1664525u + 1013904223u;
	return (s >> 8) % n;
}

static uint32_t fill(uint32_t from)
{
	uint32_t i = from;

	while (i < N) {
		uint32_t size = 64u + rn(12000);
		uint32_t p = ask(size, rn(2));

		if (!p)
			break;
		g_block[i].at = p;
		g_block[i++].size = size;
	}
	CHECK(i < N);
	return i;
}

static void check_bytes(uint32_t n)
{
	for (uint32_t i = 0; i < n; ++i) {
		const uint8_t *p = rt_guest_base + g_block[i].at;

		for (uint32_t j = 0; j < g_block[i].size; ++j)
			CHECK(p[j] == (g_block[i].at >> 5 & 0xff));
	}
}

/* data_big_free against a walk. Returns 1 when it did not know. */
static int big_right(void)
{
	uint32_t got = data_big_free(g_ms), end = DATA2 + DATA2_BYTES - 0x20u;
	uint32_t b = DATA2, any = 0, same = 0;

	while (b < end) {
		uint32_t next = rd32(b + 8u);

		CHECK(next > b && next <= end);
		if (!rd32(b + 4u) && next - b - 0x20u > BIG_FREE) {
			any = 1;
			same |= b == g_big_at && next - b - 0x20u == got;
		}
		b = next;
	}
	if (got == BIG_UNKNOWN)
		return 1;
	CHECK(got ? same : !any);
	return 0;
}

/* Large and small blocks, the clock still, then moving. */
static void test_big(void)
{
	uint32_t n = 0, unknown = 0, none = 0, steps = 60000;

	heap_make(HEAP_DATA, DATA2, DATA2_BYTES);
	memset(g_live, 0, sizeof(g_live));
	g_big_none = 0;
	for (uint32_t i = 0; i < steps; ++i) {
		/* the heap swings between nearly empty and full */
		uint32_t make = i / 3000 % 2 ? 40 : 60;

		if (n < N && (!n || rn(100) < make)) {
			uint32_t size = rn(20) ? 64u + rn(30000) :
						 rn(1500u << 10) + 64u;
			uint32_t p = guest_call(0x10028de0u, 2,
						(uint32_t[]){ size, rn(2) });

			if (p)
				g_block[n++].at = p;
		} else {
			uint32_t k = rn(n);

			give(g_block[k].at);
			g_block[k] = g_block[--n];
		}
		if (i > steps / 2)
			g_ms += 30;
		if (big_right())
			++unknown;
		else
			none += !g_big_at;
	}
	printf("big free block: %u steps, none in %u, not known in %u\n", steps,
	       none, unknown);
	/* the clock stands still for half of it, so no walk helps there */
	CHECK(none > steps / 100 && unknown < steps / 3);
	while (n)
		give(g_block[--n].at);
	CHECK(data_big_free(g_ms) == DATA2_BYTES - 0x40u);
}

int main(void)
{
	static const uint32_t LABELS[7] = { 0x10028e32u, 0x10028e06u,
					    0x10028e5du, 0x10028e88u,
					    0x10028f02u, 0x10028edbu,
					    0x10028f02u };
	uint32_t n, own;

	setvbuf(stdout, NULL, _IOLBF, 0);
	rt_guest_base = calloc(1, MEM);
	CHECK(rt_guest_base);
	for (uint32_t i = 0; i < 7; ++i)
		wr32(KINDS_AT + 4u * i, LABELS[i]);
	g_guest.esp = STACK;
	heap_make(HEAP_DATA, DATA, DATA_BYTES);
	heap_make(HEAP_ELEM, ELEM, ELEM_BYTES);
	heap_make(HEAP_EXTEND, EXT, EXT_BYTES);
	RT_HOOK(heap_free, RT_ORDER_NORMAL, heap_free_hook);
	RT_HOOK(heap_freed, RT_ORDER_NORMAL, heap_freed_hook);
	setup_heap_spill(1);

	/* a town: everything stays, until no heap has room */
	own = ask(600u << 10, 4);
	CHECK(own >= EXT && own < EXT + EXT_BYTES);
	n = fill(0);
	CHECK(g_spilled[HEAP_ELEM] && g_spilled[HEAP_EXTEND]);
	CHECK(g_spill_failed && g_errors);
	CHECK(g_live[HEAP_EXTEND].lent > 3u << 20);
	CHECK(g_live[HEAP_EXTEND].bytes + EXTEND_KEEP <= EXT_BYTES);
	counts_match();
	check_bytes(n);
	printf("full: %u blocks, %u in Elem, %u in Extend, %u refused\n", n,
	       g_spilled[HEAP_ELEM], g_spilled[HEAP_EXTEND], g_spill_failed);

	/* Extend's own asks still fit */
	uint32_t big = ask(OWN_MAX, 4);

	CHECK(big);
	give(big);

	/* frees and new blocks at random */
	for (int round = 0; round < 40; ++round) {
		for (uint32_t k = n / 3; k; --k) {
			uint32_t i = rn(n);

			give(g_block[i].at);
			g_block[i] = g_block[--n];
		}
		g_ms += 11000;
		n = fill(n);
		counts_match();
	}
	check_bytes(n);
	big = ask(OWN_MAX, 4);
	CHECK(big);
	give(big);

	/* a count gone wrong is put right before a refusal */
	for (uint32_t k = n / 2; k; --k) {
		--n;
		give(g_block[n].at);
	}
	g_live[HEAP_EXTEND].bytes = EXT_BYTES;
	g_ms += 11000;
	CHECK(extend_has_room(4096));

	/* the zone change */
	while (n)
		give(g_block[--n].at);
	give(own);
	for (int k = 0; k < HEAPS_LIVE; ++k) {
		double mb[4];

		heap_walk(k, mb);
		CHECK(mb[0] == 0 && mb[3] == 1 && !g_live[k].lent);
	}
	test_big();
	puts("heap-spill: passed");
	return 0;
}
