/*
 * Arithmetic of the effects' drawing, shared by host/fxdraw.c and its test.
 * Each step is one double operation in the game's order, so the file that
 * includes this must be built without fused multiply-add.
 */
#pragma once

#include <math.h>
#include <stdint.h>

#include "guest.h"

/* The translated functions the test's build links, by address. */
struct FxFn {
	uint32_t a;
	GuestFn f;
};
extern const struct FxFn fxd_fns[];
extern const unsigned int fxd_fn_count;

static inline void fxd_load(float *to, uint32_t from, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		to[i] = rdf32(from + 4u * i);
}

static inline void fxd_words(uint32_t *to, uint32_t from, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		to[i] = rd32(from + 4u * i);
}

static inline void fxd_store(uint32_t to, const uint32_t *from, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		wr32(to + 4u * i, from[i]);
}

/* D3DXMatrixMultiply (102f243b): m = a x b. */
static inline void fxd_mul(float *m, const float *a, const float *b)
{
	for (unsigned int i = 0; i < 16; i += 4)
		for (unsigned int j = 0; j < 4; j++) {
			const double p0 = (double)a[i] * b[j];
			const double p1 = (double)a[i + 1] * b[4 + j];
			const double p2 = (double)a[i + 2] * b[8 + j];
			const double p3 = (double)a[i + 3] * b[12 + j];
			const double even = p0 + p2, odd = p1 + p3;

			m[i + j] = (float)(even + odd);
		}
}

/* The game's own product (1006d080): out = a x b, each sum in order from 0. */
static inline void fxd_product(uint32_t out, uint32_t a, uint32_t b)
{
	float l[16], r[16], m[16];

	fxd_load(l, a, 16);
	fxd_load(r, b, 16);
	for (unsigned int i = 0; i < 16; i += 4)
		for (unsigned int j = 0; j < 4; j++) {
			double s = 0.0 + (double)l[i] * r[j];

			s += (double)l[i + 1] * r[4 + j];
			s += (double)l[i + 2] * r[8 + j];
			s += (double)l[i + 3] * r[12 + j];
			m[i + j] = (float)s;
		}
	for (unsigned int i = 0; i < 16; i++)
		wrf32(out + 4u * i, m[i]);
}

/* The sides of the view a corner is outside of. */
static inline unsigned int fxd_sides(double x, double y, double z, double w)
{
	unsigned int out;
	double low;

	if (w < 0.0)
		w = -w;
	low = (float)-w;
	out = x > w;
	out |= (unsigned int)(x < low) << 1;
	out |= (unsigned int)(y > w) << 2;
	out |= (unsigned int)(y < low) << 3;
	return out | (unsigned int)(z < low) << 5;
}

/* v's four products with column j of m, added in the order a, b, c. */
static inline double fxd_sum(const float *m, const float *v, unsigned int j,
			     unsigned int a, unsigned int b, unsigned int c)
{
	const double pa = (double)v[a] * m[4 * a + j];
	const double pb = (double)v[b] * m[4 * b + j];
	const double pc = (double)v[c] * m[4 * c + j];
	double s = pa + pb;

	s = s + pc;
	return s + m[12 + j];
}

/*
 * The game's test of a box (101807a0): 1 when all eight corners are beyond
 * one side of the view. The corners keep the precision and the order of
 * addition each has there.
 */
static inline int fxd_hidden(const float *m, uint32_t box)
{
	float v[3];
	unsigned int out;

	fxd_load(v, box, 3);
	out = fxd_sides((float)fxd_sum(m, v, 0, 0, 2, 1),
			fxd_sum(m, v, 1, 1, 0, 2),
			(float)fxd_sum(m, v, 2, 1, 2, 0),
			fxd_sum(m, v, 3, 1, 0, 2));
	if (!out)
		return 0;
	fxd_load(v, box + 0xc, 3);
	out &= fxd_sides((float)fxd_sum(m, v, 0, 1, 2, 0),
			 fxd_sum(m, v, 1, 0, 2, 1),
			 (float)fxd_sum(m, v, 2, 2, 1, 0),
			 fxd_sum(m, v, 3, 0, 2, 1));
	if (!out)
		return 0;
	fxd_load(v, box + 0x18, 3);
	out &= fxd_sides((float)fxd_sum(m, v, 0, 2, 1, 0),
			 (float)fxd_sum(m, v, 1, 2, 1, 0),
			 (float)fxd_sum(m, v, 2, 0, 2, 1),
			 (float)fxd_sum(m, v, 3, 2, 1, 0));
	for (uint32_t at = box + 0x24; out && at < box + 0x60; at += 0xc) {
		fxd_load(v, at, 3);
		out &= fxd_sides((float)fxd_sum(m, v, 0, 2, 1, 0),
				 (float)fxd_sum(m, v, 1, 2, 0, 1),
				 (float)fxd_sum(m, v, 2, 2, 0, 1),
				 (float)fxd_sum(m, v, 3, 2, 0, 1));
	}
	return out != 0;
}

/* The cotangent of half the view's angle, as 102d6206 rounds it. */
static inline double fxd_cot(float angle)
{
	const float half = (float)((double)angle * 0.5);
	const float s = (float)sin((double)half);
	const float c = (float)cos((double)half);

	return (double)c / s;
}

/* A right-handed perspective matrix (102d6206) from the cotangent. */
static inline void fxd_persp(float *m, double cot, float aspect, float near,
			     float far)
{
	const double span = (double)near - far, k = (double)far / span;

	for (unsigned int i = 0; i < 16; i++)
		m[i] = 0.0f;
	m[0] = (float)(cot / aspect);
	m[5] = (float)cot;
	m[10] = (float)k;
	m[11] = -1.0f;
	m[14] = (float)(k * near);
}

/* An element's colour with its alpha times k (1003e140). */
static inline uint32_t fxd_fade(uint32_t rgba, float k)
{
	double a;

	if (!(k < 1.0f))
		return rgba;
	a = (double)(int32_t)(rgba >> 24) * k;
	if (a < 0.0)
		return rgba & 0xffffffu;
	return (rgba & 0xffffffu) | (uint32_t)fist64_cw(0xc00u, a) << 24;
}
