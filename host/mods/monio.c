/*
 * Monstrosity's windows. See monio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * mp_dead's handler [0x10579410] takes (event, row) at vtable +0x18. A
 * confirm on row 1 or 2 writes the choice to +0x24, which the K.O. code
 * (0x10096d80) acts on. Its cancel does not close it.
 *
 * Customize's list is "mp_invnt" [0x10579438], the item list's class:
 * rows at [+0x38], 0x54 apart, how many at word +0x20, its source at
 * +0x58. The sources fill the rows again each frame, with their values at
 * +0x48. Only what you have unlocked is listed.
 *
 *  - Species [0x1057943c]: row 0 is the family filter, the rest 0xf000
 *    plus a species. The source's input at vtable +0x28 (list, event,
 *    row) runs a pick: outside the Feretory (0x10143070) and on the
 *    species you are (0x10143360) it buzzes; another family asks "Please
 *    note that your experience points will be reset..." on the game's yes
 *    or no; the rest, and a cancel, close the list.
 *  - Instincts [0x10579440]: rows 0 and 1 are the family and cost
 *    filters, -2 is Remove All (its yes or no is "Remove all?"), the rest
 *    0x7400 plus an instinct. 0x101431b0(slot, item) is what the slot
 *    grid "mp_cstm" [0x1057944c] runs: it stages the instinct, or takes
 *    out the one the slot holds, and refuses a second copy or more points
 *    than 0x100fdca0(level, tier) allows. 0x10143110(slot) reads a slot,
 *    0x101459a0() the points used. The grid's cancel closes the list.
 *  - Names [0x10579444]: rows 0 to 248, the words at 0x103714b8, 16 bytes
 *    each, word 0 none. "mp_mnnm" [0x10579448] keeps the part picked at
 *    byte +0x14; 0x101434d0(part, word) stages it, and its cancel closes
 *    the list.
 *
 * The family filter "mp_mntp2" writes its row, 1 to 19, or -1 for all, to
 * +0x14 of both the species and the instinct source (0x101454b0).
 *
 * The staged changes sit at 0x10579414 until mp_cstm sends them (packet
 * 0x102). Outside the Feretory it drops them. What you are is in the zone
 * object [0x104e0f48] while byte +0x40cf4 is 0x17: the name's words at
 * +0x40d14.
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
#include "mods.h"
#include "monio.h"
#include "yesnoio.h"
#include "../svc/game.h"
#include "../svc/res.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_MP_DEAD)
#define DEAD 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_MP_LIST) &&       \
	defined(FFXI_MODS_MP_SPECIES) && defined(FFXI_MODS_MP_FERETORY) && \
	defined(FFXI_MODS_MP_SPECIES_NOW)
#define SPECIES 1
#endif
#if defined(SPECIES) && defined(FFXI_MODS_MP_INSTINCTS) &&           \
	defined(FFXI_MODS_MP_GRID) && defined(FFXI_MODS_MP_EQUIP) && \
	defined(FFXI_MODS_MP_SLOT) && defined(FFXI_MODS_MP_USED) &&  \
	defined(FFXI_MODS_MP_POINTS_MAX) && defined(FFXI_MODS_MP_TIER)
#define INSTINCTS 1
#endif
#if defined(SPECIES) && defined(FFXI_MODS_MP_NAMES) &&                     \
	defined(FFXI_MODS_MP_NAMING) && defined(FFXI_MODS_MP_NAME_PICK) && \
	defined(FFXI_MODS_MP_WORDS) && defined(FFXI_MODS_ZONE_INFO)
#define NAMES 1
#endif

enum {
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	WIN_MENU = 0x8,
	L_ROWS = 0x38,
	L_COUNT = 0x20,
	L_SOURCE = 0x58,
	L_ROW_SIZE = 0x54,
	ROW_VALUE = 0x48,
	SRC_INPUT = 0x28,
	SRC_FAMILY = 0x14,
	NAMING_PART = 0x14,
	SPECIES_BASE = 0xf000,
	SPECIES_END = 0xf200,
	INSTINCT_BASE = 0x7400,
	INSTINCT_END = 0x7800,
	ROW_REMOVE_ALL = -2,
	WORDS = 249,
	WORD_SIZE = 16,
	PL_MAIN_LEVEL = 0x9,
	Z_JOB = 0x40cf4,
	Z_WORDS = 0x40d14,
	JOB_MONSTER = 0x17,
	CAT_HELP = 0xe,
	CAT_LABEL = 9,
	H_RESET_ASK = 709, /* the experience points question */
	L_REMOVE_ALL_ASK = 257, /* "Remove all?" */
	FAKE_SPECIES = 12,
	FAKE_INSTINCTS = 30,
	FAKE_MOST = 30,
	FAKE_GONE_MS = 5000,
	INSTINCT_SPECIES = 0x300, /* below: three per species, by its family */
	FAMILY_OTHER = 19,
	COST_UNLOADED = 0xff,
};

static struct {
	int read, kind, abil, menu;
	Uint64 gone_until; /* a pick or cancel closed the fake window */
	int asked; /* a yes/no is up */
	int family;
	unsigned int slot[MON_SLOTS];
	int part, words[MON_PARTS];
} fake = { .family = -1, .words = { 1, 2 } };

static int want_abilities;

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_MONSTER");

		fake.read = 1;
		if (v) {
			fake.kind = !strcmp(v, "dead") ? MON_DEAD :
				    !strcmp(v, "cust") ? MON_SPECIES :
				    !strcmp(v, "inst") ? MON_INSTINCTS :
				    !strcmp(v, "name") ? MON_NAME :
							 MON_NONE;
			fake.menu = !strcmp(v, "menu");
			fake.abil = fake.menu || !strcmp(v, "abil");
		}
	}
	return fake.kind != MON_NONE;
}

/* As the game's window closes: menu's opens again from our Equipment. */
static void fake_close(void)
{
	if (fake.menu)
		fake.kind = MON_NONE;
	else
		fake.gone_until = SDL_GetTicks() + FAKE_GONE_MS;
}

static int res_cost(unsigned int item)
{
	const ResItem *r = res_item(item);

	return r ? r->instinct_cost : 0;
}

static int fake_used(void)
{
	int used = 0;

	for (int s = 0; s < MON_SLOTS; ++s)
		used += fake.slot[s] ? res_cost(fake.slot[s]) : 0;
	return used;
}

static int in_slots(const unsigned int *slot, unsigned int item)
{
	for (int s = 0; s < MON_SLOTS; ++s)
		if (slot[s] == item)
			return 1;
	return 0;
}

/* A species' or an instinct's family, as the game's filter reads it. */
static int family_of(unsigned int item)
{
#if defined(FFXI_MODS_MP_FAMILIES)
	unsigned int n;

	if (item >= SPECIES_BASE)
		return rd8(FFXI_MODS_MP_FAMILIES + (item - SPECIES_BASE));
	n = item - INSTINCT_BASE;
	if (n < INSTINCT_SPECIES)
		return rd8(FFXI_MODS_MP_FAMILIES + n / 3);
	return FAMILY_OTHER;
#else
	(void)item;
	return -1;
#endif
}

/* The data files hold unused records named "." with cost 0xff. */
static int unused(const ResItem *r)
{
	return !r || (r->name[0][0] == '.' && !r->name[0][1]) ||
	       !r->name[0][0] || r->instinct_cost == COST_UNLOADED;
}

static void fake_rows(struct mon_view *v, unsigned int from, unsigned int to,
		      int most)
{
	for (unsigned int id = from; id < to && v->n < most; ++id) {
		struct mon_row *r = &v->row[v->n];

		if (unused(res_item(id)))
			continue;
		if (fake.family >= 0 && family_of(id) != fake.family)
			continue;
		r->index = v->n + 1;
		r->item = id;
		++v->n;
	}
}

static void fake_read(struct mon_view *v)
{
	if (SDL_GetTicks() < fake.gone_until)
		return;
	v->kind = fake.kind;
	v->feretory = 1;
	v->family = fake.family;
	v->remove_all = -1;
	if (fake.kind == MON_SPECIES) {
		fake_rows(v, SPECIES_BASE + 1, SPECIES_END, FAKE_SPECIES);
		if (v->n) {
			v->row[0].now = 1;
			v->row[0].dim = 1;
		}
	} else if (fake.kind == MON_INSTINCTS) {
		v->remove_all = 0;
		fake_rows(v, INSTINCT_BASE, INSTINCT_END, FAKE_INSTINCTS);
		memcpy(v->slot, fake.slot, sizeof(v->slot));
		v->used = fake_used();
		v->most = FAKE_MOST;
		for (int i = 0; i < v->n; ++i) {
			v->row[i].cost = res_cost(v->row[i].item);
			v->row[i].now = in_slots(v->slot, v->row[i].item);
		}
	} else if (fake.kind == MON_NAME) {
		v->part = fake.part;
		memcpy(v->words, fake.words, sizeof(v->words));
		for (int i = 0; i < WORDS; ++i) {
			v->row[v->n].index = i;
			v->row[v->n].word = i;
			v->row[v->n].now = i == v->words[v->part];
			++v->n;
		}
	}
}

#if defined(DEAD)
static uint32_t held_dead;

static void read_dead(struct mon_view *v)
{
	uint32_t h = rd32(FFXI_MODS_MP_DEAD);

	if (h && gamewin_menu_open("menu    mp_dead ", &held_dead))
		v->kind = MON_DEAD;
}
#endif

#if defined(SPECIES)
static uint32_t held_list;

/* Customize's list while it shows the source at [at]. */
static uint32_t list_of(uint32_t at)
{
	uint32_t l = rd32(FFXI_MODS_MP_LIST), src = rd32(at);

	if (!l || !src || !rd32(l + WIN_MENU) || rd32(l + L_SOURCE) != src ||
	    !gamewin_menu_open("menu    mp_invnt", &held_list))
		return 0;
	return l;
}

static void list_input(uint32_t at, int event, int index)
{
	uint32_t l = list_of(at), src = rd32(at);
	uint32_t a[3] = { l, (uint32_t)event, (uint32_t)index };

	if (l && src)
		guest_thiscall(rd32(rd32(src) + SRC_INPUT), src, 3, a);
}

/* Calls each(v, i, value) on every row of the list. */
static void each_row(uint32_t l, struct mon_view *v,
		     void (*each)(struct mon_view *, int, int32_t))
{
	uint32_t rows = rd32(l + L_ROWS);
	int n = (int16_t)rd16(l + L_COUNT);

	for (int i = 0; rows && i < n && v->n < MON_ROWS; ++i)
		each(v, i,
		     (int32_t)rd32(rows + (uint32_t)i * L_ROW_SIZE +
				   ROW_VALUE));
}

static unsigned int species_now;

static void species_row(struct mon_view *v, int i, int32_t val)
{
	struct mon_row *r = &v->row[v->n];

	if (val < SPECIES_BASE || val >= SPECIES_END)
		return;
	r->index = i;
	r->item = (unsigned int)val;
	r->now = r->item == species_now;
	r->dim = !v->feretory || r->now;
	++v->n;
}

static int read_species(struct mon_view *v)
{
	uint32_t l = list_of(FFXI_MODS_MP_SPECIES);

	if (!l)
		return 0;
	v->kind = MON_SPECIES;
	v->family = (int32_t)rd32(rd32(FFXI_MODS_MP_SPECIES) + SRC_FAMILY);
	species_now = guest_call(FFXI_MODS_MP_SPECIES_NOW, 0, NULL);
	each_row(l, v, species_row);
	return 1;
}
#endif

#if defined(INSTINCTS)
static void instinct_row(struct mon_view *v, int i, int32_t val)
{
	struct mon_row *r = &v->row[v->n];

	if (val == ROW_REMOVE_ALL)
		v->remove_all = i;
	if (val < INSTINCT_BASE || val >= INSTINCT_END)
		return;
	r->index = i;
	r->item = (unsigned int)val;
	r->cost = res_cost(r->item);
	r->now = in_slots(v->slot, r->item);
	r->dim = !v->feretory;
	++v->n;
}

static int read_instincts(struct mon_view *v)
{
	uint32_t l = list_of(FFXI_MODS_MP_INSTINCTS), p = xi_game_player();
	uint32_t a[2];

	if (!l)
		return 0;
	v->kind = MON_INSTINCTS;
	v->family = (int32_t)rd32(rd32(FFXI_MODS_MP_INSTINCTS) + SRC_FAMILY);
	for (int s = 0; s < MON_SLOTS; ++s) {
		uint32_t n;

		a[0] = (uint32_t)s;
		n = guest_call(FFXI_MODS_MP_SLOT, 1, a) & 0xffff;
		v->slot[s] = n ? INSTINCT_BASE + n : 0;
	}
	v->used = (int)guest_call(FFXI_MODS_MP_USED, 0, NULL);
	a[0] = p ? xi_game_rd8(p + PL_MAIN_LEVEL) : 0;
	a[1] = guest_call(FFXI_MODS_MP_TIER, 0, NULL) & 0xff;
	v->most = (int)(guest_call(FFXI_MODS_MP_POINTS_MAX, 2, a) & 0xffff);
	each_row(l, v, instinct_row);
	return 1;
}
#endif

#if defined(NAMES)
static void name_row(struct mon_view *v, int i, int32_t val)
{
	struct mon_row *r = &v->row[v->n];

	if (val < 0 || val >= WORDS)
		return;
	r->index = i;
	r->word = val;
	r->now = val == v->words[v->part];
	r->dim = !v->feretory;
	++v->n;
}

static int read_names(struct mon_view *v)
{
	uint32_t l = list_of(FFXI_MODS_MP_NAMES), m = rd32(FFXI_MODS_MP_NAMING);
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO);

	if (!l || !m)
		return 0;
	v->kind = MON_NAME;
	v->part = rd8(m + NAMING_PART) ? 1 : 0;
	for (int p = 0; z && rd8(z + Z_JOB) == JOB_MONSTER && p < MON_PARTS;
	     ++p)
		v->words[p] = rd8(z + Z_WORDS + (uint32_t)p);
	each_row(l, v, name_row);
	return 1;
}
#endif

int mon_read(struct mon_view *v)
{
	memset(v, 0, sizeof(*v));
	v->family = -1;
	v->remove_all = -1;
	if (fake_on()) {
		fake_read(v);
		return v->kind;
	}
#if defined(DEAD)
	read_dead(v);
	if (v->kind)
		return v->kind;
#endif
#if defined(SPECIES)
	v->feretory = guest_call(FFXI_MODS_MP_FERETORY, 0, NULL) & 0xff;
	if (read_species(v))
		return v->kind;
#endif
#if defined(INSTINCTS)
	if (read_instincts(v))
		return v->kind;
#endif
#if defined(NAMES)
	read_names(v);
#endif
	return v->kind;
}

void mon_dead_pick(int row)
{
	fprintf(stderr, "[monster] K.O. row %d\n", row);
	if (fake_on()) {
		fprintf(stderr, "[monster] fake K.O.: nothing sent\n");
		fake_close();
		return;
	}
#if defined(DEAD)
	if (row == MON_RETRY || row == MON_END)
		gamewin_menu_pick(FFXI_MODS_MP_DEAD, row);
#endif
}

static void fake_answer(int yes)
{
	fprintf(stderr, "[monster] fake answer: %s, nothing sent\n",
		yes ? "yes" : "no");
	fake.asked = 0;
	if (yes && fake.kind == MON_INSTINCTS)
		memset(fake.slot, 0, sizeof(fake.slot));
	else if (yes)
		fake_close();
}

void mon_species_pick(int index)
{
	fprintf(stderr, "[monster] species row %d\n", index);
	if (fake_on()) {
		if (fake.asked)
			return;
		/* every other sample stands for another family */
		if (index % 2 == 0) {
			fake.asked = 1;
			yn_fake_ask(CAT_HELP, H_RESET_ASK, fake_answer);
			return;
		}
		fprintf(stderr, "[monster] fake species: nothing sent\n");
		fake_close();
		return;
	}
#if defined(SPECIES)
	list_input(FFXI_MODS_MP_SPECIES, EV_CONFIRM, index);
#else
	(void)index;
#endif
}

void mon_family(int family)
{
	fprintf(stderr, "[monster] family %d\n", family);
	if (fake_on()) {
		fake.family = family;
		return;
	}
#if defined(SPECIES)
	{
		uint32_t s = rd32(FFXI_MODS_MP_SPECIES);

		if (s)
			wr32(s + SRC_FAMILY, (uint32_t)family);
	}
#endif
#if defined(INSTINCTS)
	{
		uint32_t s = rd32(FFXI_MODS_MP_INSTINCTS);

		if (s)
			wr32(s + SRC_FAMILY, (uint32_t)family);
	}
#endif
}

/* 0x101431b0's rules, for the fake. */
static int fake_set(int slot, unsigned int item)
{
	unsigned int was = fake.slot[slot];

	if (was == item) {
		fake.slot[slot] = 0;
		return 1;
	}
	if (in_slots(fake.slot, item))
		return 0;
	fake.slot[slot] = item;
	if (fake_used() > FAKE_MOST) {
		fake.slot[slot] = was;
		return 0;
	}
	return 1;
}

int mon_instinct_set(int slot, unsigned int item)
{
	int ok = 0;

	if (slot < 0 || slot >= MON_SLOTS)
		return 0;
	if (fake_on()) {
		ok = fake_set(slot, item);
		fprintf(stderr,
			"[monster] fake instinct 0x%x slot %d: %s, nothing sent\n",
			item, slot, ok ? "taken" : "refused");
		return ok;
	}
#if defined(INSTINCTS)
	{
		uint32_t a[2] = { (uint32_t)slot, item };

		ok = guest_call(FFXI_MODS_MP_EQUIP, 2, a) & 0xff;
	}
#endif
	fprintf(stderr, "[monster] instinct 0x%x slot %d: %s\n", item, slot,
		ok ? "staged" : "refused");
	return ok;
}

void mon_instinct_remove_all(const struct mon_view *v)
{
	fprintf(stderr, "[monster] remove all\n");
	if (fake_on()) {
		if (!fake.asked) {
			fake.asked = 1;
			yn_fake_ask(CAT_LABEL, L_REMOVE_ALL_ASK, fake_answer);
		}
		return;
	}
#if defined(INSTINCTS)
	if (v->remove_all >= 0)
		list_input(FFXI_MODS_MP_INSTINCTS, EV_CONFIRM, v->remove_all);
#else
	(void)v;
#endif
}

void mon_name_part(int part)
{
	fprintf(stderr, "[monster] name part %d\n", part);
	if (fake_on()) {
		fake.part = part;
		return;
	}
#if defined(NAMES)
	{
		uint32_t m = rd32(FFXI_MODS_MP_NAMING);

		if (m)
			wr8(m + NAMING_PART, (uint8_t)part);
	}
#endif
}

void mon_name_pick(int word)
{
	fprintf(stderr, "[monster] name word %d\n", word);
	if (fake_on()) {
		fake.words[fake.part] = word;
		fprintf(stderr, "[monster] fake name: nothing sent\n");
		return;
	}
#if defined(NAMES)
	{
		uint32_t m = rd32(FFXI_MODS_MP_NAMING);
		uint32_t a[2] = { m ? rd8(m + NAMING_PART) : 0,
				  (uint32_t)word };

		if (m)
			guest_call(FFXI_MODS_MP_NAME_PICK, 2, a);
	}
#endif
}

void mon_word(int n, char *out, unsigned int cap)
{
	unsigned int k = 0;

	if (cap)
		out[0] = 0;
#if defined(FFXI_MODS_MP_WORDS)
	if (n < 0 || n >= WORDS)
		return;
	for (; k + 1 < cap && k < WORD_SIZE; ++k) {
		out[k] = (char)rd8(FFXI_MODS_MP_WORDS +
				   (uint32_t)n * WORD_SIZE + k);
		if (!out[k])
			break;
	}
	if (cap)
		out[k < cap ? k : cap - 1] = 0;
#else
	(void)n;
	(void)k;
#endif
}

void mon_cancel(int kind)
{
	fprintf(stderr, "[monster] cancel %d\n", kind);
	if (fake_on()) {
		fake_close();
		return;
	}
#if defined(SPECIES)
	if (kind == MON_SPECIES)
		list_input(FFXI_MODS_MP_SPECIES, EV_CANCEL, 0);
#endif
#if defined(INSTINCTS)
	if (kind == MON_INSTINCTS)
		gamewin_menu_cancel(FFXI_MODS_MP_GRID);
#endif
#if defined(NAMES)
	if (kind == MON_NAME)
		gamewin_menu_cancel(FFXI_MODS_MP_NAMING);
#endif
}

int mon_active(void)
{
	fake_on();
	if (fake.menu)
		return 1;
#if defined(FFXI_MODS_MONSTROSITY)
	return guest_call(FFXI_MODS_MONSTROSITY, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

int mon_menu_fake(void)
{
	fake_on();
	return fake.menu;
}

int mon_customize_fake(void)
{
	fake_on();
	if (!fake.menu)
		return 0;
	fprintf(stderr, "[monster] fake Customization: species list\n");
	fake.kind = MON_SPECIES;
	fake.gone_until = 0;
	return 1;
}

int mon_abilities_ask(void)
{
	if (!mods_lists_native() || !xi_game_char() ||
	    !xi_game_has_spell_data() || !xi_game_has_ability_data())
		return 0;
	fprintf(stderr, "[monster] abilities: ours\n");
	want_abilities = 1;
	return 1;
}

int mon_take_abilities(void)
{
	int r = want_abilities;

	want_abilities = 0;
	return r;
}

int mon_abilities_fake(void)
{
	fake_on();
	return fake.abil;
}
