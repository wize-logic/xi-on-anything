/*
 * The Blue Mage's set spells. See bluio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The saved sets are the truth: 0x100fce00(sel, 0x1000, slot) gives a
 * slot's byte, the spell id less 0x200, 0 for none. sel is 0 for the
 * main job, 1 for the support job.
 *
 * The slot list "bluequip" [0x10664654] keeps sel at byte +0x5c, the max
 * points at +0x5e and the usable slots at +0x5f, set as it opens. Its
 * handler at vtable +0x58 (event, row) works on the cursor's row:
 * cursor word +0x4c of its window [+8], plus scroll word +0x1e, less 1.
 *
 * The learned list "bluinven" [0x10664854] keeps rows at [+0x38], 0x54
 * apart, how many at word +0x20; a row's value at +0x48 is the spell
 * byte plus 1, -1 for the filter row and -2 for remove all. Its source
 * [0x10664660] takes input at vtable +0x28 (list, event, row) on the row
 * given; a spell it picks waits at +0x10 for a slot.
 *
 * A confirm on a slot with a spell waiting sends the change
 * (0x100fd1c0, packet 0x102): that spell, or none when the slot holds it
 * already. The windows play the error sound for a row they grey.
 *
 * The list's filter row (value -1) opens "bluesibo", which writes the
 * category to source +0x14. 0x101ed730 (thiscall on the list) fills the
 * list again from its source.
 *
 * A spell's points are byte +1 of 0x101c96e0's record (thiscall on
 * [0x106643a0], the spell byte).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bluio.h"
#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "yesnoio.h"
#include "../svc/res.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_BLUE_SET_HOLDER) && defined(FFXI_MODS_BLU_LIST) &&      \
	defined(FFXI_MODS_BLU_SOURCE) && defined(FFXI_MODS_BLU_SLOT_GET) &&   \
	defined(FFXI_MODS_BLU_SLOT_SET) && defined(FFXI_MODS_BLU_INFO) &&     \
	defined(FFXI_MODS_BLU_INFO_OBJ) && defined(FFXI_MODS_MENU_IS_OPEN) && \
	defined(FFXI_MODS_BLU_REFILL)
#define BLU 1
#endif

enum {
	CAT_LABEL = 9,
	L_REMOVE_ALL_ASK = 0xe4, /* "Remove all set blue magic spells?" */
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	SPELL_BASE = 0x200,
	SET_KIND = 0x1000,
	H_SEL = 0x5c,
	H_MAX = 0x5e,
	H_USABLE = 0x5f,
	H_HANDLER = 0x58,
	L_ROWS = 0x38,
	L_COUNT = 0x20,
	L_SCROLL = 0x1e,
	L_ROW_SIZE = 0x54,
	ROW_VALUE = 0x48,
	ROW_REMOVE_ALL = -2,
	ROW_FILTER = -1,
	WIN_MENU = 0x8,
	WIN_CURSOR = 0x4c,
	SRC_INPUT = 0x28,
	SRC_PICKED = 0x10,
	INFO_COST = 1,
	BLUE = 6, /* ResSpell type */
	FAKE_USABLE = BLU_SLOTS,
	FAKE_MAX = 45,
};

static struct {
	int read, on, game, want;
	int slot[BLU_SLOTS];
	int n, id[BLU_MAX];
} fake;

static unsigned int serial;
static int was_open, was_filtering;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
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
		fake.want = env_on("XI_MODS_FAKE_BLU");
		fake.on = fake.want;
		fake.game = env_on("XI_MODS_GAME_BLU");
		/* the first blue spells the resources know */
		for (int id = SPELL_BASE; fake.on && id < 1024 && fake.n < 40;
		     ++id) {
			const ResSpell *s = res_spell((uint32_t)id);

			if (s && s->type == BLUE && real_name(s->name[0]) &&
			    real_name(s->name[1]))
				fake.id[fake.n++] = id;
		}
		for (int i = 0; fake.on && i < 5 && i < fake.n; ++i)
			fake.slot[i] = fake.id[i];
	}
	return fake.on;
}

static int fake_cost(int id)
{
	return 1 + id % 5;
}

static void fill_used(struct blu *out)
{
	out->used = 0;
	for (int s = 0; s < BLU_SLOTS; ++s)
		for (int i = 0; out->slot[s] && i < out->n; ++i)
			if (out->spell[i].id == out->slot[s]) {
				out->used += out->spell[i].cost;
				out->spell[i].slot = s;
			}
}

static void fake_read(struct blu *out)
{
	out->open = 1;
	out->usable = FAKE_USABLE;
	out->max = FAKE_MAX;
	memcpy(out->slot, fake.slot, sizeof(out->slot));
	for (int i = 0; i < fake.n; ++i) {
		struct blu_spell *s = &out->spell[out->n++];

		s->id = fake.id[i];
		s->cost = fake_cost(s->id);
		s->slot = -1;
		s->row = i;
	}
	fill_used(out);
}

#if defined(BLU)
static uint32_t held;

static int sel(uint32_t h)
{
	return rd8(h + H_SEL);
}

static int cost_of(int id)
{
	uint32_t b = (uint32_t)(id - SPELL_BASE), info;

	info = guest_thiscall(FFXI_MODS_BLU_INFO, rd32(FFXI_MODS_BLU_INFO_OBJ),
			      1, &b);
	return info ? rd8(info + INFO_COST) : 0;
}

static int game_read(struct blu *out)
{
	uint32_t h = rd32(FFXI_MODS_BLUE_SET_HOLDER);
	uint32_t l = rd32(FFXI_MODS_BLU_LIST), rows;
	int n;

	static uint32_t held_filter;

	if (!h || !l || !gamewin_menu_open("menu    bluequip", &held))
		return 0;
	out->open = 1;
	out->filtering = gamewin_menu_open("menu    bluesibo", &held_filter);
	if (was_filtering && !out->filtering)
		guest_thiscall(FFXI_MODS_BLU_REFILL, l, 0, NULL);
	was_filtering = out->filtering;
	out->usable = rd8(h + H_USABLE);
	out->max = rd8(h + H_MAX);
	for (int s = 0; s < BLU_SLOTS; ++s) {
		uint32_t a[3] = { (uint32_t)sel(h), SET_KIND, (uint32_t)s };
		int b = (int)(guest_call(FFXI_MODS_BLU_SLOT_GET, 3, a) & 0xff);

		out->slot[s] = b ? b + SPELL_BASE : 0;
	}
	rows = rd32(l + L_ROWS);
	n = (int16_t)rd16(l + L_COUNT);
	for (int i = 0; rows && i < n && out->n < BLU_MAX; ++i) {
		int v = (int)rd32(rows + (uint32_t)i * L_ROW_SIZE + ROW_VALUE);
		struct blu_spell *s;

		if (v <= 0)
			continue;
		s = &out->spell[out->n++];
		s->id = v - 1 + SPELL_BASE;
		s->cost = cost_of(s->id);
		s->slot = -1;
		s->row = i;
	}
	fill_used(out);
	return 1;
}

/* The learned list's row with this value, or -1. */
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

/* The learned list's own input on one of its rows. */
static void list_pick(int row)
{
	uint32_t src = rd32(FFXI_MODS_BLU_SOURCE);
	uint32_t a[3] = { rd32(FFXI_MODS_BLU_LIST), EV_CONFIRM, (uint32_t)row };

	if (src && a[0])
		guest_thiscall(rd32(rd32(src) + SRC_INPUT), src, 3, a);
}

/* The slot list's handler, with its cursor on `slot`. */
static void slot_event(int event, int slot)
{
	uint32_t h = rd32(FFXI_MODS_BLUE_SET_HOLDER), w;
	uint32_t a[2] = { (uint32_t)event, 0 };

	if (!h)
		return;
	w = rd32(h + WIN_MENU);
	if (event == EV_CONFIRM && w) {
		wr16(h + L_SCROLL, (uint16_t)slot);
		wr16(w + WIN_CURSOR, 1);
	}
	guest_thiscall(rd32(rd32(h) + H_HANDLER), h, 2, a);
}

/* A spell from the list, then the slot: the game sends the change. */
static void pick(int row, int slot)
{
	uint32_t src = rd32(FFXI_MODS_BLU_SOURCE);

	if (!src || (int)rd32(src + SRC_PICKED) >= 0)
		return;
	list_pick(row);
	if ((int)rd32(src + SRC_PICKED) >= 0)
		slot_event(EV_CONFIRM, slot);
}
#endif

int blu_read(struct blu *out)
{
	memset(out, 0, sizeof(*out));
	if (fake_on()) {
		fake_read(out);
	} else if (!fake.game) {
#if defined(BLU)
		game_read(out);
#endif
	}
	if (out->open && !was_open)
		++serial;
	was_open = out->open;
	out->menu = serial;
	return out->open;
}

void blu_set(const struct blu *b, int i, int slot)
{
	if (i < 0 || i >= b->n || slot < 0 || slot >= b->usable)
		return;
	fprintf(stderr, "[blu] set spell %d in slot %d\n", b->spell[i].id,
		slot + 1);
	if (fake_on()) {
		fake.slot[slot] = b->spell[i].id;
		return;
	}
#if defined(BLU)
	pick(b->spell[i].row, slot);
#endif
}

void blu_remove(const struct blu *b, int slot)
{
	if (slot < 0 || slot >= BLU_SLOTS || !b->slot[slot])
		return;
	fprintf(stderr, "[blu] take spell %d off slot %d\n", b->slot[slot],
		slot + 1);
	if (fake_on()) {
		fake.slot[slot] = 0;
		return;
	}
#if defined(BLU)
	for (int i = 0; i < b->n; ++i)
		if (b->spell[i].id == b->slot[slot]) {
			pick(b->spell[i].row, slot);
			return;
		}
	fprintf(stderr, "[blu] spell %d not in the list\n", b->slot[slot]);
#endif
}

static void fake_remove_all(int yes)
{
	if (yes)
		memset(fake.slot, 0, sizeof(fake.slot));
}

void blu_remove_all(const struct blu *b)
{
	(void)b;
	fprintf(stderr, "[blu] remove all\n");
	if (fake_on()) {
		/* the game's question comes first */
		yn_fake_ask(CAT_LABEL, L_REMOVE_ALL_ASK, fake_remove_all);
		return;
	}
#if defined(BLU)
	{
		int i = list_row(ROW_REMOVE_ALL);

		if (i >= 0)
			list_pick(i);
	}
#endif
}

void blu_filter(const struct blu *b)
{
	(void)b;
	fprintf(stderr, "[blu] filter\n");
	if (fake_on())
		return;
#if defined(BLU)
	{
		int i = list_row(ROW_FILTER);

		if (i >= 0)
			list_pick(i);
	}
#endif
}

int blu_open(void)
{
	fprintf(stderr, "[blu] open\n");
	fake_on();
	if (fake.want) {
		fake.on = 1;
		return 1;
	}
	return mods_blue_magic_set();
}

void blu_close(void)
{
	fprintf(stderr, "[blu] close\n");
	if (fake_on()) {
		fake.on = 0;
		return;
	}
#if defined(BLU)
	slot_event(EV_CANCEL, 0);
#endif
}
