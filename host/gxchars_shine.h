/*
 * The glow a character has when a spell hits it, drawn by GX. Included by
 * gxchars.c alone.
 *
 * The game draws each part of the body again over itself, added, with one
 * texture whose place comes from the way each point faces the camera. Our
 * arrays have no such coordinate, so every one of those draws had its vertices
 * copied: in a crowd casting spells over 1000 draws and 250 ms a frame.
 *
 * Here a mesh the palette skins is noted (shine_take). When the actor's object
 * is drawn, the glow of all its meshes follows in one pass: a list a mesh,
 * whose vertices name a texture matrix beside their joint's
 * (GXC_PAL_SHAPE_ENV), so that GX makes the coordinate from the normal.
 *
 * FFXI_GX_SHINE=0: the game's way.
 */
#pragma once

#if defined(HAVE_SIL) && defined(FFXI_CHARS_B_SHINE_BEGIN) && \
	defined(FFXI_CHARS_B_SHINE_XF)
#define HAVE_SHINE 1
/* the states the pass takes from the body's draws */
static const uint8_t SHINE_RS[] = { 7, 15, 22, 23, 24, 28, 29, 47 };

struct Shine {
	struct GxcMesh *m;
	struct PkMesh *pm;
	uint32_t vbuf, pal, nb, mask, ops, nops, idx;
	int mirror;
	/* the body's blocks and the matrices they were made for */
	const float *b[2];
	float P[12], N[9];
};
static struct Shine g_shine[SHAPES];
static struct GfxNativeOp g_shine_ops[SHAPE_OPS];
static struct {
	int on, held, busy;
	uint32_t n, nops, model;
	uint32_t rs[ARRAY_SIZE(SHINE_RS)], world[16], view[16], proj[16];
	/* since the last log line */
	uint32_t passes, meshes, late, refused;
	uint64_t ns;
} g_shines = { .on = -1 };

static int shine_wanted(void)
{
	return rd8(FFXI_SCENE_SHINE) && rd32(FFXI_CHARS_B_SHINE_TEX);
}

/* the glow can be GX's, for a mesh the palette draws */
static int shine_on(void)
{
	if (g_shines.on < 0)
		g_shines.on = env_int("FFXI_GX_SHINE", 1);
	return g_shines.on && g_pk_on && !g_shines.busy;
}

static int shine_env(void *owner, const float *const b[2], const float tg[2][4],
		     const float *out[2])
{
	const uint32_t slots = g_pd.pm->pal->nslots;
	const uint32_t bytes = GXC_PAL_ENV_BYTES * slots;
	float t[2][4];

	(void)owner;
	memcpy(t, tg, sizeof(t));
	t[0][2] *= g_pd.from_z;
	t[1][2] *= g_pd.from_z;
	for (int h = 0; h < 1 + g_pd.mirror; ++h) {
		float *o = ring_take(bytes);

		if (!o)
			return 0;
		gxc_pal_env(o, b[h], slots, t);
		pk_written(o, bytes);
		out[h] = o;
	}
	return 1;
}

/* no copy of the vertices for a glow the palette leaves */
static int shine_skin(void *owner, struct GfxNative *h0, struct GfxNative *h1)
{
	(void)owner;
	(void)h0;
	(void)h1;
	return 0;
}

static void shine_draw(const struct Shine *s)
{
	static struct GfxPalSkin skin;
	const uint32_t halves = s->mirror ? 2 : 1;
	const uint32_t ib = rd32(s->vbuf + 0x40), vsh = rd32(s->vbuf + 0x64);
	const uint32_t vb[3] = { rd32(s->vbuf + 0x44), rd32(s->vbuf + 0x48),
				 rd32(s->vbuf + 0x4c) };
	struct GfxNative *pass = g_pass;

	b_sil_streams(vsh, vb, ib);
	memset(&g_pd, 0, sizeof(g_pd));
	g_pd.m = s->m;
	g_pd.pm = s->pm;
	g_pd.bones = palette(s->pal, s->nb, g_shines.model);
	g_pd.nb = s->nb;
	g_pd.mirror = s->mirror;
	g_pd.gen = g_pal_gen;
	g_pd.from[0] = s->b[0];
	g_pd.from[1] = s->b[1];
	g_pd.from_z = 1.0f;
	memcpy(g_pd.from_p, s->P, sizeof(g_pd.from_p));
	memcpy(g_pd.from_n, s->N, sizeof(g_pd.from_n));
	skin = s->pm->gp;
	skin.list = pk_shine_list;
	skin.skin = shine_skin;
	skin.env = shine_env;
	memset(pass, 0, 2 * sizeof(*pass));
	for (uint32_t h = 0; h < halves; ++h) {
		pass[h].pos = s->pm->gp.pos;
		pass[h].nrm = s->pm->gp.nrm;
		pass[h].tex = s->m->tex;
		pass[h].nverts = s->m->total;
		pass[h].owner = s->m;
	}
	pass[0].pal = &skin;
	pass[0].nops = s->nops;
	pass[0].ops = &g_shine_ops[s->ops];
	pass[0].idx = s->m->prog->idx;
	pass[0].half = s->mirror ? &pass[1] : NULL;
	pass[0].resend = 1;
	if (!d3d8_native_group(&pass[0], s->nops * halves, s->idx * halves))
		g_shines.refused++;
	g_shines.meshes++;
}

/* the glow of the meshes noted, and the device put back */
static void shine_pass(void)
{
	static __typeof__(g_pd) pd;
	static struct GfxNative held[2];
	struct D3d8Kept kept;

	if (!g_shines.n)
		return;
	const uint64_t t0 = rt_monotonic_ns();

	g_shines.busy = 1;
	pd = g_pd;
	memcpy(held, g_pass, sizeof(held));
	d3d8_host_keep(&kept);
	for (uint32_t i = 0; i < ARRAY_SIZE(SHINE_RS); ++i)
		d3d8_host_rs(SHINE_RS[i], g_shines.rs[i]);
	d3d8_host_transform(256, g_shines.world);
	d3d8_host_transform(2, g_shines.view);
	d3d8_host_transform(3, g_shines.proj);
	if (guest_thiscall(FFXI_CHARS_B_SHINE_BEGIN, 0, 3,
			   (uint32_t[]){ FFXI_CHARS_B_TEX0, 0,
					 FFXI_CHARS_B_SHINE_XF }) &
	    0xff)
		for (uint32_t i = 0; i < g_shines.n; ++i)
			shine_draw(&g_shine[i]);
	d3d8_host_put(&kept);
	memcpy(g_pass, held, sizeof(held));
	g_pd = pd;
	g_shines.n = g_shines.nops = 0;
	g_shines.busy = 0;
	g_shines.passes++;
	g_shines.ns += rt_monotonic_ns() - t0;
}

/*
 * The mesh pk_walk has drawn (its sets in g_pd). A mesh whose list cannot be
 * made yet has no glow this frame.
 */
static void shine_take(struct GxcMesh *m, uint32_t model, uint32_t vbuf,
		       uint32_t pal, uint32_t nb, int mirror)
{
	struct PkMesh *pm = (struct PkMesh *)m->palx;
	struct Shine *s;

	if (g_shines.n && (g_shines.model != model || g_shines.n == SHAPES ||
			   g_shines.nops + m->prog->nsteps > SHAPE_OPS))
		shine_pass();
	s = &g_shine[g_shines.n];
	memset(s, 0, sizeof(*s));
	if (!pm || !pm->pal || m->prog->nsegs > 32)
		return;
	s->ops = g_shines.nops;
	s->nops = mesh_ops(m, model, vbuf, &g_shine_ops[s->ops],
			   SHAPE_OPS - s->ops, &s->mask, &s->idx);
	if (!s->nops)
		return;
	if (!pk_make_shine(m, pm, s->mask)) {
		g_shines.late++;
		return;
	}
	s->m = m;
	s->pm = pm;
	s->vbuf = vbuf;
	s->pal = pal;
	s->nb = nb;
	s->mirror = mirror;
	for (uint32_t k = 0; k < g_pd.nsets; ++k)
		if (g_pd.set[k].lit) {
			s->b[0] = g_pd.set[k].b[0];
			s->b[1] = g_pd.set[k].b[1];
			memcpy(s->P, g_pd.set[k].P, sizeof(s->P));
			memcpy(s->N, g_pd.set[k].N, sizeof(s->N));
			break;
		}
	if (!g_shines.n++) {
		g_shines.model = model;
		for (uint32_t i = 0; i < ARRAY_SIZE(SHINE_RS); ++i)
			d3d8_get_render_state(SHINE_RS[i], &g_shines.rs[i]);
		d3d8_host_get_transform(256, g_shines.world);
		d3d8_host_get_transform(2, g_shines.view);
		d3d8_host_get_transform(3, g_shines.proj);
	}
	g_shines.nops += s->nops;
	if (!g_shines.held)
		shine_pass();
}

#if defined(FFXI_WRAP_KZ_DRAW)
extern GuestFn rt_wrap_kz_draw;
extern const GuestFn rt_orig_kz_draw;

/* the actor's object: its meshes, then their glow */
static void shine_object(Guest *g)
{
	const int held = g_shines.held;

	g_shines.held = 1;
	RT_NEXT(kz_draw, shine_object, g);
	g_shines.held = held;
	shine_pass();
}
#endif

static void shine_setup(void)
{
	g_shines.on = -1;
#if defined(FFXI_WRAP_KZ_DRAW)
	RT_WRAP_IF(kz_draw, shine_on(), RT_ORDER_EARLY, shine_object);
#endif
}

static void shine_log(void)
{
	if (g_shines.meshes || g_shines.late)
		rt_log("[gxchars] the glow of spells by GX: %u meshes in %u passes, %.1f ms in all; %u refused, %u without a list yet\n",
		       g_shines.meshes, g_shines.passes, g_shines.ns / 1e6,
		       g_shines.refused, g_shines.late);
	g_shines.passes = g_shines.meshes = g_shines.late = 0;
	g_shines.refused = 0;
	g_shines.ns = 0;
}
#endif
