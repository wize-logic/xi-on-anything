/*
 * Arithmetic shared by host/fxfast.c and its test. Each step is one double
 * operation, in the game's order. The file that includes this must be built
 * without fused multiply-add.
 */
#pragma once

#include <math.h>
#include <stdint.h>

#include "guest.h"

/* Angles wrap at two versions of pi, both the game's own. */
#define FX_PI 3.141592025756836
#define FX_2PI 6.283184051513672
#define FX_PI_LOW 3.1414999961853027
#define FX_2PI_LOW 6.2829999923706055
#define FX_60TH 0.01666666753590107

static inline float fx_float(uint32_t bits)
{
	union {
		uint32_t u;
		float f;
	} c = { bits };

	return c.f;
}

static inline uint32_t fx_bits(float v)
{
	union {
		float f;
		uint32_t u;
	} c = { v };

	return c.u;
}

/* _ftol: truncate to 64 bits and keep the low half. */
static inline uint32_t fx_ftol(double v)
{
	if (v > -2147483648.0 && v < 2147483648.0)
		return (uint32_t)(int32_t)v;
	return (uint32_t)fist64_cw(0xc00u, v);
}

/* A colour byte: below zero is zero, above 255 wraps. */
static inline uint8_t fx_byte(double v)
{
	return v < 0.0 ? 0 : (uint8_t)fx_ftol(v);
}

/*
 * A key frame curve (YmKeyFrame) starts at +0x30 with pairs of time and
 * value and ends at time 1. first stands in for the first value.
 */
struct fx_span {
	double t0, t1, v0, v1;
};

static inline void fx_find(uint32_t kf, float t, float first, struct fx_span *s)
{
	const uint32_t head = kf + 0x30u;
	uint32_t a = head, b = kf + 0x38u;
	float tb = rdf32(b), ta;

	if (tb < t) {
		do {
			a = b;
			ta = tb;
			b = tb < 1.0f ? b + 8u : 0u;
			tb = rdf32(b);
		} while (tb < t);
	} else {
		ta = rdf32(head);
	}
	s->t0 = ta;
	s->t1 = tb;
	s->v0 = a == head ? first : rdf32(a + 4u);
	s->v1 = rdf32(b + 4u);
}

static inline double fx_key_line(uint32_t kf, float t, float first)
{
	struct fx_span s;

	if (t > 1.0f)
		t = 1.0f;
	else if (t < 0.0f)
		t = 0.0f;
	fx_find(kf, t, first, &s);
	if (s.t1 == s.t0)
		return s.v1;
	return ((double)t - s.t0) / (s.t1 - s.t0) * (s.v1 - s.v0) + s.v0;
}

static inline double fx_key_ease(uint32_t kf, float t, float first)
{
	struct fx_span s;
	double r;

	fx_find(kf, t, first, &s);
	r = ((double)t - s.t0) / (s.t1 - s.t0);
	if (r < 0.5) {
		r = r * r;
		r = r + r;
		return (1.0 - r) * s.v0 + s.v1 * r;
	}
	r = 1.0 - r;
	r = r * r;
	r = r + r;
	return (1.0 - r) * s.v1 + s.v0 * r;
}

/* The curve behind handle at t, with its own first value. */
static inline double fx_curve(uint32_t handle, uint32_t flags, float t)
{
	uint32_t kf;
	float first;

	if (!handle)
		return 0.0;
	kf = rd32(handle);
	first = rdf32(kf + 0x34u);
	return flags & 0xfu ? fx_key_ease(kf, t, first) :
			      fx_key_line(kf, t, first);
}

/* The same with the caller's first value. */
static inline double fx_curve_from(uint32_t handle, uint32_t flags, float t,
				   float first)
{
	uint32_t kf;

	if (!handle)
		return 0.0;
	kf = rd32(handle);
	return flags & 0xfu ? fx_key_ease(kf, t, first) :
			      fx_key_line(kf, t, first);
}

/* v brought into [-pi, pi] by one turn at most. */
static inline double fx_wrap(double v, double pi, double turn)
{
	if (v > pi)
		v = v - turn;
	if (v < -pi)
		v = v + turn;
	return v;
}

/* The same on a stored angle, which rounds after each step. */
static inline float fx_wrap_stored(float v, double pi, double turn)
{
	if (v > pi)
		v = (float)(v - turn);
	if (v < -pi)
		v = (float)(v + turn);
	return v;
}

/* YmRGB's speed step on one channel: 8.8 fixed point, clamped. */
static inline uint8_t fx_rgb_step(uint8_t c, int16_t speed, double dt)
{
	int32_t v = (int32_t)(int16_t)fx_ftol((double)speed * dt) +
		    ((int32_t)c << 8);

	if (v > 0xffff)
		v = 0xffff;
	else if (v < 0)
		v = 0;
	return (uint8_t)(v >> 8);
}

/* A packed colour times k, each byte on its own. */
static inline uint32_t fx_rgb_scale(uint32_t c, double k)
{
	uint32_t out = 0;

	for (unsigned int i = 0; i < 32; i += 8)
		out |= (uint32_t)fx_byte((double)(int32_t)(c >> i & 0xffu) * k)
		       << i;
	return out;
}

/* Two packed colours added, each byte wrapping on its own. */
static inline uint32_t fx_rgb_add(uint32_t a, uint32_t b)
{
	return ((a & 0x7f7f7f7fu) + (b & 0x7f7f7f7fu)) ^
	       ((a ^ b) & 0x80808080u);
}
