/*
 * The town's own light (host/zgx_own.h), part of wii_gxzone4_test.c's zgx run:
 * the block's shares, the light against the camera's, and the pictures of a
 * wall whose lamp ends inside it against Direct3D's own lit draw.
 */
#pragma once
#include "d3d8_zgx_light.h"
#include "zgx_own.h"

static uint32_t g_own_rng = 0x2545f491u;

static uint32_t own_rnd(void)
{
	g_own_rng ^= g_own_rng << 13;
	g_own_rng ^= g_own_rng >> 17;
	g_own_rng ^= g_own_rng << 5;
	return g_own_rng;
}

static float own_rf(float lo, float hi)
{
	return lo + (hi - lo) * (float)(own_rnd() & 0xffff) / 65535.0f;
}

/* every list's share is its own and filled with its own words */
static int own_whole(const struct ZgxOwnStore *o)
{
	uint32_t live = 0, units = 0;

	for (uint32_t i = 0; i < ZGX_OWN_LISTS; i++) {
		const struct ZgxOwn *e = &o->list[i];
		const uint32_t *w = zgx_own_mem(o, e);

		if (!e->units)
			continue;
		live++;
		units += e->units;
		for (uint32_t k = 0; k < e->units; k++)
			if (o->owner[e->at + k] != i + 1)
				return 0;
		for (uint32_t k = 0; k < e->units * ZGX_OWN_UNIT / 4; k++)
			if (w[k] != (uint32_t)(e->place ^ e->light))
				return 0;
	}
	for (uint32_t k = 0; k < o->units; k++)
		units -= o->owner[k] != 0;
	return live == o->live && !units;
}

static struct ZgxOwn *own_put(struct ZgxOwnStore *o, uint64_t place,
			      uint64_t light, uint32_t bytes, uint32_t now,
			      int refused)
{
	struct ZgxOwn *e =
		zgx_own_make(o, place, light, bytes, 100, now, refused);
	uint32_t *w = e ? zgx_own_mem(o, e) : NULL;

	for (uint32_t k = 0; e && k < e->units * ZGX_OWN_UNIT / 4; k++)
		w[k] = (uint32_t)(place ^ light);
	return e;
}

static void test_own_store(void)
{
	enum { BYTES = 64 << 10, PLACES = 60 };
	static struct ZgxOwnStore o;
	uint32_t seen[PLACES] = { 0 }, light[PLACES] = { 0 };
	uint32_t made = 0, hits = 0, full = 0, lost = 0;
	void *mem = ZONE_MEMALIGN(BYTES);
	int whole = 1, ours;

	zgx_own_init(&o, mem, BYTES);
	for (uint32_t now = 1000; now < 9000; now++) {
		/* (a street of a few walls, moving along the town) */
		const uint32_t from = now / 40;

		for (uint32_t k = 0; k < 8; k++) {
			const uint32_t p = (from + k) % PLACES;
			struct ZgxOwn *e;

			if (!(own_rnd() % 200))
				light[p]++;
			e = zgx_own_find(&o, p * 7919ull, light[p], now, &ours);
			hits += e != NULL;
			if (!e) {
				e = own_put(&o, p * 7919ull, light[p],
					    1500 + p * 90, now, 1);
				made += e != NULL;
				full += !e;
			}
			if (e)
				seen[p] = now;
		}
		if (!(now % 16))
			whole &= own_whole(&o);
		/* what this frame drew is still there */
		for (uint32_t p = 0; p < PLACES; p++)
			lost += seen[p] == now &&
				!zgx_own_find(&o, p * 7919ull, light[p], now,
					      &ours);
	}
	printf("own light: %u lists made, %u found, %u without room, %u lost\n",
	       made, hits, full, lost);
	check(whole,
	      "own light: every list keeps a share and words of its own");
	/* (a wall without room is the processor's for that frame) */
	check(!lost && full * 100 < hits && made > 60 && hits > made * 20,
	      "own light: what a frame drew is kept, the rest makes room");
	/* a full block of lists still drawn refuses, and gives none up */
	zgx_own_init(&o, mem, BYTES);
	made = 0;
	while (own_put(&o, ++made, 1, 4096, 50, 1))
		;
	check(made == 17 && o.live == 16 && own_whole(&o),
	      "own light: a block drawn whole this frame refuses another list");
	check(own_put(&o, 99, 1, 4096, 50 + ZGX_OWN_BUSY, 1) && o.live == 16 &&
		      own_whole(&o),
	      "own light: three frames later the oldest makes room");
	/* new lights: GX is not asked again for a while, then it is */
	zgx_own_init(&o, mem, BYTES);
	own_put(&o, 5, 1, 4096, 100, 1);
	check(!zgx_own_find(&o, 5, 2, 110, &ours) && ours,
	      "own light: a place refused lately is lit without asking GX");
	own_put(&o, 5, 2, 4096, 110, 0);
	check(!zgx_own_find(&o, 5, 3, 100 + ZGX_OWN_ASK, &ours) && !ours,
	      "own light: GX is asked again though the lights kept changing");
	check(!zgx_own_find(&o, 6, 1, 110, &ours) && !ours,
	      "own light: another place is GX's to refuse");
	free(mem);
}

/*
 * A street whose lights change at every frame, as a spell's do: a bounded
 * share of it lit again a frame, no wall long in old lights, and every wall in
 * the last ones soon after they stay.
 */
static void test_own_turns(void)
{
	enum { BYTES = 768 << 10, WALLS = 40, VERTS = 240, STOP = 300 };
	static struct ZgxOwnStore o;
	uint32_t in[WALLS] = { 0 }, most = 0, oldest = 0, bare = 0, late = 0;
	void *mem = ZONE_MEMALIGN(BYTES);
	int ours;

	zgx_own_init(&o, mem, BYTES);
	for (uint32_t now = 100; now < STOP + 60; now++) {
		const uint32_t light = now < STOP ? now : STOP;
		uint32_t lit = 0;

		for (uint32_t p = 0; p < WALLS; p++) {
			const uint64_t place = (p + 1) * 7919ull;
			struct ZgxOwn *e =
				zgx_own_find(&o, place, light, now, &ours);

			if (!e) {
				e = zgx_own_make(&o, place, light, VERTS * 20,
						 VERTS, now, 1);
				lit += VERTS;
			}
			bare += !e;
			in[p] = e ? (uint32_t)e->light : 0;
			if (now > 110 && light - in[p] > oldest)
				oldest = light - in[p];
			late += now >= STOP + 10 && in[p] != light;
		}
		if (now > 100 && lit > most)
			most = lit;
	}
	printf("own light: %u vertices a frame, %u lit again at most; the oldest lights %u frames\n",
	       WALLS * VERTS, most, oldest);
	check(!bare, "own light: every wall of a flickering street has a list");
	check(most <= ZGX_OWN_LIT + VERTS && most,
	      "own light: a flickering street is lit again a share at a time");
	check(oldest <= 2 + WALLS * VERTS / ZGX_OWN_LIT,
	      "own light: each wall has its turn");
	check(!late, "own light: the lights that stay are soon every wall's");
	free(mem);
}

/*
 * A lamp left out touches no point of the piece: boxes and lamps at random,
 * turned and stretched, against points of the box. And most lamps that touch
 * none are left out.
 */
static void test_own_reach(void)
{
	uint32_t wrong = 0, left = 0, far = 0;

	for (int k = 0; k < 20000; k++) {
		float w[16] = { 0 }, box[6], at[3], range, least = 1e30f;
		const float c = cosf(k * 0.37f), s = sinf(k * 0.37f);
		const float size = 0.5f + (own_rnd() % 20) * 0.1f;

		w[0] = c * size, w[2] = s * size, w[5] = size;
		w[8] = -s * size, w[10] = c * size, w[15] = 1.0f;
		for (int i = 0; i < 3; i++) {
			w[12 + i] = (float)(own_rnd() % 200) - 100.0f;
			box[i] = (float)(own_rnd() % 40) * -0.25f;
			box[3 + i] = (float)(own_rnd() % 40) * 0.25f;
			at[i] = w[12 + i] + (float)(own_rnd() % 300) * 0.1f -
				15.0f;
		}
		range = 1.0f + (own_rnd() % 60) * 0.1f;
		for (int i = 0; i < 343; i++) {
			const float u[3] = { i % 7 / 6.0f, i / 7 % 7 / 6.0f,
					     i / 49 / 6.0f };
			float d2 = 0.0f;

			for (int j = 0; j < 3; j++) {
				float p = w[12 + j];

				for (int r = 0; r < 3; r++)
					p += (box[r] +
					      u[r] * (box[3 + r] - box[r])) *
					     w[4 * r + j];
				d2 += (p - at[j]) * (p - at[j]);
			}
			least = d2 < least ? d2 : least;
		}
		if (zgx_light_reaches(at, range, w, box))
			continue;
		left++;
		wrong += least <= range * range;
		far += least > range * range;
	}
	printf("own light: %u of 20000 lamps left out, %u of them wrongly\n",
	       left, wrong);
	check(!wrong && far > 5000,
	      "own light: a lamp left out touches no point of the piece");
}

/* a camera anywhere, looking anywhere, and world through it */
static void own_view(float v[16], float yaw, float pitch, float x, float y,
		     float z)
{
	const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch),
		    sp = sinf(pitch);
	const float m[16] = { cy,  sy * sp, sy * cp, 0, 0, cp, -sp, 0,
			      -sy, cy * sp, cy * cp, 0, x, y,  z,   1 };

	memcpy(v, m, sizeof(m));
}

static void own_mul(float out[16], const float a[16], const float b[16])
{
	for (int r = 0; r < 4; r++)
		for (int c = 0; c < 4; c++)
			out[4 * r + c] = a[4 * r] * b[c] +
					 a[4 * r + 1] * b[4 + c] +
					 a[4 * r + 2] * b[8 + c] +
					 a[4 * r + 3] * b[12 + c];
}

static void own_lamp(WlD3d8Light *l, float x, float y, float z, float range)
{
	memset(l, 0, sizeof(*l));
	l->type = 1;
	l->diffuse[0] = 0.9f, l->diffuse[1] = 0.6f, l->diffuse[2] = 0.3f;
	l->position[0] = x, l->position[1] = y, l->position[2] = z;
	l->range = range;
	l->attenuation2 = 1.0f / 3.0f;
}

/* a light through a camera, as d3d8.c gives them to the device */
static void own_through(WlD3d8Light *l, const float v[16])
{
	const float *p = l->position, *d = l->direction;
	float q[3], e[3];

	for (int c = 0; c < 3; c++) {
		q[c] = p[0] * v[c] + p[1] * v[4 + c] + p[2] * v[8 + c] +
		       v[12 + c];
		e[c] = d[0] * v[c] + d[1] * v[4 + c] + d[2] * v[8 + c];
	}
	memcpy(l->position, q, sizeof(q));
	memcpy(l->direction, e, sizeof(e));
}

static void test_own_light(void)
{
	enum { N = 512, ROUNDS = 60 };
	static uint32_t a[N * 9], b[N * 9];
	WlD3d8Device *dev = dev_open(0);
	uint32_t off[3] = { 0 }, lit = 0;

	state_of(dev, S_SUN, 0, 0);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_NORMALIZENORMALS, 1);
	for (int r = 0; r < ROUNDS; r++) {
		WlD3d8Light l[4], c[4];
		float world[16], v[16], wv[16];

		own_view(world, own_rf(-3, 3), 0, own_rf(-200, 200),
			 own_rf(-10, 10), own_rf(-200, 200));
		own_view(v, own_rf(-3, 3), own_rf(-1, 1), own_rf(-200, 200),
			 own_rf(-20, 20), own_rf(-200, 200));
		own_mul(wv, world, v);
		memset(l, 0, sizeof(l));
		l[0].type = 3;
		l[0].direction[1] = -0.8f, l[0].direction[2] = 0.6f;
		l[0].diffuse[0] = l[0].diffuse[1] = l[0].diffuse[2] = 0.5f;
		for (int k = 1; k < 4; k++)
			own_lamp(&l[k], world[12] + own_rf(-4, 4),
				 world[13] + own_rf(-4, 4),
				 world[14] + own_rf(-4, 4), own_rf(3, 6));
		memcpy(c, l, sizeof(c));
		for (int k = 0; k < 4; k++)
			own_through(&c[k], v);
		for (int i = 0; i < N * 9; i += 9) {
			for (int k = 0; k < 6; k++)
				a[i + k] = fword(own_rf(-4, 4));
			a[i + 6] = own_rnd();
			a[i + 7] = a[i + 8] = 0;
		}
		memcpy(b, a, sizeof(b));
		check(wl_d3d8_light_words(dev, l, 4, world, a, N) &&
			      wl_d3d8_light_words(dev, c, 4, wv, b, N),
		      "own light: a wall's vertices take their light");
		for (int i = 0; i < N * 9; i += 9) {
			int most = 0;

			for (int k = 0; k < 32; k += 8) {
				const int d = (int)(a[i + 6] >> k & 255) -
					      (int)(b[i + 6] >> k & 255);

				most = abs(d) > most ? abs(d) : most;
			}
			off[most > 1 ? 2 : most]++;
			lit += (a[i + 6] >> 8 & 0xffffff) != 0;
		}
	}
	printf("own light: %u vertices the same from any camera, %u a shade off, %u more\n",
	       off[0], off[1], off[2]);
	/* (more: a vertex on the very edge of a lamp's reach) */
	check(off[2] * 5000 < off[0] && off[1] * 100 < off[0] &&
		      lit > N * ROUNDS / 2,
	      "own light: the colours do not depend on the camera");
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_SPECULARENABLE, 1);
	check(!wl_d3d8_light_words(dev, NULL, 0, g_ident, a, N),
	      "own light: a highlight follows the eye and is refused");
	dev_close(dev, 0);
}

/*
 * The town's own lighting code against the general one: the same bytes for
 * every material source, with normals made unit or not, lamps with an ambient
 * and lamps out of reach. A spot light is left to the general one.
 */
static void test_own_words(void)
{
	enum { N = 1024, ROUNDS = 96 };
	static uint32_t a[N * 9], b[N * 9];
	WlD3d8Device *dev = dev_open(0);
	uint32_t differ = 0;
	uint64_t ns[2] = { 0 };

	state_of(dev, S_SUN, 0, 0);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_AMBIENT, 0xff203040u);
	for (int r = 0; r < ROUNDS; r++) {
		WlD3d8Light l[6];
		float world[16];
		struct timespec t[3];

		own_view(world, own_rf(-3, 3), own_rf(-1, 1), own_rf(-9, 9),
			 own_rf(-9, 9), own_rf(-9, 9));
		wl_d3d8_set_render_state(dev, WL_D3D8_RS_NORMALIZENORMALS,
					 r & 1);
		wl_d3d8_set_render_state(dev, WL_D3D8_RS_COLORVERTEX, r % 5);
		wl_d3d8_set_render_state(dev, WL_D3D8_RS_DIFFUSEMATERIALSOURCE,
					 r % 3);
		wl_d3d8_set_render_state(dev, WL_D3D8_RS_AMBIENTMATERIALSOURCE,
					 r / 3 % 3);
		wl_d3d8_set_render_state(dev, WL_D3D8_RS_EMISSIVEMATERIALSOURCE,
					 r / 9 % 3);
		memset(l, 0, sizeof(l));
		for (int k = 0; k < 6; k++) {
			own_lamp(&l[k], world[12] + own_rf(-9, 9),
				 world[13] + own_rf(-9, 9),
				 world[14] + own_rf(-9, 9), own_rf(3, 9));
			l[k].direction[k % 3] = own_rf(-1, 1);
			l[k].direction[(k + 1) % 3] = 0.4f;
			if (k < 2)
				l[k].type = 3;
			if (k & 1)
				l[k].ambient[k % 3] = own_rf(0, 1);
			if (k == 5 && r % 8 == 7)
				l[k].type = 2, l[k].phi = 2, l[k].theta = 1;
		}
		for (int i = 0; i < N * 9; i += 9) {
			for (int k = 0; k < 6; k++)
				a[i + k] = fword(own_rf(-4, 4));
			a[i + 6] = own_rnd() << 16 ^ own_rnd();
			a[i + 7] = a[i + 8] = 0;
		}
		memcpy(b, a, sizeof(b));
		clock_gettime(CLOCK_MONOTONIC, &t[0]);
		wl_d3d8_light_words(dev, l, 6, world, a, N);
		clock_gettime(CLOCK_MONOTONIC, &t[1]);
		wl_d3d8_set_light_words_old(true);
		wl_d3d8_light_words(dev, l, 6, world, b, N);
		wl_d3d8_set_light_words_old(false);
		clock_gettime(CLOCK_MONOTONIC, &t[2]);
		for (int k = 0; k < 2; k++)
			ns[k] += (uint64_t)(t[k + 1].tv_sec - t[k].tv_sec) *
					 1000000000u +
				 (uint64_t)t[k + 1].tv_nsec -
				 (uint64_t)t[k].tv_nsec;
		for (int i = 6; i < N * 9; i += 9)
			differ += a[i] != b[i];
	}
	printf("own light: %u of %u vertices differ from the general way; %u ns a vertex, not %u\n",
	       differ, N * ROUNDS, (unsigned int)(ns[0] / (N * ROUNDS)),
	       (unsigned int)(ns[1] / (N * ROUNDS)));
	check(!differ, "own light: the town's code gives the same bytes");
	dev_close(dev, 0);
}

/* a wall of short strips or triangles in guest memory, facing the camera */
static uint32_t own_wall(int prim)
{
	uint32_t n = 0;

	if (prim == 5) {
		for (int i = 0; i < 24; i++)
			for (int k = 0; k < 2; k++, n++)
				put_vertex(MEM_B + n * GXZ_STRIDE,
					   (float)(i - 12) * 0.4f,
					   k ? -1.5f : 1.5f, 5.0f, 0, 0, -1,
					   0xff9090a0u + (uint32_t)i * 0x40100u,
					   (float)i * 0.25f, (float)k);
		return n;
	}
	for (int i = 0; i < 16; i++)
		for (int k = 0; k < 6; k++, n++) {
			static const uint8_t cx[6] = { 0, 1, 0, 0, 1, 1 },
					     cy[6] = { 0, 0, 1, 1, 0, 1 };

			put_vertex(MEM_B + n * GXZ_STRIDE,
				   ((float)(i - 8) + cx[k]) * 0.6f,
				   cy[k] ? -1.5f : 1.5f, 5.0f, 0, 0, -1,
				   0xffa08070u, (float)(i + cx[k]) * 0.25f,
				   (float)cy[k]);
		}
	return n;
}

static void own_states(WlD3d8Device *dev, int texture)
{
	wl_d3d8_clear(dev, 0, NULL, 0xf1u, 0xff000000u, 1.0f, 0);
	state_of(dev, S_SUN, 0, 0);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_CULLMODE, 0);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_ALPHATESTENABLE, 0);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_NORMALIZENORMALS, 1);
	wl_d3d8_set_render_state(dev, WL_D3D8_RS_AMBIENT, 0xff202028u);
	if (!texture)
		wl_d3d8_set_texture(dev, 0, NULL);
}

/*
 * One picture of the wall through view: Direct3D's lit draw (kept NULL), or the
 * kept list under the unlit recipe.
 */
static int own_picture(const struct GfxNative *x, int prim, int texture,
		       const float view[16], const WlD3d8Light *l,
		       const WlGxDirectList *kept, uint8_t *frame)
{
	static struct Trace trace;
	WlD3d8Device *dev = dev_open(1);
	int ok = 1;

	own_states(dev, texture);
	g_trace = &trace;
	trace.prims = 0;
	wl_host_gx_direct_hook(prim_hook, NULL);
	wl_d3d8_set_transform(dev, 1, g_proj);
	wl_d3d8_light_enable(dev, 0, 0);
	if (!kept) {
		WlD3d8ZgxMat m;
		WlD3d8External e;

		for (int k = 0; k < 2; k++) {
			WlD3d8Light c = l[k];

			own_through(&c, view);
			wl_d3d8_set_light(dev, (uint32_t)k, &c);
			wl_d3d8_light_enable(dev, (uint32_t)k, 1);
		}
		wl_d3d8_set_transform(dev, 6, view);
		wl_d3d8_set_transform(dev, 0, g_ident);
		zone_external(x, &e);
		ok = wl_d3d8_zgx_make(dev, &e, &m, true) == WL_D3D8_ZGX_CPULIT;
		wl_d3d8_set_stream_source(dev, 0, MEM_B, 36);
		wl_d3d8_draw_vertices(dev, (uint32_t)prim + 1, 0, x->nverts);
	} else {
		WlD3d8ZgxMat m;
		WlD3d8ZgxClass c;
		WlD3d8External e;
		float vp[4];
		uint32_t sc[4];

		wl_d3d8_set_render_state(dev, WL_D3D8_RS_LIGHTING, 0);
		wl_d3d8_set_transform(dev, 6, view);
		wl_d3d8_set_transform(dev, 0, g_ident);
		zone_external(x, &e);
		ok = !wl_d3d8_zgx_make(dev, &e, &m, false) &&
		     m.tag == kept->tag && wl_d3d8_zgx_view(dev, vp, sc) &&
		     wl_d3d8_zgx_class(dev, view, 0, true, &c);
		if (ok) {
			wl_gx_direct_viewport(vp[0], vp[1], vp[2], vp[3]);
			wl_gx_direct_scissor(sc[0], sc[1], sc[2], sc[3]);
			gxn_unknown();
			gxn_apply(zgt_recipe(&m));
			if (m.has_tex)
				wl_d3d8_nui_bind(dev, m.tex0, m.bind,
						 m.bind_alpha);
			wl_gx_direct_position_matrix((const float (*)[4])c.pos);
			wl_gx_direct_projection((const float (*)[4])c.proj,
						c.ortho);
			wl_d3d8_zgx_fog_set(NULL);
			ok = wl_gx_direct_list_call_zgx(kept) &&
			     !wl_host_gx_direct()->wire_mismatches;
			wl_d3d8_zgx_counts(dev, 1, x->nverts);
			wl_d3d8_zgx_leave(dev, false);
		}
	}
	ok &= trace.prims == 1;
	wl_d3d8_present(dev);
	(void)wl_d3d8_read_frame(dev, frame, g_bw, H);
	wl_host_gx_direct_hook(NULL, NULL);
	g_trace = NULL;
	dev_close(dev, 1);
	return ok;
}

/* pixels lit in a, and how far b is from it */
static uint32_t own_far(const uint8_t *a, const uint8_t *b, uint32_t *shown)
{
	uint32_t most = 0;

	*shown = 0;
	for (uint32_t i = 0; i < g_bw * H * 4; i++) {
		const uint32_t d = a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];

		if (i % 4 == 3)
			continue;
		most = d > most ? d : most;
		*shown += a[i] > 8;
	}
	return most;
}

static void own_wall_test(int prim, int texture)
{
	static const float cameras[3][5] = { { 0, 0, 0, 0, 0 },
					     { 0.35f, 0.1f, 1.2f, 0.3f, 1.0f },
					     { -0.3f, -0.15f, -1, -0.4f, 2 } };
	const uint32_t tag = texture ? 0x80000006u | 6u << 12 :
				       0x80000002u | 4u << 12;
	static uint8_t lit[sizeof(g_frame)], kept[sizeof(g_frame)];
	const uint32_t n = own_wall(prim);
	WlD3d8Light l[2];
	WlGxDirectList gl = { 0 };
	const struct GfxNative *x;
	uint32_t *w, room, got = 0, most = 0, shown = 0;
	WlD3d8Device *dev;
	void *mem;
	int ok = 1;

	write_texture(TEX, 0);
	setenv("FFXI_GX_ZONE", "1", 1);
	gxzone_setup();
	gxzone_frame();
	x = g_zone(VB_B, MEM_B, n * GXZ_STRIDE, 0, (uint32_t)prim,
		   prim == 5 ? n - 2 : n / 3);
	/* (the first lamp's reach ends inside the wall, the other's too) */
	own_lamp(&l[0], -1.5f, 0.2f, 4.0f, 3.0f);
	own_lamp(&l[1], 2.0f, 0.5f, 4.4f, 2.5f);
	dev = dev_open(0);
	own_states(dev, texture);
	room = wl_d3d8_zgx_own_room(dev, tag, (uint32_t)prim, n);
	mem = ZONE_MEMALIGN(room);
	w = x ? gxzone_words(x->owner, &got) : NULL;
	check(room && mem && w && got == n &&
		      wl_d3d8_light_words(dev, l, 2, g_ident, w, n) &&
		      !wl_d3d8_zgx_own_record(dev, tag, (uint32_t)prim, w, n,
					      mem, 32, &gl),
	      "own light: a list too long for its room is not made");
	w = x ? gxzone_words(x->owner, &got) : NULL;
	check(w && wl_d3d8_light_words(dev, l, 2, g_ident, w, n) &&
		      wl_d3d8_zgx_own_record(dev, tag, (uint32_t)prim, w, n,
					     mem, room, &gl) &&
		      gl.vertices == n && gl.bytes <= room,
	      "own light: the wall's list is recorded, lit once");
	dev_close(dev, 0);
	for (int i = 0; i < 3 && x; i++) {
		const float *c = cameras[i];
		float v[16];
		uint32_t far, seen;

		own_view(v, c[0], c[1], c[2], c[3], c[4]);
		ok &= own_picture(x, prim, texture, v, l, NULL, lit);
		ok &= own_picture(x, prim, texture, v, l, &gl, kept);
		far = own_far(lit, kept, &seen);
		most = far > most ? far : most;
		shown += seen;
	}
	printf("own light: %s, %s: at most %u of 255 from Direct3D's in 3 views (%u lit bytes)\n",
	       prim == 5 ? "strip" : "list", texture ? "textured" : "plain",
	       most, shown);
	check(ok, "own light: GX refuses the lamps, and each way draws once");
	check(most <= 1 && shown > 10000,
	      "own light: one list, lit once, is Direct3D's picture from every camera");
	/* caught: the wall unlit */
	w = x ? gxzone_words(x->owner, &got) : NULL;
	dev = dev_open(0);
	ok = w && wl_d3d8_zgx_own_record(dev, tag, (uint32_t)prim, w, n, mem,
					 room, &gl);
	dev_close(dev, 0);
	if (ok) {
		float v[16];

		own_view(v, 0, 0, 0, 0, 0);
		own_picture(x, prim, texture, v, l, NULL, lit);
		own_picture(x, prim, texture, v, l, &gl, kept);
	}
	check(ok && own_far(lit, kept, &shown) > 40,
	      "own light mutation caught: the wall's own colours, not its light");
	free(mem);
	gxzone_pause(1);
	native_frame_test(1);
	unsetenv("FFXI_GX_ZONE");
}

static void test_own(void)
{
	test_own_store();
	test_own_turns();
	test_own_reach();
	test_own_light();
	test_own_words();
	for (int k = 0; k < 4; k++)
		own_wall_test(k & 1 ? 4 : 5, k >> 1);
}
