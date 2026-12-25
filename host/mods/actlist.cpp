/*
 * Magic and Abilities: the game's magic and ability lists as screens. See
 * actlist.hpp.
 *
 * Each list holds what the game's list holds: the spells or abilities you
 * know of its type, in the game's own order (a Manual Sort's), with the
 * ones the game has not seen yet at the end, as its list adds them. A row
 * is dim when the game's own check refuses it: the one the game's list
 * greys a row by and refuses a confirm with. Job traits are never dim.
 *
 * Cast and Use run the command the game's lists build after their target
 * cursor (/magic, /jobability, /weaponskill), with the sub-target token
 * nearest the targets the game's cursor allows (it passes the spell's or
 * ability's own). Mounts run /mount, as the mount list does. Ranged Atk.
 * runs /shoot through an enemy cursor, as abimenu's row does (0x10140d70).
 * Manual Sort and the Blue Magic list's fallback are the game's own rows.
 * Labels and help lines are the client's; the card's words are not.
 *
 * XI_MODS_FAKE_ACTS=1 fakes what a test server lacks, in this screen only:
 * recasts on a few spells and job abilities, MP one short of the dearest
 * spell, weapon skills, two mounts and pet commands with a Blood Pact
 * list. Add tpN to set TP (XI_MODS_FAKE_ACTS=tp500). The commands still go
 * out as they are.
 *
 * In Monstrosity the Abilities screen holds the monster's lists, the rows
 * of the game's "mp_mnabi". Monster Skills run /monsterskill, as the
 * game's list does (0x10226600). XI_MODS_FAKE_MONSTER=abil shows them
 * from our Abilities rows, with sample rows when the game has none.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "actlist.hpp"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "monio.h"
#include "../svc/res.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* player_t, partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_MAIN_JOB = 0x8,
	PL_MAIN_LEVEL = 0x9,
	PL_SUB_JOB = 0xa,
	PL_SUB_LEVEL = 0xb,
	PM_MP = 0x28,
	PM_TP = 0x2c,
};

enum Kind { L_SPELLS, L_ABILITIES, L_RANGED, L_MOUNTS, L_TRUST };

/*
 * type: ResSpell.type for magic (mgcmenu's rows, 2026-12-03 0x10140c40),
 * the ability list's type for abilities (abimenu's, 0x10140f60). sort:
 * the game offers Manual Sort (abisortw opens only for these).
 */
struct ListDef {
	const char *name, *help;
	int kind, type;
	bool sort;
};

/* In the order of hub.cpp's MAGIC_ROWS. */
const ListDef MAGIC[] = {
	{ "White Magic", "View list of white magic.", L_SPELLS, 1, true },
	{ "Black Magic", "View list of black magic.", L_SPELLS, 2, true },
	{ "Songs", "View list of bard songs.", L_SPELLS, 5, true },
	{ "Ninjutsu", "View list of ninjutsu.", L_SPELLS, 4, true },
	{ "Summoning", "View list of summoning magic.", L_SPELLS, 3, true },
	{ "Blue Magic",
	  "View list of blue magic. Exceeding certain values (8/16/24) allows the bestowal of Job Trait effects.",
	  L_SPELLS, 6, true },
	{ "Geomancy", "View list of geomancy.", L_SPELLS, 7, true },
	{ "Trust", "Display a list of Trust magic.", L_TRUST, 8, true },
};

/*
 * Monstrosity's lists: the rows of "mp_mnabi" (their names are the rows'
 * pictures) and their help lines (table 0xe, 704 to 706).
 */
const ListDef MONSTER[] = {
	{ "Monster Traits",
	  "View all attributes achieved so far for this monster.", L_ABILITIES,
	  4, false },
	{ "Monster Skills", "Use TP to activate Monster Skills.", L_ABILITIES,
	  0x14, false },
	{ "Monster Abilities", "Activate special abilities of current monster.",
	  L_ABILITIES, 1, false },
};

/* In the order of hub.cpp's ABILITY_ROWS. */
const ListDef ABILITIES[] = {
	{ "Job Traits", "View bonuses and other traits of current jobs.",
	  L_ABILITIES, 4, false },
	{ "Job Abil.", "Activate special abilities of current jobs.",
	  L_ABILITIES, 1, true },
	{ "Weapon Skl.",
	  "Use TP to perform special attacks associated with equipped weapon type.",
	  L_ABILITIES, 3, true },
	{ "Ranged Atk.", "Attack current target with ranged weapon.", L_RANGED,
	  0, false },
	{ "Mount", "Call forth your mount.", L_MOUNTS, 0, true },
	{ "Pet Command", "Issue command to pet monster.", L_ABILITIES, 2,
	  false },
};

enum {
	NLISTS = 8,
	MAX_ROWS = 512,
	SPELLS = 1024,
	ABILITY_IDS = 0xb00,
	MOUNTS = 64,
	TRAITS = 4,
	WEAPON_SKILLS = 3,
	MONSTER_SKILLS = 0x14,
	PET_COMMANDS = 2,
	BLUE_MAGE = 16,
	SPELL_BLUE = 6,
	/* the check's code for too little MP (0x1022e640) */
	NO_MP = 3,
	/* how often the lists and the game's checks are read again */
	READ_MS = 300,
};

/* the element in spell and ability data: fire, ice ... dark */
const ImU32 ELEMENT_INK[8] = {
	IM_COL32(224, 122, 95, 255),  IM_COL32(143, 211, 255, 255),
	IM_COL32(129, 178, 154, 255), IM_COL32(184, 160, 122, 255),
	IM_COL32(201, 160, 255, 255), IM_COL32(95, 143, 224, 255),
	IM_COL32(242, 238, 203, 255), IM_COL32(107, 95, 143, 255),
};
const char *const ELEMENT[8] = { "Fire",      "Ice",   "Wind",	"Earth",
				 "Lightning", "Water", "Light", "Dark" };

/* points */
const float TOP_H = 44, ROW_H = 44, CARD_W = 240, PAD = 8, KEY_H = 44,
	    ASK_H = 58, DOT = 10;

const ImU32 LINE = IM_COL32(42, 42, 42, 255), LIT = IM_COL32(38, 38, 38, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    FAINT = IM_COL32(102, 102, 102, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    AMBER = IM_COL32(224, 192, 96, 255),
	    NOTE_BG = IM_COL32(20, 20, 20, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255);

/* Body spot ids: kind * 10000 + a number. */
enum { B_ROW = 1, B_KEY, B_SORT, B_ASK };
enum Sort { S_AUTO, S_MANUAL, S_BLUE };

struct Row {
	uint16_t id;
	char name[48];
	const char *raw[2];
	int check; /* the game's code, 0 usable; -1 unknown */
	int recast; /* seconds */
	int cost; /* MP */
	int el; /* 0-7, -1 none */
	int folder; /* an ability list it opens, as the game's confirm does */
};

struct St {
	int screen = ACT_MAGIC;
	int list = 0;
	int last[ACT_SCREENS] = { -1, -1, -1 }; /* shown last, by screen */
	int folder = 0; /* an ability row's list shown, 0 none */
	char folder_name[48];
	int sel = -1; /* the picked row's id */
	int sel_of[ACT_SCREENS][NLISTS];
	Row rows[MAX_ROWS];
	int nrows = 0;
	int counts[ACT_SCREENS][NLISTS];
	char tags[NLISTS][16];
	const char *side[NLISTS], *side_tags[NLISTS];
	bool ask = false; /* Auto-sort's question */
	char ask_text[160];
	Uint64 read_at = 0;
	int mp = 0, tp = 0, mj = 0, ml = 0, sj = 0, sl = 0;
	MenuList list_ui;
	char crumb[96];
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

float P(float points)
{
	return menu_list_pt(&S.list_ui, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

const ListDef *defs(int screen, int *n)
{
	if (screen == ACT_MAGIC) {
		*n = (int)SDL_arraysize(MAGIC);
		return MAGIC;
	}
	if (screen == ACT_MONSTER) {
		*n = (int)SDL_arraysize(MONSTER);
		return MONSTER;
	}
	*n = (int)SDL_arraysize(ABILITIES);
	return ABILITIES;
}

const ListDef *def(void)
{
	int n;
	const ListDef *d = defs(S.screen, &n);

	return &d[SDL_clamp(S.list, 0, n - 1)];
}

/* The list's type: the folder's while one is open. */
int list_type(void)
{
	return S.folder ? S.folder : def()->type;
}

void utf8(const char *const raw[2], char *out, size_t n)
{
	int l = lang();

	out[0] = 0;
	if (raw)
		res_utf8(raw[l][0] ? raw[l] : raw[!l], (size_t)-1, out, n, 0);
}

void mmss(char *out, size_t n, int s)
{
	if (s >= 3600)
		snprintf(out, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(out, n, "%d:%02d", s / 60, s % 60);
}

/* --- XI_MODS_FAKE_ACTS ---------------------------------------------------- */

struct FakeRecast {
	int kind, id;
	Uint64 until;
};

struct Fake {
	bool on, read;
	int tp; /* -1: the real TP */
	int mp; /* -1: the real MP */
	unsigned started; /* bits by list type: recasts handed out */
	FakeRecast rc[16];
	int nrc;
} F = { false, false, -1, -1, 0, {}, 0 };

bool fake(void)
{
	const char *v, *t;

	if (!F.read) {
		F.read = true;
		v = getenv("XI_MODS_FAKE_ACTS");
		F.on = v && v[0] && strcmp(v, "0") != 0;
		t = F.on ? strstr(v, "tp") : NULL;
		if (t)
			F.tp = atoi(t + 2);
	}
	return F.on;
}

/* The monster lists' fake, XI_MODS_FAKE_MONSTER=abil. */
bool monster_fake(void)
{
	return S.screen == ACT_MONSTER && mon_abilities_fake();
}

void fake_player(void)
{
	if (!fake())
		return;
	if (F.tp >= 0)
		S.tp = F.tp;
	if (F.mp >= 0)
		S.mp = F.mp;
}

/* The first n named abilities of a type, from id `from`. */
int fake_abilities(int type, int from, int want, bool folders, uint16_t *out,
		   int cap)
{
	int n = 0;

	for (int id = from; id < ABILITY_IDS && n < want && n < cap; ++id) {
		const ResAbility *a = res_ability((uint32_t)id);

		if (a && a->type == type && !res_unnamed(a->name) &&
		    (a->menu_category != 0) == folders)
			out[n++] = (uint16_t)id;
	}
	return n;
}

/* Lists a test server leaves empty: weapon skills, mounts, pet commands. */
int fake_ids(int kind, int type, uint16_t *out, int cap)
{
	int n = 0;

	if (kind == L_MOUNTS) {
		for (int id = 0; id < MOUNTS && n < 2 && n < cap; ++id) {
			const char *m = res_string("mounts.names", (uint32_t)id,
						   RES_LANG_DEFAULT);

			if (m && m[0] && strcmp(m, "."))
				out[n++] = (uint16_t)id;
		}
		return n;
	}
	if (kind == L_ABILITIES && monster_fake())
		return fake_abilities(type, 0, 7, false, out, cap);
	if (kind != L_ABILITIES || type == TRAITS || type == 1)
		return 0;
	if (type == PET_COMMANDS) {
		n = fake_abilities(type, 0x200, 1, true, out, cap);
		return n +
		       fake_abilities(type, 0x200, 3, false, out + n, cap - n);
	}
	return fake_abilities(type, type == WEAPON_SKILLS ? 1 : 0x200, 7, false,
			      out, cap);
}

int fake_recast(int kind, int id)
{
	Uint64 now = SDL_GetTicks();

	for (int i = 0; i < F.nrc; ++i)
		if (F.rc[i].kind == kind && F.rc[i].id == id)
			return F.rc[i].until > now ?
				       (int)((F.rc[i].until - now + 999) /
					     1000) :
				       0;
	return 0;
}

/*
 * The first rows of a list go on recast, once a session: spells for 21 s,
 * 1:34 and 8:00, job abilities for 58:12, 4:51 and 1:30.
 */
void fake_start(int kind, int type)
{
	static const int SPELL_S[] = { 21, 94, 480 },
			 ABILITY_S[] = { 3492, 291, 90 };
	const int *secs = kind == L_SPELLS ? SPELL_S : ABILITY_S;
	unsigned bit = 1u << (kind == L_SPELLS ? type : 16 + type);

	if (F.started & bit || S.nrows < 3 || type > 15)
		return;
	F.started |= bit;
	for (int i = 0; i < 3 && F.nrc < (int)SDL_arraysize(F.rc); ++i)
		F.rc[F.nrc++] =
			FakeRecast{ kind, S.rows[i].id,
				    SDL_GetTicks() + (Uint64)secs[i] * 1000 };
}

/* What the game's check would say with the fakes in place. */
void fake_rows(void)
{
	int kind = def()->kind, type = list_type(), most = 0;

	if (!fake() && !monster_fake())
		return;
	if (kind == L_SPELLS || (kind == L_ABILITIES && type == 1))
		fake_start(kind, type);
	for (int i = 0; i < S.nrows; ++i)
		most = SDL_max(most, S.rows[i].cost);
	if (kind == L_SPELLS) {
		F.mp = most > 1 ? most - 1 : -1;
		fake_player();
	}
	for (int i = 0; i < S.nrows; ++i) {
		Row *r = &S.rows[i];
		int rc = fake_recast(kind, r->id);

		r->recast = SDL_max(r->recast, rc);
		if (rc > 0)
			r->check = kind == L_SPELLS ? 4 : 2;
		else if (kind == L_SPELLS && r->cost > S.mp)
			r->check = NO_MP;
		else if (kind == L_MOUNTS)
			r->check = 0;
		else if (kind == L_ABILITIES &&
			 (type == WEAPON_SKILLS || type == MONSTER_SKILLS))
			r->check = S.tp < 1000 ? 4 : 0;
		else if (kind == L_ABILITIES && type != 1 && type != TRAITS)
			r->check = 0;
		else if (monster_fake())
			r->check = 0;
	}
}

/* --- reading the game ------------------------------------------------------ */

void read_player(void)
{
	uint32_t p = xi_game_player(), m = xi_game_party_member(0);

	S.mj = p ? xi_game_rd8(p + PL_MAIN_JOB) : 0;
	S.ml = p ? xi_game_rd8(p + PL_MAIN_LEVEL) : 0;
	S.sj = p ? xi_game_rd8(p + PL_SUB_JOB) : 0;
	S.sl = p ? xi_game_rd8(p + PL_SUB_LEVEL) : 0;
	S.mp = m ? (int)xi_game_rd32(m + PM_MP) : 0;
	S.tp = m ? (int)xi_game_rd32(m + PM_TP) : 0;
	fake_player();
}

bool spell_in(uint32_t id, int type)
{
	const ResSpell *s = res_spell(id);

	return s && s->type == type && !res_unnamed(s->name) &&
	       xi_game_spell_known(id) == 1;
}

bool ability_in(uint32_t id, int type)
{
	const ResAbility *a = res_ability(id);

	return a && a->type == type && !res_unnamed(a->name) &&
	       xi_game_ability_bit(id) == 1;
}

bool mount_in(uint32_t id, uint64_t known)
{
	const char *n = res_string("mounts.names", id, RES_LANG_DEFAULT);

	return id < MOUNTS && known >> id & 1 && n && n[0] && strcmp(n, ".");
}

int by_default_order(const void *a, const void *b)
{
	const ResSpell *x = res_spell(*(const uint16_t *)a);
	const ResSpell *y = res_spell(*(const uint16_t *)b);

	return (x ? (int)x->id : 0) - (y ? (int)y->id : 0);
}

/*
 * The ids of a list in the game's order. Ids the order lacks go last in
 * id order, as the game's list adds them (0x1021fc60). Without the order,
 * spells take their default (0x1022d780) and the rest id order.
 */
int list_ids(int kind, int type, uint16_t *out, int cap)
{
	static uint16_t order[ABILITY_IDS];
	static bool seen[ABILITY_IDS];
	int all = kind == L_SPELLS ? SPELLS :
				     (kind == L_MOUNTS ? MOUNTS : ABILITY_IDS);
	int n = 0, no;
	uint64_t known = 0;

	if (kind == L_MOUNTS && !mods_mounts_known(&known))
		return fake() ? fake_ids(kind, type, out, cap) : 0;
	no = kind == L_SPELLS ? mods_spell_order(order, all) :
	     kind == L_MOUNTS ? mods_mount_order(order, all) :
				mods_ability_order(order, all);
	memset(seen, 0, sizeof(seen));
#define IN(id)                                    \
	(kind == L_SPELLS ? spell_in(id, type) :  \
	 kind == L_MOUNTS ? mount_in(id, known) : \
			    ability_in(id, type))
	for (int i = 0; i < no && n < cap; ++i) {
		uint16_t id = order[i];

		if (id < all && !seen[id] && IN(id)) {
			seen[id] = true;
			out[n++] = id;
		}
	}
	for (int id = 0; id < all && n < cap; ++id)
		if (!seen[id] && IN((uint32_t)id))
			out[n++] = (uint16_t)id;
#undef IN
	if (no < 0 && kind == L_SPELLS)
		qsort(out, (size_t)n, sizeof(out[0]), by_default_order);
	if (!n && (fake() || monster_fake()))
		n = fake_ids(kind, type, out, cap);
	return n;
}

int count_of(const ListDef *d)
{
	static uint16_t ids[MAX_ROWS];

	/* -1: no count, Trust's tag is the mod's */
	if (d->kind == L_RANGED)
		return -1;
	if (d->kind == L_TRUST && mods_blocks(MOD_BLOCK_TRUST_LIST))
		return -1;
	return list_ids(d->kind == L_TRUST ? L_SPELLS : d->kind, d->type, ids,
			MAX_ROWS);
}

void read_counts(void)
{
	for (int sc = 0; sc < 2; ++sc) {
		int n;
		const ListDef *d = defs(sc, &n);

		for (int i = 0; i < n; ++i)
			S.counts[sc][i] = count_of(&d[i]);
	}
}

/* The live recast of ability recast timer `id`, in seconds. */
int ability_recast(int id)
{
	for (uint32_t i = 0; i < 31; ++i) {
		uint32_t timer = 0, tid = 0, recast, c1;
		int32_t c2;

		if (xi_game_ability_recast(i, &timer, &tid, &recast, &c1,
					   &c2) &&
		    timer > 0 && (int)tid == id)
			return (int)(timer + 59) / 60;
	}
	return 0;
}

void read_recasts(void)
{
	int kind = def()->kind;

	for (int i = 0; i < S.nrows; ++i) {
		Row *r = &S.rows[i];

		if (kind == L_SPELLS) {
			int32_t t = xi_game_spell_recast(r->id);

			r->recast = t > 0 ? (t + 59) / 60 : 0;
		} else if (kind == L_ABILITIES && list_type() != TRAITS &&
			   list_type() != WEAPON_SKILLS) {
			const ResAbility *a = res_ability(r->id);

			r->recast = a ? ability_recast(a->recast_id) : 0;
		}
		if (fake())
			r->recast =
				SDL_max(r->recast, fake_recast(kind, r->id));
	}
}

void read_rows(void)
{
	static uint16_t ids[MAX_ROWS];
	const ListDef *d = def();
	int type = list_type();
	int n = d->kind == L_RANGED || d->kind == L_TRUST ?
			0 :
			list_ids(d->kind, type, ids, MAX_ROWS);
	uint64_t known;

	S.nrows = 0;
	mods_mounts_known(&known);
	for (int i = 0; i < n; ++i) {
		Row *r = &S.rows[S.nrows];

		memset(r, 0, sizeof(*r));
		r->id = ids[i];
		r->el = -1;
		if (d->kind == L_SPELLS) {
			const ResSpell *s = res_spell(r->id);

			r->raw[0] = s->name[0];
			r->raw[1] = s->name[1];
			r->cost = s->mp_cost;
			r->el = s->element < 8 ? s->element : -1;
			r->check = mods_spell_check(r->id);
		} else if (d->kind == L_ABILITIES) {
			const ResAbility *a = res_ability(r->id);

			r->raw[0] = a->name[0];
			r->raw[1] = a->name[1];
			r->cost = a->mp_cost;
			r->folder = a->menu_category;
			r->check = type == TRAITS ?
					   0 :
					   mods_ability_check(r->id, type);
		} else {
			r->raw[0] =
				res_string("mounts.names", r->id, RES_LANG_EN);
			r->raw[1] =
				res_string("mounts.names", r->id, RES_LANG_JA);
			if (!r->raw[1])
				r->raw[1] = r->raw[0];
			r->check = mods_mount_check(r->id);
		}
		utf8(r->raw, r->name, sizeof(r->name));
		++S.nrows;
	}
	read_recasts();
	fake_rows();
}

const Row *row_of(int id)
{
	for (int i = 0; i < S.nrows; ++i)
		if (S.rows[i].id == id)
			return &S.rows[i];
	return NULL;
}

/* The game refuses it now; with no check, what we can read stands in. */
bool refused(const Row *r)
{
	if (def()->kind == L_ABILITIES && list_type() == TRAITS)
		return false;
	if (r->check >= 0)
		return r->check != 0;
	if (r->recast > 0)
		return true;
	if (def()->kind == L_SPELLS)
		return r->cost > S.mp;
	return (list_type() == WEAPON_SKILLS ||
		list_type() == MONSTER_SKILLS) &&
	       S.tp < 1000;
}

/* --- the card's words ------------------------------------------------------ */

void targets_of(int t, char *out, size_t n)
{
	static const struct {
		int bit;
		const char *name;
	} T[] = { { 1, "Self" },   { 4, "Party" }, { 8, "Alliance" },
		  { 2, "Player" }, { 16, "NPC" },  { 32, "Enemy" } };
	size_t at = 0;

	out[0] = 0;
	for (const auto &e : T)
		if (t & e.bit && at < n)
			at += (size_t)snprintf(out + at, n - at, "%s%s",
					       at ? ", " : "", e.name);
}

const char *job_abbr(int id)
{
	const ResJob *j = id > 0 ? res_job((uint32_t)id) : NULL;

	return j && j->abbr[lang()] ? j->abbr[lang()] : "";
}

/*
 * "WHM 1 · RDM 3": the jobs that learn it, at their levels. A job in
 * job_point_mask learns it with job points instead.
 */
void levels_of(const ResSpell *s, char *out, size_t n)
{
	size_t at = 0;

	out[0] = 0;
	for (int j = 1; j < 24 && at < n; ++j)
		if (s->levels[j] > 0 && job_abbr(j)[0])
			at += (size_t)snprintf(
				out + at, n - at, "%s%s %d%s", at ? " · " : "",
				job_abbr(j), s->levels[j],
				s->job_point_mask >> j & 1 ? " JP" : "");
}

/* Why the row is dim, in what we can read: its recast, MP or TP. */
void why_of(const Row *r, char *out, size_t n)
{
	char t[24];

	out[0] = 0;
	if (!refused(r))
		return;
	if (r->recast > 0) {
		mmss(t, sizeof(t), r->recast);
		snprintf(out, n, "Recast %s", t);
	} else if (def()->kind == L_SPELLS &&
		   (r->check == NO_MP || r->cost > S.mp)) {
		snprintf(out, n, "MP %d / %d", S.mp, r->cost);
	} else if (def()->kind == L_ABILITIES && list_type() == WEAPON_SKILLS &&
		   S.tp < 1000) {
		snprintf(out, n, "TP %d / 1000", S.tp);
	}
}

/* --- acting ---------------------------------------------------------------- */

/* blusortw's Blue Magic refuses unless either job is Blue Mage (0x101e06e0). */
bool blue_mage(void)
{
	return S.mj == BLUE_MAGE || S.sj == BLUE_MAGE;
}

/*
 * The game's cursor allows the targets of the spell or ability (0x10102520,
 * 0x102258b0). Text has only the sub-target tokens' sets (0x10076ba0):
 * <stpt> 0x05, <stal> 0x0d, <stpc> 0x1d, <stnpc> 0xa0, <st> 0x7f. The
 * smallest that holds them stands in, so a spell for enemies finds no
 * friend, and fails as the game's does when no enemy is near.
 */
const char *sub_target(int targets)
{
	static const struct {
		int set;
		const char *token;
	} T[] = { { 0x05, "<stpt>" },
		  { 0x0d, "<stal>" },
		  { 0x1d, "<stpc>" },
		  { 0xa0, "<stnpc>" } };

	for (const auto &e : T)
		if (targets && !(targets & ~e.set))
			return e.token;
	return "<st>";
}

/* The command the game's list runs, through the target cursor. */
int run(const Row *r)
{
	const ListDef *d = def();
	int l = lang();
	const char *name = r->raw[l] && r->raw[l][0] ? r->raw[l] : r->raw[!l];
	char line[128];

	if (refused(r) || !name)
		return ACT_STAY;
	if (d->kind == L_ABILITIES && r->folder) {
		S.folder = r->folder;
		snprintf(S.folder_name, sizeof(S.folder_name), "%s", r->name);
		S.sel = -1;
		menu_list_rows_top(&S.list_ui);
		S.read_at = 0;
		return ACT_STAY;
	}
	if (d->kind == L_SPELLS)
		snprintf(line, sizeof(line), "/magic \"%s\" %s", name,
			 sub_target(res_spell(r->id)->targets));
	else if (d->kind == L_MOUNTS)
		snprintf(line, sizeof(line), "/mount \"%s\"", name);
	else
		snprintf(line, sizeof(line), "/%s \"%s\" %s",
			 list_type() == WEAPON_SKILLS  ? "weaponskill" :
			 list_type() == MONSTER_SKILLS ? "monsterskill" :
							 "jobability",
			 name, sub_target(res_ability(r->id)->targets));
	xi_chat_queue(1, line);
	return ACT_CLOSE;
}

/* --- drawing --------------------------------------------------------------- */

float wrapped(ImDrawList *dl, float size, ImVec2 at, float w, ImU32 col,
	      const char *t)
{
	ImFont *f = mod_font(0);

	dl->AddText(f, size, at, col, t, NULL, w);
	return f->CalcTextSizeA(size, FLT_MAX, w, t).y;
}

const char *title(void)
{
	return S.folder ? S.folder_name : def()->name;
}

float top_bar(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const ListDef *d = def();
	float y = a.y + (P(TOP_H) - text_h(15)) / 2, kw = P(104), x = b.x;
	char count[24], pool[24];
	bool spells = d->kind == L_SPELLS;

	count[0] = 0;
	if (d->kind != L_RANGED)
		snprintf(count, sizeof(count), "%d", S.nrows);
	mod_text(dl, true, P(15), ImVec2(a.x + P(PAD), y), P(170), WHITE,
		 title());
	menu_list_caps(&S.list_ui, dl, ImVec2(a.x + P(PAD) + P(174), y + P(3)),
		       P(40), DIM, count);
	/* the game's sort menus: mgcsortw, blusortw, abisortw */
	if (spells && d->type == SPELL_BLUE) {
		x -= kw + P(4);
		menu_list_body_key(&S.list_ui, dl, B_SORT * 10000 + S_BLUE, -1,
				   ImVec2(x, a.y + P(4)),
				   ImVec2(x + kw, a.y + P(TOP_H) - P(4)),
				   "Blue Magic", false, !blue_mage());
	}
	if (d->sort && !S.folder) {
		x -= kw + P(4);
		menu_list_body_key(&S.list_ui, dl, B_SORT * 10000 + S_MANUAL,
				   -1, ImVec2(x, a.y + P(4)),
				   ImVec2(x + kw, a.y + P(TOP_H) - P(4)),
				   "Manual Sort", false, !S.nrows);
	}
	if (spells) {
		x -= kw + P(4);
		menu_list_body_key(&S.list_ui, dl, B_SORT * 10000 + S_AUTO, -1,
				   ImVec2(x, a.y + P(4)),
				   ImVec2(x + kw, a.y + P(TOP_H) - P(4)),
				   "Auto-sort", S.ask, !S.nrows);
	}
	pool[0] = 0;
	if (spells)
		snprintf(pool, sizeof(pool), "MP %d", S.mp);
	else if (list_type() == WEAPON_SKILLS)
		snprintf(pool, sizeof(pool), "TP %d", S.tp);
	menu_list_caps(&S.list_ui, dl, ImVec2(x - P(84), y + P(3)), P(76), DIM,
		       pool);
	dl->AddLine(ImVec2(a.x, a.y + P(TOP_H)), ImVec2(b.x, a.y + P(TOP_H)),
		    LINE, P(1));
	return a.y + P(TOP_H);
}

/*
 * Off Blue Mage, the line the game's Blue Magic row gives instead of its
 * window (message 0x57, 0x101e07d7).
 */
float blue_bar(ImDrawList *dl, ImVec2 a, float right)
{
	static char text[200];
	char raw[200];
	float h;

	if (!text[0] && mods_game_string(7, 0x57, raw, (int)sizeof(raw)))
		res_utf8(raw, (size_t)-1, text, sizeof(text), 0);
	if (!text[0])
		return a.y;
	h = mod_font(0)
		    ->CalcTextSizeA(P(12), FLT_MAX, right - a.x - 2 * P(PAD),
				    text)
		    .y +
	    P(14);
	dl->AddRectFilled(a, ImVec2(right, a.y + h), NOTE_BG);
	wrapped(dl, P(12), ImVec2(a.x + P(PAD), a.y + P(7)),
		right - a.x - 2 * P(PAD), INK, text);
	dl->AddLine(ImVec2(a.x, a.y + h), ImVec2(right, a.y + h), LINE, P(1));
	return a.y + h;
}

/* mgcsortw's Auto-sort asks first, as the game's sortyn does. */
float ask_bar(ImDrawList *dl, ImVec2 a, float right)
{
	float h = P(ASK_H), k = P(KEY_H) - P(8), kw = P(72);
	float ky = a.y + (h - k) / 2;

	dl->AddRectFilled(a, ImVec2(right, a.y + h), NOTE_BG);
	dl->PushClipRect(a, ImVec2(right - 2 * kw - P(16), a.y + h), true);
	wrapped(dl, P(12), ImVec2(a.x + P(PAD), a.y + P(8)),
		right - a.x - 2 * kw - P(16) - 2 * P(PAD), INK, S.ask_text);
	dl->PopClipRect();
	menu_list_body_key(&S.list_ui, dl, B_ASK * 10000 + 1, -1,
			   ImVec2(right - kw - P(4), ky),
			   ImVec2(right - P(4), ky + k), "Yes", true, false);
	menu_list_body_key(&S.list_ui, dl, B_ASK * 10000, -1,
			   ImVec2(right - 2 * kw - P(8), ky),
			   ImVec2(right - kw - P(8), ky + k), "No", false,
			   false);
	dl->AddLine(ImVec2(a.x, a.y + h), ImVec2(right, a.y + h), LINE, P(1));
	return a.y + h;
}

void rows(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const ListDef *d = def();
	float scroll = menu_list_body_area(&S.list_ui, MENU_AREA_ROWS, a, b,
					   (float)S.nrows * P(ROW_H), false);
	float y = a.y - scroll, th = text_h(14);

	if (d->kind == L_RANGED) {
		wrapped(dl, P(13), ImVec2(a.x + P(PAD), a.y + P(PAD)),
			b.x - a.x - 2 * P(PAD), DIM, d->help);
		return;
	}
	if (!S.nrows) {
		mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), a.y + P(PAD)),
			 b.x - a.x, DIM, "-");
		return;
	}
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.nrows; ++i, y += P(ROW_H)) {
		const Row *r = &S.rows[i];
		ImVec2 ra(a.x, y), rb(b.x, y + P(ROW_H));
		bool lit = r->id == S.sel, off = refused(r);
		int id = B_ROW * 10000 + i;
		float x = a.x + P(10), ty = y + (P(ROW_H) - th) / 2;
		char right[24];

		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (lit || menu_list_body_pressed(&S.list_ui, id, -1))
			dl->AddRectFilled(ra, rb, lit ? LIT : MOD_KEY_BG_DOWN);
		if (lit)
			dl->AddRectFilled(ra, ImVec2(a.x + P(2), rb.y), WHITE);
		if (d->kind == L_SPELLS) {
			if (r->el >= 0)
				dl->AddCircleFilled(ImVec2(x + P(DOT) / 2,
							   y + P(ROW_H) / 2),
						    P(DOT) / 2,
						    off ? (ELEMENT_INK[r->el] &
							   0x00ffffff) |
								    0x66000000 :
							  ELEMENT_INK[r->el]);
			x += P(DOT) + P(8);
		}
		right[0] = 0;
		if (r->recast > 0)
			mmss(right, sizeof(right), r->recast);
		else if (d->kind == L_SPELLS)
			snprintf(right, sizeof(right), "%d", r->cost);
		mod_text(dl, false, P(14), ImVec2(x, ty), b.x - x - P(80),
			 off ? FAINT : WHITE, r->name);
		mod_text(dl, false, P(12),
			 ImVec2(b.x - P(74), y + (P(ROW_H) - text_h(12)) / 2),
			 P(64), r->recast > 0 ? AMBER : DIM, right);
		dl->AddLine(ImVec2(a.x, rb.y - P(1)), ImVec2(b.x, rb.y - P(1)),
			    ROW_LINE, P(1));
		menu_list_body_spot(&S.list_ui, id, -1, ra, rb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list_ui, dl, MENU_AREA_ROWS);
}

/* A label in small capitals and its value, as one line of the card. */
float field(ImDrawList *dl, float x, float y, float w, const char *label,
	    const char *value)
{
	float lw = P(64), h;

	menu_list_caps(&S.list_ui, dl, ImVec2(x, y + P(2)), lw, DIM, label);
	h = wrapped(dl, P(12), ImVec2(x + lw, y), w - lw, INK, value);
	return SDL_max(h, text_h(12)) + P(5);
}

void card(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const ListDef *d = def();
	const Row *r = row_of(S.sel);
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD), y = a.y + P(PAD);
	float k = P(KEY_H), top = b.y - P(PAD) - k;
	char t[160], desc[512], why[48];
	const char *key = "Use";
	bool off;

	dl->AddLine(ImVec2(a.x, a.y), ImVec2(a.x, b.y), LINE, P(1));
	if (d->kind == L_RANGED) {
		mod_text(dl, true, P(15), ImVec2(x, y), w, WHITE, d->name);
		y += text_h(15) + P(8);
		wrapped(dl, P(12), ImVec2(x, y), w, INK, d->help);
		menu_list_body_key(&S.list_ui, dl, B_KEY * 10000, -1,
				   ImVec2(x, top), ImVec2(x + w, top + k),
				   d->name, true, false);
		return;
	}
	if (!r) {
		mod_text(dl, false, P(13), ImVec2(x, y), w, DIM, "-");
		return;
	}
	if (d->kind == L_SPELLS && r->el >= 0) {
		dl->AddCircleFilled(ImVec2(x + P(DOT) / 2, y + text_h(15) / 2),
				    P(DOT) / 2, ELEMENT_INK[r->el]);
		mod_text(dl, true, P(15), ImVec2(x + P(DOT) + P(8), y),
			 w - P(DOT) - P(8), WHITE, r->name);
	} else {
		mod_text(dl, true, P(15), ImVec2(x, y), w, WHITE, r->name);
	}
	y += text_h(15) + P(10);
	desc[0] = 0;
	if (d->kind == L_SPELLS) {
		const ResSpell *s = res_spell(r->id);

		snprintf(t, sizeof(t), "%d", r->cost);
		y += field(dl, x, y, w, "MP", t);
		y += field(dl, x, y, w, "Element",
			   r->el >= 0 ? ELEMENT[r->el] : "-");
		targets_of(s->targets, t, sizeof(t));
		y += field(dl, x, y, w, "Target", t[0] ? t : "-");
		levels_of(s, t, sizeof(t));
		y += field(dl, x, y, w, "Level", t[0] ? t : "-");
		utf8(s->description, desc, sizeof(desc));
		key = "Cast";
	} else if (d->kind == L_ABILITIES) {
		const ResAbility *ab = res_ability(r->id);

		if (ab->mp_cost) {
			snprintf(t, sizeof(t), "%d", ab->mp_cost);
			y += field(dl, x, y, w, "MP", t);
		}
		targets_of(ab->targets, t, sizeof(t));
		if (t[0] && list_type() != TRAITS)
			y += field(dl, x, y, w, "Target", t);
		utf8(ab->description, desc, sizeof(desc));
	} else {
		const char *raw[2] = {
			res_string("mounts.descriptions", r->id, RES_LANG_EN),
			res_string("mounts.descriptions", r->id, RES_LANG_JA),
		};

		if (!raw[1])
			raw[1] = raw[0];
		if (raw[0])
			utf8(raw, desc, sizeof(desc));
		key = "Call";
	}
	y += P(4);
	why_of(r, why, sizeof(why));
	if (why[0]) {
		mod_text(dl, false, P(12), ImVec2(x, top - P(6) - text_h(12)),
			 w, AMBER, why);
		top -= text_h(12) + P(6);
	}
	dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, top - P(6)), true);
	wrapped(dl, P(12), ImVec2(x, y), w, INK, desc);
	dl->PopClipRect();
	if (d->kind == L_ABILITIES && list_type() == TRAITS)
		return;
	off = refused(r);
	menu_list_body_key(&S.list_ui, dl, B_KEY * 10000, -1,
			   ImVec2(x, b.y - P(PAD) - k),
			   ImVec2(x + w, b.y - P(PAD)), key, !off, off);
}

/* --- taps ------------------------------------------------------------------ */

int tap_sort(int v)
{
	switch (v) {
	case S_AUTO: {
		/* sortyn's question (0x1022d9a0) */
		char raw[160];

		if (mods_game_string(0xe, 0x50, raw, (int)sizeof(raw)))
			res_utf8(raw, (size_t)-1, S.ask_text,
				 sizeof(S.ask_text), 0);
		else
			snprintf(S.ask_text, sizeof(S.ask_text), "Auto-sort");
		S.ask = true;
		return ACT_STAY;
	}
	case S_MANUAL:
		return ACT_GAME;
	default:
		/* without its holder, the game's Blue Magic list has the row */
		return mods_blue_magic_set() ? ACT_CLOSE : ACT_GAME;
	}
}

int tap_body(int id)
{
	int kind = id / 10000, v = id % 10000;
	const Row *r;

	switch (kind) {
	case B_ROW:
		if (v >= 0 && v < S.nrows) {
			S.sel = S.rows[v].id;
			if (!S.folder)
				S.sel_of[S.screen][S.list] = S.sel;
		}
		return ACT_STAY;
	case B_KEY:
		if (def()->kind == L_RANGED) {
			/* abimenu's row: an enemy cursor, then /shoot */
			xi_chat_queue(1, "/shoot <stnpc>");
			return ACT_CLOSE;
		}
		r = row_of(S.sel);
		return r ? run(r) : ACT_STAY;
	case B_SORT:
		return tap_sort(v);
	case B_ASK:
		S.ask = false;
		if (v == 1 && mods_spell_autosort(def()->type))
			S.read_at = 0;
		return ACT_STAY;
	default:
		return ACT_STAY;
	}
}

void pick_list(int i)
{
	S.list = i;
	S.last[S.screen] = i;
	S.folder = 0;
	S.ask = false;
	S.sel = S.sel_of[S.screen][i];
	S.read_at = 0;
	menu_list_rows_top(&S.list_ui);
}

} // namespace

bool act_ready(void)
{
	return mods_lists_native() && xi_game_char() &&
	       xi_game_has_spell_data() && xi_game_has_ability_data();
}

void act_open(int screen, int i)
{
	static bool first = true;
	int n;
	const ListDef *d = defs(screen, &n);

	if (first) {
		for (int s = 0; s < ACT_SCREENS; ++s)
			for (int k = 0; k < NLISTS; ++k)
				S.sel_of[s][k] = -1;
		first = false;
	}
	S.screen = screen;
	read_player();
	read_counts();
	/* the list shown last, else the first that holds anything */
	if (i < 0 || i >= n)
		i = S.last[screen];
	for (int k = 0; (i < 0 || i >= n) && k < n; ++k)
		if (d[k].kind != L_TRUST && S.counts[screen][k] > 0)
			i = k;
	menu_list_reset(&S.list_ui);
	pick_list(i >= 0 && i < n ? i : 0);
	act_frame();
}

void act_close(void)
{
	S.ask = false;
	S.folder = 0;
	menu_list_reset(&S.list_ui);
}

void act_frame(void)
{
	Uint64 now = SDL_GetTicks();

	read_player();
	if (!S.read_at || now - S.read_at >= READ_MS) {
		read_counts();
		read_rows();
		S.read_at = now;
	} else {
		read_recasts();
	}
	if (!row_of(S.sel))
		S.sel = S.nrows ? S.rows[0].id : -1;
}

void act_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	int n;
	const ListDef *d = defs(S.screen, &n);
	const char *name = S.screen == ACT_MAGIC ? "Magic" : "Abilities";
	float y, cx;

	for (int i = 0; i < n; ++i) {
		int c = S.counts[S.screen][i];

		if (d[i].kind == L_RANGED)
			S.tags[i][0] = 0;
		else if (c < 0)
			snprintf(S.tags[i], sizeof(S.tags[i]), "Opens mod");
		else if (c == 0)
			snprintf(S.tags[i], sizeof(S.tags[i]), "-");
		else
			snprintf(S.tags[i], sizeof(S.tags[i]), "%d", c);
		S.side[i] = d[i].name;
		S.side_tags[i] = S.tags[i];
	}
	if (S.folder)
		snprintf(S.crumb, sizeof(S.crumb), "Menu / %s / %s / %s", name,
			 def()->name, S.folder_name);
	else
		snprintf(S.crumb, sizeof(S.crumb), "Menu / %s / %s", name,
			 def()->name);
	v.crumb = S.crumb;
	v.title = name;
	v.side_title = name;
	v.side = S.side;
	v.nside = n;
	v.side_lit = S.list;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list_ui, dl, a, b, pt, &v);
	a = S.list_ui.body_a;
	b = S.list_ui.body_b;
	cx = b.x - P(CARD_W);
	y = top_bar(dl, a, b);
	if (S.ask)
		y = ask_bar(dl, ImVec2(a.x, y), b.x);
	else if (def()->kind == L_SPELLS && def()->type == SPELL_BLUE &&
		 !blue_mage())
		y = blue_bar(dl, ImVec2(a.x, y), b.x);
	rows(dl, ImVec2(a.x, y), ImVec2(cx, b.y));
	card(dl, ImVec2(cx, y), b);
}

int act_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list_ui, id, phase, x, y, &i), r;
	int n;
	const ListDef *d = defs(S.screen, &n);

	switch (t) {
	case MENU_TAP_BACK:
		return act_escape() ? ACT_STAY : ACT_BACK;
	case MENU_TAP_CLOSE:
		return ACT_CLOSE;
	case MENU_TAP_SIDE:
		if (i < 0 || i >= n)
			return ACT_STAY;
		if (d[i].kind == L_TRUST) {
			S.list = i;
			return ACT_TRUSTS;
		}
		if (i != S.list || S.folder)
			pick_list(i);
		act_frame();
		return ACT_STAY;
	case MENU_TAP_BODY:
		r = tap_body(i);
		act_frame();
		return r;
	default:
		return ACT_STAY;
	}
}

bool act_escape(void)
{
	if (S.ask) {
		S.ask = false;
		return true;
	}
	if (S.folder) {
		S.folder = 0;
		S.sel = S.sel_of[S.screen][S.list];
		S.read_at = 0;
		menu_list_rows_top(&S.list_ui);
		act_frame();
		return true;
	}
	return false;
}

int act_screen(void)
{
	return S.screen;
}

int act_list(void)
{
	return S.list;
}
