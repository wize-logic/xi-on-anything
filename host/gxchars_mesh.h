/*
 * A character mesh given to the device in one call (FFXI_GX_CHARS_FAST bit 8,
 * d3d8.h d3d8_chars_mesh). Included by gxchars.c alone.
 *
 * b_walk sets the device for every record and gives each segment's group by
 * itself. A plan, kept with the mesh's program, lists only the records and the
 * groups. b_mesh reads the records' values again, as the walk does, and gives
 * the groups of one light set together. It then leaves the device, the guest's
 * globals and the counts as the walk would.
 *
 * It returns how many groups were drawn. The walk draws the rest, from the
 * start, with those left out. Left to the walk whole: a silhouette drawn with
 * its mesh, a flat environment map (its matrix names the packet), a texture not
 * looked up yet, and draws whose order shows.
 */
#pragma once

enum { PLAN_MAT, PLAN_TEX, PLAN_GROUP };
struct PlanStep {
	uint32_t at; /* a record's address */
	/* a group: struct GfxNative's idx_all and idx_top */
	uint32_t idx, top;
	uint16_t seg, nops;
	uint8_t kind;
	uint8_t hidden; /* a material's */
};
struct GxcPlan {
	uint32_t n; /* 0: the walk's alone */
	uint32_t ngroups, empty;
	uint32_t prims, draws; /* of one half */
	uint32_t a5, a6;
	struct PlanStep s[];
};

enum { MESH_BATCH = 64 };
static struct D3d8MeshGroup g_mesh[MESH_BATCH];

/* whether the model hides the material at r now */
static int b_hidden(uint32_t model, uint32_t vbuf, uint32_t r)
{
	uint32_t cls = (rd32(r + 0xc) >> 8) & 15;

	if (rd8(vbuf + 0x69) && rd16(r + 0x1c))
		cls = 8;
	return rd8(model + 0xa8 + cls) != 0;
}

/* a texture record's interface */
static uint32_t b_iface(uint32_t t)
{
	const uint32_t a = rd32(t + 0x40);

	return a ? a : rd32(t + 0x44);
}

/* the groups b_walk would make, with the model's hidden materials as now */
static struct GxcPlan *plan_make(const struct GxcProg *pr, uint32_t model,
				 uint32_t vbuf)
{
	struct PlanStep grp = { .kind = PLAN_GROUP };
	struct GxcPlan *pl;
	uint32_t n = 0;
	int hidden = 0;

	for (uint32_t i = 0; i < pr->nsteps; ++i)
		n += pr->steps[i].kind == GXC_STEP_MAT ||
		     pr->steps[i].kind == GXC_STEP_TEX;
	/* (a group before each record and one at the end) */
	pl = (struct GxcPlan *)calloc(
		1, sizeof(*pl) + (2 * n + 1) * sizeof(pl->s[0]));
	if (!pl)
		return NULL;
	for (uint32_t i = 0; i <= pr->nsteps; ++i) {
		const struct GxcStep *s = i < pr->nsteps ? &pr->steps[i] : NULL;
		const int mat = s && s->kind == GXC_STEP_MAT;

		if (grp.nops && (!s || mat || s->kind == GXC_STEP_TEX)) {
			pl->s[pl->n++] = grp;
			pl->ngroups++;
			grp.nops = 0;
			grp.idx = 0;
			grp.top = 0;
		}
		if (!s)
			break;
		if (mat || s->kind == GXC_STEP_TEX) {
			struct PlanStep *q = &pl->s[pl->n++];

			if (mat)
				hidden = b_hidden(model, vbuf, s->at + 2);
			q->kind = mat ? PLAN_MAT : PLAN_TEX;
			q->at = s->at;
			q->hidden = (uint8_t)(mat && hidden);
			continue;
		}
		if (s->kind != GXC_STEP_DRAW)
			continue;
		if (s->prim == 4)
			pl->a5 += 3u * s->n;
		else
			pl->a6 += s->n + 2u;
		if (hidden)
			continue;
		pl->prims += s->n;
		pl->draws++;
		if (!s->n) {
			pl->empty++;
			continue;
		}
		if (!grp.nops)
			grp.seg = (uint16_t)s->seg;
		if (++grp.nops > 64) {
			/* (more than the runtime takes in a group) */
			pl->n = 0;
			break;
		}
		grp.idx += s->count;
		grp.top = s->hi > grp.top ? s->hi : grp.top;
	}
	return pl;
}

/* the program's plan, made again when the model hides other materials */
static const struct GxcPlan *plan_get(struct GxcProg *pr, uint32_t model,
				      uint32_t vbuf)
{
	struct GxcPlan *pl = (struct GxcPlan *)pr->plan;

	for (uint32_t i = 0; pl && i < pl->n; ++i)
		if (pl->s[i].kind == PLAN_MAT &&
		    b_hidden(model, vbuf, pl->s[i].at + 2) != pl->s[i].hidden) {
			free(pl);
			pl = NULL;
		}
	if (!pl)
		pl = plan_make(pr, model, vbuf);
	pr->plan = pl;
	return pl && pl->n ? pl : NULL;
}

/* the streams, indices and shader of the mesh's groups, as the walk's */
static void b_mesh_streams(uint32_t vbuf, int mirror, struct BOut *o)
{
	const uint32_t vsh = rd32(vbuf + 0x64);

	o->vs = vsh;
	if (vsh)
		d3d8_host_vs(vsh);
	for (uint32_t k = 0; k < 3; ++k) {
		const uint32_t vb = rd32(vbuf + 0x44 + 4 * k);
		const uint32_t half =
			mirror && k < 2 ? rd32(vbuf + 0x50 + 4 * k) : 0;

		o->streams[k] = mirror && k < 2 ? half : vb;
		o->strides[k] = k == 2 ? 8 : 12;
		if (half || vb)
			d3d8_host_stream(k, half ? half : vb, o->strides[k]);
	}
	o->streams_set = 1;
	d3d8_host_indices(rd32(vbuf + 0x40), 0);
}

/* the values the records set, as b_walk's */
struct MeshNow {
	uint32_t tf, factor;
	uint32_t tex0, tex1; /* the interfaces bound */
	int textured, shine, lit;
	int has1, shone; /* stage 1's texture, its matrix set */
	uint32_t env; /* reflecting materials */
};

/* a material's record; 0: the walk's */
static int b_mesh_mat(const struct PlanStep *q, int pal, uint32_t dev,
		      struct MeshNow *w, struct BOut *o)
{
	const uint32_t r = q->at + 2, envp = rd32(FFXI_SCENE_ENV_TEX);
	const int maps = rd8(dev + 0x921) == 1;

	if (rd16(r + 0xe) && envp && rd32(envp) && maps)
		return 0;
	w->shine = maps && !(rdf32(r + 0x28) == 0.0f);
	if (!w->shine) {
		w->tf = b_tfactor(rd32(r), rd32(FFXI_SCENE_TINT));
		return 1;
	}
	if (!pal || !(g_fast & D3D8_CHARS_CUBE))
		return 0;
	w->tf = (w->tf & 0xffffffu) | ftol32((double)rdf32(r + 0x24) *
					     (double)rdf32(FFXI_CHARS_B_HALF))
					      << 24;
	w->shone = 1;
	w->env++;
	o->tex1 = rd32(FFXI_CHARS_B_REFLECT_TEX);
	if (o->tex1)
		w->tex1 = b_iface(o->tex1), w->has1 = 1;
	return 1;
}

/* the device as the walk leaves it */
static void b_mesh_final(const struct MeshNow *w)
{
	static const uint8_t type[] = { 1, 3, 4, 6, 24, 11 };

	d3d8_host_rs(60, w->tf);
	d3d8_host_texture(0, w->tex0);
	d3d8_host_tss(0, 2, w->textured ? 2 : 0);
	d3d8_host_tss(0, 5, w->textured ? 2 : 0);
	if (w->has1)
		d3d8_host_texture(1, w->tex1);
	for (size_t i = 0; i < ARRAY_SIZE(type); ++i)
		d3d8_host_tss(1, type[i], d3d8_mesh_stage(w->shine, type[i]));
	if (w->shone) {
		uint32_t xf[16];

		for (uint32_t k = 0; k < 16; ++k)
			xf[k] = rd32(FFXI_CHARS_B_REFLECT_XF + 4 * k);
		d3d8_host_transform(0x11, xf);
	}
}

static uint32_t b_mesh_give(const struct GfxNative *grp, uint32_t n)
{
	const uint64_t t0 = g_cpkc.on ? rt_monotonic_ns() : 0;
	const uint32_t k = d3d8_chars_mesh(grp, g_mesh, n);

	if (t0)
		g_cpkc.group_ns += rt_monotonic_ns() - t0, g_cpkc.groups += k;
	return k;
}

/*
 * The mesh's groups drawn from the first, their number returned. *whole: all of
 * them, and o and the device as b_walk leaves them. The caller has made the
 * walk's prologue and hide flags.
 */
static uint32_t b_mesh(struct GxcProg *pr, uint32_t model, uint32_t vbuf,
		       struct GfxNative *pass, int mirror, struct BOut *o,
		       int *whole)
{
	const uint32_t dev = rd32(FFXI_SCENE_DEV);
	struct GfxNative grp = pass[0];
	struct MeshNow w;
	const struct GxcPlan *pl;
	uint32_t i, nb = 0, drawn = 0, ops = 0, bare = 0;

	*whole = 0;
#ifdef HAVE_SIL
	if (g_sil && !g_shape_taken && b_sil_gate(model))
		return 0;
#endif
	if (b_order_shows())
		return 0;
	pl = plan_get(pr, model, vbuf);
	if (!pl)
		return 0;
	memset(&w, 0, sizeof(w));
	w.tf = b_tfactor(rd32(FFXI_CHARS_B_COLOR), rd32(FFXI_SCENE_TINT));
	grp.half = mirror ? &pass[1] : NULL;
	if (pl->draws)
		b_mesh_streams(vbuf, mirror, o);
	for (i = 0; i < pl->n; ++i) {
		const struct PlanStep *q = &pl->s[i];
		struct D3d8MeshGroup *d;

		if (q->kind == PLAN_MAT) {
			const uint32_t f = rd32(q->at + 2 + 0x10);

			if (!w.lit || w.factor != f) {
				/* (the groups so far have the old lights) */
				const uint32_t k = nb ? b_mesh_give(&grp, nb) :
							0;

				drawn += k;
				if (k < nb)
					return drawn;
				nb = 0;
				(void)b_actor_lights(o, u2f_(f));
				w.factor = f;
				w.lit = 1;
			}
			if (!b_mesh_mat(q, grp.pal != NULL, dev, &w, o))
				break;
			continue;
		}
		if (q->kind == PLAN_TEX) {
			const uint32_t t = rd32(q->at + 2);

			if (!(rd8(q->at) & 1))
				break;
			w.textured = 1;
			if (t && t != o->tex0)
				o->tex0 = t, w.tex0 = b_iface(t);
			continue;
		}
		if (nb == MESH_BATCH)
			break;
		d = &g_mesh[nb++];
		d->list = &pr->segs[q->seg].list;
		d->ways = &pr->segs[q->seg].cpkt;
		d->seg = q->seg;
		d->nops = q->nops;
		d->idx = q->idx;
		d->top = q->top;
		d->tfactor = w.tf;
		d->tex[0] = w.tex0;
		d->tex[1] = w.tex1;
		d->keep = !w.has1;
		d->textured = (uint8_t)w.textured;
		d->shine = (uint8_t)w.shine;
		ops += q->nops;
		bare += !w.textured;
	}
	if (nb)
		drawn += b_mesh_give(&grp, nb);
	/* (a record left to the walk may come after the last group) */
	if (drawn != pl->ngroups || i < pl->n)
		return drawn;
	b_mesh_final(&w);
	o->prims = pl->prims << mirror;
	o->draws = pl->draws << mirror;
	o->a5 = pl->a5;
	o->a6 = pl->a6;
	g_b.groups += drawn;
	g_b.ops += ops;
	g_b.untextured += bare;
	g_b.empty += pl->empty;
	g_b.env += w.env;
	*whole = 1;
	return drawn;
}

/*
 * The dry check of b_mesh: the device as it was before, as b_mesh left it and
 * as the walk left it from the same start.
 */
static struct {
	uint8_t *was, *mesh;
	struct BOut o;
	int whole;
} g_mesh_dry;

static int b_mesh_dry_start(void)
{
	const size_t n = d3d8_state_bytes();

	if (!g_mesh_dry.was)
		g_mesh_dry.was = (uint8_t *)malloc(3 * n);
	if (!g_mesh_dry.was)
		return 0;
	g_mesh_dry.mesh = g_mesh_dry.was + n;
	d3d8_state_save(g_mesh_dry.was);
	d3d8_state_hold(g_mesh_dry.was, 1);
	return 1;
}

static void b_mesh_dry_back(const struct BOut *o, int whole)
{
	g_mesh_dry.whole = whole;
	g_mesh_dry.o = *o;
	d3d8_state_save(g_mesh_dry.mesh);
	d3d8_state_load(g_mesh_dry.was);
	d3d8_state_hold(g_mesh_dry.was, 0);
}

static void b_mesh_dry_end(const struct BOut *o)
{
	uint8_t *walk = g_mesh_dry.mesh + d3d8_state_bytes();
	static char what[160];

	what[0] = 0;
	if (g_mesh_dry.whole) {
		d3d8_state_save(walk);
		if (!d3d8_state_diff(g_mesh_dry.mesh, walk, what,
				     sizeof(what)) &&
		    memcmp(&g_mesh_dry.o, o, sizeof(*o)))
			snprintf(what, sizeof(what), "the guest's counts");
	}
	d3d8_chars_mesh_end(what[0] ? what : NULL);
}
