/* The guest window: pages and heap. See gwin.h. */
#include <stdlib.h>
#include <string.h>

#include "gwin.h"
#include "plat.h"
#include "runtime.h"
#ifdef FFXI_WII
#include "gthread.h"
#include "memsites.h"
#include "mmu_wii.h"
/* Some builds link the allocator without guest threads or a pager. */
#pragma weak gt_holds
#pragma weak xi_mmu_freed
#pragma weak xi_mmu_resident
#pragma weak xi_mmu_zero
static int g_discard_runs;
/* FFXI_WII_HEAPSITES (gheap_sites) */
#define SITES 512u
static struct GheapSite *g_sites;
/* FFXI_WII_GHEAP_OFFPAGE: see struct Run */
static int g_offpage;
/* [granule]: its small run's index in the run table + 1, or 0 */
static uint16_t *g_run_ix;
#endif

unsigned char *rt_guest_base;

#define GRANULE 0x10000u
#if defined(FFXI_WII) && !defined(FFXI_WII_BSS_OLD)
/*
 * The Wii's window is 512 MB, so its tables cover only that: 56 KB of
 * MEM1's .bss instead of 448. FFXI_WII_BSS_OLD (the build's XI_WII_BSS_OLD=1)
 * keeps the 4 GB tables.
 */
#define GRANULES ((uint32_t)(WINDOW / GRANULE))
#else
#define GRANULES 0x10000u /* 4 GB / 64 KB */
#endif
#define PAGE 0x1000u
#define LOW_RESERVED 0x00100000u /* never handed out: null pointer region */
#define HIGH_RESERVED \
	0xFFF00000u /* never handed out: the thunk range and the top */
/* The window's size. iOS: the 2 GB of a 32-bit process (all the game asks for: GetSystemInfo says
 * 0x7FFEFFFF, k32_misc.c), as an app may reserve without the Extended Virtual Addressing entitlement;
 * nothing is handed out above it. The thunks above (thunk.h) are call targets, never memory.
 * FFXI_GUEST_2GB: the same window elsewhere (the Switch, where every committed page is physical memory). */
#if defined(FFXI_WII) || defined(FFXI_FLAT_GUEST)
/* The Wii: the MMU's addresses 0 to 512 MB (mmu_wii.h). Guest addresses are
 * host addresses there, and FFXiMain sits at its own base, 0x10000000.
 * FFXI_FLAT_GUEST: the same window on a 32-bit Linux host (plat_posix.c).
 */
#define WINDOW 0x20000000ull
#elif defined(FFXI_IOS) || defined(FFXI_GUEST_2GB)
#define WINDOW 0x80000000ull
#else
#define WINDOW 0x100000000ull
#endif
#ifdef FFXI_WII
#define RUN_IX ((uint32_t)(WINDOW / GRANULE))
/* Whether a range ending at end (exclusive) reaches past the tables. */
static inline int past_tables(uint64_t end)
{
#ifdef FFXI_WII_BSS_OLD
	(void)end;
	return 0;
#else
	return end > (uint64_t)GRANULES * GRANULE;
#endif
}
#endif

static uint32_t
	g_res[GRANULES]; /* granules in the reservation starting here, else 0 */
#ifdef FFXI_WII
/* On the Wii a used granule holds 1 + its XI_GWKIND_* (region_map.h). */
#endif
static uint8_t g_used[GRANULES]; /* granule belongs to a reservation */
static uint8_t g_committed[GRANULES * (GRANULE / PAGE) / 8];
static volatile uint32_t g_lock;
static uint32_t g_hint = LOW_RESERVED / GRANULE;
static uint32_t g_pages, g_pages_peak,
	g_top; /* committed pages now and at most; end of the highest reservation */

static void lock(void)
{
	while (plat_atomic_cas32(&g_lock, 0, 1) != 0)
		plat_yield();
}

static void unlock(void)
{
	plat_atomic_cas32(&g_lock, 1, 0);
}

#ifdef PLAT_QUIT
void gwin_end(void)
{
#if defined(RT_GUEST_WINDOW)
	if (rt_guest_base)
		plat_unreserve(rt_guest_base, WINDOW + PAGE);
	rt_guest_base = NULL;
#endif
}
#endif

int gwin_init(void)
{
#if defined(RT_GUEST_WINDOW)
	/* the window plus a guard page: an unaligned access at its last byte reaches past it */
	rt_guest_base = (unsigned char *)plat_reserve(WINDOW + PAGE);
	if (!rt_guest_base)
		return 0;
	for (uint32_t g = 0; g < LOW_RESERVED / GRANULE; ++g)
		g_used[g] = 1;
#elif defined(FFXI_WII) || defined(FFXI_FLAT_GUEST)
	if (!plat_window((uint32_t)WINDOW))
		return 0;
	for (uint32_t g = 0; g < LOW_RESERVED / GRANULE; ++g)
		g_used[g] = 1;
#else
	/* Flat (the browser): guest addresses are host addresses, and the host's own memory is everything
     * below PLAT_HOST_TOP. The guest gets what is above it, first fit from the bottom, so the memory
     * (which only grows) tracks the guest's working set. */
	for (uint32_t g = 0; g < PLAT_HOST_TOP / GRANULE; ++g)
		g_used[g] = 1;
	g_hint = PLAT_HOST_TOP / GRANULE;
#endif
	for (uint32_t g = (uint32_t)(WINDOW < HIGH_RESERVED ? WINDOW :
							      HIGH_RESERVED) /
			  GRANULE;
	     g < GRANULES; ++g)
		g_used[g] = 1;
#ifdef FFXI_WII
	const char *discard = getenv("FFXI_WII_GHEAP_DISCARD");

	g_discard_runs = gt_holds && xi_mmu_freed && discard &&
			 !strcmp(discard, "1");
	const char *sites = getenv("FFXI_WII_HEAPSITES");

	const char *offpage = getenv("FFXI_WII_GHEAP_OFFPAGE");

	if (sites && !strcmp(sites, "1"))
		g_sites = (struct GheapSite *)calloc(SITES, sizeof(*g_sites));
	g_offpage = offpage && !strcmp(offpage, "1");
	if (g_sites || g_offpage)
		g_run_ix = (uint16_t *)calloc(RUN_IX, sizeof(*g_run_ix));
	g_offpage = g_offpage && g_run_ix;
#endif
	return 1;
}

static uint32_t granules_for(uint32_t size)
{
	return (uint32_t)(((uint64_t)size + GRANULE - 1) / GRANULE);
}

#ifdef FFXI_WII
/* Set while the heap reserves for itself: memsites.c counts by block. */
static RT_TLS int t_in_heap;
/* What the heap reserves for (XI_GWKIND_*: the pager's faults by region). */
static RT_TLS int t_heap_kind;

#endif
uint32_t gwin_reserve(uint32_t addr, uint32_t size)
{
	uint32_t n = granules_for(size);
	if (!n)
		return 0;
	lock();
	uint32_t start = 0;
	if (addr) {
		start = addr / GRANULE;
		for (uint32_t g = start; g < start + n; ++g)
			if (g >= GRANULES || g_used[g]) {
				unlock();
				return 0;
			}
	} else {
		/* first fit from the hint, then from the bottom */
		for (int pass = 0; pass < 2 && !start; ++pass) {
			uint32_t run = 0;
			for (uint32_t g = pass ? LOW_RESERVED / GRANULE :
						 g_hint;
			     g < GRANULES; ++g) {
				run = g_used[g] ? 0 : run + 1;
				if (run == n) {
					start = g + 1 - n;
					break;
				}
			}
		}
		if (!start) {
			unlock();
			return 0;
		}
#if defined(RT_GUEST_WINDOW)
		g_hint = start + n;
#endif
	}
	for (uint32_t g = start; g < start + n; ++g)
#ifdef FFXI_WII
		g_used[g] = (uint8_t)(1 + (t_in_heap ? t_heap_kind : 0));
#else
		g_used[g] = 1;
#endif
	g_res[start] = n;
	if ((start + n) * GRANULE > g_top)
		g_top = (start + n) * GRANULE;
	unlock();
#ifdef FFXI_WII
	memsites_reserved(start * GRANULE, n * GRANULE, t_in_heap);
#endif
	return start * GRANULE;
}

#ifdef FFXI_WII
/*
 * The most pages the guest may have committed at once: FFXI_GUEST_CAP_MB
 * (0 or unset: no cap). A commit past it fails as VirtualAlloc would, and
 * the first such failure is logged.
 */
static uint32_t cap_pages(void)
{
	static uint32_t cap = ~0u;

	if (cap == ~0u) {
		const char *e = getenv("FFXI_GUEST_CAP_MB");
		uint32_t mb = e ? (uint32_t)strtoul(e, NULL, 10) : 0;

		cap = mb ? mb * (0x100000u / PAGE) : 0;
	}
	return cap;
}

/* Whether committing [lo, hi) would pass the cap. */
static int over_cap(uint32_t lo, uint32_t hi)
{
	static int said;
	uint32_t cap = cap_pages(), fresh = 0;
	int over;

	if (!cap)
		return 0;
	lock();
	for (uint32_t p = lo / PAGE; p < hi / PAGE; ++p)
		fresh += !(g_committed[p >> 3] & (1u << (p & 7)));
	over = g_pages + fresh > cap;
	unlock();
	if (over && !said) {
		said = 1;
		rt_log("[gwin] commit of %u KB at %08x refused: the cap (FFXI_GUEST_CAP_MB) is %u MB, %u MB committed\n",
		       (hi - lo) >> 10, lo, cap / (0x100000u / PAGE),
		       g_pages / (0x100000u / PAGE));
	}
	return over;
}

#endif
int gwin_commit(uint32_t addr, uint32_t size)
{
#ifdef FFXI_WII
	if (past_tables((uint64_t)addr + size))
		return 0;
#endif
	uint32_t lo = addr & ~(PAGE - 1),
		 hi = (uint32_t)(((uint64_t)addr + size + PAGE - 1) &
				 ~(uint64_t)(PAGE - 1));
#ifdef FFXI_WII
	if (over_cap(lo, hi))
		return 0;
#endif
	if (!plat_commit(GUEST_PTR(lo), (size_t)hi - lo))
		return 0;
	lock();
	for (uint32_t p = lo / PAGE; p < hi / PAGE; ++p)
		if (!(g_committed[p >> 3] & (1u << (p & 7))))
			g_committed[p >> 3] |= (uint8_t)(1u << (p & 7)),
				++g_pages;
	if (g_pages > g_pages_peak)
		g_pages_peak = g_pages;
	unlock();
	return 1;
}

void gwin_decommit(uint32_t addr, uint32_t size)
{
#ifdef FFXI_WII
	if (past_tables((uint64_t)addr + 1u))
		return;
	if (past_tables((uint64_t)addr + size))
		size = (uint32_t)((uint64_t)GRANULES * GRANULE - addr);
#endif
	uint32_t lo = addr & ~(PAGE - 1),
		 hi = (uint32_t)(((uint64_t)addr + size + PAGE - 1) &
				 ~(uint64_t)(PAGE - 1));
	plat_decommit(GUEST_PTR(lo), (size_t)hi - lo);
	lock();
	for (uint32_t p = lo / PAGE; p < hi / PAGE; ++p)
		if (g_committed[p >> 3] & (1u << (p & 7)))
			g_committed[p >> 3] &= (uint8_t)~(1u << (p & 7)),
				--g_pages;
	unlock();
}

void gwin_release(uint32_t addr)
{
#ifdef FFXI_WII
	if (past_tables((uint64_t)addr + 1u))
		return;
#endif
	uint32_t start = addr / GRANULE, n = g_res[start];
	if (!n)
		return;
#ifdef FFXI_WII
	memsites_released(start * GRANULE);
#endif
	gwin_decommit(start * GRANULE, n * GRANULE);
	lock();
	for (uint32_t g = start; g < start + n; ++g)
		g_used[g] = 0;
	g_res[start] = 0;
	if (start < g_hint)
		g_hint = start;
	unlock();
}

uint32_t gwin_alloc(uint32_t size)
{
	uint32_t a = gwin_reserve(0, size);
	if (a && !gwin_commit(a, size)) {
		gwin_release(a);
		return 0;
	}
	return a;
}

void gwin_stats(GwinStats *s)
{
	lock();
	s->committed = (uint64_t)g_pages * PAGE;
	s->committed_peak = (uint64_t)g_pages_peak * PAGE;
	s->top = g_top;
	unlock();
}

#ifdef FFXI_WII
/*
 * The kind of the reservation holding addr (XI_GWKIND_*): 0 the guest's own
 * or none, 1 a large heap block's, 2 a size class's run. Read without the
 * lock: it is a byte.
 */
uint8_t gwin_kind(uint32_t addr)
{
	uint8_t u;

	if (past_tables((uint64_t)addr + 1u))
		return 0;
	u = __atomic_load_n(&g_used[addr / GRANULE], __ATOMIC_RELAXED);
	return u > 1 ? (uint8_t)(u - 1) : 0;
}

#endif
int gwin_is_committed(uint32_t addr)
{
#ifdef FFXI_WII
	if (past_tables((uint64_t)addr + 1u))
		return 0;
#endif
	uint32_t p = addr / PAGE;
	return (g_committed[p >> 3] >> (p & 7)) & 1;
}

/* --- heap -------------------------------------------------------------------------------------
 *
 * Each block has an 8-byte header just below it: the requested size, and a tag with the size
 * class (CLASS_LARGE for blocks that own their own reservation). Small blocks are carved from
 * 256 KB runs per class and recycled through a per-class free list threaded through the blocks.
 * Blocks are 8-byte aligned, as the Win32 heap guarantees on x86. */
#define TAG 0x48500000u
#define CLASS_LARGE 0xFFFFu
/* A small block's tag: its class, and above it its FFXI_WII_HEAPSITES site. */
#define CLASS_MASK 0x3Fu
#define SITE_SHIFT 6
#define RUN 0x40000u

static const uint32_t CLASS_SIZE[] = {
	16,   32,   48,	  64,	80,   96,   112,   128,	  144,	 160,
	176,  192,  208,  224,	240,  256,  384,   512,	  768,	 1024,
	1536, 2048, 3072, 4096, 6144, 8192, 12288, 16384, 24576, 32768,
};
#define CLASSES (sizeof CLASS_SIZE / sizeof CLASS_SIZE[0])

static uint32_t g_free[CLASSES], g_bump[CLASSES], g_bump_end[CLASSES];
#ifdef FFXI_WII
/* The class's run was fresh memory (zero); a bump block is handed out once. */
static uint8_t g_bump_fresh[CLASSES];
static struct GheapSmall g_small;
static uint32_t g_small_bytes;

/* Whether touching ea would read it back from the swap file. */
static int page_out(uint32_t ea)
{
	return xi_mmu_resident && !xi_mmu_resident(ea);
}

/*
 * Fresh guest memory reads zero, so a zeroed block cut from it needs no
 * clearing: a large block's own reservation, or a bump block of a run taken
 * fresh. Clearing wrote every page of the block, which the pager then took
 * for changed and wrote to the swap file. Fresh means no page of it was
 * committed when reserved; on the Wii a decommitted page loses its frame
 * and its swap copy. FFXI_WII_HEAPZEROOLD=1 clears them anyway. A recycled
 * block is always cleared.
 */
static int fresh_is_zero(void)
{
	static int on = -1;

	if (on < 0) {
		const char *e = getenv("FFXI_WII_HEAPZEROOLD");

		on = !(e && e[0] == '1');
	}
	return on;
}

/* gwin_alloc, and whether none of its pages was committed before. */
static uint32_t alloc_fresh(uint32_t size, int *fresh)
{
	uint32_t a = gwin_reserve(0, size), none = 1;

	if (!a)
		return 0;
	lock();
	for (uint32_t p = a / PAGE; p < (a + size + PAGE - 1) / PAGE && none;
	     ++p)
		none = !(g_committed[p >> 3] & (1u << (p & 7)));
	unlock();
	if (!gwin_commit(a, size)) {
		gwin_release(a);
		return 0;
	}
	*fresh = (int)none;
	return a;
}
#endif

/*
 * The heap's lock. It is off until a host thread allocates beside the
 * game's (gheap_threaded): the d3d8 worker makes textures while the game's
 * thread runs. Two threads on one free list can hand out the same block
 * twice, and the game then reads our data as its own pointers.
 * It waits rather than spins, because the worker runs at a lower priority
 * than the game's threads.
 */
static uint32_t g_hlock; /* 0 free, 1 held, 2 held with waiters */
static int g_heap_mt;

void gheap_threaded(void)
{
	g_heap_mt = 1;
}

static void hlock(void)
{
	if (!g_heap_mt)
		return;
	uint32_t c = plat_atomic_cas32(&g_hlock, 0, 1);

	while (c != 0) {
		if (c == 2 || plat_atomic_cas32(&g_hlock, 1, 2) != 0)
			plat_wait32(&g_hlock, 2);
		c = plat_atomic_cas32(&g_hlock, 0, 2);
	}
}

static void hunlock(void)
{
	if (!g_heap_mt)
		return;
	if (plat_atomic_cas32(&g_hlock, 1, 0) != 1) {
		plat_atomic_add32(&g_hlock, (uint32_t)-2);
		plat_wake_all32(&g_hlock);
	}
}

#ifdef FFXI_WII
/*
 * The small runs, for FFXI_WII_HEAPSITES and FFXI_WII_GHEAP_OFFPAGE.
 *
 * With OFFPAGE the heap keeps no free list in the blocks. Each run has a bit
 * per block, set while it is handed out, so a free never touches the block
 * and a double free is still ignored. A reuse looks for a free block whose
 * pages need no card read, then takes fresh bump space, and only then a block
 * that is swapped out. Its whole pages are zeroed by the pager (xi_mmu_zero)
 * instead of being read back to be cleared.
 *
 * Runs sit in chunks that never move, so a lookup needs no lock.
 */
struct Run {
	uint32_t base;
	uint32_t *live; /* OFFPAGE: a bit per block, set while handed out */
	uint16_t used; /* blocks the bump pointer has handed out */
	uint16_t nfree; /* blocks below used that are free */
	uint16_t hint; /* the words below it have no free block */
	uint16_t scan; /* where the next search for a resident block starts */
	uint8_t c;
};
#define RUN_CHUNK 64u
#define RUNS_MAX ((uint32_t)(WINDOW / RUN))
static struct Run *g_run_chunk[RUNS_MAX / RUN_CHUNK];
static uint32_t g_nruns;
/* OFFPAGE: each class's runs, and where its search for a free block starts */
struct ClassRuns {
	uint16_t *runs;
	uint16_t n, cap, cursor;
	uint32_t nfree;
};
static struct ClassRuns g_class[CLASSES];
static uint16_t g_bump_run[CLASSES];
static uint32_t g_table_bytes;
/* Blocks and words one search for a resident free block looks at. */
#define FIND_BUDGET 64u

static inline struct Run *run_at(uint32_t i)
{
	return &g_run_chunk[i / RUN_CHUNK][i % RUN_CHUNK];
}

/* The small run holding ea, or NULL. */
static struct Run *run_of(uint32_t ea)
{
	uint32_t g = ea / GRANULE;

	if (!g_run_ix || g >= RUN_IX || !g_run_ix[g])
		return NULL;
	return run_at(g_run_ix[g] - 1u);
}

/* p's block index in run r + 1, if p is a block that was handed out. */
static uint32_t run_block(const struct Run *r, uint32_t p)
{
	uint32_t o = p - 8u - r->base, cs = CLASS_SIZE[r->c];

	return o % cs || o / cs >= r->used ? 0 : o / cs + 1u;
}

static int run_live(const struct Run *r, uint32_t i)
{
	return (r->live[i / 32u] >> (i % 32u)) & 1u;
}

static void table_grow(uint32_t bytes)
{
	g_table_bytes += bytes;
	g_small.tables_kb = (g_table_bytes + 1023u) >> 10;
}

/* Records run base of class c. Returns 0 if OFFPAGE ran out of host memory. */
static int run_add(uint32_t base, unsigned int c)
{
	if (!g_run_ix)
		return 1;
	if (g_nruns >= RUNS_MAX)
		return !g_offpage;
	struct ClassRuns *k = &g_class[c];
	uint32_t words = (RUN / CLASS_SIZE[c] + 31u) / 32u;
	uint32_t *live = NULL;

	if (!g_table_bytes)
		table_grow(RUN_IX * sizeof(*g_run_ix));
	if (!g_run_chunk[g_nruns / RUN_CHUNK]) {
		g_run_chunk[g_nruns / RUN_CHUNK] =
			(struct Run *)calloc(RUN_CHUNK, sizeof(struct Run));
		if (!g_run_chunk[g_nruns / RUN_CHUNK])
			return !g_offpage;
		table_grow(RUN_CHUNK * sizeof(struct Run));
	}
	if (g_offpage) {
		if (k->n == k->cap) {
			uint16_t cap = k->cap ? (uint16_t)(k->cap * 2u) : 4u;
			uint16_t *a =
				(uint16_t *)realloc(k->runs, cap * sizeof(*a));

			if (!a)
				return 0;
			table_grow((cap - k->cap) * sizeof(*a));
			k->runs = a;
			k->cap = cap;
		}
		live = (uint32_t *)calloc(words, sizeof(*live));
		if (!live)
			return 0;
		table_grow(words * sizeof(*live));
		k->runs[k->n++] = (uint16_t)g_nruns;
	}
	struct Run *r = run_at(g_nruns);

	r->base = base;
	r->live = live;
	r->c = (uint8_t)c;
	g_bump_run[c] = (uint16_t)g_nruns++;
	for (uint32_t i = 0; i < RUN / GRANULE; ++i)
		g_run_ix[base / GRANULE + i] = (uint16_t)g_nruns;
	return 1;
}

/* Run r's free blocks in word w: handed out once and not live. */
static uint32_t free_bits(const struct Run *r, uint32_t w)
{
	uint32_t m = ~r->live[w];

	if (w == r->used / 32u)
		m &= (1u << (r->used % 32u)) - 1u;
	return m;
}

/*
 * Whether making a block of total bytes in slot h (cs bytes) would read a
 * page back from the card. The slot's whole pages are zeroed unread, so
 * only its partial first and last pages count.
 */
static int block_out(uint32_t h, uint32_t cs, uint32_t total)
{
	uint32_t end = h + cs, a = h & ~(PAGE - 1u),
		 b = (h + total - 1u) & ~(PAGE - 1u);

	if ((a < h || a + PAGE > end) && page_out(a))
		return 1;
	return b != a && b + PAGE > end && page_out(b);
}

/*
 * A free block of run r: with total 0 the first one, else the first whose
 * making reads no page (block_out), looking at *budget words and blocks at
 * most. Returns its index + 1, or 0.
 */
static uint32_t run_find(struct Run *r, uint32_t total, uint32_t *budget)
{
	uint32_t words = (r->used + 31u) / 32u, cs = CLASS_SIZE[r->c];

	while (r->hint < words && !free_bits(r, r->hint))
		r->hint++;
	if (r->hint >= words)
		return 0;
	if (!total)
		return r->hint * 32u +
		       (uint32_t)__builtin_ctz(free_bits(r, r->hint)) + 1u;
	uint32_t w = r->scan >= r->hint && r->scan < words ? r->scan : r->hint;

	for (uint32_t n = r->hint; n < words && *budget; ++n) {
		uint32_t m = free_bits(r, w);

		--*budget;
		while (m && *budget) {
			uint32_t i = w * 32u + (uint32_t)__builtin_ctz(m);

			--*budget;
			m &= m - 1u;
			if (!block_out(r->base + i * cs, cs, total)) {
				r->scan = (uint16_t)w;
				return i + 1u;
			}
		}
		if (++w == words)
			w = r->hint;
	}
	r->scan = (uint16_t)w;
	return 0;
}

/*
 * A free block of class c, as run_find picks it, and its run in *out.
 * The search for a resident block resumes where the last one stopped.
 */
static uint32_t class_find(unsigned int c, uint32_t total, struct Run **out)
{
	struct ClassRuns *k = &g_class[c];
	uint32_t budget = FIND_BUDGET, at = k->cursor;

	if (!k->nfree)
		return 0;
	for (uint32_t n = 0; n < k->n && budget; ++n) {
		at = (k->cursor + n) % k->n;
		struct Run *r = run_at(k->runs[at]);
		uint32_t i = r->nfree ? run_find(r, total, &budget) : 0;

		if (i) {
			*out = r;
			if (total)
				k->cursor = (uint16_t)at;
			return r->base + (i - 1u) * CLASS_SIZE[c];
		}
	}
	if (total)
		k->cursor = (uint16_t)at;
	return 0;
}

/*
 * Clears bytes 8 to total of block h, whose slot is slot bytes. When a whole
 * page of the slot is out, the pager zeroes the whole pages instead of
 * reading them back. The caller writes the header after.
 */
static void zero_block(uint32_t h, uint32_t slot, uint32_t total)
{
	uint32_t end = h + total, lo = (h + PAGE - 1u) & ~(PAGE - 1u),
		 hi = (h + slot) & ~(PAGE - 1u);
	int out = 0, n = -1;

	if (hi > ((end + PAGE - 1u) & ~(PAGE - 1u)))
		hi = (end + PAGE - 1u) & ~(PAGE - 1u);
	for (uint32_t a = lo; a < hi && !out; a += PAGE)
		out = page_out(a);
	if (out && xi_mmu_zero)
		n = xi_mmu_zero(lo, hi - lo);
	if (n < 0) {
		memset(GUEST_PTR(h + 8), 0, total - 8u);
		return;
	}
	hlock();
	g_small.zero_unread += (uint32_t)n;
	hunlock();
	if (lo > h + 8)
		memset(GUEST_PTR(h + 8), 0, (lo < end ? lo : end) - (h + 8));
	if (hi < end)
		memset(GUEST_PTR(hi), 0, end - hi);
}

static RT_TLS uint32_t t_ret[GHEAP_CHAIN];

int gheap_sites_on(void)
{
	return g_sites != NULL;
}

void gheap_site(const uint32_t *ret)
{
	if (ret)
		memcpy(t_ret, ret, sizeof(t_ret));
	else
		memset(t_ret, 0, sizeof(t_ret));
}

/*
 * Counts a small block of class size bytes to the current site. Returns the
 * site's index + 1, kept in the block's tag so a free can take it back, or 0.
 */
static uint32_t site_count(uint32_t host, uint32_t bytes)
{
	uint32_t h = 2166136261u;

	if (t_ret[0])
		host = 0;
	for (int i = 0; i < GHEAP_CHAIN; ++i)
		h = (h ^ t_ret[i]) * 16777619u;
	h = (h ^ host) * 16777619u;
	hlock();
	for (uint32_t n = 0, i = h % SITES; n < SITES;
	     ++n, i = (i + 1) % SITES) {
		struct GheapSite *s = &g_sites[i];

		if (!s->blocks) {
			memcpy(s->ret, t_ret, sizeof(s->ret));
			s->host = host;
		} else if (s->host != host ||
			   memcmp(s->ret, t_ret, sizeof(s->ret))) {
			continue;
		}
		s->blocks++;
		s->bytes += bytes;
		s->live++;
		s->live_bytes += bytes;
		hunlock();
		return i + 1u;
	}
	hunlock();
	return 0;
}

static uint32_t site_key(const struct GheapSite *s, int by_faults)
{
	return by_faults ? s->fault_us : s->live_bytes;
}

uint32_t gheap_sites(struct GheapSite *out, uint32_t max, int by_faults)
{
	uint32_t n = 0;

	if (!g_sites)
		return 0;
	hlock();
	for (uint32_t i = 0; i < SITES; ++i) {
		const struct GheapSite *s = &g_sites[i];
		uint32_t at;

		if (!s->blocks)
			continue;
		uint32_t key = site_key(s, by_faults);

		if (n < max)
			at = n++;
		else if (key > site_key(&out[max - 1], by_faults))
			at = max - 1;
		else
			continue;
		while (at && site_key(&out[at - 1], by_faults) < key) {
			out[at] = out[at - 1];
			--at;
		}
		out[at] = *s;
	}
	hunlock();
	return n;
}

int gheap_fault(uint32_t ea, uint32_t us)
{
	const struct Run *r = run_of(ea);

	if (!r)
		return 0;
	uint32_t size = CLASS_SIZE[r->c];
	uint32_t h = r->base + (ea - r->base) / size * size;

	/* a block's tag may be on another page, maybe out: not read then */
	if (page_out(h + 4))
		return 2;
	uint32_t tag = rd32(h + 4), site = (tag & 0xFFFFu) >> SITE_SHIFT;

	if ((tag & 0xFFFF0000u) != TAG || (tag & 0xFFFFu) == CLASS_LARGE ||
	    !site)
		return 2;
	uint32_t i = site - 1u;

	hlock();
	g_sites[i].faults++;
	g_sites[i].fault_us += us;
	hunlock();
	return 1;
}

void gheap_small(struct GheapSmall *s)
{
	hlock();
	*s = g_small;
	s->live_kb = g_small_bytes >> 10;
	hunlock();
}
#endif

static unsigned class_for(uint32_t total)
{
	for (unsigned c = 0; c < CLASSES; ++c)
		if (total <= CLASS_SIZE[c])
			return c;
	return CLASS_LARGE;
}

#ifdef FFXI_WII
/* A new bump run for class c, hlock held. Returns 0 if out of memory. */
static int run_new(unsigned int c)
{
	int fresh = 0;

	t_heap_kind = 2;
	uint32_t run = fresh_is_zero() ? alloc_fresh(RUN, &fresh) :
					 gwin_alloc(RUN);

	if (!run)
		return 0;
	if (!run_add(run, c)) {
		gwin_release(run);
		return 0;
	}
	g_bump[c] = run;
	g_bump_end[c] = run + RUN;
	g_bump_fresh[c] = (uint8_t)fresh;
	g_small.runs++;
	return 1;
}

/*
 * A small block of class c for total bytes with OFFPAGE, hlock held: a free
 * block that needs no card read, else bump space, else any free block. A
 * reused block is cleared, and a bump block is if its run was not fresh.
 */
static uint32_t small_take(unsigned int c, uint32_t total, int *zero,
			   int *fresh)
{
	uint32_t cs = CLASS_SIZE[c], h;
	struct Run *r = NULL;

	h = class_find(c, total, &r);
	if (!h && g_bump[c] + cs > g_bump_end[c])
		h = class_find(c, 0, &r);
	if (h) {
		uint32_t i = (h - r->base) / cs;

		r->live[i / 32u] |= 1u << (i % 32u);
		r->nfree--;
		g_class[c].nfree--;
		g_small.reuses++;
		g_small.reuses_out += (uint32_t)block_out(h, cs, total);
		*zero = 1;
		return h;
	}
	if (g_bump[c] + cs > g_bump_end[c] && !run_new(c))
		return 0;
	r = run_at(g_bump_run[c]);
	h = g_bump[c];
	g_bump[c] += cs;
	r->live[r->used / 32u] |= 1u << (r->used % 32u);
	r->used++;
	*fresh = g_bump_fresh[c];
	g_small.bumps++;
	return h;
}

/* heap_alloc with OFFPAGE */
static uint32_t alloc_offpage(uint32_t size, int zero)
{
	uint32_t total = size + 8u, h, slot;
	unsigned int c = class_for(total);
	int fresh = 0;

	if (c == CLASS_LARGE) {
		t_heap_kind = 1;
		h = zero && fresh_is_zero() ? alloc_fresh(total, &fresh) :
					      gwin_alloc(total);
		slot = (total + PAGE - 1u) & ~(PAGE - 1u);
	} else {
		hlock();
		h = small_take(c, total, &zero, &fresh);
		if (h) {
			g_small.live++;
			g_small_bytes += CLASS_SIZE[c];
		}
		hunlock();
		slot = CLASS_SIZE[c];
	}
	if (!h)
		return 0;
	if (zero && !fresh)
		zero_block(h, slot, total);
	wr32(h, size);
	wr32(h + 4, TAG | c);
	return h + 8;
}

/*
 * gheap_free of a small block with OFFPAGE: its run's bits say whether it is
 * live, so its pages are not touched. Returns 0 if p is in no small run.
 */
static int free_offpage(uint32_t p)
{
	struct Run *r = run_of(p - 8);

	if (!r)
		return 0;
	unsigned int c = r->c;
	uint32_t h = p - 8, cs = CLASS_SIZE[c];

	hlock();
	uint32_t i = run_block(r, p);

	/* not a block, or not live: a double free is ignored */
	if (!i-- || !run_live(r, i)) {
		hunlock();
		return 1;
	}
	/*
	 * FFXI_WII_GHEAP_DISCARD: as gheap_free. Before the block is free, so
	 * nothing can take it meanwhile.
	 */
	if (g_discard_runs && c && CLASS_SIZE[c - 1] > PAGE && gt_holds()) {
		uint32_t end = h + CLASS_SIZE[c - 1] + 1;

		xi_mmu_freed(p + 4, end, p + 4, end);
	}
	r->live[i / 32u] &= ~(1u << (i % 32u));
	r->nfree++;
	g_class[c].nfree++;
	if (i / 32u < r->hint)
		r->hint = (uint16_t)(i / 32u);
	g_small.frees++;
	g_small.frees_out += (uint32_t)page_out(h);
	g_small.live--;
	g_small_bytes -= cs;
	/* a site's live count stays high when the tag holding it is out */
	if (g_sites && !page_out(h + 4)) {
		uint32_t site = (rd32(h + 4) & 0xFFFFu) >> SITE_SHIFT;

		if (site) {
			g_sites[site - 1u].live--;
			g_sites[site - 1u].live_bytes -= cs;
		}
	}
	if (memsites_on)
		memsites_unblock(p);
	hunlock();
	return 1;
}

static uint32_t heap_alloc(uint32_t size, int zero);

uint32_t gheap_alloc(uint32_t size, int zero)
{
	uint32_t p;

	t_in_heap = 1;
	p = heap_alloc(size, zero);
	t_in_heap = 0;
	if (g_sites && p && (uint64_t)size + 8 <= CLASS_SIZE[CLASSES - 1]) {
		uint32_t s = site_count(
			(uint32_t)(uintptr_t)__builtin_return_address(0),
			CLASS_SIZE[class_for(size + 8)]);

		wr32(p - 4, rd32(p - 4) | s << SITE_SHIFT);
	}
	if (memsites_on)
		memsites_block(p, size);
	return p;
}

static uint32_t heap_alloc(uint32_t size, int zero)
#else
uint32_t gheap_alloc(uint32_t size, int zero)
#endif
{
	uint64_t total = (uint64_t)size + 8;
	if (total > 0xFFF00000u)
		return 0;
#ifdef FFXI_WII
	if (g_offpage)
		return alloc_offpage(size, zero);
#endif
	unsigned c = class_for((uint32_t)total);
	uint32_t h;
#ifdef FFXI_WII
	int fresh = 0;
#endif
	if (c == CLASS_LARGE) {
#ifdef FFXI_WII
		t_heap_kind = 1;
		h = zero && fresh_is_zero() ?
			    alloc_fresh((uint32_t)total, &fresh) :
			    gwin_alloc((uint32_t)total);
#else
		h = gwin_alloc((uint32_t)total);
#endif
		if (!h)
			return 0;
		wr32(h, size);
		wr32(h + 4, TAG | c);
	} else {
		hlock();
		if (g_free[c]) {
			h = g_free[c];
#ifdef FFXI_WII
			g_small.reuses++;
			g_small.reuses_out += (uint32_t)page_out(h + 8);
#endif
			g_free[c] = rd32(h + 8);
			/*
			 * A recycled block is cleared like new memory. The
			 * game sends some heap blocks it never fills (the 4
			 * bytes after the version in the lobby login), and
			 * what our own code left in them would go out too.
			 */
			zero = 1;
		} else {
			if (g_bump[c] + CLASS_SIZE[c] > g_bump_end[c]) {
#ifdef FFXI_WII
				int run_fresh = 0;

				t_heap_kind = 2;
				uint32_t run =
					fresh_is_zero() ?
						alloc_fresh(RUN, &run_fresh) :
						gwin_alloc(RUN);
#else
				uint32_t run = gwin_alloc(RUN);
#endif

				if (!run) {
					hunlock();
					return 0;
				}
				g_bump[c] = run;
				g_bump_end[c] = run + RUN;
#ifdef FFXI_WII
				g_bump_fresh[c] = (uint8_t)run_fresh;
				g_small.runs++;
				run_add(run, c);
#endif
			}
			h = g_bump[c];
			g_bump[c] += CLASS_SIZE[c];
#ifdef FFXI_WII
			fresh = g_bump_fresh[c];
			g_small.bumps++;
#endif
		}
#ifdef FFXI_WII
		g_small.live++;
		g_small_bytes += CLASS_SIZE[c];
#endif
		/* The header too: freeing this block reads it. */
		wr32(h, size);
		wr32(h + 4, TAG | c);
		hunlock();
	}
#ifdef FFXI_WII
	if (zero && !fresh)
#else
	if (zero)
#endif
		memset(GUEST_PTR(h + 8), 0, size);
	return h + 8;
}

static int live(uint32_t p)
{
#ifdef FFXI_WII
	const struct Run *r = g_offpage && p >= 8 ? run_of(p - 8) : NULL;

	if (r) {
		uint32_t i = run_block(r, p);

		return i && run_live(r, i - 1u);
	}
#endif
	return p >= 8 && gwin_is_committed(p - 8) &&
	       (rd32(p - 4) & 0xFFFF0000u) == TAG;
}

void gheap_free(uint32_t p)
{
#ifdef FFXI_WII
	if (g_offpage && p && free_offpage(p))
		return;
	int out = p >= 8 && page_out(p - 8);
#endif
	if (!p || !live(p))
		return;
	uint32_t h = p - 8;

	hlock();
	if ((rd32(h + 4) & 0xFFFF0000u) != TAG) {
		hunlock(); /* the other thread freed it first */
		return;
	}
	uint32_t tag = rd32(h + 4) & 0xFFFFu;
	unsigned int c = tag == CLASS_LARGE ? CLASS_LARGE : tag & CLASS_MASK;
	wr32(h + 4, 0); /* no longer live: a double free is ignored */
#ifdef FFXI_WII
	if (memsites_on)
		memsites_unblock(p);
#endif
	if (c != CLASS_LARGE) {
#ifdef FFXI_WII
		g_small.frees++;
		g_small.frees_out += (uint32_t)out;
		if (g_sites && tag >> SITE_SHIFT) {
			struct GheapSite *s =
				&g_sites[(tag >> SITE_SHIFT) - 1u];

			s->live--;
			s->live_bytes -= CLASS_SIZE[c];
		}
		g_small.live--;
		g_small_bytes -= c < CLASSES ? CLASS_SIZE[c] : 0;
		/*
		 * FFXI_WII_GHEAP_DISCARD=1: a freed block's whole pages go to
		 * the pager to drop. The smallest request in this class is
		 * CLASS_SIZE[c - 1] + 1 with the 8-byte header, and reuse
		 * clears only the bytes asked for, so a later grow in place
		 * that does not zero could show the tail: only that much is
		 * given, past the list link. The pager rounds inward.
		 */
		if (g_discard_runs && c && c < CLASSES &&
		    CLASS_SIZE[c - 1] > PAGE && gt_holds()) {
			uint32_t end = h + CLASS_SIZE[c - 1] + 1;

			xi_mmu_freed(p + 4, end, p + 4, end);
		}
#endif
		wr32(h + 8, g_free[c]);
		g_free[c] = h;
	}
	hunlock();
	if (c == CLASS_LARGE)
		gwin_release(h);
}

uint32_t gheap_size(uint32_t p)
{
	return live(p) ? rd32(p - 8) : ~0u;
}

uint32_t gheap_realloc(uint32_t p, uint32_t size, int zero, int in_place_only)
{
	if (!p)
		return in_place_only ? 0 : gheap_alloc(size, zero);
	if (!live(p))
		return 0;
	uint32_t old = rd32(p - 8);
	uint32_t tag = rd32(p - 4) & 0xFFFFu;
	unsigned int c = tag == CLASS_LARGE ? CLASS_LARGE : tag & CLASS_MASK;
	uint64_t capacity =
		c == CLASS_LARGE ?
#ifdef FFXI_WII
			(past_tables((uint64_t)p - 7u) ?
				 0 :
				 (uint64_t)g_res[(p - 8) / GRANULE] * GRANULE) :
#else
			(uint64_t)g_res[(p - 8) / GRANULE] * GRANULE :
#endif
			CLASS_SIZE[c];
	if ((uint64_t)size + 8 <= capacity) {
		if (c == CLASS_LARGE &&
		    !gwin_commit(
			    p - 8,
			    size + 8)) /* the reservation's tail may not be committed yet */
			return 0;
		if (zero && size > old)
			memset(GUEST_PTR(p + old), 0, size - old);
		wr32(p - 8, size);
#ifdef FFXI_WII
		if (memsites_on)
			memsites_block(p, size);
#endif
		return p;
	}
	if (in_place_only)
		return 0;
	uint32_t q = gheap_alloc(size, zero);
	if (!q)
		return 0;
	memcpy(GUEST_PTR(q), GUEST_PTR(p), old < size ? old : size);
	gheap_free(p);
	return q;
}

uint32_t gheap_strdup(const char *s)
{
	uint32_t n = (uint32_t)strlen(s) + 1;
	uint32_t p = gheap_alloc(n, 0);
	if (p)
		memcpy(GUEST_PTR(p), s, n);
	return p;
}
