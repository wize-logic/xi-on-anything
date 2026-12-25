/*
 * FFXI_GX_CHARS_FAST bit 8 in d3d8.c, included by wii_d3d8ui_test.c: a random
 * crowd of meshes, with what the game and the back end may do between them,
 * drawn group by group and from one check. The back end must be asked for the
 * same draws with the same values.
 */
#pragma once

enum { MESH_ACTORS = 5, MESH_GROUPS = 4 };
struct MeshActor {
	struct GfxNativeOp op;
	uint32_t n;
	int pal, half;
	struct {
		uint32_t tf, tex0;
		int textured, shine;
		void *list, *ways;
	} g[MESH_GROUPS];
};
static struct MeshActor g_ma[MESH_ACTORS];
static uint64_t g_mesh_hash;
static uint64_t g_mesh_sent;
static uint32_t g_mesh_r, g_mesh_more;
static int g_mesh_note;
static uint32_t g_mesh_rt; /* the silhouette's target */

static uint32_t mesh_rand(uint32_t n)
{
	g_mesh_r ^= g_mesh_r << 13;
	g_mesh_r ^= g_mesh_r >> 17;
	g_mesh_r ^= g_mesh_r << 5;
	return (g_mesh_r >> 6) % n;
}

/* a draw the back end is given: its packet, its values and its group */
static void mesh_sent(uint64_t key, const struct GfxNative *g,
		      const uint32_t *vp, const float *wv, const float *tf,
		      const float *fc, const float *fog)
{
	struct Z4Hash h = { 0x1234567u, 0x89ABCDEu };

	z4h_put(&h, &g_mesh_hash, 8);
	z4h_put(&h, &key, 8);
	z4h_u32(&h, g->pal_seg);
	z4h_u32(&h, g->nops);
	z4h_ptr(&h, g->list);
	z4h_ptr(&h, g->pal);
	z4h_ptr(&h, g->half);
	z4h_put(&h, vp, 24);
	z4h_put(&h, wv, 64);
	z4h_put(&h, tf, 16);
	z4h_put(&h, fc, 16);
	z4h_put(&h, fog, 8);
	g_mesh_hash = z4h_done(&h);
	g_mesh_sent++;
}

/* the lights of the set a hit names, as the back end keeps them */
static uint64_t mesh_set(uint64_t lkey)
{
	for (int i = 0; i < g_hc_nsets; ++i)
		if (g_hc_set_key[i] == lkey)
			return g_hc_set_val[i];
	return 0;
}

static int mesh_run(const struct GfxNative *g, void *rec,
		    const struct D3d8CpktIn *in)
{
	const uint64_t set = mesh_set(in->lkey);

	if (!in->dry && !g_hc_refuse)
		mesh_sent(((struct HcRec *)rec)->key ^ set, g, in->vp, in->wv,
			  in->tfactor, in->fogcolor, in->fog);
	return hc_run(g, rec, in);
}

static int mesh_more(const struct GfxNative *g, void *rec,
		     const struct D3d8CpktIn *in)
{
	g_mesh_more++;
	return mesh_run(g, rec, in);
}

/* the whole path's draw, in the same terms */
static void mesh_whole(const struct GfxDraw *d)
{
	hc_scene_draw(d);
	if (!g_mesh_note || !d->native || !d->native->nops)
		return;
	mesh_sent(hc_key_of(d) ^ (d->vs.lighting ? hc_set_val(d) : 0),
		  d->native, d->vp, d->u.wv, d->u.tfactor, d->u.fogcolor,
		  &d->u.params[2]);
}

static void mesh_state(const struct MeshActor *a, int k, uint32_t cube)
{
	static const uint8_t type[] = { 1, 3, 4, 6, 24, 11 };
	const uint32_t arg = a->g[k].textured ? 2 : 0;

	d3d8_host_rs(60, a->g[k].tf);
	d3d8_host_tss(0, 2, arg);
	d3d8_host_tss(0, 5, arg);
	for (int i = 0; i < 6; ++i)
		d3d8_host_tss(1, type[i],
			      d3d8_mesh_stage(a->g[k].shine, type[i]));
	if (a->g[k].shine) {
		uint32_t m[16] = { 0 };

		/* (it follows the camera: another at every mesh) */
		m[0] = m[5] = m[10] = m[15] = fbits(1.0f + (float)g_mesh_sent);
		d3d8_host_transform(0x11, m);
		d3d8_host_texture(1, cube);
	}
	d3d8_host_texture(0, a->g[k].tex0);
}

static struct GfxNative mesh_native(struct MeshActor *a, int k)
{
	static const float box[6] = { -1, -1, -1, 1, 1, 1 };
	static struct GfxPalStats pst;
	static struct GfxPalSkin ps = { .st = &pst };
	static uint32_t arr[64], idx[8];
	static struct GfxNative half;
	struct GfxNative x;

	memset(&x, 0, sizeof(x));
	x.pos = x.nrm = x.tex = arr;
	x.nverts = 8;
	x.box = box;
	half = x;
	x.list = &a->g[k].list;
	x.pal_seg = (uint32_t)k;
	x.nops = 1;
	x.ops = &a->op;
	x.idx = idx;
	x.idx_all = 6;
	x.idx_top = 5;
	x.pal = a->pal ? &ps : NULL;
	x.half = a->half ? &half : NULL;
	return x;
}

/* a mesh as host/gxchars.c gives it */
static void mesh_go(struct MeshActor *a, uint32_t cube)
{
	static uint8_t *was;
	struct D3d8MeshGroup g[MESH_GROUPS];
	const uint32_t halves = a->half ? 2 : 1;
	uint32_t done = 0;
	int seen = 0;
	const int how = d3d8_chars_mesh_begin();

	if (how) {
		const struct GfxNative x = mesh_native(a, 0);

		for (uint32_t k = 0; k < a->n; ++k) {
			memset(&g[k], 0, sizeof(g[k]));
			g[k].list = &a->g[k].list;
			g[k].ways = &a->g[k].ways;
			g[k].seg = k;
			g[k].nops = 1;
			g[k].idx = 6;
			g[k].top = 5;
			g[k].tfactor = a->g[k].tf;
			g[k].tex[0] = a->g[k].tex0;
			seen |= a->g[k].shine;
			g[k].tex[1] = cube;
			g[k].keep = (uint8_t)!seen;
			g[k].textured = (uint8_t)a->g[k].textured;
			g[k].shine = (uint8_t)a->g[k].shine;
		}
		if (how == 2) {
			if (!was)
				was = (uint8_t *)malloc(d3d8_state_bytes());
			d3d8_state_save(was);
			d3d8_state_hold(was, 1);
		}
		done = d3d8_chars_mesh(&x, g, a->n);
		if (how == 2) {
			d3d8_state_load(was);
			d3d8_state_hold(was, 0);
			done = 0;
		}
	}
	for (uint32_t k = 0; k < a->n; ++k) {
		const struct GfxNative x = mesh_native(a, (int)k);

		mesh_state(a, (int)k, cube);
		if (k >= done)
			(void)d3d8_chars_group(&x, halves, 6 * halves,
					       &a->g[k].ways);
	}
	if (how == 2)
		d3d8_chars_mesh_end(NULL);
}

/* something between two meshes */
static void mesh_between(const uint32_t tex[3], uint32_t cube, uint32_t flat,
			 uint32_t view[16])
{
	static const uint8_t depth_rs[] = { 22, 14, 23, 28 };
	const uint32_t v = mesh_rand(1u << 20), on = v & 1;
	uint32_t w[26];

	/* (a full store starts over) */
	if (g_hc_nsets >= HC_ROOM - 8)
		g_hc_nsets = 0;
	if (g_hc_nrec >= HC_ROOM - 8) {
		for (int i = 0; i < g_hc_nrec; ++i) {
			zp_unref(&g_hc_tab, g_hc_rec[i].zslot);
			g_hc_rec[i].zslot = 0;
		}
		g_hc_nrec = 0;
	}
	switch (mesh_rand(80)) {
	case 0: /* another actor's light, or a lamp */
		memset(w, 0, sizeof(w));
		w[0] = v & 30 ? 3 : 1;
		w[1] = w[2] = w[3] = fbits(0.25f * (float)(1 + (v >> 3 & 3)));
		w[17] = fbits(1.0f);
		w[19] = fbits(100.0f);
		w[21] = fbits(1.0f);
		d3d8_host_light(v >> 5 & 1, w);
		break;
	case 1:
		d3d8_host_light_enable(on, (int)(v >> 3 & 1));
		break;
	case 2: /* fog values and colour */
		d3d8_host_rs(on ? 36 : 34, on ? fbits((float)(v >> 4 & 3)) : v);
		break;
	case 3: /* fading: blend, its factors */
		d3d8_host_rs(on ? 27 : 20, on ? v >> 1 & 1 : 5 + (v >> 1 & 1));
		break;
	case 4: /* cull, z writes, z test, fog on */
		d3d8_host_rs(depth_rs[v & 3], 1 + (v >> 2 & 1));
		break;
	case 5: /* a texture's texels written: its copy made again */
		call(tex[v % 3], T_LockRect, 4, 0, galloc(8), 0, 0);
		call(tex[v % 3], T_UnlockRect, 1, 0);
		break;
	case 6: /* the store gave a record back */
		if (g_hc_nrec) {
			struct HcRec *r = &g_hc_rec[v % (uint32_t)g_hc_nrec];

			zp_unref(&g_hc_tab, r->zslot);
			r->zslot = 0;
			r->key = ~(uint64_t)v;
		}
		break;
	case 7: /* the store's light sets forgotten */
		if (!(v & 6))
			g_hc_nsets = 0;
		break;
	case 8: /* the zone, the menus: a call of the game's */
		game_call();
		break;
	case 9: /* the silhouette's target and back */
		call(g_dev, D_SetRenderTarget, 2, g_mesh_rt, 0);
		call(g_dev, D_SetRenderTarget, 2, g_bb, g_bbz);
		viewport(0, 0, 640, 480);
		break;
	case 10:
		viewport(0, 0, on ? 640 : 320, 480);
		break;
	case 11: /* the actor's place */
		view[12] = fbits((float)(v & 3));
		d3d8_host_transform(256, view);
		break;
	case 12:
		d3d8_host_vs(on ? 0x112 : 0x152);
		break;
	case 13: /* stage 1's texture left by another mesh */
		d3d8_host_texture(1, on ? cube : flat);
		break;
	case 14:
		d3d8_host_tss(2, 1, on ? 1 : 4);
		break;
	case 15: /* the back end refuses the next draws */
		g_hc_refuse = 1;
		break;
	case 16:
		present_n(1);
		break;
	default:
		g_hc_refuse = 0;
		break;
	}
}

static void mesh_crowd_run(uint32_t fast, uint32_t dry, uint32_t mut,
			   const uint32_t tex[3], uint32_t cube, uint32_t flat,
			   struct D3d8CpktFront *d, uint64_t *sent)
{
	struct D3d8CpktFns fns = g_hc_fns;
	void *keep = malloc(d3d8_state_bytes());
	struct D3d8CpktFront f0, f1;
	uint32_t world[16], actor = 0;
	uint64_t c0, v0, c1, v1;
	const int nrec = g_nrec;
	const uint32_t vused = g_vused;

	if (!keep)
		return;
	fns.run = mesh_run;
	fns.more = mesh_more;
	d3d8_state_save(keep);
	d3d8_state_hold(keep, 1);
	present_n(1);
	zp_tab_init(&g_hc_tab);
	memset(g_hc_rec, 0, sizeof(g_hc_rec));
	g_hc_nrec = g_hc_nsets = 0;
	g_hc_refuse = 0;
	g_mesh_hash = g_mesh_sent = 0;
	g_mesh_more = 0;
	g_mesh_r = 0x2545F491u;
	g_hook_scene_draw = mesh_whole;
	g_mesh_note = 1;
	d3d8_cpkt_hook(&fns, dry, 0, 0);
	d3d8_chars_fast(fast);
	d3d8_cpkt_test_mutation(mut);
	d3d8_host_get_transform(256, world);
	d3d8_host_texture(1, 0);
	for (int i = 0; i < MESH_ACTORS; ++i) {
		struct MeshActor *a = &g_ma[i];

		memset(a, 0, sizeof(*a));
		a->op.prim = 4;
		a->op.count = 6;
		a->op.hi = 5;
		a->n = 1 + (uint32_t)i % MESH_GROUPS;
		a->pal = i != 1;
		a->half = i != 2;
	}
	d3d8_cpkt_stats(&f0);
	d3d8_draw_counts(&c0, &v0);
	for (int n = 0; n < 12000; ++n) {
		/* (an actor's meshes come together) */
		if (!mesh_rand(3))
			actor = mesh_rand(MESH_ACTORS);
		struct MeshActor *a = &g_ma[actor];

		if (!mesh_rand(40)) {
			const uint32_t k = mesh_rand(a->n);

			a->g[k].tf = 0x80000000u | mesh_rand(4) * 0x303030u;
			a->g[k].textured = mesh_rand(4) != 0;
			a->g[k].tex0 = a->g[k].textured ? tex[mesh_rand(3)] : 0;
			a->g[k].shine = !mesh_rand(4);
		}
		mesh_go(a, cube);
		mesh_between(tex, cube, flat, world);
	}
	d3d8_draw_counts(&c1, &v1);
	d3d8_cpkt_stats(&f1);
	d3d8_cpkt_test_mutation(0);
	d3d8_chars_fast(0);
	d3d8_cpkt_hook(&g_hc_fns, 0, 0, 0);
	g_hook_scene_draw = hc_scene_draw;
	g_mesh_note = 0;
	g_hc_refuse = 0;
	for (int i = 0; i < MESH_ACTORS; ++i)
		for (int k = 0; k < MESH_GROUPS; ++k)
			d3d8_cpkt_ways_free(g_ma[i].g[k].ways);
	game_call();
	d3d8_state_load(keep);
	d3d8_state_hold(keep, 0);
	free(keep);
	g_nrec = nrec;
	g_vused = vused;
	*sent = g_mesh_sent;
	d->hits = f1.hits - f0.hits;
	d->dry = f1.dry - f0.dry;
	d->mesh_groups = f1.mesh_groups - f0.mesh_groups;
	d->mesh_whole = f1.mesh_whole - f0.mesh_whole;
	d->mesh_dry = f1.mesh_dry - f0.mesh_dry;
	d->meshes = f1.meshes - f0.meshes;
	for (int k = 0; k < D3D8_MESH_STOPS; ++k)
		d->mesh_stop[k] = f1.mesh_stop[k] - f0.mesh_stop[k];
	d->dry_compared = f1.dry_compared - f0.dry_compared;
	d->dry_different = f1.dry_different - f0.dry_different;
	memcpy(d->dry_first, f1.dry_first, sizeof(d->dry_first));
	/* (the game's draws and vertices counted) */
	d->groups = c1 - c0;
	d->misses = v1 - v0;
}

/*
 * For third_party/xiwl/tools/qemu_icount.py: CPKT_BENCH_MESH=<n>[m], n meshes
 * of three palette groups that hit, walked under bits 1, 2 and 4, or (m) from
 * one check; then the program ends.
 */
static void cpkt_mesh_bench(const char *arg, const uint32_t tex[3],
			    uint32_t cube)
{
	struct D3d8CpktFns fns = g_hc_fns;
	struct MeshActor *a = &g_ma[0];
	const int n = atoi(arg);

	fns.more = hc_run;
	present_n(1);
	zp_tab_init(&g_hc_tab);
	g_hc_nrec = g_hc_nsets = 0;
	d3d8_cpkt_hook(&fns, 0, 0, 0);
	d3d8_chars_fast(strchr(arg, 'm') ? 15 : 7);
	memset(a, 0, sizeof(*a));
	a->op.prim = 4;
	a->op.count = 6;
	a->op.hi = 5;
	a->n = 3;
	a->pal = a->half = 1;
	for (int k = 0; k < 3; ++k) {
		a->g[k].tf = 0x80606060u + (uint32_t)k;
		a->g[k].textured = 1;
		a->g[k].tex0 = tex[k];
	}
	for (int k = 0; k < n + 8; ++k)
		mesh_go(a, cube);
	_Exit(0);
}

static void cpkt_mesh_checks(void)
{
	static const struct {
		uint32_t bit;
		const char *what;
	} MUT[] = { { 1024, "one texture factor for the mesh" },
		    { 2048, "the textures' generations not compared" },
		    { 4096, "the last mesh's read set kept" },
		    { 8192, "the last mesh's light key kept" } };
	static struct D3d8CpktFront a, b, d;
	const uint32_t tex[3] = { new_texture(16, 16, NULL),
				  new_texture(16, 16, NULL),
				  new_texture(16, 16, NULL) };
	const uint32_t flat = new_texture(16, 16, NULL);
	uint64_t na, nb, nd, ha, hb;

	call(g_dev, D_CreateCubeTexture, 6, 16, 1, 0, 21, 0, g_out);
	const uint32_t cube = rd32(g_out);

	call(g_dev, D_CreateTexture, 7, 64, 64, 1, 1, 21, 0, g_out);
	call(rd32(g_out), T_GetSurfaceLevel, 2, 0, g_out);
	g_mesh_rt = rd32(g_out);
	if (getenv("CPKT_BENCH_MESH"))
		cpkt_mesh_bench(getenv("CPKT_BENCH_MESH"), tex, cube);
	mesh_crowd_run(2, 0, 0, tex, cube, flat, &a, &na);
	ha = g_mesh_hash;
	for (uint32_t fast = 10; fast <= 14; fast += 4) {
		mesh_crowd_run(fast, 0, 0, tex, cube, flat, &b, &nb);
		hb = g_mesh_hash;
		printf("cpkt mesh (%u): %llu sent, %llu; %llu hits, %llu; from one check %llu of %llu meshes whole, %llu groups; stops %llu %llu %llu %llu %llu %llu\n",
		       (unsigned int)fast, (unsigned long long)na,
		       (unsigned long long)nb, (unsigned long long)a.hits,
		       (unsigned long long)b.hits,
		       (unsigned long long)b.mesh_whole,
		       (unsigned long long)b.meshes,
		       (unsigned long long)b.mesh_groups,
		       (unsigned long long)b.mesh_stop[0],
		       (unsigned long long)b.mesh_stop[1],
		       (unsigned long long)b.mesh_stop[2],
		       (unsigned long long)b.mesh_stop[3],
		       (unsigned long long)b.mesh_stop[4],
		       (unsigned long long)b.mesh_stop[5]);
		CHECK(na == nb && ha == hb,
		      "cpkt mesh: the back end asked for the same draws (%d)",
		      ha == hb);
		CHECK(a.hits == b.hits && a.groups == b.groups &&
			      a.misses == b.misses,
		      "cpkt mesh: as many hits, draws and vertices");
		CHECK(b.mesh_groups * 10 > b.hits * 9 && b.mesh_whole > 2000,
		      "cpkt mesh: most hits from one check");
		for (int k = 1; k < D3D8_MESH_STOPS; ++k)
			CHECK(b.mesh_stop[k] || k == D3D8_MESH_SCENE,
			      "cpkt mesh: a stop of kind %d met", k);
	}
	mesh_crowd_run(14, 3, 0, tex, cube, flat, &d, &nd);
	printf("cpkt mesh: dry %llu meshes, %llu compared, %llu different%s%s\n",
	       (unsigned long long)d.mesh_dry,
	       (unsigned long long)d.dry_compared,
	       (unsigned long long)d.dry_different, d.dry_different ? ": " : "",
	       d.dry_different ? d.dry_first : "");
	CHECK(d.mesh_dry > 500 && d.dry_compared > 2000 && !d.dry_different,
	      "cpkt mesh: the dry check finds nothing");
	for (unsigned int k = 0; k < 4; ++k) {
		mesh_crowd_run(14, 0, MUT[k].bit, tex, cube, flat, &b, &nb);
		hb = g_mesh_hash;
		mesh_crowd_run(14, 3, MUT[k].bit, tex, cube, flat, &d, &nd);
		printf("cpkt mesh: %s: %s; dry %llu different\n", MUT[k].what,
		       hb != ha		? "other draws" :
		       b.hits != a.hits ? "other hits" :
					  "NO CHANGE",
		       (unsigned long long)d.dry_different);
		CHECK(hb != ha || b.hits != a.hits,
		      "cpkt mesh: the fault changes the draws (%s)",
		      MUT[k].what);
		CHECK(d.dry_different > 0,
		      "cpkt mesh: the dry check finds the fault (%s)",
		      MUT[k].what);
	}
}
