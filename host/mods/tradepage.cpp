/*
 * Trade: the game's trade window as a screen. See tradepage.hpp.
 *
 * The game's trade windows (trade, gift, money) still open and run, so
 * their handlers keep the state and answer the server; they are only
 * hidden. Slots change through the call the window's own put makes
 * (packet 0x034), OK and Cancel through the window's own (0x033). As in
 * the game, a change after your OK takes the OK back, and any change by
 * either side clears both. Slot 0 is gil, 1-8 the items.
 *
 * What the server refuses is dim: Ex items, and items worn, in a bazaar
 * or on a linkshell. Gil steps by 100 and goes out once the taps stop.
 *
 * XI_MODS_GAME_TRADE=1 keeps the game's trade window. XI_MODS_FAKE_TRADE=1
 * makes the Trade tile open a sample trade with no one: nothing is sent,
 * and a Partner OK key plays the other side.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "tradepage.hpp"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* item_t */
enum { IT_ID = 0x0, IT_COUNT = 0x4, IT_FLAGS = 0x8 };

enum {
	MAX_INV = 80,
	SLOTS = 8,
	GIL = 0,
	/* the game's states for each side */
	TRADING = 3,
	PRESSED_OK = 4,
	/* ResItem: cannot go to another player */
	NO_TRADE = 0x4000,
	GIL_STEP = 100,
	GIL_WAIT_MS = 600,
};

/* points */
const float PAD = 8, SLOT = 46, ICON = 30, KEY_H = 44, GAP = 6, TILE = 52,
	    HEAD_H = 26, FOOT_H = 56;

const ImU32 LINE = IM_COL32(42, 42, 42, 255), LIT = IM_COL32(38, 38, 38, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    OK_INK = IM_COL32(129, 178, 154, 255);

/* Body spot ids: kind * 1000 + a number. */
enum { B_MINE = 1, B_INV, B_GIL, B_PICK, B_KEY };
enum { G_LESS, G_MORE };
enum { P_LESS, P_MORE, P_CANCEL, P_ADD };
enum { K_CANCEL, K_OK, K_PARTNER };

struct Inv {
	int index;
	uint16_t id;
	uint32_t count;
	uint8_t flags;
	const ResItem *r;
};

struct Pick {
	int index = -1; /* the inventory item being counted, -1 none */
	uint32_t n, max;
};

struct St {
	struct mod_trade t;
	Inv inv[MAX_INV];
	int ninv = 0;
	uint32_t gil_have = 0; /* yours, in the inventory */
	uint32_t gil = 0; /* the offer being typed */
	Uint64 gil_at = 0; /* its last tap; 0 when sent */
	Pick pick;
	char me[18];
	bool fake = false, fake_on = false;
	MenuList list;
	char crumb[64];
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

bool empty(const struct mod_trade_slot *s)
{
	return !s->count || !s->id || s->id == 0xffff;
}

/* --- XI_MODS_FAKE_TRADE ---------------------------------------------------- */

void fake_start(void)
{
	struct mod_trade *t = &S.t;

	memset(t, 0, sizeof(*t));
	t->state = t->partner_state = TRADING;
	snprintf(t->partner, sizeof(t->partner), "Corvina");
	/* a Fire Crystal stack and a Potion */
	t->theirs[1] = mod_trade_slot{ 4096, 12, 0 };
	t->theirs[2] = mod_trade_slot{ 4112, 3, 0 };
	t->theirs[GIL].count = 500;
	S.fake_on = true;
}

/* Any change by either side clears both OKs. */
void fake_changed(void)
{
	S.t.state = S.t.partner_state = TRADING;
}

void fake_put(int index, uint32_t count, int slot)
{
	const Inv *it = NULL;

	for (int i = 0; i < S.ninv; ++i)
		if (S.inv[i].index == index)
			it = &S.inv[i];
	S.t.mine[slot].count = count;
	S.t.mine[slot].index = index;
	S.t.mine[slot].id = slot == GIL ? 0xffff : it ? it->id : 0;
	fake_changed();
}

/* --- reading ------------------------------------------------------------- */

void read_inventory(void)
{
	int max = xi_game_container_max(0);
	uint32_t g = xi_game_container_item(0, 0);

	S.gil_have = g ? xi_game_rd32(g + IT_COUNT) : 0;
	S.ninv = 0;
	for (int i = 1; i < max && S.ninv < MAX_INV; ++i) {
		uint32_t it = xi_game_container_item(0, (uint32_t)i);
		uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
		Inv *v = &S.inv[S.ninv];

		if (!id || id == 0xffff)
			continue;
		v->index = i;
		v->id = id;
		v->count = xi_game_rd32(it + IT_COUNT);
		v->flags = xi_game_rd8(it + IT_FLAGS);
		v->r = res_item(id);
		++S.ninv;
	}
}

void read_me(void)
{
	uint32_t p = xi_game_party_member(0);

	S.me[0] = 0;
	if (p)
		xi_game_rd(p + 0x06, S.me, 17);
	S.me[17] = 0;
}

/* The slot an item is in, else 0. */
int slot_of(int index)
{
	for (int k = 1; k <= SLOTS; ++k)
		if (!empty(&S.t.mine[k]) && S.t.mine[k].index == index)
			return k;
	return 0;
}

int free_slot(void)
{
	for (int k = 1; k <= SLOTS; ++k)
		if (empty(&S.t.mine[k]))
			return k;
	return 0;
}

/* Worn, in a bazaar or on a linkshell, or Ex: the server says no. */
bool tradeable(const Inv *v)
{
	return !v->flags && !(v->r && v->r->flags & NO_TRADE);
}

bool can_add(const Inv *v)
{
	return S.t.state == TRADING || S.t.state == PRESSED_OK ?
		       tradeable(v) && (slot_of(v->index) || free_slot()) :
		       false;
}

void put(int index, uint32_t count, int slot)
{
	if (S.fake)
		fake_put(index, count, slot);
	else
		mods_trade_put(index, count, slot);
}

void add(const Inv *v, uint32_t n)
{
	int k = slot_of(v->index);

	if (!k)
		k = free_slot();
	if (k)
		put(v->index, n, k);
}

uint32_t gil_shown(void)
{
	return S.gil_at ? S.gil : S.t.mine[GIL].count;
}

void gil_step(int dir)
{
	uint32_t g = gil_shown();

	if (dir < 0)
		g = g > GIL_STEP ? g - GIL_STEP : 0;
	else
		g = SDL_min(g + GIL_STEP, S.gil_have);
	S.gil = g;
	S.gil_at = SDL_GetTicks();
}

/* --- drawing ------------------------------------------------------------- */

void icon(ImDrawList *dl, uint16_t id, ImVec2 a, float size, bool dim)
{
	ImTextureID t = id && id != 0xffff ? mod_item_icon(id) : 0;

	if (t)
		dl->AddImage(ImTextureRef(t), a, ImVec2(a.x + size, a.y + size),
			     ImVec2(0, 0), ImVec2(1, 1),
			     dim ? IM_COL32(255, 255, 255, 80) :
				   IM_COL32_WHITE);
}

void count_at(ImDrawList *dl, ImVec2 b, uint32_t n)
{
	char t[12];

	if (n <= 1)
		return;
	snprintf(t, sizeof(t), "%u", (unsigned)n);
	mod_text(dl, true, P(11), ImVec2(b.x - P(30), b.y - text_h(11) - P(2)),
		 P(28), WHITE, t);
}

/* A side's name, its OK, its eight slots and its gil. */
void pane(ImDrawList *dl, ImVec2 a, ImVec2 b, bool mine)
{
	const struct mod_trade_slot *s = mine ? S.t.mine : S.t.theirs;
	int state = mine ? S.t.state : S.t.partner_state;
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - a.x - 2 * P(PAD);
	float sw = SDL_min(P(SLOT), (w - 3 * P(4)) / 4);
	char gil[24];
	bool ok = state == PRESSED_OK;

	dl->AddRect(a, b, ok ? OK_INK : LINE, 0, 0, P(1));
	mod_text(dl, true, P(13), ImVec2(x, y), w - P(40), WHITE,
		 mine ? S.me : S.t.partner);
	if (ok)
		menu_list_caps(&S.list, dl, ImVec2(b.x - P(PAD) - P(36), y),
			       P(36), OK_INK, "OK");
	y += P(HEAD_H);
	for (int k = 1; k <= SLOTS; ++k) {
		ImVec2 ta(x + (float)((k - 1) % 4) * (sw + P(4)),
			  y + (float)((k - 1) / 4) * (sw + P(4)));
		ImVec2 tb(ta.x + sw, ta.y + sw);
		bool full = !empty(&s[k]);
		int id = B_MINE * 1000 + k;

		if (mine && full && menu_list_body_pressed(&S.list, id, -1))
			dl->AddRectFilled(ta, tb, MOD_KEY_BG_DOWN);
		dl->AddRect(ta, tb, full ? DIM : LINE, 0, 0, P(1));
		if (!full)
			continue;
		icon(dl, s[k].id,
		     ImVec2((ta.x + tb.x - P(ICON)) / 2,
			    (ta.y + tb.y - P(ICON)) / 2),
		     P(ICON), false);
		count_at(dl, tb, s[k].count);
		/* a tap takes it back */
		if (mine)
			menu_list_body_spot(&S.list, id, -1, ta, tb, -1);
	}
	y += 2 * (sw + P(4)) + P(4);
	menu_list_caps(&S.list, dl, ImVec2(x, y + (P(KEY_H) - text_h(11)) / 2),
		       P(40), DIM, "Gil");
	snprintf(gil, sizeof(gil), "%u",
		 (unsigned)(mine ? gil_shown() : s[GIL].count));
	if (!mine) {
		mod_text(dl, true, P(14),
			 ImVec2(x + P(44), y + (P(KEY_H) - text_h(14)) / 2),
			 w - P(44), INK, gil);
		return;
	}
	menu_list_body_key(&S.list, dl, B_GIL * 1000 + G_LESS, -1,
			   ImVec2(x + P(40), y),
			   ImVec2(x + P(40) + P(KEY_H), y + P(KEY_H)), "-",
			   false, !gil_shown());
	mod_text(dl, true, P(14),
		 ImVec2(x + P(44) + P(KEY_H), y + (P(KEY_H) - text_h(14)) / 2),
		 w - P(48) - 2 * P(KEY_H), INK, gil, true);
	menu_list_body_key(&S.list, dl, B_GIL * 1000 + G_MORE, -1,
			   ImVec2(b.x - P(PAD) - P(KEY_H), y),
			   ImVec2(b.x - P(PAD), y + P(KEY_H)), "+", false,
			   gil_shown() >= S.gil_have);
}

void grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	int cols = SDL_max(1, (int)((b.x - a.x - P(PAD)) / P(TILE)));
	float tw = (b.x - a.x - P(PAD)) / (float)cols, y0;
	int rows = (S.ninv + cols - 1) / cols;
	float scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
					   (float)rows * tw + P(PAD), false);

	dl->PushClipRect(a, b, true);
	y0 = a.y + P(PAD) / 2 - scroll;
	for (int i = 0; i < S.ninv; ++i) {
		const Inv *v = &S.inv[i];
		ImVec2 ta(a.x + P(PAD) / 2 + tw * (float)(i % cols),
			  y0 + tw * (float)(i / cols));
		ImVec2 tb(ta.x + tw - P(4), ta.y + tw - P(4));
		bool on = can_add(v), lit = v->index == S.pick.index;
		bool in = slot_of(v->index) != 0;
		float is = SDL_min(P(ICON), tw - P(12));

		if (tb.y < a.y || ta.y > b.y)
			continue;
		if (lit || menu_list_body_pressed(&S.list,
						  B_INV * 1000 + v->index, -1))
			dl->AddRectFilled(ta, tb, lit ? LIT : MOD_KEY_BG_DOWN);
		dl->AddRect(ta, tb, lit || in ? WHITE : LINE, 0, 0, P(1));
		icon(dl, v->id,
		     ImVec2((ta.x + tb.x - is) / 2, (ta.y + tb.y - is) / 2), is,
		     !on);
		count_at(dl, tb, v->count);
		if (on)
			menu_list_body_spot(&S.list, B_INV * 1000 + v->index,
					    -1, ta, tb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* The count for a stack: - n / max +, Cancel and Add. */
void picker(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Inv *v = NULL;
	char t[24], name[64] = "";
	float k = P(KEY_H), y = a.y + (b.y - a.y - k) / 2;
	float x = a.x + P(PAD), right = b.x - P(PAD);

	for (int i = 0; i < S.ninv; ++i)
		if (S.inv[i].index == S.pick.index)
			v = &S.inv[i];
	if (v && v->r) {
		int l = xi_game_language() == 0 ? 1 : 0;

		res_utf8(v->r->name[l][0] ? v->r->name[l] : v->r->name[!l],
			 (size_t)-1, name, sizeof(name), 0);
	}
	snprintf(t, sizeof(t), "%u / %u", (unsigned)S.pick.n,
		 (unsigned)S.pick.max);
	mod_text(dl, true, P(13), ImVec2(x, y + (k - text_h(13)) / 2), P(150),
		 WHITE, name);
	x += P(156);
	menu_list_body_key(&S.list, dl, B_PICK * 1000 + P_LESS, -1,
			   ImVec2(x, y), ImVec2(x + k, y + k), "-", false,
			   S.pick.n <= 1);
	mod_text(dl, true, P(14), ImVec2(x + k, y + (k - text_h(14)) / 2),
		 P(80), WHITE, t, true);
	x += k + P(80);
	menu_list_body_key(&S.list, dl, B_PICK * 1000 + P_MORE, -1,
			   ImVec2(x, y), ImVec2(x + k, y + k), "+", false,
			   S.pick.n >= S.pick.max);
	menu_list_body_key(&S.list, dl, B_PICK * 1000 + P_ADD, -1,
			   ImVec2(right - P(88), y), ImVec2(right, y + k),
			   "Add", true, false);
	menu_list_body_key(&S.list, dl, B_PICK * 1000 + P_CANCEL, -1,
			   ImVec2(right - 2 * P(88) - P(GAP), y),
			   ImVec2(right - P(88) - P(GAP), y + k), "Cancel",
			   false, false);
}

void footer(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float k = P(KEY_H), y = a.y + (P(FOOT_H) - k) / 2, right = b.x - P(PAD);
	bool ok = S.t.state == PRESSED_OK;

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (S.pick.index >= 0) {
		picker(dl, a, b);
		return;
	}
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_OK, -1,
			   ImVec2(right - P(110), y), ImVec2(right, y + k),
			   "OK", !ok, ok);
	menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_CANCEL, -1,
			   ImVec2(right - 2 * P(110) - P(GAP), y),
			   ImVec2(right - P(110) - P(GAP), y + k), "Cancel",
			   false, false);
	if (S.fake)
		menu_list_body_key(&S.list, dl, B_KEY * 1000 + K_PARTNER, -1,
				   ImVec2(a.x + P(PAD), y),
				   ImVec2(a.x + P(PAD) + P(130), y + k),
				   "Partner OK", false, false);
}

/* --- taps ---------------------------------------------------------------- */

void tap_inv(int index)
{
	const Inv *v = NULL;

	for (int i = 0; i < S.ninv; ++i)
		if (S.inv[i].index == index)
			v = &S.inv[i];
	if (!v || !can_add(v))
		return;
	if (v->count <= 1) {
		add(v, 1);
		return;
	}
	S.pick.index = index;
	S.pick.max = v->count;
	S.pick.n = slot_of(index) ? S.t.mine[slot_of(index)].count : 1;
	S.pick.n = SDL_clamp(S.pick.n, 1u, S.pick.max);
}

void tap_pick(int p)
{
	const Inv *v = NULL;

	switch (p) {
	case P_LESS:
		if (S.pick.n > 1)
			--S.pick.n;
		break;
	case P_MORE:
		if (S.pick.n < S.pick.max)
			++S.pick.n;
		break;
	case P_ADD:
		for (int i = 0; i < S.ninv; ++i)
			if (S.inv[i].index == S.pick.index)
				v = &S.inv[i];
		if (v && can_add(v))
			add(v, S.pick.n);
		S.pick.index = -1;
		break;
	default:
		S.pick.index = -1;
		break;
	}
}

int tap_key(int k)
{
	switch (k) {
	case K_OK:
		if (S.fake)
			S.t.state = PRESSED_OK;
		else
			mods_trade_ok();
		return TRADE_STAY;
	case K_CANCEL:
		trade_cancel();
		return TRADE_CLOSE;
	case K_PARTNER:
		/* the other side's OK, then a change to their offer */
		if (S.t.partner_state != PRESSED_OK) {
			S.t.partner_state = PRESSED_OK;
		} else {
			S.t.theirs[GIL].count += 100;
			fake_changed();
		}
		return TRADE_STAY;
	default:
		return TRADE_STAY;
	}
}

} // namespace

bool trade_ready(void)
{
	struct mod_trade t;

	S.fake = env("XI_MODS_FAKE_TRADE");
	return S.fake || (!env("XI_MODS_GAME_TRADE") && mods_trade(&t));
}

bool trade_active(void)
{
	if (S.fake)
		return S.fake_on && S.t.state >= TRADING;
	mods_trade(&S.t);
	return S.t.state == TRADING || S.t.state == PRESSED_OK;
}

bool trade_fake_start(void)
{
	if (!env("XI_MODS_FAKE_TRADE"))
		return false;
	S.fake = true;
	fake_start();
	return true;
}

void trade_open(void)
{
	S.pick.index = -1;
	S.gil_at = 0;
	menu_list_reset(&S.list);
	if (!S.fake)
		mods_trade_hide(1);
	trade_frame();
}

void trade_close(void)
{
	mods_trade_hide(0);
	S.pick.index = -1;
	S.gil_at = 0;
	S.fake_on = false;
	menu_list_reset(&S.list);
}

void trade_frame(void)
{
	if (!S.fake)
		mods_trade(&S.t);
	read_inventory();
	read_me();
	if (S.gil_at && SDL_GetTicks() - S.gil_at >= GIL_WAIT_MS) {
		S.gil_at = 0;
		if (S.gil != S.t.mine[GIL].count)
			put(0, S.gil, GIL);
	}
	/* the item left or changed under the count picker */
	if (S.pick.index >= 0) {
		bool there = false;

		for (int i = 0; i < S.ninv; ++i)
			if (S.inv[i].index == S.pick.index &&
			    S.inv[i].count == S.pick.max)
				there = true;
		if (!there)
			S.pick.index = -1;
	}
}

void trade_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float half, top;

	snprintf(S.crumb, sizeof(S.crumb), "Menu / Trade");
	v.crumb = S.crumb;
	v.title = S.t.partner[0] ? S.t.partner : "Trade";
	v.side_title = "Trade";
	v.side = NULL;
	v.nside = 0;
	v.side_lit = 0;
	v.rows = NULL;
	v.nrows = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	half = (b.x - a.x - P(GAP)) / 2;
	top = a.y + P(HEAD_H) + 2 * P(SLOT) + P(KEY_H) + 4 * P(PAD) + P(4);
	pane(dl, a, ImVec2(a.x + half, top), true);
	pane(dl, ImVec2(a.x + half + P(GAP), a.y), ImVec2(b.x, top), false);
	menu_list_caps(&S.list, dl, ImVec2(a.x + P(PAD), top + P(PAD)), P(200),
		       DIM, "Inventory");
	grid(dl, ImVec2(a.x, top + P(PAD) + P(HEAD_H) - P(6)),
	     ImVec2(b.x, b.y - P(FOOT_H)));
	footer(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int trade_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i), r;

	switch (t) {
	case MENU_TAP_BACK:
		if (trade_escape())
			return TRADE_STAY;
		trade_cancel();
		return TRADE_CLOSE;
	case MENU_TAP_CLOSE:
		trade_cancel();
		return TRADE_CLOSE;
	case MENU_TAP_BODY:
		r = TRADE_STAY;
		switch (i / 1000) {
		case B_MINE:
			if (i % 1000 >= 1 && i % 1000 <= SLOTS)
				put(0, 0, i % 1000);
			break;
		case B_INV:
			tap_inv(i % 1000);
			break;
		case B_GIL:
			gil_step(i % 1000 == G_LESS ? -1 : 1);
			break;
		case B_PICK:
			tap_pick(i % 1000);
			break;
		case B_KEY:
			r = tap_key(i % 1000);
			break;
		default:
			break;
		}
		if (r == TRADE_STAY)
			trade_frame();
		return r;
	default:
		return TRADE_STAY;
	}
}

bool trade_escape(void)
{
	if (S.pick.index < 0)
		return false;
	S.pick.index = -1;
	return true;
}

void trade_cancel(void)
{
	if (S.fake) {
		S.fake_on = false;
		S.t.state = 0;
		return;
	}
	mods_trade_cancel();
}
