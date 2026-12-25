/*
 * The map's box test and line test (host/mapfast.c), as arithmetic alone.
 *
 * Every stored result has the translation's bits. A "double" is an x87
 * register and a "float" is a value the game stored, so the sums keep the
 * game's order. A product of two floats is exact in a double, so the compiler
 * may fuse it into the next sum. Other products go through fr_keep.
 *
 * Quick refusals stand in for a division and a square root. They only answer
 * when rounding cannot change the game's answer. Otherwise the game's own sums
 * decide.
 */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "guest.h"

#define MP_ALWAYS __attribute__((always_inline))
#define MP_NOINLINE __attribute__((noinline))

#if defined(MAPFAST_MUTATE)
extern int mapfast_mut;
#endif

/* The test's deliberate fault n is on. Never outside the test. */
static inline MP_ALWAYS int mp_mut(int n)
{
#if defined(MAPFAST_MUTATE)
	return mapfast_mut == n;
#else
	(void)n;
	return 0;
#endif
}

/* Guest floats, loaded as words. */
union mp_vec {
	uint32_t u[3];
	float f[3];
};
union mp_mat {
	uint32_t u[16];
	float f[16];
};

/*
 * On PowerPC a float comes from guest memory through the stack, and a load
 * waits for the store before it. This keeps a point's three stores ahead of
 * its three loads.
 */
static inline MP_ALWAYS void mp_settle(union mp_vec *v)
{
#if defined(__powerpc__) || defined(__PPC__)
	__asm__("" : "+m"(*v));
#else
	(void)v;
#endif
}

/* A point: its words, or'd together. */
static inline MP_ALWAYS uint32_t mp_load3(union mp_vec *to, uint32_t at)
{
	const uint32_t a = rd32(at), b = rd32(at + 4), c = rd32(at + 8);

	to->u[0] = a;
	to->u[1] = b;
	to->u[2] = c;
	mp_settle(to);
	return a | b | c;
}

/* A matrix, or the first three columns, all a point's x, y and z need. */
static inline MP_ALWAYS void mp_load_mat(union mp_mat *m, uint32_t at,
					 int columns)
{
	for (uint32_t *to = m->u; to < m->u + 16; to += 4, at += 16) {
		to[0] = rd32(at);
		to[1] = rd32(at + 4);
		to[2] = rd32(at + 8);
		if (columns == 4)
			to[3] = rd32(at + 12);
	}
}

/* ---- a box against the view (PS2 VisibleCheck) ---- */

/*
 * Column c of a corner. way is the game's order of the sum: 0 is z y x, 1 is
 * x z y, 2 is x y z.
 */
static inline MP_ALWAYS double mp_col(const float *m, const float *v, int c,
				      int way)
{
	const double x = (double)v[0] * m[c];
	const double y = (double)v[1] * m[4 + c];
	const double z = (double)v[2] * m[8 + c];

	if (way == 0)
		return ((z + y) + x) + m[12 + c];
	if (way == 1)
		return ((x + z) + y) + m[12 + c];
	return ((x + y) + z) + m[12 + c];
}

/*
 * The planes of mask that corner i is outside of. The first two corners
 * compare w and z as registers, the rest as stored floats.
 */
static inline MP_ALWAYS unsigned int mp_corner(const float *m, uint32_t at,
					       int i, unsigned int mask)
{
	union mp_vec v;
	unsigned int out = 0;
	double w, lo;

	mp_load3(&v, at);
	w = mp_col(m, v.f, 3, i == 0 ? 2 : i == 2 ? 0 : 1);
	if (i >= 2)
		w = (float)w;
	if (w < 0.0)
		w = -w;
	lo = (float)-w;
	if (mask & 3u) {
		float x = (float)mp_col(m, v.f, 0, i == 0 || i == 1 ? 1 : 0);

		out |= (unsigned int)(x > w) | (unsigned int)(x < lo) << 1;
	}
	if (mask & 12u) {
		float y = (float)mp_col(m, v.f, 1, i == 0 ? 2 : i == 2 ? 0 : 1);

		out |= (unsigned int)(y > w) << 2 | (unsigned int)(y < lo) << 3;
	}
	if (mask & 48u) {
		double z = mp_col(m, v.f, 2, i == 0 ? 0 : 1);

		if (i >= 2)
			z = (float)z;
		out |= (unsigned int)(z > w) << 4 | (unsigned int)(z < lo) << 5;
	}
	return mask & out;
}

/* 1 when all eight corners are outside one plane. */
static MP_NOINLINE uint32_t mp_box_outside(const float *m, uint32_t box)
{
	unsigned int mask = mp_corner(m, box, 0, 63u);

	if (!mask)
		return 0;
	mask = mp_corner(m, box + 12u, 1, mask);
	if (!mask)
		return 0;
	mask = mp_corner(m, box + 24u, 2, mask);
	for (uint32_t i = 3; mask && i < (mp_mut(1) ? 7u : 8u); ++i)
		mask = mp_corner(m, box + 12u * i, 3, mask);
	return mask != 0;
}

/* ---- a line against the map's triangles (PS2 KO_LineCollision) ---- */

/*
 * The map's collision data, as the PC client has it. A cell of the grid
 * points to blocks: a head, the count's pairs of placement and mesh, then the
 * next block or 0.
 */
enum {
	/* a block's head */
	MP_BK_PAIRS = 0x7ff, /* the count */
	MP_BK_DOOR = 0x800, /* a door's: its triangles do not name the area */
	MP_BK_PART = 0x1000, /* of the map's second part, an indoor area */
	MP_BK_OFF = 0x2000, /* skipped */
	/* the map object */
	MP_SELF = 0x04, /* the area skipped */
	MP_ORIGIN_X = 0x40,
	MP_ORIGIN_Z = 0x44,
	MP_CELLS_X = 0x48,
	MP_CELLS_Z = 0x4c,
	MP_CELLS = 0x60,
	MP_HIT_AREA = 0x1807c,
	MP_HIT_LOCAL_N = 0x1a114,
	MP_WIDE_GROUND = 0x34139,
	MP_WIDE_NEAR = 0x3413a,
	MP_HIT_N = 0x3413c,
	MP_HIT_FLAGS = 0x34148,
	MP_HIT_A = 0x3414c,
	MP_HIT_BIT = 0x34150,
	MP_HIT_B = 0x34154,
	MP_HIT_C = 0x34158,
	MP_HIT_D = 0x3415c,
	MP_SIZE = 0x34160, /* past the last word a line test writes */
	/* a placement */
	MP_PL_INVERSE = 0x40,
	MP_PL_NORMALS = 0x80,
	MP_PL_BITS = 0xa4,
	MP_PL_AREA = 0xa8,
	MP_PL_D = 0xac,
	MP_PL_C = 0xb0,
	MP_PL_LOW = 0xb4,
	MP_PL_HIGH = 0xb8,
	MP_PL_SELF = 0xbc,
	/* a mesh */
	MP_ME_POINTS = 0x00,
	MP_ME_NORMALS = 0x04,
	MP_ME_TRIS = 0x08,
	MP_ME_COUNT = 0x0c,
	MP_ME_THROUGH = 0x0e,
};

/* The line in a placement's space: its start, and its step to the end. */
struct mp_line {
	float a[3], d[3];
	double dz; /* d[2] before the game stored it */
	double sure; /* an n.d past this has the sign it has with u */
	float u[3]; /* d scaled to length 1, when have_u */
	int have_u;
};

/*
 * One triangle as the game's inner test takes it: the reversed normal, the
 * three points and the point on the plane.
 */
struct mp_tri {
	union mp_vec n, v[3];
	float p[3];
};

/*
 * The line's two points into the placement's space. way: the order in which
 * the game sums the end's y and z (mp_col).
 */
static inline MP_ALWAYS void mp_line_local(struct mp_line *l, uint32_t inverse,
					   const float *p0, const float *p1,
					   int way)
{
	union mp_mat m;
	double bx, by;
	float bz;

	mp_load_mat(&m, inverse, 3);
	l->a[0] = (float)mp_col(m.f, p0, 0, 0);
	l->a[1] = (float)mp_col(m.f, p0, 1, 0);
	l->a[2] = (float)mp_col(m.f, p0, 2, 0);
	bx = mp_col(m.f, p1, 0, 0);
	by = way == 1 ? mp_col(m.f, p1, 1, 1) : mp_col(m.f, p1, 1, 2);
	bz = (float)(way == 1 ? mp_col(m.f, p1, 2, 1) : mp_col(m.f, p1, 2, 2));
	l->d[0] = (float)(bx - l->a[0]);
	l->d[1] = (float)(by - l->a[1]);
	l->dz = (double)bz - l->a[2];
	l->d[2] = (float)l->dz;
	l->sure = ((fabs((double)l->d[0]) + fabs((double)l->d[1])) +
		   fabs((double)l->d[2])) *
		  (mp_mut(6) ? 0.0 : 0x1p-21);
	l->have_u = 0;
}

/* The game's sum of three products: z, y, then x. */
static inline MP_ALWAYS double mp_dot(const float *n, const float *v)
{
	return ((double)n[2] * v[2] + (double)n[1] * v[1]) +
	       (double)n[0] * v[0];
}

/* The back face test: 1 when the triangle faces away from the line. */
static inline MP_ALWAYS int mp_faces_away(struct mp_line *l, const float *n)
{
	if (!l->have_u) {
		double len =
			fr_keep(l->dz * l->d[2]) + (double)l->d[1] * l->d[1];
		double inv;

		len = fr_keep(len) + (double)l->d[0] * l->d[0];
		inv = 1.0 / sqrt(len);
		for (int i = 0; i < 3; ++i)
			l->u[i] = (float)(l->d[i] * inv);
		l->have_u = 1;
	}
	return mp_dot(n, l->u) <= 0.0;
}

/*
 * One axis of an edge's cross product, times the normal. e is the edge and r
 * the point from its start. rz is r[2] before the game stored it. The first
 * edge's e are registers; the game stores its x and y products, and the other
 * edges' y and z products.
 */
static inline MP_ALWAYS int mp_edge_out(int first, int axis, const float *from,
					const float *to, const float *p,
					float n, double eps)
{
	double ex = 0.0, ey = 0.0, ez = 0.0, rz = 0.0, c;
	float rx = 0.0f, ry = 0.0f;

	if (axis != 0) {
		ex = (double)to[0] - from[0];
		rx = (float)((double)p[0] - from[0]);
	}
	if (axis != 1) {
		ey = (double)to[1] - from[1];
		ry = (float)((double)p[1] - from[1]);
	}
	if (axis != 2) {
		ez = (double)to[2] - from[2];
		rz = (double)p[2] - from[2];
	}
	if (!first) {
		ex = (float)ex;
		ey = (float)ey;
		ez = (float)ez;
		if (axis == 1)
			rz = (float)rz;
	}
	if (axis == 0) {
		c = fr_keep(fr_keep(rz * ey) - fr_keep(ry * ez)) * n;
		return (first ? (float)c : c) < eps;
	}
	if (axis == 1) {
		c = fr_keep(fr_keep(rx * ez) - fr_keep(rz * ex)) * n;
		return (float)c < eps;
	}
	c = fr_keep(fr_keep(ry * ex) - fr_keep(rx * ey)) * n;
	return (first ? c : (float)c) < eps;
}

/* One axis of the three edges. */
static inline MP_ALWAYS int mp_axis_out(const struct mp_tri *t, int axis,
					double eps)
{
	const float n = t->n.f[axis];
	const float *v0 = t->v[0].f, *v1 = t->v[1].f, *v2 = t->v[2].f;

	return mp_edge_out(1, axis, v0, v1, t->p, n, eps) ||
	       mp_edge_out(0, axis, v1, v2, t->p, n, eps) ||
	       mp_edge_out(0, axis, v2, v0, t->p, n, eps);
}

/* A triangle's second and third points, in guest memory. */
struct mp_rest {
	uint32_t v1, v2;
};

/*
 * The same, taking only what the axis needs: the point s along the line, and
 * the triangle's two other points as each edge comes up.
 */
static inline MP_ALWAYS int mp_axis_out_early(struct mp_tri *t,
					      const struct mp_rest *rest,
					      const struct mp_line *l, float s,
					      int axis, double eps)
{
	const float n = t->n.f[axis];
	const float *v0 = t->v[0].f, *v1 = t->v[1].f, *v2 = t->v[2].f;
	const uint32_t i = axis == 0 ? 1 : 0, j = axis == 2 ? 1 : 2;

	t->v[1].u[i] = rd32(rest->v1 + 4 * i);
	t->v[1].u[j] = rd32(rest->v1 + 4 * j);
	mp_settle(&t->v[1]);
	t->p[i] = (float)((double)s * l->d[i] + l->a[i]);
	t->p[j] = (float)((double)s * l->d[j] + l->a[j]);
	if (mp_edge_out(1, axis, v0, v1, t->p, n, eps))
		return 1;
	t->v[2].u[i] = rd32(rest->v2 + 4 * i);
	t->v[2].u[j] = rd32(rest->v2 + 4 * j);
	mp_settle(&t->v[2]);
	return mp_edge_out(0, axis, v1, v2, t->p, n, eps) ||
	       mp_edge_out(0, axis, v2, v0, t->p, n, eps);
}

/*
 * The inner test (PS2 CheckPolygonInnner): 1 when the point on the plane is
 * in the triangle. The game asks nine questions, three edges by three axes,
 * and needs nine yeses. The normal's longest axis answers for most points
 * outside, so it is asked first.
 */
static inline MP_ALWAYS int mp_inside(struct mp_tri *t,
				      const struct mp_rest *rest,
				      const struct mp_line *l, float s,
				      double eps)
{
	const float x = fabsf(t->n.f[0]), y = fabsf(t->n.f[1]);
	const float z = fabsf(t->n.f[2]);

	if (y >= x && y >= z) {
		if (mp_axis_out_early(t, rest, l, s, 1, eps))
			return 0;
	} else if (x >= z) {
		if (mp_axis_out_early(t, rest, l, s, 0, eps))
			return 0;
	} else if (mp_axis_out_early(t, rest, l, s, 2, eps)) {
		return 0;
	}
	mp_load3(&t->v[1], rest->v1);
	mp_load3(&t->v[2], rest->v2);
	for (int i = 0; i < 3; ++i)
		t->p[i] = (float)((double)s * l->d[i] + l->a[i]);
	return !mp_axis_out(t, 0, eps) && !mp_axis_out(t, 1, eps) &&
	       (mp_mut(2) || !mp_axis_out(t, 2, eps));
}

/* What the quick look at a triangle found. */
struct mp_near {
	double nd, away;
};

/*
 * The quick look at a triangle (its 8 bytes at tri): 0 when it is no hit for
 * sure. It uses the normal as stored, so both signs are the other way round
 * from the game's, and only their product counts.
 *
 * The game's s is -(away / nd), and a hit has 0 <= s < 1. Past either end by
 * a margin no rounding can bring it back.
 */
static inline MP_ALWAYS int mp_tri_near(const struct mp_line *l,
					uint32_t points, uint32_t normals,
					uint32_t tri, int face,
					struct mp_tri *t, struct mp_near *near)
{
	double nd, away, sign, size;
	const uint32_t bits =
		mp_load3(&t->n, normals + 12u * (rd16(tri + 6) & 0x7fffu));

	nd = mp_dot(t->n.f, l->d);
	/* The bound holds for a normal's parts below 2. */
	if (face && nd > l->sure && !(bits & 0x40000000u))
		return 0;
	if (nd == 0.0)
		return 0;
	mp_load3(&t->v[0], points + 12u * (rd16(tri) & 0x7fffu));
	away = mp_dot(t->n.f, l->a) - mp_dot(t->n.f, t->v[0].f);
	sign = away * nd;
	size = nd * nd;
	near->nd = nd;
	near->away = away;
	return !(sign > size * 1e-30f) &&
	       !(-sign > size * (mp_mut(5) ? 0.99999f : 1.00001f));
}

/*
 * The line against a triangle that is near, as the game does it: 1 with t->p,
 * the point hit, and t->n turned round as the game has it. face: also refuse
 * a triangle facing away.
 */
static MP_NOINLINE int mp_tri_hit(struct mp_line *l, uint32_t points,
				  uint32_t tri, int face, double eps,
				  const struct mp_near *near, struct mp_tri *t)
{
	const struct mp_rest rest = {
		points + 12u * (rd16(tri + 2) & 0x3fffu),
		points + 12u * (rd16(tri + 4) & 0x3fffu),
	};
	double away = -near->away;
	float s;

	for (int i = 0; i < 3; ++i)
		t->n.f[i] = -t->n.f[i];
	/* A zero's sign needs the game's own sum. */
	if (away == 0.0)
		away = mp_dot(t->n.f, l->a) - mp_dot(t->n.f, t->v[0].f);
	s = (float)(away * fr_keep(-1.0 / -near->nd));
	if (s < 0.0f || s >= 1.0f || !mp_inside(t, &rest, l, s, eps))
		return 0;
	return !face || mp_mut(3) || !mp_faces_away(l, t->n.f);
}

/* The triangle's four top bits, the last index's highest. */
static inline MP_ALWAYS uint32_t mp_tri_flags(uint32_t tri)
{
	uint32_t bits = 0;

	for (uint32_t i = 0; i < 4; ++i)
		bits |= (uint32_t)(rd16(tri + 2 * i) >> 15) << i;
	return bits;
}
