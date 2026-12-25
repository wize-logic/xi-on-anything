/*
 * Linkshell: the game's Linkshell menu as a screen. See lspage.hpp.
 *
 * The left lists every linkshell item you carry, as the game's list does:
 * the inventory, then the satchel, sack and case. The game opens one
 * window by the item:
 *  - worn: Link List, Equip and, for a shell or sack, Create Pearl. Equip
 *    on a worn item takes it off.
 *  - not worn: Set as No. 1, Set as No. 2 and Drop (link13). A broken one
 *    has only Drop.
 *  - a new shell: Name Link and Drop, only while slot 1 is free.
 *  - nothing for an item of a group you wear, or with no data.
 * The rows here follow that, with the game's labels and help lines, and
 * run the same packets: 0xc4 to wear, take off and name, 0xc3 for a pearl,
 * the item drop, and 0x77 and 0x71 on a member.
 *
 * Link List asks the server as the game's row does. The answer fills the
 * game's search store and its hidden list windows; this screen reads the
 * store. The keys on a member are the game's for your rank and theirs.
 *
 * The game asks before Drop and Kick and before taking a worn slot, in
 * its own words. It does not ask before To Sack and To Pearl: this screen
 * does, in ours. Name Link's letter keys and the R, G, B labels are ours.
 *
 * XI_MODS_FAKE_LS=1 shows sample items and members, for testing alone.
 * Its rows change only the sample; nothing is sent. Tell still fills the
 * input line.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "lspage.hpp"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum Cmd { C_NAME, C_DROP, C_LIST, C_EQUIP, C_PEARL, C_SET1, C_SET2 };

/* A row: its label, what it does, and its help line (table 0xe). */
struct Row {
	const char *label;
	int cmd, help;
};

/* The windows' rows, top to bottom (ROM/119/51.DAT). */
const Row LINK1[] = { { "Name Link", C_NAME, 283 }, { "Drop", C_DROP, 284 } };
/* link2 for a shell and link3 for a sack have the same rows */
const Row LINK2[] = {
	{ "Link List", C_LIST, 292 },
	{ "Equip", C_EQUIP, 290 },
	{ "Create Pearl", C_PEARL, 293 },
};
const Row LINK4[] = { { "Link List", C_LIST, 292 }, { "Equip", C_EQUIP, 290 } };
const Row LINK13[] = {
	{ "Set as No. 1", C_SET1, 1 },
	{ "Set as No. 2", C_SET2, 1 },
	{ "Drop", C_DROP, 284 },
};

struct Menu {
	const Row *rows;
	int n;
};

/* The member windows' keys (link7-10) and their help lines. */
enum MKey { M_TELL, M_SACK, M_PEARL, M_KICK };
const Row MKEYS[] = {
	{ "Tell", M_TELL, 285 },
	{ "To Sack", M_SACK, 295 },
	{ "To Pearl", M_PEARL, 297 },
	{ "Kick", M_KICK, 296 },
};

/* Name Link (link11): the name, the color and its OK and Cancel. */
enum {
	HELP_NAME = 286,
	HELP_COLOR = 287,
	HELP_NAME_OK = 288,
	HELP_NAME_CANCEL = 289,
	HELP_PICK = 294, /* "Select a linkshell item." */
};

/* link5 with nothing to list: table 7. */
enum {
	EMPTY_BAGS = 104, /* "No linkshell items in inventory." */
	EMPTY_WORN = 113, /* "No linkshell items equipped." */
};

/* The game's questions: table 9, and 0xa for Kick. */
enum {
	Q_SWITCH = 7, /* "Switch to this linkshell group?" */
	Q_DROP = 8,
	Q_GETTING = 6, /* "Now obtaining information from server." */
	Q_DROP_SHELL = 0x157,
	Q_DROP_SHELL2 = 0x158,
	Q_KICK = 0x36,
};

enum { NITEMS = 48, NMEM = 128, NHELP = 24, NAME_MAX = 19 };

/* points */
const float PAD = 10, MEM_H = 44, KEY_H = 44, GAP = 6, FOOT_H = 56,
	    LETTER_H = 40, SWATCH = 14;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    LIT = IM_COL32(38, 38, 38, 255), FIELD = IM_COL32(16, 16, 16, 255),
	    EDGE = IM_COL32(107, 107, 107, 255);

/* Body spot ids: kind * 1000 + a number. */
/* A question's keys have their own kind: a press on the key under them
 * must not answer it. */
enum { B_CMD = 1, B_MEM, B_KEY, B_LETTER, B_RGB, B_ASK };

enum Act {
	A_NONE,
	A_NO,
	A_YES,
	A_ASK, /* Link List: asks the server */
	A_OFF,
	A_PEARL,
	A_SET1,
	A_SET2,
	A_DROP,
	A_DROP2, /* a shell's second question */
	A_TELL,
	A_SACK,
	A_TOPEARL,
	A_KICK,
	A_OK,
	A_CANCEL,
};

struct Key {
	const char *label;
	int act;
	bool lit, off;
};

struct Ask {
	int act = A_NONE; /* what yes does */
	char q[200];
};

struct Fake {
	bool on;
	struct mod_ls_item it[NITEMS];
	int n;
	struct mod_ls_member m[NMEM];
	int nm;
};

struct Naming {
	bool on;
	char name[NAME_MAX + 1];
	bool upper;
	int rgb[3];
};

struct St {
	struct mod_ls_item it[NITEMS];
	int n = 0, sel = 0, row = 0;
	struct mod_ls_member m[NMEM];
	int nm = 0, pick = 0;
	/* the Link List shown: its slot and group, or 0 */
	int list_slot = 0;
	uint32_t list_group = 0;
	bool asking, saw_busy;
	int wait = 0;
	int my_rank = 0; /* your item's kind in the listed group */
	uint32_t self = 0;
	int zone = 0;
	Ask ask;
	Naming nm_;
	Fake fake;
	MenuList list;
	const char *side[NITEMS];
	const char *side_tags[NITEMS];
	char side_text[NITEMS][24];
	char crumb[96];
	struct {
		int id;
		char text[200];
	} help[NHELP];
	int nhelp = 0;
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

/* A help line from table 0xe, read once. */
const char *help(int id)
{
	char raw[200];

	for (int i = 0; i < S.nhelp; ++i)
		if (S.help[i].id == id)
			return S.help[i].text;
	if (S.nhelp >= NHELP)
		return "";
	S.help[S.nhelp].id = id;
	S.help[S.nhelp].text[0] = 0;
	if (mods_game_string(0xe, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, S.help[S.nhelp].text,
			 sizeof(S.help[0].text), 0);
	return S.help[S.nhelp++].text;
}

/*
 * A game string, with name in place of its one name code (0xfa '@', the
 * code, then its length and that many bytes).
 */
bool game_question(int cat, int id, const char *name, char *out, size_t n)
{
	char raw[200], filled[240];
	size_t o = 0;

	if (!mods_game_string(cat, id, raw, sizeof(raw)))
		return false;
	for (size_t i = 0; raw[i] && o + 1 < sizeof(filled);) {
		unsigned char c = (unsigned char)raw[i];
		size_t len = strlen(raw + i);

		if (name && c == 0xfa && len > 3 && raw[i + 1] == '@' &&
		    (size_t)(unsigned char)raw[i + 3] + 3 <= len) {
			o += (size_t)snprintf(filled + o, sizeof(filled) - o,
					      "%s", name);
			o = SDL_min(o, sizeof(filled) - 1);
			i += 3 + (unsigned char)raw[i + 3];
			name = NULL;
			continue;
		}
		filled[o++] = raw[i++];
	}
	filled[o] = 0;
	res_utf8(filled, (size_t)-1, out, n, 0);
	return out[0] != 0;
}

bool fake(void)
{
	return S.fake.on;
}

void fake_note(const char *what, const char *name)
{
	fprintf(stderr, "[ls] fake: %s%s%s\n", what, name ? " " : "",
		name ? name : "");
}

const struct mod_ls_item *item(void)
{
	return S.n ? &S.it[S.sel] : NULL;
}

/* The window the game opens for the item (0x101e5e40). */
Menu menu(void)
{
	const struct mod_ls_item *it = item();
	uint32_t g;
	int k;

	if (!it)
		return Menu{ NULL, 0 };
	if (it->slot) {
		if (it->kind == MOD_LS_SHELL || it->kind == MOD_LS_SACK)
			return Menu{ LINK2, (int)SDL_arraysize(LINK2) };
		if (it->kind == MOD_LS_PEARL)
			return Menu{ LINK4, (int)SDL_arraysize(LINK4) };
		return Menu{ NULL, 0 };
	}
	if (it->kind == MOD_LS_NONE || it->twin)
		return Menu{ NULL, 0 };
	if (it->kind == MOD_LS_NEW) {
		bool taken = fake() ? false : mods_ls_worn(1, &g, &k) != 0;

		for (int i = 0; fake() && i < S.n; ++i)
			taken = taken || S.it[i].slot == 1;
		return taken ? Menu{ NULL, 0 } :
			       Menu{ LINK1, (int)SDL_arraysize(LINK1) };
	}
	return Menu{ LINK13, (int)SDL_arraysize(LINK13) };
}

int cmd(void)
{
	Menu m = menu();

	return m.n ? m.rows[SDL_clamp(S.row, 0, m.n - 1)].cmd : -1;
}

/* link13 greys its Set rows for a broken item (0x101e7660). */
bool row_grey(int c)
{
	const struct mod_ls_item *it = item();

	return it && it->kind == MOD_LS_BROKEN && (c == C_SET1 || c == C_SET2);
}

/* The first row the game does not grey, where its cursor starts. */
int first_row(void)
{
	Menu m = menu();

	for (int i = 0; i < m.n; ++i)
		if (!row_grey(m.rows[i].cmd))
			return i;
	return 0;
}

const char *kind_name(const struct mod_ls_item *it)
{
	const ResItem *r = res_item(it->item);

	if (!r)
		return "";
	return r->name[lang()][0] ? r->name[lang()] : r->name[!lang()];
}

/* The item's label on the left: its group's name, else the item's. */
const char *item_label(int i, char *out, size_t n)
{
	const struct mod_ls_item *it = &S.it[i];

	if (it->name[0])
		res_utf8(it->name, (size_t)-1, out, n, 0);
	else
		snprintf(out, n, "%s", kind_name(it));
	return out;
}

/* --- XI_MODS_FAKE_LS ------------------------------------------------------- */

void fake_item(int i, uint16_t id, int kind, int slot, uint32_t group, int r,
	       int g, int b, const char *name)
{
	struct mod_ls_item *it = &S.fake.it[i];

	memset(it, 0, sizeof(*it));
	it->bag = 0;
	it->index = 10 + i;
	it->item = id;
	it->kind = kind;
	it->slot = slot;
	it->group = group;
	it->rgb[0] = (uint8_t)r;
	it->rgb[1] = (uint8_t)g;
	it->rgb[2] = (uint8_t)b;
	snprintf(it->name, sizeof(it->name), "%s", name);
}

void fake_twins(void)
{
	Fake *f = &S.fake;

	for (int i = 0; i < f->n; ++i) {
		f->it[i].twin = 0;
		for (int j = 0; j < f->n && !f->it[i].slot; ++j)
			if (f->it[j].slot && f->it[j].group == f->it[i].group &&
			    f->it[i].kind != MOD_LS_NEW)
				f->it[i].twin = 1;
	}
}

void fake_init(void)
{
	static const char *const NAMES[] = { "Aldwyn", "Corvina", "Hjalmar",
					     "Ysolde", "Tamsin",  "Oskar",
					     "Brenna", "Edric" };
	static const int RANK[] = { 1, 2, 3, 3, 2, 3, 3, 3 };
	const char *v = getenv("XI_MODS_FAKE_LS");
	Fake *f = &S.fake;

	f->on = v && v[0] && strcmp(v, "0") != 0;
	if (!f->on)
		return;
	/* the item ids of Linkshell, Pearlsack and Linkpearl */
	fake_item(0, 513, MOD_LS_SHELL, 1, 1, 6, 12, 15, "Wayfarers");
	fake_item(1, 515, MOD_LS_SACK, 0, 1, 6, 12, 15, "Wayfarers");
	fake_item(2, 514, MOD_LS_PEARL, 2, 2, 15, 11, 3, "GildedAnchor");
	fake_item(3, 514, MOD_LS_PEARL, 0, 3, 7, 14, 6, "MossyLantern");
	fake_item(4, 513, MOD_LS_NEW, 0, 4, 0, 0, 0, "");
	fake_item(5, 514, MOD_LS_BROKEN, 0, 5, 9, 9, 9, "");
	f->n = 6;
	fake_twins();
	f->nm = (int)SDL_arraysize(NAMES);
	for (int i = 0; i < f->nm; ++i) {
		struct mod_ls_member *m = &f->m[i];

		snprintf(m->name, sizeof(m->name), "%s", NAMES[i]);
		m->rank = RANK[i];
		m->id = 0x1000 + (uint32_t)i;
		/* one away, and one wearing the group second */
		m->zone = i == 3 ? 243 : 0;
		m->first = i != 7;
	}
}

/* --- reading ------------------------------------------------------------- */

void read_items(void)
{
	char was[24] = "";
	int bag = -1, index = -1;

	if (S.n) {
		snprintf(was, sizeof(was), "%s", S.it[S.sel].name);
		bag = S.it[S.sel].bag;
		index = S.it[S.sel].index;
	}
	if (fake()) {
		memcpy(S.it, S.fake.it, sizeof(S.it));
		S.n = S.fake.n;
	} else {
		S.n = SDL_max(mods_ls_items(S.it, NITEMS), 0);
	}
	/* keep the pick on the same item as the list changes */
	for (int i = 0; i < S.n; ++i)
		if (S.it[i].bag == bag && S.it[i].index == index) {
			bool moved = i != S.sel || strcmp(S.it[i].name, was);

			S.sel = i;
			if (moved)
				S.row = first_row();
			return;
		}
	if (S.sel >= S.n)
		S.sel = SDL_max(S.n - 1, 0);
	S.row = first_row();
}

/* Your item's kind in a group you wear, as the member windows use it. */
int my_rank(int slot)
{
	uint32_t g;
	int k;

	if (fake()) {
		for (int i = 0; i < S.n; ++i)
			if (S.it[i].slot == slot)
				return S.it[i].kind;
		return 0;
	}
	return mods_ls_worn(slot, &g, &k) ? k : 0;
}

void read_now(void)
{
	uint32_t p = xi_game_party_member(0);

	read_items();
	S.self = fake() ? 0x1000 : mods_own_id();
	S.zone = p ? xi_game_rd16(p + 0x32) : 0;
	/* a list for a group no longer worn there is gone */
	if (S.list_slot) {
		const struct mod_ls_item *it = item();

		if (!it || it->slot != S.list_slot ||
		    it->group != S.list_group) {
			S.list_slot = 0;
			S.nm = 0;
		}
	}
	S.my_rank = S.list_slot ? my_rank(S.list_slot) : 0;
	if (S.pick >= S.nm)
		S.pick = SDL_max(S.nm - 1, 0);
}

/* Link List: the answer comes as a search's does. */
void ask_members(void)
{
	const struct mod_ls_item *it = item();

	if (!it || !it->slot)
		return;
	S.list_slot = it->slot;
	S.list_group = it->group;
	S.pick = 0;
	if (fake()) {
		memcpy(S.m, S.fake.m, sizeof(S.m));
		S.nm = S.fake.nm;
		return;
	}
	S.nm = 0;
	mods_ls_hide(1);
	if (!mods_ls_ask_members(it->slot)) {
		mods_ls_hide(0);
		return;
	}
	S.asking = true;
	S.saw_busy = false;
	S.wait = 300;
}

void follow_members(void)
{
	bool busy;

	if (!S.asking)
		return;
	busy = mods_search_busy() != 0;
	if (busy)
		S.saw_busy = true;
	if ((S.saw_busy && !busy) || --S.wait <= 0) {
		S.nm = mods_ls_members(S.list_slot, S.m, NMEM);
		mods_ls_hide(0);
		S.asking = false;
		S.pick = 0;
	}
}

/* Stops a Link List still on its way: its windows close. */
void drop_members(void)
{
	if (S.asking) {
		mods_ls_members(S.list_slot, S.m, 0);
		mods_ls_hide(0);
		S.asking = false;
	}
}

/* --- the member keys ------------------------------------------------------ */

/*
 * The member window for your rank and theirs (0x101e63e0): a shell holder
 * gets To Sack on a pearl, To Pearl on a sack. A sack holder gets Kick.
 */
int member_keys(int *out)
{
	const struct mod_ls_member *m = &S.m[S.pick];
	int n = 0;

	out[n++] = M_TELL;
	if (S.my_rank == MOD_LS_SHELL && m->rank == MOD_LS_PEARL) {
		out[n++] = M_SACK;
		out[n++] = M_KICK;
	} else if (S.my_rank == MOD_LS_SHELL && m->rank == MOD_LS_SACK) {
		out[n++] = M_PEARL;
		out[n++] = M_KICK;
	} else if (S.my_rank == MOD_LS_SACK) {
		out[n++] = M_KICK;
	}
	return n;
}

/*
 * The game greys them (0x101e7e50, 0x101e7f70): only from slot 1; never
 * on a shell holder, one of your own rank or yourself; a rank only in the
 * member's first linkshell.
 */
bool member_key_off(int k)
{
	const struct mod_ls_member *m = &S.m[S.pick];

	if (k == M_TELL)
		return false;
	if (S.list_slot != 1)
		return true;
	if (k == M_KICK)
		return m->rank == MOD_LS_SHELL || m->rank == S.my_rank ||
		       m->id == S.self;
	return !m->first;
}

/* --- what the rows do ----------------------------------------------------- */

void ask(int act, const char *q)
{
	S.ask.act = act;
	snprintf(S.ask.q, sizeof(S.ask.q), "%s", q);
}

bool ask_game(int act, int cat, int id, const char *name)
{
	if (!game_question(cat, id, name, S.ask.q, sizeof(S.ask.q)))
		return false;
	S.ask.act = act;
	return true;
}

/* The keys under the content: a question's, Name Link's, or the row's. */
int keys(Key *out)
{
	const struct mod_ls_item *it = item();
	int c = cmd(), n = 0, mk[4], nk;

	if (S.ask.act != A_NONE) {
		out[n++] = Key{ "No", A_NO, false, false };
		out[n++] = Key{ "Yes", A_YES, true, false };
		return n;
	}
	if (!it || c < 0)
		return 0;
	switch (c) {
	case C_NAME:
		if (!S.nm_.on) {
			out[n++] = Key{ "Name Link", A_OK, true, false };
			break;
		}
		out[n++] = Key{ "Cancel", A_CANCEL, false, false };
		out[n++] = Key{ "OK", A_OK, true, !S.nm_.name[0] };
		break;
	case C_DROP:
		out[n++] = Key{ "Drop", A_DROP, true, false };
		break;
	case C_LIST:
		if (S.list_slot != it->slot || !S.nm) {
			out[n++] = Key{ "Link List", A_ASK, true, S.asking };
			break;
		}
		nk = member_keys(mk);
		for (int i = 0; i < nk; ++i)
			out[n++] = Key{ MKEYS[mk[i]].label,
					mk[i] == M_TELL	 ? A_TELL :
					mk[i] == M_SACK	 ? A_SACK :
					mk[i] == M_PEARL ? A_TOPEARL :
							   A_KICK,
					i == 0, member_key_off(mk[i]) };
		break;
	case C_EQUIP:
		/* on a worn item the game's Equip takes it off */
		out[n++] = Key{ "Equip", A_OFF, true, false };
		break;
	case C_PEARL:
		out[n++] = Key{ "Create Pearl", A_PEARL, true, false };
		break;
	case C_SET1:
		out[n++] = Key{ "Set as No. 1", A_SET1, true, row_grey(c) };
		break;
	case C_SET2:
		out[n++] = Key{ "Set as No. 2", A_SET2, true, row_grey(c) };
		break;
	default:
		break;
	}
	return n;
}

void fake_wear(int slot)
{
	Fake *f = &S.fake;

	for (int i = 0; i < f->n; ++i)
		if (f->it[i].slot == slot)
			f->it[i].slot = 0;
	f->it[S.sel].slot = slot;
	fake_twins();
}

void fake_remove(int i)
{
	Fake *f = &S.fake;

	memmove(&f->it[i], &f->it[i + 1],
		(size_t)(f->n - i - 1) * sizeof(f->it[0]));
	--f->n;
	fake_twins();
}

/* What Yes does, or a key that needs no question. */
void run(int act)
{
	const struct mod_ls_item *it = item();
	const char *name = S.nm ? S.m[S.pick].name : "";
	struct mod_ls_member *m = S.nm ? &S.m[S.pick] : NULL;
	char q[200];

	if (!it)
		return;
	switch (act) {
	case A_OFF:
		if (fake()) {
			S.fake.it[S.sel].slot = 0;
			fake_twins();
		} else {
			mods_ls_equip(it, it->slot, 0);
		}
		break;
	case A_SET1:
	case A_SET2:
		if (fake())
			fake_wear(act == A_SET1 ? 1 : 2);
		else
			mods_ls_equip(it, act == A_SET1 ? 1 : 2, 1);
		break;
	case A_PEARL:
		if (fake()) {
			if (S.fake.n < NITEMS) {
				S.fake.it[S.fake.n] = *it;
				S.fake.it[S.fake.n].kind = MOD_LS_PEARL;
				S.fake.it[S.fake.n].item = 514;
				S.fake.it[S.fake.n].slot = 0;
				S.fake.it[S.fake.n].index = 30 + S.fake.n;
				++S.fake.n;
				fake_twins();
			}
		} else {
			mods_ls_pearl(it->slot);
		}
		break;
	case A_DROP:
		/* a shell asks twice: its pearls break with it */
		if (it->kind == MOD_LS_SHELL &&
		    ask_game(A_DROP2, 9, Q_DROP_SHELL2, NULL))
			break;
		/* fall through */
	case A_DROP2:
		if (fake())
			fake_remove(S.sel);
		else
			mods_item_drop(it->bag, it->index, 1);
		break;
	case A_SACK:
	case A_TOPEARL:
		if (!m)
			break;
		if (fake())
			m->rank = act == A_SACK ? MOD_LS_SACK : MOD_LS_PEARL;
		else
			mods_ls_rank(name, act == A_SACK ? MOD_LS_SACK :
							   MOD_LS_PEARL);
		break;
	case A_KICK:
		if (!m)
			break;
		if (fake()) {
			fake_note("kick", name);
			memmove(m, m + 1,
				(size_t)(S.nm - S.pick - 1) * sizeof(*m));
			--S.nm;
		} else {
			mods_ls_kick(name);
		}
		break;
	case A_OK:
		if (fake()) {
			S.fake.it[S.sel].kind = MOD_LS_SHELL;
			snprintf(S.fake.it[S.sel].name,
				 sizeof(S.fake.it[0].name), "%s", S.nm_.name);
			for (int i = 0; i < 3; ++i)
				S.fake.it[S.sel].rgb[i] = (uint8_t)S.nm_.rgb[i];
			fake_wear(1);
		} else {
			mods_ls_name(it, S.nm_.name, S.nm_.rgb[0], S.nm_.rgb[1],
				     S.nm_.rgb[2]);
		}
		S.nm_.on = false;
		break;
	default:
		break;
	}
	if (fake() && act != A_KICK) {
		snprintf(q, sizeof(q), "act %d", act);
		fake_note(q, m ? name : NULL);
	}
}

void open_naming(void)
{
	const struct mod_ls_item *it = item();
	bool any = it && (it->rgb[0] || it->rgb[1] || it->rgb[2]);

	S.nm_.on = true;
	S.nm_.name[0] = 0;
	S.nm_.upper = true;
	for (int i = 0; i < 3; ++i)
		S.nm_.rgb[i] = any ? it->rgb[i] : 15;
}

void tap_key(int k)
{
	Key ks[4];
	int n = keys(ks), a;
	const struct mod_ls_item *it = item();
	uint32_t g;
	int kind;
	char q[200], line[48];

	if (k < 0 || k >= n || ks[k].off || !it)
		return;
	a = ks[k].act;
	switch (a) {
	case A_NO:
		S.ask.act = A_NONE;
		return;
	case A_YES:
		a = S.ask.act;
		S.ask.act = A_NONE;
		run(a);
		return;
	case A_ASK:
		ask_members();
		return;
	case A_TELL:
		snprintf(line, sizeof(line), "/tell %s ", S.m[S.pick].name);
		if (fake())
			fake_note(line, NULL);
		mods_chat_open(line);
		return;
	case A_SET1:
	case A_SET2:
		/* taking a worn slot: the game asks first (0x101e7430) */
		if (fake() ?
			    (a == A_SET1 ? my_rank(1) : my_rank(2)) != 0 :
			    mods_ls_worn(a == A_SET1 ? 1 : 2, &g, &kind) != 0) {
			if (ask_game(a, 9, Q_SWITCH, NULL))
				return;
		}
		run(a);
		return;
	case A_DROP:
		if (!ask_game(A_DROP, 9,
			      it->kind == MOD_LS_SHELL ? Q_DROP_SHELL : Q_DROP,
			      NULL)) {
			item_label(S.sel, line, sizeof(line));
			snprintf(q, sizeof(q),
				 "Drop %s? It cannot be recovered.", line);
			ask(A_DROP, q);
		}
		return;
	case A_KICK:
		if (!ask_game(a, 0xa, Q_KICK, S.m[S.pick].name)) {
			snprintf(q, sizeof(q), "Kick %s from the linkshell?",
				 S.m[S.pick].name);
			ask(a, q);
		}
		return;
	case A_SACK:
		snprintf(q, sizeof(q), "Make %s a sack holder?",
			 S.m[S.pick].name);
		ask(a, q);
		return;
	case A_TOPEARL:
		snprintf(q, sizeof(q), "Return %s to a pearl?",
			 S.m[S.pick].name);
		ask(a, q);
		return;
	case A_OK:
		if (!S.nm_.on) {
			open_naming();
			return;
		}
		run(A_OK);
		return;
	case A_CANCEL:
		S.nm_.on = false;
		return;
	default:
		run(a);
		return;
	}
}

/* Name Link's letters: A-Z, then the case and Delete. */
enum { LETTERS = 26, L_CASE = 26, L_DEL = 27, NLETTER = 28, PER_ROW = 7 };

void tap_letter(int i)
{
	Naming *nm = &S.nm_;
	size_t n = strlen(nm->name);

	if (i == L_CASE) {
		nm->upper = !nm->upper;
	} else if (i == L_DEL) {
		if (n)
			nm->name[n - 1] = 0;
		nm->upper = n <= 1;
	} else if (i >= 0 && i < LETTERS && n < NAME_MAX) {
		nm->name[n] = (char)((nm->upper ? 'A' : 'a') + i);
		nm->name[n + 1] = 0;
		nm->upper = false;
	}
}

void tap_rgb(int i)
{
	int c = i / 2;

	if (c < 0 || c > 2)
		return;
	S.nm_.rgb[c] = SDL_clamp(S.nm_.rgb[c] + (i % 2 ? 1 : -1), 0, 15);
}

/* --- drawing ------------------------------------------------------------- */

ImU32 rgb(const uint8_t *c)
{
	return IM_COL32(c[0] * 17, c[1] * 17, c[2] * 17, 255);
}

/* The item: its color, name and kind; then the window's rows as keys. */
float top_bar(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const struct mod_ls_item *it = item();
	Menu m = menu();
	float x = a.x + P(PAD), y = a.y + P(8), w = b.x - a.x - 2 * P(PAD);
	float kw;
	char label[48];
	const char *t;
	int c = cmd();

	if (!it)
		return a.y;
	dl->AddRectFilled(ImVec2(x, y + P(2)),
			  ImVec2(x + P(SWATCH), y + P(2) + P(SWATCH)),
			  rgb(it->rgb));
	item_label(S.sel, label, sizeof(label));
	mod_text(dl, true, P(15), ImVec2(x + P(SWATCH) + P(8), y),
		 w - P(SWATCH) - P(8), WHITE, label);
	y += text_h(15) + P(2);
	snprintf(label, sizeof(label), "%s%s", kind_name(it),
		 it->slot == 1 ? "  LS" :
		 it->slot == 2 ? "  LS2" :
				 "");
	mod_text(dl, false, P(12), ImVec2(x, y), w, DIM, label);
	y += text_h(12) + P(8);
	if (!m.n) {
		dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
		return y;
	}
	kw = SDL_min(P(150), (w - (float)(m.n - 1) * P(GAP)) / (float)m.n);
	for (int i = 0; i < m.n; ++i) {
		float kx = x + (float)i * (kw + P(GAP));

		menu_list_body_key(&S.list, dl, B_CMD * 1000 + i, -1,
				   ImVec2(kx, y), ImVec2(kx + kw, y + P(KEY_H)),
				   m.rows[i].label, i == S.row,
				   row_grey(m.rows[i].cmd));
	}
	y += P(KEY_H) + P(8);
	t = help(m.rows[SDL_clamp(S.row, 0, m.n - 1)].help);
	if (c == C_NAME && S.nm_.on)
		t = help(HELP_NAME);
	dl->AddText(mod_font(0), P(12), ImVec2(x, y), DIM, t, NULL, w);
	y += mod_font(0)->CalcTextSizeA(P(12), FLT_MAX, w, t).y + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

const char *rank_name(int rank)
{
	return rank == MOD_LS_SHELL ? "Shell" :
	       rank == MOD_LS_SACK  ? "Sack" :
	       rank == MOD_LS_PEARL ? "Pearl" :
				      "";
}

void member(ImDrawList *dl, int i, ImVec2 a, ImVec2 b)
{
	const struct mod_ls_member *m = &S.m[i];
	bool lit = i == S.pick;
	float x = a.x + P(PAD), cy = (a.y + b.y) / 2, rw = P(60), zw = P(150);
	float nw = b.x - x - rw - zw - 3 * P(8);
	const ResZone *z;

	if (lit || menu_list_body_pressed(&S.list, B_MEM * 1000 + i, -1))
		dl->AddRectFilled(a, b, lit ? LIT : MOD_KEY_BG_DOWN);
	if (lit)
		dl->AddLine(ImVec2(a.x + P(1), a.y), ImVec2(a.x + P(1), b.y),
			    WHITE, P(2));
	dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y), ROW_LINE, P(1));
	mod_text(dl, true, P(13), ImVec2(x, cy - text_h(13) / 2), nw, WHITE,
		 m->name);
	x += nw + P(8);
	mod_text(dl, false, P(12), ImVec2(x, cy - text_h(12) / 2), rw, INK,
		 rank_name(m->rank));
	x += rw + P(8);
	/* the zone, for a member somewhere else, as the game's list shows */
	z = m->zone && m->zone != S.zone ? res_zone((uint32_t)m->zone) : NULL;
	if (z && z->name[lang()])
		mod_text(dl, false, P(11), ImVec2(x, cy - text_h(11) / 2), zw,
			 DIM, z->name[lang()]);
}

void members(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll;
	char t[200];

	if (S.asking) {
		if (!game_question(9, Q_GETTING, NULL, t, sizeof(t)))
			t[0] = 0;
		dl->AddText(mod_font(0), P(12),
			    ImVec2(a.x + P(PAD), a.y + P(PAD)), DIM, t);
		return;
	}
	scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
				     (float)S.nm * P(MEM_H), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.nm; ++i) {
		ImVec2 ra(a.x, a.y + (float)i * P(MEM_H) - scroll);
		ImVec2 rb(b.x, ra.y + P(MEM_H));

		if (rb.y < a.y || ra.y > b.y)
			continue;
		member(dl, i, ra, rb);
		menu_list_body_spot(&S.list, B_MEM * 1000 + i, -1, ra, rb,
				    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* Name Link: the name and its letters on the left, R, G, B on the right. */
void naming(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const RGB[] = { "R", "G", "B" };
	static char letters[NLETTER][4];
	Naming *nm = &S.nm_;
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - a.x - 2 * P(PAD);
	float lw = SDL_min(P(420), w * 0.62f), kw, cx, rw;
	uint8_t c[3];
	char v[8];

	for (int i = 0; i < LETTERS; ++i)
		snprintf(letters[i], sizeof(letters[i]), "%c",
			 (nm->upper ? 'A' : 'a') + i);
	snprintf(letters[L_CASE], sizeof(letters[0]), "%s",
		 nm->upper ? "a" : "A");
	snprintf(letters[L_DEL], sizeof(letters[0]), "Del");
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + lw, y + P(KEY_H)), FIELD);
	dl->AddRect(ImVec2(x, y), ImVec2(x + lw, y + P(KEY_H)), EDGE, 0, 0,
		    P(1));
	mod_text(dl, true, P(15),
		 ImVec2(x + P(10), y + (P(KEY_H) - text_h(15)) / 2), lw - P(20),
		 WHITE, nm->name);
	y += P(KEY_H) + P(GAP);
	kw = (lw - (PER_ROW - 1) * P(GAP)) / PER_ROW;
	for (int i = 0; i < NLETTER; ++i) {
		float kx = x + (float)(i % PER_ROW) * (kw + P(GAP));
		float ky = y + (float)(i / PER_ROW) * (P(LETTER_H) + P(GAP));

		menu_list_body_key(&S.list, dl, B_LETTER * 1000 + i, -1,
				   ImVec2(kx, ky),
				   ImVec2(kx + kw, ky + P(LETTER_H)),
				   letters[i], false,
				   i < LETTERS && strlen(nm->name) >= NAME_MAX);
	}
	/* the color: - and + on each of R, G, B */
	cx = x + lw + P(16);
	rw = b.x - P(PAD) - cx;
	y = a.y + P(PAD);
	for (int i = 0; i < 3; ++i) {
		float ry = y + (float)i * (P(KEY_H) + P(GAP));
		float kx = cx + P(24);

		mod_text(dl, true, P(13),
			 ImVec2(cx, ry + (P(KEY_H) - text_h(13)) / 2), P(20),
			 INK, RGB[i]);
		menu_list_body_key(&S.list, dl, B_RGB * 1000 + i * 2, -1,
				   ImVec2(kx, ry),
				   ImVec2(kx + P(KEY_H), ry + P(KEY_H)), "-",
				   false, nm->rgb[i] <= 0);
		snprintf(v, sizeof(v), "%d", nm->rgb[i]);
		mod_text(dl, true, P(13),
			 ImVec2(kx + P(KEY_H),
				ry + (P(KEY_H) - text_h(13)) / 2),
			 P(36), WHITE, v, true);
		menu_list_body_key(&S.list, dl, B_RGB * 1000 + i * 2 + 1, -1,
				   ImVec2(kx + P(KEY_H) + P(36), ry),
				   ImVec2(kx + 2 * P(KEY_H) + P(36),
					  ry + P(KEY_H)),
				   "+", false, nm->rgb[i] >= 15);
	}
	y += 3 * (P(KEY_H) + P(GAP));
	for (int i = 0; i < 3; ++i)
		c[i] = (uint8_t)nm->rgb[i];
	dl->AddRectFilled(ImVec2(cx, y),
			  ImVec2(cx + SDL_max(rw, P(40)), y + P(KEY_H)),
			  rgb(c));
	y += P(KEY_H) + P(GAP);
	dl->AddText(mod_font(0), P(12), ImVec2(cx, y), DIM, help(HELP_COLOR),
		    NULL, rw);
}

/* The question or the picked member, then the keys. */
void footer(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	Key ks[4];
	int n = keys(ks), c = cmd();
	float x = b.x - P(PAD), y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	const char *t = "";

	dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, a.y), LINE, P(1));
	for (int i = n - 1; i >= 0; --i) {
		float w = SDL_max(P(88),
				  mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0,
							     ks[i].label)
						  .x +
					  P(28));

		menu_list_body_key(
			&S.list, dl,
			(S.ask.act != A_NONE ? B_ASK : B_KEY) * 1000 + i, -1,
			ImVec2(x - w, y), ImVec2(x, y + P(KEY_H)), ks[i].label,
			ks[i].lit, ks[i].off);
		x -= w + P(GAP);
	}
	if (S.ask.act != A_NONE)
		t = S.ask.q;
	else if (c == C_LIST && S.nm && S.list_slot == item()->slot)
		t = S.m[S.pick].name;
	else if (c == C_NAME && S.nm_.on)
		t = help(HELP_NAME_OK);
	dl->AddText(mod_font(S.ask.act != A_NONE), P(12),
		    ImVec2(a.x + P(PAD), a.y + (P(FOOT_H) - text_h(12)) / 2),
		    S.ask.act != A_NONE ? WHITE : INK, t, NULL,
		    x - a.x - 2 * P(PAD));
}

/* The game's lines when there is nothing to list (link5). */
void empty(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const struct {
		int cat, id;
	} LINES[] = { { 0xe, HELP_PICK },
		      { 7, EMPTY_WORN },
		      { 7, EMPTY_BAGS } };
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - x - P(PAD);
	char t[200];

	for (unsigned int i = 0; i < SDL_arraysize(LINES); ++i) {
		if (!game_question(LINES[i].cat, LINES[i].id, NULL, t,
				   sizeof(t)))
			continue;
		dl->AddText(mod_font(i > 0), P(i ? 13 : 12), ImVec2(x, y),
			    i ? INK : DIM, t, NULL, w);
		y += mod_font(i > 0)
			     ->CalcTextSizeA(P(i ? 13 : 12), FLT_MAX, w, t)
			     .y +
		     P(10);
	}
}

void pick_item(int i)
{
	if (i < 0 || i >= S.n || i == S.sel)
		return;
	drop_members();
	S.sel = i;
	S.row = first_row();
	S.ask.act = A_NONE;
	S.nm_.on = false;
	S.list_slot = 0;
	S.nm = 0;
	menu_list_rows_top(&S.list);
}

void pick_row(int i)
{
	Menu m = menu();

	if (i < 0 || i >= m.n)
		return;
	S.ask.act = A_NONE;
	if (i != S.row)
		S.nm_.on = false;
	/* Link List again asks again */
	if (i == S.row && m.rows[i].cmd == C_LIST && !S.asking)
		ask_members();
	S.row = i;
}

} // namespace

bool ls_ready(void)
{
	static bool first = true;

	if (first) {
		fake_init();
		first = false;
	}
	return fake() || (xi_game_char() && mods_ls_items(S.it, 0) >= 0);
}

void ls_open(void)
{
	S.sel = 0;
	S.row = 0;
	S.pick = 0;
	S.nm = 0;
	S.list_slot = 0;
	S.ask.act = A_NONE;
	S.nm_.on = false;
	menu_list_reset(&S.list);
	read_now();
	/* the worn slot 1 item first, as the game's cursor starts there */
	for (int i = 0; i < S.n; ++i)
		if (S.it[i].slot == 1)
			S.sel = i;
	S.row = first_row();
}

void ls_close(void)
{
	drop_members();
	S.ask.act = A_NONE;
	S.nm_.on = false;
	menu_list_reset(&S.list);
}

void ls_frame(void)
{
	follow_members();
	read_now();
}

void ls_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float y;
	int c;

	for (int i = 0; i < S.n; ++i) {
		S.side[i] =
			item_label(i, S.side_text[i], sizeof(S.side_text[0]));
		S.side_tags[i] = S.it[i].slot == 1 ? "LS" :
				 S.it[i].slot == 2 ? "LS2" :
						     "";
	}
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Linkshell%s%s",
		 S.n ? " / " : "", S.n ? S.side[S.sel] : "");
	v.crumb = S.crumb;
	v.title = "Linkshell";
	v.side_title = "Linkshell";
	v.side = S.side;
	v.nside = S.n;
	v.side_lit = S.sel;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	if (!S.n) {
		empty(dl, a, b);
		return;
	}
	y = top_bar(dl, a, b);
	c = cmd();
	if (c == C_LIST && S.list_slot && item() && S.list_slot == item()->slot)
		members(dl, ImVec2(a.x, y), ImVec2(b.x, b.y - P(FOOT_H)));
	else if (c == C_NAME && S.nm_.on)
		naming(dl, ImVec2(a.x, y), ImVec2(b.x, b.y - P(FOOT_H)));
	footer(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int ls_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return ls_escape() ? LS_STAY : LS_BACK;
	case MENU_TAP_CLOSE:
		return LS_CLOSE;
	case MENU_TAP_SIDE:
		pick_item(i);
		return LS_STAY;
	case MENU_TAP_BODY:
		if (i / 1000 == B_CMD) {
			pick_row(i % 1000);
		} else if (i / 1000 == B_MEM && i % 1000 < S.nm) {
			S.pick = i % 1000;
			S.ask.act = A_NONE;
		} else if (i / 1000 == B_LETTER) {
			tap_letter(i % 1000);
		} else if (i / 1000 == B_RGB) {
			tap_rgb(i % 1000);
		} else if ((i / 1000 == B_ASK) == (S.ask.act != A_NONE) &&
			   (i / 1000 == B_KEY || i / 1000 == B_ASK)) {
			Key ks[4];
			int n = keys(ks), k = i % 1000;

			/* Tell opens the input line over the game */
			if (k < n && ks[k].act == A_TELL && !ks[k].off) {
				tap_key(k);
				return LS_CLOSE;
			}
			tap_key(k);
		}
		read_now();
		return LS_STAY;
	default:
		return LS_STAY;
	}
}

bool ls_escape(void)
{
	if (S.ask.act != A_NONE) {
		S.ask.act = A_NONE;
		return true;
	}
	if (S.nm_.on) {
		S.nm_.on = false;
		return true;
	}
	return false;
}
