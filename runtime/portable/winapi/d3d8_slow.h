/*
 * What still goes the general way. FFXI_GX_SLOWLOG=1 logs, every 5 s and a
 * frame:
 * - "[slow]": the draws of d3d8.c's draw_packet, where the processor reads the
 *   whole Direct3D state, and often the vertices, at every draw. By the game's
 *   return address and the caller's above it; the characters' groups the packet
 *   runtime does not take are "groups".
 * - "[slowcall]": the translated code's calls into Direct3D and Windows, by the
 *   call and its return address. Timing them all costs 1 to 4 ms a frame.
 *   FFXI_GX_SLOWLOG=2 times one frame in 16.
 */
#pragma once

struct SlowSite {
	uint64_t site;
	uint32_t draws, verts;
	uint64_t ns;
};

enum { SLOW_SITES = 128, SLOW_SHOWN = 12 };
static struct SlowSite g_slow[SLOW_SITES];
static uint32_t g_slow_frames, g_slow_timed;
static int g_slow_on = -1;

/* a site no guest address has: a group of a character's */
#define SLOW_GROUPS 1u

struct SlowCall {
	const char *name;
	uint32_t from, n;
	uint64_t ns;
};

enum { SLOW_CALLS = 1024, SLOW_CALLS_SHOWN = 16, SLOW_TURN = 16 };
static struct SlowCall *g_slow_calls;

static void slow_call(const char *name, uint32_t from, uint64_t ns)
{
	uint32_t at = from * 2654435761u >> 22;

	for (uint32_t k = 0; k < SLOW_CALLS; ++k) {
		struct SlowCall *c = &g_slow_calls[(at + k) % SLOW_CALLS];

		if (c->n && c->from != from)
			continue;
		c->name = name;
		c->from = from;
		c->n++;
		c->ns += ns;
		return;
	}
}

static int slow_on(void)
{
	if (g_slow_on < 0) {
		const char *e = getenv("FFXI_GX_SLOWLOG");

		g_slow_on = e ? atoi(e) : 0;
		if (g_slow_on)
			g_slow_calls =
				calloc(SLOW_CALLS, sizeof(*g_slow_calls));
		if (g_slow_calls)
			thunk_seen = slow_call;
	}
	return g_slow_on > 0;
}

/* which frames have their calls timed */
static void slow_turn(void)
{
	static uint32_t turn;

	if (!g_slow_calls)
		return;
	if (thunk_seen)
		g_slow_timed++;
	if (g_slow_on > 1)
		thunk_seen = ++turn % SLOW_TURN ? NULL : slow_call;
}

static void slow_note(uint64_t site, uint32_t verts, uint64_t ns)
{
	uint32_t at = (uint32_t)(site ^ site >> 32) * 2654435761u >> 25;
	struct SlowSite *s = &g_slow[at];

	for (uint32_t k = 0; s->draws && s->site != site; ++k) {
		if (k == SLOW_SITES)
			return;
		s = &g_slow[++at % SLOW_SITES];
	}
	s->site = site;
	s->draws++;
	s->verts += verts;
	s->ns += ns;
}

static int slow_order(const void *a, const void *b)
{
	const uint64_t x = ((const struct SlowSite *)a)->ns,
		       y = ((const struct SlowSite *)b)->ns;

	return x < y ? 1 : x > y ? -1 : 0;
}

static int slow_call_order(const void *a, const void *b)
{
	const uint64_t x = ((const struct SlowCall *)a)->ns,
		       y = ((const struct SlowCall *)b)->ns;

	return x < y ? 1 : x > y ? -1 : 0;
}

static void slow_calls_log(void)
{
	const double fr = g_slow_timed ? g_slow_timed : 1;
	uint64_t ns = 0, n = 0;
	char b[1100];
	int at = 0;

	if (!g_slow_calls || !g_slow_timed)
		return;
	for (int i = 0; i < SLOW_CALLS; ++i) {
		n += g_slow_calls[i].n;
		ns += g_slow_calls[i].ns;
	}
	qsort(g_slow_calls, SLOW_CALLS, sizeof(*g_slow_calls), slow_call_order);
	b[0] = 0;
	for (int i = 0; i < SLOW_CALLS_SHOWN && g_slow_calls[i].n; ++i) {
		const struct SlowCall *c = &g_slow_calls[i];

		if (at < (int)sizeof(b))
			at += snprintf(b + at, sizeof(b) - (size_t)at,
				       "%s%x %s %.1f %.2f ms", i ? "; " : "",
				       c->from, c->name, c->n / fr,
				       (double)c->ns / 1e6 / fr);
	}
	rt_log("[slowcall] a frame: %.0f calls, %.2f ms: %s\n", (double)n / fr,
	       (double)ns / 1e6 / fr, b);
	memset(g_slow_calls, 0, SLOW_CALLS * sizeof(*g_slow_calls));
	g_slow_timed = 0;
}

static void slow_frame(void)
{
	static uint64_t last;
	const uint64_t now = rt_monotonic_ns();
	uint64_t ns = 0;
	uint32_t draws = 0, verts = 0;
	char b[900];
	int at = 0;

	g_slow_frames++;
	slow_turn();
	if (!last)
		last = now;
	if (now - last < 5000000000ull)
		return;
	last = now;
	const double fr = g_slow_frames;

	for (int i = 0; i < SLOW_SITES; ++i) {
		draws += g_slow[i].draws;
		verts += g_slow[i].verts;
		ns += g_slow[i].ns;
	}
	qsort(g_slow, SLOW_SITES, sizeof(g_slow[0]), slow_order);
	b[0] = 0;
	for (int i = 0; i < SLOW_SHOWN && g_slow[i].draws; ++i) {
		const struct SlowSite *s = &g_slow[i];

		if (at < (int)sizeof(b))
			at += snprintf(
				b + at, sizeof(b) - (size_t)at,
				"%s%x<%x %.1f draws %.0f vertices %.2f ms",
				i ? "; " : "", (uint32_t)s->site,
				(uint32_t)(s->site >> 32), s->draws / fr,
				s->verts / fr, (double)s->ns / 1e6 / fr);
	}
	rt_log("[slow] a frame: %.1f draws, %.0f vertices, %.2f ms the general way: %s\n",
	       draws / fr, verts / fr, (double)ns / 1e6 / fr, b);
	slow_calls_log();
	memset(g_slow, 0, sizeof(g_slow));
	g_slow_frames = 0;
}
