/*
 * host/mcbfast.inc and host/resfast.inc against the game's own block heaps
 * and resource lists: tools/build_wii.py mcbfast-test, on the host and (--be)
 * on big-endian PowerPC. The translated functions are copied from
 * generated/wii-all into the test's folder and never into the repository.
 *
 * A made-up town runs twice, each in a process of its own: once in the game's
 * code, once with the wraps. It loads files through the game's own parser,
 * searches them, clones and drops resources, makes and frees plain blocks and
 * changes zone. Every result, and at checkpoints every header and every byte
 * of every live block, must be the same.
 *
 *   wii_mcbfast_test [files.DAT]   the game's files, in place of made-up ones
 *   wii_mcbfast_test pages [...]   the 4 KB guest pages each call touches
 *
 * pages takes the heaps' pages away before a call and counts the faults.
 * A cache of the pages used last (MCBFAST_FRAMES) sees the same calls, to
 * count what would be read from the swap file. MCBFAST_OPS is the run's length.
 */
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "build.h"
#include "funcs.h"
#include "gthread.h"
#include "guest.h"
#include "plat.h"
#include "runtime.h"

#define HAVE_HEAP_LOG 1
#include "mcbfast.inc"
#include "resfast.inc"

/* genfast.inc's note of a new effect, not under test here */
static void gen_linked(uint32_t h)
{
	(void)h;
}
#include "heap_spill.inc"

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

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
	SCRATCH = 0x00110000u, /* results, iterators */
	VT = 0x1032a934u, /* the plain resource's vtable */
	POOL = 0x00200000u, /* the handle pool */
	RAW = 0x00300000u, /* a file as read from the disc */
	RAW_MAX = 0x01000000u,
	HEAPS = 0x01400000u,
	HEAPS_END = 0x05000000u,
	KINDS_AT = 0x10028f3cu, /* the allocator's jump table */
	MAX_AT = 0x10029010u, /* the largest-block question's */
	FN_VISIT = 0x0f000004u, /* the test's own functions, by address */
	FN_BEGIN = 0x0f000010u,
	FN_MOVED = 0x0f000014u,
	FN_DTOR = 0x0f000018u,
	FN_NOP = 0x0f000020u,
	DATA_MB = 28,
	FILES = 260,
	BLOCKS = 6000,
	CLONES = 64,
	TRACE_MAX = 6000000,
};

static Guest g_guest;
static int g_native, g_count;
static uint32_t g_frames = 1024; /* MCBFAST_FRAMES */

/* What both runs share with the parent. */
enum {
	M_FREE,
	M_FREE_BIG,
	M_MAKE_LOW,
	M_MAKE_HIGH,
	M_MAX,
	M_LOAD,
	M_DROP,
	M_FIND_HIT,
	M_FIND_MISS,
	M_UNDER,
	M_ITER,
	M_UNLINK,
	M_FRAME,
	MEASURES
};
static const char *const MEASURE[MEASURES] = {
	"free a block",		"free over 64 KB",    "make at the low end",
	"make at the high end", "largest free block", "load a file",
	"drop a file",		"search, found",      "search, not found",
	"search a directory",	"step an iterator",   "unlink a clone",
	"a frame's own use"
};
struct shared {
	uint32_t n, done;
	struct {
		uint64_t calls, pages, most, missed;
	} m[MEASURES];
	uint32_t trace[TRACE_MAX];
	uint32_t what[TRACE_MAX];
};
static struct shared *g_out;

static void note(uint32_t what, uint32_t v)
{
	CHECK(g_out->n < TRACE_MAX);
	g_out->what[g_out->n] = what;
	g_out->trace[g_out->n++] = v;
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
	fprintf(stderr, "%s %08x %s\n", __func__, a, t);
	exit(2);
}
static uint64_t g_ms = 1000;
uint64_t rt_monotonic_ns(void)
{
	return g_ms * 1000000ull;
}

static uint32_t rn(uint32_t n)
{
	static uint32_t s = 12345;

	s = s * 1664525u + 1013904223u;
	return (uint32_t)(((uint64_t)(s >> 4) * n) >> 28);
}

/*
 * Counting pages: the heaps are out of reach, and a fault opens one page.
 * Each measured call starts with none open.
 */
static uint32_t g_touched[(HEAPS_END - HEAPS) / 4096u], g_touches;
static uint32_t g_stamp[(HEAPS_END - HEAPS) / 4096u], g_now, g_resident;

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
	uintptr_t a = (uintptr_t)si->si_addr - (uintptr_t)rt_guest_base;

	(void)ctx;
	if (a < HEAPS || a >= HEAPS_END) {
		signal(sig, SIG_DFL);
		return;
	}
	g_touched[g_touches++] = (uint32_t)(a - HEAPS) / 4096u;
	mprotect(rt_guest_base + (a & ~(uintptr_t)4095u), 4096,
		 PROT_READ | PROT_WRITE);
}

static void count_begin(void)
{
	if (g_count)
		for (uint32_t i = 0; i < g_touches; ++i)
			mprotect(rt_guest_base + HEAPS + 4096u * g_touched[i],
				 4096, PROT_NONE);
	g_touches = 0;
}

static void count_end(int m)
{
	uint64_t missed = 0;

	if (!g_count)
		return;
	for (uint32_t i = 0; i < g_touches; ++i) {
		uint32_t p = g_touched[i], old = 0;

		if (!g_stamp[p]) {
			++missed;
			if (g_resident == g_frames) {
				for (uint32_t j = 0; j < sizeof(g_stamp) / 4u;
				     ++j)
					if (g_stamp[j] &&
					    (!g_stamp[old] ||
					     g_stamp[j] < g_stamp[old]))
						old = j;
				g_stamp[old] = 0;
			} else {
				++g_resident;
			}
		}
		g_stamp[p] = ++g_now;
	}
	g_out->m[m].calls++;
	g_out->m[m].pages += g_touches;
	g_out->m[m].missed += missed;
	if (g_touches > g_out->m[m].most)
		g_out->m[m].most = g_touches;
}

/* Calls a translated function; the saved registers and esp must come back. */
static uint32_t call(GuestFn fn, uint32_t ecx, uint32_t pops, uint32_t n, ...)
{
	Guest *g = &g_guest;
	uint32_t esp = g->esp, ebx = g->ebx, esi = g->esi, edi = g->edi;
	uint32_t ebp = g->ebp;
	va_list ap;

	g->esp -= 4u * n + 4u;
	wr32(g->esp, 0xdeadbeefu);
	va_start(ap, n);
	for (uint32_t i = 0; i < n; ++i)
		wr32(g->esp + 4u + 4u * i, va_arg(ap, uint32_t));
	va_end(ap);
	g->ecx = ecx;
	fn(g);
	CHECK(g->esp == esp - 4u * n + 4u * pops);
	CHECK(g->ebx == ebx && g->esi == esi && g->edi == edi && g->ebp == ebp);
	g->esp = esp;
	return g->eax;
}

/* heap_spill asks another heap through the makers' wraps. */
uint32_t guest_call(uint32_t fn, unsigned int n, const uint32_t *a)
{
	CHECK(n == 4);
	return call(fn == FFXI_WRAP_MCB_UPPER ? f_10028660 : f_10028740, 0, 0,
		    4, a[0], a[1], a[2], a[3]);
}

static uint32_t mix(uint32_t h, uint32_t v)
{
	h = (h ^ v) * 0x01000193u;
	return h ^ h >> 15;
}

/* no hole of a class is outside the range the makers look in */
static int near_right(void)
{
	for (uint32_t i = 0; i < g_holes; ++i) {
		const uint32_t at = g_hole[i].at, k = mcb_heap_of(at),
			       size = g_hole[i].end - at;

		for (uint32_t c = 0; k != MCB_HEAPS && c < MCB_CLASSES; ++c)
			if (size >= mcb_class_least(c) &&
			    (at < g_mcb_near[k].low[c] ||
			     at >= g_mcb_near[k].high[c]))
				return 0;
	}
	return 1;
}

/*
 * Every header, every byte of every live block. The free list is checked
 * against the headers: in guest memory where the game keeps it, in the table
 * else.
 */
static void snapshot(void)
{
	uint32_t h = 1, blocks = 0, holes = 0;

	for (uint32_t k = 0; k < 5; ++k) {
		uint32_t b = rd32(FFXI_HEAP_RANGES + 8u * k), head = b;
		uint32_t tail = rd32(FFXI_HEAP_RANGES + 8u * k + 4u);
		uint32_t last = head, i = g_mcb_on ? mcb_hole_from(head) : 0;

		while (b != tail) {
			uint32_t next = rd32(b + 8u), used = rd32(b + 4u);

			CHECK(next > b && next <= tail);
			CHECK(rd32(next + 0xcu) == b);
			h = mix(mix(mix(h, b), next), used);
			h = mix(h, rd32(b + 0x18u) & 3u);
			++blocks;
			if (used) {
				h = mix(mix(h, rd32(b)), rd32(b + 0x1cu));
				for (uint32_t a = b + 0x20u; a < next; a += 4u)
					h = mix(h, rd32(a));
			} else if (g_mcb_on) {
				CHECK(g_hole[i].at == b &&
				      g_hole[i].end == next);
				++i;
				++holes;
			}
			if (!used && !g_mcb_on && b != head) {
				CHECK(rd32(last + 0x10u) == b);
				CHECK(rd32(b + 0x14u) == last);
				last = b;
			}
			b = next;
		}
		if (!g_mcb_on) {
			CHECK(rd32(last + 0x10u) == tail);
			CHECK(rd32(tail + 0x14u) == last);
		}
	}
	CHECK(!g_mcb_on || holes == g_holes);
	CHECK(!g_mcb_on || near_right());
	note('S', h);
	note('B', blocks);
	h = 1;
	for (uint32_t a = POOL; a < POOL + 0x40010u; a += 4u)
		h = mix(h, rd32(a));
	for (uint32_t a = 0x1047add0u; a < 0x1047af94u; a += 4u)
		h = mix(h, rd32(a));
	note('P', h);
}

/* The hooks the port has on the free, and what they see. */
static void on_free(Guest *g)
{
	uint32_t b = rd32(g->esp + 4u);

	note('f', b);
	if (rd32(b + 4u)) {
		note('n', rd32(b + 8u));
		note('u', mcbfast_used(rd32(b + 8u)));
		heap_live_freed(b);
	}
}

static void on_freed(Guest *g)
{
	uint32_t m = g->eax;

	note('m', m);
	if (!rd32(m + 4u)) {
		note('e', rd32(m + 8u));
		big_freed(m, rd32(m + 8u));
	}
}

/* The game writes each block it makes; here every byte is 0 to begin with. */
static void zero_made(Guest *g)
{
	uint32_t b = g->eax;

	if (!b || g_count)
		return;
	memset(rt_guest_base + b + 0x20u, 0, rd32(b + 8u) - b - 0x20u);
}

static void made_upper(Guest *g)
{
	RT_NEXT(mcb_upper, made_upper, g);
	zero_made(g);
}

static void made_lower(Guest *g)
{
	RT_NEXT(mcb_lower, made_lower, g);
	zero_made(g);
}

/* Behind the native code: what it leaves to the game's. */
enum { LEFT_MAKE, LEFT_FREE, LEFT_FIND, LEFT_PREV, LEFTS };
static uint32_t g_left[LEFTS], g_handles;
#define LEFT(name, what)                       \
	static void left_##name(Guest *g)      \
	{                                      \
		++g_left[what];                \
		RT_NEXT(name, left_##name, g); \
	}
LEFT(mcb_upper, LEFT_MAKE)
LEFT(mcb_lower, LEFT_MAKE)
LEFT(mcb_free, LEFT_FREE)
LEFT(mcb_free_mem, LEFT_FREE)
LEFT(res_find, LEFT_FIND)
LEFT(res_next, LEFT_FIND)
LEFT(res_under, LEFT_FIND)

static void left_res_prev(Guest *g)
{
	/* the head of the list is the game's own quick answer */
	g_left[LEFT_PREV] += rd32(FFXI_RES_ALL) != rd32(g->ecx + 0x14u);
	RT_NEXT(res_prev, left_res_prev, g);
}

/* Plain blocks. */
static struct {
	uint32_t at, size;
} g_block[BLOCKS];
static uint32_t g_blocks;

/* One loaded file. */
static struct {
	uint32_t root; /* handle */
	uint32_t refs;
} g_file[FILES];
static uint32_t g_files;
static uint32_t g_clone[CLONES], g_clones; /* resources */
static uint32_t g_clone_file[CLONES];
static uint32_t g_dropped, g_loads, g_errors, g_evicted, g_visit_seed;

/* The game's error report. */
void f_100180f0(Guest *g)
{
	g_errors++;
	g->esp += 4;
}

static uint32_t make(uint32_t size, uint32_t kind)
{
	return call(f_10028de0, 0, 0, 2, size, kind);
}

static void give(uint32_t p)
{
	call(rn(2) ? f_100288b0 : f_100288b0, 0, 0, 1, p);
}

static uint32_t deref(uint32_t h)
{
	return h ? rd32(h) : 0;
}

static uint32_t new_name(void)
{
	return 0x30306161u + rn(9) + (rn(6) << 8) + (rn(9) << 16);
}

/* The resource's directory class and the others all share these. */
void rt_call_indirect(Guest *g, uint32_t target)
{
	uint32_t o = g->ecx;

	switch (target) {
	case FN_VISIT: /* a zone change drops some of the blocks it visits */
		note('v', o);
		g->esp += 8;
		g_visit_seed = mix(g_visit_seed, o);
		if (g_visit_seed % 3u == 0 || rd32(o + 4u) != 0xb10cb10cu)
			break;
		for (uint32_t i = 0; i < g_blocks; ++i)
			if (g_block[i].at == o)
				g_block[i] = g_block[--g_blocks];
		give(o);
		break;
	case FN_BEGIN: /* compaction, before and after a block moves */
		g->esp += 8;
		break;
	case FN_MOVED:
		for (uint32_t i = 0; i < g_blocks; ++i)
			if (g_block[i].at == rt_arg(g, 0))
				g_block[i].at = o;
		note('M', o);
		g->esp += 8;
		break;
	case FN_DTOR: /* (1): the block goes too */
		CHECK(rt_arg(g, 0) == 1);
		g->esp += 8;
		wr32(o, 0xdddddddd);
		give(o);
		++g_dropped;
		break;
	case FN_NOP:
		g->esp += 4;
		break;
	default:
		rt_fatal(g, target, "not a function of the test");
	}
}

static uint32_t find(uint32_t o, uint32_t type, uint32_t name)
{
	call(f_100720a0, o, 3, 3, SCRATCH, type, name);
	return rd32(SCRATCH);
}

/* A resource of the common file: any file may name it by mistake. */
static uint32_t stray(void)
{
	uint32_t o = deref(rd32(POOL + 0x40008u));

	return o ? rd32(o + 8u) : 0;
}

/*
 * What a file that is read in starts from: one chunk made a resource. A
 * directory's end is not known yet, so the field holds what the file had.
 */
void f_10071080(Guest *g)
{
	uint32_t chunk = g->ecx, up = rt_arg(g, 0), o = 0;
	uint32_t size = (rd32(chunk + 4u) >> 7 & 0x7ffffu) * 16u - 16u;

	if (up && !rn(12))
		note('H', find(up, 0x19, new_name()));

	for (int tries = 0; !o; ++tries) {
		uint32_t most = call(f_10028f60, 0, 0, 1, 1);

		note('l', most);
		CHECK(tries < 200);
		if ((int32_t)most < (int32_t)(2u * size))
			for (int i = 0; i < 4; ++i)
				g_evicted += call(f_10073ed0, POOL, 0, 0) &
					     0xffu;
		o = call(f_100284c0, 0, 0, 2, size + 0x40u, 1);
	}
	wr8(0x1047af7cu, 1);
	call(f_10071b90, o, 0, 0);
	wr32(o, VT);
	call(f_10071c10, o, 1, 1, chunk);
	if (up)
		wr32(o + 0x28u, rd32(up + 0x14u));
	/* searches from a clone follow this field of what it is a clone of */
	if ((rd32(o + 0x24u) & 0x7fu) == 5u)
		wr32(o + 0x3cu, up && !rn(4) ? rd32(up + 0x14u) : 0);
	if ((rd32(o + 0x24u) & 0x7fu) == 1u)
		wr32(o + 0x3cu, stray());
	wr16(o + 0x1au, (uint16_t)((rd16(o + 0x1au) & 0xfff1u) | 1u));
	rt_return(g, o, 4);
}

/* The two kinds with a companion resource: its name, from the file. */
void f_10076560(Guest *g)
{
	wr32(g->ecx + 0x30u, rd8(rt_arg(g, 0)));
	g->esp += 8;
}

/* A generator looks up the resources it names when its file is loaded. */
void f_10048030(Guest *g)
{
	uint32_t o = g->ecx;

	for (int i = 0; i < 3; ++i) {
		uint32_t a = o + 0x30u + 4u * (uint32_t)i;

		note('G', find(o, 0x19, i ? rd32(a) : rd32(o + 0x20u)));
	}
	g->esp += 4;
}

/* Made-up files: directories in directories, most resources small. */
static const uint8_t TYPES[] = { 5,    5,    0x19, 0x19, 0x20, 0x1b,
				 0x2a, 0x2b, 0x3d, 0x21, 0x07, 0x45 };

static uint32_t chunk_at(uint32_t at, uint32_t type, uint32_t bytes)
{
	uint32_t units = (bytes + 31u) / 16u;

	wr32(at, new_name());
	wr32(at + 4u, type | units << 7);
	/* the game's fields go over these when it links the resource */
	wr32(at + 8u, rn(3) ? 0 : stray());
	wr32(at + 12u, 0);
	for (uint32_t i = 16; i < units * 16u; i += 4)
		wr32(at + i, rn(4) ? new_name() : rn(1u << 28));
	return at + units * 16u;
}

static uint32_t chunk_bytes(void)
{
	uint32_t r = rn(100);

	return r < 60 ? 16u + rn(300) :
	       r < 88 ? 300u + rn(3000) :
	       r < 98 ? 3000u + rn(20000) :
			20000u + rn(100000);
}

static void raw_made_up(void)
{
	uint32_t at = chunk_at(RAW, 1, 16), depth = 1;
	uint32_t left = 8u + rn(60);

	while (depth) {
		uint32_t r = rn(20);

		if (left && r == 0 && depth < 5) {
			at = chunk_at(at, 1, 16);
			++depth;
		} else if (!left || r == 1) {
			at = chunk_at(at, 0, 0);
			--depth;
		} else {
			at = chunk_at(at, TYPES[rn(sizeof(TYPES))],
				      chunk_bytes());
			--left;
		}
		CHECK(at < RAW + RAW_MAX - 0x20000u);
	}
}

/* The game's files. One must be a single directory from end to end. */
static char **g_names;
static int g_nnames;

static int raw_ok(uint32_t size)
{
	uint32_t at = 0, depth = 0;

	do {
		uint32_t head = rd32(RAW + at + 4u);
		uint32_t bytes = (head >> 7 & 0x7ffffu) * 16u;

		if (!bytes || at + bytes > size || head & 0x08000000u ||
		    (!at && (head & 0x7fu) != 1u))
			return 0;
		if ((head & 0x7fu) == 1u && ++depth > 60u)
			return 0;
		if (!(head & 0x7fu))
			--depth;
		at += bytes;
	} while (depth && at + 16u <= size);
	return !depth;
}

static int raw_file(void)
{
	for (int tries = 0; tries < 50; ++tries) {
		FILE *f = fopen(g_names[rn((uint32_t)g_nnames)], "rb");
		size_t n;

		CHECK(f);
		n = fread(rt_guest_base + RAW, 1, 4u << 20, f);
		fclose(f);
		if (n >= 64 && n < 4u << 20 && raw_ok((uint32_t)n))
			return 1;
	}
	return 0;
}

static void load(void)
{
	uint32_t o;

	if (!g_nnames || !raw_file())
		raw_made_up();
	count_begin();
	call(f_10073240, POOL, 3, 3, SCRATCH, RAW, 0);
	count_end(M_LOAD);
	o = deref(rd32(SCRATCH));
	CHECK(o);
	note('L', rd32(SCRATCH));
	if (rd32(POOL + 0x4000cu) > g_handles)
		g_handles = rd32(POOL + 0x4000cu);
	call(f_10071ca0, o, 0, 0);
	g_file[g_files].root = rd32(SCRATCH);
	g_file[g_files++].refs = 0;
	++g_loads;
}

/* One release leaves it to the cache; now drops it at once. */
static void drop(uint32_t i, int now)
{
	uint32_t h = g_file[i].root;

	CHECK(!g_file[i].refs);
	call(f_10071cd0, deref(h), 0, 0);
	if (now) {
		count_begin();
		call(f_10073930, POOL, 1, 1, h);
		count_end(M_DROP);
	}
	g_file[i] = g_file[--g_files];
	for (uint32_t c = 0; c < g_clones; ++c)
		if (g_clone_file[c] == g_files)
			g_clone_file[c] = i;
}

/* A resource of file i, some way down its chain. */
static uint32_t pick(uint32_t i, uint32_t type)
{
	uint32_t o = deref(g_file[i].root), got = o;

	for (uint32_t n = rn(80); n || !type; --n) {
		uint32_t next = deref(rd32(o + 8u));

		if (!next || (!n && !type))
			break;
		o = next;
		if (!type || (rd32(o + 0x24u) & 0x7fu) == type)
			got = o;
	}
	return got;
}

static void search(void)
{
	uint32_t o = g_clones && !rn(4) ? g_clone[rn(g_clones)] :
					  pick(rn(g_files), 0);
	uint32_t to = pick(rn(g_files), 0), type, name, h;

	type = rn(8) ? rd32(to + 0x24u) & 0x7fu : 0;
	name = rn(5) ? rd32(to + 0x20u) : rn(3) ? 0x7a7a7a7au : 0;
	count_begin();
	h = find(o, type, name);
	count_end(h ? M_FIND_HIT : M_FIND_MISS);
	note('F', h);
	count_begin();
	call(f_100722d0, o, 3, 3, SCRATCH, type, name);
	count_end(M_UNDER);
	note('U', rd32(SCRATCH));
	call(f_10072240, 0, 4, 4, SCRATCH, o, type, name);
	note('N', rd32(SCRATCH));
	if (!rn(10)) {
		call(f_100723d0, o, 4, 4, SCRATCH, type, name & 0xffffu,
		     0xffffu);
		note('W', rd32(SCRATCH));
	}
}

static void iterate(void)
{
	uint32_t it = SCRATCH + 0x40u, o = pick(rn(g_files), rn(2)), at;
	uint32_t type = TYPES[rn(sizeof(TYPES))], n = 0;
	uint32_t name = rn(3) ? 0 : rd32(o + 0x20u);
	uint32_t mask = rn(2) ? 0xffffffffu : 0xffffu;

	if (rn(6))
		call(f_100740c0, it, 4, 4, o, type, name, mask);
	else
		call(f_10074120, it, 4, 4, 0, type, name, mask);
	while (rd32(it + 0x14u) && ++n < 40) {
		count_begin();
		at = call(f_100743d0, it, 1, 1, 0);
		count_end(M_ITER);
		note('I', at);
		/* a search in between moves the serial on */
		if (!rn(4))
			note('J', find(at, 0x19, 0x7a7a7a7au));
		note('d', rd32(it + 0x18u));
	}
}

static void clone(void)
{
	uint32_t i = rn(g_files), from = pick(i, 5), o;

	if (g_clones == CLONES || (rd32(from + 0x24u) & 0x7fu) != 5u)
		return;
	o = call(f_100284c0, 0, 0, 2, 0xfc, 1);
	if (!o)
		return;
	wr8(0x1047af7cu, 1);
	call(f_10071b90, o, 0, 0);
	wr32(o, VT);
	for (uint32_t a = 0x20; a < 0x40; a += 4)
		wr32(o + a, rd32(from + a));
	wr32(o + 0x3cu, 0);
	wr32(o + 0x24u, rd32(o + 0x24u) & 0xf7ffffffu);
	call(f_10073f50, POOL, 2, 2, SCRATCH, o);
	wr32(o + 0x20u, 0x6e6f6c63u);
	wr32(o + 0x28u, rd32(from + 0x14u));
	call(f_10071e40, o, 0, 0);
	g_clone_file[g_clones] = i;
	g_clone[g_clones++] = o;
	++g_file[i].refs;
}

/* One resource goes, its file stays. */
static void cull(void)
{
	uint32_t o = pick(rn(g_files), 0), type = rd32(o + 0x24u) & 0x7fu;

	/* not a directory, its end, or what a clone was made from */
	if (type < 2u || type == 5u)
		return;
	call(f_10072000, o, 0, 0);
	note('C', o);
}

static void unclone(uint32_t c)
{
	uint32_t o = g_clone[c];

	--g_file[g_clone_file[c]].refs;
	count_begin();
	call(f_10071ec0, o, 0, 0);
	count_end(M_UNLINK);
	call(f_10072000, o, 0, 0);
	g_clone[c] = g_clone[--g_clones];
	g_clone_file[c] = g_clone_file[g_clones];
}

/* What the game draws each frame: some of the files, and the clones. */
static void frame(void)
{
	uint32_t sum = 0;

	count_begin();
	for (uint32_t i = 0; i < g_files && i < 12u; ++i) {
		uint32_t o = deref(g_file[g_files - 1u - i].root);

		for (int n = 0; o && n < 40; ++n) {
			/* an end mark has nothing there */
			if (rd32(o + 0x24u) & 0x7fu)
				sum += rd32(o + 0x30u);
			o = deref(rd32(o + 8u));
		}
	}
	for (uint32_t c = 0; c < g_clones; ++c)
		sum += rd32(g_clone[c] + 0x30u);
	count_end(M_FRAME);
	note('R', sum);
}

static void block_make(void)
{
	static const uint32_t KINDS[] = { 0, 1, 1, 2, 4, 4, 4, 5, 6, 3 };
	uint32_t kind = KINDS[rn(10)], size, p;

	if (g_blocks == BLOCKS)
		return;
	size = kind == 4u   ? 16u + rn(1400) :
	       kind > 4u    ? 8u + rn(100) :
	       !rn(300)	    ? 100000u + rn(1500000) :
	       rn(12) == 11 ? 4000u + rn(60000) :
			      8u + rn(900);
	count_begin();
	p = make(size, kind);
	count_end(!kind ? M_MAKE_LOW : M_MAKE_HIGH);
	note('p', p);
	note('a', rd32(FFXI_MCB_ASK));
	if (!p)
		return;
	wr32(p, VT);
	wr32(p + 4u, 0xb10cb10cu);
	for (uint32_t i = 8; !g_count && i + 4 <= size && i < 4096; i += 4)
		wr32(p + i, p + i * 7u);
	if (!rn(50))
		wr32(p - 8u, rd32(p - 8u) | 2u); /* not visited */
	g_block[g_blocks].at = p;
	g_block[g_blocks++].size = size;
}

static void block_free(uint32_t i)
{
	uint32_t p = g_block[i].at, big = g_block[i].size >= 65536u;

	g_block[i] = g_block[--g_blocks];
	count_begin();
	if (rn(8))
		call(f_100288b0, 0, 0, 1, p);
	else
		call(f_100288d0, 0, 0, 1, p - 0x20u);
	count_end(big ? M_FREE_BIG : M_FREE);
	/* again: a free block is left as it is */
	if (!rn(40) && !rd32(p - 0x1cu))
		call(f_100288d0, 0, 0, 1, p - 0x20u);
}

static void largest(void)
{
	int known;
	uint32_t kind = rn(7), most, first;

	count_begin();
	most = call(f_10028f60, 0, 0, 1, kind);
	count_end(M_MAX);
	note('X', most);
	note('E', g_errors);
	/* the host's own question, against the followed block's answer */
	first = mcbfast_free_over(rd32(FFXI_HEAP_RANGES), BIG_FREE, &known);
	CHECK(known == g_mcb_on);
	if (known && !g_count) {
		uint32_t b = rd32(FFXI_HEAP_RANGES), want = 0;

		for (; b != rd32(FFXI_HEAP_RANGES + 4u) && !want;
		     b = rd32(b + 8u))
			want = big_free_at(b);
		CHECK(first == want);
		most = data_big_free(g_ms);
		CHECK(most == BIG_UNKNOWN || !most == !first);
	}
	/* a block cut short: its end is freed */
	if (g_blocks && !rn(4)) {
		uint32_t p = g_block[rn(g_blocks)].at;
		uint32_t room = rd32(p - 0x18u) - p;

		if (room > 64u)
			call(f_100289b0, p, 1, 1, room / 2u & ~15u);
	}
}

static void zone_change(void)
{
	while (g_clones)
		unclone(g_clones - 1u);
	while (g_files)
		drop(g_files - 1u, rn(2));
	call(f_10028a80, 0, 0, 1, SCRATCH);
	call(f_10028a60, 0, 0, 1, SCRATCH);
	call(f_10028a40, 0, 0, 1, SCRATCH);
	while (g_blocks > BLOCKS / 3u)
		block_free(rn(g_blocks));
}

/* Compaction is never called in this client; it must not break either way. */
static void compact(void)
{
	/* only plain blocks may move: their owner is the test */
	for (int i = 0; i < 30; ++i)
		call(rn(2) ? f_10028c60 : f_10028c80, 0, 0, 0);
}

static void heaps_make(void)
{
	/* as in the client's image */
	static const uint32_t LABELS[7] = { 0x10028e32u, 0x10028e06u,
					    0x10028e5du, 0x10028e88u,
					    0x10028f02u, 0x10028eb4u,
					    0x10028edbu };
	static const uint32_t MOST[7] = { 0x10028f8au, 0x10028f74u, 0x10028fa0u,
					  0x10028fb7u, 0x10028ffau, 0x10028fcdu,
					  0x10028fe3u };
	uint32_t at = HEAPS, data = (uint32_t)DATA_MB << 20;

	for (uint32_t i = 0; i < 7; ++i) {
		wr32(KINDS_AT + 4u * i, LABELS[i]);
		wr32(MAX_AT + 4u * i, MOST[i]);
	}
	wr32(VT + 4u, FN_VISIT);
	wr32(VT + 0x10u, FN_BEGIN);
	wr32(VT + 0x14u, FN_MOVED);
	wr32(VT + 0x18u, FN_DTOR);
	wr32(VT + 0x20u, FN_NOP);
	wr32(VT + 0x24u, FN_NOP);
	/* as the game lays its pool out */
	call(f_100285c0, 0, 0, 2, at, data - 0x80u);
	at += data;
	call(f_100285e0, 0, 0, 2, at, 0x9fff80u);
	at += 0xa00000u;
	call(f_10028620, 0, 0, 2, at, 0xf80u);
	at += 0x1000u;
	call(f_10028600, 0, 0, 2, at, 0xffff80u);
	at += 0x1000000u;
	call(f_10028640, 0, 0, 2, at, 0xf80u);
	CHECK(at + 0x1000u <= HEAPS_END);
	/* the handle pool: a list of free slots */
	for (uint32_t i = 0; i < 0xffffu; ++i)
		wr32(POOL + 8u + 4u * i, POOL + 12u + 4u * i);
	wr32(POOL + 4u, POOL + 8u);
	wr32(FFXI_RES_POOL, POOL);
}

static void town(uint32_t ops)
{
	uint32_t common;

	heaps_make();
	/* the common file every search ends in */
	load();
	common = g_file[0].root;
	g_files = 0;
	wr32(POOL + 0x40008u, common);
	for (uint32_t op = 0; op < ops; ++op) {
		uint32_t r = rn(100);

		g_ms += 7;
		wr32(FFXI_MCB_OWNER, rn(1u << 20));
		if (g_files < 4u ||
		    (r < 5u && g_files < FILES &&
		     (!g_count || rd32(POOL + 0x4000cu) < 6100u))) {
			load();
		} else if (r < 8u) {
			uint32_t i = rn(g_files);

			if (g_files > 60u && !g_file[i].refs)
				drop(i, rn(2));
		} else if (r < 22u) {
			search();
		} else if (r < 27u) {
			iterate();
		} else if (r < 31u) {
			clone();
		} else if (r < 32u) {
			cull();
		} else if (r < 35u) {
			if (g_clones)
				unclone(rn(g_clones));
		} else if (r < 38u) {
			frame();
		} else if (r < 42u) {
			largest();
		} else if (r < 73u) {
			block_make();
		} else if (g_blocks > 100u) {
			block_free(rn(g_blocks));
		}
		if (!g_count && op % 1000u == 999u)
			snapshot();
		if (op % 9000u == 8999u) {
			zone_change();
			if (!g_count)
				snapshot();
		}
	}
	zone_change();
	if (g_count)
		return;
	snapshot();
	compact();
	snapshot();
	/* back to the game's code, unless a small table has done that */
	if (g_mcb_on)
		mcb_stop("the test asks", 1);
	snapshot();
	for (uint32_t i = 0; i < 4000; ++i) {
		if (rn(2))
			block_make();
		else if (g_blocks)
			block_free(rn(g_blocks));
	}
	snapshot();
}

static void run(int native, int count, uint32_t ops, struct shared *out)
{
	struct sigaction sa = { 0 };

	g_native = native;
	g_count = count;
	g_out = out;
	rt_guest_base = mmap(NULL, MEM, PROT_READ | PROT_WRITE,
			     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
			     0);
	CHECK(rt_guest_base != MAP_FAILED);
	sa.sa_sigaction = on_fault;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	if (count) {
		sigaction(SIGSEGV, &sa, NULL);
		mprotect(rt_guest_base + HEAPS, HEAPS_END - HEAPS, PROT_NONE);
	}
	g_guest.esp = STACK;
	g_guest.ebx = 0x11111111u;
	g_guest.esi = 0x22222222u;
	g_guest.edi = 0x33333333u;
	g_guest.ebp = 0x44444444u;
	setenv("FFXI_HEAP_SPILL", "1", 1);
	if (native)
		setenv("FFXI_MCBFAST", "2", 1);
	setup_mcbfast();
	setup_resfast();
	setup_heap_spill(1);
	RT_WRAP(mcb_upper, RT_ORDER_FIRST, made_upper);
	RT_WRAP(mcb_lower, RT_ORDER_FIRST, made_lower);
	if (native) {
		RT_WRAP(mcb_upper, 100, left_mcb_upper);
		RT_WRAP(mcb_lower, 100, left_mcb_lower);
		RT_WRAP(mcb_free, 100, left_mcb_free);
		RT_WRAP(mcb_free_mem, 100, left_mcb_free_mem);
		RT_WRAP(res_find, 100, left_res_find);
		RT_WRAP(res_next, 100, left_res_next);
		RT_WRAP(res_under, 100, left_res_under);
		RT_WRAP(res_prev, 100, left_res_prev);
	}
	RT_HOOK(heap_free, RT_ORDER_NORMAL, on_free);
	RT_HOOK(heap_freed, RT_ORDER_NORMAL, on_freed);
	town(ops);
	note('Z', g_dropped);
	CHECK(!native || !g_res_bad);
	fprintf(stderr,
		"%s: %u loads, %u resources dropped, %u files evicted, %u errors, %u spilled, %u handles at most\n",
		native ? "native" : "the game's", g_loads, g_dropped, g_evicted,
		g_errors, g_spilled[HEAP_ELEM], g_handles);
	if (native)
		fprintf(stderr,
			"native: %u holes at most; left to the game's code: %u makes, %u frees, %u searches, %u unlinks\n",
			g_holes_most, g_left[LEFT_MAKE], g_left[LEFT_FREE],
			g_left[LEFT_FIND], g_left[LEFT_PREV]);
	out->done = 1;
	exit(0);
}

int main(int argc, char **argv)
{
	struct shared *s[2];
	int count = argc > 1 && !strcmp(argv[1], "pages");
	uint64_t all[2] = { 0 }, missed[2] = { 0 };
	uint32_t n, ops = 40000;

	if (getenv("MCBFAST_OPS"))
		ops = (uint32_t)atoi(getenv("MCBFAST_OPS"));
	if (getenv("MCBFAST_FRAMES"))
		g_frames = (uint32_t)atoi(getenv("MCBFAST_FRAMES"));
	setvbuf(stdout, NULL, _IOLBF, 0);
	g_names = argv + 1 + count;
	g_nnames = argc - 1 - count;
	for (int i = 0; i < 2; ++i) {
		int status;
		pid_t p;

		s[i] = mmap(NULL, sizeof(**s), PROT_READ | PROT_WRITE,
			    MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		CHECK(s[i] != MAP_FAILED);
		p = fork();
		CHECK(p >= 0);
		if (!p)
			run(i, count, ops, s[i]);
		CHECK(waitpid(p, &status, 0) == p);
		if (!s[i]->done)
			fprintf(stderr, "run %d stopped, status %x\n", i,
				(unsigned int)status);
	}
	n = s[0]->n < s[1]->n ? s[0]->n : s[1]->n;
	for (uint32_t i = 0; i < n; ++i) {
		if (s[0]->what[i] == s[1]->what[i] &&
		    s[0]->trace[i] == s[1]->trace[i])
			continue;
		fprintf(stderr,
			"result %u differs: the game's %c %08x, native %c %08x\n",
			i, (int)s[0]->what[i], s[0]->trace[i],
			(int)s[1]->what[i], s[1]->trace[i]);
		return 1;
	}
	CHECK(s[0]->n == s[1]->n && s[0]->done && s[1]->done);
	for (int m = 0; count && m < MEASURES; ++m) {
		double a = (double)s[0]->m[m].calls;

		if (!m)
			printf("4 KB pages touched a call: the game's code, native; pages a cache of %u frames misses in 1000 calls\n",
			       g_frames);
		for (int i = 0; i < 2; ++i) {
			all[i] += s[i]->m[m].pages;
			missed[i] += s[i]->m[m].missed;
		}
		if (s[0]->m[m].calls)
			printf("  %-22s %7.0f calls  %8.2f %8.2f  most %5u %5u  missed %8.0f %8.0f\n",
			       MEASURE[m], a, (double)s[0]->m[m].pages / a,
			       (double)s[1]->m[m].pages / a,
			       (unsigned int)s[0]->m[m].most,
			       (unsigned int)s[1]->m[m].most,
			       1000.0 * (double)s[0]->m[m].missed / a,
			       1000.0 * (double)s[1]->m[m].missed / a);
	}
	if (count)
		printf("  all together: touched %llu, %llu; missed %llu, %llu\n",
		       (unsigned long long)all[0], (unsigned long long)all[1],
		       (unsigned long long)missed[0],
		       (unsigned long long)missed[1]);
	printf("mcbfast: %u results the same: passed\n", n);
	return 0;
}
