/*
 * The palette skin's group draw, the device's half. A stage B group whose mesh
 * the palette takes (struct GfxNative.pal) is drawn as a palette draw: the
 * bind columns read by index, each half's matrix arrays pointed at its palette
 * block, then the segment's list called; its indexed loads fill GX's ten
 * matrices. Groups it cannot draw fall back to CPU-skinned arrays. Included by
 * gfx_gx.c and by its host test.
 */
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>

#include "gfx.h"
#include "wl/platform/gx_direct.h"
#include "xbox/d3d8/device/device.h"

/*
 * tests: 0 none; else a bit each: 0 the second half drawn with the first half's
 * block (its arrays not re-pointed); 1 the normal matrix array pointed at the
 * block's position matrices (+0, not +48); 2 the blocks composed for the
 * identity normal matrix, not the draw's; 3 the matrix arrays not set again for
 * the second half's call at all (its block pointer kept, the vertex cache not
 * emptied)
 */
static uint32_t palskin_mutation;

enum {
	/*
	 * a block's entry: the position matrix (12 floats) at +0, the normal
	 * matrix (9) at +48
	 */
	PALSKIN_ENTRY_BYTES = 96,
	PALSKIN_ENV = 3, /* the shape whose lists load texture matrices */
	PALSKIN_ENV_BYTES = 32,
	PALSKIN_NRM_AT = 12 /* (floats) */
};

/*
 * the caller's steps around each half's list call: call(ctx, h, halves, 0)
 * before it (its matrix arrays pointed), call(ctx, h, halves, 1) after it (the
 * packet runtime's capture taken after the first half's, the dry check's
 * register files read); NULL none
 */
struct PalskinHook {
	void (*call)(void *ctx, unsigned int h, unsigned int halves, int after);
	void *ctx;
};

/*
 * A point light made one light for the whole model: from the lamp's side, at
 * its strength at the model's middle. The game does the same for an actor, from
 * the actor's place (CalcLightMatrix), so this is for the lamps it leaves as
 * they are. GX cannot take a lamp that is inside a model's box, and the
 * Christmas trees are large enough to hold one. l is in camera space, wv the
 * model's world-view, box the posed model's. The lamp is held off the middle
 * by a quarter of the box's diagonal, so one inside does not burn it white.
 */
static void palskin_lamp(WlD3d8Light *l, const float wv[16], const float *box)
{
	float to[3], size = 0.0f, d2 = 0.0f;

	for (int c = 0; c < 3; ++c) {
		const float side = box[3 + c] - box[c];
		float mid = wv[12 + c];

		for (int k = 0; k < 3; ++k)
			mid += (box[k] + box[3 + k]) * 0.5f * wv[4 * k + c];
		to[c] = l->position[c] - mid;
		d2 += to[c] * to[c];
		size += side * side;
	}
	const float d = sqrtf(d2), at = fmaxf(d, sqrtf(size) * 0.25f);
	const float den = l->attenuation0 + l->attenuation1 * at +
			  l->attenuation2 * at * at;
	/* past its range Direct3D gives nothing */
	const float k = d > l->range ? 0.0f : den > 1.0f ? 1.0f / den : 1.0f;

	for (int c = 0; c < 3; ++c) {
		l->diffuse[c] *= k;
		l->ambient[c] *= k;
		l->specular[c] *= k;
		/* the way the light goes, down for a lamp at the middle */
		l->direction[c] = d > 1e-3f ? -to[c] / d : c == 1 ? -1.0f : 0;
	}
	l->type = 3u;
}

/* The draw's point lights given to the device by palskin_lamp. */
struct PalskinRelight {
	int (*call)(void *ctx, const float box[6]); /* 0: there are none */
	void *ctx;
};

/*
 * Each half's list called with its palette block's matrix arrays. Clears
 * the halves drawn in *left; returns GFX_PAL_FELL_CALL on a refusal, else why.
 */
static unsigned int palskin_calls(WlD3d8Device *dev, const void *data,
				  uint32_t bytes, uint32_t prims, uint32_t refs,
				  const float *b[2], const float *t[2],
				  unsigned int halves,
				  const struct PalskinHook *hk,
				  struct GfxPalStats *st, unsigned int *left,
				  unsigned int why)
{
	WlGxDirectList l;

	memset(&l, 0, sizeof(l));
	l.data = data;
	l.bytes = bytes;
	l.primitives = prims;
	l.vertices = refs;
	l.shape = wl_gx_direct_list_shape();
	for (unsigned int h = 0; h < halves; ++h) {
		const float *bh = (palskin_mutation & 1u) ? b[0] : b[h];
		const float *bn = (palskin_mutation & 2u) ? bh :
							    bh + PALSKIN_NRM_AT;

		if (!(h && (palskin_mutation & 8u)))
			wl_gx_direct_matrix_arrays(bh, PALSKIN_ENTRY_BYTES, bn,
						   PALSKIN_ENTRY_BYTES);
		if (t[0])
			wl_gx_direct_texture_matrix_array(t[h],
							  PALSKIN_ENV_BYTES);
		if (hk)
			hk->call(hk->ctx, h, halves, 0);
		if (!wl_d3d8_external_call(dev, &l))
			return GFX_PAL_FELL_CALL;
		if (hk)
			hk->call(hk->ctx, h, halves, 1);
		*left &= ~(1u << h);
		st->calls++;
		st->refs += refs;
	}
	return why;
}

/*
 * Draw group x (x->pal set) by the palette. Returns the halves (bit h) left to
 * the old way: 0 when every half was drawn by the palette or there was nothing
 * to draw. When a bit is set, *skinned 1: sk[0] (x's) and sk[1] (x->half's) are
 * x's group with today's arrays made by the mesh draw's skin (sk[0].half &sk[1]
 * when mirrored, pal NULL); 0: no arrays (not drawn, counted). point: a point
 * light among the draw's lights, which needs x's box; have_decl: the device has
 * a declaration for the group; hk the caller's steps around the list calls
 * (NULL none); rl what to do about a point light the device cannot take (NULL
 * nothing).
 */
static unsigned int palskin_group(WlD3d8Device *dev, const struct GfxNative *x,
				  int point, int have_decl,
				  struct GfxNative sk[2], int *skinned,
				  const struct PalskinHook *hk,
				  const struct PalskinRelight *rl)
{
	const struct GfxPalSkin *ps = x->pal;
	struct GfxPalStats *st = ps->st;
	const unsigned int halves = x->half ? 2u : 1u;
	unsigned int left = (1u << halves) - 1u, why = GFX_PAL_FELL_COUNT;
	*skinned = 0;
	if (point && !x->box)
		why = GFX_PAL_FELL_POINT;
	else if (!have_decl)
		why = GFX_PAL_FELL_DECL;
	else if (x->interleave)
		why = GFX_PAL_FELL_ORDER;
	else {
		WlD3d8External e;

		memset(&e, 0, sizeof(e));
		e.position = ps->pos;
		e.normal = ps->nrm;
		e.texcoord = x->tex;
		e.position_stride = 12, e.normal_stride = 12,
		e.texcoord_stride = 8;
		e.palette = true;
		e.from_normal = ps->env != NULL;
		if (x->box) {
			e.box_known = true;
			memcpy(e.box_lo, x->box, 12);
			memcpy(e.box_hi, x->box + 3, 12);
		}
		unsigned int w = 0;
		bool begun = wl_d3d8_external_begin(dev, &e, &w);

		if (!begun && w == WL_D3D8_EXT_LIGHT && point && rl &&
		    rl->call(rl->ctx, x->box)) {
			st->relit++;
			begun = wl_d3d8_external_begin(dev, &e, &w);
		}
		if (!begun) {
			if (w == WL_D3D8_EXT_NOTHING) {
				st->nothing++;
				return 0;
			}
			why = GFX_PAL_FELL_BEGIN;
		} else {
			const int shape = wl_d3d8_external_palette_shape(dev);
			uint32_t bytes = 0, prims = 0, refs = 0;
			const void *data =
				shape >= 0 ? ps->list(ps->owner, x->pal_seg,
						      (uint32_t)shape, &bytes,
						      &prims, &refs) :
					     NULL;
			const int env = shape == PALSKIN_ENV;
			float P[3][4], N[3][3], tg[2][4];
			const float *b[2] = { NULL, NULL };
			const float *t[2] = { NULL, NULL };

			if (!data || !bytes)
				why = GFX_PAL_FELL_LIST;
			else if (!wl_d3d8_external_matrices(dev, P, N))
				why = GFX_PAL_FELL_BLOCK;
			else {
				if (palskin_mutation & 4u) {
					memset(N, 0, sizeof(N));
					N[0][0] = N[1][1] = N[2][2] = 1.0f;
				}
				if (!ps->blocks(ps->owner, &P[0][0], &N[0][0],
						shape == 0 || env, b) ||
				    !b[0] || (halves > 1 && !b[1]))
					why = GFX_PAL_FELL_BLOCK;
				else if (env &&
					 (!wl_d3d8_external_env(dev, tg) ||
					  !ps->env(ps->owner, b, tg, t)))
					why = GFX_PAL_FELL_BLOCK;
				else {
					why = palskin_calls(dev, data, bytes,
							    prims, refs, b, t,
							    halves, hk, st,
							    &left, why);
				}
			}
			wl_d3d8_external_end(dev);
		}
	}
	if (!left) {
		st->groups++;
		st->halves += halves;
		return 0;
	}
	st->fell[why < GFX_PAL_FELL_COUNT ? why : GFX_PAL_FELL_BEGIN]++;
	/*
	 * (today's arrays for the halves left: the mesh draw's skin, made once
	 * for both)
	 */
	sk[0] = *x;
	sk[0].pal = NULL;
	if (x->half) {
		sk[1] = *x->half;
		sk[1].pal = NULL;
		sk[1].half = NULL;
	}
	if (!ps->skin(ps->owner, &sk[0], x->half ? &sk[1] : NULL)) {
		st->skin_failed++;
		return left;
	}
	sk[0].half = x->half ? &sk[1] : NULL;
	if (left == 2u) {
		/*
		 * (the first half drawn by the palette, the second not: the
		 * group's ops from the second's arrays alone)
		 */
		sk[0].pos = sk[1].pos, sk[0].nrm = sk[1].nrm,
		sk[0].box = sk[1].box, sk[0].committed = sk[1].committed;
		sk[0].half = NULL;
	}
	*skinned = 1;
	return left;
}
