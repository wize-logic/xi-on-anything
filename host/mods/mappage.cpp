/*
 * Map: the game's area map with touch keys over it. See mappage.hpp. The
 * map's windows are driven through mapio.c.
 *
 * As on Region Info, the game draws the map, its menu and its help line.
 * This page adds what a finger needs:
 *  - a panel on the left with the area, the game's grid square for where
 *    you stand, and the game's three map rows as tabs. Each tab opens the
 *    game's own window for it and lists that window's rows:
 *    - Markers: the ten slots, then a slot's actions;
 *    - Wide Scan: what the scan found, then a row's actions;
 *    - Change Map: the regions, then a region's areas.
 *    A tap runs the game's row, so the game does the work.
 *  - a 44 pt pin on each place the game's cursor stops at;
 *  - a drag pans the map inside the game's bounds.
 *
 * Back and the tabs step out with the game's own Escape, which hands the
 * keys back to the window under. The game's small lists are hidden while
 * the panel lists them. A tap the map is too busy to take waits for it.
 *
 * Place and remote scan want a spot on the map: a tap there puts the
 * game's cursor on it and presses Enter. A new marker then asks for a
 * name, which a keyboard can type; any other key keeps the name it has.
 *
 * "Change Map" and the slot and scan actions are drawn as pictures in the
 * game's windows. "Change Map" is written out here; the actions show the
 * game's help line for each row in their place.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "../svc/gameui.h"
#include "mapio.h"
#include "mappage.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The game's strings: cat 0xd (55652, titles), 0xe (55651, help). */
enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	T_MAP = 8,
	T_SCAN = 78,
	T_MARKERS = 79,
	H_MARK_ACTS = 314, /* 314-316 */
	H_SCAN_ACTS = 310, /* 310-311 */
};
/* The map menu's third row, a picture in the game's window. */
const char *const CHANGE_MAP = "Change Map";

/* The main menu's Map row (page 0 row 12). */
enum { MAP_PAGE = 0, MAP_ROW = 12 };
enum { PM_ZONE = 0x32 };

enum Tab { TAB_MARKERS, TAB_SCAN, TAB_AREAS, TABS };
/* Each tab's windows: its list, then the actions on a row of it. */
const int LIST_WIN[TABS] = { MIO_MARKS, MIO_SCAN, MIO_AREAS };
const int ACTS_WIN[TABS] = { MIO_MARK_ACTS, MIO_SCAN_ACTS, -1 };
const int NACTS[TABS] = { 3, 2, 0 };
const int ACT_HELP[TABS] = { H_MARK_ACTS, H_SCAN_ACTS, 0 };

enum { NPINS = 192, NROWS = 64, NSPOTS = 16 + NROWS + NPINS, TEXT = 96 };

/* The game's windows the panel lists in their place. */
const char *const LISTS = "mapv3,mapv2,scanlist,mapscan,maplist";

/* Frames a tap waits for a busy map, and the map to come back. */
enum { PEND_FRAMES = 120, REOPEN_FRAMES = 180 };

/* points */
const float HEAD_H = 52, TAB_H = 44, KEY_H = 44, SIDE_W = 260, ROW_H = 44,
	    PIN = 44, PAD = 10, DRAG = 8, TOP = 56;

const ImU32 BAR = IM_COL32(10, 10, 10, 220), LIT = IM_COL32(38, 38, 38, 235),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    RING = IM_COL32(255, 255, 255, 200);

enum Kind { K_NONE, K_BACK, K_CLOSE, K_TAB, K_ROW, K_PIN, K_MAP, K_PANEL };

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct Row {
	char text[TEXT], tag[24];
	bool lit, dim;
};

struct St {
	int tab = -1; /* the tab shown, -1 for the map's menu */
	int want = -1; /* a tab to open once the other windows close */
	bool seen; /* the map has been up since map_open */
	int wait;
	float pt = 1, w = 1, h = 1;
	struct mio_pin pins[NPINS];
	int npins;
	Row rows[NROWS];
	int nrows;
	bool acts; /* the rows are the actions on a row */
	int rows_win; /* the window the rows are from, -1 for none */
	/* a tap waiting for the map: Enter on row, or Escape when row < 0 */
	int pend_win = -1, pend_row, pend_wait;
	int reopen; /* frames left for the map to come back after a pick */
	Spot spots[NSPOTS];
	int nspots;
	int held = -1;
	Spot press;
	ImVec2 at;
	bool dragging;
	char area[TEXT], grid[16], tabs[TABS][32];
} S;

float P(float points)
{
	return points * S.pt;
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void utf8(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw && raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		utf8(raw, out, n);
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < NSPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.dragging && S.press.kind == k &&
	       S.press.i == i;
}

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit)
{
	float th = mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, "A").y;

	dl->AddRectFilled(a, b,
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
			  lit		? LIT :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(12), ImVec2(a.x + P(PAD), (a.y + b.y - th) / 2),
		 b.x - a.x - 2 * P(PAD), lit ? WHITE : INK, t, k != K_ROW);
	spot(k, i, a, b);
}

/* --- the game's windows -------------------------------------------------- */

/* The window on top of the tab's: its actions, or its list. */
int top_window(void)
{
	for (int t = 0; t < TABS; ++t) {
		if (ACTS_WIN[t] >= 0 && mio_open(ACTS_WIN[t]))
			return ACTS_WIN[t];
		if (mio_open(LIST_WIN[t]))
			return LIST_WIN[t];
	}
	return -1;
}

/*
 * Leaves the mode the map waits in, as Escape would: a placement or scan
 * is dropped, a name is kept. Returns false when there was none.
 */
bool leave_mode(void)
{
	switch (mio_mode()) {
	case MIO_NAMING:
		return mio_back(MIO_MARKS) != 0;
	case MIO_PLACING:
	case MIO_SCANNING:
		return mio_frame_key(0) != 0;
	default:
		return false;
	}
}

int tab_of(int win)
{
	if (win < 0)
		return -1;
	for (int t = 0; t < TABS; ++t)
		if (win == LIST_WIN[t] || win == ACTS_WIN[t])
			return t;
	return -1;
}

/*
 * One step a frame towards tab S.want: close the other tab's windows, top
 * first, then run the map menu's row for it.
 */
void step_tab(void)
{
	int top = top_window();

	if (S.want < 0 || mio_busy() || leave_mode())
		return;
	if (top >= 0 && tab_of(top) == S.want) {
		S.want = -1;
		return;
	}
	if (top >= 0) {
		mio_back(top);
		return;
	}
	if (mio_open(MIO_MENU) && mio_row(MIO_MENU, S.want + 1))
		S.want = -1;
}

void read_rows(void)
{
	int top = top_window(), n;
	char raw[TEXT], num[24];

	S.tab = tab_of(top);
	S.rows_win = top;
	S.nrows = 0;
	S.acts = top >= 0 && top == ACTS_WIN[S.tab];
	if (S.tab < 0)
		return;
	if (S.acts) {
		for (int i = 0; i < NACTS[S.tab]; ++i) {
			Row *r = &S.rows[S.nrows++];

			memset(r, 0, sizeof(*r));
			game_text(CAT_HELP, ACT_HELP[S.tab] + i, r->text,
				  sizeof(r->text));
		}
		return;
	}
	if (S.tab == TAB_MARKERS) {
		for (int i = 0; i < MIO_MARKERS; ++i) {
			Row *r = &S.rows[S.nrows++];

			memset(r, 0, sizeof(*r));
			r->dim = mio_marker(i, raw, sizeof(raw)) != 1;
			utf8(raw, r->text, sizeof(r->text));
			snprintf(r->tag, sizeof(r->tag), "%d", i + 1);
		}
		return;
	}
	n = SDL_min(mio_list_count(top), NROWS);
	for (int i = 0; i < n; ++i) {
		Row *r = &S.rows[S.nrows++];

		memset(r, 0, sizeof(*r));
		r->lit = i == mio_list_cursor(top);
		for (int c = 0; c < MIO_CELLS; ++c) {
			int k = mio_list_cell(top, i, c, raw, sizeof(raw));

			if (k == MIO_NUMBER) {
				snprintf(num, sizeof(num), "[%s]", raw);
				snprintf(r->tag, sizeof(r->tag), "%s", num);
			} else if (k && !r->text[0]) {
				utf8(raw, r->text, sizeof(r->text));
			}
		}
	}
}

void read_head(void)
{
	uint32_t pm0 = xi_game_party_member(0);
	int here = pm0 ? xi_game_rd16(pm0 + PM_ZONE) : -1, shown = mio_zone();
	const ResZone *z = res_zone((uint32_t)(shown > 0 ? shown : here));
	int l = xi_game_language() == 0 ? 1 : 0;
	char raw[16];

	S.area[0] = 0;
	S.grid[0] = 0;
	if (z)
		snprintf(S.area, sizeof(S.area), "%s",
			 z->name[l] && z->name[l][0] ? z->name[l] :
			 z->name[!l]		     ? z->name[!l] :
						       "");
	/* where you stand means nothing on another area's map */
	if (shown > 0 && shown != here)
		return;
	mio_grid(raw, sizeof(raw));
	utf8(raw, S.grid, sizeof(S.grid));
}

/* Runs the waiting tap once the map takes input; drops it if stale. */
void run_pending(void)
{
	int w = S.pend_win;

	if (w < 0)
		return;
	if (--S.pend_wait <= 0) {
		S.pend_win = -1;
		return;
	}
	if (mio_busy())
		return;
	/* Back only leaves the mode; a row waits until it is left */
	if (leave_mode()) {
		if (S.pend_row < 0)
			S.pend_win = -1;
		return;
	}
	if (mio_mode() != MIO_IDLE)
		return;
	if (top_window() != w) {
		S.pend_win = -1;
		return;
	}
	S.pend_win = -1;
	if (S.pend_row < 0) {
		mio_back(w);
	} else if (w == MIO_SCAN || w == MIO_AREAS) {
		/* an area's pick closes the map and opens it on that area */
		if (w == MIO_AREAS)
			S.reopen = REOPEN_FRAMES;
		mio_list_pick(w, S.pend_row);
	} else {
		mio_row(w, S.pend_row + 1);
	}
}

void pend(int win, int row)
{
	S.pend_win = win;
	S.pend_row = row;
	S.pend_wait = PEND_FRAMES;
	run_pending();
}

void tap_row(int i)
{
	if (S.rows_win >= 0 && i >= 0 && i < S.nrows)
		pend(S.rows_win, i);
}

/* Back steps out of the game's windows before it leaves the map. */
bool step_back(void)
{
	int top = top_window();

	if (top < 0)
		return leave_mode();
	pend(top, -1);
	return true;
}

} // namespace

bool map_shown(void)
{
	return mio_ready() && mio_shown();
}

bool map_ready(void)
{
	int own;

	return mio_ready() && !mods_mog_house(&own);
}

void map_open(void)
{
	S.held = -1;
	S.dragging = false;
	S.want = -1;
	S.pend_win = -1;
	S.rows_win = -1;
	S.reopen = 0;
	S.seen = false;
	S.wait = 60;
	gameui_hide(LISTS);
	game_text(CAT_TITLES, T_MARKERS, S.tabs[TAB_MARKERS],
		  sizeof(S.tabs[0]));
	game_text(CAT_TITLES, T_SCAN, S.tabs[TAB_SCAN], sizeof(S.tabs[0]));
	snprintf(S.tabs[TAB_AREAS], sizeof(S.tabs[TAB_AREAS]), "%s",
		 CHANGE_MAP);
	if (!mio_shown()) {
		mods_map_mode(0);
		mods_main_menu_row(MAP_PAGE, MAP_ROW);
	}
}

void map_close(void)
{
	S.want = -1;
	S.held = -1;
	S.pend_win = -1;
	S.reopen = 0;
	gameui_show(LISTS);
	if (mio_shown())
		mio_close();
}

int map_frame(void)
{
	if (mio_shown()) {
		S.seen = true;
		if (S.reopen > 0)
			--S.reopen;
		run_pending();
		step_tab();
		read_rows();
		read_head();
		S.npins = mio_pins(S.pins, NPINS);
		return MAP_STAY;
	}
	S.npins = 0;
	S.nrows = 0;
	S.rows_win = -1;
	if (S.reopen > 0 && --S.reopen > 0)
		return MAP_STAY;
	if (!S.seen && --S.wait > 0)
		return MAP_STAY;
	return MAP_BACK;
}

int map_back(void)
{
	return step_back() ? MAP_STAY : MAP_BACK;
}

void map_draw(ImDrawList *dl, float w, float h, float pt)
{
	float th, top, y, tw;
	char crumb[160], t[16];

	S.pt = pt;
	S.w = w;
	S.h = h;
	S.nspots = 0;
	/* the map takes drags; keys and pins go over it */
	spot(K_MAP, 0, ImVec2(0, 0), ImVec2(w, h));
	for (int i = 0; i < S.npins; ++i) {
		const struct mio_pin *p = &S.pins[i];
		ImVec2 c(p->x * w, p->y * h);

		if (c.y < 0 || c.y > h || c.x < 0 || c.x > w)
			continue;
		spot(K_PIN, i, ImVec2(c.x - P(PIN) / 2, c.y - P(PIN) / 2),
		     ImVec2(c.x + P(PIN) / 2, c.y + P(PIN) / 2));
		if (p->sel || pressed(K_PIN, i))
			dl->AddCircle(c, P(PIN) / 2 - P(2), RING, 0, P(1.5f));
	}

	/* Left: the game's help line runs along the top, its menu at right. */
	top = P(TOP);
	dl->AddRectFilled(ImVec2(0, top), ImVec2(P(SIDE_W), h - P(PAD)), BAR);
	spot(K_PANEL, 0, ImVec2(0, top), ImVec2(P(SIDE_W), h - P(PAD)));
	game_text(CAT_TITLES, T_MAP, t, sizeof(t));
	snprintf(crumb, sizeof(crumb), "Menu / %s", t);
	th = text_h(11);
	mod_text(dl, true, P(11), ImVec2(P(PAD), top + P(6)),
		 P(SIDE_W) - 2 * P(PAD), DIM, crumb);
	tw = mod_font(1)->CalcTextSizeA(P(13), FLT_MAX, 0, S.grid).x;
	mod_text(dl, true, P(13), ImVec2(P(PAD), top + P(10) + th),
		 P(SIDE_W) - 3 * P(PAD) - tw, WHITE, S.area);
	mod_text(dl, true, P(13),
		 ImVec2(P(SIDE_W) - P(PAD) - tw, top + P(10) + th), tw + P(2),
		 INK, S.grid);
	top += P(HEAD_H);
	for (int i = 0; i < TABS; ++i) {
		float x0 = (float)i * P(SIDE_W) / TABS;

		key(dl, K_TAB, i, ImVec2(x0, top),
		    ImVec2(x0 + P(SIDE_W) / TABS, top + P(TAB_H)), S.tabs[i],
		    i == S.tab || i == S.want);
	}
	top += P(TAB_H);
	y = top;
	for (int i = 0; i < S.nrows; ++i) {
		const Row *r = &S.rows[i];
		ImVec2 ra(0, y), rb(P(SIDE_W), y + P(ROW_H));
		float gw = r->tag[0] ?
				   mod_font(1)->CalcTextSizeA(P(11), FLT_MAX, 0,
							      r->tag)
						   .x +
					   P(8) :
				   0;

		if (rb.y > h - P(PAD) - P(KEY_H))
			break;
		y += P(ROW_H);
		if (r->lit || pressed(K_ROW, i))
			dl->AddRectFilled(ra, rb,
					  r->lit ? LIT : MOD_KEY_BG_DOWN);
		if (S.tab == TAB_MARKERS && !S.acts) {
			/*
			 * The slot number, a marker for a placed slot as
			 * the game's icon, then its label if it has one.
			 */
			float mx = P(PAD) + gw + P(6);

			mod_text(dl, true, P(11),
				 ImVec2(P(PAD), ra.y + (P(ROW_H) - th) / 2), gw,
				 DIM, r->tag);
			if (!r->dim)
				dl->AddCircleFilled(ImVec2(mx,
							   ra.y + P(ROW_H) / 2),
						    P(5), WHITE);
			mod_text(dl, false, P(13),
				 ImVec2(mx + P(12),
					ra.y + (P(ROW_H) - text_h(13)) / 2),
				 P(SIDE_W) - P(PAD) - mx - P(12),
				 r->dim ? DIM : INK, r->text);
		} else {
			mod_text(dl, false, P(13),
				 ImVec2(P(PAD),
					ra.y + (P(ROW_H) - text_h(13)) / 2),
				 P(SIDE_W) - 2 * P(PAD) - gw,
				 r->lit ? WHITE : INK, r->text);
			if (gw > 0)
				mod_text(dl, true, P(11),
					 ImVec2(P(SIDE_W) - P(PAD) - gw + P(8),
						ra.y + (P(ROW_H) - th) / 2),
					 gw, DIM, r->tag);
		}
		spot(K_ROW, i, ra, rb);
	}
	y = h - P(PAD) - P(KEY_H);
	key(dl, K_BACK, 0, ImVec2(0, y), ImVec2(P(SIDE_W) / 2, y + P(KEY_H)),
	    "Back", false);
	key(dl, K_CLOSE, 0, ImVec2(P(SIDE_W) / 2, y),
	    ImVec2(P(SIDE_W), y + P(KEY_H)), "Close", false);
}

int map_pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return MAP_STAY;
		S.held = id;
		S.press = s ? *s : Spot{};
		S.at = ImVec2(x, y);
		S.dragging = false;
		return MAP_STAY;
	}
	if (id != S.held)
		return MAP_STAY;
	if (phase == MOD_MOVE) {
		bool map = S.press.kind == K_MAP || S.press.kind == K_PIN;

		if (!S.dragging && map &&
		    fabsf(x - S.at.x) + fabsf(y - S.at.y) >= P(DRAG))
			S.dragging = true;
		if (S.dragging) {
			mio_pan((x - S.at.x) / S.w, (y - S.at.y) / S.h);
			S.at = ImVec2(x, y);
		}
		return MAP_STAY;
	}
	Spot p = S.press;
	bool dragged = S.dragging;
	const Spot *over = spot_at(x, y);

	S.held = -1;
	S.press = Spot{};
	S.dragging = false;
	if (phase == MOD_CANCEL || dragged || !over || over->kind != p.kind ||
	    over->i != p.i)
		return MAP_STAY;
	switch (p.kind) {
	case K_BACK:
		return map_back();
	case K_CLOSE:
		return MAP_CLOSE;
	case K_TAB:
		if (p.i != S.tab)
			S.want = p.i;
		else if (S.acts)
			pend(ACTS_WIN[S.tab], -1);
		return MAP_STAY;
	case K_ROW:
		tap_row(p.i);
		return MAP_STAY;
	case K_PIN:
		mio_goto(p.i);
		if (mio_mode() == MIO_PLACING || mio_mode() == MIO_SCANNING)
			mio_frame_key(1);
		return MAP_STAY;
	case K_MAP:
		if ((mio_mode() == MIO_PLACING || mio_mode() == MIO_SCANNING) &&
		    mio_point(x / S.w, y / S.h))
			mio_frame_key(1);
		return MAP_STAY;
	default:
		return MAP_STAY;
	}
}
