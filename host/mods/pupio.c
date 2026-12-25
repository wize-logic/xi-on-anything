/*
 * The Puppetmaster's automaton. See pupio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The saved set is the truth: 0x100fce00(sel, 0x1200, slot) gives slot
 * 0 (head) and 1 (frame) as the item less 0x2000, slots 2 to 13 as the
 * item less 0x2100, 0 for none.
 *
 * The slot window [0x106655e4] keeps sel at byte +0x1c, each element's
 * used capacity at bytes +0x1d to +0x24 and its most at +0x25 to +0x2c,
 * made again by 0x10209150. A slot it picks waits at +0x14. Its input at
 * vtable +0x18 (event, row) works on its window's cursor (word +0x4c of
 * [+8]); slots show in the order ROW.
 *
 * The owned list is the list window [0x10664854] that Blue Mage shares:
 * rows at [+0x38], 0x54 apart, how many at word +0x20, the item at +0x48
 * (-1 the filter row, -2 remove all). Its source [0x106655f0] takes input
 * at vtable +0x28 (list, event, row) on the row given; an item it picks
 * waits at +0x10. 0x101ed730 fills the list again.
 *
 * A confirm on a slot with an item waiting sends the change (packet
 * 0x102): that item, or none when the slot holds it already. While
 * 0x101cdac0 says the automaton is out, the game refuses with message
 * 0xb8.
 *
 * An attachment's capacity per element is a nibble of dword +0x14dc of
 * its item record (0x1015d0a0, thiscall on [0x106229c0]), element i at
 * bits 4i.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "pupio.h"
#include "yesnoio.h"
#include "../svc/res.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_PUP) && defined(FFXI_MODS_PUP_SOURCE) &&              \
	defined(FFXI_MODS_PUP_DEPLOYED) && defined(FFXI_MODS_BLU_LIST) &&   \
	defined(FFXI_MODS_BLU_SLOT_GET) && defined(FFXI_MODS_BLU_REFILL) && \
	defined(FFXI_MODS_BAZAAR_ITEM_RES) &&                               \
	defined(FFXI_MODS_ITEM_RES_HOLDER) && defined(FFXI_MODS_MENU_IS_OPEN)
#define PUP 1
#endif

enum {
	CAT_LABEL = 9,
	L_REMOVE_ALL_ASK = 0xe5, /* "Remove all attachments?" */
	/* ms the fake filter keeps the card aside */
	FAKE_FILTER_MS = 3000,
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	SET_KIND = 0x1200,
	FRAME_BASE = 0x2000,
	PART_BASE = 0x2100,
	FIRST_FRAME = 0x2020, /* heads are below (H) */
	H_SEL = 0x1c,
	H_USED = 0x1d,
	H_MAX = 0x25,
	H_PICKED = 0x14,
	VT_INPUT = 0x18,
	L_ROWS = 0x38,
	L_COUNT = 0x20,
	L_ROW_SIZE = 0x54,
	ROW_VALUE = 0x48,
	ROW_FILTER = -1,
	ROW_REMOVE_ALL = -2,
	WIN_MENU = 0x8,
	WIN_CURSOR = 0x4c,
	SRC_INPUT = 0x28,
	SRC_PICKED = 0x10,
	RES_CAPACITY = 0x14dc,
	ATTACHMENT = 2,
};

/* The slot window's row for each slot (table 0x103865f8). */
static const int ROW[PUP_SLOTS] = { 1, 5,  2,  6, 9, 12, 3,
				    7, 10, 13, 4, 8, 11, 14 };

static struct {
	int read, on, game, want;
	int slot[PUP_SLOTS];
	int n, id[PUP_MAX];
	uint64_t filter_until;
} fake;

static unsigned int serial;
static int was_open, was_filtering;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

static int kind_of(int id)
{
	return id >= PART_BASE	 ? ATTACHMENT :
	       id >= FIRST_FRAME ? PUP_FRAME :
				   PUP_HEAD;
}

/* The resources' placeholders: names "." or "dummy". */
static int real_name(const char *n)
{
	return n[0] && strcmp(n, ".") != 0 && SDL_strncasecmp(n, "dummy", 5);
}

static int fake_on(void)
{
	if (!fake.read) {
		fake.read = 1;
		fake.want = env_on("XI_MODS_FAKE_PUP");
		fake.on = fake.want;
		fake.game = env_on("XI_MODS_GAME_PUP");
		/* heads, frames and attachments the resources know */
		for (int id = FRAME_BASE + 1;
		     fake.on && id < PART_BASE + 0x40 && fake.n < PUP_MAX;
		     ++id) {
			const ResItem *r = res_item((uint32_t)id);

			if (r && real_name(r->name[0]) && real_name(r->name[1]))
				fake.id[fake.n++] = id;
		}
		for (int i = 0; fake.on && i < fake.n; ++i) {
			int k = kind_of(fake.id[i]);

			if (k != ATTACHMENT && !fake.slot[k])
				fake.slot[k] = fake.id[i];
			else if (k == ATTACHMENT && !fake.slot[2])
				fake.slot[2] = fake.id[i];
		}
	}
	return fake.on;
}

static void fill(struct pup *out)
{
	for (int i = 0; i < out->n; ++i) {
		struct pup_part *p = &out->part[i];

		p->slot = -1;
		for (int s = 0; s < PUP_SLOTS; ++s)
			if (out->slot[s] == p->id)
				p->slot = s;
	}
}

static void fake_read(struct pup *out)
{
	out->open = 1;
	out->filtering = SDL_GetTicks() < fake.filter_until;
	memcpy(out->slot, fake.slot, sizeof(out->slot));
	for (int i = 0; i < fake.n; ++i) {
		struct pup_part *p = &out->part[out->n++];

		p->id = fake.id[i];
		p->kind = kind_of(p->id);
		p->row = i;
		if (p->kind == ATTACHMENT)
			p->cost[p->id % PUP_ELEMENTS] = 1 + p->id % 3;
	}
	fill(out);
	for (int e = 0; e < PUP_ELEMENTS; ++e) {
		out->max[e] = 6;
		for (int s = 2; s < PUP_SLOTS; ++s)
			for (int i = 0; out->slot[s] && i < out->n; ++i)
				if (out->part[i].id == out->slot[s])
					out->used[e] += out->part[i].cost[e];
	}
}

#if defined(PUP)
static uint32_t held;

static void costs(int id, int *cost)
{
	uint32_t item = (uint32_t)id, r;

	r = guest_thiscall(FFXI_MODS_BAZAAR_ITEM_RES,
			   rd32(FFXI_MODS_ITEM_RES_HOLDER), 1, &item);
	if (!r)
		return;
	for (int e = 0; e < PUP_ELEMENTS; ++e)
		cost[e] = (int)(rd32(r + RES_CAPACITY) >> (4 * e)) & 0xf;
}

static int list_row(int value)
{
	uint32_t l = rd32(FFXI_MODS_BLU_LIST), rows;
	int n;

	if (!l)
		return -1;
	rows = rd32(l + L_ROWS);
	n = (int16_t)rd16(l + L_COUNT);
	for (int i = 0; rows && i < n; ++i)
		if ((int)rd32(rows + (uint32_t)i * L_ROW_SIZE + ROW_VALUE) ==
		    value)
			return i;
	return -1;
}

static int game_read(struct pup *out)
{
	static uint32_t held_filter;
	uint32_t h = rd32(FFXI_MODS_PUP), l = rd32(FFXI_MODS_BLU_LIST), rows;
	int n;

	if (!h || !l || !gamewin_menu_open("menu    automato", &held))
		return 0;
	out->open = 1;
	out->filtering = gamewin_menu_open("menu    pupsibor", &held_filter);
	if (was_filtering && !out->filtering)
		guest_thiscall(FFXI_MODS_BLU_REFILL, l, 0, NULL);
	was_filtering = out->filtering;
	out->locked = (guest_call(FFXI_MODS_PUP_DEPLOYED, 0, NULL) & 0xff) != 0;
	for (int s = 0; s < PUP_SLOTS; ++s) {
		uint32_t a[3] = { rd8(h + H_SEL), SET_KIND, (uint32_t)s };
		int b = (int)(guest_call(FFXI_MODS_BLU_SLOT_GET, 3, a) & 0xff);

		out->slot[s] = !b ? 0 : b + (s < 2 ? FRAME_BASE : PART_BASE);
	}
	for (int e = 0; e < PUP_ELEMENTS; ++e) {
		out->used[e] = rd8(h + H_USED + (uint32_t)e);
		out->max[e] = rd8(h + H_MAX + (uint32_t)e);
	}
	rows = rd32(l + L_ROWS);
	n = (int16_t)rd16(l + L_COUNT);
	for (int i = 0; rows && i < n && out->n < PUP_MAX; ++i) {
		int v = (int)rd32(rows + (uint32_t)i * L_ROW_SIZE + ROW_VALUE);
		struct pup_part *p;

		if (v <= 0)
			continue;
		p = &out->part[out->n++];
		memset(p, 0, sizeof(*p));
		p->id = v;
		p->kind = kind_of(v);
		p->row = i;
		if (p->kind == ATTACHMENT)
			costs(v, p->cost);
	}
	fill(out);
	return 1;
}

static void list_pick(int row)
{
	uint32_t src = rd32(FFXI_MODS_PUP_SOURCE);
	uint32_t a[3] = { rd32(FFXI_MODS_BLU_LIST), EV_CONFIRM, (uint32_t)row };

	if (src && a[0] && row >= 0)
		guest_thiscall(rd32(rd32(src) + SRC_INPUT), src, 3, a);
}

static void slot_event(int event, int slot)
{
	uint32_t h = rd32(FFXI_MODS_PUP), w;
	uint32_t a[2] = { (uint32_t)event, 0 };

	if (!h)
		return;
	w = rd32(h + WIN_MENU);
	if (event == EV_CONFIRM) {
		a[1] = (uint32_t)ROW[slot];
		if (w)
			wr16(w + WIN_CURSOR, (uint16_t)ROW[slot]);
	}
	guest_thiscall(rd32(rd32(h) + VT_INPUT), h, 2, a);
}

/* An item from the list, then the slot: the game sends the change. */
static void pick(int row, int slot)
{
	uint32_t src = rd32(FFXI_MODS_PUP_SOURCE), h = rd32(FFXI_MODS_PUP);

	if (!src || !h || (int)rd32(src + SRC_PICKED) >= 0 ||
	    (int)rd32(h + H_PICKED) >= 0)
		return;
	list_pick(row);
	if ((int)rd32(src + SRC_PICKED) >= 0)
		slot_event(EV_CONFIRM, slot);
}
#endif

int pup_read(struct pup *out)
{
	memset(out, 0, sizeof(*out));
	if (fake_on()) {
		fake_read(out);
	} else if (!fake.game) {
#if defined(PUP)
		game_read(out);
#endif
	}
	if (out->open && !was_open)
		++serial;
	was_open = out->open;
	out->menu = serial;
	return out->open;
}

/* Heads go in slot 0, frames in 1, attachments in 2 to 13. */
static int fits(int kind, int slot)
{
	return kind == ATTACHMENT ? slot >= 2 && slot < PUP_SLOTS :
				    slot == kind;
}

void pup_set(const struct pup *p, int i, int slot)
{
	if (i < 0 || i >= p->n || !fits(p->part[i].kind, slot))
		return;
	fprintf(stderr, "[pup] put item %d in slot %d\n", p->part[i].id, slot);
	if (fake_on()) {
		fake.slot[slot] = p->part[i].id;
		return;
	}
#if defined(PUP)
	pick(p->part[i].row, slot);
#endif
}

void pup_remove(const struct pup *p, int slot)
{
	if (slot < 2 || slot >= PUP_SLOTS || !p->slot[slot])
		return;
	fprintf(stderr, "[pup] take item %d off slot %d\n", p->slot[slot],
		slot);
	if (fake_on()) {
		fake.slot[slot] = 0;
		return;
	}
#if defined(PUP)
	for (int i = 0; i < p->n; ++i)
		if (p->part[i].id == p->slot[slot]) {
			pick(p->part[i].row, slot);
			return;
		}
	fprintf(stderr, "[pup] item %d not in the list\n", p->slot[slot]);
#endif
}

static void fake_remove_all(int yes)
{
	for (int s = 2; yes && s < PUP_SLOTS; ++s)
		fake.slot[s] = 0;
}

void pup_remove_all(const struct pup *p)
{
	(void)p;
	fprintf(stderr, "[pup] remove all\n");
	if (fake_on()) {
		/* the game's question comes first */
		yn_fake_ask(CAT_LABEL, L_REMOVE_ALL_ASK, fake_remove_all);
		return;
	}
#if defined(PUP)
	list_pick(list_row(ROW_REMOVE_ALL));
#endif
}

void pup_filter(const struct pup *p)
{
	(void)p;
	fprintf(stderr, "[pup] filter\n");
	if (fake_on()) {
		/* no game window: the card steps aside a while, as for it */
		fake.filter_until = SDL_GetTicks() + FAKE_FILTER_MS;
		return;
	}
#if defined(PUP)
	list_pick(list_row(ROW_FILTER));
#endif
}

int pup_open(void)
{
	fprintf(stderr, "[pup] open\n");
	fake_on();
	if (fake.want) {
		fake.on = 1;
		return 1;
	}
#if defined(PUP) && defined(FFXI_MODS_PUP_OPEN)
	{
		uint32_t h = rd32(FFXI_MODS_PUP);

		if (!h)
			return 0;
		guest_thiscall(FFXI_MODS_PUP_OPEN, h, 0, NULL);
		return 1;
	}
#else
	return 0;
#endif
}

void pup_close(void)
{
	fprintf(stderr, "[pup] close\n");
	if (fake_on()) {
		fake.on = 0;
		return;
	}
#if defined(PUP)
	slot_event(EV_CANCEL, 0);
#endif
}
