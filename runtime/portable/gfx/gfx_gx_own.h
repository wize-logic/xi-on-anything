/*
 * The town's own light (host/zgx_own.h) for the pieces that come through
 * Direct3D: the lanterns and fittings the game's effects draw from the town's
 * buffers. A piece GX cannot light is lit once by the processor, and its list
 * drawn unlit from then on. Included by gfx_gx.c.
 */
#pragma once
#include "gxzone.h"
#include "zgx_own.h"

static struct ZgxOwnStore *g_own;

/* pieces refused in the last frames: one that moves is not worth a list */
static struct {
	uint64_t place;
	uint32_t frame;
} g_own_seen[128];

static struct {
	uint32_t draws, lit;
} g_own_n;

void gfx_gx_own_set(void *store)
{
	g_own = (struct ZgxOwnStore *)store;
}

void gfx_gx_own_counts(uint32_t *draws, uint32_t *lit)
{
	*draws = g_own_n.draws;
	*lit = g_own_n.lit;
	memset(&g_own_n, 0, sizeof(g_own_n));
}

/* whether the place was refused in the frame before too */
static int own_stays(uint64_t place, uint32_t now)
{
	const uint32_t at =
		(uint32_t)(place ^ place >> 32) % ARRAY_SIZE(g_own_seen);
	const int stays = g_own_seen[at].place == place &&
			  now - g_own_seen[at].frame <= 2;

	g_own_seen[at].place = place;
	g_own_seen[at].frame = now;
	return stays;
}

/* the list of the draw begun, recorded from the lit words */
static struct ZgxOwn *own_record(const WlD3d8External *e, uint32_t prim,
				 uint32_t n, const uint32_t *w, uint64_t place,
				 uint64_t light, uint32_t now)
{
	const uint32_t room = wl_d3d8_external_room_direct(g_dev, prim, n);
	WlD3d8External a = *e;
	struct ZgxOwn *own;

	if (!room)
		return NULL;
	own = zgx_own_make(g_own, place, light, room, n, now, 1);
	if (!own)
		return NULL;
	a.position = w;
	a.normal = w + 3;
	a.color = w + 6;
	a.texcoord = w + 7;
	a.position_stride = a.normal_stride = a.color_stride =
		a.texcoord_stride = 4u * GFX_ZONE_WORDS;
	if (!wl_d3d8_external_record_direct(g_dev, &a, prim, n,
					    zgx_own_mem(g_own, own), room,
					    &own->gl)) {
		zgx_own_drop(g_own, own);
		return NULL;
	}
	g_own_n.lit++;
	return own;
}

/*
 * A zone draw the device has just refused for its lights: 1 drawn, 0 the old
 * path. The state is set but for the lighting, which is off for the draw.
 */
static int own_draw(const GfxDraw *d, uint32_t n, uint32_t prim)
{
	const struct GfxNative *x = d->native;
	const uint32_t now = wl_gx_frame_index();
	struct D3d8OwnLight in;
	struct ZgxOwn *own;
	WlD3d8External e;
	uint32_t *w = NULL, got = 0;
	unsigned int why = 0;
	uint64_t place;
	int ours, done;

	if (!g_own || !d->vs.lighting || d->vs.specular || d->vs.rhw ||
	    !d3d8_own_light(&in, x->box))
		return 0;
	place = zgx_own_mix(in.place, x->vtx_key);
	/* (its layout may be another than the town's own path's) */
	place = zgx_own_mix(place, n << 8 | prim << 3 | 0x40u);
	own = zgx_own_find(g_own, place, in.light, now, &ours);
	if (!own) {
		if (!ours && !own_stays(place, now))
			return 0;
		w = gxzone_words(x->owner, &got);
		if (!w || got != n ||
		    !gfx_gx_zgx_own_light(d, in.lights[0], in.n, in.world, NULL,
					  w, n, NULL))
			return 0;
	}
	rs(WL_D3D8_RS_LIGHTING, 0);
	L.lighting = 0;
	zone_external(x, &e);
	if (!wl_d3d8_external_begin(g_dev, &e, &why))
		return 0;
	if (!own)
		own = own_record(&e, prim, n, w, place, in.light, now);
	done = own && wl_d3d8_external_call(g_dev, &own->gl);
	wl_d3d8_external_end(g_dev);
	if (own && !done)
		zgx_own_drop(g_own, own);
	g_own_n.draws += done;
	return done;
}
