/* Light cache keys for GX. */
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../gfx.h"

static inline float gx_sun_channel(float f)
{
	/* Near 49152, adjacent floats differ by 1/256. */
	return (f + 49152.0f) - 49152.0f;
}

static inline uint32_t zgx_light_word(const uint32_t *v, unsigned int k)
{
	uint32_t u = v[k];

#ifdef FFXI_WII_SUN_CACHE
	/*
	 * Round only directional RGB and direction in the cache key.
	 * A miss still sends the original light to GX.
	 */
	if (v[0] == 3 && ((k >= 1 && k <= 3) || (k >= 16 && k <= 18)) &&
	    (u & 0x7fffffffu) <= 0x40800000u) {
		uint32_t rounded;
		float f;

		memcpy(&f, &u, sizeof(f));
		f = gx_sun_channel(f);
		memcpy(&rounded, &f, sizeof(rounded));
		return rounded;
	}
#endif
	return u;
}

#if defined(FFXI_WII_SUN_CACHE) && FFXI_WII_SUN_CACHE == 2
static inline void cq_sun_key(GfxLight *key, const GfxLight *light)
{
	*key = *light;
	for (int i = 0; i < 3; i++) {
		float d = light->diffuse[i], a = light->dir[i];

		if (d >= -4 && d <= 4)
			key->diffuse[i] = gx_sun_channel(d);
		if (a >= -4 && a <= 4)
			key->dir[i] = gx_sun_channel(a);
	}
}
#endif

/*
 * Whether a lamp at `at` that stops at `range` touches a piece: its box, lo
 * then hi, in the world the row-vector matrix gives it. Direct3D adds nothing
 * past the range, so a lamp that does not touch it is left out of its light.
 */
static inline int zgx_light_reaches(const float at[3], float range,
				    const float world[16], const float box[6])
{
	float d2 = 0.0f;

	for (int c = 0; c < 3; c++) {
		float mid = world[12 + c], half = 0.0f, d;

		for (int r = 0; r < 3; r++) {
			const float m = world[4 * r + c];

			mid += m * 0.5f * (box[r] + box[3 + r]);
			half += fabsf(m) * 0.5f * (box[3 + r] - box[r]);
		}
		d = fabsf(at[c] - mid) - half;
		if (d > 0.0f)
			d2 += d * d;
	}
	range = range * 1.001f + 0.01f;
	/* (not a number: it reaches) */
	return !(d2 > range * range);
}
