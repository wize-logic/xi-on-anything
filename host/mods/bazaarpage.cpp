/*
 * Bazaar: the game's Set Bazaar as a screen. See bazaarpage.hpp. The
 * prices come from and go out through bazaario.c.
 *
 * The items the game lets you price are on the left, with their prices.
 * Pick one, step its price with the keys, and Set Price sends it. Clear
 * sends a price of 0, which takes the item off sale. Edit Comment opens the game's own Set
 * Bazaar, since the comment needs a keyboard.
 *
 * "Set Prices" and "Edit Comment" are pictures in the game's window, so
 * their words are written out here. "Set Price", "Clear" and the step
 * keys are ours.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "bazaario.h"
#include "bazaarpage.hpp"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The game's strings: cat 0xe (55651, help lines), 0xd (55652). */
enum {
	CAT_HELP = 0xe,
	CAT_TITLES = 0xd,
	H_GOING_PRICE = 49, /* "Set the going price of merchandise ..." */
	H_PRICES = 590,
	T_SET_BAZAAR = 15,
};

/* The Set Bazaar window's row pictures (windowps:406, 407). */
const char *const MODES[] = { "Set Prices", "Edit Comment" };
const char *const SET_PRICE = "Set Price", *const CLEAR = "Clear";

enum { NITEMS = 80, TEXT = 96, HELP = 320 };

/* Body spot ids: kind * 10000 + a number. */
enum { B_SEG = 1, B_STEP, B_KEY };
enum { K_CLEAR, K_SET };

const int STEPS[] = { 1000, 100, 10, 1, -1000, -100, -10, -1 };
const char *const STEP_TEXT[] = { "+1,000", "+100", "+10", "+1",
				  "-1,000", "-100", "-10", "-1" };

/* points */
const float PAD = 14, SEG_H = 40, GAP = 6, KEY_H = 44, STEP_H = 44;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct St {
	MenuList list;
	struct bio_item items[NITEMS];
	int nitems, sel;
	uint32_t price; /* the price being stepped */
	char names[NITEMS][TEXT], tags[NITEMS][24];
	const char *side[NITEMS], *side_tags[NITEMS];
	int wait; /* frames until the next look at the inventory */
	char crumb[64], title[TEXT], help[2][HELP];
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
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void item_name(int id, char *out, size_t n)
{
	const ResItem *r = id > 0 ? res_item((uint32_t)id) : NULL;
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

/* "12,345 G" */
void gil(uint32_t n, char *out, size_t cap)
{
	char d[16];
	size_t len, o = 0;

	snprintf(d, sizeof(d), "%u", n);
	len = strlen(d);
	for (size_t i = 0; i < len && o + 3 < cap; ++i) {
		if (i && (len - i) % 3 == 0)
			out[o++] = ',';
		out[o++] = d[i];
	}
	snprintf(out + o, cap - o, " G");
}

void read_items(void)
{
	int slot = S.sel >= 0 ? S.items[S.sel].slot : 0;

	S.nitems = bio_items(S.items, NITEMS);
	S.sel = -1;
	for (int i = 0; i < S.nitems; ++i) {
		item_name(S.items[i].id, S.names[i], sizeof(S.names[i]));
		S.tags[i][0] = 0;
		if (S.items[i].price)
			gil(S.items[i].price, S.tags[i], sizeof(S.tags[i]));
		S.side[i] = S.names[i];
		S.side_tags[i] = S.tags[i];
		if (S.items[i].slot == slot)
			S.sel = i;
	}
}

void pick(int i)
{
	S.sel = i >= 0 && i < S.nitems ? i : -1;
	S.price = S.sel >= 0 ? S.items[S.sel].price : 0;
}

/* --- drawing ------------------------------------------------------------- */

float draw_segment(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(8), w = P(150);

	for (int i = 0; i < 2; ++i)
		menu_list_body_key(&S.list, dl, B_SEG * 10000 + i, -1,
				   ImVec2(x + (float)i * (w + P(GAP)), y),
				   ImVec2(x + (float)i * (w + P(GAP)) + w,
					  y + P(SEG_H)),
				   MODES[i], i == 0, false);
	y += P(SEG_H) + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

void draw_steps(ImDrawList *dl, float x, float y, float w)
{
	float kw = (w - 3 * P(GAP)) / 4;

	for (int i = 0; i < 8; ++i) {
		float kx = x + (float)(i % 4) * (kw + P(GAP));
		float ky = y + (float)(i / 4) * (P(STEP_H) + P(GAP));

		menu_list_body_key(&S.list, dl, B_STEP * 10000 + i, -1,
				   ImVec2(kx, ky),
				   ImVec2(kx + kw, ky + P(STEP_H)),
				   STEP_TEXT[i], false, S.sel < 0);
	}
}

void draw_price(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - a.x - 2 * P(PAD);
	char t[64], most[24];
	const char *help = S.sel < 0 ? S.help[0] : S.names[S.sel];

	dl->AddText(mod_font(0), P(13), ImVec2(x, y), INK, help, NULL, w);
	y += P(40);
	draw_steps(dl, x, y, w);
	y += 2 * (P(STEP_H) + P(GAP)) + P(12);
	gil(S.price, t, sizeof(t));
	gil(BIO_MAX_PRICE, most, sizeof(most));
	mod_text(dl, true, P(18), ImVec2(x, y), w, S.sel < 0 ? DIM : WHITE, t);
	mod_text(dl, false, P(12), ImVec2(x, y + text_h(18) + P(4)), w, DIM,
		 most);
	y += text_h(18) + text_h(12) + P(20);
	{
		float kw = (w - P(GAP)) / 2;
		bool on = S.sel >= 0;

		menu_list_body_key(&S.list, dl, B_KEY * 10000 + K_CLEAR, -1,
				   ImVec2(x, y), ImVec2(x + kw, y + P(KEY_H)),
				   CLEAR, false, !on);
		menu_list_body_key(&S.list, dl, B_KEY * 10000 + K_SET, -1,
				   ImVec2(x + kw + P(GAP), y),
				   ImVec2(x + w, y + P(KEY_H)), SET_PRICE, on,
				   !on);
	}
	y += P(KEY_H) + P(12);
	dl->AddText(mod_font(0), P(12), ImVec2(x, y), DIM, S.help[1], NULL, w);
}

void step(int k)
{
	int64_t v = (int64_t)S.price + STEPS[k];

	if (S.sel < 0)
		return;
	S.price = (uint32_t)SDL_clamp(v, 0, (int64_t)BIO_MAX_PRICE);
}

void press_key(int k)
{
	if (S.sel < 0)
		return;
	if (k == K_CLEAR)
		S.price = 0;
	/* a price of 0 takes the item off sale */
	if (bio_price(S.items[S.sel].slot, S.price))
		S.wait = 15; /* the game's inventory update comes back */
}

} // namespace

bool bazaar_ready(void)
{
	return xi_game_char() && bio_ready();
}

void bazaar_open(void)
{
	S.sel = -1;
	S.price = 0;
	S.wait = 0;
	menu_list_reset(&S.list);
	read_items();
	game_text(CAT_TITLES, T_SET_BAZAAR, S.title, sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.title);
	game_text(CAT_HELP, H_GOING_PRICE, S.help[0], sizeof(S.help[0]));
	game_text(CAT_HELP, H_PRICES, S.help[1], sizeof(S.help[1]));
}

void bazaar_close(void)
{
	bio_end();
	menu_list_reset(&S.list);
}

/* Twice a second keeps up with the inventory and the prices coming back. */
void bazaar_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_items();
}

void bazaar_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float my;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side;
	v.nside = S.nitems;
	v.side_lit = S.sel;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	my = draw_segment(dl, a, b);
	draw_price(dl, ImVec2(a.x, my), b);
}

int bazaar_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return BAZAAR_BACK;
	case MENU_TAP_CLOSE:
		return BAZAAR_CLOSE;
	case MENU_TAP_SIDE:
		pick(i);
		return BAZAAR_STAY;
	case MENU_TAP_BODY:
		break;
	default:
		return BAZAAR_STAY;
	}
	switch (i / 10000) {
	case B_SEG:
		if (i % 10000 == 1) {
			/* Set Bazaar, page 2 row 5 of the game's main menu */
			mods_main_menu_row(1, 5);
			return BAZAAR_CLOSE;
		}
		break;
	case B_STEP:
		step(i % 10000);
		break;
	case B_KEY:
		press_key(i % 10000);
		break;
	default:
		break;
	}
	return BAZAAR_STAY;
}
