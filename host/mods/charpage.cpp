/*
 * Merit points, job points and a checked player as a screen. See
 * charpage.hpp. The game's windows are read and driven through charwin.c.
 *
 * Merit Points: the categories on the left, the merits of the one open
 * on the right, each with - and +. The first row switches between
 * earning EXP and limit points. Job Points: the jobs on the left, the
 * categories of the one open on the right, each with +. A tap runs the
 * game's own pick, so its checks and its yes or no come with it.
 *
 * A checked player: the jobs line, the linkshell, and the equipment in
 * the game's four by four grid. A tap on a slot names its item.
 *
 * Names, help lines, the jobs line and item names are the game's. "Merit
 * Points" and "Job Points" are the Status list's labels (hub.cpp), and
 * "Mode Switch", "EXP" and "Limit Points" the Status screen's
 * (statpage.cpp). "%d P" and "%d/%d" are the game's own formats. "-" and
 * "+" are ours.
 *
 * XI_MODS_GAME_MERIT, XI_MODS_GAME_JOBPOINT and XI_MODS_GAME_INSPECT keep
 * the game's windows for that kind.
 */
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"

#include "charpage.hpp"
#include "charwin.h"
#include "menulist.hpp"
#include "mods.h"
#include "yesnoio.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	TEXT = 96,
	HELP = CHAR_HELP + 16,
	JP_MOST = 500, /* levmeri2's limits */
	CP_MOST = 30000,
	GRID = 4,
};

const char *const MERITS = "Merit Points", *const JOB_POINTS = "Job Points";
const char *const MODE = "Mode Switch";
const char *const MODES[] = { "EXP", "Limit Points" };

/*
 * Where each equipment slot sits in the game's grid, by slot: main, sub,
 * range, ammo; head, neck, ears; body, hands, rings; back, waist, legs,
 * feet.
 */
const int CELL[CHAR_SLOTS] = { 0,  1, 2,  3, 4, 8,  9,	14,
			       15, 5, 13, 6, 7, 10, 11, 12 };

/* Body spot ids: kind * 1000 + a number. */
enum { B_SLOT = 1 };

/* points */
const float PAD = 14, TILE = 64, ICON = 40, GAP = 6;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    LIT = IM_COL32(38, 38, 38, 255);

struct St {
	MenuList list;
	struct char_view v;
	int kind;
	int slot; /* the slot named under the grid, -1 none */
	MenuRow rows[CHAR_ROWS + 1];
	const char *segs[CHAR_ROWS][3];
	char level[CHAR_ROWS][16], help[CHAR_ROWS][HELP], name[CHAR_ROWS][24];
	const char *side[CHAR_SIDE];
	char jobs[CHAR_SIDE][TEXT];
	char crumb[160], note[64], item[TEXT];
	unsigned int item_id;
} S;

const char *const MINUS = "-", *const PLUS = "+";

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

bool env(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

bool ready(int kind, const char *keep, const char *fake)
{
	return char_ready(kind) && (env(fake) || !env(keep));
}

void item_name(unsigned int id, char *out, size_t n)
{
	const ResItem *r = id ? res_item(id) : NULL;
	int l = lang();

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void job_name(int id, char *out, size_t n)
{
	const ResJob *j = id > 0 ? res_job((uint32_t)id) : NULL;
	const char *t = j ? j->name[lang()] : NULL;

	snprintf(out, n, "%s", t ? t : "");
}

/* --- merits and job points ----------------------------------------------- */

int side_lit(void)
{
	for (int i = 0; i < S.v.nside; ++i)
		if (S.v.side[i].id == S.v.side_on)
			return i;
	return -1;
}

/* A merit or category row: the level, then - and + where it can move. */
void point_row(MenuRow *r, int i)
{
	const struct char_row *c = &S.v.row[i];
	bool merit = S.kind == CHAR_MERIT;

	snprintf(S.level[i], sizeof(S.level[i]), "%d/%d", c->level, c->max);
	if (c->cost)
		snprintf(S.help[i], sizeof(S.help[i]), "%d P  %s", c->cost,
			 c->help);
	else
		snprintf(S.help[i], sizeof(S.help[i]), "%s", c->help);
	snprintf(S.name[i], sizeof(S.name[i]), "0x%x", c->id);
	*r = MenuRow{};
	r->label = c->name[0] ? c->name : S.name[i];
	r->help = S.help[i];
	r->end = MENU_END_SEGMENTS;
	r->value = -1;
	r->segs = S.segs[i];
	if (merit) {
		S.segs[i][0] = MINUS;
		S.segs[i][1] = S.level[i];
		S.segs[i][2] = PLUS;
		r->nsegs = 3;
		r->grey_segs = 1u << 1 | (c->down ? 0 : 1u) |
			       (c->up ? 0 : 1u << 2);
	} else {
		S.segs[i][0] = S.level[i];
		S.segs[i][1] = PLUS;
		r->nsegs = 2;
		r->grey_segs = 1u | (c->up ? 0 : 1u << 1);
	}
}

void draw_points(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	unsigned grey = 0;
	int n = 0;
	bool merit = S.kind == CHAR_MERIT;
	const char *title = merit ? MERITS : JOB_POINTS;

	for (int i = 0; i < S.v.nside && i < CHAR_SIDE; ++i) {
		if (merit) {
			S.side[i] = S.v.side[i].name;
		} else {
			job_name(S.v.side[i].id, S.jobs[i], sizeof(S.jobs[i]));
			S.side[i] = S.jobs[i];
		}
		if (S.v.side[i].dim)
			grey |= 1u << i;
	}
	if (merit) {
		MenuRow *m = &S.rows[n++];

		*m = MenuRow{};
		m->label = MODE;
		m->help = "";
		m->end = MENU_END_SEGMENTS;
		m->value = S.v.limit_mode;
		m->segs = MODES;
		m->nsegs = 2;
		snprintf(S.note, sizeof(S.note), "%d P", S.v.points);
	} else {
		snprintf(S.note, sizeof(S.note), "%d/%d P   %d/%d", S.v.jp,
			 JP_MOST, S.v.cp, CP_MOST);
	}
	for (int i = 0; i < S.v.n; ++i)
		point_row(&S.rows[n++], i);
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", title);
	v.crumb = S.crumb;
	v.title = S.v.side_on >= 0 && side_lit() >= 0 ? S.side[side_lit()] :
							title;
	v.side_title = title;
	v.side = S.side;
	v.nside = S.v.nside;
	v.side_lit = side_lit();
	v.side_grey = grey;
	v.rows = S.rows;
	v.nrows = n;
	v.note = S.note;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
}

void tap_row(int i, int part)
{
	if (S.kind == CHAR_MERIT) {
		if (i == 0) {
			if (part == 0 || part == 1)
				char_mode(part);
			return;
		}
		--i;
	}
	if (i < 0 || i >= S.v.n || part < 0)
		return;
	if (S.kind == CHAR_MERIT && (part == 0 || part == 2))
		char_spend(S.v.row[i].id, part == 2);
	else if (S.kind == CHAR_JP && part == 1)
		char_spend(S.v.row[i].id, 1);
}

/* --- a checked player ---------------------------------------------------- */

void pick_slot(int s)
{
	S.slot = s;
	S.item_id = s >= 0 ? S.v.equip[s] : 0;
	item_name(S.item_id, S.item, sizeof(S.item));
	fprintf(stderr, "[char] slot %d: item %u %s\n", s, S.item_id, S.item);
}

void draw_tile(ImDrawList *dl, int s, ImVec2 ta)
{
	ImVec2 tb(ta.x + P(TILE), ta.y + P(TILE));
	unsigned int id = S.v.equip[s];
	ImTextureID t = id ? mod_item_icon(id) : 0;
	int spot = B_SLOT * 1000 + s;

	if (menu_list_body_pressed(&S.list, spot, -1))
		dl->AddRectFilled(ta, tb, MOD_KEY_BG_DOWN);
	else if (s == S.slot)
		dl->AddRectFilled(ta, tb, LIT);
	dl->AddRect(ta, tb, s == S.slot ? WHITE : LINE, 0, 0, P(1));
	if (t)
		dl->AddImage(ImTextureRef(t),
			     ImVec2(ta.x + (P(TILE) - P(ICON)) / 2,
				    ta.y + (P(TILE) - P(ICON)) / 2),
			     ImVec2(ta.x + (P(TILE) + P(ICON)) / 2,
				    ta.y + (P(TILE) + P(ICON)) / 2));
	if (id)
		menu_list_body_spot(&S.list, spot, -1, ta, tb, -1);
}

void draw_inspect(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float x, y, w;

	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.v.who);
	v.crumb = S.crumb;
	v.title = S.v.who;
	v.side_title = S.v.who;
	v.side = NULL;
	v.nside = 0;
	v.side_lit = 0;
	v.rows = NULL;
	v.nrows = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	x = a.x + P(PAD);
	y = a.y + P(10);
	w = b.x - a.x - 2 * P(PAD);
	mod_text(dl, true, P(15), ImVec2(x, y), w, WHITE, S.v.jobs);
	y += text_h(15) + P(6);
	if (S.v.ls[0]) {
		mod_text(dl, false, P(13), ImVec2(x, y), w, DIM, S.v.ls);
		y += text_h(13) + P(6);
	}
	y += P(8);
	for (int s = 0; s < CHAR_SLOTS; ++s) {
		int c = CELL[s];

		draw_tile(dl, s,
			  ImVec2(x + (float)(c % GRID) * (P(TILE) + P(GAP)),
				 y + (float)(c / GRID) * (P(TILE) + P(GAP))));
	}
	y += GRID * (P(TILE) + P(GAP)) + P(8);
	if (S.slot >= 0 && S.v.equip[S.slot] != S.item_id)
		pick_slot(S.slot);
	if (S.item[0])
		mod_text(dl, true, P(15), ImVec2(x, y), w, INK, S.item);
}

} // namespace

bool charpage_ready(void)
{
	return ready(CHAR_MERIT, "XI_MODS_GAME_MERIT", "XI_MODS_FAKE_MERIT") ||
	       ready(CHAR_JP, "XI_MODS_GAME_JOBPOINT",
		     "XI_MODS_FAKE_JOBPOINT") ||
	       ready(CHAR_INSPECT, "XI_MODS_GAME_INSPECT",
		     "XI_MODS_FAKE_INSPECT");
}

bool charpage_active(void)
{
	return char_read(&S.v) != CHAR_NONE && !S.v.leaving;
}

void charpage_open(void)
{
	char_read(&S.v);
	S.kind = S.v.kind;
	S.slot = -1;
	S.item[0] = 0;
	S.item_id = 0;
	menu_list_reset(&S.list);
	mods_char_hide(1);
	fprintf(stderr, "[char] open, kind %d\n", S.kind);
	if (S.kind == CHAR_INSPECT)
		fprintf(stderr, "[char] text who: %s / %s / %s\n", S.v.who,
			S.v.jobs, S.v.ls);
	/* Escape presses from before do not count */
	char_escape_key();
}

void charpage_close(void)
{
	mods_char_hide(0);
	menu_list_reset(&S.list);
}

int charpage_frame(void)
{
	struct yn y;

	if (S.v.kind != S.kind && S.v.kind != CHAR_NONE) {
		/* another kind's windows took over */
		S.kind = S.v.kind;
		S.slot = -1;
		menu_list_reset(&S.list);
	}
	if (!char_escape_key())
		return CHARPAGE_STAY;
	/* the Prompts card answers its own Escape */
	if (yn_read(&y) != YN_NONE)
		return CHARPAGE_STAY;
	fprintf(stderr, "[char] Escape: leaving\n");
	charpage_leave();
	return CHARPAGE_CLOSE;
}

void charpage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	if (S.kind == CHAR_INSPECT)
		draw_inspect(dl, a, b, pt);
	else
		draw_points(dl, a, b, pt);
}

int charpage_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
	case MENU_TAP_CLOSE:
		charpage_leave();
		return CHARPAGE_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < S.v.nside && !S.v.side[i].dim &&
		    S.v.side[i].id != S.v.side_on) {
			menu_list_rows_top(&S.list);
			char_side(S.v.side[i].id);
		}
		return CHARPAGE_STAY;
	case MENU_TAP_ROW:
		tap_row(i, S.list.part);
		return CHARPAGE_STAY;
	case MENU_TAP_BODY:
		if (i / 1000 == B_SLOT)
			pick_slot(i % 1000);
		return CHARPAGE_STAY;
	default:
		return CHARPAGE_STAY;
	}
}

void charpage_leave(void)
{
	char_leave();
}
