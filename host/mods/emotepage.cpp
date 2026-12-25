/*
 * Emotes: the game's Emote List as a grid of keys. See emotepage.hpp.
 * The rows, their help and the perform come from emoteio.c.
 *
 * Tap an emote to pick it; its help shows at the top as in the game's
 * help bar. Perform sends it as the game's list does, on the current
 * target. Sort opens the game's own sort options and closes the sheet,
 * leaving the game's list open under them. The game's list is muted while
 * ours shows: it still draws, so it keeps the keys and the cursor, but
 * shows nothing. Hidden, it would skip its draw and let its Sort window
 * take over.
 *
 * "Perform", "Motion only" and "With text" are ours. "Sort" is the game's
 * Option window sprite, written out here.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "emoteio.h"
#include "emotepage.hpp"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/gameui.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	CAT_HELP = 0xe,
	H_EMOTE_LIST = 928, /* "Display the Emote List." */
};

/* The game's list, hidden under ours. */
const char *const GAME_LIST = "emote", *const SORT_TAB = "abisortw";

const char *const SORT = "Sort", *const PERFORM = "Perform",
		  *const MOTION = "Motion only", *const WITH_TEXT = "With text";

enum { NROWS = 256, TEXT = 96, HELP = 320 };

/* Body spot ids: kind * 10000 + a number. */
enum { B_CELL = 1, B_KEY };
enum { K_SORT, K_MOTION, K_PERFORM };

/* points */
const float PAD = 14, CELL_H = 44, GAP = 6, KEY_H = 44, HELP_H = 40,
	    FOOT_H = 64, CELL_W = 120;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    GREY = IM_COL32(85, 85, 85, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct Row {
	char text[TEXT], help[HELP];
	bool dim, blocked;
};

struct St {
	MenuList list;
	Row rows[NROWS];
	int nrows, sel;
	bool motion;
	bool keep_game; /* closing leaves the game's list and its options */
	bool up; /* our screen shows: the game's list is muted */
	bool shown; /* the game's list has been open since ours opened */
	int shuts; /* sort tabs shut since ours opened */
	int wait; /* frames until the next look at the list */
	char crumb[64], none[HELP];
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void read_rows(void)
{
	struct eio_row r;
	int n = eio_count();

	S.nrows = 0;
	for (int i = 0; i < n && S.nrows < NROWS; ++i) {
		Row *o = &S.rows[S.nrows];

		if (!eio_row(i, &r))
			break;
		res_utf8(r.text, (size_t)-1, o->text, sizeof(o->text), 0);
		res_utf8(r.help, (size_t)-1, o->help, sizeof(o->help), 0);
		o->dim = r.dim;
		o->blocked = r.blocked;
		++S.nrows;
	}
	if (S.sel >= S.nrows)
		S.sel = -1;
}

const Row *picked(void)
{
	return S.sel >= 0 && S.sel < S.nrows ? &S.rows[S.sel] : NULL;
}

/* --- drawing ------------------------------------------------------------- */

void draw_help(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Row *r = picked();
	float y = a.y + (P(HELP_H) - text_h(13)) / 2;

	dl->AddText(mod_font(0), P(13), ImVec2(a.x + P(PAD), y), INK,
		    r && r->help[0] ? r->help : S.none, NULL,
		    b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD);
	int cols = SDL_max(1, (int)((w + P(GAP)) / (P(CELL_W) + P(GAP))));
	float cw = (w - (float)(cols - 1) * P(GAP)) / (float)cols;
	int lines = (S.nrows + cols - 1) / cols;
	float scroll = menu_list_body_area(
		&S.list, MENU_AREA_ROWS, a, b,
		(float)lines * (P(CELL_H) + P(GAP)) + 2 * P(PAD), false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.nrows; ++i) {
		const Row *r = &S.rows[i];
		ImVec2 ca(a.x + P(PAD) + (float)(i % cols) * (cw + P(GAP)),
			  a.y + P(PAD) +
				  (float)(i / cols) * (P(CELL_H) + P(GAP)) -
				  scroll);
		ImVec2 cb(ca.x + cw, ca.y + P(CELL_H));
		int spot = B_CELL * 10000 + i;
		bool on = i == S.sel;

		if (cb.y < a.y || ca.y > b.y)
			continue;
		dl->AddRectFilled(ca, cb,
				  menu_list_body_pressed(&S.list, spot, -1) ?
					  MOD_KEY_BG_DOWN :
				  on ? LIT :
				       CELL_BG);
		dl->AddRect(ca, cb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
		mod_text(dl, false, P(13),
			 ImVec2(ca.x + P(8),
				ca.y + (P(CELL_H) - text_h(13)) / 2),
			 cw - P(16),
			 r->dim ? GREY :
			 on	? WHITE :
				  INK,
			 r->text);
		menu_list_body_spot(&S.list, spot, -1, ca, cb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ids[] = { K_SORT, K_MOTION, K_PERFORM };
	const Row *r = picked();
	const char *t[] = { SORT, S.motion ? MOTION : WITH_TEXT, PERFORM };
	bool on[] = { true, true, r && !r->blocked };
	float x = a.x + P(PAD), y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	float kw = P(130), right = b.x - P(PAD);

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (r)
		mod_text(dl, false, P(13),
			 ImVec2(x, a.y + (P(FOOT_H) - text_h(13)) / 2),
			 right - x - 3 * (kw + P(GAP)), DIM, r->text);
	for (int i = 0; i < 3; ++i) {
		float kx =
			right - (float)(3 - i) * kw - (float)(2 - i) * P(GAP);

		menu_list_body_key(&S.list, dl, B_KEY * 10000 + ids[i], -1,
				   ImVec2(kx, y), ImVec2(kx + kw, y + P(KEY_H)),
				   t[i], ids[i] == K_PERFORM && on[i], !on[i]);
	}
}

/* The game's list and its sort tab draw, but show nothing, under ours. */
int game_list_test(const char *name, uint32_t win)
{
	if (!S.up)
		return GAMEUI_PASS;
	if (!strcmp(name, SORT_TAB)) {
		if (!S.keep_game)
			eio_tab_drawn(win);
		return GAMEUI_MUTE;
	}
	return !strcmp(name, GAME_LIST) ? GAMEUI_MUTE : GAMEUI_PASS;
}

void mute_game_list(void)
{
	static bool added;

	if (!added)
		added = gameui_add_test(game_list_test) == 0;
	S.up = true;
}

void press_key(int k)
{
	switch (k) {
	case K_SORT:
		if (eio_options())
			S.keep_game = true;
		break;
	case K_MOTION:
		S.motion = !S.motion;
		break;
	case K_PERFORM:
		eio_perform(S.sel, S.motion);
		break;
	default:
		break;
	}
}

} // namespace

bool emote_ready(void)
{
	return eio_ready();
}

void emote_open(void)
{
	char raw[HELP];

	S.sel = -1;
	S.wait = 0;
	S.nrows = 0;
	S.keep_game = false;
	S.shown = false;
	S.shuts = 0;
	mute_game_list();
	menu_list_reset(&S.list);
	eio_open();
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Communication");
	S.none[0] = 0;
	if (mods_game_string(CAT_HELP, H_EMOTE_LIST, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, S.none, sizeof(S.none), 0);
}

void emote_close(void)
{
	S.up = false;
	if (!S.keep_game)
		eio_close();
	menu_list_reset(&S.list);
}

/*
 * The game fills its list a frame after it opens. The game's sort options
 * can come up over it unasked, and take its keys: they are shut until our
 * Sort asks for them. When the game's list closes under us, so does ours.
 */
int emote_frame(void)
{
	if (S.keep_game)
		return EMOTE_STAY;
	/* the tab shut as the list opens is closing, so only one back counts */
	if (eio_shut_options())
		fprintf(stderr, "[emote] shut the game's sort tab (%d)\n",
			++S.shuts);
	if (eio_shown())
		S.shown = true;
	else if (S.shown)
		return EMOTE_BACK;
	if (--S.wait > 0)
		return EMOTE_STAY;
	read_rows();
	S.wait = eio_missing() ? 2 : 15;
	return EMOTE_STAY;
}

void emote_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	v.crumb = S.crumb;
	v.title = S.crumb;
	v.side_title = "";
	v.side = NULL;
	v.nside = 0;
	v.side_lit = -1;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	draw_help(dl, a, b);
	draw_grid(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)),
		  ImVec2(b.x, b.y - P(FOOT_H)));
	draw_foot(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int emote_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return EMOTE_BACK;
	case MENU_TAP_CLOSE:
		return EMOTE_CLOSE;
	case MENU_TAP_BODY:
		break;
	default:
		return EMOTE_STAY;
	}
	switch (i / 10000) {
	case B_CELL:
		if (i % 10000 >= S.nrows)
			break;
		S.sel = i % 10000;
		break;
	case B_KEY:
		press_key(i % 10000);
		if (S.keep_game)
			return EMOTE_CLOSE;
		break;
	default:
		break;
	}
	return EMOTE_STAY;
}
