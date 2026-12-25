/*
 * Layout: a key pad over the game's Layout mode. See layoutpage.hpp.
 *
 * The game moves the cursor and the furniture from its key actions, so
 * each key here is one of those actions (layoutio.c) for as long as the
 * finger is down. The arrows move, OK picks a piece or sets it down,
 * Rotate turns it, Cancel puts it back or leaves Layout, and View changes
 * the camera.
 *
 * The pad sits at the bottom left: the game's help line runs along the
 * top. Other mods hide while it shows. Its labels are ours, as the
 * game's are keyboard keys. A key with no binding is dim.
 *
 * While a game window of the mode is open, its rows show above the pad,
 * and a tap runs the row through that window's own input:
 *  - Layout's spot, piece and mannequin menus and Gardening's pot menus,
 *    by their help lines, as their rows are pictures with no text;
 *  - the safe picker, by the game's names and help;
 *  - the furniture, pot and seed lists, by item name, from the game's
 *    first row shown.
 * The game's windows still draw under them.
 *
 * Gardening has no pad: only the rows, a Cancel key that goes back a
 * step as the game's cancel key does, and Close. It opens no game window
 * (gardenio.c), so its steps are rows here too: the game's question
 * with its Yes and No, and lists that scroll with a drag.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "gardenio.h"
#include "layoutio.h"
#include "layoutpage.hpp"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum Kind {
	K_NONE,
	K_KEY,
	K_CLOSE,
	K_BACK,
	K_CANCEL,
	K_SAFE,
	K_MENU,
	K_ITEM,
	K_ANSWER,
};

enum {
	CAT_HELP = 0xe,
	CAT_TITLES = 0xd,
	CAT_LABELS = 9,
	CAT_QUESTIONS = 0xc,
	L_YES = 108,
	L_NO = 109,
	T_MOG_HOUSE = 9,
	T_LAYOUT = 4,
	T_GARDENING = 89,
	NSAFES = 2,
	MAX_ROWS = 6, /* within the game's list page */
	MENU_ROWS = 5,
};

/* The game's "bankmenu" rows: title and help ids. */
const struct {
	int row, title, help;
} SAFES[NSAFES] = {
	{ LAYOUTIO_MOG_SAFE, 3, 938 },
	{ LAYOUTIO_SAFE_2, 181, 939 },
};

/* Each Layout menu's help ids, by enum layoutio_menu, then row from 1. */
const int MENU_HELP[][MENU_ROWS] = {
	{ 0 },
	{ 409, 410, 411 },
	{ 412, 413, 409, 414 },
	{ 604, 412, 413, 409, 414 },
};

/* Each pot menu's help ids, "plnt1" to "plnt6", then row from 1. */
const int GARDEN_HELP[][MENU_ROWS] = {
	{ 369, 370, 371 },	     { 369, 372, 373, 371 },
	{ 374, 375, 372, 373, 371 }, { 374, 376, 372, 373, 371 },
	{ 369, 376, 371 },	     { 369, 373, 371 },
};

/* One row over a game window. */
struct Row {
	Kind kind;
	int id;
	char text[160], sub[160];
	bool off;
};

/* points */
const float KEY = 56, GAP = 6, PAD = 10, HEAD_H = 28, ROW_H = 44;

const ImU32 BAR = IM_COL32(10, 10, 10, 220), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(110, 110, 110, 255);

const char *const LABELS[LAYOUTIO_KEYS] = {
	"Up", "Down", "Left", "Right", "Rotate", "OK", "Cancel", "View",
};

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct St {
	float pt = 1;
	Spot spots[LAYOUTIO_KEYS + 2 + MAX_ROWS];
	int nspots;
	int held = -1; /* the pointer down on a key */
	Spot press;
	float drag_y;
	bool dragged; /* the press scrolled a list, so it is no tap */
	bool garden; /* Gardening's windows, with no pad */
	bool seen; /* the mode has been on since it opened */
	int wait;
	char crumb[96];
	char safe[NSAFES][40], safe_help[NSAFES][160];
	char yes[40], no[40], ask[256];
	int ask_id;
	Row rows[MAX_ROWS];
	int nrows;
} S;

float P(float points)
{
	return points * S.pt;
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

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool off)
{
	bool down = S.held >= 0 && S.press.kind == k && S.press.i == i;
	float th = mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, "A").y;

	dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(12), ImVec2(a.x + P(4), (a.y + b.y - th) / 2),
		 b.x - a.x - P(8), off ? DIM : INK, t, true);
	if (!off && S.nspots < (int)SDL_arraysize(S.spots))
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[256];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void item_name(unsigned int id, char *out, size_t n)
{
	const ResItem *r = res_item(id);
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void let_go(void);

void menu_rows(const int *help)
{
	for (int i = 0; i < MENU_ROWS && help[i]; ++i) {
		Row *r = &S.rows[S.nrows++];

		r->kind = K_MENU;
		r->id = i + 1;
		game_text(CAT_HELP, help[i], r->text, sizeof(r->text));
		r->sub[0] = 0;
		r->off = false;
	}
}

void item_rows(const struct gamewin_item *it, int n)
{
	for (int i = 0; i < n; ++i) {
		Row *r = &S.rows[S.nrows++];

		r->kind = K_ITEM;
		r->id = it[i].index;
		item_name(it[i].id, r->text, sizeof(r->text));
		r->sub[0] = 0;
		r->off = it[i].dim != 0;
	}
}

/* The game's question, on Yes, and No. */
void answer_rows(int ask)
{
	Row *r;

	if (ask != S.ask_id) {
		S.ask_id = ask;
		game_text(CAT_QUESTIONS, ask, S.ask, sizeof(S.ask));
		fprintf(stderr, "[garden] text 0x%x/%d: %s\n", CAT_QUESTIONS,
			ask, S.ask);
	}
	r = &S.rows[S.nrows++];
	*r = Row{ K_ANSWER, 1, "", "", false };
	snprintf(r->text, sizeof(r->text), "%s", S.yes);
	snprintf(r->sub, sizeof(r->sub), "%s", S.ask);
	r = &S.rows[S.nrows++];
	*r = Row{ K_ANSWER, 0, "", "", false };
	snprintf(r->text, sizeof(r->text), "%s", S.no);
}

/* The rows of whichever window of the mode is open. */
void read_rows(void)
{
	struct gamewin_item it[MAX_ROWS];
	int safe2, menu, n;
	bool safes = S.garden ? gardenio_safes(&safe2) : layoutio_safes(&safe2);

	S.nrows = 0;
	if (safes) {
		for (int i = 0; i < NSAFES; ++i) {
			Row *r = &S.rows[S.nrows++];

			r->kind = K_SAFE;
			r->id = SAFES[i].row;
			snprintf(r->text, sizeof(r->text), "%s", S.safe[i]);
			snprintf(r->sub, sizeof(r->sub), "%s", S.safe_help[i]);
			r->off = SAFES[i].row == LAYOUTIO_SAFE_2 && !safe2;
		}
		return;
	}
	if (S.garden && gardenio_ask()) {
		answer_rows(gardenio_ask());
		return;
	}
	if (S.garden) {
		menu = gardenio_menu();
		if (menu)
			menu_rows(GARDEN_HELP[menu - 1]);
		else if (gardenio_items(it, MAX_ROWS, &n))
			item_rows(it, n);
		return;
	}
	menu = layoutio_menu();
	if (menu != LAYOUTIO_MENU_NONE)
		menu_rows(MENU_HELP[menu]);
	else if (layoutio_items(it, MAX_ROWS, &n))
		item_rows(it, n);
}

void begin(int title)
{
	char mog[40], what[40];

	let_go();
	game_text(CAT_TITLES, T_MOG_HOUSE, mog, sizeof(mog));
	game_text(CAT_TITLES, title, what, sizeof(what));
	for (int i = 0; i < NSAFES; ++i) {
		game_text(CAT_TITLES, SAFES[i].title, S.safe[i],
			  sizeof(S.safe[i]));
		game_text(CAT_HELP, SAFES[i].help, S.safe_help[i],
			  sizeof(S.safe_help[i]));
	}
	game_text(CAT_LABELS, L_YES, S.yes, sizeof(S.yes));
	game_text(CAT_LABELS, L_NO, S.no, sizeof(S.no));
	S.ask_id = 0;
	snprintf(S.crumb, sizeof(S.crumb), "%s / %s", mog, what);
	S.seen = false;
	S.wait = 90; /* the row takes a few frames to open its window */
}

/* The rows, above the pad at o, w wide. Returns their height. */
float draw_rows(ImDrawList *dl, ImVec2 o, float w)
{
	float rh = P(ROW_H),
	      th = mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, "A").y;
	float h = (float)S.nrows * rh + 2 * P(PAD);

	if (!S.nrows)
		return 0;
	dl->AddRectFilled(ImVec2(o.x, o.y - h), ImVec2(o.x + w, o.y), BAR);
	for (int i = 0; i < S.nrows; ++i) {
		const Row *r = &S.rows[i];
		bool down = S.held >= 0 && S.press.kind == r->kind &&
			    S.press.i == r->id;
		ImVec2 a(o.x + P(PAD), o.y - h + P(PAD) + (float)i * rh),
			b(o.x + w - P(PAD), a.y + rh - P(2));
		float ty = r->sub[0] ? a.y + P(4) : (a.y + b.y - th) / 2;

		dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
		dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
		mod_text(dl, true, P(12), ImVec2(a.x + P(6), ty),
			 b.x - a.x - P(12), r->off ? DIM : INK, r->text);
		if (r->sub[0])
			mod_text(dl, false, P(10),
				 ImVec2(a.x + P(6), a.y + P(6) + th),
				 b.x - a.x - P(12), DIM, r->sub);
		if (!r->off && S.nspots < (int)SDL_arraysize(S.spots))
			S.spots[S.nspots++] = Spot{ r->kind, r->id, a, b };
	}
	return h + P(GAP);
}

void let_go(void)
{
	if (S.held >= 0 && S.press.kind == K_KEY)
		layoutio_hold(S.press.i, 0);
	S.held = -1;
	S.press = Spot{};
}

} // namespace

bool layout_ready(void)
{
	return layoutio_ready() != 0;
}

void layout_open(void)
{
	S.garden = false;
	begin(T_LAYOUT);
	if (!layoutio_start())
		S.wait = 0;
}

bool garden_ready(void)
{
	return gardenio_ready() != 0;
}

void garden_open(void)
{
	S.garden = true;
	begin(T_GARDENING);
	if (!gardenio_start())
		S.wait = 0;
}

void layout_close(void)
{
	let_go();
	if (!S.garden)
		layoutio_release();
}

int layout_frame(void)
{
	if (!S.garden)
		layoutio_frame();
	if (S.garden ? gardenio_on() : layoutio_on()) {
		S.seen = true;
		return LAYOUT_STAY;
	}
	if (!S.seen && --S.wait > 0)
		return LAYOUT_STAY;
	let_go();
	return LAYOUT_BACK;
}

void layout_draw(ImDrawList *dl, float w, float h, float pt,
		 struct mod_rect *hit)
{
	/* a cross of arrows, then two columns of keys beside it */
	static const int CROSS[4][2] = {
		{ LAYOUTIO_UP, 1 },
		{ LAYOUTIO_LEFT, 3 },
		{ LAYOUTIO_RIGHT, 5 },
		{ LAYOUTIO_DOWN, 7 },
	};
	static const int SIDE[4] = { LAYOUTIO_OK, LAYOUTIO_CANCEL,
				     LAYOUTIO_ROTATE, LAYOUTIO_VIEW };
	float k = P(KEY), g = P(GAP);
	/* the pad, and room in the header for Back */
	float pw = 7 * k + 5 * g + 2 * P(PAD),
	      ph = 3 * k + 2 * g + P(HEAD_H) + 2 * P(PAD);
	ImVec2 o(P(PAD), h - P(PAD) - ph);
	float th = mod_font(1)->CalcTextSizeA(P(11), FLT_MAX, 0, "A").y;
	float top = 0, kx;

	(void)w;
	S.pt = pt;
	S.nspots = 0;
	if (S.garden) {
		/* no pad: the header, with the rows above it */
		pw += 2 * k + g;
		ph = P(HEAD_H) + P(PAD);
		o = ImVec2(P(PAD), h - P(PAD) - ph);
	}
	read_rows();
	top = draw_rows(dl, ImVec2(o.x, o.y - P(GAP)), pw);
	dl->AddRectFilled(o, ImVec2(o.x + pw, o.y + ph), BAR);
	/* the header's keys, from the right: Close, Back, then Cancel */
	kx = o.x + pw - P(PAD) - 2 * k - g;
	key(dl, K_CLOSE, 0, ImVec2(kx, o.y + P(2)),
	    ImVec2(o.x + pw - P(PAD), o.y + P(HEAD_H) - P(2)), "Close", false);
	kx -= 2 * k + g;
	key(dl, K_BACK, 0, ImVec2(kx, o.y + P(2)),
	    ImVec2(kx + 2 * k, o.y + P(HEAD_H) - P(2)), "Back", false);
	if (S.garden) {
		kx -= 2 * k + g;
		key(dl, K_CANCEL, 0, ImVec2(kx, o.y + P(2)),
		    ImVec2(kx + 2 * k, o.y + P(HEAD_H) - P(2)),
		    LABELS[LAYOUTIO_CANCEL], !S.nrows);
	}
	mod_text(dl, true, P(11),
		 ImVec2(o.x + P(PAD), o.y + (P(HEAD_H) - th) / 2),
		 kx - g - o.x - P(PAD), INK, S.crumb);
	if (S.garden) {
		*hit = mod_rect{ P(PAD), h - P(PAD) - ph - top, pw, ph + top };
		return;
	}
	o = ImVec2(o.x + P(PAD), o.y + P(HEAD_H) + P(PAD));
	for (int i = 0; i < 4; ++i) {
		int c = CROSS[i][1] % 3, r = CROSS[i][1] / 3;
		ImVec2 a(o.x + (float)c * (k + g), o.y + (float)r * (k + g));

		key(dl, K_KEY, CROSS[i][0], a, ImVec2(a.x + k, a.y + k),
		    LABELS[CROSS[i][0]], !layoutio_bound(CROSS[i][0]));
	}
	for (int i = 0; i < 4; ++i) {
		ImVec2 a(o.x + 3 * (k + g) + (float)(i / 2) * (k + g),
			 o.y + (float)(i % 2) * (k + g));
		int K = SIDE[i];
		bool off = !layoutio_bound(K) ||
			   (K == LAYOUTIO_ROTATE && !layoutio_placing() &&
			    !layoutio_fake());

		key(dl, K_KEY, K, a, ImVec2(a.x + k, a.y + k), LABELS[K], off);
	}
	*hit = mod_rect{ P(PAD), h - P(PAD) - ph - top, pw, ph + top };
}

int layout_pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0 || !s)
			return LAYOUT_STAY;
		S.held = id;
		S.press = *s;
		S.drag_y = y;
		S.dragged = false;
		if (s->kind == K_KEY)
			layoutio_hold(s->i, 1);
		return LAYOUT_STAY;
	}
	if (id == S.held && phase == MOD_MOVE && S.garden &&
	    S.press.kind == K_ITEM) {
		int rows = (int)((y - S.drag_y) / P(ROW_H));

		if (rows) {
			gardenio_scroll(-rows);
			S.drag_y += (float)rows * P(ROW_H);
			S.dragged = true;
		}
	}
	if (id != S.held || phase == MOD_MOVE)
		return LAYOUT_STAY;
	Spot p = S.press;
	bool dragged = S.dragged;
	const Spot *over = spot_at(x, y);

	let_go();
	if (phase != MOD_CANCEL && p.kind == K_CLOSE && over &&
	    over->kind == K_CLOSE)
		return LAYOUT_CLOSE;
	if (phase != MOD_CANCEL && p.kind == K_BACK && over &&
	    over->kind == K_BACK)
		return LAYOUT_BACK;
	if (phase == MOD_CANCEL || dragged || !over || over->kind != p.kind ||
	    over->i != p.i)
		return LAYOUT_STAY;
	if (S.garden) {
		if (p.kind == K_ANSWER)
			gardenio_answer(p.i);
		else if (p.kind == K_CANCEL)
			gardenio_cancel();
		else if (p.kind == K_SAFE)
			gardenio_pick_safe(p.i);
		else if (p.kind == K_MENU)
			gardenio_menu_pick(gardenio_menu(), p.i);
		else if (p.kind == K_ITEM)
			gardenio_pick_item(p.i);
		return LAYOUT_STAY;
	}
	if (p.kind == K_SAFE)
		layoutio_pick_safe(p.i);
	else if (p.kind == K_MENU)
		layoutio_menu_pick(layoutio_menu(), p.i);
	else if (p.kind == K_ITEM)
		layoutio_pick_item(p.i);
	return LAYOUT_STAY;
}
