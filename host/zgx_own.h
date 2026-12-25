/*
 * The town's own light: display lists of the pieces GX cannot light, with the
 * light already in their colours. San d'Oria's lamps end inside a wall, which
 * GX cannot draw, so the processor lit those walls at every frame.
 *
 * One block holds every list. A new list takes the first run of space that no
 * recent frame drew. GX reads a list a frame or two late, so what the last
 * ZGX_OWN_BUSY frames drew is never given up. A list is found by its place (the
 * vertices and their world) and its light. Apart from GX so that a host test
 * drives it (tests/wii/wii_gxzone4_test.c).
 */
#pragma once
#include <stdint.h>
#include <string.h>

#include "wl/platform/gx_direct.h"

enum {
	ZGX_OWN_LISTS = 512,
	ZGX_OWN_HEADS = 256,
	ZGX_OWN_UNIT = 512, /* bytes the block is shared out in */
	ZGX_OWN_UNITS = 2048, /* the most: a block of 1 MB */
	ZGX_OWN_BUSY = 3, /* frames */
	ZGX_OWN_ASK = 60, /* frames a refusal of GX's holds for new lights */
	ZGX_OWN_LIT = 2048, /* vertices lit again in a frame, about 5 ms */
	ZGX_OWN_IDLE = 300 /* frames undrawn before a list is given up first */
};

struct ZgxOwn {
	uint64_t place, light;
	WlGxDirectList gl;
	uint32_t used; /* the GX frame that last drew it */
	uint32_t made, verts;
	uint32_t asked; /* the one GX last refused its place in */
	uint16_t at, units; /* its share of the block; units 0: free */
	uint16_t next; /* its chain's next, index + 1 */
	uint8_t old; /* its place was lit again with other lights */
};

struct ZgxOwnStore {
	uint8_t *mem;
	uint32_t units, hand, live, live_units;
	uint32_t given_up; /* lists still idle under ZGX_OWN_IDLE */
	/*
	 * This frame's vertices with a list in other lights: those lit again,
	 * and all of them. wait: the frames a list must serve before that.
	 */
	uint32_t frame, spent, wanted, wait;
	uint32_t kept_on; /* draws from a list in earlier lights */
	uint16_t head[ZGX_OWN_HEADS];
	uint16_t owner[ZGX_OWN_UNITS]; /* index + 1 */
	struct ZgxOwn list[ZGX_OWN_LISTS];
};

static inline void zgx_own_init(struct ZgxOwnStore *o, void *mem,
				uint32_t bytes)
{
	memset(o, 0, sizeof(*o));
	o->mem = mem;
	o->units = mem ? bytes / ZGX_OWN_UNIT : 0;
	if (o->units > ZGX_OWN_UNITS)
		o->units = ZGX_OWN_UNITS;
}

static inline uint16_t *zgx_own_head(struct ZgxOwnStore *o, uint64_t place)
{
	return &o->head[(uint32_t)(place ^ place >> 32) % ZGX_OWN_HEADS];
}

static inline void zgx_own_tick(struct ZgxOwnStore *o, uint32_t now)
{
	if (o->frame == now)
		return;
	o->wait = 1 + o->wanted / ZGX_OWN_LIT;
	o->spent = o->wanted = 0;
	o->frame = now;
}

/*
 * The list of this place and light, marked drawn. *ours: the list, or GX
 * refused the place so lately that new lights need not ask it again.
 *
 * A spell's light can change those of a whole street at every frame. Its
 * pieces are then lit again in turn, ZGX_OWN_LIT vertices a frame, and one that
 * waits is drawn in the lights it had.
 */
static inline struct ZgxOwn *zgx_own_find(struct ZgxOwnStore *o, uint64_t place,
					  uint64_t light, uint32_t now,
					  int *ours)
{
	struct ZgxOwn *last = NULL;

	*ours = 0;
	zgx_own_tick(o, now);
	for (uint32_t i = *zgx_own_head(o, place); i; i = o->list[i - 1].next) {
		struct ZgxOwn *e = &o->list[i - 1];

		if (e->place != place)
			continue;
		if (e->light == light) {
			e->used = now;
			e->old = 0;
			*ours = 1;
			return e;
		}
		if (!last || now - e->made < now - last->made)
			last = e;
		if (now - e->asked < ZGX_OWN_ASK)
			*ours = 1;
	}
	if (!last)
		return NULL;
	o->wanted += last->verts;
	if (o->spent < ZGX_OWN_LIT && now - last->made >= o->wait) {
		o->spent += last->verts;
		return NULL;
	}
	o->kept_on++;
	last->used = now;
	last->old = 0;
	*ours = 1;
	return last;
}

static inline void zgx_own_drop(struct ZgxOwnStore *o, struct ZgxOwn *e)
{
	const uint16_t id = (uint16_t)(e - o->list + 1);
	uint16_t *p = zgx_own_head(o, e->place);

	while (*p != id)
		p = &o->list[*p - 1].next;
	*p = e->next;
	memset(&o->owner[e->at], 0, e->units * sizeof(o->owner[0]));
	o->live--;
	o->live_units -= e->units;
	e->units = 0;
}

static inline int zgx_own_spare(const struct ZgxOwn *e, uint32_t now,
				uint32_t idle)
{
	const uint32_t age = now - e->used;

	return age >= idle || (e->old && age >= ZGX_OWN_BUSY);
}

/* The start of a run of `need` units that may be taken, or -1. */
static inline int zgx_own_run(const struct ZgxOwnStore *o, uint32_t need,
			      uint32_t now, uint32_t idle)
{
	for (int lap = 0; lap < 2; lap++) {
		uint32_t from = lap ? 0 : o->hand, at = from;

		while (at < o->units && from + need <= o->units) {
			const uint16_t id = o->owner[at];

			if (!id) {
				at++;
			} else {
				const struct ZgxOwn *e = &o->list[id - 1];

				at = e->at + e->units;
				if (!zgx_own_spare(e, now, idle))
					from = at;
			}
			if (at >= from + need)
				return (int)from;
		}
	}
	return -1;
}

static inline struct ZgxOwn *zgx_own_slot(struct ZgxOwnStore *o, uint32_t now)
{
	struct ZgxOwn *best = NULL;

	for (uint32_t i = 0; i < ZGX_OWN_LISTS; i++) {
		struct ZgxOwn *e = &o->list[i];

		if (!e->units)
			return e;
		if (zgx_own_spare(e, now, ZGX_OWN_BUSY) &&
		    (!best || now - e->used > now - best->used))
			best = e;
	}
	if (best)
		zgx_own_drop(o, best);
	return best;
}

/*
 * Room for a list of `bytes` of this place and light, or NULL when the last
 * frames drew too much of the block. refused: GX was asked in this frame. The
 * caller records the list at zgx_own_mem and sets gl.
 */
static inline struct ZgxOwn *zgx_own_make(struct ZgxOwnStore *o, uint64_t place,
					  uint64_t light, uint32_t bytes,
					  uint32_t verts, uint32_t now,
					  int refused)
{
	const uint32_t need = (bytes + ZGX_OWN_UNIT - 1) / ZGX_OWN_UNIT;
	uint32_t asked = now - ZGX_OWN_ASK;
	struct ZgxOwn *e;
	uint16_t *head;
	int at;

	if (!need || need > o->units)
		return NULL;
	for (uint32_t i = *zgx_own_head(o, place); i; i = o->list[i - 1].next) {
		e = &o->list[i - 1];
		if (e->place != place)
			continue;
		e->old = 1;
		if (now - e->asked < now - asked)
			asked = e->asked;
	}
	at = zgx_own_run(o, need, now, ZGX_OWN_IDLE);
	if (at < 0) {
		at = zgx_own_run(o, need, now, ZGX_OWN_BUSY);
		if (at < 0)
			return NULL;
		o->given_up++;
	}
	for (uint32_t i = (uint32_t)at; i < (uint32_t)at + need; i++)
		if (o->owner[i])
			zgx_own_drop(o, &o->list[o->owner[i] - 1]);
	e = zgx_own_slot(o, now);
	if (!e)
		return NULL;
	head = zgx_own_head(o, place);
	memset(e, 0, sizeof(*e));
	e->place = place;
	e->light = light;
	e->used = e->made = now;
	e->verts = verts;
	e->asked = refused ? now : asked;
	e->at = (uint16_t)at;
	e->units = (uint16_t)need;
	e->next = *head;
	*head = (uint16_t)(e - o->list + 1);
	for (uint32_t i = 0; i < need; i++)
		o->owner[at + i] = *head;
	o->hand = (uint32_t)at + need;
	o->live++;
	o->live_units += need;
	return e;
}

static inline void *zgx_own_mem(const struct ZgxOwnStore *o,
				const struct ZgxOwn *e)
{
	return o->mem + (size_t)e->at * ZGX_OWN_UNIT;
}

/* A key's next word: two lanes, as d3d8_zgx_lights_key_seeded's. */
static inline uint64_t zgx_own_mix(uint64_t key, uint32_t w)
{
	uint32_t a = (uint32_t)(key >> 32), b = (uint32_t)key;

	a = (a ^ w) * 16777619u;
	b = (b + w) * 2654435761u;
	b ^= b >> 15;
	return (uint64_t)a << 32 | b;
}
