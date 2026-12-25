/*
 * The meshes of effects, rain and a town's fittings. The general path reads,
 * converts, lights and sends each vertex at every draw, 65 us for a few
 * triangles and 3 us a vertex for a lit one. The PS2 calls the mesh's packet
 * with a new matrix. Here GX keeps a mesh from a buffer the game filled once as
 * a display list, and a draw is its state and a call. One the game writes at
 * every draw, as the animated ones, is sent as it is, GX to place and light it.
 *
 * A mesh near a lamp GX cannot take (its reach ends inside the mesh) gets the
 * lamp as one light from its middle, as an actor does. Only an effect's or a
 * small mesh: on a wall that would show.
 *
 * FFXI_GX_MESH_KB is the lists' memory, 0 off. Included by gfx_gx.c.
 */
#pragma once
#include "zgx_own.h"

enum {
	MESH_VERTS = 1024, /* the most a mesh may have */
	MESH_MAKES = 16, /* lists made in a frame */
	MESH_STILL = 3, /* frames a buffer must stay as it is */
	MESH_WORDS = 9, /* x y z nx ny nz rgba u v */
};
#define MESH_SMALL 8.0f /* yalms across, for a lamp as one light */

/* before each list in its share of the block */
struct MeshHead {
	float box[6], lo[3], hi[3];
	uint32_t pad[4];
};

static struct {
	struct ZgxOwnStore *store;
	int asked;
	uint32_t frame, makes;
	uint32_t draws, made, relit, waits, refused[WL_D3D8_EXT_WHY_COUNT];
	uint32_t sent, sent_verts; /* draws with no list */
} g_mesh;

static int mesh_ready(void)
{
	if (!g_mesh.asked) {
		const char *e = getenv("FFXI_GX_MESH_KB");
		const uint32_t kb = e && *e ? (uint32_t)atoi(e) : 384u;
		void *mem = kb ? memalign(32, kb << 10) : NULL;

		g_mesh.asked = 1;
		g_mesh.store = mem ? calloc(1, sizeof(*g_mesh.store)) : NULL;
		if (g_mesh.store)
			zgx_own_init(g_mesh.store, mem, kb << 10);
		else
			free(mem);
	}
	return g_mesh.store != NULL;
}

static inline uint32_t mesh_word(const uint8_t *p)
{
	uint32_t w;

	memcpy(&w, p, 4);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	w = __builtin_bswap32(w);
#endif
	return w;
}

/* what the lit mesh spans, and its colours: the lights ask for both */
static void mesh_span(const uint32_t *w, uint32_t n, struct MeshHead *h)
{
	uint32_t lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };

	memcpy(h->box, w, 12);
	memcpy(h->box + 3, w, 12);
	for (uint32_t i = 0; i < n; ++i, w += MESH_WORDS) {
		float f[3];

		memcpy(f, w, 12);
		for (int c = 0; c < 3; ++c) {
			const uint32_t k = w[6] >> (24 - 8 * c) & 255;

			if (f[c] < h->box[c])
				h->box[c] = f[c];
			if (f[c] > h->box[3 + c])
				h->box[3 + c] = f[c];
			lo[c] = k < lo[c] ? k : lo[c];
			hi[c] = k > hi[c] ? k : hi[c];
		}
	}
	for (int c = 0; c < 3; ++c) {
		h->lo[c] = (float)lo[c] * (1.0f / 255.0f);
		h->hi[c] = (float)hi[c] * (1.0f / 255.0f);
	}
}

/* the mesh's vertices as host words */
static const uint32_t *mesh_words(const GfxDraw *d, const uint8_t *base,
				  uint32_t stride, uint32_t n,
				  struct MeshHead *h)
{
	static uint32_t words[MESH_VERTS * MESH_WORDS];
	const GfxVsKey *v = &d->vs;
	const int nrm = v->el[GFX_R_NORMAL].used,
		  rgb = v->el[GFX_R_DIFFUSE].used,
		  tex = v->el[GFX_R_TEXCOORD0].used;
	const uint32_t po = (uint32_t)d->u.offset[GFX_R_POSITION],
		       no = (uint32_t)d->u.offset[GFX_R_NORMAL],
		       co = (uint32_t)d->u.offset[GFX_R_DIFFUSE],
		       to = (uint32_t)d->u.offset[GFX_R_TEXCOORD0];
	uint32_t *w = words;

	for (uint32_t i = 0; i < n; ++i, w += MESH_WORDS, base += stride) {
		/* (a D3DCOLOR's word: alpha, red, green, blue) */
		const uint32_t k = rgb ? mesh_word(base + co) : 0xffffffffu;

		for (uint32_t c = 0; c < 3; ++c) {
			w[c] = mesh_word(base + po + 4 * c);
			w[3 + c] = nrm ? mesh_word(base + no + 4 * c) : 0;
		}
		w[6] = k << 8 | k >> 24;
		w[7] = tex ? mesh_word(base + to) : 0;
		w[8] = tex ? mesh_word(base + to + 4) : 0;
	}
	memset(h, 0, sizeof(*h));
	if (v->lighting && n)
		mesh_span(words, n, h);
	return words;
}

static int mesh_small(const struct MeshHead *h, const float wv[16])
{
	float d2 = 0.0f, s2 = 0.0f;

	for (int c = 0; c < 3; ++c) {
		const float s = h->box[3 + c] - h->box[c];

		d2 += s * s;
		s2 += wv[c] * wv[c];
	}
	return d2 * s2 < MESH_SMALL * MESH_SMALL;
}

static int mesh_begin(const GfxDraw *d, const struct MeshHead *h,
		      WlD3d8External *e)
{
	const int small = d->vs.lighting &&
			  (d->effect || mesh_small(h, d->u.wv));
	unsigned int why = 0;

	memset(e, 0, sizeof(*e));
	e->direct = true;
	e->lit_about = small;
	e->has_color = d->vs.el[GFX_R_DIFFUSE].used;
	e->box_known = d->vs.lighting != 0;
	memcpy(e->box_lo, h->box, 12);
	memcpy(e->box_hi, h->box + 3, 12);
	memcpy(e->color_lo, h->lo, 12);
	memcpy(e->color_hi, h->hi, 12);
	if (wl_d3d8_external_begin(g_dev, e, &why))
		return 1;
	if (why == WL_D3D8_EXT_LIGHT && small &&
	    relight((void *)(uintptr_t)d, h->box)) {
		g_mesh.relit++;
		if (wl_d3d8_external_begin(g_dev, e, &why))
			return 1;
	}
	g_mesh.refused[why < WL_D3D8_EXT_WHY_COUNT ? why : 0]++;
	return why == WL_D3D8_EXT_NOTHING ? -1 : 0;
}

static struct ZgxOwn *mesh_make(const WlD3d8External *e, uint64_t key,
				uint32_t prim, uint32_t n,
				const struct MeshHead *h, uint32_t now)
{
	const uint32_t room = wl_d3d8_external_room_direct(g_dev, prim, n);
	struct ZgxOwn *own;
	uint8_t *mem;

	if (!room)
		return NULL;
	own = zgx_own_make(g_mesh.store, key, 0, room + sizeof(*h), n, now, 0);
	if (!own)
		return NULL;
	mem = zgx_own_mem(g_mesh.store, own);
	memcpy(mem, h, sizeof(*h));
	if (!wl_d3d8_external_record_direct(g_dev, e, prim, n, mem + sizeof(*h),
					    room, &own->gl)) {
		zgx_own_drop(g_mesh.store, own);
		return NULL;
	}
	g_mesh.made++;
	return own;
}

static void mesh_log(void)
{
	static uint64_t since;
	static int on = -1;
	const uint64_t now = gfx_now_ns();

	if (on < 0)
		on = env_on("FFXI_GX_SLOWLOG");
	if (!on || now - since < 5000000000ull)
		return;
	if (since)
		rt_log("[mesh] %u draws from kept lists, %u lists made, %u with a lamp as one light; %u waited; refused: light %u, coordinates %u, combine %u, other %u; %u sent with no list, %u vertices; %u lists held\n",
		       g_mesh.draws, g_mesh.made, g_mesh.relit, g_mesh.waits,
		       g_mesh.refused[WL_D3D8_EXT_LIGHT],
		       g_mesh.refused[WL_D3D8_EXT_COORDS],
		       g_mesh.refused[WL_D3D8_EXT_COMBINE],
		       g_mesh.refused[WL_D3D8_EXT_COLORS] +
			       g_mesh.refused[WL_D3D8_EXT_SHAPE],
		       g_mesh.sent, g_mesh.sent_verts, g_mesh.store->live);
	since = now;
	g_mesh.draws = g_mesh.made = g_mesh.relit = g_mesh.waits = 0;
	g_mesh.sent = g_mesh.sent_verts = 0;
	memset(g_mesh.refused, 0, sizeof(g_mesh.refused));
}

static void mesh_arrays(WlD3d8External *a, const uint32_t *w)
{
	a->position = w;
	a->normal = w + 3;
	a->color = w + 6;
	a->texcoord = w + 7;
	a->position_stride = a->normal_stride = a->color_stride =
		a->texcoord_stride = 4u * MESH_WORDS;
}

/* the list kept of the mesh at base in the buffer b, NULL none */
static struct ZgxOwn *mesh_find(const uint8_t *base, const struct GfxBuf *b,
				uint32_t shape, uint32_t stride, uint32_t now,
				uint64_t *key)
{
	int ours;

	if (!g_mesh.store || !b->va || g_frames_total - b->frame < MESH_STILL)
		return NULL;
	*key = zgx_own_mix(0, va_of(base));
	*key = zgx_own_mix(*key, b->written_at);
	*key = zgx_own_mix(*key, shape);
	*key = zgx_own_mix(*key, stride);
	return zgx_own_find(g_mesh.store, *key, 0, now, &ours);
}

/* the draw's vertices sent now: 1 drawn, 0 the general path */
static int mesh_send(const GfxDraw *d, const uint8_t *base, uint32_t stride,
		     uint32_t prim, uint32_t n)
{
	struct MeshHead h;
	const uint32_t *w = mesh_words(d, base, stride, n, &h);
	WlD3d8External e;
	const int r = mesh_begin(d, &h, &e);

	if (r <= 0)
		return -r;
	mesh_arrays(&e, w);
	wl_d3d8_external_send_direct(g_dev, &e, prim, n);
	wl_d3d8_external_end(g_dev);
	g_mesh.sent++;
	g_mesh.sent_verts += n;
	return 1;
}

/*
 * A draw of n vertices, its state on the device: 1 drawn, 0 the general path.
 * b: the buffer they are in, NULL when the game writes it as it draws.
 */
static int mesh_draw(const GfxDraw *d, const struct GfxBuf *b,
		     const uint8_t *base, uint32_t size, uint32_t stride,
		     uint32_t prim, uint32_t n)
{
	const uint32_t now = wl_gx_frame_index();
	const uint32_t shape = (uint32_t)(d->vs.lighting != 0) |
			       (uint32_t)(d->vs.el[GFX_R_NORMAL].used != 0)
				       << 1 |
			       prim << 2 | n << 8;
	struct ZgxOwn *own;
	struct MeshHead h;
	WlD3d8External e;
	uint64_t key;
	int r;

	if (n > MESH_VERTS || (uint64_t)n * stride > size || d->vs.specular ||
	    !mesh_ready())
		return 0;
	mesh_log();
	if (!b || !b->va || g_frames_total - b->frame < MESH_STILL)
		return mesh_send(d, base, stride, prim, n);
	own = mesh_find(base, b, shape, stride, now, &key);
	if (own) {
		memcpy(&h, zgx_own_mem(g_mesh.store, own), sizeof(h));
		r = mesh_begin(d, &h, &e);
		if (r <= 0)
			return -r;
		fxk_check(d);
		r = wl_d3d8_external_call(g_dev, &own->gl);
		wl_d3d8_external_end(g_dev);
		g_mesh.draws += (uint32_t)r;
		if (r) {
			fxk_make(d, own->gl.tag, &e);
			return 1;
		}
		/* another layout than it was made for */
		zgx_own_drop(g_mesh.store, own);
	}
	if (g_mesh.frame != now)
		g_mesh.makes = 0;
	g_mesh.frame = now;
	if (g_mesh.makes >= MESH_MAKES) {
		g_mesh.waits++;
		return mesh_send(d, base, stride, prim, n);
	}
	g_mesh.makes++;

	const uint32_t *w = mesh_words(d, base, stride, n, &h);

	r = mesh_begin(d, &h, &e);
	if (r <= 0)
		return -r;
	mesh_arrays(&e, w);
	own = mesh_make(&e, key, prim, n, &h, now);
	if (!own || !wl_d3d8_external_call(g_dev, &own->gl))
		wl_d3d8_external_send_direct(g_dev, &e, prim, n);
	wl_d3d8_external_end(g_dev);
	return 1;
}
