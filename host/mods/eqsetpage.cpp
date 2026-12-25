/*
 * Edit Equip. Set: the game's sets as a list and a set's 16 slots as the
 * game's grid. See eqsetpage.hpp. Sets come from and go back through
 * eqsetio.c.
 *
 * Tap a slot for the game's Storage Options: Remove piece., Keep same
 * piece., then the gear you carry that fits the slot. A pick writes the
 * set. Change Name types the name in the game's input line (lineedit.c).
 * Use Current, Style Lock and Equip are the game's set menu rows.
 *
 * Edits wait for the game's own set windows to close, and the keys are
 * dim until then. The key words are the game's set menu pictures, written
 * out here. The slot names are ours.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "eqsetio.h"
#include "eqsetpage.hpp"
#include "lineedit.h"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The game's strings by category: 9 (table 55648), 0xd and 0xe. */
enum {
	CAT_OPTION = 9,
	CAT_TITLE = 0xd,
	CAT_HELP = 0xe,
	S_REMOVE = 275,
	S_KEEP = 276,
	T_STORAGE = 169,
	H_EQSETS = 830,
};

enum { NSLOTS = 16, NBAGS = 9, MAX_GEAR = 400, TEXT = 96, HELP = 320 };

const char *const SLOT_NAMES[NSLOTS] = {
	"Main", "Sub",	"Range", "Ammo",  "Head",  "Body",   "Hands",  "Legs",
	"Feet", "Neck", "Waist", "Ear 1", "Ear 2", "Ring 1", "Ring 2", "Back",
};

/* The slot grid's help lines (mcresed rows), by slot id. */
const int SLOT_HELP[NSLOTS] = {
	243, 247, 251, 255, 244, 245, 249, 254,
	258, 248, 250, 252, 256, 253, 257, 246,
};

/* The game's 4x4 order, row by row, as its slot grid. */
const int GRID[NSLOTS] = {
	0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8
};

/* Inventory, then wardrobes 1-8: the bags gear is worn from. */
const int BAGS[NBAGS] = { 0, 8, 10, 11, 12, 13, 14, 15, 16 };

/* The set menu's rows 2, 6, 8 and 7 (pictures in the game). */
const char *const KEYS[] = { "Change Name", "Use Current", "Style Lock",
			     "Equip" };
enum { K_NAME, K_CURRENT, K_STYLE, K_EQUIP, NKEYS };

/* Body spot kinds. */
enum {
	B_PAGE = EQSET_SPOT,
	B_SET,
	B_SLOT,
	B_PICK, /* 0 Remove, 1 Keep, then gear 2 and up */
	B_KEY,
};
enum { PICK_REMOVE, PICK_KEEP, PICK_GEAR };

const uint32_t IT_ID = 0x0;

/* points */
const float PAD = 14, GAP = 6, ROW_H = 40, KEY_H = 44, CELL_H = 52, HELP_H = 44,
	    SIDE_W = 200, SET_H = 34;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    GREY = IM_COL32(85, 85, 85, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct Gear {
	uint8_t bag, index;
	uint16_t id;
	char name[TEXT];
};

struct St {
	MenuList *list;
	int page, sel, slot;
	bool picking, editable, typing;
	int wait;
	struct eqset sets[EQSET_PER_PAGE];
	char names[EQSET_PER_PAGE][TEXT];
	char items[NSLOTS][TEXT]; /* the picked set's, by slot id */
	Gear gear[MAX_GEAR];
	int ngear, gear_slot;
	char typed[EQIO_NAME + 1];
	char page_name[32], remove[TEXT], keep[TEXT], storage[TEXT];
	char help[HELP], slot_help[NSLOTS][HELP];
} S;

float P(float points)
{
	return menu_list_pt(S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void item_name(uint16_t id, char *out, size_t n)
{
	const ResItem *r = id ? res_item(id) : NULL;
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

int set_of(int i)
{
	return S.page * EQSET_PER_PAGE + i;
}

void read_items(void)
{
	const struct eqset *s = &S.sets[S.sel];

	for (int k = 0; k < NSLOTS; ++k) {
		S.items[k][0] = 0;
		if (s->slot[k].kind == EQSET_ITEM)
			item_name(s->slot[k].id, S.items[k],
				  sizeof(S.items[k]));
		else if (s->slot[k].kind == EQSET_EMPTY)
			snprintf(S.items[k], sizeof(S.items[k]), "%s",
				 S.remove);
	}
}

void read_page(void)
{
	eqio_read(S.page, S.sets);
	for (int i = 0; i < EQSET_PER_PAGE; ++i) {
		S.names[i][0] = 0;
		if (S.sets[i].name[0])
			res_utf8(S.sets[i].name, (size_t)-1, S.names[i],
				 sizeof(S.names[i]), 0);
		/* the game's own name for a set never named */
		if (!S.names[i][0])
			snprintf(S.names[i], sizeof(S.names[i]), "Set%03d",
				 set_of(i) + 1);
	}
	snprintf(S.page_name, sizeof(S.page_name), "Set%03d-Set%03d",
		 set_of(0) + 1, set_of(EQSET_PER_PAGE - 1) + 1);
	read_items();
	S.editable = eqio_editable() != 0;
}

/* What you carry that fits the slot, as the game's Storage Options. */
void read_gear(void)
{
	S.ngear = 0;
	S.gear_slot = S.slot;
	for (int b = 0; b < NBAGS; ++b) {
		int bag = BAGS[b], cap = xi_game_container_max((uint32_t)bag);

		for (int i = 1; i <= cap && i <= 80 && S.ngear < MAX_GEAR;
		     ++i) {
			uint32_t it = xi_game_container_item((uint32_t)bag,
							     (uint32_t)i);
			uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
			const ResItem *r = id && id != 0xffff ? res_item(id) :
								NULL;
			Gear *g = &S.gear[S.ngear];

			if (!r || !r->level || !r->races ||
			    !(r->slots >> S.slot & 1))
				continue;
			g->bag = (uint8_t)bag;
			g->index = (uint8_t)i;
			g->id = id;
			item_name(id, g->name, sizeof(g->name));
			++S.ngear;
		}
	}
}

void stop_typing(void)
{
	if (S.typing)
		le_end();
	S.typing = false;
}

void write_set(const struct eqset *s)
{
	if (eqio_write(set_of(S.sel), s))
		read_page();
}

void poll_typing(void)
{
	struct eqset s;
	char t[EQIO_NAME + 1];
	int r;

	if (!S.typing)
		return;
	r = le_poll(t, sizeof(t));
	if (r == LE_TYPING) {
		snprintf(S.typed, sizeof(S.typed), "%s", t);
		return;
	}
	S.typing = false;
	if (r != LE_DONE)
		return;
	s = S.sets[S.sel];
	memset(s.name, 0, sizeof(s.name));
	snprintf(s.name, sizeof(s.name), "%s", t);
	write_set(&s);
}

void pick(int j)
{
	struct eqset s = S.sets[S.sel];

	S.picking = false;
	if (!S.editable || S.slot < 0)
		return;
	memset(&s.slot[S.slot], 0, sizeof(s.slot[S.slot]));
	if (j == PICK_REMOVE) {
		s.slot[S.slot].kind = EQSET_EMPTY;
	} else if (j == PICK_KEEP) {
		s.slot[S.slot].kind = EQSET_LEAVE;
	} else if (j - PICK_GEAR < S.ngear) {
		const Gear *g = &S.gear[j - PICK_GEAR];

		s.slot[S.slot].kind = EQSET_ITEM;
		s.slot[S.slot].bag = g->bag;
		s.slot[S.slot].index = g->index;
		s.slot[S.slot].id = g->id;
	}
	write_set(&s);
}

void press_key(int k)
{
	int set = set_of(S.sel);

	if (!S.editable)
		return;
	switch (k) {
	case K_NAME:
		if (le_active())
			break;
		if (le_begin(S.sets[S.sel].name, EQIO_NAME)) {
			S.typing = true;
			snprintf(S.typed, sizeof(S.typed), "%s",
				 S.sets[S.sel].name);
		}
		break;
	case K_CURRENT:
		if (eqio_use_current(set))
			read_page();
		break;
	case K_STYLE:
		eqio_style(set);
		break;
	case K_EQUIP:
		eqio_equip(set);
		break;
	default:
		break;
	}
}

/* --- drawing ------------------------------------------------------------- */

void cell(ImDrawList *dl, int spot, int part, ImVec2 a, ImVec2 b, bool on,
	  int area)
{
	dl->AddRectFilled(a, b,
			  menu_list_body_pressed(S.list, spot, part) ?
				  MOD_KEY_BG_DOWN :
			  on ? LIT :
			       CELL_BG);
	dl->AddRect(a, b, on ? WHITE : CELL_EDGE, 0, 0, P(1));
	menu_list_body_spot(S.list, spot, part, a, b, area);
}

float draw_head(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(6), kw = P(44), tw = P(150);

	menu_list_body_key(S.list, dl, B_PAGE * 10000, -1, ImVec2(x, y),
			   ImVec2(x + kw, y + P(ROW_H) - P(8)), "<", false,
			   S.page == 0);
	mod_text(dl, true, P(13),
		 ImVec2(x + kw + P(GAP),
			y + (P(ROW_H) - P(8) - text_h(13)) / 2),
		 tw, WHITE, S.page_name, true);
	menu_list_body_key(S.list, dl, B_PAGE * 10000 + 1, -1,
			   ImVec2(x + kw + tw + 2 * P(GAP), y),
			   ImVec2(x + 2 * kw + tw + 2 * P(GAP),
				  y + P(ROW_H) - P(8)),
			   ">", false, S.page == EQSET_PAGES - 1);
	y = a.y + P(ROW_H);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

void draw_sets(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll = menu_list_body_area(
		S.list, MENU_AREA_ROWS, a, b,
		(float)EQSET_PER_PAGE * P(SET_H) + 2 * P(GAP), false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < EQSET_PER_PAGE; ++i) {
		ImVec2 ra(a.x + P(GAP),
			  a.y + P(GAP) + (float)i * P(SET_H) - scroll);
		ImVec2 rb(b.x - P(GAP), ra.y + P(SET_H) - P(2));
		const char *t = S.typing && i == S.sel ? S.typed : NULL;
		char shown[TEXT];

		if (rb.y < a.y || ra.y > b.y)
			continue;
		cell(dl, B_SET * 10000 + i, -1, ra, rb, i == S.sel,
		     MENU_AREA_ROWS);
		shown[0] = 0;
		if (t)
			res_utf8(t, (size_t)-1, shown, sizeof(shown), 0);
		mod_text(dl, i == S.sel, P(13),
			 ImVec2(ra.x + P(8),
				ra.y + (P(SET_H) - P(2) - text_h(13)) / 2),
			 rb.x - ra.x - P(16), i == S.sel ? WHITE : INK,
			 t ? shown : S.names[i]);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(S.list, dl, MENU_AREA_ROWS);
}

void draw_help(ImDrawList *dl, ImVec2 a, float w)
{
	const char *t = S.slot >= 0 ? S.slot_help[S.slot] : S.help;

	if (S.picking)
		t = S.storage;
	dl->AddText(mod_font(0), P(13),
		    ImVec2(a.x + P(PAD), a.y + (P(HELP_H) - text_h(13)) / 2),
		    INK, t, NULL, w - 2 * P(PAD));
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD), cw = (w - 3 * P(GAP)) / 4;

	for (int n = 0; n < NSLOTS; ++n) {
		int s = GRID[n];
		ImVec2 ca(a.x + P(PAD) + (float)(n % 4) * (cw + P(GAP)),
			  a.y + P(PAD) + (float)(n / 4) * (P(CELL_H) + P(GAP)));
		ImVec2 cb(ca.x + cw, ca.y + P(CELL_H));

		cell(dl, B_SLOT * 10000 + s, -1, ca, cb, s == S.slot, -1);
		mod_text(dl, true, P(10), ImVec2(ca.x + P(6), ca.y + P(5)),
			 cw - P(12), DIM, SLOT_NAMES[s]);
		mod_text(dl, false, P(13),
			 ImVec2(ca.x + P(6), cb.y - text_h(13) - P(6)),
			 cw - P(12), S.items[s][0] ? WHITE : GREY, S.items[s]);
	}
}

void draw_pick(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	int n = PICK_GEAR + S.ngear;
	float w = b.x - a.x - 2 * P(PAD), cw = (w - P(GAP)) / 2;
	float scroll = menu_list_body_area(
		S.list, MENU_AREA_BODY2, a, b,
		(float)((n + 1) / 2) * (P(ROW_H) + P(GAP)) + 2 * P(PAD), false);

	dl->PushClipRect(a, b, true);
	for (int j = 0; j < n; ++j) {
		ImVec2 ca(a.x + P(PAD) + (float)(j % 2) * (cw + P(GAP)),
			  a.y + P(PAD) + (float)(j / 2) * (P(ROW_H) + P(GAP)) -
				  scroll);
		ImVec2 cb(ca.x + cw, ca.y + P(ROW_H));
		const char *t = j == PICK_REMOVE ? S.remove :
				j == PICK_KEEP	 ? S.keep :
						   S.gear[j - PICK_GEAR].name;

		if (cb.y < a.y || ca.y > b.y)
			continue;
		cell(dl, B_PICK * 10000 + j, -1, ca, cb, false,
		     MENU_AREA_BODY2);
		mod_text(dl, j < PICK_GEAR, P(13),
			 ImVec2(ca.x + P(8),
				ca.y + (P(ROW_H) - text_h(13)) / 2),
			 cw - P(16), j < PICK_GEAR ? DIM : WHITE, t);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(S.list, dl, MENU_AREA_BODY2);
}

void draw_keys(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD);
	float kw = (w - 3 * P(GAP)) / NKEYS, y = b.y - P(PAD) - P(KEY_H);

	for (int i = 0; i < NKEYS; ++i)
		menu_list_body_key(
			S.list, dl, B_KEY * 10000 + i, -1,
			ImVec2(x + (float)i * (kw + P(GAP)), y),
			ImVec2(x + (float)i * (kw + P(GAP)) + kw, y + P(KEY_H)),
			KEYS[i], i == K_EQUIP && S.editable, !S.editable);
}

} // namespace

bool eqset_ready(void)
{
	return eqio_ready() != 0;
}

void eqset_open(MenuList *l)
{
	S.list = l;
	S.sel = 0;
	S.slot = -1;
	S.picking = false;
	S.typing = false;
	S.wait = 0;
	game_text(CAT_OPTION, S_REMOVE, S.remove, sizeof(S.remove));
	game_text(CAT_OPTION, S_KEEP, S.keep, sizeof(S.keep));
	game_text(CAT_TITLE, T_STORAGE, S.storage, sizeof(S.storage));
	game_text(CAT_HELP, H_EQSETS, S.help, sizeof(S.help));
	for (int k = 0; k < NSLOTS; ++k)
		game_text(CAT_HELP, SLOT_HELP[k], S.slot_help[k],
			  sizeof(S.slot_help[k]));
	read_page();
}

void eqset_close(void)
{
	stop_typing();
	S.picking = false;
}

/* The game's set windows can change a set at any time. */
void eqset_frame(void)
{
	poll_typing();
	if (S.picking && S.gear_slot != S.slot)
		read_gear();
	if (--S.wait > 0)
		return;
	S.wait = 15;
	read_page();
}

void eqset_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = draw_head(dl, a, b),
	      side = SDL_min(P(SIDE_W), (b.x - a.x) * 0.32f);
	float keys_y = b.y - 2 * P(PAD) - P(KEY_H);
	ImVec2 r(a.x + side, y);

	draw_sets(dl, ImVec2(a.x, y), ImVec2(r.x, keys_y));
	dl->AddLine(ImVec2(r.x, y), ImVec2(r.x, keys_y), LINE, P(1));
	draw_help(dl, r, b.x - r.x);
	r.y += P(HELP_H);
	dl->AddLine(r, ImVec2(b.x, r.y), LINE, P(1));
	if (S.picking)
		draw_pick(dl, r, ImVec2(b.x, keys_y));
	else
		draw_grid(dl, r, ImVec2(b.x, keys_y));
	dl->AddLine(ImVec2(a.x, keys_y), ImVec2(b.x, keys_y), LINE, P(1));
	draw_keys(dl, a, b);
}

void eqset_tap(int spot)
{
	int i = spot % 10000;

	switch (spot / 10000) {
	case B_PAGE:
		stop_typing();
		S.page = SDL_clamp(S.page + (i ? 1 : -1), 0, EQSET_PAGES - 1);
		S.sel = 0;
		S.slot = -1;
		S.picking = false;
		read_page();
		break;
	case B_SET:
		stop_typing();
		S.sel = i;
		S.slot = -1;
		S.picking = false;
		read_items();
		break;
	case B_SLOT:
		S.slot = i;
		S.picking = S.editable;
		S.gear_slot = -1;
		break;
	case B_PICK:
		pick(i);
		break;
	case B_KEY:
		press_key(i);
		break;
	default:
		break;
	}
}

bool eqset_back(void)
{
	if (S.typing) {
		stop_typing();
		return true;
	}
	if (!S.picking)
		return false;
	S.picking = false;
	return true;
}
