/*
 * The end of an effect without the walk of every effect (FFXI_MCBFAST=2).
 * Included by ps2limits.inc after resfast.inc.
 *
 * A generator that ends looks for its clones among all the generators loaded,
 * and starts again after each one found. The game takes a step with two calls,
 * so a crowd's spells ending at once cost 68 ms a frame. The PS2 looks only
 * when its count of references says there are some.
 *
 *   gen_dtor  YmGenerater::~YmGenerater, with the walk done here
 *   res_iter  the step of the game's other walks over one type's list
 *   model_find  the map model of a name, of all those loaded: 16 characters
 *             compared at each, one by one in the game's code
 */
#if defined(HAVE_RESFAST) && defined(FFXI_WRAP_GEN_DTOR) &&             \
	defined(FFXI_WRAP_RES_ITER) && defined(FFXI_WRAP_MODEL_FIND) && \
	FFXI_WRAP_GEN_DTOR == 0x10047e10u
extern GuestFn rt_wrap_gen_dtor, rt_wrap_res_iter, rt_wrap_model_find;
extern const GuestFn rt_orig_gen_dtor, rt_orig_res_iter, rt_orig_model_find;

enum {
	GEN_VT = 0x10329114,
	GEN_VT_ATTACH = 0x10329140,
	RES_ROOT = 0x1047af78, /* the resource system */
	RES_TYPES = 0x1047add0, /* a type's first resource, by handle */
	RES_WALKS = 0x1047af80, /* walks made, a number for each */
	RES_REMOVE = 0x10073930, /* the system's, a handle */
	GEN_KILL_ALL = 0x100536f0,
	GEN_FREE_MATRIX = 0x1006bf20,
	ATTACH_END = 0x1003b4a0,
	ATTACH_DTOR = 0x1003b3d0,
	RES_DTOR = 0x10071bf0,
	GEN_TYPE = 5,
	GEN_FRESH = 64,
	GEN_OWNERS = 1024,
	GEN_AGAIN = 256, /* ends between two whole walks, to be sure */
};
static struct {
	uint32_t ends, clones, steps, walks;
	uint64_t since;
} g_gen;

/*
 * The handles of the generators that have clones, as the last walk found them
 * and with the generators loaded since. Most effects that end are clones
 * themselves and have none.
 */
static struct {
	int known, late;
	uint32_t ends, n, fresh[GEN_FRESH];
	uint32_t held, owner[GEN_OWNERS];
} g_clones;

/* 1: h was there already, or there is no room to tell */
static int gen_owner(uint32_t h, int add)
{
	uint32_t at = (h >> 2) * 2654435761u >> 22;

	while (g_clones.owner[at] && g_clones.owner[at] != h)
		at = (at + 1) % GEN_OWNERS;
	if (g_clones.owner[at] == h)
		return 1;
	if (add) {
		g_clones.owner[at] = h;
		if (++g_clones.held > GEN_OWNERS / 2)
			g_clones.known = 0;
	}
	return 0;
}

/* resfast.inc: a resource of the type is on the lists */
static void gen_linked(uint32_t h)
{
	if (g_clones.n == GEN_FRESH)
		g_clones.known = 0;
	else
		g_clones.fresh[g_clones.n++] = h;
}

static void genfast_log(uint64_t now)
{
	if (now - g_gen.since < 5000000000ull)
		return;
	if (g_gen.ends)
		fprintf(stderr,
			"[genfast] %u effects ended, %u clones with them, %u walks of %u steps to look for them%s\n",
			g_gen.ends, g_gen.clones, g_gen.walks, g_gen.steps,
			g_clones.late ? "; a clone was made late" : "");
	memset(&g_gen, 0, sizeof(g_gen));
	g_gen.since = now;
}

static uint32_t res_same_type(uint32_t o)
{
	const uint32_t h = rd32(o + 0x10);

	return h ? rd32(h) : 0;
}

static int gen_is_clone(uint32_t o)
{
	return rd8(o + 0x1a) & 4;
}

/* the generators loaded since the last look: whose clones they are */
static void gen_look(void)
{
	for (uint32_t i = 0; i < g_clones.n; ++i) {
		const uint32_t o = rd32(g_clones.fresh[i]);

		if (o && (rd32(o + 0x24) & 0x7f) == GEN_TYPE && gen_is_clone(o))
			gen_owner(rd32(o + 0x28), 1);
	}
	g_clones.n = 0;
}

/* every generator walked: the clones' owners again, and h's first clone */
static uint32_t gen_walk(uint32_t h)
{
	const uint32_t head = rd32(RES_TYPES + 4 * GEN_TYPE);
	const int check = g_clones.known;
	uint32_t found = 0;

	g_gen.walks++;
	if (!check) {
		memset(g_clones.owner, 0, sizeof(g_clones.owner));
		g_clones.held = 0;
	}
	g_clones.known = 1;
	for (uint32_t o = head ? rd32(head) : 0; o; o = res_same_type(o)) {
		g_gen.steps++;
		if (!gen_is_clone(o))
			continue;
		const uint32_t of = rd32(o + 0x28);

		/* one that became a clone after it was looked at */
		g_clones.late |= g_clones.known && !gen_owner(of, 1) && check;
		if (of == h && !found)
			found = rd32(o + 0x14);
	}
	/* owners long gone fill the table: made anew next time */
	if (check)
		g_clones.known = 0;
	return found;
}

/* the first clone of the generator with handle h: its handle, or 0 */
static uint32_t gen_clone_of(uint32_t h)
{
	wr32(RES_WALKS, rd32(RES_WALKS) + 1);
	if (g_clones.known)
		gen_look();
	else
		g_clones.n = 0;
	if (g_clones.known && !g_clones.late && ++g_clones.ends % GEN_AGAIN &&
	    !gen_owner(h, 0))
		return 0;
	return gen_walk(h);
}

static void gen_dtor_fast(Guest *g)
{
	const uint32_t o = g->ecx, attach = o + 0x30;
	uint32_t clone, p;

	wr32(o, GEN_VT);
	wr32(attach, GEN_VT_ATTACH);
	while ((clone = gen_clone_of(rd32(o + 0x14))) != 0) {
		g_gen.clones++;
		guest_thiscall(RES_REMOVE, rd32(RES_ROOT), 1, &clone);
	}
	g_gen.ends++;
	genfast_log(rt_monotonic_ns());
	guest_thiscall(ATTACH_END, attach, 0, NULL);
	guest_thiscall(GEN_KILL_ALL, o, 1, (uint32_t[]){ 0 });
	p = rd32(o + 0xa8);
	if (p) {
		guest_thiscall(rd32(rd32(p) + 0x18), p, 1, (uint32_t[]){ 1 });
		wr32(o + 0xa8, 0);
	}
	p = rd32(o + 0xa4);
	if (p) {
		guest_call(GEN_FREE_MATRIX, 1, &p);
		wr32(o + 0xa4, 0);
	}
	guest_thiscall(ATTACH_DTOR, attach, 0, NULL);
	guest_thiscall(RES_DTOR, o, 0, NULL);
	rt_return(g, o, 0);
}

/* returns the resource a walk is at and moves it on */
static void res_iter_fast(Guest *g)
{
	const uint32_t it = g->ecx, at = rd32(it + 0x14);
	const uint32_t want = rd32(it + 0xc), mask = rd32(it + 0x10);
	uint32_t o = at;

	/* (within one file: the game's) */
	if (rd32(it)) {
		RT_NEXT(res_iter, res_iter_fast, g);
		return;
	}
	if (at) {
		do {
			o = res_same_type(o);
		} while (o && want && (rd32(o + 0x20) & mask) != want);
		wr32(it + 0x14, o);
	}
	rt_return(g, at, 4);
}

/* strncmp(a, b, 16) == 0, a's words in hand */
static int name_same(const uint32_t a[4], uint32_t b)
{
	for (uint32_t i = 0; i < 4; ++i) {
		const uint32_t w = rd32(b + 4 * i);

		for (uint32_t c = 0; c < 32; c += 8) {
			if ((a[i] ^ w) >> c & 0xff)
				return 0;
			if (!(w >> c & 0xff))
				return 1;
		}
	}
	return 1;
}

/* the first of the list with the name; whole: 1 those made, 0 the rest */
static uint32_t model_named(uint32_t m, const uint32_t name[4], int any,
			    uint32_t made)
{
	for (; m; m = rd32(m))
		if ((any || (rd8(m + 0xdd) != 0) == made) &&
		    !((name[0] ^ rd32(m + 8)) & 0xff) && name_same(name, m + 8))
			return m;
	return 0;
}

/* (name, 1: one that is made before one that is not) */
static void model_find_fast(Guest *g)
{
	const uint32_t head = rd32(g->ecx + 4), at = rt_arg(g, 0);
	const uint32_t name[4] = { rd32(at), rd32(at + 4), rd32(at + 8),
				   rd32(at + 12) };
	uint32_t m;

	if (rt_arg(g, 1) == 0) {
		m = model_named(head, name, 1, 0);
	} else {
		m = model_named(head, name, 0, 1);
		if (!m)
			m = model_named(head, name, 0, 0);
	}
	rt_return(g, m, 8);
}

static void setup_genfast(void)
{
	if (!g_res)
		return;
	RT_WRAP(model_find, RT_ORDER_LATE, model_find_fast);
	RT_WRAP(gen_dtor, RT_ORDER_LATE, gen_dtor_fast);
	RT_WRAP(res_iter, RT_ORDER_LATE, res_iter_fast);
}

#else
#if defined(HAVE_RESFAST)
static void gen_linked(uint32_t h)
{
	(void)h;
}
#endif
static void setup_genfast(void)
{
}
#endif
