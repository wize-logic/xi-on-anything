/*
 * A character mesh's groups drawn from one check (d3d8.h d3d8_chars_mesh).
 * Included by d3d8_wii_host.inc, whose d3d8_chars_group does the same for one
 * group from the state the walk has set.
 *
 * Asked once: the gates, the stage count, the read set, the shader, the lights
 * and their half, the view. Asked of each group: its textures (generation,
 * contents, replacement), the way of its whole name, its record's handle and
 * the scene's step. The first group that is not a plain hit ends the run.
 *
 * The dry check (FFXI_GX_CPKT_DRY) notes what each group would send and draws
 * nothing. The walk then draws the mesh, each group compared with its note and
 * drawn by d3d8_chars_group's own dry check.
 */
enum { CQ_MESH_NOTES = 64 };
struct CqMeshNote {
	void *rec, **list;
	uint32_t nops, idx, top, draws, verts;
	struct D3d8CpktIn in;
	float wv[16];
	uint32_t vp[6];
	GfxTex *tex[2];
};
static struct {
	struct CqMeshNote *note;
	uint32_t n, at, tick;
	int dry;
	/* (tests: the last run's, for the mutations that keep them) */
	uint32_t crset;
	uint64_t lkey;
} g_cm;

static void cq_mesh_wrong(const char *what)
{
	struct D3d8CpktFront *st = &g_cq.st;

	if (!st->dry_different++)
		snprintf(st->dry_first, sizeof(st->dry_first),
			 "a mesh's run: %s", what);
}

int d3d8_chars_mesh_begin(void)
{
	g_cm.n = g_cm.at = 0;
	g_cm.dry = 0;
	if (!(g_cq.fast & D3D8_CHARS_MESH) || !g_cq.on || !g_cq.fn ||
	    !g_native_be)
		return 0;
	if (!g_cq.dry_every || ++g_cm.tick < g_cq.dry_every)
		return 1;
	g_cm.tick = 0;
	if (!g_cm.note)
		g_cm.note = (struct CqMeshNote *)cq_alloc(CQ_MESH_NOTES *
							  sizeof(*g_cm.note));
	for (int k = 0; k < 2; ++k)
		if (!g_cq.snap[k])
			g_cq.snap[k] = cq_alloc(sizeof(struct Z4hSnap));
	g_cm.dry = g_cm.note && g_cq.snap[0] && g_cq.snap[1];
	return 1 + g_cm.dry;
}

void d3d8_chars_mesh_end(const char *what)
{
	if (!g_cm.dry)
		return;
	g_cq.st.mesh_dry++;
	if (what)
		cq_mesh_wrong(what);
	if (g_cm.at != g_cm.n)
		cq_mesh_wrong("a group the walk draws another way");
	g_cm.n = g_cm.at = 0;
	g_cm.dry = 0;
}

/* The walk's hit against its group's note; 1 where there is one. */
static int cq_mesh_same(const struct GfxNative *gr, const void *rec,
			const struct D3d8CpktIn *in, uint32_t draws,
			uint32_t verts)
{
	const struct CqMeshNote *t = &g_cm.note[g_cm.at];

	if (g_cm.at >= g_cm.n || t->list != gr->list)
		return 0;
	g_cm.at++;
	if (t->rec != rec)
		cq_mesh_wrong("another record");
	if (t->in.lkey != in->lkey)
		cq_mesh_wrong("another light set");
	if (memcmp(t->wv, in->wv, 64) || t->in.pass != in->pass ||
	    memcmp(t->vp, in->vp, sizeof(t->vp)) || t->in.zbias != in->zbias)
		cq_mesh_wrong("another view");
	if (memcmp(t->in.fog, in->fog, sizeof(in->fog)) ||
	    memcmp(t->in.fogcolor, in->fogcolor, sizeof(in->fogcolor)) ||
	    memcmp(t->in.tfactor, in->tfactor, sizeof(in->tfactor)))
		cq_mesh_wrong("the fog or the texture factor");
	if (t->tex[0] != in->hd->tex[0] || t->tex[1] != in->hd->tex[1])
		cq_mesh_wrong("a texture");
	if (t->nops != gr->nops || t->draws != draws || t->verts != verts ||
	    (gr->idx_all && (t->idx != gr->idx_all || t->top != gr->idx_top)))
		cq_mesh_wrong("the group's draws");
	return 1;
}

static void cq_mesh_note(const struct GfxNative *gr, void *rec,
			 const struct D3d8CpktIn *in, uint32_t draws,
			 uint32_t verts)
{
	struct CqMeshNote *t = &g_cm.note[g_cm.n++];

	t->rec = rec;
	t->list = gr->list;
	t->nops = gr->nops;
	t->idx = gr->idx_all;
	t->top = gr->idx_top;
	t->draws = draws;
	t->verts = verts;
	t->in = *in;
	memcpy(t->wv, in->wv, sizeof(t->wv));
	memcpy(t->vp, in->vp, sizeof(t->vp));
	t->tex[0] = in->hd->tex[0];
	t->tex[1] = in->hd->tex[1];
}

/*
 * the stage count once the walk has set stage 1 on (every material does), 0 for
 * one the runtime does not take
 */
static uint32_t cq_mesh_stages(const State *s, int held)
{
	uint32_t n = 2;

	if (held && g_ch.cgen == g_cgen && g_ch.op1)
		return g_ch.nst;
	if (s->tss[0][1] == 1)
		return 0;
	while (n < 8 && s->tss[n][1] != 1)
		n++;
	return n > 4 ? 0 : n;
}

/* a stage's texture into the name and the packet; 1 where it is not ready */
static int cq_mesh_texture(const State *s, uint32_t stage,
			   struct D3d8CpktWay *tag, GfxDraw *hd)
{
	const Obj *t = obj(s->tex[stage]);

	hd->tex[stage] = NULL;
	tag->tg[stage] = t ? t->gen : 0;
	if (!t || !t->gpu || (t->kind != O_TEXTURE && t->kind != O_CUBE))
		return 0;
	hd->tex[stage] = t->repl ? t->repl : t->gpu;
	return t->dirty != 0;
}

/*
 * What a mesh's groups share, into the name and the run's values. Returns -1,
 * or the stop (D3D8_MESH_*).
 */
static int cq_mesh_shared(const struct GfxNative *gr, int held,
			  struct D3d8CpktWay *tag, struct D3d8CpktIn *in)
{
	const State *s = &g_dev.cur;
	const uint32_t *rs = s->rs;
	GfxDraw *hd = g_cq.hd;
	const uint32_t nst = cq_mesh_stages(s, held);

	if (cq_gate(gr, held) || (gr->pal && g_cq.pal_off) || !nst ||
	    cq_vs_lights(s, held))
		return D3D8_MESH_GATE;
	tag->v[3] = g_ch.vs_word;
	tag->v[4] = g_ch.lights;
	tag->crset = cq_rset(nst);
	tag->nst = (uint8_t)nst;
	tag->halves = gr->half ? 2 : 1;
	tag->pal = gr->pal != NULL;
	in->pass = zq_pass();
	in->wv = z4h_wv();
	in->lkey = cq_lkey(s, in->pass, in->wv);
	if (g_cq_mut & (CQM_MESH_RSET | CQM_MESH_LKEY)) {
		const uint32_t crset = tag->crset;
		const uint64_t lkey = in->lkey;

		if (g_cq_mut & CQM_MESH_RSET)
			tag->crset = g_cm.crset;
		else
			in->lkey = g_cm.lkey;
		g_cm.crset = crset;
		g_cm.lkey = lkey;
	}
	if (in->lkey) {
		const int h = g_cq.fn->set_half(in->lkey);

		if (h < 0)
			return D3D8_MESH_SET;
		tag->half = (uint8_t)h;
	}
	for (uint32_t i = 2; i < 8; ++i)
		if (i >= nst)
			hd->tex[i] = NULL;
		else if (cq_mesh_texture(s, i, tag, hd))
			return D3D8_MESH_TEXTURE;
	cq_view_values(s, held);
	in->proj = s->xf[3];
	in->vp = g_cq.vp;
	in->inst = g_z4h.wvc.serial | 0x80000000u;
	in->zbias = rs[47];
	in->dry = 0;
	in->hd = hd;
	in->fog[0] = u2f(rs[36]);
	in->fog[1] = u2f(rs[37]);
	in->fog[2] = u2f(rs[38]);
	memcpy(in->fogcolor, g_cq.fc, sizeof(in->fogcolor));
	return -1;
}

/*
 * A group's own part of the name, its textures bound as the walk binds them,
 * and its way: *w, *rec. Returns -1 or the stop.
 */
static int cq_mesh_named(const struct D3d8MeshGroup *m, struct D3d8CpktWay *tag,
			 struct D3d8CpktWay **w, void **rec)
{
	const State *s = &g_dev.cur;
	struct D3d8CpktWays *ws = (struct D3d8CpktWays *)*m->ways;
	const uint32_t arg = m->textured ? 2 : 0;
	const int shine = m->shine;

	if (s->tex[0] != m->tex[0])
		d3d8_host_texture(0, m->tex[0]);
	if (!m->keep && s->tex[1] != m->tex[1])
		d3d8_host_texture(1, m->tex[1]);
	if (cq_mesh_texture(s, 0, tag, g_cq.hd) |
	    cq_mesh_texture(s, 1, tag, g_cq.hd))
		return D3D8_MESH_TEXTURE;
	/* (a reflection GX samples has its matrix in the name: the walk's) */
	if (shine && (!(g_cq.fast & D3D8_CHARS_CUBE) || !tag->pal ||
		      !d3d8_host_plain_cube(s->tex[1])))
		return D3D8_MESH_TEXTURE;
	if (!ws)
		return D3D8_MESH_WAY;
	tag->tex0 = s->tex[0];
	tag->tex1 = s->tex[1];
	tag->v[0] = arg | arg << 8 | d3d8_mesh_stage(shine, 1) << 16 |
		    d3d8_mesh_stage(shine, 3) << 24;
	tag->v[1] = d3d8_mesh_stage(shine, 4) | d3d8_mesh_stage(shine, 6) << 8 |
		    d3d8_mesh_stage(shine, 24) << 16;
	tag->v[2] = d3d8_mesh_stage(shine, 11);
	if (g_cq_mut & CQM_MESH_TG)
		memcpy(tag->tg, ws->w[ws->mru].tg, sizeof(tag->tg));

	int at = ws->mru;

	if (!cq_way_is(&ws->w[at], tag))
		at = cq_find(ws, tag);
	if (at < 0 || !ws->w[at].slot)
		return D3D8_MESH_WAY;
	*w = &ws->w[at];
	*rec = zp_get(g_cq.fn->tab, (*w)->slot, (*w)->rgen);
	ws->mru = (uint8_t)at;
	return *rec ? -1 : D3D8_MESH_WAY;
}

uint32_t d3d8_chars_mesh(const struct GfxNative *x,
			 const struct D3d8MeshGroup *g, uint32_t n)
{
	struct D3d8CpktFront *st = &g_cq.st;
	const uint64_t t0 = g_cq.timed ? gfx_now_ns() : 0;
	const uint32_t halves = x->half ? 2 : 1;
	const State *s = &g_dev.cur;
	const GfxLight *lights = NULL;
	const uint32_t note0 = g_cm.n;
	struct GfxNative gr = *x;
	struct D3d8CpktWay tag;
	struct D3d8CpktIn in;
	GfxDraw *hd = g_cq.hd;
	const void *head = NULL;
	uint32_t k = 0;

	st->meshes++;
	gr.nops = 1;
	gr.ops = NULL;
	gr.idx = NULL;
	gr.interleave = 0;
	gr.resend = 0;
	memset(&tag, 0, sizeof(tag));
	memset(&in, 0, sizeof(in));
	cq_prelude();
	const int held = cq_held();
	int stop = cq_mesh_shared(&gr, held, &tag, &in);

	if (stop < 0) {
		if (in.lkey)
			lights = cq_lights(s);
		if (g_cm.dry) {
			z4h_snap(g_cq.snap[0]);
		} else {
			if (g_zq.open && g_zq.kind != 1)
				zq_exit(1);
			if (!held)
				apply_targets();
			g_merge.on = 0;
			g_merge.stride = 0;
		}
	}
	for (; stop < 0 && k < n; ++k) {
		const struct D3d8MeshGroup *m = &g[k];
		const uint32_t draws = m->nops * halves;
		const uint32_t verts = m->idx * halves;
		struct D3d8CpktWay *w = NULL;
		void *rec = NULL;

		stop = m->nops > 64 ? D3D8_MESH_GATE :
				      cq_mesh_named(m, &tag, &w, &rec);
		if (stop >= 0)
			break;
		if (rec != head && !g_cq.fn->head(rec, hd)) {
			stop = D3D8_MESH_WAY;
			break;
		}
		head = rec;
		if (hd->vs.lighting && !lights)
			lights = cq_lights(s);
		if (game_shadow_hidden(hd) || !z4h_menus_ok() ||
		    !scene_hoist_x(hd, 0, lights, 1, draws, NULL)) {
			stop = D3D8_MESH_SCENE;
			break;
		}
		if (!k || !(g_cq_mut & CQM_MESH_TF))
			color4(in.tfactor, m->tfactor);
		gr.list = m->list;
		gr.pal_seg = m->seg;
		gr.nops = m->nops;
		gr.idx_all = m->idx;
		gr.idx_top = m->top;
		if (g_cm.dry) {
			if (g_cm.n >= CQ_MESH_NOTES)
				break;
			cq_mesh_note(&gr, rec, &in, draws, verts);
			cq_note(hd, lights, draws, verts);
			continue;
		}
		if (!(k && g_cq.fn->more ? g_cq.fn->more :
					   g_cq.fn->run)(&gr, rec, &in)) {
			g_ch.ok = 0;
			g_zq.open = 0;
			st->refused[0]++;
			stop = D3D8_MESH_REFUSED;
			break;
		}
		g_zq.open = 1;
		g_zq.kind = 1;
		cq_note(hd, lights, draws, verts);
		w->frame = g_cq.frame;
	}
	g_draw_zone = 0;
	if (stop >= 0)
		st->mesh_stop[stop]++;
	if (g_cm.dry) {
		if (g_cm.n != note0)
			z4h_unsnap(g_cq.snap[0]);
		return k;
	}
	if (k && stop != D3D8_MESH_REFUSED)
		cq_hold(s, tag.nst, 1, held);
	st->mesh_whole += k == n;
	st->mesh_groups += k;
	st->groups += k;
	st->hits += k;
	if (gr.pal)
		st->pal_groups += k, st->pal_hits += k;
	st->held += held ? k : 0;
	if (t0)
		st->mesh_ns += gfx_now_ns() - t0;
	return k;
}
