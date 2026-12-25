/*
 * The map's box tests and line tests as native code (host/mapfast.h); the
 * arithmetic is in host/mapfast_core.h.
 *
 * Each wrap returns what the translation returns and leaves the same guest
 * memory, but for the dead stack below esp. Volatile registers and flags are
 * not kept, as the callers are compiled code.
 *
 * The walk is the game's: cells near the line's start, then placements, then
 * triangles. The saving is in what each step costs. A box corner only asks
 * about the planes still in question. A triangle is refused by its signs
 * before the division, and the line is only scaled to length 1 when a sign is
 * too close to call.
 *
 * At level 2 the line tests also refuse cells and triangles by their bounds,
 * and keep the last answers (host/mapcol.inc).
 */
#include "mapfast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "ftol_core.h"
#include "mapfast_core.h"
#include "runtime.h"

#if defined(FFXI_WRAP_MAP_BOX) && defined(FFXI_WRAP_MAP_TREE) &&               \
	defined(FFXI_WRAP_MAP_RAY_FACE) && defined(FFXI_WRAP_MAP_RAY_STATE) && \
	defined(FFXI_WRAP_MAP_RAY_NEAR) &&                                     \
	defined(FFXI_WRAP_MAP_RAY_GROUND) && defined(FFXI_WRAP_MAP_RAY) &&     \
	defined(FFXI_MAP_RAY_EPS) && defined(FFXI_MAP_RAY_ROOM) &&             \
	defined(FFXI_MAP_RAY_CLASS) && defined(FFXI_MAP_RAY_FN_MODE) &&        \
	defined(FFXI_MAP_RAY_FN_RENT) && defined(FFXI_MAP_RAY_FN_HEAD) &&      \
	defined(FFXI_MAP_RAY_FN_NEXT) && defined(FFXI_MAP_RAY_FN_KIND) &&      \
	defined(FFXI_MAP_RAY_FN_PLACE) && defined(FFXI_MAP_RAY_FN_ACTOR) &&    \
	defined(FFXI_SCENE_ZONE_DRAW) && defined(FFXI_SCENE_ZONE_DRAW_END)
#define HAVE_MAPFAST 1
/* Level 2 must know when the game frees a map. */
#if defined(FFXI_HOOK_HEAP_FREE)
#define HAVE_MAPCOL 1
#endif
#endif

#if defined(HAVE_MAPFAST)

/* An image address as the guest has it. */
#define A_(a) ((uint32_t)(a) + RD)

enum {
	MF_BOX,
	MF_TREE,
	MF_FACE, /* the ground below, back faces refused */
	MF_STATE, /* what the ground at a place is, but not the point */
	MF_RAY, /* a line, actors too */
	MF_NEAR, /* a line, by the first reach flag */
	MF_GROUND, /* the ground below, by the second */
	MF_KINDS
};
static const char *const mf_name[MF_KINDS] = {
	"box", "tree", "face", "state", "ray", "near", "ground",
};

static int g_on, g_dry;
static struct {
	uint32_t calls[MF_KINDS], dry[MF_KINDS], bad[MF_KINDS];
} g_st;
static char g_first[160];
static uint64_t g_since;

/* The guest functions called, by address. */
enum {
	FN_DRAW,
	FN_DRAW2,
	FN_MODE,
	FN_RENT,
	FN_HEAD,
	FN_NEXT,
	FN_KIND,
	FN_PLACE,
	FN_ACTOR,
	FN_COUNT
};
static const uint32_t fn_at[FN_COUNT] = {
	FFXI_SCENE_ZONE_DRAW, FFXI_SCENE_ZONE_DRAW_END, FFXI_MAP_RAY_FN_MODE,
	FFXI_MAP_RAY_FN_RENT, FFXI_MAP_RAY_FN_HEAD,	FFXI_MAP_RAY_FN_NEXT,
	FFXI_MAP_RAY_FN_KIND, FFXI_MAP_RAY_FN_PLACE,	FFXI_MAP_RAY_FN_ACTOR,
};
static GuestFn g_fn[FN_COUNT];

/* A guest call. g->esp points at the arguments; ret is where it returns. */
static void call(Guest *g, int fn, uint32_t ret)
{
	g->esp -= 4;
	wr32(g->esp, A_(ret));
	g_fn[fn](g);
}

static void push(Guest *g, uint32_t v)
{
	g->esp -= 4;
	wr32(g->esp, v);
}

/* ---- boxes ---- */

#if defined(FFXI_HOOK_CULL_TEST)
extern GuestFn rt_hook_cull_test;
#define BOX_HOOKED (rt_hook_cull_test != NULL)
#else
#define BOX_HOOKED 0
#endif

/* f_101802e0(this; matrix, box), stdcall. */
static void box_native(Guest *g)
{
	union mp_mat m;

	mp_load_mat(&m, rd32(g->esp + 4), 4);
	rt_return(g, mp_box_outside(m.f, rd32(g->esp + 8)), 8);
}

enum {
	/* the map renderer */
	MR_LATER = 0x37540, /* the models drawn after: 12 bytes each */
	MR_LATER_N = 0x38d40,
	MR_LATER_MAX = 0x200,
	MR_VIEW2 = 0x38edc,
	MR_VIEW = 0x38fdc,
	MR_MODE = 0x3949c, /* 2: the other way to draw a model */
	/* a node: its box's corners, its models, else four children */
	ND_LIST = 0x60,
	ND_COUNT = 0x64,
	ND_CHILD = 0x68,
	/* a model */
	MD_STATE = 0x08,
	MD_LATER = 0x0f,
};

struct tree {
	Guest *g;
	uint32_t self, arg, second;
	int loaded; /* m is the view's matrix; a draw may change it */
	union mp_mat m;
};

/* A visible node's models: drawn, or put on the list drawn after. */
static void tree_models(struct tree *t, uint32_t node, uint32_t sp)
{
	Guest *g = t->g;
	const uint32_t self = t->self;

	for (int32_t i = 0; i < (int32_t)rd32(node + ND_COUNT); ++i) {
		uint32_t model = rd32(rd32(node + ND_LIST) + 4u * (uint32_t)i);
		int other;

		if (rd8(model + MD_STATE) <= 1)
			continue;
		if (rd8(model + MD_LATER)) {
			uint32_t n = rd32(self + MR_LATER_N);
			uint32_t at = self + MR_LATER + 12u * n;

			if ((int32_t)n >= MR_LATER_MAX)
				continue;
			wr32(at, model);
			wr32(at + 4, t->arg);
			wr32(at + 8, t->second);
			wr32(self + MR_LATER_N, n + 1);
			continue;
		}
		other = rd32(self + MR_MODE) == 2;
		g->esp = sp;
		push(g, t->second);
		push(g, model);
		push(g, t->arg);
		g->ecx = self;
		g->ebx = node;
		g->ebp = t->second;
		g->esi = self;
		g->edi = t->arg;
		call(g, other ? FN_DRAW2 : FN_DRAW,
		     other ? 0x1017b0a2u : 0x1017b0a9u);
		t->loaded = mp_mut(4);
	}
}

/* sp: the guest stack as the game has it in this node, below its registers */
static void tree_node(struct tree *t, uint32_t node, uint32_t sp)
{
	if (!t->loaded) {
		mp_load_mat(&t->m, t->self + (t->second ? MR_VIEW2 : MR_VIEW),
			    4);
		t->loaded = 1;
	}
	if (mp_box_outside(t->m.f, node))
		return;
	if (rd32(node + ND_LIST)) {
		tree_models(t, node, sp);
		return;
	}
	for (uint32_t i = 0; i < 4; ++i) {
		uint32_t child = rd32(node + ND_CHILD + 4u * i);

		/* Three arguments, the return address, four registers. */
		if (child)
			tree_node(t, child, sp - 32);
	}
}

/* f_1017afe0(this; arg, node, second view), stdcall. */
static void tree_native(Guest *g)
{
	const Guest in = *g;
	struct tree t;

	t.g = g;
	t.self = g->ecx;
	t.arg = rt_arg(g, 0);
	t.second = rt_arg(g, 2);
	t.loaded = 0;
	tree_node(&t, rt_arg(g, 1), g->esp - 16);
	g->ebx = in.ebx;
	g->ebp = in.ebp;
	g->esi = in.esi;
	g->edi = in.edi;
	g->esp = in.esp + 16;
}

/* ---- lines ---- */

struct walk {
	int kind;
	uint32_t self, p0, p1;
	uint32_t out; /* where the point goes; not MF_STATE */
	uint32_t flag; /* MF_STATE: the game's own flag, on its stack */
	float best; /* the nearest hit's squared distance */
	float best_area; /* the same, of the blocks that name the area */
	float lo, hi; /* the line's heights */
	double eps;
	int found;
	union mp_vec a, b;
};

static void walk_points(struct walk *w)
{
	mp_load3(&w->a, w->p0);
	mp_load3(&w->b, w->p1);
}

static int32_t cell_of(float origin, float at)
{
	uint32_t lo, hi;

	ftol_core(((double)origin + at) * 0.25, &lo, &hi);
	return (int32_t)lo;
}

/* MF_STATE: the placement's flag, and the area where the block names it. */
static MP_NOINLINE void hit_state(struct walk *w, uint32_t pl, uint32_t flags,
				  int area, const struct mp_tri *t)
{
	union mp_mat m;
	double dx, dy, dz, d;

	mp_load_mat(&m, pl, 3);
	dx = (float)(w->a.f[0] - mp_col(m.f, t->p, 0, 0));
	dy = w->a.f[1] - mp_col(m.f, t->p, 1, 0);
	dz = (double)w->a.f[2] - (float)mp_col(m.f, t->p, 2, 0);
	d = fr_keep(fr_keep(dz * dz) + fr_keep(dy * dy)) + dx * dx;
	if (w->best > d) {
		w->found = 1;
		w->best = (float)d;
		wr32(w->self + MP_HIT_BIT, rd32(pl + MP_PL_BITS) >> 2 & 1u);
		wr32(w->self + MP_HIT_FLAGS, flags);
	}
	if (area && w->best_area > d) {
		w->found = 1;
		w->best_area = (float)d;
		wr32(w->self + MP_HIT_AREA, rd32(pl + MP_PL_AREA));
	}
	if (w->found)
		wr8(w->flag, 1);
}

/* The others: the point, the ground's normal and what the ground is. */
static MP_NOINLINE void hit_point(struct walk *w, uint32_t pl, uint32_t flags,
				  const struct mp_tri *t)
{
	const uint32_t self = w->self;
	union mp_mat m;
	union mp_vec at;
	double d, e;
	uint32_t bits;

	mp_load_mat(&m, pl, 3);
	for (int i = 0; i < 3; ++i)
		at.f[i] = (float)mp_col(m.f, t->p, i, 0);
	e = (double)w->a.f[2] - at.f[2];
	d = fr_keep(e * e);
	e = (double)w->a.f[1] - at.f[1];
	d = fr_keep(d + fr_keep(e * e));
	e = (double)w->a.f[0] - at.f[0];
	d = d + fr_keep(e * e);
	if (w->best <= d)
		return;
	w->best = (float)d;
	w->found = 1;
	for (unsigned int i = 0; i < 3; ++i) {
		const float col[3] = { rdf32(pl + MP_PL_NORMALS + 4u * i),
				       rdf32(pl + MP_PL_NORMALS + 12 + 4u * i),
				       rdf32(pl + MP_PL_NORMALS + 24 +
					     4u * i) };

		wr32(w->out + 4u * i, at.u[i]);
		wrf32(self + MP_HIT_N + 4u * i, (float)mp_dot(col, t->n.f));
		if (w->kind == MF_FACE)
			wr32(self + MP_HIT_LOCAL_N + 4u * i, t->n.u[i]);
	}
	bits = rd32(pl + MP_PL_BITS);
	wr32(self + MP_HIT_FLAGS, flags);
	wr32(self + MP_HIT_A, (uint32_t)((int32_t)(bits << 6) >> 12));
	wr32(self + MP_HIT_BIT, bits >> 2 & 1u);
	wr32(self + MP_HIT_B, (bits >> 26 & 3u) << 3 | (bits >> 3 & 7u));
	wr32(self + MP_HIT_C, rd32(pl + MP_PL_C));
	wr32(self + MP_HIT_D, rd32(pl + MP_PL_D));
	wr32(self + MP_HIT_AREA, rd32(pl + MP_PL_AREA));
	/* The caller may ask for the point in place of an end of the line. */
	walk_points(w);
}

/* Whether a triangle's bounds and the line's meet (host/mapcol.inc). */
static inline MP_ALWAYS int mc_meets(uint32_t line, uint32_t tri)
{
	return (((line | 0x80808080u) - tri) & 0x80808080u) == 0x80808080u;
}

/* One mesh as placed. words: its triangles' bounds, NULL to test them all. */
static inline MP_ALWAYS void mesh_tris(struct walk *w, uint32_t pl,
				       uint32_t mesh, int area,
				       const uint32_t *words, uint32_t line)
{
	const int count = (int16_t)rd16(mesh + MP_ME_COUNT);
	const int skip = w->kind == MF_RAY && rd16(mesh + MP_ME_THROUGH);
	const int face = w->kind == MF_FACE;
	const uint32_t points = rd32(mesh + MP_ME_POINTS);
	const uint32_t normals = rd32(mesh + MP_ME_NORMALS);
	uint32_t at = rd32(mesh + MP_ME_TRIS);
	struct mp_line l;
	struct mp_near near;
	struct mp_tri t;

	if (count <= 0)
		return;
	mp_line_local(&l, pl + MP_PL_INVERSE, w->a.f, w->b.f,
		      w->kind == MF_STATE ? 2 : 1);
	for (int i = 0; i < count; ++i, at += 8) {
		if (words && !mc_meets(line, words[i]))
			continue;
		if (skip && (rd8(at + 5) & 0x40))
			continue;
		if (!mp_tri_near(&l, points, normals, at, face, &t, &near) ||
		    !mp_tri_hit(&l, points, at, face, w->eps, &near, &t))
			continue;
		if (w->kind == MF_STATE)
			hit_state(w, pl, mp_tri_flags(at), area, &t);
		else
			hit_point(w, pl, mp_tri_flags(at), &t);
	}
}

static MP_NOINLINE void walk_mesh(struct walk *w, uint32_t pl, uint32_t mesh,
				  int area)
{
	mesh_tris(w, pl, mesh, area, NULL, 0);
}

/* A placement above or below the line, or of the area skipped. */
static inline MP_ALWAYS int pair_missed(const struct walk *w, uint32_t pl)
{
	return rdf32(pl + MP_PL_LOW) > w->hi ||
	       rdf32(pl + MP_PL_HIGH) < w->lo ||
	       rd32(pl + MP_PL_SELF) == rd32(w->self + MP_SELF);
}

static inline MP_ALWAYS uint32_t block_next(uint32_t block, uint32_t head)
{
	return rd32(block + 4 + 8 * (head & MP_BK_PAIRS));
}

static void walk_block(struct walk *w, uint32_t block, uint32_t head)
{
	uint32_t at = block + 4;

	for (uint32_t n = head & MP_BK_PAIRS; n; --n, at += 8) {
		const uint32_t pl = rd32(at), mesh = rd32(at + 4);

		if (mesh && !pair_missed(w, pl))
			walk_mesh(w, pl, mesh, !(head & MP_BK_DOOR));
	}
}

/* The part of the grid a line is tested in. */
struct cells {
	uint32_t at;
	int32_t nx, x0, x1, z0, z1;
};

#if defined(HAVE_MAPCOL)
#include "mapcol.inc"
#endif

static void walk_cells(struct walk *w, const struct cells *c)
{
	for (int32_t z = c->z0; z <= c->z1; ++z)
		for (int32_t x = c->x0; x <= c->x1; ++x) {
			uint32_t block =
				rd32(c->at + 4u * (uint32_t)(c->nx * z + x));

			while (block) {
				const uint32_t head = rd32(block);

				if (!(head & MP_BK_OFF))
					walk_block(w, block, head);
				block = block_next(block, head);
			}
		}
}

/* The cells around the line's start: 0 when it is off the grid. */
static int walk_grid(struct walk *w, int reach)
{
	const uint32_t self = w->self;
	int32_t cx, cz, nx, nz;
	struct cells c;

	c.at = rd32(self + MP_CELLS);
	if (!c.at)
		return 0;
	walk_points(w);
	w->lo = w->a.f[1] < w->b.f[1] ? w->a.f[1] : w->b.f[1];
	w->hi = w->a.f[1] < w->b.f[1] ? w->b.f[1] : w->a.f[1];
	nx = (int32_t)rd32(self + MP_CELLS_X);
	nz = (int32_t)rd32(self + MP_CELLS_Z);
	cx = cell_of(rdf32(self + MP_ORIGIN_X), w->a.f[0]);
	if (cx < 0 || cx >= nx)
		return 0;
	cz = cell_of(rdf32(self + MP_ORIGIN_Z), w->a.f[2]);
	if (cz < 0 || cz >= nz)
		return 0;
	c.nx = nx;
	c.x0 = cx - reach < 0 ? 0 : cx - reach;
	c.x1 = cx + reach > nx - 1 ? nx - 1 : cx + reach;
	c.z0 = cz - reach < 0 ? 0 : cz - reach;
	c.z1 = cz + reach > nz - 1 ? nz - 1 : cz + reach;
	w->best = w->best_area = 1000000.0f;
	w->eps = rdf32(A_(FFXI_MAP_RAY_EPS));
#if defined(HAVE_MAPCOL)
	if (g_on > 1 && mc_can(w)) {
		mc_walk(w, &c);
		return 1;
	}
#endif
	walk_cells(w, &c);
	return 1;
}

/*
 * KO_LineCollision's last part: the actors that are models. frame: the game's
 * esp in it. 1 when an actor is hit nearer.
 */
static int ray_actors(Guest *g, struct walk *w, uint32_t frame)
{
	uint32_t room, actor;
	int hit = 0;

	g->esp = frame;
	push(g, 6);
	call(g, FN_MODE, 0x1016a458u);
	g->esp = frame;
	if (g->eax & 0xffu)
		return 0;
	room = rd32(A_(FFXI_MAP_RAY_ROOM));
	if (!room)
		return 0;
	g->ecx = room;
	call(g, FN_RENT, 0x1016a476u);
	if (g->eax & 0xffu)
		return 0;
	call(g, FN_HEAD, 0x1016a47fu);
	wrf32(frame + 0x24, w->best);
	for (actor = g->eax; actor; actor = g->eax) {
		uint32_t place;

		g->ebx = w->p0;
		g->edi = w->self;
		g->esi = actor;
		push(g, A_(FFXI_MAP_RAY_CLASS));
		g->ecx = actor;
		call(g, FN_KIND, 0x1016a491u);
		if (!(g->eax & 0xffu))
			goto next;
		push(g, frame + 0xd0);
		push(g, frame + 0xc0);
		g->ecx = actor;
		call(g, FN_PLACE, 0x1016a4b0u);
		place = g->eax;
		if (!place)
			goto next;
		push(g, w->out);
		push(g, w->p1);
		push(g, w->p0);
		push(g, frame + 0xd0);
		push(g, frame + 0xc0);
		push(g, place);
		push(g, frame + 0x24);
		g->ecx = w->self;
		call(g, FN_ACTOR, 0x1016a4e2u);
		if (g->eax & 0xffu)
			hit = 1;
next:
		g->ecx = actor;
		call(g, FN_NEXT, 0x1016a4f2u);
	}
	return hit;
}

/* The line tests (this; start, end, out), stdcall: al says a hit. */
static void ray_native(Guest *g, int kind)
{
	const Guest in = *g;
	struct walk w;
	int reach = 2, on;
	uint32_t wide = 0; /* the flag for a reach of two cells, not one */

	w.found = 0;
	w.flag = 0;
	w.kind = kind;
	w.self = g->ecx;
	w.p0 = rt_arg(g, 0);
	w.p1 = rt_arg(g, 1);
	w.out = rt_arg(g, 2);
	wr32(w.self + MP_HIT_AREA, 0);
	if (kind == MF_FACE || kind == MF_NEAR)
		wide = MP_WIDE_NEAR;
	if (kind == MF_STATE || kind == MF_GROUND)
		wide = MP_WIDE_GROUND;
	if (wide)
		reach = rd8(w.self + wide) ? 2 : 1;
	if (kind == MF_STATE) {
		wr32(w.self + MP_HIT_BIT, 0);
		/*
		 * The game does not clear its flag. With no hit it returns
		 * what the stack held.
		 */
		w.flag = in.esp - 0xb5;
	}
	on = walk_grid(&w, reach);
	if (on && kind == MF_STATE)
		w.found = rd8(w.flag);
	if (on && kind == MF_RAY && ray_actors(g, &w, in.esp - 0xe0))
		w.found = 1;
	g->ebx = in.ebx;
	g->ebp = in.ebp;
	g->esi = in.esi;
	g->edi = in.edi;
	g->esp = in.esp;
	rt_return(g, on ? (uint32_t)w.found : 0, 12);
}

/* ---- the dry check ---- */

enum { SEEN_N = 16 };

/* What a line test may write: words of the map object, then the point. */
struct seen {
	uint32_t w[SEEN_N];
};

static uint32_t seen_at(const Guest *g, unsigned int i)
{
	if (i == 0)
		return g->ecx + MP_HIT_AREA;
	if (i < 4)
		return g->ecx + MP_HIT_LOCAL_N + 4u * (i - 1);
	if (i < 13)
		return g->ecx + MP_HIT_N + 4u * (i - 4);
	return rd32(g->esp + 12) + 4u * (i - 13);
}

static void seen_get(const Guest *g, struct seen *s)
{
	for (unsigned int i = 0; i < SEEN_N; ++i)
		s->w[i] = rd32(seen_at(g, i));
}

static void seen_put(const Guest *g, const struct seen *s)
{
	for (unsigned int i = 0; i < SEEN_N; ++i)
		wr32(seen_at(g, i), s->w[i]);
}

/* Two NaNs are the same: which one comes out is up to the compiler. */
static int seen_same(const struct seen *a, const struct seen *b)
{
	for (unsigned int i = 0; i < SEEN_N; ++i)
		if (a->w[i] != b->w[i] &&
		    ((a->w[i] & 0x7fffffffu) <= 0x7f800000u ||
		     (b->w[i] & 0x7fffffffu) <= 0x7f800000u))
			return 0;
	return 1;
}

static void dry(Guest *g, int kind, GuestFn orig)
{
	const Guest in = *g;
	struct seen before, native, game;
	uint8_t flag = rd8(in.esp - 0xb5);
	uint32_t ret;
	int same;

	if (kind == MF_BOX) {
		box_native(g);
	} else {
		seen_get(&in, &before);
		ray_native(g, kind);
		seen_get(&in, &native);
		seen_put(&in, &before);
		wr8(in.esp - 0xb5, flag);
	}
	ret = g->eax & 0xffu;
	*g = in;
	orig(g);
	same = ret == (g->eax & 0xffu);
	if (kind != MF_BOX) {
		seen_get(&in, &game);
		same &= seen_same(&game, &native);
	}
	g_st.dry[kind]++;
	if (same)
		return;
	if (!g_st.bad[kind]++ && !g_first[0])
		snprintf(g_first, sizeof(g_first),
			 "%s: game %u, native %u, call %u", mf_name[kind],
			 (unsigned int)(g->eax & 0xffu), (unsigned int)ret,
			 (unsigned int)g_st.dry[kind]);
}

/* ---- the wraps ---- */

static void w_box(Guest *g)
{
	g_st.calls[MF_BOX]++;
	if (BOX_HOOKED)
		rt_orig_map_box(g);
	else if (g_dry)
		dry(g, MF_BOX, rt_orig_map_box);
	else
		box_native(g);
}

/*
 * The walk draws, so the dry check cannot run it twice. It leaves it to the
 * game, whose own box tests come through w_box.
 */
static void w_tree(Guest *g)
{
	g_st.calls[MF_TREE]++;
	if (BOX_HOOKED || g_dry)
		rt_orig_map_tree(g);
	else
		tree_native(g);
}

static void w_ray(Guest *g, int kind, GuestFn orig)
{
	g_st.calls[kind]++;
	if (g_dry)
		dry(g, kind, orig);
	else
		ray_native(g, kind);
}

static void w_face(Guest *g)
{
	w_ray(g, MF_FACE, rt_orig_map_ray_face);
}

static void w_state(Guest *g)
{
	w_ray(g, MF_STATE, rt_orig_map_ray_state);
}

static void w_line(Guest *g)
{
	w_ray(g, MF_RAY, rt_orig_map_ray);
}

static void w_near(Guest *g)
{
	w_ray(g, MF_NEAR, rt_orig_map_ray_near);
}

static void w_ground(Guest *g)
{
	w_ray(g, MF_GROUND, rt_orig_map_ray_ground);
}

static void install(void)
{
	const int on = g_on || g_dry;

	RT_WRAP_IF(map_box, on, RT_ORDER_NORMAL, w_box);
	RT_WRAP_IF(map_tree, on, RT_ORDER_NORMAL, w_tree);
	RT_WRAP_IF(map_ray_face, on, RT_ORDER_NORMAL, w_face);
	RT_WRAP_IF(map_ray_state, on, RT_ORDER_NORMAL, w_state);
	RT_WRAP_IF(map_ray, on, RT_ORDER_NORMAL, w_line);
	RT_WRAP_IF(map_ray_near, on, RT_ORDER_NORMAL, w_near);
	RT_WRAP_IF(map_ray_ground, on, RT_ORDER_NORMAL, w_ground);
#if defined(HAVE_MAPCOL)
	RT_HOOK_IF(heap_free, g_on > 1, RT_ORDER_NORMAL, mc_freed);
#endif
}

static int find_functions(void)
{
	for (int i = 0; i < FN_COUNT; ++i) {
		g_fn[i] = rt_lookup(fn_at[i]);
		if (!g_fn[i])
			return 0;
	}
	return 1;
}
#endif

void mapfast_setup(void)
{
#if defined(HAVE_MAPFAST)
	const char *on = getenv("FFXI_MAPFAST");
	const char *dry = getenv("FFXI_MAPFAST_DRY");

	g_dry = dry && dry[0] == '1';
	g_since = rt_monotonic_ns();
	if (on && on[0] == '2')
		mapfast_set(2);
	else if (g_dry || (on && on[0] == '1'))
		mapfast_set(1);
#endif
}

int mapfast_set(int on)
{
#if defined(HAVE_MAPFAST)
	if (!on && g_dry)
		return -2;
	if (on && !find_functions()) {
		rt_log("[mapfast] a function is missing: the game's own run\n");
		g_dry = 0;
		return -1;
	}
	g_on = on < 0 ? 0 : on > 2 ? 2 : on;
#if defined(HAVE_MAPCOL)
	if (g_on > 1 && !mc_open_tables())
		g_on = 1;
#else
	if (g_on > 1)
		g_on = 1;
#endif
	install();
	rt_log("[mapfast] map boxes and lines: %s%s\n",
	       g_dry ? "both, compared" :
	       g_on  ? "native" :
		       "the game's",
	       g_on > 1 ? ", with bounds and the last answers" : "");
	return 0;
#else
	(void)on;
	return -1;
#endif
}

int mapfast_get(void)
{
#if defined(HAVE_MAPFAST)
	return g_on;
#else
	return 0;
#endif
}

unsigned int mapfast_dry_calls(void)
{
	unsigned int n = 0;
#if defined(HAVE_MAPFAST)

	for (int i = 0; i < MF_KINDS; ++i)
		n += g_st.dry[i];
#endif
	return n;
}

unsigned int mapfast_dry_bad(void)
{
	unsigned int n = 0;
#if defined(HAVE_MAPFAST)

	for (int i = 0; i < MF_KINDS; ++i)
		n += g_st.bad[i];
#endif
	return n;
}

void mapfast_frame(void)
{
#if defined(HAVE_MAPFAST)
	const uint64_t now = g_on ? rt_monotonic_ns() : 0;
	char line[160];
	int n = 0;

#if defined(HAVE_MAPCOL)
	if (g_on > 1)
		mc_frame();
#endif
	if (!g_on || now - g_since < 5000000000ull)
		return;
	g_since = now;
	for (int i = 0; i < MF_KINDS; ++i)
		n += snprintf(line + n, sizeof(line) - (size_t)n, " %s %u",
			      mf_name[i], (unsigned int)g_st.calls[i]);
	rt_log("[mapfast] calls:%s\n", line);
#if defined(HAVE_MAPCOL)
	if (g_on > 1)
		rt_log("[mapfast] answers used again %u, blocks measured %u, all dropped %u\n",
		       (unsigned int)g_mcs.reused, (unsigned int)g_mcs.measured,
		       (unsigned int)g_mcs.drops);
#endif
	if (g_dry)
		rt_log("[mapfast] compared %u, different %u%s%s\n",
		       mapfast_dry_calls(), mapfast_dry_bad(),
		       g_first[0] ? ", first " : "", g_first);
#endif
}
