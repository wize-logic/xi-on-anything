/*
 * View House: the game's View House as one list. See housepage.hpp.
 *
 * The storages on the left are the game's rows, in its order, with their
 * counts. Their names come from the game's "Move an item to your ..."
 * lines, as its rows are pictures. A storage you lack stays in the list,
 * dim as the game greys it, with no count. Pick one to see its items, read from the game's containers,
 * and the game's help line for it.
 *
 * Retrieve and Store both run the game's row, which opens the game's own bag
 * window for that storage, and close the sheet. The game's window moves
 * the items. Outside your Mog House the house storages only show.
 *
 * "Retrieve", "Store" and the counts are ours. The names and help lines
 * are the game's (string tables 0xd and 0xe).
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "houseio.h"
#include "housepage.hpp"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	T_VIEW_HOUSE = 107,
	MAX_SLOTS = 80,
	NAME = 64,
	HELP = 320,
	IT_ID = 0x0,
	IT_COUNT = 0x4,
};

const char *const RETRIEVE = "Retrieve", *const STORE = "Store";

/* Body spot ids: kind * 10000 + a number. */
enum { B_CELL = 1, B_KEY };
enum { K_RETRIEVE, K_STORE };

/* points */
const float PAD = 14, CELL_H = 44, GAP = 6, KEY_H = 44, HELP_H = 40,
	    FOOT_H = 64, CELL_W = 150, ICON = 28;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct Item {
	uint16_t id;
	uint32_t count;
	char name[NAME];
};

struct Store {
	char name[NAME], help[HELP], tag[16];
	bool grey;
	int n, max;
};

struct St {
	MenuList list;
	Store stores[HIO_ROWS];
	const char *side[HIO_ROWS], *tags[HIO_ROWS];
	Item items[MAX_SLOTS];
	int nitems, row, sel;
	bool home;
	int wait; /* frames until the next look at the bags */
	char title[NAME], crumb[96];
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[HELP];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

/*
 * A storage's full name, from the game's line for moving an item there:
 * what follows "your ", less the full stop. The short title otherwise.
 */
void store_name(const struct hio_row *r, char *out, size_t n)
{
	char line[HELP];
	const char *p, *your = NULL;
	size_t len;

	game_text(CAT_HELP, r->name, line, sizeof(line));
	for (p = strstr(line, "your "); p; p = strstr(p + 1, "your "))
		your = p + 5;
	if (!your || !*your) {
		game_text(CAT_TITLES, r->title, out, n);
		return;
	}
	len = strlen(your);
	if (len && your[len - 1] == '.')
		--len;
	snprintf(out, n, "%.*s", (int)len, your);
}

void item_name(uint16_t id, char *out, size_t n)
{
	const ResItem *r = res_item(id);
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void read_items(int bag)
{
	int max = xi_game_container_max((uint32_t)bag);

	S.nitems = 0;
	/* slot 0 holds gil */
	for (int i = 1; i < max && i <= MAX_SLOTS; ++i) {
		uint32_t it =
			xi_game_container_item((uint32_t)bag, (uint32_t)i);
		uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
		Item *o = &S.items[S.nitems];

		if (!id || id == 0xffff)
			continue;
		o->id = id;
		o->count = xi_game_rd32(it + IT_COUNT);
		item_name(id, o->name, sizeof(o->name));
		++S.nitems;
	}
	if (S.sel >= S.nitems)
		S.sel = -1;
}

void read_stores(void)
{
	int own = 0;

	S.home = mods_mog_house(&own) && own;
	for (int i = 0; i < HIO_ROWS; ++i) {
		Store *s = &S.stores[i];
		int max = xi_game_container_max((uint32_t)hio_row(i)->bag);

		s->grey = hio_grey(i) != 0;
		s->max = max > 1 ? max - 1 : 0;
		s->n = s->grey ? 0 :
				 xi_game_container_count(
					 (uint32_t)hio_row(i)->bag);
		if (s->n < 0)
			s->n = 0;
		if (s->grey)
			s->tag[0] = 0;
		else
			snprintf(s->tag, sizeof(s->tag), "%d/%d", s->n, s->max);
	}
	read_items(hio_row(S.row)->bag);
}

/* The game's window can move items: not a grey row, and home at home. */
bool can_move(void)
{
	return !S.stores[S.row].grey && (!hio_row(S.row)->home || S.home);
}

/* --- drawing ------------------------------------------------------------- */

void draw_help(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = a.y + (P(HELP_H) - text_h(13)) / 2;

	dl->AddText(mod_font(0), P(13), ImVec2(a.x + P(PAD), y), INK,
		    S.stores[S.row].help, NULL, b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
}

void draw_cell(ImDrawList *dl, int i, ImVec2 ca, ImVec2 cb)
{
	const Item *it = &S.items[i];
	ImTextureID t = mod_item_icon(it->id);
	float x = ca.x + P(8), w;
	char n[16] = "";
	bool on = i == S.sel;

	dl->AddRectFilled(ca, cb,
			  menu_list_body_pressed(&S.list, B_CELL * 10000 + i,
						 -1) ?
				  MOD_KEY_BG_DOWN :
			  on ? LIT :
			       CELL_BG);
	dl->AddRect(ca, cb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
	if (t)
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, ca.y + (P(CELL_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    ca.y + (P(CELL_H) + P(ICON)) / 2));
	x += P(ICON) + P(6);
	w = cb.x - P(8) - x;
	if (it->count > 1) {
		snprintf(n, sizeof(n), "%u", (unsigned)it->count);
		w -= mod_font(0)->CalcTextSizeA(P(11), FLT_MAX, 0, n).x + P(4);
		dl->AddText(mod_font(0), P(11),
			    ImVec2(cb.x - P(8) -
					   mod_font(0)
						   ->CalcTextSizeA(
							   P(11), FLT_MAX, 0, n)
						   .x,
				   ca.y + (P(CELL_H) - text_h(11)) / 2),
			    DIM, n);
	}
	mod_text(dl, false, P(13),
		 ImVec2(x, ca.y + (P(CELL_H) - text_h(13)) / 2), w,
		 on ? WHITE : INK, it->name);
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD);
	int cols = SDL_max(1, (int)((w + P(GAP)) / (P(CELL_W) + P(GAP))));
	float cw = (w - (float)(cols - 1) * P(GAP)) / (float)cols;
	int lines = (S.nitems + cols - 1) / cols;
	float scroll = menu_list_body_area(
		&S.list, MENU_AREA_ROWS, a, b,
		(float)lines * (P(CELL_H) + P(GAP)) + 2 * P(PAD), false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.nitems; ++i) {
		ImVec2 ca(a.x + P(PAD) + (float)(i % cols) * (cw + P(GAP)),
			  a.y + P(PAD) +
				  (float)(i / cols) * (P(CELL_H) + P(GAP)) -
				  scroll);
		ImVec2 cb(ca.x + cw, ca.y + P(CELL_H));

		if (cb.y < a.y || ca.y > b.y)
			continue;
		draw_cell(dl, i, ca, cb);
		menu_list_body_spot(&S.list, B_CELL * 10000 + i, -1, ca, cb,
				    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ids[] = { K_RETRIEVE, K_STORE };
	const char *t[] = { RETRIEVE, STORE };
	bool move = can_move();
	bool on[] = { move, move };
	float x = a.x + P(PAD), y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	float kw = P(130), right = b.x - P(PAD);

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (S.sel >= 0)
		mod_text(dl, false, P(13),
			 ImVec2(x, a.y + (P(FOOT_H) - text_h(13)) / 2),
			 right - x - 2 * (kw + P(GAP)), DIM,
			 S.items[S.sel].name);
	for (int i = 0; i < 2; ++i) {
		float kx =
			right - (float)(2 - i) * kw - (float)(1 - i) * P(GAP);

		menu_list_body_key(&S.list, dl, B_KEY * 10000 + ids[i], -1,
				   ImVec2(kx, y), ImVec2(kx + kw, y + P(KEY_H)),
				   t[i], i == 0 && on[i], !on[i]);
	}
}

} // namespace

bool house_ready(void)
{
	return hio_ready() != 0;
}

void house_open(void)
{
	S.row = 0;
	S.sel = -1;
	S.wait = 0;
	S.nitems = 0;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_VIEW_HOUSE, S.title, sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.title);
	for (int i = 0; i < HIO_ROWS; ++i) {
		Store *s = &S.stores[i];

		store_name(hio_row(i), s->name, sizeof(s->name));
		game_text(CAT_HELP, hio_row(i)->help, s->help, sizeof(s->help));
		S.side[i] = s->name;
		S.tags[i] = s->tag;
	}
	read_stores();
}

void house_close(void)
{
	menu_list_reset(&S.list);
}

/* The server answers a move a little later; look twice a second. */
void house_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_stores();
}

void house_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side;
	v.nside = HIO_ROWS;
	v.side_lit = S.row;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.tags;
	v.side_warn = 0;
	v.side_grey = 0;
	for (int i = 0; i < HIO_ROWS; ++i)
		if (S.stores[i].grey)
			v.side_grey |= 1u << i;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	draw_help(dl, a, b);
	draw_grid(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)),
		  ImVec2(b.x, b.y - P(FOOT_H)));
	draw_foot(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int house_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return HOUSE_BACK;
	case MENU_TAP_CLOSE:
		return HOUSE_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < HIO_ROWS && i != S.row) {
			S.row = i;
			S.sel = -1;
			menu_list_rows_top(&S.list);
			read_items(hio_row(i)->bag);
		}
		return HOUSE_STAY;
	case MENU_TAP_BODY:
		break;
	default:
		return HOUSE_STAY;
	}
	switch (i / 10000) {
	case B_CELL:
		if (i % 10000 < S.nitems)
			S.sel = i % 10000;
		break;
	case B_KEY:
		if (can_move() && hio_open(S.row))
			return HOUSE_CLOSE;
		break;
	default:
		break;
	}
	return HOUSE_STAY;
}
