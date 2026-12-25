/*
 * What the game's heaps hold, and what the Data heap does when it is full
 * (heap_spill). Included by ps2limits.inc.
 */

/*
 * Heap k's blocks in address order. A block's 0x20-byte header has +4
 * nonzero while in use and +8 the next header. mb: used, free and largest
 * free MB, then the block count.
 */
static void heap_walk(int k, double mb[4])
{
	uint32_t b = rd32(FFXI_HEAP_RANGES + 8u * (uint32_t)k);
	uint32_t end = rd32(FFXI_HEAP_RANGES + 8u * (uint32_t)k + 4);
	uint32_t used = 0, free_ = 0, largest = 0, n = 0;

	while (b && b < end && n++ < 2000000u) {
		uint32_t next = rd32(b + 8);
		uint32_t size;

		if (next <= b || next > end)
			break;
		size = next - b - 0x20u;
		if (rd32(b + 4)) {
			used += size;
		} else {
			free_ += size;
			if (size > largest)
				largest = size;
		}
		b = next;
	}
	mb[0] = used / 1048576.0;
	mb[1] = free_ / 1048576.0;
	mb[2] = largest / 1048576.0;
	mb[3] = n;
}

#if defined(FFXI_WRAP_MCB_UPPER) && defined(FFXI_WRAP_MCB_LOWER) && \
	defined(FFXI_MCB_ASK) && defined(FFXI_MCB_NOP_VT) &&        \
	defined(HAVE_HEAP_LOG)
#define HAVE_HEAP_LIVE 1
/*
 * The Data, Elem and Extend heaps' live blocks, counted as the game makes and
 * frees them. A walk would fault swapped pages in during play. lent is the
 * part of a heap that holds Data blocks (heap_spill). Sizes include the
 * headers. The guest lock is held at every change.
 */
enum { HEAP_DATA, HEAP_ELEM, HEAP_EXTEND, HEAPS_LIVE };
static struct heap_live {
	uint32_t bytes, blocks, lent;
} g_live[HEAPS_LIVE];
/* a full Elem heap sent a block to Extend: look at the heaps once a zone */
static int g_kinds_due;

/* A walk found no big free Data block, and no free has made one since. */
static int g_big_none;

static struct heap_live *heap_live_of(uint32_t b)
{
	for (uint32_t k = 0; k < HEAPS_LIVE; ++k)
		if (b >= rd32(FFXI_HEAP_RANGES + 8u * k) &&
		    b < rd32(FFXI_HEAP_RANGES + 8u * k + 4u))
			return &g_live[k];
	return NULL;
}

static uint32_t mcb_bytes(uint32_t b)
{
	uint32_t next = rd32(b + 8u);

	return next > b ? next - b : 0u;
}

/* The two Data kinds' vtables are neighbours, 0x18 bytes apart. */
static int mcb_is_data(uint32_t b)
{
	return rd32(b) == FFXI_MCB_NOP_VT || rd32(b) == FFXI_MCB_NOP_VT - 0x18u;
}

static void sub_floor(uint32_t *v, uint32_t n)
{
	*v -= n < *v ? n : *v;
}

/* Heap k was walked: mb is what it holds. */
static void heap_live_walked(uint32_t k, double mb)
{
	g_live[k].bytes = (uint32_t)(mb * 1048576.0);
	if (k == HEAP_DATA)
		g_big_none = 0;
	if (g_live[k].lent > g_live[k].bytes)
		g_live[k].lent = g_live[k].bytes;
}

/*
 * A free block of the Data heap over 1 MB, for the PS2's mem_alert and its
 * character cap. The PS2 looks through the heap every frame. Here that would
 * fault most of it in from the swap file, so one such block is followed as the
 * game makes and frees its neighbours. It may not be the first in the heap.
 */
#define BIG_FREE 0x100000u
#ifndef BIG_UNKNOWN
#define BIG_UNKNOWN 1u
#endif
static uint32_t g_big_at;

/* The size of the free Data block at b if over 1 MB, else 0. */
static uint32_t big_free_at(uint32_t b)
{
	uint32_t end = rd32(FFXI_HEAP_RANGES + 4u), next;

	if (b < rd32(FFXI_HEAP_RANGES) || b >= end || rd32(b + 4u))
		return 0;
	next = rd32(b + 8u);
	if (next <= b || next > end || next - b <= BIG_FREE + 0x20u)
		return 0;
	return next - b - 0x20u;
}

static void big_note(uint32_t b)
{
	if ((!g_big_at || b < g_big_at) && big_free_at(b)) {
		g_big_at = b;
		g_big_none = 0;
	}
}

/* A free left one free block, from m up to next. */
static void big_freed(uint32_t m, uint32_t next)
{
	if (g_big_at >= m && g_big_at < next)
		g_big_at = 0;
	big_note(m);
}

/* b was made: what is left of the free block it came from is beside it. */
static void big_made(uint32_t b)
{
	if (g_big_at && !big_free_at(g_big_at))
		g_big_at = 0;
	big_note(rd32(b + 0xcu));
	big_note(rd32(b + 8u));
}

/*
 * That block's size, 0 when there is none, or BIG_UNKNOWN. When it goes there
 * may be another: the counts can say no, else the heap is walked, every 10 s at
 * most.
 */
static uint32_t data_big_free(uint64_t now)
{
	static uint64_t walked;
	uint32_t b = rd32(FFXI_HEAP_RANGES), end = rd32(FFXI_HEAP_RANGES + 4u);
	uint32_t n = 0, size;
	int known;

	size = mcbfast_free_over(b, BIG_FREE, &known);
	if (known)
		return size;
	size = g_big_at ? big_free_at(g_big_at) : 0;
	if (size)
		return size;
	g_big_at = 0;
	if (!b || b >= end)
		return BIG_UNKNOWN;
	if (g_big_none || g_live[HEAP_DATA].bytes + BIG_FREE >= end - b)
		return 0;
	if (walked && now - walked < 10000u)
		return BIG_UNKNOWN;
	walked = now;
	while (b < end && n++ < 1000000u) {
		uint32_t next = rd32(b + 8u);

		size = big_free_at(b);
		if (size) {
			g_big_at = b;
			return size;
		}
		if (next <= b || next > end)
			break;
		b = next;
	}
	g_big_none = 1;
	return 0;
}

static void heap_live_made(uint32_t b)
{
	struct heap_live *h = heap_live_of(b);

	if (!h)
		return;
	h->bytes += mcb_bytes(b);
	h->blocks++;
	if (h == &g_live[HEAP_DATA])
		big_made(b);
}

static void heap_live_freed(uint32_t b)
{
	struct heap_live *h = heap_live_of(b);

	if (!h)
		return;
	sub_floor(&h->bytes, mcb_bytes(b));
	sub_floor(&h->blocks, 1);
	if (h != &g_live[HEAP_DATA] && mcb_is_data(b))
		sub_floor(&h->lent, mcb_bytes(b));
}

/*
 * heap_spill: the PS2's EmergencyCreateMcb, its second step. When the Data
 * heap has no free block big enough, the PS2 takes one from the Elem heap.
 * The PC client reports 0x7d2 instead, and its cache then waits for ever
 * when nothing can be freed (a 7.4 MB zone load in a full 28 MB heap).
 *
 * The PS2 takes it from Elem's high end, whichever maker was called.
 *
 * A long stay in a crowded town fills Elem too. The PS2 then drops a load and
 * tries again. Here the Extend heap is asked next, as most of its 16 MB is
 * idle. That heap is this client's alone. EXTEND_KEEP stays free for its own
 * blocks, up to 2.9 MB each. They are taken from its high end, so Data's come
 * from the low end.
 *
 * The game's two block makers are wrapped: mcb_upper (kind 0) and
 * mcb_lower (kind 1 and every other heap). Their arguments are (0x20, the
 * heap's first block, its last block, compacting). The size asked sits in
 * FFXI_MCB_ASK, which the maker adds and clears. A block may live in any
 * heap: the game frees it by its neighbours alone, and the zone-change
 * visitor walks every heap. Compaction moves blocks inside one heap and is
 * left alone. Elem into Data is not taken: the effects' allocator has its
 * own fallback. FFXI_HEAP_SPILL=0 turns it off.
 */
#define EXTEND_KEEP (4u << 20)
extern GuestFn rt_wrap_mcb_upper, rt_wrap_mcb_lower;
extern const GuestFn rt_orig_mcb_upper, rt_orig_mcb_lower;
static uint32_t g_spilled[HEAPS_LIVE], g_spill_failed;
/* The Data block being made is better off in Extend (ps2load.inc). */
static RT_TLS int t_extend_first;

/*
 * The count is checked by a walk before the first loan, when Extend holds a
 * few blocks, and before a refusal, every 10 s at most: the game hangs then.
 */
static int extend_has_room(uint32_t bytes)
{
	static uint64_t walked;
	uint32_t size = rd32(FFXI_HEAP_RANGES + 8u * HEAP_EXTEND + 4u) -
			rd32(FFXI_HEAP_RANGES + 8u * HEAP_EXTEND);
	uint64_t want = (uint64_t)bytes + EXTEND_KEEP, now;

	if (g_live[HEAP_EXTEND].lent &&
	    g_live[HEAP_EXTEND].bytes + want <= size)
		return 1;
	now = rt_monotonic_ns() / 1000000ull;
	if (!g_live[HEAP_EXTEND].lent || now - walked >= 10000u) {
		double mb[4];

		walked = now;
		heap_walk(HEAP_EXTEND, mb);
		heap_live_walked(HEAP_EXTEND, mb[0]);
	}
	return g_live[HEAP_EXTEND].bytes + want <= size;
}

/* Asks heap k through maker fn, which comes back through its wrap. */
static uint32_t spill_to(uint32_t k, uint32_t fn, uint32_t ask,
			 const uint32_t *args)
{
	uint32_t a[4] = { args[0], rd32(FFXI_HEAP_RANGES + 8u * k),
			  rd32(FFXI_HEAP_RANGES + 8u * k + 4u), args[3] };
	uint32_t b;

	wr32(FFXI_MCB_ASK, ask);
	b = guest_call(fn, 4, a);
	if (b)
		g_live[k].lent += mcb_bytes(b);
	return b;
}

static void heap_spill(Guest *g, GuestFn *slot, GuestFn orig, GuestFn self)
{
	static uint32_t said[HEAPS_LIVE + 1];
	uint32_t ask = rd32(FFXI_MCB_ASK), a[4], k = HEAP_ELEM;
	unsigned int i;

	for (i = 0; i < 4; i++)
		a[i] = rt_arg(g, i);
	if (t_extend_first && !a[3] && a[1] == rd32(FFXI_HEAP_RANGES)) {
		uint32_t b = 0;

		t_extend_first = 0;
		if (extend_has_room(ask + 2u * a[0]))
			b = spill_to(HEAP_EXTEND, FFXI_WRAP_MCB_UPPER, ask, a);
		if (b) {
			rt_return(g, b, 0);
			return;
		}
		wr32(FFXI_MCB_ASK, ask);
	}
	rt_wrap_next(slot, orig, self, g);
	if (g->eax)
		heap_live_made(g->eax);
	if (g->eax || a[3] || a[1] != rd32(FFXI_HEAP_RANGES))
		return;
	g->eax = spill_to(HEAP_ELEM, FFXI_WRAP_MCB_LOWER, ask, a);
	if (!g->eax && extend_has_room(ask + 2u * a[0])) {
		k = HEAP_EXTEND;
		g->eax = spill_to(k, FFXI_WRAP_MCB_UPPER, ask, a);
		g_kinds_due |= g->eax != 0;
	}
	if (g->eax) {
		g_spilled[k]++;
	} else {
		k = HEAPS_LIVE;
		g_spill_failed++;
	}
	if (++said[k] <= 20)
		fprintf(stderr,
			"[ps2] the Data heap had no room for %.2f MB: %s (%u to the Elem heap, %u to Extend, %u found no room)\n",
			(ask + a[0]) / 1048576.0,
			k == HEAP_ELEM	 ? "taken from the Elem heap" :
			k == HEAP_EXTEND ? "taken from the Extend heap" :
					   "Elem and Extend had none either",
			g_spilled[HEAP_ELEM], g_spilled[HEAP_EXTEND],
			g_spill_failed);
}

static void mcb_upper_spill(Guest *g)
{
	heap_spill(g, &rt_wrap_mcb_upper, rt_orig_mcb_upper, mcb_upper_spill);
}

static void mcb_lower_spill(Guest *g)
{
	heap_spill(g, &rt_wrap_mcb_lower, rt_orig_mcb_lower, mcb_lower_spill);
}

static void setup_heap_spill(int capped)
{
	const char *e = getenv("FFXI_HEAP_SPILL");
	int on = e && *e ? strcmp(e, "0") != 0 : capped;

	if (!on)
		return;
	RT_WRAP(mcb_upper, RT_ORDER_NORMAL, mcb_upper_spill);
	RT_WRAP(mcb_lower, RT_ORDER_NORMAL, mcb_lower_spill);
	fprintf(stderr,
		"[ps2] a Data block with no room goes to the Elem heap, as on the PS2, then to Extend (FFXI_HEAP_SPILL=0 off)\n");
}
#else
static void setup_heap_spill(int capped)
{
	(void)capped;
	if (getenv("FFXI_HEAP_SPILL"))
		fprintf(stderr,
			"[ps2] build %s has no mcb_upper and mcb_lower wraps: FFXI_HEAP_SPILL does nothing\n",
			FFXI_BUILD);
}
#endif
