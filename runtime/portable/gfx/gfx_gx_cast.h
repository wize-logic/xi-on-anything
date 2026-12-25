/*
 * The shadow of a character's own shape laid on the ground by GX, as VU1 does
 * it on the PS2. The ground's meshes are kept as display lists of positions
 * alone, already in the world, and one matrix an actor gives each vertex its
 * place in the shadow. A second one gives its height above or below the actor,
 * which a small texture turns into the fade. Included by gfx_gx.c.
 *
 * The game fades a triangle from its corners and here every pixel has its own
 * height, so a shadow on a steep or tall piece is not quite the PC's.
 */
#pragma once
#include "zgx_own.h"

enum {
	CAST_FADE_W = 128,
	CAST_FADE_H = 4,
};
/* the heights the fade's texture covers, up and down: past 2 yalms all 0 */
#define CAST_REACH 2.25f

static struct {
	struct ZgxOwnStore *store;
	GfxTex *fade;
	int asked;
	uint32_t packets, lists, made, sent, refused;
} g_cast;

/* what the game's grey, 0x40 - 32 |y|, twice over, is at each height */
static GfxTex *cast_fade(void)
{
	static uint8_t px[CAST_FADE_H][CAST_FADE_W][4]
		__attribute__((aligned(32)));
	GfxTex *t = gfx_tex_create(GFX_TEX_2D, 21, CAST_FADE_W, CAST_FADE_H, 1,
				   GFX_USE_SAMPLE);

	if (!t)
		return NULL;
	for (int x = 0; x < CAST_FADE_W; ++x) {
		const float y = (((float)x + 0.5f) / CAST_FADE_W - 0.5f) * 2 *
				CAST_REACH;
		const float v = 128.0f - 64.0f * fabsf(y);

		for (int r = 0; r < CAST_FADE_H; ++r) {
			memset(px[r][x], v > 0.0f ? (int)v : 0, 3);
			px[r][x][3] = 255;
		}
	}
	gfx_tex_upload(t, 0, 0, px, sizeof(px[0]));
	return t;
}

static int cast_ready(void)
{
	if (!g_cast.asked) {
		const char *e = getenv("FFXI_GX_SHADOWCAST_KB");
		const uint32_t kb = e && *e ? (uint32_t)atoi(e) : 128u;
		void *mem = kb ? memalign(32, kb << 10) : NULL;

		g_cast.asked = 1;
		g_cast.store = mem ? calloc(1, sizeof(*g_cast.store)) : NULL;
		if (g_cast.store)
			zgx_own_init(g_cast.store, mem, kb << 10);
		else
			free(mem);
		g_cast.fade = cast_fade();
	}
	return g_cast.fade != NULL;
}

/* two columns of the shadow's matrix as a texture transform's u and v */
static void cast_texm(float t[16], const float m[16], int u, int v)
{
	memset(t, 0, 16 * sizeof(t[0]));
	for (int r = 0; r < 4; ++r) {
		t[4 * r] = m[4 * r + u];
		t[4 * r + 1] = m[4 * r + v];
	}
}

/*
 * The game's draw with its corners' grey taken out and the fade in its place:
 * the shadow's texture, times the fade's.
 */
static const GfxDraw *cast_state(const GfxDraw *d, const float m[16])
{
	static GfxDraw c;
	float *h = c.u.texm[1];

	c = *d;
	c.fs.nstages = 2;
	memset(c.fs.st, 0, 2 * sizeof(c.fs.st[0]));
	c.fs.st[0].tex = c.fs.st[1].tex = 1;
	c.fs.st[0].cop = c.fs.st[0].aop = 2; /* SELECTARG1 TEXTURE */
	c.fs.st[0].ca1 = c.fs.st[0].aa1 = 2;
	c.fs.st[1].cop = 4; /* MODULATE TEXTURE CURRENT */
	c.fs.st[1].ca1 = 2;
	c.fs.st[1].ca2 = 1;
	c.fs.st[1].aop = 3; /* SELECTARG2 CURRENT */
	c.fs.st[1].aa2 = 1;
	c.tex[1] = g_cast.fade;
	memset(&c.samp[1], 0, sizeof(c.samp[1]));
	c.samp[1].addr_u = c.samp[1].addr_v = c.samp[1].addr_w = 3;
	c.samp[1].mag = c.samp[1].min = 2;
	/* D3DTSS_TCI_CAMERASPACEPOSITION, of two numbers */
	c.vs.tci[0] = c.vs.tci[1] = 0x20;
	c.vs.ttf[0] = c.vs.ttf[1] = 2;
	cast_texm(c.u.texm[0], m, 0, 2);
	cast_texm(h, m, 1, 1);
	for (int r = 0; r < 4; ++r) {
		h[4 * r] *= 0.5f / CAST_REACH;
		h[4 * r + 1] = 0.0f;
	}
	h[12] += 0.5f;
	h[13] = 0.5f;
	return &c;
}

static void cast_mesh(const struct GfxCast *k, const struct GfxCastMesh *g,
		      const WlD3d8External *e)
{
	const uint32_t now = wl_gx_frame_index();
	const uint32_t n = 3 * g->tris;
	struct ZgxOwn *own = NULL;
	WlD3d8External a = *e;
	uint32_t room;
	int ours;

	if (g_cast.store)
		own = zgx_own_find(g_cast.store, g->key, 0, now, &ours);
	if (own && wl_d3d8_external_call(g_dev, &own->gl)) {
		g_cast.lists++;
		return;
	}
	a.position = k->words(g);
	a.position_stride = 12;
	if (!a.position)
		return;
	room = !own && g_cast.store ?
		       wl_d3d8_external_room_direct(g_dev, 5, n) :
		       0;
	if (room)
		own = zgx_own_make(g_cast.store, g->key, 0, room, n, now, 0);
	if (room && own) {
		g_cast.made++;
		if (wl_d3d8_external_record_direct(
			    g_dev, &a, 5, n, zgx_own_mem(g_cast.store, own),
			    room, &own->gl) &&
		    wl_d3d8_external_call(g_dev, &own->gl))
			return;
		zgx_own_drop(g_cast.store, own);
	}
	g_cast.sent++;
	wl_d3d8_external_send_direct(g_dev, &a, 5, n);
}

/* 0: nothing drawn, the caller has the processor project the triangles */
static int cast_draw(const GfxDraw *d)
{
	const struct GfxNative *x = d->native;
	const GfxDraw *c;
	WlD3d8External e;
	unsigned int why = 0;

	if (!cast_ready())
		return 0;
	c = cast_state(d, x->cast->m);
	shadow_view(c);
	set_stages(c);
	set_raster(c);
	set_lighting(c);
	if (!L.valid || L.fvf != 0x002u || L.decl) {
		wl_d3d8_set_vertex_shader(g_dev, NULL);
		wl_d3d8_set_fvf(g_dev, 0x002u);
		L.fvf = 0x002u;
		L.decl = NULL;
	}
	shadow_transforms(c);
	L.valid = 1;
	memset(&e, 0, sizeof(e));
	e.direct = true;
	e.from_position = true;
	if (!wl_d3d8_external_begin(g_dev, &e, &why)) {
		x->result[1] = why + 1u;
		g_cast.refused += why != WL_D3D8_EXT_NOTHING;
		return x->result[0] = why == WL_D3D8_EXT_NOTHING;
	}
	for (uint32_t i = 0; i < x->cast->n; ++i)
		cast_mesh(x->cast, &x->cast->mesh[i], &e);
	wl_d3d8_external_end(g_dev);
	g_cast.packets++;
	x->result[0] = 1;
	return 1;
}

/* since the last call: shadows, lists called, made, sent unkept, refused */
void gfx_gx_cast_stats(uint32_t out[5])
{
	out[0] = g_cast.packets;
	out[1] = g_cast.lists;
	out[2] = g_cast.made;
	out[3] = g_cast.sent;
	out[4] = g_cast.refused;
	g_cast.packets = g_cast.lists = g_cast.made = 0;
	g_cast.sent = g_cast.refused = 0;
}
