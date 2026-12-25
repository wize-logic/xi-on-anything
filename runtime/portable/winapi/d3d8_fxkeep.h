/*
 * An effect's draw by a name for its state (gfx_kept_draw, gfx_gx_fxkeep.h).
 * The name covers what the draw reads of the device but its world matrix, its
 * texture factor and its vertices. Included by d3d8.c.
 */
#pragma once

#pragma weak gfx_kept_draw

enum { KEPT_STATES = 174, RS_CLIPPING = 136, RS_LIGHTING = 137 };
enum { RS_FACTOR = 60, RS_STENCIL = 52 };

struct KeptHash {
	uint32_t a, b;
};

static inline void kept_mix(struct KeptHash *h, uint32_t v)
{
	h->a = (h->a ^ v) * 0x9e3779b1u;
	h->b = (h->b << 13 | h->b >> 19) ^ h->a ^ v;
}

/* 0: a state no name is given to */
static uint64_t kept_key(const State *s)
{
	struct KeptHash h = { 0x811c9dc5u, 0x2545f491u };
	const Obj *rt = cur_rt(), *of = rt ? rt->container_obj : NULL;

	if (s->rs[RS_LIGHTING] || s->rs[RS_STENCIL] || (s->vs & 1u) ||
	    (s->vs & 0xeu) != 2u || s->ps || (of && of->shrunk))
		return 0;
	for (int i = 7; i < KEPT_STATES; ++i)
		if (i != RS_FACTOR && i != RS_CLIPPING)
			kept_mix(&h, s->rs[i]);
	for (int i = 0; i < 8 && s->tss[i][1] != 1; ++i) {
		Obj *t = obj(s->tex[i]);

		if (t && (t->dirty || t->repl || t->kind != O_TEXTURE ||
			  (t->usage & USAGE_RENDERTARGET)))
			return 0;
		for (int k = 1; k < 28; ++k)
			kept_mix(&h, s->tss[i][k]);
		kept_mix(&h, s->tex[i]);
		kept_mix(&h, t ? t->gen : 0);
		if (s->tss[i][24])
			return 0;
	}
	kept_mix(&h, s->vs);
	kept_mix(&h, s->stride[0]);
	kept_mix(&h, g_dev.rt);
	kept_mix(&h, g_dev.ds);
	h.a ^= h.a >> 15;
	return (uint64_t)h.b << 32 | h.a | 1u;
}

/* 1 drawn; 0: draw it as any other, g_kept_key its state's name */
static int kept_draw(uint32_t prim, uint32_t count, uint32_t start)
{
	static uint32_t gen, stride, rt, ds, frame;
	static uint64_t key, serial;
	const State *s = &g_dev.cur;
	struct GfxKept q;
	float wv[16];
	Obj *vb;

	g_kept_key = 0;
	if (!gfx_kept_draw || g_cap || g_gpu_skip || gpu_sites() || wr_target())
		return 0;
	if (rt != g_dev.rt || ds != g_dev.ds || frame != g_presents) {
		frame = g_presents;
		serial = 0;
	}
	if (gen != g_pb_sgen || stride != s->stride[0] || rt != g_dev.rt ||
	    ds != g_dev.ds) {
		gen = g_pb_sgen;
		stride = s->stride[0];
		rt = g_dev.rt;
		ds = g_dev.ds;
		key = kept_key(s);
	}
	vb = cur_stream(0);
	if (!key || !vb || vb->kind != O_VB || !vb->mem || vb->water)
		return 0;
	g_kept_key = key;
	q.buf = static_buffer(vb);
	if (!q.buf)
		return 0;
	apply_targets();
	mat_mul(wv, s->xf[24], s->xf[2]);
	q.key = key;
	q.wv = wv;
	q.proj = s->xf[3];
	q.vp = s->vp;
	q.at = start * stride;
	q.stride = stride;
	q.prim = prim;
	q.count = count;
	q.factor = s->rs[RS_FACTOR];
	q.fresh = serial != g_z3c_serial;
	if (!gfx_kept_draw(&q))
		return 0;
	vb->drawn = g_ws.frame;
	for (int i = 0; i < 8 && s->tss[i][1] != 1; ++i) {
		Obj *t = obj(s->tex[i]);

		if (t)
			t->drawn = g_ws.frame;
	}
	g_count_draws++;
	g_count_verts += prim_vertices(prim, count);
	serial = ++g_z3c_serial;
	return 1;
}
