/*
 * Trust Ascension's windows. See ascendio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). P is the zone object [0x104e0f48].
 *
 * fe_main [0x105795f4] takes (event, row) at vtable +0x18. Its rows are
 * grey below level 99; row 1 also needs key item 0xd21, rows 2 to 7 key
 * item 0xd2f (0x10097f70). Row 1 opens fp_cat, rows 2 to 7 the celestite
 * windows for types 0 to 5.
 *
 * The points: word P+0x2d614, each entry's level at byte P+0x2d618+id,
 * its next cost from 0x10162e70(id). The tables [0x10579604] hold eight
 * categories (0x10162e30(i): word +0 the id, then up to 16 entry ids),
 * each entry's record (0x10162e20(id): byte +3 the most) and the names
 * (0x10162de0(id)). Spending works where 0x101cd730(0) says so, never in
 * Monstrosity. fp_cat's confirm runs 0x1014d210(category) on fp_cat2
 * [0x105795fc]; fp_cat2's runs 0x1014d7b0(id), which asks "Use %d alter
 * ego point(s) to raise your "%s" by one level?" on the game's yes or no,
 * and Yes sends it (packet 0x0c1).
 *
 * The celestite: fe_equip [0x104e2d20] keeps the type at +0x58. The data
 * is at C = P+0x2d67c: bits of the ids you own at C+0, and per type k
 * (type + 1) ten slot levels then ten ids at C + 0x20 + 0x14 * k. Id n is
 * item 0x72f0+n; its record +0x1530 holds the level it needs (byte +0)
 * and the types it suits (bit k of byte +1). 0x10117c60(type, slot, id)
 * on fe_equip sets a slot, takes the id out of any other, and sends the
 * type's ten ids (packet 0x0c5).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "ascendio.h"
#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_ASC_MAIN) &&      \
	defined(FFXI_MODS_KEY_ITEM_HAS) && defined(FFXI_MODS_ZONE_INFO) && \
	defined(FFXI_MODS_ASC_CAN_EDIT) && defined(FFXI_MODS_MONSTROSITY)
#define MAIN 1
#endif
#if defined(MAIN) && defined(FFXI_MODS_ASC_CAT2) &&                       \
	defined(FFXI_MODS_ASC_DATA) && defined(FFXI_MODS_ASC_OPEN_CAT) && \
	defined(FFXI_MODS_ASC_RAISE) && defined(FFXI_MODS_ASC_NAME) &&    \
	defined(FFXI_MODS_ASC_CATS) && defined(FFXI_MODS_ASC_ENTRY) &&    \
	defined(FFXI_MODS_ASC_COST)
#define POINTS 1
#endif
#if defined(MAIN) && defined(FFXI_MODS_ASC_EQUIP) &&                        \
	defined(FFXI_MODS_ASC_SET) && defined(FFXI_MODS_BAZAAR_ITEM_RES) && \
	defined(FFXI_MODS_ITEM_RES_HOLDER)
#define CELESTITE 1
#endif

enum {
	LEVEL_NEEDED = 99,
	KI_POINTS = 0xd21,
	KI_CELESTITE = 0xd2f,
	PL_MAIN_LEVEL = 0x9,
	P_POINTS = 0x2d614,
	P_LEVELS = 0x2d618,
	P_CELESTITE = 0x2d67c,
	C_SLOTS = 0x20,
	C_TYPE_SIZE = 0x14,
	CAT_ENTRIES = 4,
	ENTRY_MOST = 3,
	EQ_TYPE = 0x58,
	CELESTITE_ITEM = 0x72f0,
	REC_STONE = 0x1530,
	FAKE_GONE_MS = 5000,
};

static struct {
	int read, kind, type;
	int sub; /* points: the category shown, 0 none */
	int slot[ASC_TYPES][ASC_SLOTS];
	Uint64 gone_until;
} fake;

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_ASCEND");

		fake.read = 1;
		if (v)
			fake.kind = !strcmp(v, "main")	 ? ASC_MAIN :
				    !strcmp(v, "points") ? ASC_CATS :
				    !strcmp(v, "celest") ? ASC_CELESTITE :
							   ASC_NONE;
	}
	return fake.kind != ASC_NONE;
}

static void fake_close(void)
{
	fake.gone_until = SDL_GetTicks() + FAKE_GONE_MS;
	fake.sub = 0;
}

static void guest_text(uint32_t p, char *out, size_t n)
{
	size_t k = 0;

	for (; p && k + 1 < n; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	if (n)
		out[k] = 0;
}

static int level_now(void)
{
	uint32_t p = xi_game_player();

	return p ? xi_game_rd8(p + PL_MAIN_LEVEL) : 0;
}

static int can_edit(void)
{
#if defined(MAIN)
	uint32_t zero = 0;

	return (guest_call(FFXI_MODS_ASC_CAN_EDIT, 1, &zero) & 0xff) &&
	       !(guest_call(FFXI_MODS_MONSTROSITY, 0, NULL) & 0xff);
#else
	return 0;
#endif
}

/* --- points --- */

#if defined(POINTS)
static uint32_t held_cat, held_cat2;

static uint32_t tables(void)
{
	return rd32(FFXI_MODS_ASC_DATA);
}

static void entry_name(int id, char *out, size_t n)
{
	uint32_t a = (uint32_t)id, t = tables();

	out[0] = 0;
	if (t)
		guest_text(guest_thiscall(FFXI_MODS_ASC_NAME, t, 1, &a), out,
			   n);
}

static void read_cats(struct asc_view *v)
{
	uint32_t t = tables(), c, a;

	for (int i = 0; t && i < ASC_CATS_MAX; ++i) {
		struct asc_entry *e;

		a = (uint32_t)i;
		c = guest_thiscall(FFXI_MODS_ASC_CATS, t, 1, &a);
		if (!c || !rd16(c + CAT_ENTRIES))
			continue;
		e = &v->cat[v->ncats++];
		e->id = rd16(c);
		entry_name(e->id, e->name, sizeof(e->name));
	}
}

static void read_entries(struct asc_view *v, int cat)
{
	uint32_t t = tables(), z = rd32(FFXI_MODS_ZONE_INFO), c = 0, a, r;

	for (int i = 0; t && i < ASC_CATS_MAX && !c; ++i) {
		a = (uint32_t)i;
		c = guest_thiscall(FFXI_MODS_ASC_CATS, t, 1, &a);
		if (c && rd16(c) != cat)
			c = 0;
	}
	for (int i = 0; c && z && i < ASC_ENTRIES_MAX; ++i) {
		int id = rd16(c + CAT_ENTRIES + 2 * (uint32_t)i);
		struct asc_entry *e;

		if (!id)
			break;
		e = &v->entry[v->nentries++];
		e->id = id;
		a = (uint32_t)id;
		r = guest_thiscall(FFXI_MODS_ASC_ENTRY, t, 1, &a);
		e->most = r ? rd8(r + ENTRY_MOST) : 0;
		e->level = id < 32 ? rd8(z + P_LEVELS + (uint32_t)id) : 0;
		e->cost = (int)(guest_thiscall(FFXI_MODS_ASC_COST, t, 1, &a) &
				0xffff);
		e->dim = !v->edit || e->level >= e->most || v->points < e->cost;
		entry_name(id, e->name, sizeof(e->name));
	}
}

static int read_points(struct asc_view *v)
{
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO), c2 = rd32(FFXI_MODS_ASC_CAT2);

	if (!gamewin_menu_open("menu    fp_cat  ", &held_cat))
		return 0;
	v->points = z ? rd16(z + P_POINTS) : 0;
	v->edit = can_edit();
	if (c2 && gamewin_menu_open("menu    fp_cat2 ", &held_cat2)) {
		v->kind = ASC_ENTRIES;
		v->cat_now = rd8(c2 + 0x50);
		read_entries(v, v->cat_now);
	} else {
		v->kind = ASC_CATS;
	}
	read_cats(v);
	return 1;
}
#endif

/* --- celestite --- */

/* The level and types a celestite needs; 0 while its record loads. */
static int stone_needs(unsigned int item, int *level, int *types)
{
#if defined(CELESTITE)
	uint32_t a = item, rec, p;

	rec = guest_thiscall(FFXI_MODS_BAZAAR_ITEM_RES,
			     rd32(FFXI_MODS_ITEM_RES_HOLDER), 1, &a);
	if (!rec)
		return 0;
	p = rd32(rec + REC_STONE);
	if (!p)
		return 0;
	*level = rd8(p);
	*types = rd8(p + 1);
	return 1;
#else
	(void)item;
	(void)level;
	(void)types;
	return 0;
#endif
}

static void add_stone(struct asc_view *v, int id)
{
	struct asc_stone *s = &v->owned[v->nowned++];
	int level = 0, types = 0;

	s->id = id;
	s->item = CELESTITE_ITEM + (unsigned int)id;
	s->dim = !v->edit ||
		 (stone_needs(s->item, &level, &types) &&
		  (level > level_now() || !(types >> (v->type + 1) & 1)));
}

#if defined(CELESTITE)
static uint32_t held_equip;

static int read_celestite(struct asc_view *v)
{
	uint32_t h = rd32(FFXI_MODS_ASC_EQUIP), z = rd32(FFXI_MODS_ZONE_INFO);
	uint32_t c, r;

	if (!h || !z || !gamewin_menu_open("menu    fe_equip", &held_equip))
		return 0;
	v->kind = ASC_CELESTITE;
	v->edit = can_edit();
	v->type = (int)rd32(h + EQ_TYPE) % ASC_TYPES;
	c = z + P_CELESTITE;
	r = c + C_SLOTS + C_TYPE_SIZE * (uint32_t)(v->type + 1);
	for (int s = 0; s < ASC_SLOTS; ++s) {
		v->slot_level[s] = rd8(r + (uint32_t)s);
		v->slot_id[s] = rd8(r + ASC_SLOTS + (uint32_t)s);
	}
	for (int id = 1; id < ASC_OWNED; ++id)
		if (rd8(c + (uint32_t)id / 8) >> (id % 8) & 1)
			add_stone(v, id);
	return 1;
}
#endif

/* --- reading --- */

#if defined(MAIN)
static uint32_t held_main;

static void main_dims(struct asc_view *v)
{
	uint32_t a = KI_POINTS;
	int lv = level_now() >= LEVEL_NEEDED;
	int points = lv && guest_call(FFXI_MODS_KEY_ITEM_HAS, 1, &a) & 0xff;

	a = KI_CELESTITE;
	lv = lv && guest_call(FFXI_MODS_KEY_ITEM_HAS, 1, &a) & 0xff;
	v->main_dim[0] = !points;
	for (int i = 1; i < ASC_MAIN_ROWS; ++i)
		v->main_dim[i] = !lv;
}
#endif

static void fake_read(struct asc_view *v)
{
	if (SDL_GetTicks() < fake.gone_until)
		return;
	v->edit = 1;
	v->kind = fake.kind;
	/* the last two types, as if their key item were missing */
	v->main_dim[ASC_MAIN_ROWS - 1] = v->main_dim[ASC_MAIN_ROWS - 2] = 1;
	if (fake.kind == ASC_CATS) {
		v->points = 120;
		for (int i = 0; i < 3; ++i) {
			v->cat[i].id = i + 1;
			snprintf(v->cat[i].name, ASC_NAME, "Fake category %d",
				 i + 1);
		}
		v->ncats = 3;
		if (fake.sub) {
			v->kind = ASC_ENTRIES;
			v->cat_now = fake.sub;
			for (int i = 0; i < 4; ++i) {
				struct asc_entry *e = &v->entry[i];

				e->id = 8 + i;
				e->level = i * 3;
				e->most = 9;
				e->cost = i == 2 ? 500 : 10 * (i + 1);
				e->dim = e->level >= e->most ||
					 v->points < e->cost;
				snprintf(e->name, ASC_NAME, "Fake entry %d",
					 i + 1);
			}
			v->nentries = 4;
		}
	} else if (fake.kind == ASC_CELESTITE) {
		v->type = fake.type;
		for (int s = 0; s < ASC_SLOTS; ++s) {
			v->slot_level[s] = s < 6 ? 1 + s / 2 : 0;
			v->slot_id[s] = fake.slot[fake.type][s];
		}
		for (int id = 1; id <= 8; ++id)
			add_stone(v, id);
	}
}

int asc_read(struct asc_view *v)
{
	memset(v, 0, sizeof(*v));
	if (fake_on()) {
		fake_read(v);
		return v->kind;
	}
#if defined(CELESTITE)
	if (read_celestite(v))
		return v->kind;
#endif
#if defined(POINTS)
	if (read_points(v))
		return v->kind;
#endif
#if defined(MAIN)
	if (rd32(FFXI_MODS_ASC_MAIN) &&
	    gamewin_menu_open("menu    fe_main ", &held_main)) {
		v->kind = ASC_MAIN;
		main_dims(v);
	}
#endif
	return v->kind;
}

/* --- taps --- */

void asc_main_pick(int row)
{
	fprintf(stderr, "[ascend] main row %d\n", row);
	if (fake_on()) {
		fprintf(stderr, "[ascend] fake: nothing opened\n");
		return;
	}
#if defined(MAIN)
	gamewin_menu_pick(FFXI_MODS_ASC_MAIN, row);
#endif
}

void asc_cat_pick(int id)
{
	fprintf(stderr, "[ascend] category %d\n", id);
	if (fake_on()) {
		fake.sub = id;
		return;
	}
#if defined(POINTS)
	{
		uint32_t c2 = rd32(FFXI_MODS_ASC_CAT2), a = (uint32_t)id;

		if (c2)
			guest_thiscall(FFXI_MODS_ASC_OPEN_CAT, c2, 1, &a);
	}
#endif
}

void asc_raise(const struct asc_view *v, int id)
{
	const struct asc_entry *e = NULL;

	for (int i = 0; i < v->nentries; ++i)
		if (v->entry[i].id == id)
			e = &v->entry[i];
	fprintf(stderr, "[ascend] raise %d\n", id);
	if (!e || e->dim)
		return;
	if (fake_on()) {
		fprintf(stderr,
			"[ascend] fake raise: no question, nothing sent\n");
		return;
	}
#if defined(POINTS)
	{
		uint32_t a = (uint32_t)id;

		guest_call(FFXI_MODS_ASC_RAISE, 1, &a);
	}
#endif
}

void asc_set(const struct asc_view *v, int slot, int id)
{
	if (slot < 0 || slot >= ASC_SLOTS || !v->slot_level[slot] || !v->edit)
		return;
	if (id && id == v->slot_id[slot]) {
		fprintf(stderr, "[ascend] slot %d holds %d: emptied\n", slot,
			id);
		id = 0;
	}
	fprintf(stderr, "[ascend] type %d slot %d: celestite %d\n", v->type,
		slot, id);
	if (fake_on()) {
		for (int s = 0; s < ASC_SLOTS && id; ++s)
			if (fake.slot[v->type][s] == id)
				fake.slot[v->type][s] = 0;
		fake.slot[v->type][slot] = id;
		fprintf(stderr, "[ascend] fake celestite: nothing sent\n");
		return;
	}
#if defined(CELESTITE)
	{
		uint32_t a[3] = { (uint32_t)v->type, (uint32_t)slot,
				  (uint32_t)id };
		uint32_t h = rd32(FFXI_MODS_ASC_EQUIP);

		if (h)
			guest_thiscall(FFXI_MODS_ASC_SET, h, 3, a);
	}
#endif
}

void asc_type(int type)
{
	type = (type + ASC_TYPES) % ASC_TYPES;
	fprintf(stderr, "[ascend] type %d\n", type);
	if (fake_on()) {
		fake.type = type;
		return;
	}
#if defined(CELESTITE)
	{
		uint32_t h = rd32(FFXI_MODS_ASC_EQUIP);

		if (h)
			wr32(h + EQ_TYPE, (uint32_t)type);
	}
#endif
}

void asc_back(int kind)
{
	fprintf(stderr, "[ascend] back %d\n", kind);
	if (fake_on()) {
		if (kind == ASC_ENTRIES)
			fake.sub = 0;
		else
			fake_close();
		return;
	}
	switch (kind) {
	case ASC_MAIN:
		gamewin_menu_close("menu    fe_main ");
		break;
	case ASC_CATS:
		gamewin_menu_close("menu    fp_cat  ");
		break;
	case ASC_ENTRIES:
		gamewin_menu_close("menu    fp_cat2 ");
		break;
	case ASC_CELESTITE:
		gamewin_menu_close("menu    fe_equip");
		break;
	default:
		break;
	}
}
