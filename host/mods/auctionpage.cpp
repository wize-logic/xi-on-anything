/*
 * Auction: the auction house as a screen. See auctionpage.hpp. The
 * windows are read and driven through auctionio.c.
 *
 * Bid, Sell and Sales Status on the left, as the game's first menu.
 *
 *  - Bid: the category tree as a list to drill down. A last row lists
 *    its items: icon, name, and how many are on sale. A tap on an item
 *    opens its menu at the foot: Price History and Bid.
 *  - Sell: your items. A tap asks for a price.
 *  - Sales Status: your own sales, with Price History and Stop Sale.
 *
 * A price goes in on a keypad at the foot, in place of the game's gil
 * window. OK hands it back, and the game asks yes or no on the Prompts
 * card.
 *
 * Labels are the client's row sprites (ROM/119/51.DAT); help lines, the
 * title, state lines, "Cancel." and the arrow between seller and buyer
 * are the game's text. "OK", "<" (delete a digit) and "x" before a stack
 * size are ours.
 *
 * XI_MODS_GAME_AUCTION=1 keeps the game's windows.
 */
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "imgui.h"

#include "auctionio.h"
#include "auctionpage.hpp"
#include "menulist.hpp"
#include "mods.h"
#include "yesnoio.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	CAT_LABELS = 9,
	CAT_HELP = 0xe,
	CAT_TITLES = 0xd,
	T_AUCTION = 0x12,
	L_ARROW = 0x3b,
	H_CANCEL = 379,
	GIL_ITEM = 0xffff,
	TEXT = 96,
	HELP = 320,
	SECTIONS = 3,
	MAX_ENTRIES = 16,
	DIGITS = 11, /* 1-9, 0 and delete */
};

/* auc3's and auc4's rows (the client's sprites) */
const char *const HISTORY = "Price History", *const BID = "Bid",
		  *const STOP = "Stop Sale";
const char *const OK = "OK", *const DEL = "<";

/* Body spot ids: kind * 1000 + a number. */
enum { B_ROW = 1, B_KEY, B_DIGIT };
enum { K_HISTORY, K_ACT, K_OK, K_CANCEL };

/* points */
const float PAD = 14, ROW_H = 54, ICON = 32, GAP = 6, KEY_H = 44,
	    MENU_FOOT = 110, PAD_FOOT = 170, HELP_H = 36;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    LIT = IM_COL32(38, 38, 38, 255);

struct Row {
	unsigned int icon;
	bool dim;
	char label[TEXT], sub[HELP], right[40];
};

struct St {
	MenuList list;
	struct auc_view v;
	int section; /* auc1's row, less 1 */
	int node; /* the tree's menu shown under Bid */
	int sel; /* the row of the item menu, -1 none */
	long long amount; /* the keypad's */
	bool was_gil;
	Row rows[AUC_ROWS];
	int nrows;
	char title[TEXT], crumb[256], cancel[TEXT], arrow[16], gil_name[TEXT];
	char leaf[TEXT], help[HELP];
	/* help lines and state lines, by id, read once */
	int text_id[64];
	char text[64][HELP];
	int ntext;
} S;

const char *SECTION[SECTIONS];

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
	fprintf(stderr, "[auction] text 0x%x/%d: %s\n", cat, id, out);
}

/* A help line (table 0xe), read and logged once. */
const char *help_text(int id)
{
	for (int i = 0; i < S.ntext; ++i)
		if (S.text_id[i] == id)
			return S.text[i];
	if (S.ntext >= (int)(sizeof(S.text_id) / sizeof(S.text_id[0])))
		return "";
	S.text_id[S.ntext] = id;
	game_text(CAT_HELP, id, S.text[S.ntext], sizeof(S.text[0]));
	return S.text[S.ntext++];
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

int stack_size(unsigned int id)
{
	const ResItem *r = id ? res_item(id) : NULL;

	return r ? r->stack : 0;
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

bool up(int win)
{
	return S.v.up >> win & 1;
}

bool item_menu(void)
{
	return (up(AUC_ITEM) || up(AUC_MINE)) && S.v.list != AUC_LIST_HISTORY;
}

/* --- rows ---------------------------------------------------------------- */

void tree_rows(void)
{
	const struct auc_entry *e;
	int n = auc_menu(S.node, &e);

	for (int i = 0; i < n && i < AUC_ROWS; ++i) {
		Row *r = &S.rows[i];

		*r = Row{};
		snprintf(r->label, sizeof(r->label), "%s", e[i].label);
		snprintf(r->sub, sizeof(r->sub), "%s", help_text(e[i].help));
	}
	S.nrows = n;
}

void list_rows(void)
{
	for (int i = 0; i < S.v.n && i < AUC_ROWS; ++i) {
		const struct auc_row *a = &S.v.row[i];
		Row *r = &S.rows[i];

		*r = Row{};
		r->icon = a->id;
		r->dim = a->dim != 0;
		item_name(a->id, r->label, sizeof(r->label));
		switch (S.v.list) {
		case AUC_LIST_ITEMS:
			if (a->stack)
				snprintf(r->sub, sizeof(r->sub), "x%d",
					 stack_size(a->id));
			snprintf(r->right, sizeof(r->right), "%d", a->stock);
			break;
		case AUC_LIST_MINE:
			if (a->status)
				snprintf(r->sub, sizeof(r->sub), "%s",
					 help_text(a->status));
			gil(a->price, r->right, sizeof(r->right));
			break;
		case AUC_LIST_HISTORY: {
			char s[64], b[64];
			time_t t = (time_t)a->date;
			struct tm *tm = gmtime(&t);

			r->icon = 0;
			res_utf8(a->seller, (size_t)-1, s, sizeof(s), 0);
			res_utf8(a->buyer, (size_t)-1, b, sizeof(b), 0);
			snprintf(r->label, sizeof(r->label), "%s %s %s", s,
				 S.arrow, b);
			if (tm)
				strftime(r->sub, sizeof(r->sub), "%Y/%m/%d",
					 tm);
			gil(a->price, r->right, sizeof(r->right));
			break;
		}
		default:
			break;
		}
	}
	S.nrows = S.v.n;
}

void make_rows(void)
{
	static int last_list = -1, last_n = -1, last_node = -1;

	if (S.v.list != AUC_LIST_NONE)
		list_rows();
	else if (S.section == 0)
		tree_rows();
	else
		S.nrows = 0;
	if (S.v.list != last_list || S.nrows != last_n || S.node != last_node) {
		for (int i = 0; i < S.nrows; ++i)
			fprintf(stderr, "[auction] row %d: %s / %s / %s\n", i,
				S.rows[i].label, S.rows[i].sub,
				S.rows[i].right);
		last_list = S.v.list;
		last_n = S.nrows;
		last_node = S.node;
	}
}

/* --- drawing ------------------------------------------------------------- */

void draw_row(ImDrawList *dl, int i, ImVec2 ra, ImVec2 rb)
{
	const Row *w = &S.rows[i];
	ImTextureID t = w->icon ? mod_item_icon(w->icon) : 0;
	int spot = B_ROW * 1000 + i;
	float x = ra.x + P(8), rw = 0, y = ra.y + P(8);

	if (menu_list_body_pressed(&S.list, spot, -1))
		dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
	else if (i == S.sel && item_menu())
		dl->AddRectFilled(ra, rb, LIT);
	dl->AddLine(ImVec2(ra.x, rb.y), rb, LINE, P(1));
	if (t) {
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, ra.y + (P(ROW_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    ra.y + (P(ROW_H) + P(ICON)) / 2),
			     ImVec2(0, 0), ImVec2(1, 1),
			     w->dim ? IM_COL32(255, 255, 255, 110) : WHITE);
		x += P(ICON) + P(10);
	}
	if (w->right[0]) {
		rw = mod_font(0)->CalcTextSizeA(P(14), FLT_MAX, 0, w->right).x;
		dl->AddText(mod_font(0), P(14),
			    ImVec2(rb.x - P(8) - rw,
				   ra.y + (P(ROW_H) - text_h(14)) / 2),
			    w->dim ? DIM : INK, w->right);
	}
	mod_text(dl, true, P(14), ImVec2(x, y), rb.x - P(16) - rw - x,
		 w->dim ? DIM : WHITE, w->label);
	if (w->sub[0])
		mod_text(dl, false, P(12), ImVec2(x, y + text_h(14) + P(4)),
			 rb.x - P(16) - rw - x, DIM, w->sub);
	if (!w->dim && !S.v.gil && S.v.list != AUC_LIST_HISTORY)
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

void key(ImDrawList *dl, int k, ImVec2 a, ImVec2 b, const char *t, bool lit,
	 bool off)
{
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + k, -1, a, b, t, lit,
			   off);
}

void draw_menu_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Row *w = S.sel >= 0 && S.sel < S.nrows ? &S.rows[S.sel] : NULL;
	float x = a.x + P(PAD), y = a.y + P(10), right = b.x - P(PAD);
	float kw = (right - x - P(GAP)) / 2;

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (w)
		mod_text(dl, true, P(15), ImVec2(x, y), right - x, WHITE,
			 w->label);
	y += text_h(15) + P(10);
	key(dl, K_HISTORY, ImVec2(x, y), ImVec2(x + kw, y + P(KEY_H)), HISTORY,
	    false, S.v.busy);
	key(dl, K_ACT, ImVec2(x + kw + P(GAP), y), ImVec2(right, y + P(KEY_H)),
	    up(AUC_MINE) ? STOP : BID, true, S.v.busy);
}

void draw_keypad(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(10), right = b.x - P(PAD);
	float dw = (right - x - (DIGITS - 1) * P(GAP)) / DIGITS;
	float kw = P(110);
	char t[48], most[48], line[112];

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	gil(S.amount, t, sizeof(t));
	gil(S.v.gil_most, most, sizeof(most));
	snprintf(line, sizeof(line), "%s / %s", t, most);
	mod_text(dl, true, P(17), ImVec2(x, y), right - x, WHITE, line);
	y += text_h(17) + P(10);
	for (int d = 0; d < DIGITS; ++d) {
		char lab[4];
		float kx = x + (float)d * (dw + P(GAP));

		if (d < 10)
			snprintf(lab, sizeof(lab), "%d", (d + 1) % 10);
		else
			snprintf(lab, sizeof(lab), "%s", DEL);
		menu_list_body_key(&S.list, dl, B_DIGIT * 1000 + d, -1,
				   ImVec2(kx, y), ImVec2(kx + dw, y + P(KEY_H)),
				   lab, false, false);
	}
	y += P(KEY_H) + P(GAP);
	key(dl, K_CANCEL, ImVec2(right - 2 * kw - P(GAP), y),
	    ImVec2(right - kw - P(GAP), y + P(KEY_H)), S.cancel, false, false);
	key(dl, K_OK, ImVec2(right - kw, y), ImVec2(right, y + P(KEY_H)), OK,
	    true, S.amount <= 0);
}

const char *help_line(void)
{
	if (S.v.gil)
		return "";
	if (S.v.list == AUC_LIST_NONE && S.section > 0)
		return help_text(S.section == 1 ? 516 : 517);
	return S.help;
}

/* --- taps ---------------------------------------------------------------- */

void tap_row(int i)
{
	const struct auc_entry *e;
	int n;

	if (i < 0 || i >= S.nrows || S.rows[i].dim || S.v.gil)
		return;
	if (S.v.list == AUC_LIST_ITEMS || S.v.list == AUC_LIST_MINE) {
		S.sel = i;
		auc_item(S.v.row[i].index);
		return;
	}
	if (S.v.list == AUC_LIST_SELL) {
		S.sel = i;
		auc_sell_pick(S.v.row[i].index);
		return;
	}
	if (S.v.list != AUC_LIST_NONE || S.section != 0)
		return;
	n = auc_menu(S.node, &e);
	if (i >= n)
		return;
	if (e[i].child >= 0) {
		S.node = e[i].child;
		menu_list_rows_top(&S.list);
		return;
	}
	snprintf(S.leaf, sizeof(S.leaf), "%s", e[i].label);
	snprintf(S.help, sizeof(S.help), "%s", help_text(e[i].help));
	S.sel = -1;
	menu_list_rows_top(&S.list);
	auc_browse(S.node, e[i].row);
}

void press_digit(int d)
{
	if (d == 10) {
		S.amount /= 10;
		return;
	}
	if (S.amount * 10 + (d + 1) % 10 <= S.v.gil_most)
		S.amount = S.amount * 10 + (d + 1) % 10;
}

void press_key(int k)
{
	switch (k) {
	case K_HISTORY:
		auc_item_row(1);
		break;
	case K_ACT:
		auc_item_row(2);
		break;
	case K_OK:
		fprintf(stderr, "[auction] price %lld\n", S.amount);
		auc_gil((int)S.amount);
		break;
	case K_CANCEL:
		auc_gil(0);
		break;
	default:
		break;
	}
}

void pick_section(int s)
{
	S.section = s;
	S.sel = -1;
	S.leaf[0] = 0;
	menu_list_rows_top(&S.list);
	if (s == 0) {
		S.node = AUC_CATS;
		auc_back_to(AUC_TOP);
	} else {
		auc_top(s + 1);
	}
}

/* Back one step. Returns false when there is none: leave. */
bool back(void)
{
	int p;

	if (S.v.gil) {
		auc_gil(0);
	} else if (S.v.list == AUC_LIST_HISTORY) {
		auc_back_to(AUC_ITEM);
	} else if (item_menu()) {
		S.sel = -1;
		auc_back_to(AUC_LIST);
	} else if (S.v.list != AUC_LIST_NONE) {
		S.leaf[0] = 0;
		auc_back_to(AUC_TOP);
		if (S.section != 0)
			return false;
	} else if (S.section == 0 && (p = auc_parent(S.node)) > AUC_TOP) {
		S.node = p;
	} else {
		return false;
	}
	menu_list_rows_top(&S.list);
	return true;
}

void leave(void)
{
	auc_leave();
}

} // namespace

bool auctionpage_ready(void)
{
	return auc_ready() &&
	       (env("XI_MODS_FAKE_AUCTION") || !env("XI_MODS_GAME_AUCTION"));
}

bool auctionpage_active(void)
{
	return auc_read(&S.v) && !S.v.leaving;
}

void auctionpage_open(void)
{
	static const struct auc_entry *top;

	auc_menu(AUC_TOP, &top);
	for (int i = 0; i < SECTIONS; ++i)
		SECTION[i] = top[i].label;
	S.section = 0;
	S.node = AUC_CATS;
	S.sel = -1;
	S.leaf[0] = 0;
	S.help[0] = 0;
	S.amount = 0;
	S.was_gil = false;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_AUCTION, S.title, sizeof(S.title));
	game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
	game_text(CAT_LABELS, L_ARROW, S.arrow, sizeof(S.arrow));
	item_name(GIL_ITEM, S.gil_name, sizeof(S.gil_name));
	mods_auction_hide(1);
	/* Escape presses from before do not count */
	auc_escape_key();
	auctionpage_frame();
}

void auctionpage_close(void)
{
	mods_auction_hide(0);
	menu_list_reset(&S.list);
}

int auctionpage_frame(void)
{
	struct yn y;

	if (S.v.list == AUC_LIST_SELL)
		S.section = 1;
	else if (S.v.list == AUC_LIST_MINE)
		S.section = 2;
	if (S.v.gil && !S.was_gil)
		S.amount = S.v.gil_n > 0 ? S.v.gil_n : 0;
	S.was_gil = S.v.gil != 0;
	make_rows();
	if (!auc_escape_key())
		return AUCTION_STAY;
	/* the Prompts card answers its own Escape */
	if (yn_read(&y) != YN_NONE)
		return AUCTION_STAY;
	if (back()) {
		fprintf(stderr, "[auction] Escape: back\n");
		return AUCTION_STAY;
	}
	fprintf(stderr, "[auction] Escape: leaving\n");
	leave();
	return AUCTION_CLOSE;
}

void auctionpage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float top, foot = 0;

	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s / %s%s%s", S.title,
		 SECTION[S.section], S.leaf[0] ? " / " : "", S.leaf);
	v.crumb = S.crumb;
	v.title = S.leaf[0] ? S.leaf : SECTION[S.section];
	v.side_title = S.title;
	v.side = SECTION;
	v.nside = SECTIONS;
	v.side_lit = S.section;
	v.rows = NULL;
	v.nrows = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	top = a.y + P(8);
	dl->AddText(mod_font(0), P(13), ImVec2(a.x + P(PAD), top), DIM,
		    help_line(), NULL, b.x - a.x - 2 * P(PAD));
	top += P(HELP_H);
	dl->AddLine(ImVec2(a.x, top), ImVec2(b.x, top), LINE, P(1));
	if (S.v.gil)
		foot = P(PAD_FOOT);
	else if (item_menu())
		foot = P(MENU_FOOT);
	draw_rows(dl, ImVec2(a.x, top), ImVec2(b.x, b.y - foot));
	if (S.v.gil)
		draw_keypad(dl, ImVec2(a.x, b.y - foot), b);
	else if (item_menu())
		draw_menu_foot(dl, ImVec2(a.x, b.y - foot), b);
}

int auctionpage_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		if (back())
			return AUCTION_STAY;
		leave();
		return AUCTION_CLOSE;
	case MENU_TAP_CLOSE:
		leave();
		return AUCTION_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < SECTIONS && !S.v.gil)
			pick_section(i);
		return AUCTION_STAY;
	case MENU_TAP_BODY:
		break;
	default:
		return AUCTION_STAY;
	}
	switch (i / 1000) {
	case B_ROW:
		tap_row(i % 1000);
		break;
	case B_KEY:
		press_key(i % 1000);
		break;
	case B_DIGIT:
		press_digit(i % 1000);
		break;
	default:
		break;
	}
	return AUCTION_STAY;
}
