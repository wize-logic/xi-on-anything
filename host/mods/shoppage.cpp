/*
 * Shop: an NPC or guild shop as a screen. See shoppage.hpp. The shop is
 * read and driven through shopio.c.
 *
 * Buy and Sell on top, then the game's help line and the list: icon, name
 * and price. A tap on a row picks it in the game's list, which opens the
 * game's count window; the count shows at the foot with - and +. OK hands
 * the count back, and the game asks yes or no on the Prompts card. A row
 * the game greys takes no taps. Selling an item with no price yet asks
 * the NPC for one, as the game's own pick does.
 *
 * The title, help lines, "Cancel." and the gil item's name are the
 * game's. "Buy" and "Sell" are pictures in the game's menu, so their
 * words are written out here; "OK", "-" and "+" are ours.
 *
 * XI_MODS_GAME_SHOP=1 keeps the game's shop windows.
 */
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"

#include "menulist.hpp"
#include "mods.h"
#include "shopio.h"
#include "shoppage.hpp"
#include "yesnoio.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	/* the sources' own (0x10211bf0 on, 0x101eec10 on) */
	T_SHOP = 0xc,
	T_GUILD = 0xd,
	H_BUY = 0x2f,
	H_SELL = 0x30,
	H_GUILD_SELL = 0x33,
	H_CANCEL = 379,
	GIL_ITEM = 0xffff,
	TEXT = 96,
	HELP = 320,
};

/* The game's Buy and Sell rows (shopmain) are pictures. */
const char *const TABS[] = { "Buy", "Sell" };
const char *const OK = "OK";

/* Body spot ids: kind * 1000 + a number. */
enum { B_TAB = 1, B_ROW, B_KEY };
enum { K_LESS, K_MORE, K_OK, K_CANCEL };

/* points */
const float PAD = 14, TAB_H = 40, TAB_W = 120, GAP = 6, ROW_H = 48, ICON = 32,
	    KEY_H = 44, FOOT_H = 132, HELP_H = 40;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    LIT = IM_COL32(38, 38, 38, 255);

struct Row {
	struct shop_row r;
	char name[TEXT], price[32];
};

struct St {
	MenuList list;
	struct shop s;
	Row rows[SHOP_ROWS];
	int nrows;
	int sel; /* the row being counted, -1 none */
	int n; /* the count shown */
	bool asked; /* Buy was asked for once on opening */
	char crumb[64], title[TEXT], help[3][HELP], cancel[TEXT],
		gil_name[TEXT];
} S;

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

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
	fprintf(stderr, "[shop] text 0x%x/%d: %s\n", cat, id, out);
}

void item_name(unsigned int id, char *out, size_t n)
{
	const ResItem *r = id ? res_item(id) : NULL;
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

/* "12,345 Gil", with the gil item's own name */
void gil(long long v, char *out, size_t cap)
{
	char d[24];
	size_t len, o = 0;

	snprintf(d, sizeof(d), "%lld", v);
	len = strlen(d);
	for (size_t i = 0; i < len && o + 3 < cap; ++i) {
		if (i && (len - i) % 3 == 0)
			out[o++] = ',';
		out[o++] = d[i];
	}
	snprintf(out + o, cap - o, " %s", S.gil_name);
}

long long gil_have(void)
{
	uint32_t g = xi_game_container_item(0, 0);

	return g ? (long long)xi_game_rd32(g + 4) : 0;
}

void read_rows(void)
{
	struct shop_row r[SHOP_ROWS];
	int n = shop_rows(r, SHOP_ROWS);

	for (int i = 0; i < n; ++i) {
		Row *w = &S.rows[i];

		if (i >= S.nrows || w->r.id != r[i].id)
			item_name(r[i].id, w->name, sizeof(w->name));
		w->r = r[i];
		w->price[0] = 0;
		if (r[i].price >= 0)
			gil(r[i].price, w->price, sizeof(w->price));
	}
	S.nrows = n;
}

const char *help_line(void)
{
	if (S.s.tab == SHOP_SELL)
		return S.help[S.s.guild ? 2 : 1];
	return S.help[0];
}

/* --- drawing ------------------------------------------------------------- */

float draw_top(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(8), w = b.x - a.x - 2 * P(PAD);
	char have[40];

	for (int i = 0; i < 2; ++i) {
		float kx = x + (float)i * (P(TAB_W) + P(GAP));

		menu_list_body_key(&S.list, dl, B_TAB * 1000 + i, -1,
				   ImVec2(kx, y),
				   ImVec2(kx + P(TAB_W), y + P(TAB_H)), TABS[i],
				   S.s.tab == (i ? SHOP_SELL : SHOP_BUY),
				   S.s.counting);
	}
	gil(gil_have(), have, sizeof(have));
	{
		float tw =
			mod_font(1)->CalcTextSizeA(P(15), FLT_MAX, 0, have).x;

		mod_text(dl, true, P(15),
			 ImVec2(b.x - P(PAD) - tw,
				y + (P(TAB_H) - text_h(15)) / 2),
			 tw, WHITE, have);
	}
	y += P(TAB_H) + P(8);
	dl->AddText(mod_font(0), P(13), ImVec2(x, y), DIM, help_line(), NULL,
		    w);
	y += P(HELP_H);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

void draw_row(ImDrawList *dl, int i, ImVec2 ra, ImVec2 rb)
{
	const Row *w = &S.rows[i];
	ImTextureID t = mod_item_icon(w->r.id);
	bool dim = w->r.dim != 0, on = i == S.sel;
	int spot = B_ROW * 1000 + i;
	float x = ra.x + P(8), pw = 0;

	if (menu_list_body_pressed(&S.list, spot, -1))
		dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
	else if (on)
		dl->AddRectFilled(ra, rb, LIT);
	dl->AddLine(ImVec2(ra.x, rb.y), rb, LINE, P(1));
	if (t)
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, ra.y + (P(ROW_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    ra.y + (P(ROW_H) + P(ICON)) / 2),
			     ImVec2(0, 0), ImVec2(1, 1),
			     dim ? IM_COL32(255, 255, 255, 110) : WHITE);
	x += P(ICON) + P(10);
	if (w->price[0]) {
		pw = mod_font(0)->CalcTextSizeA(P(14), FLT_MAX, 0, w->price).x;
		dl->AddText(mod_font(0), P(14),
			    ImVec2(rb.x - P(8) - pw,
				   ra.y + (P(ROW_H) - text_h(14)) / 2),
			    dim ? DIM : INK, w->price);
	}
	mod_text(dl, on, P(14), ImVec2(x, ra.y + (P(ROW_H) - text_h(14)) / 2),
		 rb.x - P(16) - pw - x,
		 dim ? DIM :
		 on  ? WHITE :
		       INK,
		 w->name);
	if (!dim && !S.s.counting)
		menu_list_body_spot(&S.list, spot, -1, ra, rb, MENU_AREA_ROWS);
}

void draw_rows(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll = menu_list_body_area(
		&S.list, MENU_AREA_ROWS, a, b,
		(float)S.nrows * P(ROW_H) + 2 * P(PAD), false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.nrows; ++i) {
		ImVec2 ra(a.x + P(PAD),
			  a.y + P(PAD) + (float)i * P(ROW_H) - scroll);
		ImVec2 rb(b.x - P(PAD), ra.y + P(ROW_H));

		if (rb.y < a.y || ra.y > b.y)
			continue;
		draw_row(dl, i, ra, rb);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_count(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Row *w = S.sel >= 0 && S.sel < S.nrows ? &S.rows[S.sel] : NULL;
	float x = a.x + P(PAD), y = a.y + P(10), k = P(KEY_H);
	float kw = P(110), right = b.x - P(PAD);
	char t[24], total[40] = "";

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (w)
		mod_text(dl, true, P(15), ImVec2(x, y), right - x, WHITE,
			 w->name);
	y += text_h(15) + P(10);
	snprintf(t, sizeof(t), "%d / %d", S.n, S.s.most);
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_LESS, -1, ImVec2(x, y),
			   ImVec2(x + k, y + k), "-", false, S.n <= 1);
	mod_text(dl, true, P(15), ImVec2(x + k, y + (k - text_h(15)) / 2),
		 P(90), WHITE, t, true);
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_MORE, -1,
			   ImVec2(x + k + P(90), y),
			   ImVec2(x + 2 * k + P(90), y + k), "+", false,
			   S.n >= S.s.most);
	if (w && w->r.price >= 0)
		gil((long long)w->r.price * S.n, total, sizeof(total));
	mod_text(dl, true, P(15),
		 ImVec2(x + 2 * k + P(110), y + (k - text_h(15)) / 2),
		 right - 2 * kw - P(GAP) - (x + 2 * k + P(110)), INK, total);
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_CANCEL, -1,
			   ImVec2(right - 2 * kw - P(GAP), y),
			   ImVec2(right - kw - P(GAP), y + k), S.cancel, false,
			   false);
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_OK, -1,
			   ImVec2(right - kw, y), ImVec2(right, y + k), OK,
			   true, S.n <= 0);
}

void tap_row(int i)
{
	if (i < 0 || i >= S.nrows || S.rows[i].r.dim || S.s.counting)
		return;
	S.sel = i;
	shop_pick(S.rows[i].r.index);
}

void press_key(int k)
{
	switch (k) {
	case K_LESS:
		if (S.n > 1)
			--S.n;
		break;
	case K_MORE:
		if (S.n < S.s.most)
			++S.n;
		break;
	case K_OK:
		fprintf(stderr, "[shop] count %d\n", S.n);
		shop_count(S.n);
		break;
	case K_CANCEL:
		shop_count(0);
		break;
	default:
		break;
	}
}

void tap_tab(int i)
{
	int tab = i ? SHOP_SELL : SHOP_BUY;

	if (S.s.counting || tab == S.s.tab)
		return;
	S.sel = -1;
	menu_list_rows_top(&S.list);
	shop_tab(tab);
}

} // namespace

bool shoppage_ready(void)
{
	return shop_ready() &&
	       (env("XI_MODS_FAKE_SHOP") || !env("XI_MODS_GAME_SHOP"));
}

bool shoppage_active(void)
{
	return shop_read(&S.s) != 0;
}

void shoppage_open(void)
{
	S.sel = -1;
	S.n = 1;
	S.nrows = 0;
	S.asked = false;
	menu_list_reset(&S.list);
	shop_read(&S.s);
	game_text(CAT_TITLES, S.s.guild ? T_GUILD : T_SHOP, S.title,
		  sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.title);
	game_text(CAT_HELP, H_BUY, S.help[0], sizeof(S.help[0]));
	game_text(CAT_HELP, H_SELL, S.help[1], sizeof(S.help[1]));
	game_text(CAT_HELP, H_GUILD_SELL, S.help[2], sizeof(S.help[2]));
	game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
	item_name(GIL_ITEM, S.gil_name, sizeof(S.gil_name));
	mods_shop_hide(1);
	/* Escape presses from before do not count */
	shop_escape_key();
	shoppage_frame();
}

void shoppage_close(void)
{
	mods_shop_hide(0);
	S.sel = -1;
	menu_list_reset(&S.list);
}

int shoppage_frame(void)
{
	bool was = S.s.counting != 0;
	struct yn y;

	shop_read(&S.s);
	/* the menu opens first: the Buy list is the one most come for */
	if (!S.asked && S.s.open && S.s.tab == SHOP_NONE) {
		S.asked = true;
		shop_tab(SHOP_BUY);
	}
	if (S.s.counting && !was)
		S.n = S.s.count > 0 ? S.s.count : 1;
	if (S.n > S.s.most && S.s.most > 0)
		S.n = S.s.most;
	read_rows();
	if (!shop_escape_key())
		return SHOP_STAY;
	/* the Prompts card answers its own Escape */
	if (yn_read(&y) != YN_NONE) {
		fprintf(stderr, "[shop] Escape left to the prompt\n");
		return SHOP_STAY;
	}
	if (shoppage_escape()) {
		fprintf(stderr, "[shop] Escape: count cancelled\n");
		return SHOP_STAY;
	}
	fprintf(stderr, "[shop] Escape: leaving the shop\n");
	shoppage_leave();
	return SHOP_CLOSE;
}

void shoppage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float top;
	ImVec2 lb;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = NULL;
	v.nside = 0;
	v.side_lit = 0;
	v.rows = NULL;
	v.nrows = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	top = draw_top(dl, a, b);
	lb = S.s.counting ? ImVec2(b.x, b.y - P(FOOT_H)) : b;
	draw_rows(dl, ImVec2(a.x, top), lb);
	if (S.s.counting)
		draw_count(dl, ImVec2(a.x, lb.y), b);
}

int shoppage_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		if (shoppage_escape())
			return SHOP_STAY;
		shoppage_leave();
		return SHOP_CLOSE;
	case MENU_TAP_CLOSE:
		shoppage_leave();
		return SHOP_CLOSE;
	case MENU_TAP_BODY:
		break;
	default:
		return SHOP_STAY;
	}
	switch (i / 1000) {
	case B_TAB:
		tap_tab(i % 1000);
		break;
	case B_ROW:
		tap_row(i % 1000);
		break;
	case B_KEY:
		press_key(i % 1000);
		break;
	default:
		break;
	}
	return SHOP_STAY;
}

bool shoppage_escape(void)
{
	if (!S.s.counting)
		return false;
	shop_count(0);
	return true;
}

void shoppage_leave(void)
{
	shop_leave();
}
