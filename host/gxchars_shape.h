/*
 * A character's shape for its real shadow, drawn once for the whole character.
 * Included by gxchars.c alone.
 *
 * The game draws the shape beside the body: after each mesh it turns to the
 * shadow's target, draws that mesh again in one colour and turns back, some 130
 * times a frame in a crowd. Each turn costs the state both sides had. The PS2
 * makes both pictures in one pass of VU1.
 *
 * Here a mesh the palette skins is only noted (shape_take), its body drawn as
 * with no shadow. Just before the shadow is laid on the ground (gxshadow.inc),
 * gxchars_shapes_draw turns once, draws every mesh noted and puts the device
 * back. A Begin of the game's own, for a mesh left to it, draws them first, so
 * that its clear stays the first thing the target gets.
 *
 * FFXI_GX_SHAPES=0: with each mesh, as the game does. =2: the device's state
 * after each pass is compared with the one before it, and a difference logged.
 */
#pragma once

enum { SHAPES = 40, SHAPE_OPS = 768 };
/* the blending, alpha test and culling the shape inherits from its mesh */
static const uint8_t SHAPE_RS[] = { 27, 19, 20, 15, 24, 25, 22 };

struct Shape {
	struct GxcMesh *m;
	struct PkMesh *pm;
	uint32_t vbuf, pal, nb, mask, ops, nops, idx;
	uint32_t rs[ARRAY_SIZE(SHAPE_RS)];
	uint8_t mirror;
	/* the body's blocks, for the shape's to be made from */
	const float *b[2];
	float P[12];
};
static struct Shape g_shape[SHAPES];
static struct GfxNativeOp g_shape_ops[SHAPE_OPS];
static struct {
	uint32_t n, nops, model, target;
	int armed; /* the ground's side asks for them; 2: checked too */
	int clear; /* the target is still to be cleared */
	int busy;
	uint32_t passes, meshes, dropped;
	uint64_t ns;
} g_shapes;

/* the mesh's visible draws, the segments they are in and their indices */
static uint32_t mesh_ops(const struct GxcMesh *m, uint32_t model, uint32_t vbuf,
			 struct GfxNativeOp *op, uint32_t most, uint32_t *mask,
			 uint32_t *idx)
{
	const struct GxcProg *pr = m->prog;
	uint32_t n = 0;
	int hidden = 0;

	*mask = *idx = 0;
	for (uint32_t i = 0; i < pr->nsteps; ++i) {
		const struct GxcStep *q = &pr->steps[i];

		if (q->kind == GXC_STEP_MAT)
			hidden = b_hidden(model, vbuf, q->at + 2);
		if (q->kind != GXC_STEP_DRAW || hidden || !q->n)
			continue;
		if (q->seg >= 32 || n == most)
			return 0;
		op->prim = q->prim;
		op->first = q->first;
		op->count = q->count;
		op->lo = q->lo;
		op->hi = q->hi;
		*mask |= 1u << q->seg;
		*idx += q->count;
		op++;
		n++;
	}
	return n;
}

/*
 * The mesh pk_walk is about to draw (g_pd) noted for the shape's pass. 0: its
 * shape has to be drawn with it, as the game does.
 */
static int shape_take(uint32_t model, uint32_t vbuf, uint32_t pal)
{
	struct Shape *s = &g_shape[g_shapes.n];
	uint32_t stencil = 0;

	if (g_shapes.armed <= 0 || g_shapes.busy || !g_sil || !g_sil_batch ||
	    g_pd.m->prog->nsegs > 32)
		return 0;
	for (uint32_t i = 0; i < ARRAY_SIZE(SHAPE_RS); ++i)
		d3d8_get_render_state(SHAPE_RS[i], &s->rs[i]);
	d3d8_get_render_state(52, &stencil);
	if (stencil || (g_pd.mirror && s->rs[0]))
		return 0;
	s->ops = g_shapes.nops;
	s->nops = mesh_ops(g_pd.m, model, vbuf, &g_shape_ops[s->ops],
			   SHAPE_OPS - s->ops, &s->mask, &s->idx);
	if (!s->nops || !pk_shadow(s->mask))
		return 0;
	s->m = g_pd.m;
	s->pm = g_pd.pm;
	s->b[0] = s->b[1] = NULL;
	s->nb = g_pd.nb;
	s->mirror = (uint8_t)g_pd.mirror;
	s->vbuf = vbuf;
	s->pal = pal;
	if (!g_shapes.n++) {
		g_shapes.model = model;
		g_shapes.target = rd32(model + 0x50);
		g_shapes.clear = !rd8(model + 0x4c);
		/* the ground's side looks here for a shape to lay */
		wr8(model + 0x4c, 1);
	}
	g_shapes.nops += s->nops;
	return 1;
}

/* the body of the mesh last noted is drawn: its pose, if GX was given one */
static void shape_posed(void)
{
	struct Shape *s = &g_shape[g_shapes.n - 1];

	if (!g_pd.nsets)
		return;
	s->b[0] = g_pd.set[0].b[0];
	s->b[1] = g_pd.set[0].b[1];
	memcpy(s->P, g_pd.set[0].P, sizeof(s->P));
}

static void shape_draw(const struct Shape *s, uint32_t model)
{
	const uint32_t halves = 1u + s->mirror;
	const uint32_t ib = rd32(s->vbuf + 0x40), vsh = rd32(s->vbuf + 0x64);
	const uint32_t vb[3] = { rd32(s->vbuf + 0x44), rd32(s->vbuf + 0x48),
				 rd32(s->vbuf + 0x4c) };
	struct GfxNative *pass = g_pass;

	for (uint32_t i = 0; i < ARRAY_SIZE(SHAPE_RS); ++i)
		d3d8_host_rs(SHAPE_RS[i], s->rs[i]);
	b_sil_streams(vsh, vb, ib);
	memset(&g_pd, 0, sizeof(g_pd));
	g_pd.m = s->m;
	g_pd.pm = s->pm;
	g_pd.bones = palette(s->pal, s->nb, model);
	g_pd.nb = s->nb;
	g_pd.mirror = s->mirror;
	g_pd.gen = g_pal_gen;
	g_pd.from[0] = s->b[0];
	g_pd.from[1] = s->b[1];
	memcpy(g_pd.from_p, s->P, sizeof(g_pd.from_p));
	memset(pass, 0, 2 * sizeof(*pass));
	for (uint32_t h = 0; h < halves; ++h) {
		pass[h].pos = s->pm->gp.pos;
		pass[h].nrm = s->pm->gp.nrm;
		pass[h].tex = s->m->tex;
		pass[h].nverts = s->m->total;
		pass[h].owner = s->m;
	}
	pass[0].pal = pk_shadow(s->mask);
	pass[0].nops = s->nops;
	pass[0].ops = &g_shape_ops[s->ops];
	pass[0].idx = s->m->prog->idx;
	pass[0].half = s->mirror ? &pass[1] : NULL;
	pass[0].resend = 1;
	if (!pass[0].pal ||
	    !d3d8_native_group(&pass[0], s->nops * halves, s->idx * halves))
		++g_b.refused;
	++g_b.sil_groups;
	g_b.sil_ops += s->nops;
	g_shapes.meshes++;
}

#if FFXI_CHARS_B_SIL_BEGIN == 0x10033610u
/*
 * The game's Begin and End with the device set from here: some 55 of its calls
 * a pass, of which the target's three are left. The addresses are the
 * 2025-11-12 image's.
 */
enum {
	SHAPE_TARGET = 0x10009d00, /* (target, depth, 0): the old one kept */
	SHAPE_CLEAR = 0x10009590,
	SHAPE_BACK = 0x1000a0b0, /* (0, 0): the target and viewport kept */
	SHAPE_WORLD = 0x104595d0,
	SHAPE_VIEW = 0x10459610,
};

static int shape_open(uint32_t model)
{
	static const uint8_t rs[][2] = {
		{ 7, 0 }, { 9, 1 }, { 14, 0 }, { 28, 0 }, { 137, 0 }
	};
	/* stage 0 the factor alone, stage 1 off */
	static const uint8_t tss[][3] = {
		{ 0, 1, 3 }, { 0, 3, 3 }, { 0, 4, 3 },
		{ 0, 6, 3 }, { 1, 1, 1 }, { 1, 4, 1 }
	};
	static uint32_t proj[16];
	const uint32_t dev = rd32(FFXI_SCENE_DEV);
	uint32_t m[16];

	if (!proj[15] && !proj[11]) {
		/* the projection never changes: the game's own, once */
		struct BOut none;

		memset(&none, 0, sizeof(none));
		if (!b_sil_begin(model, &none, 0))
			return 0;
		d3d8_host_get_transform(3, proj);
		return 1;
	}
	if (!b_sil_gate(model))
		return 0;
	guest_thiscall(SHAPE_TARGET, dev, 3,
		       (uint32_t[]){ rd32(model + 0x50), rd32(model + 0x54),
				     0 });
	if (!rd8(model + 0x4c)) {
		guest_thiscall(SHAPE_CLEAR, dev, 6,
			       (uint32_t[]){ 0, 0, 1, 0, 0, 0 });
		wr8(model + 0x4c, 1);
	}
	d3d8_host_rs(60, 0x80ffffffu);
	for (uint32_t i = 0; i < ARRAY_SIZE(rs); ++i)
		d3d8_host_rs(rs[i][0], rs[i][1]);
	for (uint32_t i = 0; i < ARRAY_SIZE(tss); ++i)
		d3d8_host_tss(tss[i][0], tss[i][1], tss[i][2]);
	d3d8_host_transform(3, proj);
	for (uint32_t k = 0; k < 16; ++k)
		m[k] = rd32(SHAPE_VIEW + 4 * k);
	d3d8_host_transform(2, m);
	for (uint32_t k = 0; k < 16; ++k)
		m[k] = rd32(SHAPE_WORLD + 4 * k);
	d3d8_host_transform(256, m);
	return 1;
}

/* the rest is put back by d3d8_host_put */
static void shape_close(uint32_t model)
{
	(void)model;
	guest_thiscall(SHAPE_BACK, rd32(FFXI_SCENE_DEV), 2,
		       (uint32_t[]){ 0, 0 });
}
#else
static int shape_open(uint32_t model)
{
	struct BOut none;

	memset(&none, 0, sizeof(none));
	return b_sil_begin(model, &none, 0);
}

static void shape_close(uint32_t model)
{
	b_sil_end(model, 0);
}
#endif

static void shape_check(const uint8_t *was, uint8_t *now)
{
	static uint32_t passes, bad;
	char what[120];

	d3d8_state_save(now);
	if (d3d8_state_diff(was, now, what, sizeof(what)) && !bad++)
		rt_log("[gxchars] a shape's pass left the device changed: %s\n",
		       what);
	if (!(++passes % 2000u))
		rt_log("[gxchars] shape passes checked %u, the device changed by %u\n",
		       passes, bad);
}

void gxchars_shapes_draw(void)
{
	/* (it may come within another mesh's walk: the wrap below) */
	static __typeof__(g_pd) pd;
	static struct GfxNative held[2];
	const uint32_t model = g_shapes.model;
	uint32_t dev, tex[2];
	uint8_t copies[192];
	struct D3d8Kept kept;
	uint8_t *was = NULL;

	if (!g_shapes.n || g_shapes.busy)
		return;
	const uint64_t t0 = rt_monotonic_ns();

	if (g_shapes.armed == 2)
		was = malloc(2 * (size_t)d3d8_state_bytes());
	if (was)
		d3d8_state_save(was);
	g_shapes.busy = 1;
	pd = g_pd;
	memcpy(held, g_pass, sizeof(held));
	d3d8_host_keep(&kept);
	/* the game's own copies of the three matrices, side by side */
	dev = rd32(FFXI_SCENE_DEV);
	memcpy(copies, GUEST_PTR(dev + 0x93c), sizeof(copies));
	tex[0] = rd32(FFXI_CHARS_B_TEX0);
	tex[1] = rd32(FFXI_CHARS_B_TEX1);
	if (g_shapes.clear)
		wr8(model + 0x4c, 0);
	if (shape_open(model)) {
		b_sil_bare();
		for (uint32_t i = 0; i < g_shapes.n; ++i)
			shape_draw(&g_shape[i], model);
		shape_close(model);
		g_shapes.passes++;
	}
	g_pd = pd;
	memcpy(g_pass, held, sizeof(held));
	wr32(FFXI_CHARS_B_TEX0, tex[0]);
	wr32(FFXI_CHARS_B_TEX1, tex[1]);
	memcpy(GUEST_PTR(dev + 0x93c), copies, sizeof(copies));
	d3d8_host_put(&kept);
	if (was)
		shape_check(was, was + d3d8_state_bytes());
	free(was);
	g_shapes.n = g_shapes.nops = 0;
	g_shapes.busy = 0;
	g_shapes.ns += rt_monotonic_ns() - t0;
}

/* room for a mesh of this model's: another's shape never laid is drawn first */
static void shape_room(uint32_t model)
{
	if (g_shapes.n && (g_shapes.model != model || g_shapes.n == SHAPES ||
			   g_shapes.nops > SHAPE_OPS / 2))
		gxchars_shapes_draw();
}

/*
 * The frame's end: a shape no ground was drawn for is given up, and its target
 * cleared again when next drawn into.
 */
static void shape_frame(void)
{
	if (!g_shapes.n)
		return;
	if (g_shapes.clear && rd32(g_shapes.model + 0x50) == g_shapes.target)
		wr8(g_shapes.model + 0x4c, 0);
	g_shapes.dropped += g_shapes.n;
	g_shapes.n = g_shapes.nops = 0;
}

/* since the last call: passes, their meshes, meshes given up, microseconds */
void gxchars_shapes_stats(uint32_t out[4])
{
	out[0] = g_shapes.passes;
	out[1] = g_shapes.meshes;
	out[2] = g_shapes.dropped;
	out[3] = (uint32_t)(g_shapes.ns / 1000u);
	g_shapes.ns = 0;
	g_shapes.passes = g_shapes.meshes = g_shapes.dropped = 0;
}

#if defined(FFXI_WRAP_SIL_BEGIN)
extern GuestFn rt_wrap_sil_begin;
extern const GuestFn rt_orig_sil_begin;

static void shape_begin(Guest *g)
{
	if (!g_shapes.busy)
		gxchars_shapes_draw();
	RT_NEXT(sil_begin, shape_begin, g);
}
#endif

void gxchars_shapes_arm(int on)
{
#if defined(FFXI_WRAP_SIL_BEGIN)
	const char *e = getenv("FFXI_GX_SHAPES");

	g_shapes.armed = !on ? 0 : e && *e ? atoi(e) : 1;
	RT_WRAP_IF(sil_begin, g_shapes.armed > 0, RT_ORDER_NORMAL, shape_begin);
#else
	(void)on;
#endif
}
