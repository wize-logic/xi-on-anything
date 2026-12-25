/*
 * The game's block heaps without their cold pages (FFXI_MCBFAST=1). Included
 * by ps2limits.inc, before heap_spill.inc.
 *
 * Each heap is a chain of blocks. A block's 0x20-byte header holds
 *
 *   +4 in use       +8 next block       +0xc previous block
 *   +0x10 next free block               +0x14 previous free block
 *
 * To link a freed block, the game reads every header up to the nearest free
 * block on each side. Its makers and its largest-block question read the
 * header of each free block. On the Wii most of those pages are in the swap
 * file.
 *
 * Here the free blocks ("holes") are also in a table, sorted by address. The
 * makers, the free and the question work from it. +4, +8 and +0xc stay right
 * in guest memory, for the zone-change visitor, compaction and the host. The
 * free links at +0x10 and +0x14 are not kept: only the replaced functions
 * read them. mcb_stop writes them all again and gives the heaps back to the
 * game's own code, when the table is full or does not match a header.
 *
 * The guest lock is held in every function here.
 */
#if defined(FFXI_WRAP_MCB_UPPER) && defined(FFXI_WRAP_MCB_LOWER) &&       \
	defined(FFXI_WRAP_MCB_FREE) && defined(FFXI_WRAP_MCB_FREE_MEM) && \
	defined(FFXI_WRAP_MCB_INIT) && defined(FFXI_WRAP_MCB_MAX) &&      \
	defined(FFXI_MCB_ASK) && defined(FFXI_MCB_OWNER)
#define HAVE_MCBFAST 1
extern GuestFn rt_wrap_mcb_upper, rt_wrap_mcb_lower, rt_wrap_mcb_free;
extern GuestFn rt_wrap_mcb_free_mem, rt_wrap_mcb_init, rt_wrap_mcb_max;
extern const GuestFn rt_orig_mcb_upper, rt_orig_mcb_lower, rt_orig_mcb_free;
extern const GuestFn rt_orig_mcb_free_mem, rt_orig_mcb_init, rt_orig_mcb_max;
extern GuestFn rt_hook_heap_free, rt_hook_heap_freed;

/* A full Data heap had 700 holes. */
#ifndef MCB_HOLES
#define MCB_HOLES 4096u
#endif
#define MCB_HEAPS 5u
#define MCB_HEADER 0x20u

struct mcb_hole {
	uint32_t at, end; /* its header, the next block's header */
};
static struct mcb_hole *g_hole;
static uint32_t g_holes, g_holes_most;
static struct {
	uint32_t head, tail; /* the first header and the last */
} g_mcb_heap[MCB_HEAPS];
static uint32_t g_mcb_heaps;
static int g_mcb_on;

/* The first hole at or above a. */
static uint32_t mcb_hole_from(uint32_t a)
{
	uint32_t lo = 0, hi = g_holes;

	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2u;

		if (g_hole[mid].at < a)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return lo;
}

static void mcb_hole_drop(uint32_t i, uint32_t n)
{
	memmove(g_hole + i, g_hole + i + n,
		(g_holes - i - n) * sizeof(*g_hole));
	g_holes -= n;
}

static void mcb_hole_add(uint32_t i, uint32_t at, uint32_t end)
{
	memmove(g_hole + i + 1, g_hole + i, (g_holes - i) * sizeof(*g_hole));
	g_hole[i] = (struct mcb_hole){ at, end };
	if (++g_holes > g_holes_most)
		g_holes_most = g_holes;
}

/* The heap header b is in, its last header left out, or MCB_HEAPS. */
static uint32_t mcb_heap_of(uint32_t b)
{
	for (uint32_t k = 0; k < g_mcb_heaps; ++k)
		if (b >= g_mcb_heap[k].head && b < g_mcb_heap[k].tail)
			return k;
	return MCB_HEAPS;
}

/*
 * Where the makers need not look. For each size class, no hole that large
 * starts below low or at high or above. A crowd's spells made the makers walk
 * a thousand holes for each block. A larger class never has the wider range,
 * so a note stops at the first class it does not move.
 */
enum { MCB_CLASSES = 52, MCB_LEAST = 64 };
static struct {
	uint32_t low[MCB_CLASSES], high[MCB_CLASSES];
} g_mcb_near[MCB_HEAPS];

/* two classes to a power of two, from MCB_LEAST */
static inline uint32_t mcb_class(uint32_t size)
{
	const uint32_t e = rt_bsr32(size);

	return (e - 6u) * 2u + (size >> (e - 1u) & 1u);
}

static inline uint32_t mcb_class_least(uint32_t c)
{
	return (2u + (c & 1u)) << (5u + c / 2u);
}

/* A hole new at this place, or larger than it was. */
static void mcb_near_note(uint32_t at, uint32_t end)
{
	const uint32_t k = mcb_heap_of(at);

	if (k == MCB_HEAPS || end - at < MCB_LEAST)
		return;
	for (uint32_t c = mcb_class(end - at) + 1u; c--;) {
		uint32_t *low = &g_mcb_near[k].low[c];
		uint32_t *high = &g_mcb_near[k].high[c];

		if (*low <= at && *high > at)
			break;
		if (*low > at)
			*low = at;
		if (*high <= at)
			*high = at + 1u;
	}
}

/* The first hole of at least want bytes in heap k, NULL none. */
static struct mcb_hole *mcb_find_low(uint32_t k, uint32_t want)
{
	const uint32_t c = mcb_class(want), least = mcb_class_least(c);
	uint32_t *low = g_mcb_near[k].low, seen = g_mcb_heap[k].tail;
	struct mcb_hole *h = NULL;

	for (uint32_t i = mcb_hole_from(low[c]);
	     i < g_holes && g_hole[i].at < g_mcb_heap[k].tail; ++i) {
		const uint32_t size = g_hole[i].end - g_hole[i].at;

		if (size >= least && g_hole[i].at < seen)
			seen = g_hole[i].at;
		if (size >= want) {
			h = &g_hole[i];
			break;
		}
	}
	for (uint32_t j = c; j < MCB_CLASSES && low[j] < seen; ++j)
		low[j] = seen;
	return h;
}

/* The last one. */
static struct mcb_hole *mcb_find_high(uint32_t k, uint32_t want)
{
	const uint32_t c = mcb_class(want), least = mcb_class_least(c);
	uint32_t *high = g_mcb_near[k].high, seen = g_mcb_heap[k].head;
	struct mcb_hole *h = NULL;

	for (uint32_t i = mcb_hole_from(high[c]);
	     i-- && g_hole[i].at >= g_mcb_heap[k].head;) {
		const uint32_t size = g_hole[i].end - g_hole[i].at;

		if (size >= least && g_hole[i].at >= seen)
			seen = g_hole[i].at + 1u;
		if (size >= want) {
			h = &g_hole[i];
			break;
		}
	}
	for (uint32_t j = c; j < MCB_CLASSES && high[j] > seen; ++j)
		high[j] = seen;
	return h;
}

static uint32_t mcb_link_free(uint32_t from, uint32_t to)
{
	if (from != to) {
		wr32(from + 0x10u, to);
		wr32(to + 0x14u, from);
	}
	return to;
}

/*
 * Back to the game's code for the rest of the run. Its free list is each
 * heap's first header, the holes and the last header, linked in that order.
 * trusted: the table is right. Else the headers are walked, which is slow.
 */
static void mcb_stop(const char *why, int trusted)
{
	g_mcb_on = 0;
	for (uint32_t k = 0; k < g_mcb_heaps; ++k) {
		uint32_t head = g_mcb_heap[k].head, tail = g_mcb_heap[k].tail;
		uint32_t last = head, i = mcb_hole_from(head), b = head;

		if (trusted) {
			for (; i < g_holes && g_hole[i].at < tail; ++i)
				last = mcb_link_free(last, g_hole[i].at);
		} else {
			while (b < tail) {
				uint32_t next = rd32(b + 8u);

				if (!rd32(b + 4u))
					last = mcb_link_free(last, b);
				if (next <= b || next > tail)
					break;
				b = next;
			}
		}
		mcb_link_free(last, tail);
	}
	fprintf(stderr,
		"[mcbfast] off: %s (%u holes, %u at most). The game's own block code runs from here\n",
		why, g_holes, g_holes_most);
}

/*
 * mcb_upper(0x20, first header, last header, compacting) takes the low end of
 * the first hole that fits. mcb_lower takes the high end of the last one. A
 * hole always keeps a header, as in the game, so its size can reach 0.
 * Returns 0 for the game's own code.
 */
static int mcb_make(Guest *g, int lower)
{
	uint32_t head = rt_arg(g, 1), tail = rt_arg(g, 2);
	uint32_t n = (rt_arg(g, 0) + rd32(FFXI_MCB_ASK) + 0xfu) & ~0xfu;
	uint32_t k = mcb_heap_of(head), b, rest, end, need;
	struct mcb_hole *h = NULL;

	if (!g_mcb_on || k == MCB_HEAPS)
		return 0;
	if (head != g_mcb_heap[k].head || tail != g_mcb_heap[k].tail) {
		mcb_stop("a part of a heap asked for", 1);
		return 0;
	}
	need = (n < 0x20u ? 0x20u : n) + MCB_HEADER;
	if (n < 0x80000000u)
		h = lower ? mcb_find_high(k, need + MCB_HEADER) :
			    mcb_find_low(k, need + MCB_HEADER);
	if (h && (rd32(h->at + 4u) || rd32(h->at + 8u) != h->end)) {
		mcb_stop("a hole's header is not as noted", 0);
		return 0;
	}
	wr32(FFXI_MCB_ASK, 0);
	if (!h) {
		rt_return(g, 0, 0);
		return 1;
	}
	end = h->end;
	if (lower) {
		b = end - need;
		wr32(b + 8u, end);
		wr32(b + 0xcu, h->at);
		wr32(end + 0xcu, b);
		wr32(h->at + 8u, b);
		h->end = b;
	} else {
		b = h->at;
		rest = b + need;
		wr32(rest + 4u, 0);
		wr32(rest + 8u, end);
		wr32(rest + 0xcu, b);
		wr32(end + 0xcu, rest);
		wr32(b + 8u, rest);
		h->at = rest;
		mcb_near_note(rest, end);
	}
	wr32(b + 4u, 1);
	wr32(b + 0x18u, rd32(b + 0x18u) & ~3u);
	wr32(b + 0x1cu, rd32(FFXI_MCB_OWNER));
	rt_return(g, b, 0);
	return 1;
}

static void mcb_upper_fast(Guest *g)
{
	if (!mcb_make(g, 0))
		RT_NEXT(mcb_upper, mcb_upper_fast, g);
}

static void mcb_lower_fast(Guest *g)
{
	if (!mcb_make(g, 1))
		RT_NEXT(mcb_lower, mcb_lower_fast, g);
}

/*
 * Frees block b, where the table has room for one more hole. Returns the free
 * block that holds it, or 0 with nothing changed when the table is wrong.
 */
static uint32_t mcb_give(uint32_t b, uint32_t tail)
{
	uint32_t end = rd32(b + 8u), i = mcb_hole_from(b), m = b;
	int before = i && g_hole[i - 1u].end == b;
	int after = i < g_holes && g_hole[i].at == end;

	if (end <= b || end > tail || (i && g_hole[i - 1u].end > b) ||
	    (i < g_holes && g_hole[i].at < end)) {
		mcb_stop("a freed block overlaps a hole", 0);
		return 0;
	}
	if (before) {
		m = g_hole[i - 1u].at;
		if (rd32(m + 4u) || rd32(m + 8u) != b) {
			mcb_stop("a hole's header is not as noted", 0);
			return 0;
		}
	}
	wr32(b + 4u, 0);
	if (after)
		end = g_hole[i].end;
	if (before) {
		g_hole[i - 1u].end = end;
		if (after)
			mcb_hole_drop(i, 1);
	} else if (after) {
		g_hole[i].at = b;
	} else {
		mcb_hole_add(i, b, end);
		mcb_near_note(b, end);
		return b;
	}
	mcb_near_note(m, end);
	wr32(m + 8u, end);
	wr32(end + 0xcu, m);
	return m;
}

/* The free's own work, with the hooks the game's code has at both ends. */
static int mcb_free_native(Guest *g, uint32_t b)
{
	uint32_t k, m = b;

	if (!g_mcb_on)
		return 0;
	k = mcb_heap_of(b);
	if (k == MCB_HEAPS)
		return 0;
	if (g_holes == MCB_HOLES) {
		mcb_stop("the table is full", 1);
		return 0;
	}
	wr32(g->esp + 4u, b);
	if (rt_hook_heap_free)
		rt_hook_heap_free(g);
	if (rd32(b + 4u)) {
		m = mcb_give(b, g_mcb_heap[k].tail);
		if (!m) {
			/* the hook has run: the game's free without it */
			GuestFn hook = rt_hook_heap_free;

			rt_hook_heap_free = NULL;
			rt_orig_mcb_free(g);
			rt_hook_heap_free = hook;
			return 1;
		}
	}
	g->eax = m;
	if (rt_hook_heap_freed)
		rt_hook_heap_freed(g);
	g->esp += 4u;
	return 1;
}

/* (header) */
static void mcb_free_fast(Guest *g)
{
	if (!mcb_free_native(g, rt_arg(g, 0)))
		RT_NEXT(mcb_free, mcb_free_fast, g);
}

/* (the block's memory): the same free, past its header */
static void mcb_free_mem_fast(Guest *g)
{
	if (!mcb_free_native(g, rt_arg(g, 0) - MCB_HEADER))
		RT_NEXT(mcb_free_mem, mcb_free_mem_fast, g);
}

/* The largest free block's size: (first header, last header). */
static void mcb_max_fast(Guest *g)
{
	uint32_t head = rt_arg(g, 0), tail = rt_arg(g, 1), most = 0;

	if (!g_mcb_on || mcb_heap_of(head) == MCB_HEAPS) {
		RT_NEXT(mcb_max, mcb_max_fast, g);
		return;
	}
	for (uint32_t i = mcb_hole_from(head);
	     i < g_holes && g_hole[i].at < tail; ++i) {
		uint32_t size = g_hole[i].end - g_hole[i].at - MCB_HEADER;

		if (size > most)
			most = size;
	}
	rt_return(g, most, 0);
}

/*
 * The game makes a heap of one hole: (memory, bytes, where the first header's
 * address goes, where the last one's goes).
 */
static void mcb_init_fast(Guest *g)
{
	uint32_t at = rt_arg(g, 2), to = rt_arg(g, 3), head, tail, i, n = 0;

	RT_NEXT(mcb_init, mcb_init_fast, g);
	head = rd32(at);
	tail = rd32(to);
	if (!g_mcb_on)
		return;
	for (i = 0; i < g_mcb_heaps; ++i)
		if (g_mcb_heap[i].head < tail && head < g_mcb_heap[i].tail)
			break;
	if (i == MCB_HEAPS || tail <= head) {
		mcb_stop("a heap that does not fit the table", 1);
		return;
	}
	g_mcb_heap[i].head = head;
	g_mcb_heap[i].tail = tail;
	g_mcb_heaps += i == g_mcb_heaps;
	for (uint32_t c = 0; c < MCB_CLASSES; ++c) {
		g_mcb_near[i].low[c] = head;
		g_mcb_near[i].high[c] = tail;
	}
	i = mcb_hole_from(head);
	while (i + n < g_holes && g_hole[i + n].at < tail)
		++n;
	mcb_hole_drop(i, n);
	if (g_holes == MCB_HOLES)
		mcb_stop("the table is full", 1);
	else
		mcb_hole_add(i, head, tail);
}

/* Header b's in-use word, read only when the table cannot tell. */
static inline uint32_t mcbfast_used(uint32_t b)
{
	uint32_t i;

	if (!g_mcb_on || mcb_heap_of(b) == MCB_HEAPS)
		return rd32(b + 4u);
	i = mcb_hole_from(b);
	return i == g_holes || g_hole[i].at != b;
}

/*
 * The first free block over bytes in the heap that starts at head: its size,
 * or 0 when there is none. *known is 0 when the table is not in use.
 */
static inline uint32_t mcbfast_free_over(uint32_t head, uint32_t bytes,
					 int *known)
{
	uint32_t k = mcb_heap_of(head);

	*known = g_mcb_on && k != MCB_HEAPS;
	if (!*known)
		return 0;
	for (uint32_t i = mcb_hole_from(head);
	     i < g_holes && g_hole[i].at < g_mcb_heap[k].tail; ++i) {
		uint32_t size = g_hole[i].end - g_hole[i].at - MCB_HEADER;

		if (size > bytes)
			return size;
	}
	return 0;
}

/* Before the game makes its heaps. */
static void setup_mcbfast(void)
{
	const char *e = getenv("FFXI_MCBFAST");

	if (!e || (*e != '1' && *e != '2'))
		return;
	g_hole = malloc(MCB_HOLES * sizeof(*g_hole));
	if (!g_hole) {
		fprintf(stderr, "[mcbfast] no memory for the table: off\n");
		return;
	}
	g_mcb_on = 1;
	/* behind heap_spill, which asks another heap when this one is full */
	RT_WRAP(mcb_upper, RT_ORDER_LATE, mcb_upper_fast);
	RT_WRAP(mcb_lower, RT_ORDER_LATE, mcb_lower_fast);
	RT_WRAP(mcb_free, RT_ORDER_LATE, mcb_free_fast);
	RT_WRAP(mcb_free_mem, RT_ORDER_LATE, mcb_free_mem_fast);
	RT_WRAP(mcb_init, RT_ORDER_LATE, mcb_init_fast);
	RT_WRAP(mcb_max, RT_ORDER_LATE, mcb_max_fast);
	fprintf(stderr,
		"[mcbfast] the heaps' free blocks in a table of %u, %u KB (FFXI_MCBFAST=%s)\n",
		MCB_HOLES, (uint32_t)(MCB_HOLES * sizeof(*g_hole)) >> 10, e);
}
#else
static inline uint32_t mcbfast_used(uint32_t b)
{
	return rd32(b + 4u);
}

static inline uint32_t mcbfast_free_over(uint32_t head, uint32_t bytes,
					 int *known)
{
	(void)head;
	(void)bytes;
	*known = 0;
	return 0;
}

static void setup_mcbfast(void)
{
	if (getenv("FFXI_MCBFAST"))
		fprintf(stderr,
			"[mcbfast] build %s has no wraps for it: FFXI_MCBFAST does nothing\n",
			FFXI_BUILD);
}
#endif
