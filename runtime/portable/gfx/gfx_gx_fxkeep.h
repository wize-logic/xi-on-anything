/*
 * The state of an effect's draw, kept. A crowd's spells are up to a thousand
 * small draws a frame. Their meshes are GX's own lists (gfx_gx_mesh.h), but
 * each draw had its whole Direct3D state worked out again, 45 us. Four in five
 * have the state of one of the last hundred. The PS2 calls such a mesh with a
 * matrix and a colour. So here: a state seen once is sent as it was made, with
 * the draw's own place, texture factor and list.
 *
 * d3d8.c names a state by a key. Unlit draws alone, with no texture transform
 * (wl_d3d8_zgx_make refuses the rest, and the refusal is kept too).
 *
 * FFXI_GX_FXKEEP=0 off, 2 the check: the kept state is sent, then the draw is
 * made the general way, which must find nothing left to send. Included by
 * gfx_gx.c.
 */
#pragma once
#include "gx_native.h"
#include "zgx_own.h"

/* gfx_gx_mesh.h's */
static struct ZgxOwn *mesh_find(const uint8_t *base, const struct GfxBuf *b,
				uint32_t shape, uint32_t stride, uint32_t now,
				uint64_t *key);

enum { FXK_SETS = 64, FXK_WAYS = 2, FXK_WHY = 12 };

struct FxKept {
	uint64_t key; /* 0: none */
	uint32_t used;
	uint8_t ok, fog_type, normals;
	uint32_t tag, zbias, fog_color;
	float fog[3];
	struct GxnRecipe gxn;
	WlD3d8FxBinds binds;
};

static struct {
	struct FxKept *k;
	int mode, asked, checking;
	uint32_t epoch, clock;
	uint64_t sent[WL_GX_FIFO_KINDS];
	uint32_t draws, made, refused, unseen, unlisted, lost;
	uint32_t checked, wrong;
	uint32_t why[FXK_WHY];
} g_fxk;

static int fxk_ready(void)
{
	if (!g_fxk.asked) {
		const char *e = getenv("FFXI_GX_FXKEEP");

		g_fxk.asked = 1;
		g_fxk.mode = e && *e ? atoi(e) : 1;
		if (g_fxk.mode > 0)
			g_fxk.k = calloc(FXK_SETS * FXK_WAYS, sizeof(*g_fxk.k));
	}
	return g_fxk.k != NULL;
}

/* the key's place, or the one to use for it */
static struct FxKept *fxk_at(uint64_t key)
{
	struct FxKept *set =
		&g_fxk.k[(uint32_t)(key >> 40) % FXK_SETS * FXK_WAYS];
	struct FxKept *old = set;

	for (int i = 0; i < FXK_WAYS; ++i) {
		if (set[i].key == key)
			return &set[i];
		if (set[i].used < old->used)
			old = &set[i];
	}
	return old;
}

/* the state of the draw just made from the list tag, on the device still */
static void fxk_make(const GfxDraw *d, uint32_t tag, WlD3d8External *e)
{
	struct FxKept *k;
	WlD3d8External x;
	WlD3d8ZgxMat m;
	unsigned int why;

	if (!d->kept || !fxk_ready())
		return;
	k = fxk_at(d->kept);
	if (k->key == d->kept && !k->ok)
		return;
	memset(k, 0, sizeof(*k));
	k->key = d->kept;
	k->used = ++g_fxk.clock;
	g_fxk.made++;
	x = *e;
	x.kept = true;
	why = wl_d3d8_zgx_make(g_dev, &x, &m, false);
	if (why != WL_D3D8_ZGX_OK || m.lit || m.ortho || m.tag != tag ||
	    !wl_d3d8_fxkeep_binds(g_dev, &m, &k->binds)) {
		g_fxk.refused++;
		g_fxk.why[why && why < FXK_WHY ? why : 0]++;
		return;
	}
	k->gxn.tev = m.tev;
	k->gxn.px = (struct GxnPixel){
		.ztest = m.r.ztest,
		.zfunc = m.r.zfunc,
		.zwrite = m.r.zwrite,
		.zearly = m.r.zearly,
		.acomp = m.r.acomp,
		.aref = m.r.aref,
		.bmode = m.r.bmode,
		.bsrc = m.r.bsrc,
		.bdst = m.r.bdst,
		.blogic = m.r.blogic,
		.cupd = m.r.cupd,
		.aupd = m.r.aupd,
		.cull = m.r.cull,
		.dither = m.r.dither,
	};
	k->gxn.layout = m.layout;
	k->tag = m.tag;
	k->fog_type = m.fog_type;
	k->normals = d->vs.el[GFX_R_NORMAL].used != 0;
	wl_d3d8_fxkeep_state(g_dev, k->fog, &k->fog_color, &k->zbias);
	k->ok = 1;
}

/* GX as another left it: the target taken, the view sent */
static int fxk_enter(int fresh)
{
	float vp[4];
	uint32_t sc[4];

	if (!fresh && g_fxk.epoch == wl_gx_shadow_epoch())
		return 1;
	if (!wl_d3d8_zgx_view(g_dev, vp, sc))
		return 0;
	gxn_unknown();
	wl_gx_direct_viewport(vp[0], vp[1], vp[2], vp[3]);
	wl_gx_direct_scissor(sc[0], sc[1], sc[2], sc[3]);
	return 1;
}

static void fxk_factor(struct FxKept *k, uint32_t argb)
{
	const uint32_t f = argb << 8 | argb >> 24;
	WlTevProgram *t = &k->gxn.tev;

	if (!(t->preload_mask & 1u << WL_TEV_REG2) ||
	    t->preload[WL_TEV_REG2] == f)
		return;
	t->preload[WL_TEV_REG2] = f;
	if (g_gxn.recipe == &k->gxn)
		g_gxn.recipe = NULL;
}

static void fxk_log(void)
{
	static uint64_t since;
	static int on = -1;
	const uint64_t now = rt_monotonic_ns();

	if (on < 0)
		on = env_on("FFXI_GX_SLOWLOG");
	if ((!on && g_fxk.mode < 2) || now - since < 5000000000ull)
		return;
	if (since)
		rt_log("[fxkeep] %u draws with a kept state; not: %u state not seen, %u no list, %u lost; %u states made, %u of them refused (state %u, colours %u, coordinates %u, texture %u, other %u); checked %u, %u wrong\n",
		       g_fxk.draws, g_fxk.unseen, g_fxk.unlisted, g_fxk.lost,
		       g_fxk.made, g_fxk.refused, g_fxk.why[WL_D3D8_ZGX_STATE],
		       g_fxk.why[WL_D3D8_ZGX_COLORS],
		       g_fxk.why[WL_D3D8_ZGX_COORDS],
		       g_fxk.why[WL_D3D8_ZGX_TEXTURE], g_fxk.why[0],
		       g_fxk.checked, g_fxk.wrong);
	since = now;
	g_fxk.draws = g_fxk.unseen = g_fxk.unlisted = g_fxk.lost = 0;
	g_fxk.made = g_fxk.refused = 0;
	memset(g_fxk.why, 0, sizeof(g_fxk.why));
}

/* the check: what the general way sent after the kept state */
static void fxk_check(const GfxDraw *d)
{
	uint64_t now[WL_GX_FIFO_KINDS];
	int bad = 0;

	if (!g_fxk.checking)
		return;
	g_fxk.checking = 0;
	g_fxk.checked++;
	wl_gx_shadow_fifo_counts(now);
	for (int i = 0; i < WL_GX_FIFO_KINDS; ++i)
		bad |= i != WL_GX_FIFO_VERTEX && now[i] != g_fxk.sent[i];
	if (!bad || g_fxk.wrong++ >= 8)
		return;
	rt_log("[fxkeep] wrong: the general way still sent state %u, TEV %u, texture %u, matrix %u, layout %u bytes (fog %u, blend %u, stages %u)\n",
	       (uint32_t)(now[WL_GX_FIFO_STATE] - g_fxk.sent[WL_GX_FIFO_STATE]),
	       (uint32_t)(now[WL_GX_FIFO_TEV] - g_fxk.sent[WL_GX_FIFO_TEV]),
	       (uint32_t)(now[WL_GX_FIFO_TEXTURE] -
			  g_fxk.sent[WL_GX_FIFO_TEXTURE]),
	       (uint32_t)(now[WL_GX_FIFO_MATRIX] -
			  g_fxk.sent[WL_GX_FIFO_MATRIX]),
	       (uint32_t)(now[WL_GX_FIFO_LAYOUT] -
			  g_fxk.sent[WL_GX_FIFO_LAYOUT]),
	       d->fs.fog, d->pipe.blend, d->fs.nstages);
}

int gfx_kept_draw(const struct GfxKept *q)
{
	const struct GfxBuf *b = q->buf;
	const uint32_t n = vertex_count(q->prim, q->count),
		       prim = xb_prim(q->prim), now = wl_gx_frame_index();
	struct FxKept *k;
	struct ZgxOwn *own;
	WlD3d8ZgxClass c;
	WlD3d8ZgxMat fm;
	WlGxDirectFog f;
	uint64_t list;

	if (!g_up || !L.valid || g_view_stale || !fxk_ready() ||
	    memcmp(L.vp, q->vp, sizeof(L.vp)))
		return 0;
	fxk_log();
	k = fxk_at(q->key);
	if (k->key != q->key || !k->ok) {
		g_fxk.unseen++;
		return 0;
	}
	k->used = ++g_fxk.clock;
	if (!b || !b->data || !n || q->at >= b->size ||
	    (uint64_t)n * q->stride > b->size - q->at)
		return g_fxk.unlisted++, 0;
	own = mesh_find(b->data + q->at, b,
			(uint32_t)k->normals << 1 | prim << 2 | n << 8,
			q->stride, now, &list);
	if (!own || own->gl.tag != k->tag)
		return g_fxk.unlisted++, 0;
	if (!use_target() || !fxk_enter(q->fresh))
		return g_fxk.lost++, 0;
	if (memcmp(L.proj, q->proj, sizeof(L.proj))) {
		wl_d3d8_set_transform(g_dev, 1, q->proj);
		memcpy(L.proj, q->proj, sizeof(L.proj));
	}
	if (!wl_d3d8_fxkeep_place(g_dev, q->wv, k->zbias, &c))
		goto lost;
	memcpy(L.wv, q->wv, sizeof(L.wv));
	if (!wl_d3d8_fxkeep_bind(g_dev, &k->binds)) {
		/* (its texture was made again, or given back) */
		k->key = 0;
		goto lost;
	}
	fxk_factor(k, q->factor);
	gxn_apply(&k->gxn);
	wl_gx_direct_position_matrix((const float (*)[4])c.pos);
	wl_gx_direct_projection((const float (*)[4])c.proj, false);
	if (k->fog_type) {
		fm.fog_type = k->fog_type;
		wl_d3d8_zgx_fog(&fm, &c, k->fog[0], k->fog[1], k->fog[2],
				k->fog_color, &f);
	}
	wl_d3d8_zgx_fog_set(k->fog_type ? &f : NULL);
	if (g_fxk.mode > 1) {
		wl_gx_shadow_fifo_counts(g_fxk.sent);
		g_fxk.checking = 1;
		goto left;
	}
	if (!wl_gx_direct_list_call(&own->gl))
		goto lost;
	wl_d3d8_zgx_counts(g_dev, 1, own->gl.vertices);
	wl_d3d8_zgx_leave(g_dev, false);
	g_fxk.epoch = wl_gx_shadow_epoch();
	g_fxk.draws++;
	g_st.draws++;
	g_st.verts += n;
	return 1;
lost:
	g_fxk.lost++;
left:
	wl_d3d8_zgx_leave(g_dev, false);
	return 0;
}
