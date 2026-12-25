/*
 * The game's resource lists without their cold pages (FFXI_MCBFAST=2).
 * Included by ps2limits.inc after mcbfast.inc.
 *
 * A loaded file is a chain of resources, each in a heap block of its own. A
 * resource is named by its handle, a slot of the handle pool that holds its
 * address. Its base fields:
 *
 *   +4, +8 previous and next in the file    +0x14 its own handle
 *   +0x20 name    +0x24 type (7 bits), bit 27 while on the lists
 *   +0x28 the directory it is in, itself for a file's root
 *   +0x2c next on the list of all resources
 *   +0x38, +0x3c on a directory (type 1): the last search that finished it,
 *   and its end mark (type 0)
 *
 * The game's searches read name, type and next of each resource they pass,
 * and its unlink walks the list of all resources for the one before. Here a
 * table by handle has those fields, so a search touches the resource it
 * finds, and an unlink the one before. Iterators (f_100740c0) stay the
 * game's: they stop at each match, so a table saves them little.
 *
 * Only these write the fields once a resource is on the lists, and each is
 * wrapped: the link, the unlink and the setter of +8 (res_set_next). A
 * directory's +0x3c is set once when its end mark is reached, so it is taken
 * only when it points at an end mark of that directory.
 *
 * Handles past the table's end, and resources the table does not have, are
 * read from guest memory. A find is checked against the resource before it
 * is returned. When it does not match, the table is emptied and the game's
 * own search runs.
 *
 * The guest lock is held in every function here.
 */
#if defined(FFXI_WRAP_RES_LINK) && defined(FFXI_WRAP_RES_UNLINK) &&       \
	defined(FFXI_WRAP_RES_PREV) && defined(FFXI_WRAP_RES_SET_NEXT) && \
	defined(FFXI_WRAP_RES_FIND) && defined(FFXI_WRAP_RES_NEXT) &&     \
	defined(FFXI_WRAP_RES_UNDER) && defined(FFXI_RES_POOL) &&         \
	defined(FFXI_RES_ALL)
#define HAVE_RESFAST 1
extern GuestFn rt_wrap_res_link, rt_wrap_res_unlink, rt_wrap_res_prev;
extern GuestFn rt_wrap_res_set_next, rt_wrap_res_find, rt_wrap_res_next;
extern GuestFn rt_wrap_res_under;
extern const GuestFn rt_orig_res_link, rt_orig_res_unlink, rt_orig_res_prev;
extern const GuestFn rt_orig_res_set_next, rt_orig_res_find, rt_orig_res_next;
extern const GuestFn rt_orig_res_under;

/* A full Data heap had 6,113 handles in use. */
#ifndef RES_ROWS
#define RES_ROWS 8192u
#endif
#define RES_KNOWN 0x80u /* in type[]: the row is filled */
#define RES_LISTED 0x08000000u
#define RES_DIR 1u
#define RES_END 0u
#define RES_LEVELS 32u
#define RES_STEPS 400000u /* a chain this long is a loop */

/* next, dir, end and before are a handle's place + 1, or 0. */
struct res_table {
	uint32_t name[RES_ROWS];
	uint16_t next[RES_ROWS], dir[RES_ROWS];
	uint16_t end[RES_ROWS]; /* a directory's; 0 when not known */
	uint16_t before[RES_ROWS]; /* on the list of all; 0 not known */
	uint8_t type[RES_ROWS];
};
static struct res_table *g_res;
static uint32_t g_res_pool; /* the pool the table is for */
static uint32_t g_res_before; /* the last unlink's one before */
static uint32_t g_res_bad;

struct res_node {
	uint32_t h, name, type, next, dir;
};

/* A handle's place in the pool, or UINT32_MAX. */
static uint32_t res_place(uint32_t h)
{
	uint32_t at = h - g_res_pool - 8u;

	return at < 0x3fffcu && !(at & 3u) ? at >> 2 : UINT32_MAX;
}

static uint32_t res_handle(uint32_t code)
{
	return code ? g_res_pool + 8u + 4u * (code - 1u) : 0;
}

static void res_forget_all(void)
{
	memset(g_res, 0, sizeof(*g_res));
	g_res_pool = rd32(FFXI_RES_POOL);
}

static int res_ready(void)
{
	return g_res && g_res_pool && g_res_pool == rd32(FFXI_RES_POOL);
}

/* Fills the row of the resource at o from guest memory, when it may be kept. */
static void res_keep(uint32_t o, const struct res_node *n)
{
	uint32_t at = res_place(n->h);
	uint32_t next = n->next ? res_place(n->next) + 1u : 0;
	uint32_t dir = res_place(n->dir);

	if (at >= RES_ROWS || dir == UINT32_MAX || (n->next && !next))
		return;
	if (!(rd32(o + 0x24u) & RES_LISTED) || rd32(o + 0x14u) != n->h)
		return;
	g_res->name[at] = n->name;
	g_res->next[at] = (uint16_t)next;
	g_res->dir[at] = (uint16_t)(dir + 1u);
	g_res->type[at] = (uint8_t)(n->type | RES_KNOWN);
}

/* The resource of handle h. Returns 0 when there is none. */
static int res_see(uint32_t h, struct res_node *n)
{
	uint32_t at = res_place(h), o;

	n->h = h;
	if (at < RES_ROWS && g_res->type[at] & RES_KNOWN) {
		n->name = g_res->name[at];
		n->type = g_res->type[at] & 0x7fu;
		n->next = res_handle(g_res->next[at]);
		n->dir = res_handle(g_res->dir[at]);
		return 1;
	}
	o = at != UINT32_MAX ? rd32(h) : 0;
	if (!o)
		return 0;
	n->name = rd32(o + 0x20u);
	n->type = rd32(o + 0x24u) & 0x7fu;
	n->next = rd32(o + 8u);
	n->dir = rd32(o + 0x28u);
	res_keep(o, n);
	return 1;
}

/*
 * The resource +0x3c of n points at: its handle, or 0. Searches also use it on
 * a resource that is no directory, whose +0x3c is something else: *o is then
 * the address the game compares with, and the handle 0.
 */
static uint32_t res_end_of(const struct res_node *n, uint32_t *o)
{
	uint32_t at = res_place(n->h), h, e, to;

	*o = 0;
	if (n->type == RES_DIR && at < RES_ROWS && g_res->end[at])
		return res_handle(g_res->end[at]);
	h = rd32(rd32(n->h) + 0x3cu);
	if (n->type != RES_DIR) {
		*o = h ? rd32(h) : 0;
		return 0;
	}
	to = res_place(h);
	e = to != UINT32_MAX ? rd32(h) : 0;
	if (e && at < RES_ROWS && g_res->type[at] & RES_KNOWN &&
	    (rd32(e + 0x24u) & 0x7fu) == RES_END && rd32(e + 0x28u) == n->h &&
	    rd32(e + 0x14u) == h)
		g_res->end[at] = (uint16_t)(to + 1u);
	return h;
}

/* A match: any type goes by name alone, a name of 0 by type alone. */
static int res_match(const struct res_node *n, uint32_t type, uint32_t name)
{
	if (!type)
		return n->name == name;
	return n->type == type && (!name || n->name == name);
}

/* Whether the resource found is what the table says. */
static int res_true(const struct res_node *n)
{
	uint32_t o = rd32(n->h);

	if (rd32(o + 0x20u) == n->name &&
	    (rd32(o + 0x24u) & 0x7fu) == n->type && rd32(o + 0x14u) == n->h)
		return 1;
	if (++g_res_bad <= 10u)
		fprintf(stderr,
			"[resfast] resource %08x is not as noted: the table starts again (%u times)\n",
			o, g_res_bad);
	res_forget_all();
	return 0;
}

/*
 * The game's search from resource o: its directory's chain, then the chains of
 * the directories above it, then the common file's. A directory already
 * searched is passed over. Returns 0 for the game's own code, with nothing
 * changed, else 1 and the handle found or 0 in *found.
 */
static int res_search(uint32_t o, uint32_t type, uint32_t name, uint32_t serial,
		      uint32_t *found)
{
	uint32_t done[RES_LEVELS], dones = 0, steps = 0;
	uint32_t h = rd32(o + 0x14u), common, end, end_o;
	struct res_node me, base, dir, n;

	common = rd32(g_res_pool + 0x40008u);
	if (res_place(h) == UINT32_MAX || rd32(h) != o)
		return 0;
	*found = 0;
	for (;;) {
		if (!res_see(h, &me) || dones == RES_LEVELS)
			return 0;
		base = me;
		if (me.type != RES_DIR && !res_see(me.dir, &base))
			return 0;
		dir = base;
		n = base;
		end = res_end_of(&dir, &end_o);
		for (;;) {
			if (++steps > RES_STEPS)
				return 0;
			if (n.h == end || (end_o && rd32(n.h) == end_o)) {
				if (dir.dir == dir.h)
					break;
				if (!res_see(dir.dir, &dir))
					return 0;
				n = dir;
				end = res_end_of(&dir, &end_o);
			} else {
				uint32_t i = 0, unused;

				while (i < dones && done[i] != n.h)
					++i;
				if (i < dones && n.type == RES_DIR &&
				    !res_see(res_end_of(&n, &unused), &n))
					return 0;
				if (res_match(&n, type, name)) {
					if (!res_true(&n))
						return 0;
					*found = n.h;
					break;
				}
			}
			if (!n.next)
				break;
			if (!res_see(n.next, &n))
				return 0;
		}
		if (*found)
			break;
		done[dones++] = base.h;
		if (base.dir != base.h)
			h = base.dir;
		else if (common != h)
			h = common;
		else
			break;
	}
	for (uint32_t i = 0; i < dones; ++i)
		wr32(rd32(done[i]) + 0x38u, serial);
	return 1;
}

/* res_find: (where the handle goes, type, name, serial), ecx the resource */
static void res_find_fast(Guest *g)
{
	uint32_t out = rt_arg(g, 0), h;

	if (!res_ready() ||
	    !res_search(g->ecx, rt_arg(g, 1), rt_arg(g, 2), rt_arg(g, 3), &h)) {
		RT_NEXT(res_find, res_find_fast, g);
		return;
	}
	wr32(out, h);
	rt_return(g, out, 16);
}

/*
 * The first match from resource o to the end of its directory, those inside
 * it too. Returns as res_search.
 */
static int res_search_under(uint32_t o, uint32_t type, uint32_t name,
			    uint32_t *found)
{
	uint32_t h = rd32(o + 0x14u), steps = 0;
	struct res_node n;
	int depth;

	*found = 0;
	if (res_place(h) == UINT32_MAX || rd32(h) != o || !res_see(h, &n))
		return 0;
	depth = n.type == RES_DIR ? -1 : 0;
	for (;;) {
		if (++steps > RES_STEPS)
			return 0;
		if (n.type == RES_DIR)
			++depth;
		else if (n.type == RES_END && --depth < 0)
			return 1;
		if (res_match(&n, type, name)) {
			if (!res_true(&n))
				return 0;
			*found = n.h;
			return 1;
		}
		if (!n.next)
			return 1;
		if (!res_see(n.next, &n))
			return 0;
	}
}

/* res_next: (where the handle goes, resource, type, name) */
static void res_next_fast(Guest *g)
{
	uint32_t out = rt_arg(g, 0), h;

	if (!res_ready() ||
	    !res_search_under(rt_arg(g, 1), rt_arg(g, 2), rt_arg(g, 3), &h)) {
		RT_NEXT(res_next, res_next_fast, g);
		return;
	}
	wr32(out, h);
	rt_return(g, out, 16);
}

/* res_under: (where the handle goes, type, name), ecx the resource */
static void res_under_fast(Guest *g)
{
	uint32_t out = rt_arg(g, 0), h;

	if (!res_ready() ||
	    !res_search_under(g->ecx, rt_arg(g, 1), rt_arg(g, 2), &h)) {
		RT_NEXT(res_under, res_under_fast, g);
		return;
	}
	wr32(out, h);
	rt_return(g, out, 12);
}

static void gen_linked(uint32_t h);

/* res_link puts ecx at the head of the list of all resources. */
static void res_link_fast(Guest *g)
{
	uint32_t o = g->ecx, was = rd32(o + 0x24u) & RES_LISTED;
	uint32_t old = rd32(FFXI_RES_ALL), h, at;
	struct res_node n;

	RT_NEXT(res_link, res_link_fast, g);
	if (was)
		return;
	/* with none on the list, every row is stale */
	if (!old || !res_ready())
		res_forget_all();
	h = rd32(o + 0x14u);
	if ((rd32(o + 0x24u) & 0x7fu) == 5u)
		gen_linked(h);
	at = res_place(old);
	if (at < RES_ROWS)
		g_res->before[at] = (uint16_t)(res_place(h) + 1u);
	at = res_place(h);
	if (at >= RES_ROWS)
		return;
	g_res->before[at] = 0;
	g_res->end[at] = 0;
	g_res->type[at] = 0;
	/* a file's root gets its own handle in +0x28 only after this */
	n.type = rd32(o + 0x24u) & 0x7fu;
	if (n.type != RES_DIR)
		res_see(h, &n);
}

/* res_prev: the resource before ecx on the list of all, or 0. */
static void res_prev_fast(Guest *g)
{
	uint32_t o = g->ecx, h = rd32(o + 0x14u), at, p, before = 0;

	g_res_before = 0;
	if (!res_ready() || rd32(FFXI_RES_ALL) == h) {
		RT_NEXT(res_prev, res_prev_fast, g);
		return;
	}
	at = res_place(h);
	if (at < RES_ROWS)
		before = res_handle(g_res->before[at]);
	p = before ? rd32(before) : 0;
	if (p && rd32(p + 0x2cu) == h) {
		g_res_before = before;
		rt_return(g, p, 0);
		return;
	}
	RT_NEXT(res_prev, res_prev_fast, g);
	if (g->eax)
		g_res_before = rd32(g->eax + 0x14u);
}

/* res_unlink takes ecx off the lists and out of its file's chain. */
static void res_unlink_fast(Guest *g)
{
	uint32_t o = g->ecx, before, after, next, at;

	if (!(rd32(o + 0x24u) & RES_LISTED) || !res_ready()) {
		RT_NEXT(res_unlink, res_unlink_fast, g);
		return;
	}
	at = res_place(rd32(o + 0x14u));
	before = res_place(rd32(o + 4u));
	next = rd32(o + 8u);
	after = res_place(rd32(o + 0x2cu));
	if (at < RES_ROWS) {
		g_res->type[at] = 0;
		g_res->end[at] = 0;
	}
	RT_NEXT(res_unlink, res_unlink_fast, g);
	if (at < RES_ROWS)
		g_res->before[at] = 0;
	if (after < RES_ROWS)
		g_res->before[after] = (uint16_t)(res_place(g_res_before) + 1u);
	if (before < RES_ROWS) {
		at = next ? res_place(next) + 1u : 0;
		g_res->next[before] = (uint16_t)at;
		if (next && (!at || at > UINT16_MAX))
			g_res->type[before] = 0;
	}
}

/* res_set_next: (resource), ecx the links of the one before it */
static void res_set_next_fast(Guest *g)
{
	uint32_t o = g->ecx - 4u;

	RT_NEXT(res_set_next, res_set_next_fast, g);
	if (res_ready()) {
		uint32_t at = res_place(rd32(o + 0x14u));

		/* read again when it is next passed */
		if (at < RES_ROWS)
			g_res->type[at] = 0;
	}
}

static void setup_resfast(void)
{
	const char *e = getenv("FFXI_MCBFAST");

	if (!e || *e != '2')
		return;
	g_res = calloc(1, sizeof(*g_res));
	if (!g_res) {
		fprintf(stderr, "[resfast] no memory for the table: off\n");
		return;
	}
	RT_WRAP(res_link, RT_ORDER_LATE, res_link_fast);
	RT_WRAP(res_unlink, RT_ORDER_LATE, res_unlink_fast);
	RT_WRAP(res_prev, RT_ORDER_LATE, res_prev_fast);
	RT_WRAP(res_set_next, RT_ORDER_LATE, res_set_next_fast);
	RT_WRAP(res_find, RT_ORDER_LATE, res_find_fast);
	RT_WRAP(res_next, RT_ORDER_LATE, res_next_fast);
	RT_WRAP(res_under, RT_ORDER_LATE, res_under_fast);
	fprintf(stderr,
		"[resfast] the resource lists in a table of %u, %u KB (FFXI_MCBFAST=2)\n",
		RES_ROWS, (uint32_t)sizeof(*g_res) >> 10);
}
#else
static void setup_resfast(void)
{
	const char *e = getenv("FFXI_MCBFAST");

	if (e && *e == '2')
		fprintf(stderr,
			"[resfast] build %s has no wraps for it: FFXI_MCBFAST=2 is as 1\n",
			FFXI_BUILD);
}
#endif
