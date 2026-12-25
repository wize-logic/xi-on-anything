/*
 * Merit points, job points and a checked player. See charwin.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * Merits. Status > Merit Points opens "merit1" [0x105795c4]: row 1 opens
 * the list "meritcat" [0x105795c0], row 2 the mode menu "merit2"
 * [0x105795c8], whose rows 1 and 2 earn EXP or limit points. The list
 * shows the categories, or the merits of the one open (byte +0x50, 0 for
 * none). A confirm on a merit opens "merit3" [0x105795cc]: row 1 raises,
 * row 2 lowers. Then come two yes or no windows; the Prompts card has
 * them. A cancel on the list goes back to the categories, then closes.
 * Merit names, help, records and the player's levels come from the merit
 * tables [0x10622ab4]. Points and the mode are a word at 0x104869d8.
 *
 * Job points. Status > Job Points opens the job list "merit2ca"
 * [0x105795d8]. A confirm on a job of level 99 opens "jbpcat"
 * [0x105795e4] for it (job at +0x54, page at +0x58; page 0 lists the
 * categories). A confirm on a category asks yes or no ("merityn"), then
 * spends. A cancel goes back to the jobs, then closes. Category id is
 * job * 32 + n. Names, help, records and levels come from the job point
 * tables [0x105795e0]: a level word holds the level in bits 0-5 and the
 * next cost above. Each job's capacity points, job points and points
 * spent are words at 0x104869e0 + job * 6 + 4.
 *
 * Both lists are the item list's class (shopio.c): the first row shown
 * at word +0x1e, rows at [+0x38], 0x54 apart, how many at word +0x20,
 * the row's id at +0x48. Columns have a kind byte at +0, a colour at +8
 * and a value at +0x28, 4 apart. Its input at vtable +0x18 takes the row
 * at its menu's cursor, word [[+8]+0x4c] from 1, plus the first row
 * shown, less 1.
 *
 * A checked player. Check opens "inspect", run by the equipment window's
 * handler [0x10579370] with byte +0x14f at 0xff. Each frame the game
 * fills the slots' item ids at +0x78, the name at +0xd8, the jobs line
 * at +0xf0 and the linkshell at +0x120. A cancel closes it.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../runtime/portable/winapi/input.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "build.h"
#include "charwin.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "yesnoio.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_MERIT_TOP) &&       \
	defined(FFXI_MODS_MERIT_CAT) && defined(FFXI_MODS_MERIT_MODE) &&     \
	defined(FFXI_MODS_MERIT_SPEND) && defined(FFXI_MODS_MERIT_RES) &&    \
	defined(FFXI_MODS_MERIT_NAME) && defined(FFXI_MODS_MERIT_HELP) &&    \
	defined(FFXI_MODS_MERIT_STATE) && defined(FFXI_MODS_MERIT_RECORD) && \
	defined(FFXI_MODS_MERIT_POINTS) && defined(FFXI_MODS_POINTS_FLAGS)
#define MERIT 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_JP_JOBS) &&   \
	defined(FFXI_MODS_JP_CATS) && defined(FFXI_MODS_JP_RES) &&     \
	defined(FFXI_MODS_JP_NAME) && defined(FFXI_MODS_JP_HELP) &&    \
	defined(FFXI_MODS_JP_RECORD) && defined(FFXI_MODS_JP_STATE) && \
	defined(FFXI_MODS_JP_DATA) && defined(FFXI_MODS_POINTS_FLAGS)
#define JP 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_EQUIP_CTL)
#define INSPECT 1
#endif

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum {
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	VT_INPUT = 0x18,
	WIN_MENU = 0x8,
	WIN_TOP = 0x1e,
	WIN_COUNT = 0x20,
	WIN_TOP_MAX = 0x22,
	WIN_ROWS = 0x38,
	MENU_CURSOR = 0x4c,
	ROW_SIZE = 0x54,
	ROW_COLOUR = 0x8,
	ROW_ID = 0x48,
	/* meritcat */
	CAT_OPEN = 0x50,
	COL_NAME = 1,
	COL_COST = 5,
	/* the merit tables' records */
	MR_MAX = 0x4,
	MS_COST = 0x2,
	MS_LEVEL = 0x3,
	/* jbpcat */
	JC_JOB = 0x54,
	JC_PAGE = 0x58,
	JR_MAX = 0x3,
	JP_LEVEL = 0x3f,
	JP_COST_SHIFT = 6,
	JD_CP = 4,
	JD_JP = 6,
	JD_SPENT = 8,
	JD_JOB = 6,
	/* the equipment window's handler */
	EQ_MODE = 0x14f,
	EQ_ITEMS = 0x78,
	EQ_NAME = 0xd8,
	EQ_JOBS = 0xf0,
	EQ_LS = 0x120,
	EQ_INSPECT = 0xff,
	/* 0x104869d4 bits: merit data and job point data are in */
	FLAG_MERITS = 2,
	FLAG_JP = 4,
	MERIT_POINTS = 0x7f,
	LIMIT_MODE = 15,
	ROW_MERIT1 = 1,
	ROW_MODE = 2,
	/* ms a window gets to open or close before the next step */
	STEP = 250,
	/* ms a pick that opened nothing is still waited on */
	GIVE_UP = 1500,
	FAKE_AGAIN = 5000,
	DIK_ESCAPE = 0x01,
	MERIT_TEXT = 0x61c, /* the merit tables' text, 0 until loaded */
	JP_TEXT = 0x18,
	/* ms the windows stay gone before a leave is done */
	LEAVE_SETTLE = 500,
};

static const uint32_t GREY = 0x80404040u, AFFORD = 0x80808080u;

/* what was asked, until the game's windows show it */
static struct {
	int side; /* -1 none */
	int mode; /* -1 none */
	int spend, up; /* spend: -1 none */
	int leave;
	uint64_t next, spend_at;
	uint64_t gone; /* when the windows were last seen gone */
} want = { -1, -1, -1, 0, 0, 0, 0, 0 };

/* --- fakes --------------------------------------------------------------- */

struct fake_merit {
	int cat, id, level, max, cost;
};

/*
 * XI_MODS_FAKE_MERIT: HP and MP, the attributes and some combat skills.
 * Their names come from the game's merit tables, whose ids are half the
 * ids the server sends; a category's id is a merit's id over 32.
 */
static struct fake_merit fake_merits[] = {
	{ 1, 0x20, 2, 15, 3 }, { 1, 0x21, 0, 15, 1 }, { 2, 0x40, 3, 5, 4 },
	{ 2, 0x41, 5, 5, 0 },  { 2, 0x42, 0, 5, 1 },  { 2, 0x43, 1, 5, 2 },
	{ 3, 0x60, 8, 8, 0 },  { 3, 0x61, 4, 8, 5 },
};
static const int fake_cats[] = { 1, 2, 3 };

/* XI_MODS_FAKE_JOBPOINT: warrior to thief at 99, the rest below */
enum { FAKE_JOBS = 6, FAKE_JP_CATS = 10, FAKE_LEVEL_99 = 3 };
static int fake_jp_level[FAKE_JOBS + 1][FAKE_JP_CATS];

/* XI_MODS_FAKE_INSPECT: a bronze set, by slot */
static const unsigned int FAKE_EQUIP[CHAR_SLOTS] = {
	16535, 12299, 0, 0, 12448, 12576, 12704, 12832, 12960,
};

static struct {
	int read, kind;
	int side, mode, points, jp;
	uint64_t back;
} fake;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

static int fake_kind(void)
{
	if (!fake.read) {
		fake.read = 1;
		fake.kind = env_on("XI_MODS_FAKE_INSPECT")  ? CHAR_INSPECT :
			    env_on("XI_MODS_FAKE_JOBPOINT") ? CHAR_JP :
			    env_on("XI_MODS_FAKE_MERIT")    ? CHAR_MERIT :
							      CHAR_NONE;
		fake.side = fake.kind == CHAR_JP ? 1 : fake_cats[0];
		fake.points = 12;
		fake.jp = 420;
	}
	return fake.kind;
}

/* --- the game's windows -------------------------------------------------- */

static void raw_text(uint32_t p, char *out, size_t n)
{
	char raw[512];
	size_t k = 0;

	for (; p && k + 1 < sizeof(raw); ++k) {
		raw[k] = (char)rd8(p + (uint32_t)k);
		if (!raw[k])
			break;
	}
	raw[k] = 0;
	out[0] = 0;
	if (raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

#if defined(MERIT) || defined(JP) || defined(INSPECT)
static int up(uint32_t at, const char *name, uint32_t *held)
{
	return rd32(at) && gamewin_menu_open(name, held);
}
#endif

#if defined(MERIT) || defined(JP)
static uint32_t call1(uint32_t fn, uint32_t self, int arg)
{
	uint32_t a = (uint32_t)arg;

	return self ? guest_thiscall(fn, self, 1, &a) : 0;
}

static void list_input(uint32_t w, int event)
{
	uint32_t args[2] = { (uint32_t)event, 0 };

	guest_thiscall(rd32(rd32(w) + VT_INPUT), w, 2, args);
}

static int list_count(uint32_t w)
{
	return rd32(w + WIN_ROWS) ? (int16_t)rd16(w + WIN_COUNT) : 0;
}

static uint32_t list_row(uint32_t w, int i)
{
	return rd32(w + WIN_ROWS) + (uint32_t)i * ROW_SIZE;
}

static int row_id(uint32_t r)
{
	return (int16_t)rd16(r + ROW_ID);
}

static uint32_t colour(uint32_t r, int col)
{
	return rd32(r + ROW_COLOUR + 4 * (uint32_t)col);
}

/* The list's own cursor moves to the row, then takes a confirm. */
static int list_pick(uint32_t w, int id)
{
	int n = list_count(w), most = (int16_t)rd16(w + WIN_TOP_MAX);

	for (int i = 0; i < n; ++i) {
		int top = i;

		if (row_id(list_row(w, i)) != id)
			continue;
		if (top > most)
			top = most;
		if (top < 0)
			top = 0;
		wr16(w + WIN_TOP, (uint16_t)top);
		wr16(rd32(w + WIN_MENU) + MENU_CURSOR, (uint16_t)(i - top + 1));
		list_input(w, EV_CONFIRM);
		return 1;
	}
	return 0;
}

/* 1 when the step may run, and holds the next one back */
static int step(void)
{
	uint64_t now = SDL_GetTicks();

	if (now < want.next)
		return 0;
	want.next = now + STEP;
	return 1;
}
#endif

/* --- merits -------------------------------------------------------------- */

#if defined(MERIT)
static uint32_t h_top, h_cat, h_mode, h_spend;

/*
 * The merit tables, with their text loaded as the merit window's open
 * does (0x10162500). Unloaded, a name is empty.
 */
static uint32_t merit_res(void)
{
	uint32_t res = rd32(FFXI_MODS_MERIT_RES);

#if defined(FFXI_MODS_MERIT_LOAD)
	if (res && !rd32(res + MERIT_TEXT))
		guest_thiscall(FFXI_MODS_MERIT_LOAD, res, 0, NULL);
#endif
	return res && rd32(res + MERIT_TEXT) ? res : 0;
}

static int merit_name(int id, char *out, size_t n)
{
	raw_text(call1(FFXI_MODS_MERIT_NAME, merit_res(), id), out, n);
	return out[0] != 0;
}

static void merit_help(int id, char *out, size_t n)
{
	raw_text(call1(FFXI_MODS_MERIT_HELP, merit_res(), id), out, n);
}

static void merit_levels(int id, struct char_row *r)
{
	uint32_t res = merit_res();
	uint32_t rec = call1(FFXI_MODS_MERIT_RECORD, res, id);
	uint32_t st = call1(FFXI_MODS_MERIT_STATE, res, id);

	r->max = rec ? rd8(rec + MR_MAX) : 0;
	r->cost = st ? rd8(st + MS_COST) : 0;
	r->level = st ? rd8(st + MS_LEVEL) : 0;
}
#endif

static void merit_points(struct char_view *v)
{
#if defined(MERIT)
	if (rd8(FFXI_MODS_POINTS_FLAGS) & FLAG_MERITS) {
		uint16_t w = rd16(FFXI_MODS_MERIT_POINTS);

		v->points = w & MERIT_POINTS;
		v->limit_mode = w >> LIMIT_MODE & 1;
	}
#else
	(void)v;
#endif
}

/*
 * The last read. Its rows keep their text while their ids stay, so the
 * game's tables are asked only for rows that are new.
 */
static struct char_view last;

static void log_rows(const struct char_view *v)
{
	for (int i = 0; i < v->n; ++i)
		if (i >= last.n || last.row[i].id != v->row[i].id)
			fprintf(stderr, "[char] text 0x%x: %s / %s\n",
				v->row[i].id, v->row[i].name, v->row[i].help);
}

#if defined(MERIT)
/* the categories, from when the list last showed them */
static struct char_side cats[CHAR_SIDE];
static int ncats;

static int merit_cats_read(uint32_t w, struct char_view *v)
{
	int n = list_count(w);

	v->nside = 0;
	for (int i = 0; i < n && v->nside < CHAR_SIDE; ++i) {
		uint32_t r = list_row(w, i);
		struct char_side *s = &v->side[v->nside];

		s->id = row_id(r);
		if (s->id < 0)
			continue;
		s->dim = colour(r, COL_NAME) == GREY;
		merit_name(s->id, s->name, sizeof(s->name));
		if (v->nside >= ncats || cats[v->nside].id != s->id)
			fprintf(stderr, "[char] text 0x%x: %s\n", s->id,
				s->name);
		++v->nside;
	}
	return v->nside;
}

static void merit_rows(uint32_t w, struct char_view *v)
{
	int n = list_count(w);

	v->n = 0;
	for (int i = 0; i < n && v->n < CHAR_ROWS; ++i) {
		uint32_t r = list_row(w, i);
		struct char_row *o = &v->row[v->n];
		int id = row_id(r);

		if (id < 0)
			continue;
		if (o->id != id || !o->name[0]) {
			merit_name(id, o->name, sizeof(o->name));
			merit_help(id, o->help, sizeof(o->help));
		}
		o->id = id;
		merit_levels(id, o);
		o->up = o->cost && colour(r, COL_COST) == AFFORD;
		o->down = o->level && colour(r, COL_NAME) != GREY;
		++v->n;
	}
}

static void merit_steps(uint32_t cat_w, int in_cat)
{
	int top = up(FFXI_MODS_MERIT_TOP, "menu    merit1  ", &h_top);
	int mode = up(FFXI_MODS_MERIT_MODE, "menu    merit2  ", &h_mode);
	int spend = up(FFXI_MODS_MERIT_SPEND, "menu    merit3  ", &h_spend);
	struct yn y;

	if (spend && want.spend >= 0) {
		gamewin_menu_pick(FFXI_MODS_MERIT_SPEND, want.up ? 1 : 2);
		fprintf(stderr, "[char] merit 0x%x %s\n", want.spend,
			want.up ? "raise" : "lower");
		want.spend = -1;
		want.next = SDL_GetTicks() + STEP;
		return;
	}
	if (want.spend >= 0 && SDL_GetTicks() > want.spend_at + GIVE_UP)
		want.spend = -1;
	/* the yes or no is up, or the game is still opening a window */
	if (yn_read(&y) != YN_NONE || !step())
		return;
	if (want.leave) {
		if (spend)
			gamewin_menu_close("menu    merit3  ");
		else if (mode)
			gamewin_menu_close("menu    merit2  ");
		else if (cat_w)
			list_input(cat_w, EV_CANCEL);
		else if (top)
			/* merit1, 2 and 3 ignore a cancel (0x1014adc0) */
			gamewin_menu_close("menu    merit1  ");
		return;
	}
	if (want.mode >= 0) {
		if (mode) {
			gamewin_menu_pick(FFXI_MODS_MERIT_MODE, want.mode + 1);
			fprintf(stderr, "[char] merit mode %d\n", want.mode);
			want.mode = -1;
		} else if (spend) {
			gamewin_menu_close("menu    merit3  ");
		} else if (cat_w) {
			list_input(cat_w, EV_CANCEL);
		} else if (top) {
			gamewin_menu_pick(FFXI_MODS_MERIT_TOP, ROW_MODE);
		}
		return;
	}
	if (mode) {
		gamewin_menu_close("menu    merit2  ");
	} else if (spend && want.spend < 0) {
		/* a merit3 left from an answered or refused spend */
		gamewin_menu_close("menu    merit3  ");
	} else if (spend) {
		return;
	} else if (want.spend >= 0 && in_cat) {
		list_pick(cat_w, want.spend);
	} else if (cat_w && in_cat && want.side >= 0 && in_cat != want.side) {
		list_input(cat_w, EV_CANCEL);
	} else if (cat_w && !in_cat) {
		int to = want.side >= 0 ? want.side : ncats ? cats[0].id : -1;

		if (to >= 0 && list_pick(cat_w, to))
			want.side = to;
	} else if (!cat_w && top) {
		gamewin_menu_pick(FFXI_MODS_MERIT_TOP, ROW_MERIT1);
	}
}

static int merit_read(struct char_view *v)
{
	int top = up(FFXI_MODS_MERIT_TOP, "menu    merit1  ", &h_top);
	uint32_t w = rd32(FFXI_MODS_MERIT_CAT);
	int in_cat;

	if (!up(FFXI_MODS_MERIT_CAT, "menu    meritcat", &h_cat) ||
	    !rd32(w + WIN_MENU))
		w = 0;
	if (!top && !w) {
		ncats = 0;
		return 0;
	}
	v->kind = CHAR_MERIT;
	merit_points(v);
	in_cat = w ? rd8(w + CAT_OPEN) : 0;
	if (w && !in_cat && merit_cats_read(w, v)) {
		memcpy(cats, v->side, sizeof(cats));
		ncats = v->nside;
	}
	memcpy(v->side, cats, sizeof(cats));
	v->nside = ncats;
	v->side_on = in_cat ? in_cat : -1;
	if (w && in_cat)
		merit_rows(w, v);
	merit_steps(w, in_cat);
	return 1;
}
#endif

/* --- job points ---------------------------------------------------------- */

#if defined(JP)
static uint32_t h_jobs, h_jcat;

/*
 * The job point tables. They live with the Status menu, and their text
 * loads when the job list opens (0x10162860); this loads it the same
 * way. With no text table the game's lookups read through a null.
 */
static uint32_t jp_res(void)
{
	uint32_t res = rd32(FFXI_MODS_JP_RES);

#if defined(FFXI_MODS_JP_LOAD)
	if (res && !rd32(res + JP_TEXT))
		guest_thiscall(FFXI_MODS_JP_LOAD, res, 0, NULL);
#endif
	return res && rd32(res + JP_TEXT) ? res : 0;
}

static void jp_counts(int job, struct char_view *v)
{
	uint32_t d = FFXI_MODS_JP_DATA + (uint32_t)job * JD_JOB;

	if (!(rd8(FFXI_MODS_POINTS_FLAGS) & FLAG_JP))
		return;
	v->cp = rd16(d + JD_CP);
	v->jp = rd16(d + JD_JP);
	v->spent = rd16(d + JD_SPENT);
}

static void jp_rows(uint32_t w, struct char_view *v)
{
	uint32_t res = jp_res();
	int n = list_count(w);

	v->n = 0;
	for (int i = 0; i < n && v->n < CHAR_ROWS; ++i) {
		struct char_row *o = &v->row[v->n];
		int id = row_id(list_row(w, i));
		uint32_t rec, st;

		if (id < 0)
			continue;
		if (o->id != id || !o->name[0]) {
			raw_text(call1(FFXI_MODS_JP_NAME, res, id), o->name,
				 sizeof(o->name));
			raw_text(call1(FFXI_MODS_JP_HELP, res, id), o->help,
				 sizeof(o->help));
		}
		o->id = id;
		rec = call1(FFXI_MODS_JP_RECORD, res, id);
		st = call1(FFXI_MODS_JP_STATE, res, id);
		o->max = rec ? rd8(rec + JR_MAX) : 0;
		o->level = st ? rd16(st) & JP_LEVEL : 0;
		o->cost = st ? rd16(st) >> JP_COST_SHIFT : 0;
		o->up = o->level < o->max && o->cost && v->jp >= o->cost;
		o->down = 0;
		++v->n;
	}
}

static void jp_steps(uint32_t jobs, uint32_t jcat)
{
	int job = jcat ? rd8(jcat + JC_JOB) : -1;
	struct yn y;

	if (want.spend >= 0 && SDL_GetTicks() > want.spend_at + GIVE_UP)
		want.spend = -1;
	if (yn_read(&y) != YN_NONE || !step())
		return;
	if (want.leave) {
		if (jcat)
			list_input(jcat, EV_CANCEL);
		else if (jobs)
			list_input(jobs, EV_CANCEL);
		return;
	}
	if (jcat &&
	    (rd8(jcat + JC_PAGE) || (want.side >= 0 && job != want.side))) {
		/* the gifts page, or another job: its list opens on page 0 */
		list_input(jcat, EV_CANCEL);
	} else if (jcat && want.spend >= 0) {
		if (list_pick(jcat, want.spend))
			fprintf(stderr, "[char] job points 0x%x\n", want.spend);
		want.spend = -1;
	} else if (!jcat && jobs && want.side >= 0) {
		if (!list_pick(jobs, want.side))
			want.side = -1;
	}
}

static int jp_read(struct char_view *v)
{
	uint32_t jobs = rd32(FFXI_MODS_JP_JOBS), jcat = rd32(FFXI_MODS_JP_CATS);

	if (!up(FFXI_MODS_JP_JOBS, "menu    merit2ca", &h_jobs) ||
	    !rd32(jobs + WIN_MENU))
		jobs = 0;
	if (!up(FFXI_MODS_JP_CATS, "menu    jbpcat  ", &h_jcat) ||
	    !rd32(jcat + WIN_MENU))
		jcat = 0;
	if (!jobs && !jcat)
		return 0;
	v->kind = CHAR_JP;
	v->nside = 0;
	for (int i = 0; jobs && i < list_count(jobs) && v->nside < CHAR_SIDE;
	     ++i) {
		uint32_t r = list_row(jobs, i);
		struct char_side *s = &v->side[v->nside];

		s->id = row_id(r);
		if (s->id <= 0)
			continue;
		s->dim = colour(r, COL_NAME) == GREY;
		s->name[0] = 0;
		++v->nside;
	}
	v->side_on = jcat ? rd8(jcat + JC_JOB) : -1;
	if (v->side_on > 0)
		jp_counts(v->side_on, v);
	if (jcat && !rd8(jcat + JC_PAGE))
		jp_rows(jcat, v);
	if (want.side < 0 && !jcat)
		for (int i = 0; i < v->nside; ++i)
			if (!v->side[i].dim) {
				want.side = v->side[i].id;
				break;
			}
	jp_steps(jobs, jcat);
	return 1;
}
#endif

/* --- a checked player ---------------------------------------------------- */

#if defined(INSPECT)
static uint32_t h_inspect;

static int inspect_read(struct char_view *v)
{
	uint32_t c = rd32(FFXI_MODS_EQUIP_CTL);

	if (!c || rd8(c + EQ_MODE) != EQ_INSPECT ||
	    !up(FFXI_MODS_EQUIP_CTL, "menu    inspect ", &h_inspect))
		return 0;
	v->kind = CHAR_INSPECT;
	for (int s = 0; s < CHAR_SLOTS; ++s)
		v->equip[s] = rd16(c + EQ_ITEMS + 2 * (uint32_t)s);
	raw_text(c + EQ_NAME, v->who, sizeof(v->who));
	raw_text(c + EQ_JOBS, v->jobs, sizeof(v->jobs));
	raw_text(c + EQ_LS, v->ls, sizeof(v->ls));
	if (want.leave && step())
		gamewin_menu_cancel(FFXI_MODS_EQUIP_CTL);
	return 1;
}
#endif

/* --- fakes --------------------------------------------------------------- */

static void fake_merit_read(struct char_view *v)
{
	v->points = fake.points;
	v->limit_mode = fake.mode;
	v->nside = 0;
	for (unsigned int i = 0; i < ARRAY_SIZE(fake_cats); ++i) {
		struct char_side *s = &v->side[v->nside++];

		s->id = fake_cats[i];
		s->dim = 0;
		s->name[0] = 0;
#if defined(MERIT)
		merit_name(s->id, s->name, sizeof(s->name));
#endif
	}
	v->side_on = fake.side;
	v->n = 0;
	for (unsigned int i = 0; i < ARRAY_SIZE(fake_merits); ++i) {
		const struct fake_merit *m = &fake_merits[i];
		struct char_row *o = &v->row[v->n];

		if (m->cat != fake.side)
			continue;
#if defined(MERIT)
		if (o->id != m->id || !o->name[0]) {
			merit_name(m->id, o->name, sizeof(o->name));
			merit_help(m->id, o->help, sizeof(o->help));
		}
#endif
		o->id = m->id;
		o->level = m->level;
		o->max = m->max;
		o->cost = m->cost;
		o->up = m->cost && m->cost <= fake.points;
		o->down = m->level > 0;
		++v->n;
	}
}

static void fake_jp_read(struct char_view *v)
{
	v->nside = 0;
	for (int j = 1; j <= FAKE_JOBS; ++j) {
		struct char_side *s = &v->side[v->nside++];

		s->id = j;
		s->dim = j > FAKE_LEVEL_99;
		s->name[0] = 0;
	}
	v->side_on = fake.side;
	v->jp = fake.jp;
	v->cp = 12000;
	v->spent = 900;
	v->n = 0;
	for (int k = 0; k < FAKE_JP_CATS; ++k) {
		struct char_row *o = &v->row[v->n++];
		int id = fake.side * 32 + k;

#if defined(JP)
		if (o->id != id || !o->name[0])
			raw_text(call1(FFXI_MODS_JP_NAME, jp_res(), id),
				 o->name, sizeof(o->name));
		if (o->id != id || !o->help[0])
			raw_text(call1(FFXI_MODS_JP_HELP, jp_res(), id),
				 o->help, sizeof(o->help));
#else
		o->name[0] = o->help[0] = 0;
#endif
		o->id = id;
		o->level = fake_jp_level[fake.side][k];
		o->max = 20;
		o->cost = o->level < o->max ? o->level + 1 : 0;
		o->up = o->cost && o->cost <= fake.jp;
		o->down = 0;
	}
}

static void fake_inspect_read(struct char_view *v)
{
	memcpy(v->equip, FAKE_EQUIP, sizeof(v->equip));
	snprintf(v->who, sizeof(v->who), "Sample");
	snprintf(v->jobs, sizeof(v->jobs), "WAR99 / NIN49");
	v->ls[0] = 0;
}

static int fake_read(struct char_view *v)
{
	if (fake.back && SDL_GetTicks() < fake.back)
		return CHAR_NONE;
	if (fake.back) {
		fake.back = 0;
		fprintf(stderr, "[char] fake shown again\n");
	}
	v->kind = fake.kind;
	if (fake.kind == CHAR_MERIT)
		fake_merit_read(v);
	else if (fake.kind == CHAR_JP)
		fake_jp_read(v);
	else
		fake_inspect_read(v);
	return v->kind;
}

/* --- calls --------------------------------------------------------------- */

int char_ready(int kind)
{
	if (fake_kind() == kind)
		return 1;
	switch (kind) {
#if defined(MERIT)
	case CHAR_MERIT:
		return 1;
#endif
#if defined(JP)
	case CHAR_JP:
		return 1;
#endif
#if defined(INSPECT)
	case CHAR_INSPECT:
		return 1;
#endif
	default:
		return 0;
	}
}

static int ready_now(int kind)
{
	static const char *const KEEP[] = { "", "XI_MODS_GAME_MERIT",
					    "XI_MODS_GAME_JOBPOINT",
					    "XI_MODS_GAME_INSPECT" };

	return char_ready(kind) && !env_on(KEEP[kind]);
}

int char_read(struct char_view *v)
{
	int kind = CHAR_NONE;

	v->kind = CHAR_NONE;
	v->side_on = -1;
	v->nside = 0;
	v->n = 0;
	memcpy(v->row, last.row, sizeof(v->row));
	if (fake_kind()) {
		kind = fake_read(v);
		goto out;
	}
#if defined(INSPECT)
	if (ready_now(CHAR_INSPECT) && inspect_read(v)) {
		kind = CHAR_INSPECT;
		goto out;
	}
#endif
#if defined(JP)
	if (ready_now(CHAR_JP) && jp_read(v)) {
		kind = CHAR_JP;
		goto out;
	}
#endif
#if defined(MERIT)
	if (ready_now(CHAR_MERIT) && merit_read(v)) {
		kind = CHAR_MERIT;
		goto out;
	}
#endif
	(void)ready_now;
out:
	if (kind == CHAR_NONE) {
		uint64_t now = SDL_GetTicks();

		v->n = 0;
		want.side = want.mode = want.spend = -1;
		/*
		 * A cancel closes one window a frame or two before the one
		 * under it takes the focus again, so a leave holds until
		 * they stay gone.
		 */
		if (!want.gone)
			want.gone = now;
		if (want.leave && now - want.gone >= LEAVE_SETTLE) {
			want.leave = 0;
			fprintf(stderr, "[char] left\n");
		}
	} else {
		want.gone = 0;
	}
	v->leaving = want.leave;
	log_rows(v);
	last = *v;
	return kind;
}

void char_side(int id)
{
	if (fake_kind()) {
		fake.side = id;
		return;
	}
	want.side = id;
	want.next = 0;
}

void char_mode(int limit)
{
	if (fake_kind()) {
		fprintf(stderr, "[char] fake mode %d\n", limit);
		fake.mode = limit;
		return;
	}
	want.mode = limit;
	want.next = 0;
}

static void fake_spend(int id, int raise)
{
	if (fake.kind == CHAR_JP) {
		int *lv = &fake_jp_level[fake.side][id % 32];

		if (*lv + 1 <= fake.jp) {
			fake.jp -= *lv + 1;
			++*lv;
		}
	}
	for (unsigned int i = 0;
	     fake.kind == CHAR_MERIT && i < ARRAY_SIZE(fake_merits); ++i) {
		struct fake_merit *m = &fake_merits[i];

		if (m->id != id)
			continue;
		if (raise && m->cost && m->cost <= fake.points) {
			fake.points -= m->cost;
			m->cost = ++m->level < m->max ? m->cost + 1 : 0;
		} else if (!raise && m->level) {
			--m->level;
			m->cost = m->level + 1;
			++fake.points;
		}
	}
	fprintf(stderr, "[char] fake %s 0x%x\n", raise ? "raise" : "lower", id);
}

void char_spend(int id, int raise)
{
	if (fake_kind()) {
		fake_spend(id, raise);
		return;
	}
	want.spend = id;
	want.up = raise;
	want.spend_at = SDL_GetTicks();
	want.next = 0;
}

void char_leave(void)
{
	if (fake_kind()) {
		fake.back = SDL_GetTicks() + FAKE_AGAIN;
		fprintf(stderr, "[char] fake left\n");
		return;
	}
	want.leave = 1;
	want.spend = want.mode = -1;
	want.next = 0;
	fprintf(stderr, "[char] leaving\n");
}

int char_escape_key(void)
{
	static uint32_t keys;
	static int keys_set;
	InputEvent ev[16];
	unsigned int got;
	int lost, hit = 0;

	if (!keys_set) {
		keys = input_cursor_now(INPUT_KEYBOARD);
		keys_set = 1;
	}
	while ((got = input_events(INPUT_KEYBOARD, &keys, ev, 16, &lost)))
		for (unsigned int i = 0; i < got; ++i)
			if (ev[i].ofs == DIK_ESCAPE && ev[i].data & 0x80)
				hit = 1;
	return hit;
}
