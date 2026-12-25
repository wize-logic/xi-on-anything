/*
 * Is a character hidden behind scenery? The sums for it, with no game and no
 * GPU in them (host/occl.c, runtime/portable/gfx/gfx_gx_occl.c).
 *
 * The PS2 tests each actor every frame (XiSkeletonActor::ViewVolumeClip):
 * hidden when the nearest corner of its box is behind the farthest depth in
 * the box's rectangle of the screen. This is the same rule against strips of
 * the depth buffer copied at the end of the frame's scene:
 *
 *   occl_plan   the box's rectangle, grown for a frame of movement, and
 *               which strips of the screen to copy for it
 *   occl_hidden reads the strips
 *   occl_note   an actor hides after OCCL_RUN hidden answers in a row and
 *               shows at the first open one
 *
 * What can be missed is an opening no larger than the gaps between samples:
 * see occl_plan_gap.
 */
#pragma once

#include <stdint.h>

enum {
	OCCL_BYTES = 64 * 1024, /* the depth kept, all actors */
	OCCL_ACTOR_BYTES = 16 * 1024, /* the most for one actor */
	OCCL_ASKS = 24, /* actors a frame */
	OCCL_STRIPS = 16, /* strips an actor, 4 rows each */
	OCCL_COLS = 24, /* tiles read across a strip */
	OCCL_STEP = 12, /* rows from one strip to the next */
	OCCL_STEP_MAX = 32, /* wider apart: not tested */
	OCCL_TILE = 32, /* bytes of a tile: 4x4 depths of 16 bits */
	OCCL_Z_SLACK = 64, /* of 24 bits: rounding in the two depths */
	OCCL_RUN = 2,
	OCCL_STALE = 2, /* frames an answer lasts */
	OCCL_APART = 8 /* answers further apart are not in a row */
};

/* Yalms a character may move in a frame, sideways and up or down. */
#define OCCL_MOVE_X 0.25f
#define OCCL_MOVE_Y 0.1f

/* An actor's box on the screen, as the game's own OnMove left it. */
struct occl_box {
	float x0, y0, x1, y1; /* of the screen's width and height, 0 to 1 */
	float z; /* the nearest corner's depth, 0 near to 1 far */
	float step; /* yalms the camera moved in the last frame */
	uint32_t frame;
};

/* The scene's camera: Direct3D's projection. */
struct occl_view {
	uint32_t w, h; /* the frame buffer's part the scene is in */
	float focal; /* pixels a yalm, one yalm away */
	float za, zb; /* depth = za + zb / distance */
};

enum occl_why {
	OCCL_OK,
	OCCL_OFF, /* no rectangle, or not on the screen */
	OCCL_CUT, /* reaches past the screen's side */
	OCCL_NEAR, /* too near or too large to test */
	OCCL_FULL, /* no room left this frame */
	OCCL_WHYS
};

struct occl_plan {
	uint16_t x, w; /* pixels, whole tiles */
	uint16_t y[OCCL_STRIPS];
	uint8_t strips;
	uint8_t col_step; /* tiles from one read to the next */
	uint32_t limit; /* a depth of 16 bits under this hides the box */
	uint32_t at, bytes; /* the strips' place in the copy */
};

static inline int occl_int(float v, int up)
{
	int i = (int)v;

	if (up)
		return (float)i < v ? i + 1 : i;
	return (float)i > v ? i - 1 : i;
}

/*
 * The strips for a box. The rectangle grows by what an actor and the camera
 * can move in a frame. The camera's part assumes the wall is halfway
 * between: its edge then moves against the actor as the camera's step seen
 * from the actor's distance.
 */
static inline enum occl_why occl_plan(const struct occl_box *b,
				      const struct occl_view *v,
				      struct occl_plan *p)
{
	const float w = (float)v->w, h = (float)v->h;
	int x0, x1, y0, y1, n, i, tiles;
	float px, d, gx, gy, limit;

	/* Written so that a NaN fails. */
	if (!(b->x0 < b->x1 && b->y0 < b->y1 && b->z > 0.0f && b->z < 1.0f))
		return OCCL_OFF;
	if (!(b->x0 < 1.0f && b->x1 > 0.0f && b->y0 < 1.0f && b->y1 > 0.0f))
		return OCCL_OFF;
	if (b->x0 < 0.0f || b->x1 > 1.0f || b->y0 < 0.0f || b->y1 > 1.0f)
		return OCCL_CUT;
	d = b->z - v->za;
	d = d < 0.0f && v->zb < 0.0f ? v->zb / d : 0.0f;
	if (!(d >= 2.0f && b->step >= 0.0f && b->step < 8.0f))
		return OCCL_NEAR;
	px = v->focal / d;
	gx = 2.0f + px * (OCCL_MOVE_X + b->step);
	gy = 2.0f + px * (OCCL_MOVE_Y + 0.5f * b->step);
	x0 = occl_int(b->x0 * w - gx, 0);
	x1 = occl_int(b->x1 * w + gx, 1);
	y0 = occl_int(b->y0 * h - gy, 0);
	y1 = occl_int(b->y1 * h + gy, 1);
	x0 = x0 < 0 ? 0 : x0 & ~3;
	y0 = y0 < 0 ? 0 : y0 & ~1;
	x1 = x1 > (int)v->w ? (int)v->w : (x1 + 3) & ~3;
	y1 = y1 > (int)v->h ? (int)v->h : (y1 + 1) & ~1;
	tiles = (x1 - x0) / 4;
	n = 2 + (y1 - y0 - 5) / OCCL_STEP;
	if (n > OCCL_STRIPS)
		n = OCCL_STRIPS;
	if (n * tiles * OCCL_TILE > OCCL_ACTOR_BYTES)
		n = OCCL_ACTOR_BYTES / (tiles * OCCL_TILE);
	/* The strips do not overlap. */
	if (y1 - y0 < 4 * n)
		y1 = y0 + 4 * n;
	if (y1 > (int)v->h) {
		y1 = (int)v->h;
		y0 = y0 < y1 - 4 * n ? y0 : y1 - 4 * n;
	}
	if (n < 2 || y0 < 0 || y1 - y0 - 4 > OCCL_STEP_MAX * (n - 1))
		return OCCL_NEAR;
	limit = (b->z * 16777215.0f - (float)(OCCL_Z_SLACK + 255)) / 256.0f;
	if (!(limit >= 1.0f))
		return OCCL_NEAR;
	p->x = (uint16_t)x0;
	p->w = (uint16_t)(x1 - x0);
	p->strips = (uint8_t)n;
	for (i = 0; i < n; i++)
		p->y[i] = (uint16_t)((y0 + (y1 - y0 - 4) * i / (n - 1)) & ~1);
	p->col_step = (uint8_t)((tiles + OCCL_COLS - 1) / OCCL_COLS);
	p->limit = (uint32_t)limit;
	p->at = 0;
	p->bytes = (uint32_t)(n * tiles * OCCL_TILE);
	return OCCL_OK;
}

/* The largest opening the samples can miss, in pixels across and down. */
static inline void occl_plan_gap(const struct occl_plan *p, int *across,
				 int *down)
{
	int i;

	*across = 4 * (p->col_step - 1);
	*down = 0;
	for (i = 1; i < p->strips; i++)
		if (p->y[i] - p->y[i - 1] - 4 > *down)
			*down = p->y[i] - p->y[i - 1] - 4;
}

/*
 * The order of a depth's two bytes in a Z16 copy. It is found from the copies
 * themselves: the near plane is 0.1 yalms, so all that is more than half a
 * yalm away has a high byte over 0xc0, while the low byte is anything.
 */
struct occl_order {
	int32_t votes; /* over 0 the high byte is first */
	uint8_t known;
};

enum { OCCL_VOTES = 64 };

static inline void occl_order_vote(struct occl_order *o, const uint8_t *t,
				   uint32_t bytes)
{
	uint32_t i;

	for (i = 0; i + 1 < bytes && !o->known; i += 2) {
		o->votes += (t[i] >= 0xc0) - (t[i + 1] >= 0xc0);
		o->known = o->votes >= OCCL_VOTES || o->votes <= -OCCL_VOTES;
	}
}

static inline uint32_t occl_be32(const uint32_t *p)
{
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	return *p;
#else
	return __builtin_bswap32(*p);
#endif
}

/* Whether any of a tile's 16 depths is at the limit or behind it. */
static inline int occl_tile_open(const uint32_t *t, uint32_t limit,
				 int low_first)
{
	uint32_t a, b;
	int i;

	for (i = 0; i < 8; i += 2) {
		a = occl_be32(t + i);
		b = occl_be32(t + i + 1);
		if (low_first) {
			a = (a >> 8 & 0xff00ffu) | (a & 0xff00ffu) << 8;
			b = (b >> 8 & 0xff00ffu) | (b & 0xff00ffu) << 8;
		}
		if (a >> 16 >= limit || (a & 0xffffu) >= limit ||
		    b >> 16 >= limit || (b & 0xffffu) >= limit)
			return 1;
	}
	return 0;
}

/*
 * 1 when every depth read is in front of the box. The strips lie one after
 * the other from mem + at. *tiles: the tiles read, a cache line each.
 */
static inline int occl_hidden(const struct occl_plan *p, const uint8_t *mem,
			      int low_first, uint32_t *tiles)
{
	const uint32_t row = p->w / 4u;
	uint32_t s, c, n = 0;
	int open = 0;

	for (s = 0; s < p->strips && !open; s++) {
		const uint8_t *t = mem + p->at + s * row * OCCL_TILE;

		for (c = 0; c < row && !open; c += p->col_step, n++)
			open = occl_tile_open(
				(const uint32_t *)(t + c * OCCL_TILE), p->limit,
				low_first);
		/* The last column too, whatever the step. */
		if (!open && (row - 1) % p->col_step) {
			open = occl_tile_open(
				(const uint32_t *)(t + (row - 1) * OCCL_TILE),
				p->limit, low_first);
			n++;
		}
	}
	*tiles += n;
	return !open;
}

/* What is remembered of an actor. */
struct occl_track {
	uint32_t actor;
	uint32_t seen; /* the frame its last answer is of */
	uint32_t used; /* the frame it was last asked about */
	uint8_t run; /* hidden answers in a row */
};

static inline void occl_note(struct occl_track *t, uint32_t frame, int hidden)
{
	if (!hidden || frame - t->seen > OCCL_APART)
		t->run = 0;
	if (hidden && t->run < 255)
		t->run++;
	t->seen = frame;
}

static inline int occl_is_hidden(const struct occl_track *t, uint32_t frame)
{
	return t->run >= OCCL_RUN && frame - t->seen <= OCCL_STALE;
}
