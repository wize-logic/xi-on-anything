/*
 * Config: the game's Config pages, each setting a row that changes in
 * place. See settings.hpp.
 *
 * Settings are read and set by Config id, as the game's pages do: a set
 * runs the id's listeners at once (sound, shadows, packets), and an open
 * game page refreshes itself. Values are read every frame, because text
 * commands and other code also set them.
 *
 * The game batches a few pages, and so does this screen. Chat Filters and
 * Log keep copies and set them when the page is left; the server hears of
 * filter changes then (packet 0x0DB). Character Information goes to the
 * server on leaving Misc., only when it changed. Font colours change on OK.
 *
 * Labels and choices are the game's own (ROM/119/51.DAT and string table
 * 55650). Where a game page lays out a grid of choices, the row shows them
 * as segments, a switch for ON / OFF, or - and + for a slider.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "settings.hpp"
#include "menulist.hpp"
extern "C" {
#include "../modern.h"
}
#include "mods.h"
#include "ui.hpp"

namespace
{

/* --- the pages ------------------------------------------------------------ */

enum DefKind { D_HEAD, D_SWITCH, D_SEG, D_RANGE, D_GAME };

/* Settings that are not a plain id, or need more than a set. */
enum Special {
	SP_NONE,
	SP_CHAR_INFO, /* a player flag the server keeps */
	SP_SHADOWS, /* host/modern.c may hold 58 at Off */
	SP_STYLE, /* a packet, and a cooldown */
	SP_AUTO_DC, /* arms the idle timer too */
	SP_MAX_LINES, /* the game lowers the minimum to it */
	SP_MIN_LINES, /* the game raises the maximum to it */
	SP_KEYBOARD, /* Compact can be off */
	SP_TERMS, /* the game turns it off when its term list does not load */
};

struct Def {
	DefKind kind;
	const char *label, *help;
	int id, bit; /* a Config id, and its bit or -1 */
	/* SWITCH: {ON, OFF}; SEG: one per choice. RANGE: tags per value */
	const int *vals;
	const char *const *segs;
	int n;
	int lo, hi, step; /* RANGE */
	int special;
};

Def head(const char *label)
{
	return Def{ D_HEAD, label, "", -1, -1, NULL, NULL, 0, 0, 0, 0, 0 };
}

const int ON0[2] = { 0, 1 }, ON1[2] = { 1, 0 };

/* A game ON / OFF pair: on is the value its ON row sets. */
Def sw(const char *label, int id, int on, int bit = -1, const char *help = "")
{
	return Def{ D_SWITCH, label, help, id, bit, on ? ON1 : ON0,
		    NULL,     0,     0,	   0,  0,   SP_NONE };
}

Def seg(const char *label, int id, const char *const *segs, const int *vals,
	int n, int special = SP_NONE, int bit = -1)
{
	return Def{ D_SEG, label, "", id, bit, vals, segs, n, 0, 0, 0, special };
}

Def range(const char *label, int id, int lo, int hi, int step,
	  int special = SP_NONE, const char *const *tags = NULL)
{
	return Def{ D_RANGE,	       label, "", id,	-1,	NULL, tags,
		    tags ? hi + 1 : 0, lo,    hi, step, special };
}

/* A row that opens the game's own page (the hub runs its Config row). */
Def game(const char *label)
{
	return Def{ D_GAME, label, "", -1, -1, NULL, NULL, 0, 0, 0, 0, 0 };
}

const char *const TYPE12[2] = { "Type 1", "Type 2" };
const int V01[2] = { 0, 1 }, V10[2] = { 1, 0 }, V012[3] = { 0, 1, 2 };
const int V120[3] = { 1, 2, 0 }, V201[3] = { 2, 0, 1 };
const int V0_7[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };

/* Each page's rows, by the game's input handlers (2026-12-03). */
const char *const NORMAL_STATIC[2] = { "Normal", "Static" };
const Def GAMEPLAY[] = {
	head("Controls"),
	sw("Auto-target during battle", 7, 0),
	head("Sound"),
	range("Sound effects volume", 9, 0, 100, 5),
	range("Music volume", 10, 0, 100, 5),
	head("Gamma adjustment"),
	range("R", 55, 0, 100, 5),
	range("G", 56, 0, 100, 5),
	range("B", 57, 0, 100, 5),
	head("Inventory"),
	sw("Sort", 154, 1),
	seg("Type", 202, TYPE12, V01, 2),
};

const char *const MULTI[3] = { "Vertical", "Horizontal", "Off" };
const char *const STAMP[3] = { "00:00", "00:00:00", "Off" };
const char *const TYPES[8] = { "1", "2", "3", "4", "5", "6", "7", "8" };
const Def WINDOWS[] = {
	head("Log window"),
	seg("Multi-window", 180, MULTI, V120, 3),
	seg("Timestamp", 181, STAMP, V120, 3),
	seg("Window type", 18, TYPES, V0_7, 8),
	sw("Window effect", 164, 0),
	head("Window 1"),
	sw("Reactive window sizing", 14, 0),
	range("Maximum lines displayed", 15, 4, 20, 1, SP_MAX_LINES),
	range("Minimum lines displayed", 16, 0, 20, 1, SP_MIN_LINES),
	range("Window width", 156, 0, 100, 10),
	range("Resize time", 17, 3, 30, 1),
	head("Window 2"),
	sw("Reactive window sizing", 182, 0),
	range("Maximum lines displayed", 183, 4, 20, 1, SP_MAX_LINES),
	range("Minimum lines displayed", 184, 0, 20, 1, SP_MIN_LINES),
	range("Window width", 197, 0, 100, 10),
	range("Resize time", 198, 3, 30, 1),
};

const char *const DAMAGE[3] = { "Log", "Both", "Screen" };
const char *const SHOW_HIDE[2] = { "Show", "Hide" };
const char *const SHADOWS[3] = { "High", "Normal", "Off" };
const Def MISC[] = {
	seg("On-screen damage display", 19, DAMAGE, V012, 3),
	seg("Character information", -1, SHOW_HIDE, V01, 2, SP_CHAR_INFO),
	seg("Shadows", 58, SHADOWS, V201, 3, SP_SHADOWS),
	sw("Weather effects", 59, 1),
	/* the slider stops at 50; the id allows 51 */
	range("Character models displayed", 60, 25, 50, 1),
	seg("Icon type", 153, TYPE12, V10, 2, SP_NONE, 2),
	seg("PC armor display", 165, NORMAL_STATIC, V01, 2),
};

const char *const KEYBOARD[3] = { "Full", "Compact 1", "Compact 2" };
/* host/modern.c's names for 67's values */
const char *const ASPECT[6] = { "4:3", "15:9", "15:10", "16:9", "16:10", "5:4" };
const char *const FULL_COMPACT[2] = { "Full", "Compact" };
const char *const DYN_STATIC[2] = { "Dynamic", "Static" };
enum { MISC2_MACRO_SIZE = 10 };
const Def MISC2[] = {
	range("Clipping plane", 62, 0, 25, 1),
	sw("Footstep effects", 63, 0),
	range("Animation frame rate", 64, 0, 3, 1),
	seg("Keyboard size", 66, KEYBOARD, V012, 3),
	range("Background aspect ratio", 67, 0, 5, 1, SP_NONE, ASPECT),
	head("Key assignment"),
	game("Movement"),
	game("Commands"),
	game("Default"),
	head("Macro palette"),
	seg("Size", 157, FULL_COMPACT, V01, 2),
	seg("Position", 158, DYN_STATIC, V01, 2),
};

const Def MISC3[] = {
	sw("Weapon effect", 190, 0),
	seg("Style lock", 191, NORMAL_STATIC, V01, 2, SP_STYLE),
	sw("Area display", 192, 1),
	sw("Target expressions", 153, 0, 7),
	head("Status icons"),
	sw("Party icon display", 194, 1),
	sw("Timer display", 195, 1),
	sw("Furniture camera collision", 153, 0, 6),
};

const char *const SOFT_KB[3] = { "Off", "Full", "Compact" };
const char *const TERMS[3] = { "On", "Display Name Only", "Off" };
const Def MISC4[] = {
	seg("Software keyboard", 201, SOFT_KB, V012, 3, SP_KEYBOARD),
	/* the game puts it back to Off without a term list */
	seg("Term filter", 206, TERMS, V120, 3, SP_TERMS),
};

const char *const CHASE[2] = { "Normal", "Chase Cam" };
const char *const INVERT[2] = { "Normal", "Inverted" };
/* Rows {id, value} at 2026-12-03 0x1037b180. */
const Def MOUSE[] = {
	seg("Mouse control", 144, TYPE12, V01, 2),
	sw("Screen edge panning", 143, 0),
	seg("Camera view", 145, CHASE, V01, 2),
	head("Third-person camera"),
	seg("Y axis", 140, INVERT, V01, 2),
	seg("X axis", 139, INVERT, V01, 2),
	head("First-person camera"),
	seg("Y axis", 142, INVERT, V01, 2),
	seg("X axis", 141, INVERT, V01, 2),
};

const char *const IDLE[7] = { "10", "20", "30", "40", "50", "60", "Off" };
const int IDLE_MIN[7] = { 10, 20, 30, 40, 50, 60, -1 };
const Def GLOBAL[] = {
	sw("Chat language filter", 24, 0),
	seg("Idle time (min.) until auto-disconnect", 65, IDLE, IDLE_MIN, 7,
	    SP_AUTO_DC),
};

const Def GAMEPAD[] = {
	game("Gamepad"),
};

const Def ADVANCED[] = {
	game("Advanced"),
};

struct PageDef {
	const Def *defs;
	int n;
};

#define PAGE(a) { a, (int)SDL_arraysize(a) }
const PageDef PAGES[CONFIG_PAGES] = {
	PAGE(GAMEPLAY),
	{},
	{},
	PAGE(WINDOWS),
	{},
	PAGE(MISC),
	PAGE(MISC2),
	PAGE(MISC3),
	PAGE(MISC4),
	{},
	PAGE(MOUSE),
	PAGE(GLOBAL),
	PAGE(GAMEPAD),
	PAGE(ADVANCED),
};
#undef PAGE

/* --- Chat Filters, Log, Font Colors and Effects --------------------------- */

/*
 * The filter rows {a, b, label} at 2026-12-03 0x1037aaf0, in their order.
 * a: the filter bit (ids 50, 51), 51 for none. b: the Hold bit (id 52),
 * 11 for none, -1..-3 the system levels (id 53).
 */
struct Filter {
	int a, b;
	const char *label;
};

const Filter FILTERS[] = {
	{ 0, 0, "Say" },
	{ 51, 2, "Tell" },
	{ 51, 3, "Party" },
	{ 51, 4, "Linkshell" },
	{ 51, 8, "Linkshell 2" },
	{ 49, 9, "Assist J" },
	{ 50, 10, "Assist E" },
	{ 51, 7, "Unity" },
	{ 3, 5, "Emotes" },
	{ 1, 1, "Shout" },
	{ 46, 11, "Yell" },
	{ 4, 11, "Special actions started on/by you" },
	{ 5, 11, "Special action effects on/by you" },
	{ 6, 11, "Attacks by you" },
	{ 7, 11, "Missed attacks by you" },
	{ 8, 11, "Attacks you evade" },
	{ 9, 11, "Damage you take" },
	{ 23, 11, "Special actions started on/by party" },
	{ 13, 11, "Special action effects on/by party" },
	{ 14, 11, "Attacks by party" },
	{ 15, 11, "Missed attacks by party" },
	{ 16, 11, "Attacks evaded by party" },
	{ 17, 11, "Damage taken by party" },
	{ 24, 11, "Special actions started on/by allies" },
	{ 18, 11, "Special action effects on/by allies" },
	{ 19, 11, "Attacks by allies" },
	{ 20, 11, "Missed attacks by allies" },
	{ 21, 11, "Attacks evaded by allies" },
	{ 22, 11, "Damage taken by allies" },
	{ 39, 11, "Special actions started on/by foes" },
	{ 38, 11, "Special action effects on/by foes" },
	{ 34, 11, "Attacks by foes" },
	{ 35, 11, "Missed attacks by foes" },
	{ 36, 11, "Attacks evaded by foes" },
	{ 37, 11, "Damage taken by foes" },
	{ 33, 11, "Special actions started on/by others" },
	{ 32, 11, "Special action effects on/by others" },
	{ 28, 11, "Attacks by others" },
	{ 29, 11, "Missed attacks by others" },
	{ 30, 11, "Attacks evaded by others" },
	{ 31, 11, "Damage taken by others" },
	{ 25, 11, "Special actions started on/by NPCs" },
	{ 10, 11, "Special action effects on/by NPCs" },
	{ 11, 11, "Attacks by NPCs" },
	{ 12, 11, "Missed attacks by NPCs" },
	{ 26, 11, "Others' synthesis and fishing results" },
	{ 27, 11, "Lot results" },
	{ 40, 11, "Campaign-Related Data" },
	{ 41, 11, "Tell messages deemed spam" },
	{ 42, 11, "Shout/Yell messages deemed spam" },
	{ 45, 11, "Job-specific emote" },
	{ 47, 6, "Messages from alter egos" },
};

/* Heads over FILTERS from row first; the system level comes last. */
const struct {
	int first;
	const char *name;
} FILTER_HEADS[] = {
	{ 0, "Chat" },	{ 11, "You" },	  { 17, "Party" }, { 23, "Allies" },
	{ 29, "Foes" }, { 35, "Others" }, { 41, "NPCs" },  { 45, "Other" },
};

enum FilterKind { FK_TWO, FK_THREE, FK_HOLD, FK_TELL };

const char *const OFF_ON[2] = { "Off", "On" };
const char *const OFF_ON_HOLD[3] = { "Off", "On", "Hold" };
const char *const OFF_HOLD[2] = { "Off", "Hold" };
/* the game's OFF and Hold sprites with and without the note */
const char *const TELL_STATES[4] = { "Off", "Hold", "Off", "Hold" };
const char *const LEVELS[4] = { "0", "1", "2", "3" };

FilterKind filter_kind(const Filter *f)
{
	if (f->a == 51)
		return f->b == 2 ? FK_TELL : FK_HOLD;
	return f->b == 11 ? FK_TWO : FK_THREE;
}

/* Log and Font Colors: the same message types, {label, log bit, colour id}. */
struct Kind {
	const char *label;
	int bit, color;
};

const Kind CHAT_KINDS[] = {
	{ "Immediate vicinity (\"Say\")", 0, 27 },
	{ "Tell target only (\"Tell\")", 1, 29 },
	{ "All party members (\"Party\")", 2, 30 },
	{ "Linkshell group (\"Linkshell\")", 3, 31 },
	{ "Linkshell group 2 (\"Linkshell 2\")", 4, 179 },
	{ "Assistance in Japanese (\"Assist J\")", 12, 203 },
	{ "Assistance in English (\"Assist E\")", 13, 204 },
	{ "Unity group (\"Unity\")", 6, 176 },
	{ "Emotes", 7, 32 },
	{ "Messages (\"Message\")", 8, 33 },
	{ "NPC conversations", 9, 34 },
	{ "Wide area (\"Shout\")", 10, 28 },
	{ "Extremely wide area (\"Yell\")", 11, 155 },
};

const Kind SELF_KINDS[] = {
	{ "HP/MP you recover", 33, 35 },
	{ "HP/MP you lose", 34, 36 },
	{ "Beneficial effects you are granted", 35, 37 },
	{ "Detrimental effects you receive", 36, 38 },
	{ "Effects you resist", 37, 39 },
	{ "Actions you evade", 38, 40 },
};

const Kind OTHER_KINDS[] = {
	{ "HP/MP others recover", 39, 41 },
	{ "HP/MP others lose", 40, 42 },
	{ "Beneficial effects others are granted", 41, 43 },
	{ "Detrimental effects others receive", 42, 44 },
	{ "Effects others resist", 43, 45 },
	{ "Actions others evade", 44, 46 },
};

/* The log names these three one way and the colours another. */
const Kind SYSTEM_KINDS[] = {
	{ "Battle Messages", 45, 47 },
	{ "Calls for help", 46, 48 },
	{ "Basic system messages", 47, 49 },
};
const char *const SYSTEM_COLOR_NAMES[3] = { "Standard battle messages",
					    "Calls for help",
					    "Basic system messages" };

struct KindGroup {
	const char *name;
	const Kind *kinds;
	int n;
};

const KindGroup KIND_GROUPS[4] = {
	{ "Chat", CHAT_KINDS, (int)SDL_arraysize(CHAT_KINDS) },
	{ "For Self", SELF_KINDS, (int)SDL_arraysize(SELF_KINDS) },
	{ "For Others", OTHER_KINDS, (int)SDL_arraysize(OTHER_KINDS) },
	{ "System", SYSTEM_KINDS, (int)SDL_arraysize(SYSTEM_KINDS) },
};

/* Effects (id 146): bit 1 + 4 * from + to; set is the game's ON. */
const char *const WHO[4] = { "You", "Monster", "Party", "Non-party PC" };
enum { FX_ALL = 0, FX_SHAKE = 17 };

const char *const RESET_ASK[2] = { "Reset", "Cancel" };

/* --- state --------------------------------------------------------------- */

enum { MAX_ROWS = 96, CHAT_NOTE_PAGES = 3 };

/* What a drawn row does when tapped. */
enum Act {
	A_NONE,
	A_DEF, /* PAGES[page].defs[arg] */
	A_FILTER, /* FILTERS[arg] */
	A_LEVEL, /* the system level */
	A_LOG, /* window arg / 64, bit arg % 64 */
	A_COLOR, /* colour id arg */
	A_RGB, /* the open colour's editor */
	A_FX, /* arg: -1 a switch's bit in fx_bit, else the from row */
	A_RESET, /* arg: 0x10194f30's n */
};

struct RowAct {
	Act act;
	int arg;
};

struct St {
	int page = 0;
	MenuList list;
	/* this frame's values, by def */
	int vals[MAX_ROWS];
	bool grey[MAX_ROWS];
	/* Chat Filters: the copies the page sets when left */
	bool filters = false;
	int fl[5], fl0[5]; /* 50, 51, 52, 53, 71 */
	/* Log: 185-188, likewise */
	bool log = false;
	uint32_t lg[4], lg0[4];
	/* Misc.: Character Information, sent when left */
	int info = -1, info0 = -1;
	/* Font Colors: the colour being edited, as 0x80RRGGBB */
	int edit = -1;
	uint32_t edit_val = 0;
	uint32_t colors[256];
	int fx = 0;
	int ask = 0; /* a Default asking: its reset n */
	bool terms_off = false; /* the game turned the term filter back off */
	bool chat_mod = false, macro_mod = false, style_ok = false,
	     compact_ok = true;
	/* the drawn rows */
	MenuRow rows[MAX_ROWS];
	RowAct acts[MAX_ROWS];
	int nrows = 0;
	char counts[16][24];
	int ncounts = 0;
	char help[MAX_ROWS][48];
} S;

const int FL_IDS[5] = { 50, 51, 52, 53, 71 };
const int LOG_IDS[4] = { 185, 186, 187, 188 };

bool bit_of(uint32_t v, int bit)
{
	return v >> bit & 1;
}

uint32_t with_bit(uint32_t v, int bit, bool on)
{
	return on ? v | 1u << bit : v & ~(1u << bit);
}

/* A def's value as its row shows it: an index into vals, or the value. */
int def_value(const Def *d)
{
	int v;

	switch (d->special) {
	case SP_CHAR_INFO:
		v = S.info;
		break;
	case SP_SHADOWS:
		v = modern_shadows();
		break;
	default:
		v = mods_config_get(d->id);
		break;
	}
	if (d->bit >= 0)
		v = bit_of((uint32_t)v, d->bit);
	if (d->kind == D_SWITCH)
		return v == d->vals[0];
	if (d->kind != D_SEG)
		return v;
	/* 65 holds minutes, -1 or 0 for off */
	if (d->special == SP_AUTO_DC && v <= 0)
		return d->n - 1;
	for (int k = 0; k < d->n; ++k)
		if (d->vals[k] == v)
			return k;
	return -1;
}

void set_def(const Def *d, int v)
{
	int cur;

	switch (d->special) {
	case SP_CHAR_INFO:
		S.info = v;
		return;
	case SP_SHADOWS:
		modern_set_shadows(v);
		return;
	case SP_STYLE:
		if (S.style_ok && v != mods_config_get(d->id))
			mods_style_lock(v);
		return;
	case SP_AUTO_DC:
		mods_auto_disconnect(v > 0 ? v * 60 : 0);
		return;
	case SP_KEYBOARD:
		if (v == 2 && !S.compact_ok)
			return;
		break;
	default:
		break;
	}
	if (d->bit >= 0) {
		cur = mods_config_get(d->id);
		v = (int)with_bit((uint32_t)cur, d->bit, v != 0);
	}
	mods_config_set(d->id, v);
	/* its listener sets 0 when the list cannot load (0x1019d580) */
	if (d->special == SP_TERMS && v && !mods_config_get(d->id))
		S.terms_off = true;
	/* the game's sliders keep minimum <= maximum */
	if (d->special == SP_MAX_LINES && mods_config_get(d->id + 1) > v)
		mods_config_set(d->id + 1, v);
	if (d->special == SP_MIN_LINES && mods_config_get(d->id - 1) < v)
		mods_config_set(d->id - 1, v);
}

/* --- leaving and entering pages ------------------------------------------ */

void commit(void)
{
	if (S.filters) {
		/* 50, 51 and 53 each send the filters to the server */
		for (int k = 0; k < 5; ++k)
			if (S.fl[k] != S.fl0[k])
				mods_config_set(FL_IDS[k], S.fl[k]);
		S.filters = false;
	}
	if (S.log) {
		for (int k = 0; k < 4; ++k)
			if (S.lg[k] != S.lg0[k])
				mods_config_set(LOG_IDS[k], (int)S.lg[k]);
		S.log = false;
	}
	if (S.info >= 0 && S.info != S.info0)
		mods_char_info_set(S.info);
	S.info = S.info0 = -1;
	S.edit = -1;
	S.ask = 0;
}

void load_page(void)
{
	if (S.page == CONFIG_FILTERS) {
		for (int k = 0; k < 5; ++k)
			S.fl[k] = S.fl0[k] = mods_config_get(FL_IDS[k]);
		S.filters = true;
	} else if (S.page == CONFIG_LOG) {
		for (int k = 0; k < 4; ++k)
			S.lg[k] = S.lg0[k] =
				(uint32_t)mods_config_get(LOG_IDS[k]);
		S.log = true;
	} else if (S.page == CONFIG_MISC) {
		S.info = S.info0 = mods_char_info();
	}
}

void show_page(int page)
{
	commit();
	S.page = page;
	menu_list_rows_top(&S.list);
	load_page();
}

/* --- the rows ------------------------------------------------------------- */

MenuRow *add(Act act, int arg)
{
	MenuRow *r;

	if (S.nrows >= MAX_ROWS)
		return &S.rows[MAX_ROWS - 1];
	r = &S.rows[S.nrows];
	*r = MenuRow{ "", "", MENU_END_NAV, false, 0, NULL, 0 };
	S.acts[S.nrows++] = RowAct{ act, arg };
	return r;
}

MenuRow *add_head(const char *label)
{
	MenuRow *r = add(A_NONE, 0);

	r->label = label;
	r->end = MENU_END_HEAD;
	return r;
}

const char *count_text(const char *fmt, int a, int b)
{
	char *t;

	if (S.ncounts >= (int)SDL_arraysize(S.counts))
		return "";
	t = S.counts[S.ncounts++];
	snprintf(t, sizeof(S.counts[0]), fmt, a, b);
	return t;
}

void rows_defs(void)
{
	const PageDef *p = &PAGES[S.page];

	for (int i = 0; i < p->n && i < MAX_ROWS; ++i) {
		const Def *d = &p->defs[i];
		MenuRow *r;

		if (d->kind == D_HEAD) {
			add_head(d->label);
			continue;
		}
		r = add(A_DEF, i);
		r->label = d->label;
		r->help = d->help;
		r->grey = S.grey[i];
		r->value = S.vals[i];
		switch (d->kind) {
		case D_SWITCH:
			r->end = MENU_END_SWITCH;
			break;
		case D_SEG:
			r->end = MENU_END_SEGMENTS;
			r->segs = d->segs;
			r->nsegs = d->n;
			/* the game's page greys Compact the same way */
			if (d->special == SP_KEYBOARD && !S.compact_ok)
				r->grey_segs = 1u << 2;
			if (d->special == SP_TERMS && S.terms_off) {
				r->grey_segs = 3; /* On, Display Name Only */
				r->help = "The game turned it back off: its "
					  "term list did not load.";
			}
			break;
		case D_RANGE:
			r->end = MENU_END_RANGE;
			r->lo = d->lo;
			r->hi = d->hi;
			if (d->segs && r->value >= 0 && r->value < d->n)
				r->tag = d->segs[r->value];
			else if (r->value < d->lo)
				r->tag = "-"; /* window 2's -1: never set */
			break;
		default:
			r->end = MENU_END_TAG;
			r->tag = S.page == CONFIG_GAMEPAD ? "Opens program" :
							    "Game page";
			r->value = 1;
			break;
		}
	}
	if (S.page == CONFIG_MISC2 && S.macro_mod && S.nrows > MISC2_MACRO_SIZE)
		S.rows[MISC2_MACRO_SIZE].help =
			"The Actions mod draws the palette when it is on.";
}

int filter_state(const Filter *f)
{
	bool hold = bit_of((uint32_t)S.fl[2], f->b);
	bool on = f->a < 30 ? bit_of((uint32_t)S.fl[0], f->a) :
			      bit_of((uint32_t)S.fl[1], f->a - 30);

	switch (filter_kind(f)) {
	case FK_TELL:
		return (hold ? 1 : 0) + (S.fl[4] ? 0 : 2);
	case FK_HOLD:
		return hold;
	case FK_THREE:
		return on ? 1 : hold ? 2 : 0;
	default:
		return on;
	}
}

void rows_filters(void)
{
	int nf = (int)SDL_arraysize(FILTERS), h = 0;

	for (int i = 0; i < nf; ++i) {
		const Filter *f = &FILTERS[i];
		MenuRow *r;

		if (h < (int)SDL_arraysize(FILTER_HEADS) &&
		    FILTER_HEADS[h].first == i) {
			int last = h + 1 < (int)SDL_arraysize(FILTER_HEADS) ?
					   FILTER_HEADS[h + 1].first :
					   nf,
			    n = 0;

			for (int k = i; k < last; ++k)
				n += filter_state(&FILTERS[k]) != 0;
			r = add_head(FILTER_HEADS[h].name);
			r->tag = count_text("%d of %d not off", n, last - i);
			++h;
		}
		r = add(A_FILTER, i);
		r->label = f->label;
		r->end = MENU_END_SEGMENTS;
		r->value = filter_state(f);
		switch (filter_kind(f)) {
		case FK_TELL:
			r->segs = TELL_STATES;
			r->nsegs = 4;
			r->sound = 3; /* id 71: the tell sound */
			break;
		case FK_HOLD:
			r->segs = OFF_HOLD;
			r->nsegs = 2;
			break;
		case FK_THREE:
			r->segs = OFF_ON_HOLD;
			r->nsegs = 3;
			break;
		default:
			r->segs = OFF_ON;
			r->nsegs = 2;
			break;
		}
	}
	add_head("System")->tag = count_text("Level %d", S.fl[3], 0);
	MenuRow *r = add(A_LEVEL, 0);
	r->label = "System messages";
	r->help = "Lv. 1 \"Check\" notices. Lv. 2 Bazaar notices. "
		  "Lv. 3 Countdowns.";
	r->end = MENU_END_SEGMENTS;
	r->segs = LEVELS;
	r->nsegs = 4;
	r->value = SDL_clamp(S.fl[3], 0, 3);
}

void reset_row(int n, const char *label)
{
	MenuRow *r = add(A_RESET, n);

	r->label = label;
	if (S.ask == n) {
		r->end = MENU_END_SEGMENTS;
		r->segs = RESET_ASK;
		r->nsegs = 2;
		r->value = -1;
	} else {
		r->end = MENU_END_TAG;
		r->tag = "Reset";
		r->ink = IM_COL32(255, 143, 143, 255);
	}
}

void rows_log(void)
{
	for (int w = 0; w < 2; ++w) {
		for (int g = 0; g < 4; ++g) {
			const KindGroup *kg = &KIND_GROUPS[g];
			char *t = S.counts[S.ncounts < 15 ? S.ncounts++ : 15];

			snprintf(t, sizeof(S.counts[0]), "Window %d: %s", w + 1,
				 kg->name);
			add_head(t);
			for (int k = 0; k < kg->n; ++k) {
				const Kind *kd = &kg->kinds[k];
				uint32_t word = S.lg[w * 2 + kd->bit / 32];
				MenuRow *r = add(A_LOG, w * 64 + kd->bit);

				r->label = kd->label;
				r->end = MENU_END_SWITCH;
				r->value = bit_of(word, kd->bit % 32);
			}
		}
	}
	reset_row(2, "Default");
}

/* The channels as stored, so every step of 4 shows. */
ImU32 shown_color(uint32_t c)
{
	return IM_COL32(c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff, 255);
}

void rows_colors(void)
{
	for (int g = 0; g < 4; ++g) {
		const KindGroup *kg = &KIND_GROUPS[g];

		add_head(kg->name);
		for (int k = 0; k < kg->n; ++k) {
			const Kind *kd = &kg->kinds[k];
			bool open = S.edit == kd->color;
			uint32_t c = open ? S.edit_val : S.colors[kd->color];
			MenuRow *r = add(A_COLOR, kd->color);

			r->label = g == 3 ? SYSTEM_COLOR_NAMES[k] : kd->label;
			r->end = MENU_END_COLOR;
			r->ink = shown_color(c);
			if (!open)
				continue;
			r = add(A_RGB, kd->color);
			r->end = MENU_END_RGB;
			r->value = (int)(c & 0xffffff);
		}
	}
	reset_row(1, "Default");
}

void rows_effects(void)
{
	static const int SWITCHES[2] = { FX_ALL, FX_SHAKE };
	static const char *const NAMES[2] = { "All effects during battle",
					      "Screen shaking" };
	MenuRow *r;

	for (int k = 0; k < 2; ++k) {
		if (k == 1) {
			r = add_head("From / to");
			r->segs = WHO;
			r->nsegs = 4;
			for (int from = 0; from < 4; ++from) {
				r = add(A_FX, from);
				r->label = WHO[from];
				r->end = MENU_END_CELLS;
				r->segs = WHO;
				r->nsegs = 4;
				r->value = S.fx >> (1 + 4 * from) & 0xf;
			}
		}
		r = add(A_FX, -1 - SWITCHES[k]);
		r->label = NAMES[k];
		r->end = MENU_END_SWITCH;
		r->value = bit_of((uint32_t)S.fx, SWITCHES[k]);
	}
}

void build_rows(void)
{
	S.nrows = 0;
	S.ncounts = 0;
	switch (S.page) {
	case CONFIG_FILTERS:
		rows_filters();
		break;
	case CONFIG_COLORS:
		rows_colors();
		break;
	case CONFIG_LOG:
		rows_log();
		break;
	case CONFIG_EFFECTS:
		rows_effects();
		break;
	default:
		rows_defs();
		break;
	}
}

/* --- taps ---------------------------------------------------------------- */

void tap_def(int i, int part)
{
	const Def *d = &PAGES[S.page].defs[i];
	int v;

	if (S.grey[i])
		return;
	switch (d->kind) {
	case D_SWITCH:
		set_def(d, d->vals[S.vals[i] ? 1 : 0]);
		break;
	case D_SEG:
		if (part >= 0 && part < d->n && part != S.vals[i])
			set_def(d, d->vals[part]);
		break;
	case D_RANGE:
		if (part < 0)
			break;
		v = S.vals[i];
		v = v < d->lo ? d->lo : v + (part ? d->step : -d->step);
		set_def(d, SDL_clamp(v, d->lo, d->hi));
		break;
	default:
		break;
	}
}

/* Each state's bits, as the game's taps step through them. */
void tap_filter(int i, int state)
{
	const Filter *f = &FILTERS[i];
	uint32_t *on = (uint32_t *)(f->a < 30 ? &S.fl[0] : &S.fl[1]);
	int bit = f->a < 30 ? f->a : f->a - 30;
	uint32_t *hold = (uint32_t *)&S.fl[2];

	if (state < 0)
		return;
	switch (filter_kind(f)) {
	case FK_TELL:
		*hold = with_bit(*hold, f->b, state & 1);
		S.fl[4] = state < 2;
		break;
	case FK_HOLD:
		*hold = with_bit(*hold, f->b, state != 0);
		break;
	case FK_THREE:
		*on = with_bit(*on, bit, state == 1);
		*hold = with_bit(*hold, f->b, state == 2);
		break;
	default:
		*on = with_bit(*on, bit, state != 0);
		break;
	}
}

void tap_color(int id)
{
	if (S.edit == id) {
		S.edit = -1;
		return;
	}
	S.edit = id;
	S.edit_val = S.colors[id];
}

/* The game's colour page steps each channel by 4. */
void tap_rgb(int part)
{
	int c = part % 3, shift = 16 - 8 * c, v;

	if (part == 6) {
		mods_config_set(S.edit, (int)S.edit_val);
		S.edit = -1;
		return;
	}
	if (part < 0)
		return;
	v = (int)(S.edit_val >> shift & 0xff) + (part < 3 ? -4 : 4);
	v = SDL_clamp(v, 0, 255);
	S.edit_val = (S.edit_val & ~(0xffu << shift)) | (uint32_t)v << shift;
}

void tap_reset(int n, int part)
{
	if (S.ask != n) {
		S.ask = n;
		return;
	}
	S.ask = 0;
	if (part != 0)
		return;
	mods_config_reset(n);
	S.edit = -1;
	if (n == 2)
		for (int k = 0; k < 4; ++k)
			S.lg[k] = S.lg0[k] =
				(uint32_t)mods_config_get(LOG_IDS[k]);
}

void tap_fx(int arg, int part)
{
	uint32_t v = (uint32_t)S.fx;
	int bit;

	if (arg < 0)
		bit = -1 - arg;
	else if (part >= 0 && part < 4)
		bit = 1 + 4 * arg + part;
	else
		return;
	mods_config_set(146, (int)(v ^ 1u << bit));
}

/* Returns enum ConfigTap. */
int tap_row(int i, int part)
{
	const RowAct *a;

	if (i < 0 || i >= S.nrows)
		return CONFIG_STAY;
	a = &S.acts[i];
	if (a->act != A_RESET)
		S.ask = 0;
	switch (a->act) {
	case A_DEF:
		if (PAGES[S.page].defs[a->arg].kind == D_GAME)
			return CONFIG_GAME;
		tap_def(a->arg, part);
		break;
	case A_FILTER:
		tap_filter(a->arg, part);
		break;
	case A_LEVEL:
		if (part >= 0 && part <= 3)
			S.fl[3] = part;
		break;
	case A_LOG: {
		uint32_t *w = &S.lg[a->arg / 64 * 2 + a->arg % 64 / 32];

		*w ^= 1u << (a->arg % 32);
		break;
	}
	case A_COLOR:
		tap_color(a->arg);
		break;
	case A_RGB:
		tap_rgb(part);
		break;
	case A_FX:
		tap_fx(a->arg, part);
		break;
	case A_RESET:
		tap_reset(a->arg, part);
		break;
	default:
		break;
	}
	return CONFIG_STAY;
}

} // namespace

bool config_ready(void)
{
	return mods_config_ready() != 0;
}

void config_open(int page)
{
	S.page = SDL_clamp(page, 0, CONFIG_PAGES - 1);
	S.terms_off = false;
	menu_list_reset(&S.list);
	load_page();
	config_frame();
}

void config_close(void)
{
	commit();
	menu_list_reset(&S.list);
}

int config_page(void)
{
	return S.page;
}

void config_frame(void)
{
	const PageDef *p = &PAGES[S.page];

	S.chat_mod = mods_blocks(MOD_BLOCK_CHAT_LOG) != 0;
	S.macro_mod = mods_blocks(MOD_BLOCK_MACROS) != 0;
	S.style_ok = mods_style_lock_ok() != 0;
	S.compact_ok = mods_compact_keyboard_ok() != 0;
	for (int i = 0; i < p->n && i < MAX_ROWS; ++i) {
		const Def *d = &p->defs[i];

		S.vals[i] = d->kind == D_HEAD || d->kind == D_GAME ?
				    0 :
				    def_value(d);
		S.grey[i] = (d->special == SP_STYLE && !S.style_ok) ||
			    (d->special == SP_CHAR_INFO && S.info < 0);
	}
	if (S.page == CONFIG_COLORS)
		for (int g = 0; g < 4; ++g)
			for (int k = 0; k < KIND_GROUPS[g].n; ++k) {
				int id = KIND_GROUPS[g].kinds[k].color;

				S.colors[id] = (uint32_t)mods_config_get(id);
			}
	if (S.page == CONFIG_EFFECTS)
		S.fx = mods_config_get(146);
	build_rows();
}

void config_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
		 const char *const *names, const char *const *helps, int npages)
{
	char crumb[64];
	MenuListView v;
	bool log = S.page == CONFIG_COLORS || S.page == CONFIG_WINDOWS ||
		   S.page == CONFIG_LOG;

	snprintf(crumb, sizeof(crumb), "Menu / Config / %s",
		 S.page < npages ? names[S.page] : "");
	v.crumb = crumb;
	v.title = S.page < npages ? names[S.page] : "";
	v.side_title = "Config";
	v.side = names;
	v.nside = npages;
	v.side_lit = S.page;
	v.rows = S.rows;
	v.nrows = S.nrows;
	v.count = "";
	v.note =
		log && S.chat_mod ?
			"The Chat mod draws the log. These apply when it is off." :
		S.page < npages ? helps[S.page] :
				  "";
	menu_list_draw(&S.list, dl, a, b, pt, &v);
}

int config_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return CONFIG_BACK;
	case MENU_TAP_CLOSE:
		return CONFIG_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < CONFIG_PAGES && i != S.page) {
			show_page(i);
			config_frame();
		}
		return CONFIG_STAY;
	case MENU_TAP_ROW:
		t = tap_row(i, S.list.part);
		/* the rows show the change at once */
		config_frame();
		return t;
	default:
		return CONFIG_STAY;
	}
}
