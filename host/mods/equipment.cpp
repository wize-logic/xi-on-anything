/*
 * Equipment: your gear and the game's equip sets, for touch.
 *
 *  - An Equip key above the macro launchers opens a sheet. On its left are
 *    the 16 slots in the game's 4x4 order, each naming its item. In the
 *    middle is what fits the slot you tapped, from your inventory and
 *    wardrobes, with the change against what you wear. On the right are
 *    the game's equip sets as chips, then your stats.
 *  - Tap an item to wear it, or Remove to empty the slot. Both go through
 *    the game's own Equip, so its checks and messages stay (blocks.c).
 *  - Tap a set to wear it. Save puts what you wear into the selected set.
 *  - Close, or a swipe right, closes it.
 *
 * Opening the game's Equipment window opens the sheet instead. Set
 * editing, Check, the automaton's gear, Monstrosity and Blue Magic stay
 * the game's.
 *
 * The game keeps no numbers for armour stats, only the item text. The
 * change shown is read from the English text, up to the first condition
 * ("Set:", "Pet:", "Latent effect:" and the like). Augments are not in it.
 *
 * Game data is read in frame() on the game thread. draw() uses only that.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "bluio.h"
#include "eqsets.h"
#include "../svc/game.h"
#include "host.h"
#include "macros.h"
#include "mods.h"
#include "pupio.h"
#include "../svc/res.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* player_t, entity_t, inventory_t, item_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_HP_MAX = 0x0,
	PL_MP_MAX = 0x4,
	PL_MAIN_JOB = 0x8,
	PL_MAIN_LEVEL = 0x9,
	PL_SUB_JOB = 0xa,
	PL_STATS = 0x10, /* i16[7], STR DEX VIT AGI INT MND CHR */
	PL_STATS_MOD = 0x1e, /* i16[7], the "+n" */
	PL_ATTACK = 0x2c,
	PL_DEFENSE = 0x2e,
	PL_RESISTS = 0x30, /* i16[8] */
	PL_SU_LEVEL = 0x4e,
	PL_ITEM_LEVEL = 0x51,
	PL_LOADED = 0x1ec, /* bit 0: the job data the wear checks need */
	ENT_RACE = 0xef,
	INV_EQUIPMENT = 0x101ec, /* 8 bytes per slot: +4 index, +5 bag */
	IT_ID = 0x0,
	IT_FLAGS = 0x8,
};

/*
 * The jobs whose extra screen pupequip and blusortw open, and the game
 * text the foot key takes for it.
 */
enum {
	JOB_BLU = 0x10,
	JOB_PUP = 0x12,
	CAT_MENU = 0xc,
	CAT_TITLES = 0xd,
	T_AUTOMATON = 0x115,
	T_BLUE_MAGIC = 0x8d,
};

enum {
	NSLOTS = 16,
	NBAGS = 9,
	MAX_CANDS = 400,
	MAX_TERMS = 24,
	MAX_SPOTS = 192,
	NSETS = EQSET_PAGES * EQSET_PER_PAGE,
};

const char *const SLOT_NAMES[NSLOTS] = {
	"Main", "Sub",	"Range", "Ammo",  "Head",  "Body",   "Hands",  "Legs",
	"Feet", "Neck", "Waist", "Ear 1", "Ear 2", "Ring 1", "Ring 2", "Back",
};

/* The game's 4x4 order, row by row (2026-12-03 0x103707e0). */
const int GRID[NSLOTS] = {
	0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8
};

/* The bags gear is worn from: inventory, then wardrobes 1-8. */
const int BAGS[NBAGS] = { 0, 8, 10, 11, 12, 13, 14, 15, 16 };

const char *bag_name(int bag)
{
	static const char *const names[NBAGS] = {
		"Inventory",  "Wardrobe",   "Wardrobe 2",
		"Wardrobe 3", "Wardrobe 4", "Wardrobe 5",
		"Wardrobe 6", "Wardrobe 7", "Wardrobe 8",
	};

	for (int i = 0; i < NBAGS; ++i)
		if (BAGS[i] == bag)
			return names[i];
	return "";
}

/* The stats read from item text. Longer keys win over their tails. */
struct StatKey {
	const char *text, *label;
	bool pct, lower_better;
};

const StatKey KEYS[] = {
	{ "DEF", "DEF", false, false },
	{ "HP", "HP", false, false },
	{ "MP", "MP", false, false },
	{ "STR", "STR", false, false },
	{ "DEX", "DEX", false, false },
	{ "VIT", "VIT", false, false },
	{ "AGI", "AGI", false, false },
	{ "INT", "INT", false, false },
	{ "MND", "MND", false, false },
	{ "CHR", "CHR", false, false },
	{ "Accuracy", "Acc.", false, false },
	{ "Attack", "Att.", false, false },
	{ "Ranged Accuracy", "R.Acc.", false, false },
	{ "Ranged Attack", "R.Att.", false, false },
	{ "Evasion", "Eva.", false, false },
	{ "Magic Evasion", "M.Eva.", false, false },
	{ "Magic Accuracy", "M.Acc.", false, false },
	{ "\"Magic Atk. Bonus\"", "M.Atk.", false, false },
	{ "\"Magic Def. Bonus\"", "M.Def.", false, false },
	{ "Haste", "Haste", true, false },
	{ "Damage taken", "DT", true, true },
	/* res_utf8 names the element glyphs of resist lines */
	{ "Fire", "Fire", false, false },
	{ "Ice", "Ice", false, false },
	{ "Wind", "Wind", false, false },
	{ "Earth", "Earth", false, false },
	{ "Lightning", "Ltng.", false, false },
	{ "Water", "Water", false, false },
	{ "Light", "Light", false, false },
	{ "Dark", "Dark", false, false },
};

enum { NKEYS = SDL_arraysize(KEYS), T_DMG = -1, T_DELAY = -2 };

struct Parsed {
	int16_t v[NKEYS];
};

/* One change: a stat key, or T_DMG / T_DELAY from a weapon's own fields. */
struct Term {
	int8_t key;
	bool plain; /* a value, not a change: shown without a sign or colour */
	int16_t val;
};

struct Diff {
	Term t[MAX_TERMS];
	int n;
};

struct Worn {
	int bag, index; /* index 0: nothing */
	uint16_t id;
	char name[48];
};

struct Cand {
	int bag, index;
	uint16_t id;
	const ResItem *r;
	bool can; /* wearable now */
	char why[40]; /* why not */
	char name[48];
	Diff diff;
};

struct EqSet {
	char name[48]; /* UTF-8 */
	bool used; /* it puts on at least one item */
};

struct Stats {
	bool on;
	int hp, mp, attack, defense, ilvl;
	int base[7], bonus[7], resist[8];
};

enum Kind {
	K_NONE,
	K_SHEET,
	K_KEY,
	K_CLOSE,
	K_SLOT,
	K_REMOVE,
	K_ITEM,
	K_SET,
	K_SAVE,
	K_JOB,
};

enum Area { A_NONE, A_LIST, A_SETS };

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

/* points */
const float MARGIN = 16, KEY = 44, HEAD_H = 34, GUTTER = 54, GAP = 6,
	    ROW_H = 70, CHIP_H = 34, STAT_H = 25, DRAG = 8, SWIPE = 60;

const ImU32 SHEET_BG = IM_COL32(17, 17, 17, 255),
	    EDGE = IM_COL32(52, 52, 52, 255), RULE = IM_COL32(42, 42, 42, 255),
	    LABEL = IM_COL32(138, 138, 138, 255),
	    SOFT = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    BLACK = IM_COL32(0, 0, 0, 255), SEL_BG = IM_COL32(42, 42, 42, 255),
	    DOWN_BG = IM_COL32(34, 34, 34, 255);

/* seconds */
const double PENDING = 1.5, REBUILD = 0.5, SET_WAIT = 1, LIST_POLL = 0.25,
	     MSG_TIME = 4;

struct St {
	bool open = false, have = false;
	int slot = 0; /* the slot picked, by slot id */
	/* the snapshot */
	Worn worn[NSLOTS];
	double pending[NSLOTS]; /* until when a change is on its way */
	Stats st;
	int level = 0, race = 0, job = 0, sub_job = 0, su_level = 0;
	/* the foot key: JOB_BLU, JOB_PUP or 0, and its label */
	int job_key = 0;
	char job_label[48];
	bool loaded = false;
	uint32_t block = 0;
	Cand cand[MAX_CANDS];
	int ncand = 0, cand_slot = -1;
	double next_rebuild = 0;
	/* sets */
	EqSet sets[NSETS];
	bool sets_read = false, sets_stale = true, list_open = false;
	int set_sel = -1, set_new = -1;
	double next_list_poll = 0, set_wait = 0;
	bool confirm = false;
	char msg[96] = "";
	double msg_until = 0;
	/* the held pointer */
	int held = -1;
	Spot press = {};
	Area area = A_NONE;
	bool dragging = false;
	float x0 = 0, y0 = 0, scroll0 = 0;
	bool sideways = false; /* the drag is a swipe across, not a scroll */
	float list_scroll = 0, set_scroll = 0;
	/* this frame's layout */
	Spot spots[MAX_SPOTS];
	int nspots = 0;
	ImVec2 list_a, list_b, sets_a, sets_b;
	float pt = 1;
	double now = 0;
} S;

double now_s(void)
{
	return (double)SDL_GetTicksNS() / 1e9;
}

void say(const char *m)
{
	snprintf(S.msg, sizeof(S.msg), "%s", m);
	S.msg_until = now_s() + MSG_TIME;
}

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

const char *job_abbr(int id)
{
	const ResJob *j = id ? res_job((uint32_t)id) : NULL;

	return j && j->abbr[lang()] ? j->abbr[lang()] : "";
}

void item_name(const ResItem *r, char *out, size_t n)
{
	int l = lang();

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

/* --- the stats in item text ---------------------------------------------- */

/* Where the item's own stats end: the first "Word:" but DEF, DMG, Delay. */
size_t own_part(const char *s)
{
	for (const char *c = strchr(s, ':'); c; c = strchr(c + 1, ':')) {
		const char *w = c;
		size_t n;

		while (w > s && isalpha((unsigned char)w[-1]))
			--w;
		n = (size_t)(c - w);
		if (!(n == 3 &&
		      (!strncmp(w, "DEF", 3) || !strncmp(w, "DMG", 3))) &&
		    !(n == 5 && !strncmp(w, "Delay", 5)))
			return (size_t)(c - s);
	}
	return strlen(s);
}

/* The best key at s[i], or -1. */
int key_at(const char *s, size_t i, size_t end, size_t *len)
{
	int best = -1;

	*len = 0;
	if (i > 0 && isalnum((unsigned char)s[i - 1]))
		return -1;
	for (int k = 0; k < NKEYS; ++k) {
		size_t n = strlen(KEYS[k].text);

		if (n > *len && i + n <= end &&
		    !strncmp(s + i, KEYS[k].text, n))
			best = k, *len = n;
	}
	return best;
}

void parse(const char *s, Parsed *out)
{
	size_t end = own_part(s), i = 0, len;

	memset(out, 0, sizeof(*out));
	while (i < end) {
		int k = key_at(s, i, end, &len), sign = 0, n = 0;
		size_t p = i + len;
		bool pct;

		if (k < 0) {
			++i;
			continue;
		}
		i = p;
		if (p < end && s[p] == ':') /* DEF:32 */
			sign = 1, ++p;
		if (p < end && s[p] == ' ')
			++p;
		if (p < end && (s[p] == '+' || s[p] == '-'))
			sign = s[p++] == '-' ? -1 : 1;
		if (!sign || p >= end || !isdigit((unsigned char)s[p]))
			continue;
		while (p < end && isdigit((unsigned char)s[p]) && n < 10000)
			n = n * 10 + (s[p++] - '0');
		pct = p < end && s[p] == '%';
		if (pct != KEYS[k].pct)
			continue;
		out->v[k] =
			(int16_t)SDL_clamp(out->v[k] + sign * n, -30000, 30000);
		i = p + pct;
	}
}

/* An item's stats, read from its English text once. */
const Parsed *parsed(const ResItem *r)
{
	static std::unordered_map<uint32_t, Parsed> cache;
	static const Parsed none = {};
	static char text[2048];

	if (!r)
		return &none;
	auto it = cache.find(r->id);
	if (it != cache.end())
		return &it->second;
	res_utf8(r->description[0], (size_t)-1, text, sizeof(text), 0);
	parse(text, &cache[r->id]);
	return &cache[r->id];
}

void add_term(Diff *d, int key, int val, bool plain)
{
	if (d->n < MAX_TERMS && (val || plain))
		d->t[d->n++] = Term{ (int8_t)key, plain, (int16_t)val };
}

void diff_of(const ResItem *c, const ResItem *w, Diff *d)
{
	const Parsed *pc = parsed(c), *pw = parsed(w);
	bool cw = c && c->kind == RES_ITEM_WEAPON;
	bool ww = w && w->kind == RES_ITEM_WEAPON;

	d->n = 0;
	/* a weapon's damage and delay are exact */
	if (cw && ww) {
		add_term(d, T_DMG, c->damage - w->damage, false);
		add_term(d, T_DELAY, c->delay - w->delay, false);
	} else if (cw) {
		add_term(d, T_DMG, c->damage, c->damage == 0);
		if (c->delay)
			add_term(d, T_DELAY, c->delay, true);
	}
	for (int k = 0; k < NKEYS; ++k)
		add_term(d, k, pc->v[k] - pw->v[k], false);
}

void term_text(const Term *t, char *out, size_t n)
{
	const char *label = t->key == T_DMG   ? "DMG" :
			    t->key == T_DELAY ? "Delay" :
						KEYS[t->key].label;
	bool pct = t->key >= 0 && KEYS[t->key].pct;

	if (t->plain)
		snprintf(out, n, "%s %d", label, t->val);
	else
		snprintf(out, n, "%s %+d%s", label, t->val, pct ? "%" : "");
}

ImU32 term_col(const Term *t)
{
	bool lower = t->key == T_DELAY ||
		     (t->key >= 0 && KEYS[t->key].lower_better);

	if (t->plain)
		return MOD_TEXT;
	return (t->val < 0) == lower ? IM_COL32(120, 220, 130, 255) :
				       IM_COL32(240, 110, 100, 255);
}

/* --- the snapshot -------------------------------------------------------- */

uint16_t item_id(int bag, int index)
{
	uint32_t it =
		index ? xi_game_container_item((uint32_t)bag, (uint32_t)index) :
			0;
	uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;

	return id == 0xffff ? 0 : id;
}

/* Returns the slots whose item changed. */
uint32_t read_worn(void)
{
	uint32_t inv = xi_game_inventory(), changed = 0;

	for (int s = 0; s < NSLOTS; ++s) {
		Worn w = {};
		uint32_t e = inv + INV_EQUIPMENT + 8 * (uint32_t)s;

		if (inv) {
			w.index = xi_game_rd8(e + 4);
			w.bag = xi_game_rd8(e + 5);
		}
		w.id = item_id(w.bag, w.index);
		if (!w.id)
			w.index = 0;
		if (w.index != S.worn[s].index || w.bag != S.worn[s].bag ||
		    w.id != S.worn[s].id || !S.have) {
			item_name(w.id ? res_item(w.id) : NULL, w.name,
				  sizeof(w.name));
			S.worn[s] = w;
			changed |= 1u << s;
		}
	}
	return changed;
}

void read_stats(void)
{
	uint32_t pl = xi_game_player();
	Stats *st = &S.st;

	st->on = pl != 0;
	if (!pl)
		return;
	st->hp = (int)xi_game_rd32(pl + PL_HP_MAX);
	st->mp = (int)xi_game_rd32(pl + PL_MP_MAX);
	for (int i = 0; i < 7; ++i) {
		st->base[i] = (int16_t)xi_game_rd16(pl + PL_STATS + 2 * i);
		st->bonus[i] = (int16_t)xi_game_rd16(pl + PL_STATS_MOD + 2 * i);
	}
	st->attack = (int16_t)xi_game_rd16(pl + PL_ATTACK);
	st->defense = (int16_t)xi_game_rd16(pl + PL_DEFENSE);
	for (int i = 0; i < 8; ++i)
		st->resist[i] = (int16_t)xi_game_rd16(pl + PL_RESISTS + 2 * i);
	st->ilvl = xi_game_rd8(pl + PL_ITEM_LEVEL);
}

void read_player(void)
{
	uint32_t pl = xi_game_player();
	int32_t pi = xi_game_player_index();
	uint32_t e = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;

	S.loaded = pl && xi_game_rd8(pl + PL_LOADED) & 1;
	S.job = pl ? xi_game_rd8(pl + PL_MAIN_JOB) : 0;
	S.sub_job = pl ? xi_game_rd8(pl + PL_SUB_JOB) : 0;
	S.su_level = pl ? xi_game_rd8(pl + PL_SU_LEVEL) : 0;
	S.race = e ? xi_game_rd8(e + ENT_RACE) : 0;
	/* the level the server set, after level sync and caps */
	S.level = mods_equip_level();
	if (S.level <= 0 && pl)
		S.level = xi_game_rd8(pl + PL_MAIN_LEVEL);
	S.block = mods_equip_block();
}

bool worn_anywhere(int bag, int index)
{
	for (int s = 0; s < NSLOTS; ++s)
		if (S.worn[s].index == index && S.worn[s].bag == bag)
			return true;
	return false;
}

/* The game's checks, as Equip makes them (2026-12-03 0x10133540). */
bool wearable(const ResItem *r, int bag, char *why, size_t n)
{
	why[0] = 0;
	if (!S.loaded)
		snprintf(why, n, "Loading");
	else if (!(r->races >> S.race & 1))
		snprintf(why, n, "Not your race");
	else if (!(r->jobs >> S.job & 1))
		snprintf(why, n, "Not your job");
	else if (r->level > S.level)
		snprintf(why, n, "Needs level %d", r->level);
	else if (r->superior_level > S.su_level)
		snprintf(why, n, "Needs Superior %d", r->superior_level);
	else if (r->slots & S.block)
		snprintf(why, n, "Can't change now");
	else if (!mods_wardrobe_open(bag))
		snprintf(why, n, "%s not usable", bag_name(bag));
	return !why[0];
}

int by_use(const void *pa, const void *pb)
{
	const Cand *a = (const Cand *)pa, *b = (const Cand *)pb;
	const Worn *w = &S.worn[S.slot];
	bool aw = a->bag == w->bag && a->index == w->index;
	bool bw = b->bag == w->bag && b->index == w->index;

	if (aw != bw)
		return aw ? -1 : 1;
	if (a->can != b->can)
		return a->can ? -1 : 1;
	if (a->r->item_level != b->r->item_level)
		return b->r->item_level - a->r->item_level;
	if (a->r->level != b->r->level)
		return b->r->level - a->r->level;
	return strcmp(a->name, b->name);
}

void build_cands(void)
{
	const Worn *w = &S.worn[S.slot];
	const ResItem *wr = w->id ? res_item(w->id) : NULL;

	S.ncand = 0;
	S.cand_slot = S.slot;
	for (int b = 0; b < NBAGS; ++b) {
		int bag = BAGS[b], cap = xi_game_container_max((uint32_t)bag);

		/* the game's own finder skips bags of 1 or less (0x101f1730) */
		if (cap <= 1)
			continue;
		for (int i = 1; i <= cap && i <= 80 && S.ncand < MAX_CANDS;
		     ++i) {
			uint32_t it = xi_game_container_item((uint32_t)bag,
							     (uint32_t)i);
			uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
			const ResItem *r;
			Cand *c = &S.cand[S.ncand];

			if (!id || id == 0xffff)
				continue;
			r = res_item(id);
			/* what the game's list counts as gear (0x10131a30) */
			if (!r || !r->level || !r->races ||
			    !(r->slots >> S.slot & 1))
				continue;
			/* worn and bazaar items carry flags (0x101f17cf) */
			if (xi_game_rd8(it + IT_FLAGS) &&
			    !worn_anywhere(bag, i))
				continue;
			c->bag = bag;
			c->index = i;
			c->id = id;
			c->r = r;
			c->can = wearable(r, bag, c->why, sizeof(c->why));
			item_name(r, c->name, sizeof(c->name));
			diff_of(r, wr, &c->diff);
			++S.ncand;
		}
	}
	qsort(S.cand, (size_t)S.ncand, sizeof(S.cand[0]), by_use);
}

void read_sets(void)
{
	static eqset page[EQSET_PER_PAGE];

	S.sets_stale = false;
	S.sets_read = macros_user_dir()[0] != 0;
	S.set_new = -1;
	for (int p = 0; p < EQSET_PAGES; ++p) {
		int have = eqsets_load(p, page);

		for (int i = 0; i < EQSET_PER_PAGE; ++i) {
			EqSet *s = &S.sets[p * EQSET_PER_PAGE + i];
			int n = p * EQSET_PER_PAGE + i;

			s->used = false;
			if (have) {
				res_utf8(page[i].name, (size_t)-1, s->name,
					 sizeof(s->name), 0);
				for (int k = 0; k < NSLOTS; ++k)
					s->used = s->used ||
						  page[i].slot[k].kind ==
							  EQSET_ITEM;
			}
			/* the game's own default name */
			if (!have || !s->name[0])
				snprintf(s->name, sizeof(s->name), "Set%03d",
					 n + 1);
			if (!s->used && S.set_new < 0)
				S.set_new = n;
		}
	}
}

/*
 * The game opens either screen for the main or the support job.
 * XI_MODS_FAKE_EQUIP_JOB=pup or blu shows that key for any job.
 */
void read_job_key(void)
{
	const char *fake = getenv("XI_MODS_FAKE_EQUIP_JOB");
	int k = 0;
	char raw[64];

	if (fake && fake[0])
		k = SDL_strcasecmp(fake, "pup") == 0 ? JOB_PUP :
		    SDL_strcasecmp(fake, "blu") == 0 ? JOB_BLU :
						       0;
	else if (S.job == JOB_PUP || S.job == JOB_BLU)
		k = S.job;
	else if (S.sub_job == JOB_PUP || S.sub_job == JOB_BLU)
		k = S.sub_job;
	if (k == S.job_key)
		return;
	S.job_key = k;
	S.job_label[0] = 0;
	if (k && mods_game_string(k == JOB_PUP ? CAT_MENU : CAT_TITLES,
				  k == JOB_PUP ? T_AUTOMATON : T_BLUE_MAGIC,
				  raw, (int)sizeof(raw)))
		res_utf8(raw, (size_t)-1, S.job_label, sizeof(S.job_label), 0);
	if (!S.job_label[0])
		S.job_key = 0;
}

void snapshot(void)
{
	uint32_t changed = read_worn();

	read_stats();
	read_player();
	read_job_key();
	S.have = true;
	for (int s = 0; s < NSLOTS; ++s)
		if (changed >> s & 1 || S.now >= S.pending[s])
			S.pending[s] = 0;
	if (S.now >= S.next_list_poll) {
		bool open = mods_eqset_list_open() != 0;

		/* the game writes its page back as its list closes */
		if (S.list_open && !open)
			S.sets_stale = true;
		S.list_open = open;
		S.next_list_poll = S.now + LIST_POLL;
	}
	if (S.sets_stale)
		read_sets();
	if (changed || S.cand_slot != S.slot || S.now >= S.next_rebuild) {
		build_cands();
		S.next_rebuild = S.now + REBUILD;
	}
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < MAX_SPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

/* A spot inside a scrolled area: only its visible part takes taps. */
void spot_in(Kind k, int i, ImVec2 a, ImVec2 b, ImVec2 ca, ImVec2 cb)
{
	a = ImVec2(SDL_max(a.x, ca.x), SDL_max(a.y, ca.y));
	b = ImVec2(SDL_min(b.x, cb.x), SDL_min(b.y, cb.y));
	if (a.x < b.x && a.y < b.y)
		spot(k, i, a, b);
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.dragging && S.press.kind == k &&
	       S.press.i == i;
}

/* Text shrunk to fit w, then clipped to it. */
void text_fit(ImDrawList *dl, bool bold, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre = false)
{
	ImFont *f = mod_font(bold);
	ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);

	if (sz.x > w && sz.x > 0) {
		size = SDL_max(size * w / sz.x, size * 0.75f);
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	}
	if (centre && sz.x < w)
		at.x += (w - sz.x) / 2;
	ImVec4 clip(at.x, at.y, at.x + w, at.y + sz.y + 2);
	dl->AddText(f, size, at, col, t, NULL, 0, &clip);
}

/* Bold uppercase, standing in for the condensed face of the design. */
void caps(const char *in, char *out, size_t n)
{
	size_t i = 0;

	for (; in[i] && i + 1 < n; ++i)
		out[i] = (char)toupper((unsigned char)in[i]);
	out[i] = 0;
}

float text_w(bool bold, float size, const char *t)
{
	return mod_font(bold)->CalcTextSizeA(size, FLT_MAX, 0, t).x;
}

/* A header label; returns its width. */
float label(ImDrawList *dl, float size, ImVec2 at, ImU32 col, const char *t)
{
	char buf[96];

	caps(t, buf, sizeof(buf));
	dl->AddText(mod_font(1), size, at, col, buf);
	return text_w(true, size, buf);
}

/* A header key: an uppercase label that takes taps. */
void head_key(ImDrawList *dl, Kind k, float right, float y, const char *t,
	      bool x_mark)
{
	char buf[32];
	float size = P(15), mw = x_mark ? P(18) : 0;
	float w = text_w(true, size, (caps(t, buf, sizeof(buf)), buf));
	ImVec2 a(right - w - mw - P(6), y - P(6)), b(right + P(4), y + P(22));
	ImU32 col = pressed(k, 0) ? WHITE : LABEL;

	dl->AddText(mod_font(1), size, ImVec2(a.x + P(6), y), col, buf);
	if (x_mark) {
		float c = P(6.5f), cx = right - c, cy = y + size / 2;

		dl->AddLine(ImVec2(cx - c, cy - c), ImVec2(cx + c, cy + c), col,
			    P(1.6f));
		dl->AddLine(ImVec2(cx - c, cy + c), ImVec2(cx + c, cy - c), col,
			    P(1.6f));
	}
	spot(k, 0, a, b);
}

/* An outlined chip, or a filled one when lit. */
void chip(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	  bool lit, bool dim)
{
	char buf[64];
	float size = P(14);

	caps(t, buf, sizeof(buf));
	dl->AddRectFilled(a, b, lit ? WHITE : pressed(k, i) ? DOWN_BG : 0);
	dl->AddRect(a, b, lit ? WHITE : dim ? EDGE : SOFT, 0, 0, P(1.5f));
	text_fit(dl, true, size,
		 ImVec2(a.x + P(10), a.y + (b.y - a.y - size) / 2),
		 b.x - a.x - P(20),
		 lit ? BLACK :
		 dim ? LABEL :
		       WHITE,
		 buf, true);
	spot(k, i, a, b);
}

float chip_w(const char *t)
{
	char buf[64];

	caps(t, buf, sizeof(buf));
	return text_w(true, P(14), buf) + P(28);
}

/* A plain outlined key, for the job's own screen. */
void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, bool dim = false, float size = 13)
{
	float pad = P(4),
	      th = mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	text_fit(dl, true, P(size),
		 ImVec2(a.x + pad, a.y + (b.y - a.y - th) / 2),
		 b.x - a.x - 2 * pad,
		 lit ? MOD_TEXT_DARK :
		 dim ? MOD_TEXT_DIM :
		       MOD_TEXT,
		 t, true);
	spot(k, i, a, b);
}

/* The change against what is worn, in one line. */
void draw_terms(ImDrawList *dl, ImVec2 at, float w, const Diff *d, float size)
{
	ImFont *f = mod_font(0);
	float x = at.x;
	char buf[32];

	for (int i = 0; i < d->n; ++i) {
		float tw;

		term_text(&d->t[i], buf, sizeof(buf));
		tw = f->CalcTextSizeA(size, FLT_MAX, 0, buf).x;
		if (x + tw > at.x + w && x > at.x)
			break;
		dl->AddText(f, size, ImVec2(x, at.y), term_col(&d->t[i]), buf);
		x += tw + P(10);
	}
}

/* The 4x4 grid: slot name at the top, the item at the bottom of each. */
void draw_slots(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float gap = P(GAP), cw = (b.x - a.x - 3 * gap) / 4;
	float ch = SDL_min(cw * 0.88f, (b.y - a.y - 3 * gap) / 4);
	float pad = P(10), name = P(15);

	for (int g = 0; g < NSLOTS; ++g) {
		int s = GRID[g];
		const Worn *w = &S.worn[s];
		ImVec2 ca(a.x + (g % 4) * (cw + gap),
			  a.y + (float)(g / 4) * (ch + gap));
		ImVec2 cb(ca.x + cw, ca.y + ch);
		bool sel = s == S.slot, blocked = S.block >> s & 1;
		const char *t = w->index ? w->name : "\xe2\x80\x94";
		ImFont *f = mod_font(0);
		float tw = cw - 2 * pad;
		float th = f->CalcTextSizeA(name, FLT_MAX, tw, t).y;
		char buf[16];

		dl->AddRectFilled(ca, cb,
				  sel		     ? SEL_BG :
				  pressed(K_SLOT, s) ? DOWN_BG :
						       0);
		dl->AddRect(ca, cb, sel ? WHITE : EDGE, 0, 0,
			    P(sel ? 2 : 1.2f));
		caps(S.pending[s] ? "..." : SLOT_NAMES[s], buf, sizeof(buf));
		/* "EAR 1": the design names both ears and rings alike */
		if (!S.pending[s] && buf[strlen(buf) - 1] >= '1' &&
		    buf[strlen(buf) - 1] <= '2')
			buf[strlen(buf) - 2] = 0;
		dl->AddText(mod_font(1), P(12), ImVec2(ca.x + pad, ca.y + pad),
			    LABEL, buf);
		th = SDL_min(th, name * 2.6f);
		ImVec4 clip(ca.x, ca.y + pad + P(16), cb.x, cb.y - P(4));
		dl->AddText(f, name, ImVec2(ca.x + pad, cb.y - pad - th),
			    blocked || !w->index ? LABEL : WHITE, t, NULL, tw,
			    &clip);
		spot(K_SLOT, s, ca, cb);
	}
}

void draw_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x, rh = P(ROW_H), gap = P(10), pad = P(16), content;

	S.list_a = a, S.list_b = b;
	content = (float)S.ncand * (rh + gap);
	S.list_scroll = SDL_clamp(S.list_scroll, 0.0f,
				  SDL_max(0.0f, content - (b.y - a.y)));
	if (!S.ncand) {
		text_fit(dl, false, P(14), ImVec2(a.x, a.y + P(8)), w, LABEL,
			 "Nothing you have fits this slot.");
		return;
	}
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.ncand; ++i) {
		const Cand *c = &S.cand[i];
		ImVec2 ra(a.x, a.y - S.list_scroll + i * (rh + gap));
		ImVec2 rb(b.x, ra.y + rh);
		bool on = S.worn[S.slot].index == c->index &&
			  S.worn[S.slot].bag == c->bag;
		char bag[32];
		float bw;

		if (rb.y < a.y || ra.y > b.y)
			continue;
		caps(on ? "Worn" : bag_name(c->bag), bag, sizeof(bag));
		bw = text_w(true, P(13), bag);
		dl->AddRectFilled(ra, rb, pressed(K_ITEM, i) ? DOWN_BG : 0);
		dl->AddRect(ra, rb, on ? WHITE : EDGE, 0, 0, P(on ? 2 : 1.2f));
		text_fit(dl, false, P(17), ImVec2(ra.x + pad, ra.y + P(13)),
			 w - 3 * pad - bw, c->can ? WHITE : LABEL, c->name);
		dl->AddText(mod_font(1), P(13),
			    ImVec2(rb.x - pad - bw, ra.y + P(15)), LABEL, bag);
		if (!c->can)
			text_fit(dl, false, P(14),
				 ImVec2(ra.x + pad, ra.y + P(41)), w - 2 * pad,
				 LABEL, c->why);
		else if (!on)
			draw_terms(dl, ImVec2(ra.x + pad, ra.y + P(41)),
				   w - 2 * pad, &c->diff, P(14));
		spot_in(K_ITEM, i, ra, rb, a, b);
	}
	dl->PopClipRect();
}

/* The middle column: the slot, how many fit, and what fits. */
void draw_middle(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Worn *w = &S.worn[S.slot];
	bool blocked = S.block >> S.slot & 1;
	char buf[64];
	int fit = 0;

	for (int i = 0; i < S.ncand; ++i)
		fit += S.cand[i].can;
	snprintf(buf, sizeof(buf), "%s \xc2\xb7 %d fit", SLOT_NAMES[S.slot],
		 fit);
	label(dl, P(15), a, WHITE, buf);
	if (w->index && !blocked)
		head_key(dl, K_REMOVE, b.x, a.y, "Remove", false);
	else
		label(dl, P(15),
		      ImVec2(b.x - text_w(true, P(15),
					  blocked ? "LOCKED" : "ALL BAGS"),
			     a.y),
		      LABEL, blocked ? "Locked" : "All bags");
	draw_list(dl, ImVec2(a.x, a.y + P(HEAD_H)), b);
}

/* Set chips, flowed into rows. Returns their bottom. */
float draw_sets(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	bool locked = S.list_open || S.now < S.set_wait;
	float ch = P(CHIP_H), gap = P(10), x, y, top = a.y + P(HEAD_H);
	float max_h = (b.y - top) * 0.42f, content;
	const char *save = S.confirm ? "Sure?" : "+ Save";

	label(dl, P(15), a, WHITE, "Sets");
	if (!S.sets_read) {
		text_fit(dl, false, P(13), ImVec2(a.x, top), b.x - a.x, LABEL,
			 "No equip sets found.");
		return top + P(24);
	}
	/* lay out once to know the height, then draw scrolled */
	x = a.x, y = 0;
	for (int i = 0; i <= NSETS; ++i) {
		float cw;

		if (i < NSETS && !S.sets[i].used && i != S.set_new)
			continue;
		cw = SDL_min(chip_w(i < NSETS ? S.sets[i].name : save),
			     b.x - a.x);
		if (x + cw > b.x && x > a.x)
			x = a.x, y += ch + gap;
		x += cw + gap;
	}
	content = y + ch;
	S.sets_a = ImVec2(a.x, top);
	S.sets_b = ImVec2(b.x, top + SDL_min(content, max_h));
	S.set_scroll =
		SDL_clamp(S.set_scroll, 0.0f, SDL_max(0.0f, content - max_h));
	dl->PushClipRect(S.sets_a, ImVec2(b.x + P(2), S.sets_b.y + P(2)), true);
	x = a.x, y = top - S.set_scroll;
	for (int i = 0; i <= NSETS; ++i) {
		const char *t = i < NSETS ? S.sets[i].name : save;
		bool is_save = i == NSETS;
		float cw;
		char buf[56];

		if (!is_save && !S.sets[i].used && i != S.set_new)
			continue;
		if (!is_save && !S.sets[i].used) {
			snprintf(buf, sizeof(buf), "+ %s", t);
			t = buf;
		}
		cw = SDL_min(chip_w(t), b.x - a.x);
		if (x + cw > b.x && x > a.x)
			x = a.x, y += ch + gap;
		ImVec2 ca(x, y), cb(x + cw, y + ch);
		if (is_save)
			chip(dl, K_SAVE, 0, ca, cb, t, false,
			     S.set_sel < 0 || S.list_open);
		else
			chip(dl, K_SET, i, ca, cb, t, i == S.set_sel,
			     locked || !S.sets[i].used);
		x += cw + gap;
	}
	dl->PopClipRect();
	/* only what shows takes taps */
	for (int i = 0; i < S.nspots; ++i) {
		Spot *sp = &S.spots[i];

		if ((sp->kind == K_SET || sp->kind == K_SAVE) &&
		    (sp->b.y <= S.sets_a.y || sp->a.y >= S.sets_b.y))
			sp->kind = K_NONE;
	}
	return S.sets_b.y;
}

void stat_row(ImDrawList *dl, ImVec2 a, float w, const char *name, int v,
	      int bonus)
{
	ImFont *f = mod_font(0);
	float size = P(15), x = a.x + w;
	char buf[24];

	dl->AddText(f, size, a, LABEL, name);
	/* below 0: no value, shown as the game does */
	if (v < 0)
		snprintf(buf, sizeof(buf), "---");
	else
		snprintf(buf, sizeof(buf), "%d", v);
	x -= f->CalcTextSizeA(size, FLT_MAX, 0, buf).x;
	dl->AddText(f, size, ImVec2(x, a.y), WHITE, buf);
	if (bonus) {
		snprintf(buf, sizeof(buf), "%+d", bonus);
		x -= f->CalcTextSizeA(P(13), FLT_MAX, 0, buf).x + P(6);
		dl->AddText(f, P(13), ImVec2(x, a.y + P(1.5f)),
			    bonus > 0 ? IM_COL32(120, 220, 130, 255) :
					IM_COL32(240, 110, 100, 255),
			    buf);
	}
	dl->AddLine(ImVec2(a.x, a.y + P(STAT_H) - P(4)),
		    ImVec2(a.x + w, a.y + P(STAT_H) - P(4)), RULE, P(1));
}

void draw_stats(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const names[7] = { "STR", "DEX", "VIT", "AGI",
					      "INT", "MND", "CHR" };
	const Stats *st = &S.st;
	float w = b.x - a.x, y = a.y + P(HEAD_H), rh = P(STAT_H);

	if (!st->on)
		return;
	label(dl, P(15), a, WHITE, "Stats");
	dl->PushClipRect(a, b, true);
	stat_row(dl, ImVec2(a.x, y), w, "HP", st->hp, 0);
	stat_row(dl, ImVec2(a.x, y += rh), w, "MP", st->mp, 0);
	stat_row(dl, ImVec2(a.x, y += rh), w, "ATT", st->attack, 0);
	stat_row(dl, ImVec2(a.x, y += rh), w, "DEF", st->defense, 0);
	for (int i = 0; i < 7; ++i)
		stat_row(dl, ImVec2(a.x, y += rh), w, names[i], st->base[i],
			 st->bonus[i]);
	stat_row(dl, ImVec2(a.x, y += rh), w, "Item level",
		 st->ilvl ? st->ilvl : -1, 0);
	dl->PopClipRect();
}

float sheet_x(void)
{
	return P(GUTTER);
}

/*
 * Three columns, as in the design: the grid, what fits the slot, then
 * sets over stats.
 */
void draw_sheet(ImDrawList *dl, float w, float h)
{
	float x0 = sheet_x(), m = P(MARGIN), top = m + P(6);
	float inner = w - x0 - 2 * m, gap = inner * 0.03f;
	float gw = inner * 0.39f, lw = inner * 0.32f;
	float gx = x0 + m, lx = gx + gw + gap, rx = lx + lw + gap, foot = h - m;
	float sets_end;
	char buf[64];

	dl->AddRectFilled(ImVec2(x0, 0), ImVec2(w, h), SHEET_BG);
	spot(K_SHEET, 0, ImVec2(x0, 0), ImVec2(w, h));

	snprintf(buf, sizeof(buf), "Wearing \xc2\xb7 %s %d", job_abbr(S.job),
		 S.level);
	label(dl, P(15), ImVec2(gx, top), WHITE, buf);
	head_key(dl, K_CLOSE, gx + gw, top, "Close", true);
	if (S.msg[0] && S.now < S.msg_until)
		text_fit(dl, false, P(13),
			 ImVec2(gx + text_w(true, P(15), buf) + P(16),
				top + P(1)),
			 gw - text_w(true, P(15), buf) - P(110), SOFT, S.msg);
	if (S.job_key) {
		foot -= P(42);
		key(dl, K_JOB, 0, ImVec2(gx, foot + P(8)),
		    ImVec2(gx + gw, h - m), S.job_label, false, false, 13);
	}
	draw_slots(dl, ImVec2(gx, top + P(HEAD_H)), ImVec2(gx + gw, foot));
	draw_middle(dl, ImVec2(lx, top), ImVec2(lx + lw, h - m));
	sets_end = draw_sets(dl, ImVec2(rx, top), ImVec2(w - m, h - m));
	draw_stats(dl, ImVec2(rx, sets_end + P(18)), ImVec2(w - m, h - m));
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[2];
	float kx, ky;
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	S.now = now_s();
	if (!xi_game_char()) {
		mods_set_hits(&MOD_EQUIP, NULL, 0);
		return;
	}
	if (S.open && S.have) {
		draw_sheet(dl, w, h);
		hits[n++] = mod_rect{ sheet_x(), 0, w - sheet_x(), h };
	}
	/* the sheet has its own Close; another mod's sheet covers the key */
	if (!mods_sheet_up()) {
		kx = mod_side_key(w, h, MOD_SIDE_EQUIP).x;
		ky = mod_side_key(w, h, MOD_SIDE_EQUIP).y;
		key(dl, K_KEY, 0, ImVec2(kx, ky),
		    ImVec2(kx + P(KEY), ky + P(KEY)), "Equip", false, false,
		    11);
		hits[n++] = mod_rect{ kx, ky, P(KEY), P(KEY) };
	}
	mods_set_hits(&MOD_EQUIP, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the sheet's background comes first. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

bool inside(ImVec2 a, ImVec2 b, float x, float y)
{
	return x >= a.x && x < b.x && y >= a.y && y < b.y;
}

void open_sheet(void)
{
	S.open = true;
	mods_sheet_claim(&MOD_EQUIP);
	S.sets_stale = true;
	S.next_rebuild = 0;
}

void put_on(const Cand *c)
{
	const Worn *w = &S.worn[S.slot];

	if (S.block >> S.slot & 1) {
		say("This slot can't change now.");
		return;
	}
	if (!c->can) {
		say(c->why);
		return;
	}
	if (w->index == c->index && w->bag == c->bag)
		return;
	if (mods_equip(S.slot, c->bag, c->index))
		S.pending[S.slot] = now_s() + PENDING;
}

void remove_worn(void)
{
	const Worn *w = &S.worn[S.slot];

	if (!w->index)
		return;
	if (S.block >> S.slot & 1) {
		say("This slot can't change now.");
		return;
	}
	if (mods_equip(S.slot, w->bag, 0))
		S.pending[S.slot] = now_s() + PENDING;
}

void pick_set(int i)
{
	if (S.list_open) {
		say("Close the game's Equip Set list first.");
		return;
	}
	S.set_sel = i;
	if (!S.sets[i].used || now_s() < S.set_wait)
		return;
	if (mods_eqset_apply(i)) {
		S.set_wait = now_s() + SET_WAIT;
		mods_recent_add(MOD_RECENT_EQSET, i, S.sets[i].name);
	} else {
		say("The game did not take that set now.");
	}
}

void save_set(void)
{
	char m[96];

	if (S.set_sel < 0 || S.list_open)
		return;
	if (mods_eqset_save(S.set_sel)) {
		snprintf(m, sizeof(m), "Saved to %s.", S.sets[S.set_sel].name);
		say(m);
	} else {
		say("Could not save the set.");
	}
	read_sets();
}

void tap(const Spot *s)
{
	bool confirm = false;

	switch (s->kind) {
	case K_KEY:
		if (S.open)
			S.open = false;
		else if (!mods_equip_open())
			open_sheet();
		break;
	case K_CLOSE:
		S.open = false;
		break;
	case K_SLOT:
		if (S.slot != s->i) {
			S.slot = s->i;
			S.list_scroll = 0;
			build_cands();
			S.next_rebuild = now_s() + REBUILD;
		}
		break;
	case K_REMOVE:
		remove_worn();
		break;
	case K_ITEM:
		if (s->i < S.ncand)
			put_on(&S.cand[s->i]);
		break;
	case K_SET:
		pick_set(s->i);
		break;
	case K_JOB:
		/* the game's own checks and refusal message apply */
		if (S.job_key == JOB_PUP ? pup_open() : blu_open())
			S.open = false;
		break;
	case K_SAVE:
		if (S.confirm)
			save_set();
		else
			confirm = S.set_sel >= 0 && !S.list_open;
		break;
	default:
		break;
	}
	S.confirm = confirm;
}

float *scroll_of(Area a)
{
	return a == A_LIST ? &S.list_scroll :
	       a == A_SETS ? &S.set_scroll :
			     NULL;
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);
		float *sc;

		if (S.held >= 0)
			return;
		S.held = id;
		S.press = s ? *s : Spot{};
		S.dragging = false;
		S.sideways = false;
		S.x0 = x;
		S.y0 = y;
		S.area = inside(S.list_a, S.list_b, x, y) ? A_LIST :
			 inside(S.sets_a, S.sets_b, x, y) ? A_SETS :
							    A_NONE;
		sc = scroll_of(S.area);
		S.scroll0 = sc ? *sc : 0;
		return;
	}
	if (id != S.held)
		return;
	if (phase == MOD_MOVE) {
		float *sc = scroll_of(S.area);

		if (!S.open)
			return;
		float dx = fabsf(x - S.x0), dy = fabsf(y - S.y0);

		if (!S.dragging && SDL_max(dx, dy) >= P(DRAG)) {
			S.dragging = true;
			S.sideways = dx > dy;
		}
		if (S.dragging && !S.sideways && sc)
			*sc = S.scroll0 - (y - S.y0);
		return;
	}
	Spot p = S.press;
	bool dragged = S.dragging;

	/* a swipe right closes the sheet */
	if (phase == MOD_UP && dragged && S.sideways && S.open &&
	    x - S.x0 > P(SWIPE)) {
		S.held = -1;
		S.press = Spot{};
		S.dragging = false;
		S.open = false;
		return;
	}

	S.held = -1;
	S.press = Spot{};
	S.dragging = false;
	if (phase == MOD_CANCEL || dragged || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (!on) {
		S.open = false;
		S.held = -1;
		S.confirm = false;
	}
}

void frame(void)
{
	S.now = now_s();
	if (mods_take_open(MOD_BLOCK_EQUIP_WINDOW) && !S.open)
		open_sheet();
	if (S.open && !mods_sheet_held(&MOD_EQUIP))
		S.open = false;
	if (!S.open)
		mods_sheet_release(&MOD_EQUIP);
	if (!xi_game_char()) {
		S.open = false;
		S.have = false;
		return;
	}
	if (S.open)
		snapshot();
}

} // namespace

extern "C" const struct mod MOD_EQUIP = {
	"equipment",
	"Equipment",
	"Your gear and equip sets, for touch. Opens in place of the game's Equipment window.",
	1u << MOD_BLOCK_EQUIP_WINDOW,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
