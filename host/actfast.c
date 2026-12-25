/*
 * The wraps and hooks behind host/actfast.h.
 *
 * Each replaces one function, or skips part of one loop, and leaves guest
 * memory, the return value and esp as the translation does. A call outside
 * the case the native code covers goes to the game's own function.
 */
#include "actfast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "runtime.h"
#include "uifast_core.h"

struct actfast_stats actfast_st;

enum {
	ACT_ADPCM = 1,
	ACT_ITEMS = 2,
	ACT_SCAN = 4,
	ACT_ALL = 7,
};

static const struct {
	const char *name;
	unsigned int bit;
} k_part[] = {
	{ "adpcm", ACT_ADPCM },
	{ "items", ACT_ITEMS },
	{ "scan", ACT_SCAN },
};
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static unsigned int g_on;
static int g_dry;
static uint64_t g_since;
static struct actfast_stats g_st0;

#if defined(FFXI_WRAP_ACT_ADPCM) && defined(FFXI_WRAP_ACT_FIND) &&        \
	defined(FFXI_WRAP_ACT_ITEMS) && defined(FFXI_HOOK_ACT_COMPASS) && \
	defined(FFXI_ACTOR_TABLE)
#define HAVE_ACTFAST 1

/* ---- adpcm ---- */

static int apart(uint64_t a, uint64_t an, uint64_t b, uint64_t bn)
{
	return a + an <= b || b + bn <= a;
}

/*
 * One block: a header byte (filter, shift), then two samples a byte, the low
 * four bits first. h is the channel's last two samples, newest first.
 */
static inline void adpcm_block(uint32_t src, uint32_t dst, uint32_t step,
			       uint32_t n, uint32_t *h)
{
	const unsigned char *s = GUEST_PTR(src);
	const uint32_t filter =
		FFXI_ACT_ADPCM_COEF + RD + 8u * (uint32_t)(s[0] >> 4);
	const uint32_t c0 = rd32(filter), c1 = rd32(filter + 4);
	const unsigned int shift = s[0] & 15;
	uint32_t a = h[0], b = h[1];

	do {
		const uint32_t v = *++s;

		b = (uint32_t)((int32_t)(a * c0 + b * c1) >> 6) +
		    (uint32_t)((int16_t)(v << 12) >> shift);
		wr16(dst, (uint16_t)b);
		a = (uint32_t)((int32_t)(b * c0 + a * c1) >> 6) +
		    (uint32_t)((int16_t)((v & 0xf0) << 8) >> shift);
		wr16(dst + step, (uint16_t)a);
		dst += 2 * step;
	} while (--n);
	h[0] = a;
	h[1] = b;
}

/*
 * Arguments: channels, samples a block, source, destination, history,
 * bytes to make.
 */
static void act_adpcm(Guest *g)
{
	const int32_t chans = (int32_t)rt_arg(g, 0);
	const uint32_t spf = rt_arg(g, 1), hist = rt_arg(g, 4);
	const uint32_t ch = chans < 2 ? 1 : 2, n = spf / 2;
	const uint32_t made = ch * spf * 2;
	uint32_t src = rt_arg(g, 2), dst = rt_arg(g, 3);
	int32_t left = (int32_t)rt_arg(g, 5);
	uint32_t h[4], blocks, i;
	uint64_t in, out;

	if (chans > 2 || spf < 2 || spf > 64 || (spf & 1) || left <= 0 ||
	    left > 0x1000000)
		goto game;
	blocks = ((uint32_t)left + made - 1) / made;
	in = (uint64_t)blocks * ch * (n + 1);
	out = (uint64_t)blocks * made;
	if (!apart(dst, out, src, in) || !apart(dst, out, hist, 8 * ch) ||
	    !apart(dst, out, FFXI_ACT_ADPCM_COEF + RD, 128) ||
	    !apart(dst, out, g->esp, 28) || !apart(hist, 8 * ch, src, in) ||
	    !apart(hist, 8 * ch, FFXI_ACT_ADPCM_COEF + RD, 128))
		goto game;

	actfast_st.adpcm++;
	for (i = 0; i < 2 * ch; i++)
		h[i] = rd32(hist + 4 * i);
	for (;;) {
		const uint32_t c0 = rd8(src);
		uint32_t last = src + n;

		adpcm_block(src, dst, 2 * ch, n, h);
		src += n + 1;
		if (ch == 2) {
			adpcm_block(src, dst + 2, 4, n, h + 2);
			src += n + 1;
		}
		dst += made;
		left -= (int32_t)made;
		if (left <= 0) {
			g->ecx = ch == 2 ? 0 :
					   (rd8(last) & 0xf0u) << 8 | (c0 & 15);
			break;
		}
		/* Other guest threads get the lock as often as in the loop. */
		if (!(--blocks & 7) && rt_load32_relaxed(&rt_lock_contended)) {
			for (i = 0; i < 2 * ch; i++)
				wr32(hist + 4 * i, h[i]);
			rt_safepoint();
			for (i = 0; i < 2 * ch; i++)
				h[i] = rd32(hist + 4 * i);
		}
	}
	for (i = 0; i < 2 * ch; i++)
		wr32(hist + 4 * i, h[i]);
	g->edx = made;
	rt_return(g, (uint32_t)left, 0);
	return;
game:
	actfast_st.adpcm_game++;
	RT_NEXT(act_adpcm, act_adpcm, g);
}

/* ---- items ---- */

/* The zone's flags, from its base. */
#define ZONE_FLAGS 0x3c2ecu
#define ZONE_LISTS_IN 0x800u /* no item packet since the last "all sent" */
#define ZONE_LISTS_SEEN 0x1000u /* this function ran since they came */
#define ZONE_LISTS_FIRST 0x200000u

/* One in this many skips is checked. Prime to the 36 calls a frame. */
#define ITEMS_CHECK 37u

/* What the walk last ran on, by container. */
static struct {
	uint32_t self, base, size, count;
} g_keep[KM_CONTS];

/* The nine lists the game treats as the player's own (f_1021a130). */
static int items_listed(uint32_t self)
{
	uint32_t i;

	if (self == rd32(FFXI_ACT_ITEMS_LIST1 + RD))
		return 1;
	for (i = 0; i < 8; i++)
		if (self == rd32(FFXI_ACT_ITEMS_LIST2 + RD + 4 * i))
			return 1;
	return 0;
}

/*
 * The PS2 walks a container only when m_UpdateCount differs from the zone's
 * count (KmItem::Proc, 00403a60). The PC build walks it every frame as well,
 * to clear a lock bit and count the empty slots.
 *
 * The walk finds nothing to do while no item packet came. Each of those
 * clears ZONE_LISTS_IN, and the packet that sets it again raises the count.
 * The sizes come in a packet of their own, so they are compared. One over 81
 * would count another container's slots, so it is always walked. A new zone
 * starts the count again: ZONE_LISTS_SEEN is clear then, until a call of this
 * function sets it, and what is kept is dropped.
 */
static int items_same(uint32_t self, uint32_t base, uint32_t cont,
		      uint32_t flags)
{
	return cont < KM_CONTS && (flags & ZONE_LISTS_IN) &&
	       g_keep[cont].self == self && g_keep[cont].base == base &&
	       g_keep[cont].size <= KM_SLOTS &&
	       g_keep[cont].size == rd8(base + cont + KM_SIZES) &&
	       g_keep[cont].count == rd32(self + 8);
}

static void items_keep(uint32_t self, uint32_t base, uint32_t cont)
{
	if (cont >= KM_CONTS)
		return;
	g_keep[cont].self = self;
	g_keep[cont].base = base;
	g_keep[cont].size = rd8(base + cont + KM_SIZES);
	g_keep[cont].count = rd32(self + 8);
}

/* The walk, and the resize it can ask for. */
static void items_walk(uint32_t self, uint32_t base, uint32_t cont)
{
	const struct KmWin w = { GUEST_PTR(0), 0, 0xffffffffu };
	const uint32_t size = rd8(base + cont + KM_SIZES);
	const uint32_t old = rd32(self + 8);
	uint32_t count = 0;

	km_tail(&w, base, cont, size, &count);
	if (rd8(self + 5)) {
		if (count < old && rd8(self + 6) == 0) {
			const uint32_t args[3] = { 0, 1, rd32(self) };

			guest_thiscall(FFXI_ACT_ITEMS_RESIZE + RD, self, 3,
				       args);
		}
		if (count != old)
			wr8(self + 6, 0);
	}
	wr32(self + 8, count);
	items_keep(self, base, cont);
}

/* The slots' bytes the walk can change, added up. */
static uint32_t items_sum(uint32_t base, uint32_t cont)
{
	uint32_t sum = 0, i;

	for (i = 0; i < KM_SLOTS; i++) {
		const uint32_t p = km_item_addr(base, cont, i);

		sum = sum * 31 + rd16(p);
		sum = sum * 31 + (rd32(p + 0x28) & 1);
	}
	return sum;
}

static void act_items(Guest *g)
{
	const uint32_t self = g->ecx, base = rd32(FFXI_ACT_ITEMS_BASE + RD);
	const uint32_t own = 0x400000u;
	uint32_t flags, cont, count, sum = 0;
	int listed, same, check;

	if (!base || rd8(self + 4) != 1) {
		rt_return(g, (base & ~0xffu) | 1, 0);
		return;
	}
	flags = rd32(base + ZONE_FLAGS);
	if (!(flags & ZONE_LISTS_SEEN))
		memset(g_keep, 0, sizeof(g_keep));
	cont = rd32(self);
	listed = items_listed(self);
	if (rd32(self + 0x14) != rd32(base + KM_SERIAL) ||
	    (!(listed && (flags & ZONE_LISTS_FIRST)) &&
	     (~flags & (ZONE_LISTS_IN | ZONE_LISTS_SEEN)))) {
		/* New items, or a list still on its way. */
		if (cont < KM_CONTS)
			g_keep[cont].self = 0;
		RT_NEXT(act_items, act_items, g);
		return;
	}
	actfast_st.items++;
	same = items_same(self, base, cont, flags);
	actfast_st.items_gated += (uint32_t)same;
	check = same && (g_dry || !(actfast_st.items_gated % ITEMS_CHECK));
	count = rd32(self + 8);
	if (check)
		sum = items_sum(base, cont);
	if (g_dry) {
		RT_NEXT(act_items, act_items, g);
		items_keep(self, base, cont);
	} else {
		if (listed)
			guest_call(FFXI_ACT_ZONE_FLAG_OR + RD, 1, &own);
		if (!same || check)
			items_walk(self, base, cont);
		rt_return(g, 1, 0);
	}
	if (check) {
		actfast_st.items_checked++;
		if (sum != items_sum(base, cont) || count != rd32(self + 8))
			actfast_st.items_late++;
	}
}

/* ---- scan ---- */

#define ACTORS 0x900u /* the actor table's entries */
#define BUCKETS 0x400u /* the actors by distance: one list each */

/* A word of guest memory in its own byte order: only for a test for 0. */
static inline uint32_t raw32(const unsigned char *p)
{
	uint32_t v;

	memcpy(&v, p, 4);
	return v;
}

static inline uint32_t raw_line(const unsigned char *p)
{
	return raw32(p) | raw32(p + 4) | raw32(p + 8) | raw32(p + 12) |
	       raw32(p + 16) | raw32(p + 20) | raw32(p + 24) | raw32(p + 28);
}

/* The first entry at or after i that is not 0, or last. */
static uint32_t scan_next(uint32_t table, uint32_t i, uint32_t last)
{
	const unsigned char *t = GUEST_PTR(table);

	while (i < last && !raw32(t + 4 * i)) {
		if (++i & 7)
			continue;
		while (i + 8 <= last && !raw_line(t + 4 * i)) {
			__builtin_prefetch(t + 4 * i + 96);
			i += 8;
		}
	}
	return i;
}

/*
 * The hooks sit at the head of a loop over a table. An empty entry only
 * takes the loop to the next one, so they move its index to the next entry
 * in use. With none left they stop at the last entry, whose pass ends the
 * loop with the registers as the game leaves them.
 */
static uint32_t scan_from(uint32_t table, uint32_t i, uint32_t n)
{
	uint32_t next;

	actfast_st.scans++;
	if (i >= n)
		return i;
	next = scan_next(table, i, n - 1);
	actfast_st.scan_skipped += next - i;
	return next;
}

/* AtelIdle's two loops: the index in esi. */
static void act_atel(Guest *g)
{
	if (g->ebp == 0)
		g->esi = scan_from(FFXI_ACTOR_TABLE + RD, g->esi, ACTORS);
}

/* The search for the nearest actor of a kind: the entry's address in esi. */
static void act_target(Guest *g)
{
	const uint32_t t = FFXI_ACTOR_TABLE + RD;

	g->esi = t + 4 * scan_from(t, (g->esi - t) / 4, ACTORS);
}

/*
 * KaCompass::Draw's loop: the index in eax and in its frame. An empty entry
 * leaves its 0 in ebp and in the frame.
 */
static void act_compass(Guest *g)
{
	const uint32_t i = scan_from(FFXI_ACTOR_TABLE + RD, g->eax, ACTORS);

	if (i == g->eax)
		return;
	g->eax = i;
	g->ebp = 0;
	wr32(g->esp + 0x48, i);
	wr32(g->esp + 0x2c, 0);
}

/*
 * The display list's five loops over the distance lists: the entry's address
 * in edi, but for the third, where it is the index.
 */
static void act_bucket(Guest *g)
{
	const uint32_t t = FFXI_ACT_BUCKETS + RD;

	g->edi = t + 4 * scan_from(t, (g->edi - t) / 4, BUCKETS);
}

static void act_bucket3(Guest *g)
{
	g->edi = scan_from(FFXI_ACT_BUCKETS + RD, g->edi, BUCKETS);
}

/*
 * The next party member, asked for twice by every actor: 19 slots at
 * ecx + 0x9540 from ebp, the index in edx and in the zone's memory.
 */
static void act_party(Guest *g)
{
	uint32_t i = g->edx;

	while (i < 0x13 && !rd32(g->ecx + 0x9540 + 4 * (g->ebp + i)))
		i++;
	actfast_st.scans++;
	if (i == g->edx)
		return;
	actfast_st.scan_skipped += i - g->edx;
	g->edx = i;
	wr32(g->ecx + 0x97f4, i);
}

/* The index of the actor with this id (its +0x78), or 0. */
static void act_find(Guest *g)
{
	const uint32_t t = FFXI_ACTOR_TABLE + RD, id = rt_arg(g, 0);
	uint32_t i = 0, p;

	for (;; i++) {
		i = scan_from(t, i, ACTORS);
		p = rd32(t + 4 * i);
		if (p && rd32(p + 0x78) == id)
			break;
		if (i == ACTORS - 1) {
			i = 0;
			break;
		}
	}
	g->ecx = p;
	g->edx = id;
	rt_return(g, i, 0);
}

/* ---- the switch ---- */

/*
 * The function the walk asks about each locked item must still be
 * `mov al, 1; ret`: the native walk clears the bit on that.
 */
static int items_code_ok(void)
{
	const uint32_t f = FFXI_ACT_ITEMS_TRUE + RD;

	return rd8(f) == 0xb0 && rd8(f + 1) == 1 && rd8(f + 2) == 0xc3;
}

static void install(void)
{
	const int scan = (g_on & ACT_SCAN) != 0;

	RT_WRAP_IF(act_adpcm, g_on & ACT_ADPCM, RT_ORDER_NORMAL, act_adpcm);
	RT_WRAP_IF(act_items, (g_on & ACT_ITEMS) || g_dry, RT_ORDER_NORMAL,
		   act_items);
	RT_WRAP_IF(act_find, scan, RT_ORDER_NORMAL, act_find);
	RT_HOOK_IF(act_atel1, scan, RT_ORDER_NORMAL, act_atel);
	RT_HOOK_IF(act_atel2, scan, RT_ORDER_NORMAL, act_atel);
	RT_HOOK_IF(act_target, scan, RT_ORDER_NORMAL, act_target);
	RT_HOOK_IF(act_compass, scan, RT_ORDER_NORMAL, act_compass);
	RT_HOOK_IF(act_bucket1, scan, RT_ORDER_NORMAL, act_bucket);
	RT_HOOK_IF(act_bucket2, scan, RT_ORDER_NORMAL, act_bucket);
	RT_HOOK_IF(act_bucket3, scan, RT_ORDER_NORMAL, act_bucket3);
	RT_HOOK_IF(act_bucket4, scan, RT_ORDER_NORMAL, act_bucket);
	RT_HOOK_IF(act_bucket5, scan, RT_ORDER_NORMAL, act_bucket);
	RT_HOOK_IF(act_party, scan, RT_ORDER_NORMAL, act_party);
}

/* The parts a build with the sites in it can run. */
static unsigned int parts_ok(unsigned int on)
{
	if ((on & ACT_ITEMS) && !items_code_ok()) {
		fprintf(stderr, "[actfast] items: not this image's code\n");
		on &= ~(unsigned int)ACT_ITEMS;
	}
	return on;
}
#endif

void actfast_setup(void)
{
	const char *v = getenv("FFXI_ACTFAST");
	unsigned int on = 0, i;

	g_since = rt_monotonic_ns();
	if (!v || !*v || !strcmp(v, "0"))
		return;
	if (!strcmp(v, "1"))
		on = ACT_ALL;
	for (i = 0; i < ARRAY_SIZE(k_part); i++)
		if (strstr(v, k_part[i].name))
			on |= k_part[i].bit;
#if defined(HAVE_ACTFAST)
	g_dry = !strcmp(v, "dry") && parts_ok(ACT_ITEMS);
	g_on = parts_ok(on);
	install();
	fprintf(stderr, "[actfast] %s:", g_dry ? "dry" : "native");
	for (i = 0; i < ARRAY_SIZE(k_part); i++)
		if ((g_dry ? ACT_ITEMS : g_on) & k_part[i].bit)
			fprintf(stderr, " %s", k_part[i].name);
	fputc('\n', stderr);
#else
	(void)on;
	fprintf(stderr, "[actfast] this build has none of it\n");
#endif
}

int actfast_set(int on)
{
#if defined(HAVE_ACTFAST)
	if (g_dry)
		return -2;
	g_on = on ? parts_ok(ACT_ALL) : 0;
	memset(g_keep, 0, sizeof(g_keep));
	install();
	return 0;
#else
	(void)on;
	return -1;
#endif
}

int actfast_get(void)
{
	return g_on != 0;
}

void actfast_frame(void)
{
	const struct actfast_stats *s = &actfast_st, *o = &g_st0;
	uint64_t now;

	if (!g_on && !g_dry)
		return;
	now = rt_monotonic_ns();
	if (now - g_since < 5000000000ull)
		return;
	fprintf(stderr,
		"[actfast] items %u calls, %u skipped, %u checked, %u late; scan %u calls, %u empty entries; adpcm %u, %u to the game; in %.1f s\n",
		s->items - o->items, s->items_gated - o->items_gated,
		s->items_checked - o->items_checked, s->items_late,
		s->scans - o->scans, s->scan_skipped - o->scan_skipped,
		s->adpcm - o->adpcm, s->adpcm_game - o->adpcm_game,
		(double)(now - g_since) / 1e9);
	g_st0 = actfast_st;
	g_since = now;
}
