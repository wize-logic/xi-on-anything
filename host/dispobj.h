/*
 * dispobj's arithmetic, apart from guest memory (host/dispobj.inc,
 * tests/wii/dispobj_test.c): the object cap, the state of an OnDraw, and
 * the nearest objects by distance.
 */
#ifndef DISPOBJ_H
#define DISPOBJ_H

#include <stdint.h>

enum { DOH_S_NONE = 0, DOH_S_HIDDEN, DOH_S_OVER, DOH_S_DRAWN };

/*
 * The cap: FFXI_DISPOBJ_MAX when given, else chars_cap's current value when
 * its hook is on, else the default. Never below 1.
 */
static inline int dispobj_cap_value(int dflt, int max_given, int cap_mode,
				    int cap_cur)
{
	int cap = dflt;

	if (!max_given && cap_mode && cap_cur >= 0)
		cap = cap_cur;
	return cap < 1 ? 1 : cap;
}

/*
 * The lower limits the PS2 client had by 2012 (0x186220 there): in a few
 * zones, and for 15 seconds after a slow frame.
 */
enum { DOH_SLOW = 7, DOH_VERY_SLOW = 13, DOH_HOLD_MS = 15000 };

/* What the last call chose, as the PS2 keeps it. */
struct DispobjLimit {
	int last;
	int slow; /* a slow frame was seen */
	uint32_t slow_ms; /* when */
};

/* A zone's own limit, or 0. */
static inline int dispobj_zone_limit(int zone, int event)
{
	switch (zone) {
	case 9: /* Pso'Xja */
		return 35;
	case 31: /* Monarch Linn */
	case 32: /* Sealion's Den */
	case 35: /* The Garden of Ru'Hmet */
	case 48: /* Al Zahbi (0x186630 there) */
	case 246: /* Port Jeuno */
		return 30;
	case 50: /* Aht Urhgan Whitegate */
		return 20;
	case 96: /* Fort Karugo-Narugo [S] */
		return event ? 0 : 30;
	}
	return 0;
}

/*
 * The limit for this frame. cap is the one memory allows, which the result
 * never passes. The PS2 lets a zone's limit pass it. refreshes is how many
 * sixtieths of a second the last frame took.
 */
static inline int dispobj_limit(struct DispobjLimit *s, int cap, int zone,
				int event, int refreshes, uint32_t now_ms)
{
	int own = dispobj_zone_limit(zone, event);

	if (own) {
		s->last = own;
	} else {
		if (refreshes >= DOH_SLOW) {
			s->last = refreshes >= DOH_VERY_SLOW ? 40 : 45;
			s->slow = 1;
			s->slow_ms = now_ms;
		} else if (!s->slow || now_ms - s->slow_ms >= DOH_HOLD_MS) {
			s->slow = 0;
			s->last = cap;
		}
		if (s->last > cap)
			s->last = cap;
	}
	return s->last < cap ? s->last : cap;
}

/*
 * An OnDraw's state from Config 60's counter before and after it: unchanged
 * is the hidden path, under the cap is drawn, else over the cap.
 */
static inline int dispobj_ondraw_state(unsigned int before, unsigned int after,
				       unsigned int limit)
{
	return after == before ? DOH_S_HIDDEN :
	       after < limit   ? DOH_S_DRAWN :
				 DOH_S_OVER;
}

/*
 * The cap smallest of d2[0..n) into pick, as indexes, nearest first, ties
 * by the lower index. Returns how many.
 */
static inline int dispobj_nearest(const float *d2, int n, int cap, int *pick)
{
	int np = 0;

	for (int i = 0; i < n; ++i) {
		int j = np;

		if (np < cap)
			++np;
		else if (d2[i] >= d2[pick[cap - 1]])
			continue;
		else
			j = cap - 1;
		while (j > 0 && d2[pick[j - 1]] > d2[i]) {
			pick[j] = pick[j - 1];
			--j;
		}
		pick[j] = i;
	}
	return np;
}
#endif
