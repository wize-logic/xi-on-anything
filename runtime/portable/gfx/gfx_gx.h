/*
 * The Wii's GX back end's calls for d3d8.c, beside gfx.h's: where the game
 * made a target, and the zone drawn natively into GX.
 */
#pragma once
#include <stdint.h>

struct GfxDraw;
struct GfxNative;
struct GfxTex;

void gfx_gx_target_site(struct GfxTex *t, uint32_t ra, uint32_t up);
unsigned int gfx_gx_zgx_make(const struct GfxDraw *d, const struct GfxNative *x,
			     void *m, int market);
unsigned int gfx_gx_zgx_lmake(const struct GfxDraw *d,
			      const struct GfxNative *x, const float wv[16],
			      void *m);
int gfx_gx_zgx_own_light(const struct GfxDraw *d, const uint32_t *lights,
			 uint32_t nl, const float world[16], const float *wv,
			 uint32_t *words, uint32_t n, uint32_t *worst);
/* the store of host/zgx_own.h; the pieces drawn from it and lit since asked */
void gfx_gx_own_set(void *store);
void gfx_gx_cast_stats(uint32_t out[5]);
void gfx_gx_own_counts(uint32_t *draws, uint32_t *lit);
int gfx_gx_zgx_view(const struct GfxDraw *d, float vp[4], uint32_t sc[4]);
void gfx_gx_zgx_leave(int lit_half);
void gfx_gx_zgx_books(const struct GfxDraw *d, uint32_t draws, uint32_t verts,
		      uint32_t lit_verts);
