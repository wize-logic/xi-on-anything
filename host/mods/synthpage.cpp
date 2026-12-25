/*
 * Synthesis: the game's synthesis as a screen. See synthpage.hpp. The
 * synthesis and its history come from synthio.c.
 *
 * Crystal Synthesis: tap a crystal, then up to eight items, from the
 * inventory on the right. Tap a slot on the left to take an item back
 * out. Items the game would refuse (in use, or none left) are dim. OK
 * runs the game's own checks and send, so the game shows the result.
 *
 * History: the game's list of recent results. Favorite and Unfavorite
 * mark the picked entry as the game's Options do. OK puts its recipe in
 * the slots, as picking it in the game's History list does.
 *
 * The switch, OK, Cancel, Favorite and Unfavorite are drawn as pictures in
 * the game's windows, so their words are written out here. The Crystal
 * and Ingredients headings are ours.
 *
 * XI_MODS_FAKE_SYNTH=1 shows sample crystals, items and three history
 * entries, for a character with none. OK, Favorite and Unfavorite then
 * change only the samples and log what they would do. Nothing is sent.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "synthio.h"
#include "synthpage.hpp"
#include "ui.hpp"

namespace
{

/* The game's strings: cat 0xe (55651, help lines), 0xd (55652). */
enum {
	CAT_HELP = 0xe,
	CAT_TITLES = 0xd,
	H_SELECT = 3, /* "Select an item." */
	H_CANCEL = 379,
	H_SYNTHESIZE = 493,
	H_FAVORITE = 817, /* "Register %s as a favorite synthesis item." */
	H_UNFAVORITE = 818,
	H_SYNTHESIS = 819,
	H_HISTORY = 820,
	T_SYNTHESIS = 114,
};

/* The pictures' words in the game's synthesis windows. */
const char *const MODES[] = { "Crystal Synthesis", "History" };
const char *const OK = "OK", *const CANCEL = "Cancel",
		  *const FAVORITE = "Favorite", *const UNFAVORITE = "Unfavorite";

enum { M_SYNTH, M_HISTORY };
enum { IT_ID = 0x0, IT_COUNT = 0x4, IT_FLAGS = 0x8 };
enum { NINV = 128, TEXT = 96 };

/* Body spot ids: kind * 10000 + a number. */
enum { B_SEG = 1, B_SLOT, B_ITEM, B_ROW, B_KEY };
enum { K_OK, K_CANCEL, K_FAVORITE, K_UNFAVORITE };

/* points */
const float PAD = 14, SIDE_W = 260, SEG_H = 40, GAP = 6, SLOT = 55, CELL = 60,
	    ROW_H = 44, KEY_H = 44, HEAD_H = 26, ICON = 22, LABEL = 9;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    SLOT_BG = IM_COL32(21, 21, 21, 255),
	    SLOT_EDGE = IM_COL32(68, 68, 68, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    STAR = IM_COL32(232, 200, 96, 255);

struct Inv {
	int slot, id, count;
	bool busy, crystal;
};

struct St {
	MenuList list;
	int mode;
	Inv inv[NINV];
	int ninv;
	int crystal_slot, crystal_id;
	struct sio_pick pick[SIO_SLOTS];
	int npick;
	struct sio_recipe hist[SIO_HISTORY];
	int nhist, hsel;
	int hkey; /* the Favorite key last pressed, for its help; -1 none */
	int wait; /* frames until the next look at the inventory */
	char crumb[64];
	bool fake;
	Inv fake_inv[NINV];
	int nfake_inv;
	struct sio_recipe fake_hist[SIO_HISTORY];
	int nfake_hist;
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

/* --- the picks ----------------------------------------------------------- */

int total(void)
{
	int n = 0;

	for (int i = 0; i < S.npick; ++i)
		n += S.pick[i].count;
	return n;
}

int picked(int slot)
{
	for (int i = 0; i < S.npick; ++i)
		if (S.pick[i].slot == slot)
			return S.pick[i].count;
	return 0;
}

const Inv *inv_at(int slot)
{
	for (int i = 0; i < S.ninv; ++i)
		if (S.inv[i].slot == slot)
			return &S.inv[i];
	return NULL;
}

bool can_add(const Inv *v)
{
	return v && !v->busy && !v->crystal && S.crystal_slot > 0 &&
	       total() < SIO_ITEMS && picked(v->slot) < v->count;
}

void add(const Inv *v)
{
	int i;

	if (!can_add(v))
		return;
	for (i = 0; i < S.npick; ++i)
		if (S.pick[i].slot == v->slot)
			break;
	if (i == S.npick) {
		if (S.npick == SIO_SLOTS)
			return;
		S.pick[S.npick++] = { v->slot, v->id, 0 };
	}
	++S.pick[i].count;
}

/* Takes out the k-th item in slot order, as the slots show them. */
void take(int k)
{
	for (int i = 0; i < S.npick; ++i) {
		if (k >= S.pick[i].count) {
			k -= S.pick[i].count;
			continue;
		}
		if (--S.pick[i].count == 0) {
			memmove(&S.pick[i], &S.pick[i + 1],
				(size_t)(S.npick - i - 1) * sizeof(S.pick[0]));
			--S.npick;
		}
		return;
	}
}

void clear(void)
{
	S.crystal_slot = 0;
	S.crystal_id = 0;
	S.npick = 0;
}

/* --- XI_MODS_FAKE_SYNTH ---------------------------------------------------- */

void fake_note(const char *what, int id)
{
	char name[TEXT];

	item_name(id, name, sizeof(name));
	fprintf(stderr, "[synth] fake: %s %s (%d)\n", what, name, id);
}

void fake_recipe(int product, int crystal, const int *items, int n,
		 int favorite)
{
	struct sio_recipe *r = &S.fake_hist[S.nfake_hist++];

	memset(r, 0, sizeof(*r));
	r->product = product;
	r->crystal = crystal;
	for (int k = 0; k < n; ++k)
		r->items[k] = items[k];
	r->favorite = favorite;
}

void fake_init(void)
{
	/* item ids: crystals, ores, water and ingots of the 2026-12-03 data */
	static const struct {
		int id, count;
		bool busy;
	} INV[] = {
		{ 4096, 12, false }, { 4098, 6, false }, { 640, 10, false },
		{ 641, 3, false },   { 643, 4, false },	 { 642, 2, true },
		{ 4509, 5, false },
	};
	static const int BRONZE[] = { 640, 640, 640, 641 },
			 COPPER[] = { 640, 640, 640, 640 },
			 IRON[] = { 643, 643, 643, 643 };
	const char *v = getenv("XI_MODS_FAKE_SYNTH");

	S.fake = v && v[0] && strcmp(v, "0") != 0;
	if (!S.fake)
		return;
	S.nfake_inv = 0;
	for (const auto &e : INV) {
		Inv *it = &S.fake_inv[S.nfake_inv];

		it->slot = 1 + S.nfake_inv++;
		it->id = e.id;
		it->count = e.count;
		it->busy = e.busy;
	}
	S.nfake_hist = 0;
	fake_recipe(649, 4096, BRONZE, 4, 1);
	fake_recipe(648, 4096, COPPER, 4, 0);
	fake_recipe(651, 4096, IRON, 4, 0);
}

Inv *fake_slot(int slot)
{
	for (int i = 0; i < S.nfake_inv; ++i)
		if (S.fake_inv[i].slot == slot)
			return &S.fake_inv[i];
	return NULL;
}

void fake_use(int slot, int n)
{
	Inv *v = fake_slot(slot);

	if (!v)
		return;
	v->count -= n;
	if (v->count > 0)
		return;
	--S.nfake_inv;
	memmove(v, v + 1, (size_t)(S.fake_inv + S.nfake_inv - v) * sizeof(*v));
}

/* The sample recipe made of what is in the slots, or NULL. */
const struct sio_recipe *fake_match(void)
{
	for (int i = 0; i < S.nfake_hist; ++i) {
		const struct sio_recipe *r = &S.fake_hist[i];
		int want = 0, have = 0;
		bool odd = false;

		if (r->crystal != S.crystal_id)
			continue;
		for (int k = 0; k < SIO_ITEMS && r->items[k]; ++k)
			++want;
		for (int j = 0; j < S.npick; ++j) {
			int n = 0;

			for (int k = 0; k < want; ++k)
				n += r->items[k] == S.pick[j].id;
			odd |= n != S.pick[j].count;
			have += n;
		}
		if (!odd && have == want)
			return r;
	}
	return NULL;
}

/* Uses up the picks and puts the recipe first in the samples' history. */
void fake_synthesize(void)
{
	const struct sio_recipe *m = fake_match();
	struct sio_recipe r;

	if (!S.crystal_slot) {
		fprintf(stderr, "[synth] fake: no crystal\n");
		return;
	}
	fake_note("synthesize with", S.crystal_id);
	for (int i = 0; i < S.npick; ++i)
		fprintf(stderr,
			"[synth] fake:   inventory slot %d item %d x%d\n",
			S.pick[i].slot, S.pick[i].id, S.pick[i].count);
	fake_use(S.crystal_slot, 1);
	for (int i = 0; i < S.npick; ++i)
		fake_use(S.pick[i].slot, S.pick[i].count);
	if (!m) {
		fprintf(stderr, "[synth] fake: no sample recipe matches\n");
		return;
	}
	fake_note("made", m->product);
	r = *m;
	for (int i = (int)(m - S.fake_hist); i > 0; --i)
		S.fake_hist[i] = S.fake_hist[i - 1];
	S.fake_hist[0] = r;
}

void fake_favorite(int i, bool on)
{
	if (i < 0 || i >= S.nfake_hist)
		return;
	S.fake_hist[i].favorite = on;
	fake_note(on ? "favorite" : "unfavorite", S.fake_hist[i].product);
}

/* --- reading ------------------------------------------------------------- */

void read_inventory(void)
{
	int max = S.fake ? 0 : xi_game_container_max(0);

	S.ninv = 0;
	if (S.fake) {
		memcpy(S.inv, S.fake_inv,
		       (size_t)S.nfake_inv * sizeof(S.inv[0]));
		S.ninv = S.nfake_inv;
		for (int i = 0; i < S.ninv; ++i) {
			const ResItem *r = res_item((uint32_t)S.inv[i].id);

			S.inv[i].crystal = r && r->type == SIO_CRYSTAL;
		}
	}
	for (int i = 1; i < max && S.ninv < NINV; ++i) {
		uint32_t it = xi_game_container_item(0, (uint32_t)i);
		uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
		const ResItem *r;
		Inv *v = &S.inv[S.ninv];

		if (!id || id == 0xffff)
			continue;
		r = res_item(id);
		v->slot = i;
		v->id = id;
		v->count = (int)xi_game_rd32(it + IT_COUNT);
		/* the game takes only items not in use (0x101e3610) */
		v->busy = xi_game_rd8(it + IT_FLAGS) != 0;
		v->crystal = r && r->type == SIO_CRYSTAL;
		++S.ninv;
	}
	/* picks whose items moved or ran out go */
	if (S.crystal_slot) {
		const Inv *c = inv_at(S.crystal_slot);

		if (!c || c->id != S.crystal_id || c->busy)
			clear();
	}
	for (int i = 0; i < S.npick; ++i) {
		const Inv *v = inv_at(S.pick[i].slot);

		if (!v || v->id != S.pick[i].id || v->busy ||
		    v->count < S.pick[i].count) {
			S.npick = 0;
			break;
		}
	}
}

void read_history(void)
{
	if (S.fake) {
		memcpy(S.hist, S.fake_hist,
		       (size_t)S.nfake_hist * sizeof(S.hist[0]));
		S.nhist = S.nfake_hist;
	} else {
		S.nhist = sio_history(S.hist, SIO_HISTORY);
	}
	if (S.hsel >= S.nhist)
		S.hsel = -1;
}

/* A free slot of item id with n more to spare, or NULL. */
const Inv *find(int id)
{
	for (int i = 0; i < S.ninv; ++i) {
		const Inv *v = &S.inv[i];

		if (v->id == id && !v->busy && picked(v->slot) < v->count)
			return v;
	}
	return NULL;
}

/* A history entry's recipe into the slots, from what the inventory has. */
void load(const struct sio_recipe *r)
{
	const Inv *c = find(r->crystal);

	clear();
	if (!c)
		return;
	S.crystal_slot = c->slot;
	S.crystal_id = c->id;
	for (int k = 0; k < SIO_ITEMS && r->items[k]; ++k)
		add(find(r->items[k]));
}

/* --- drawing ------------------------------------------------------------- */

void icon(ImDrawList *dl, int id, ImVec2 a, float size, bool dim)
{
	ImTextureID t = id > 0 ? mod_item_icon((uint32_t)id) : 0;

	if (t)
		dl->AddImage(ImTextureRef(t), a, ImVec2(a.x + size, a.y + size),
			     ImVec2(0, 0), ImVec2(1, 1),
			     dim ? IM_COL32(255, 255, 255, 80) :
				   IM_COL32_WHITE);
}

/*
 * An item's icon at the top of a tile and its name under it, in two lines
 * at most, broken between words.
 */
void tile(ImDrawList *dl, int id, ImVec2 a, ImVec2 b, bool dim)
{
	char t[TEXT], first[TEXT];
	float w = b.x - a.x - P(4), lh = text_h(LABEL);
	const char *cut, *rest;
	ImU32 col = dim ? DIM : WHITE;

	icon(dl, id, ImVec2((a.x + b.x - P(ICON)) / 2, a.y + P(4)), P(ICON),
	     dim);
	item_name(id, t, sizeof(t));
	cut = mod_font(0)->CalcWordWrapPosition(P(LABEL), t, t + strlen(t), w);
	if (cut <= t || !*cut) {
		mod_text(dl, false, P(LABEL),
			 ImVec2(a.x + P(2), b.y - lh - P(2)), w, col, t, true);
		return;
	}
	snprintf(first, sizeof(first), "%.*s", (int)(cut - t), t);
	for (rest = cut; *rest == ' '; ++rest)
		;
	mod_text(dl, false, P(LABEL), ImVec2(a.x + P(2), b.y - 2 * lh - P(2)),
		 w, col, first, true);
	mod_text(dl, false, P(LABEL), ImVec2(a.x + P(2), b.y - lh - P(2)), w,
		 col, rest, true);
}

void count_at(ImDrawList *dl, ImVec2 b, int n)
{
	char t[12];
	float w;

	if (n <= 1)
		return;
	snprintf(t, sizeof(t), "%d", n);
	w = mod_font(1)->CalcTextSizeA(P(11), FLT_MAX, 0, t).x;
	mod_text(dl, true, P(11),
		 ImVec2(b.x - w - P(3), b.y - text_h(11) - P(2)), w + P(2),
		 WHITE, t);
}

void slot_box(ImDrawList *dl, int spot, ImVec2 a, int id, bool on)
{
	ImVec2 b(a.x + P(SLOT), a.y + P(SLOT));

	dl->AddRectFilled(a, b,
			  menu_list_body_pressed(&S.list, spot, -1) ?
				  MOD_KEY_BG_DOWN :
				  SLOT_BG);
	dl->AddRect(a, b, SLOT_EDGE, 0, 0, P(1));
	if (!id)
		return;
	tile(dl, id, a, b, false);
	if (on)
		menu_list_body_spot(&S.list, spot, -1, a, b, -1);
}

float draw_segment(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(8), w = P(150);

	for (int i = 0; i < 2; ++i)
		menu_list_body_key(&S.list, dl, B_SEG * 10000 + i, -1,
				   ImVec2(x + (float)i * (w + P(GAP)), y),
				   ImVec2(x + (float)i * (w + P(GAP)) + w,
					  y + P(SEG_H)),
				   MODES[i], S.mode == i, false);
	y += P(SEG_H) + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

void help_line(ImDrawList *dl, ImVec2 a, float w, int id, const char *arg)
{
	char fmt[256], t[256];
	const char *at;

	game_text(CAT_HELP, id, fmt, sizeof(fmt));
	at = arg ? strstr(fmt, "%s") : NULL;
	if (at)
		snprintf(t, sizeof(t), "%.*s%s%s", (int)(at - fmt), fmt, arg,
			 at + 2);
	else
		snprintf(t, sizeof(t), "%s", fmt);
	dl->AddText(mod_font(0), P(12), a, DIM, t, NULL, w);
}

/* Crystal Synthesis, left: the crystal, the eight slots, OK and Cancel. */
float draw_slots(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - a.x - 2 * P(PAD);
	int k = 0;

	menu_list_caps(&S.list, dl, ImVec2(x, y), w, DIM, "Crystal");
	y += P(HEAD_H);
	slot_box(dl, B_SLOT * 10000, ImVec2(x, y), S.crystal_id, true);
	y += P(SLOT) + P(12);
	menu_list_caps(&S.list, dl, ImVec2(x, y), w, DIM, "Ingredients");
	y += P(HEAD_H);
	for (int i = 0; i < S.npick; ++i)
		for (int n = 0; n < S.pick[i].count; ++n, ++k)
			slot_box(dl, B_SLOT * 10000 + 1 + k,
				 ImVec2(x + (float)(k % 4) * (P(SLOT) + P(4)),
					y + (float)(k / 4) * (P(SLOT) + P(4))),
				 S.pick[i].id, true);
	for (; k < SIO_ITEMS; ++k)
		slot_box(dl, B_SLOT * 10000 + 1 + k,
			 ImVec2(x + (float)(k % 4) * (P(SLOT) + P(4)),
				y + (float)(k / 4) * (P(SLOT) + P(4))),
			 0, false);
	y += 2 * (P(SLOT) + P(4)) + P(8);
	return y;
}

void keys(ImDrawList *dl, float x, float y, float w, const int *ids,
	  const char *const *t, const bool *on, int n)
{
	float kw = (w - (float)(n - 1) * P(GAP)) / (float)n;

	for (int i = 0; i < n; ++i)
		menu_list_body_key(&S.list, dl, B_KEY * 10000 + ids[i], -1,
				   ImVec2(x + (float)i * (kw + P(GAP)), y),
				   ImVec2(x + (float)i * (kw + P(GAP)) + kw,
					  y + P(KEY_H)),
				   t[i], i == 0 && on[i], !on[i]);
}

void draw_synth_side(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ids[] = { K_OK, K_CANCEL };
	static const char *const t[] = { OK, CANCEL };
	bool on[] = { S.crystal_slot > 0 && S.npick > 0,
		      S.crystal_slot > 0 || S.npick > 0 };
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD);
	float y = draw_slots(dl, a, b);

	keys(dl, x, y, w, ids, t, on, 2);
	y += P(KEY_H) + P(12);
	help_line(dl, ImVec2(x, y), w,
		  !S.crystal_slot ? H_SELECT :
		  S.npick	  ? H_SYNTHESIZE :
				    H_SYNTHESIS,
		  NULL);
}

void draw_inventory(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	int cols = SDL_max(1, (int)((b.x - a.x - 2 * P(PAD)) / P(CELL)));
	int rows = (S.ninv + cols - 1) / cols;
	float scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
					   (float)rows * P(CELL) + 2 * P(PAD),
					   false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.ninv; ++i) {
		const Inv *v = &S.inv[i];
		ImVec2 ca(a.x + P(PAD) + (float)(i % cols) * P(CELL),
			  a.y + P(PAD) + (float)(i / cols) * P(CELL) - scroll);
		ImVec2 cb(ca.x + P(CELL) - P(4), ca.y + P(CELL) - P(4));
		bool on = v->crystal ? !v->busy : can_add(v);
		bool lit = v->slot == S.crystal_slot || picked(v->slot) > 0;
		int spot = B_ITEM * 10000 + i;

		if (cb.y < a.y || ca.y > b.y)
			continue;
		dl->AddRectFilled(ca, cb,
				  menu_list_body_pressed(&S.list, spot, -1) ?
					  MOD_KEY_BG_DOWN :
				  lit ? LIT :
					SLOT_BG);
		dl->AddRect(ca, cb, lit ? WHITE : SLOT_EDGE, 0, 0, P(1));
		tile(dl, v->id, ca, cb, !on);
		/* the count sits in the top corner, clear of the name */
		count_at(dl, ImVec2(cb.x, ca.y + text_h(11) + P(4)),
			 v->count - picked(v->slot));
		if (on)
			menu_list_body_spot(&S.list, spot, -1, ca, cb,
					    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_history_side(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ids[] = { K_OK, K_FAVORITE, K_UNFAVORITE };
	static const char *const t[] = { OK, FAVORITE, UNFAVORITE };
	const struct sio_recipe *r = S.hsel >= 0 ? &S.hist[S.hsel] : NULL;
	bool on[] = { r != NULL, r && !r->favorite, r && r->favorite };
	float x = a.x + P(PAD), y = a.y + P(PAD), w = b.x - a.x - 2 * P(PAD);
	char name[TEXT];

	if (r) {
		item_name(r->product, name, sizeof(name));
		icon(dl, r->product, ImVec2(x, y), P(32), false);
		mod_text(dl, true, P(14),
			 ImVec2(x + P(40), y + (P(32) - text_h(14)) / 2),
			 w - P(40), WHITE, name);
		y += P(44);
		icon(dl, r->crystal, ImVec2(x, y), P(32), false);
		for (int k = 0; k < SIO_ITEMS && r->items[k]; ++k)
			icon(dl, r->items[k],
			     ImVec2(x + (float)((k + 1) % 5) * P(40),
				    y + (float)((k + 1) / 5) * P(40)),
			     P(32), false);
	}
	/* the keys stay put whether or not an entry is picked */
	y = a.y + P(PAD) + P(44) + 2 * P(40) + P(8);
	keys(dl, x, y, w, ids, t, on, 3);
	y += P(KEY_H) + P(12);
	if (r)
		item_name(r->product, name, sizeof(name));
	help_line(dl, ImVec2(x, y), w,
		  !r			 ? H_HISTORY :
		  S.hkey == K_FAVORITE	 ? H_FAVORITE :
		  S.hkey == K_UNFAVORITE ? H_UNFAVORITE :
		  r->favorite		 ? H_UNFAVORITE :
					   H_FAVORITE,
		  r ? name : NULL);
}

void draw_history(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y, scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
					      (float)S.nhist * P(ROW_H), false);
	char name[TEXT];

	dl->PushClipRect(a, b, true);
	y = a.y - scroll;
	for (int i = 0; i < S.nhist; ++i, y += P(ROW_H)) {
		const struct sio_recipe *r = &S.hist[i];
		ImVec2 ra(a.x, y), rb(b.x, y + P(ROW_H));
		bool lit = i == S.hsel;
		int spot = B_ROW * 10000 + i;

		if (lit || menu_list_body_pressed(&S.list, spot, -1))
			dl->AddRectFilled(ra, rb, lit ? LIT : MOD_KEY_BG_DOWN);
		dl->AddLine(ImVec2(a.x, rb.y), ImVec2(b.x, rb.y), ROW_LINE,
			    P(1));
		icon(dl, r->product, ImVec2(a.x + P(PAD), y + P(6)), P(32),
		     false);
		item_name(r->product, name, sizeof(name));
		mod_text(dl, lit, P(13),
			 ImVec2(a.x + P(PAD) + P(42),
				y + (P(ROW_H) - text_h(13)) / 2),
			 b.x - a.x - 2 * P(PAD) - P(64), lit ? WHITE : INK,
			 name);
		if (r->favorite)
			dl->AddCircleFilled(ImVec2(b.x - P(PAD) - P(6),
						   y + P(ROW_H) / 2),
					    P(4), STAR);
		menu_list_body_spot(&S.list, spot, -1, ra, rb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void press_key(int k)
{
	const struct sio_recipe *r = S.hsel >= 0 ? &S.hist[S.hsel] : NULL;

	switch (k) {
	case K_OK:
		if (S.mode == M_HISTORY) {
			if (!r)
				break;
			read_inventory();
			load(r);
			S.mode = M_SYNTH;
			menu_list_reset(&S.list);
		} else if (S.fake) {
			fake_synthesize();
			clear();
			S.wait = 0;
		} else if (sio_synthesize(S.crystal_slot, S.crystal_id, S.pick,
					  S.npick)) {
			clear();
			S.wait = 0;
		}
		break;
	case K_CANCEL:
		clear();
		break;
	case K_FAVORITE:
	case K_UNFAVORITE:
		if (r && S.fake)
			fake_favorite(S.hsel, k == K_FAVORITE);
		else if (r)
			sio_favorite(S.hsel, k == K_FAVORITE);
		if (r)
			S.hkey = k;
		read_history();
		break;
	default:
		break;
	}
}

} // namespace

bool synth_ready(void)
{
	static bool once;

	if (!once) {
		once = true;
		fake_init();
	}
	return xi_game_char() && (S.fake || sio_ready());
}

void synth_open(void)
{
	char t[TEXT];

	S.mode = M_SYNTH;
	S.hsel = -1;
	S.hkey = -1;
	S.wait = 0;
	clear();
	menu_list_reset(&S.list);
	read_inventory();
	read_history();
	game_text(CAT_TITLES, T_SYNTHESIS, t, sizeof(t));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", t);
}

void synth_close(void)
{
	clear();
	menu_list_reset(&S.list);
}

/* The inventory and history change rarely: twice a second keeps up. */
void synth_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_inventory();
	read_history();
}

void synth_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float sx, my;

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
	my = draw_segment(dl, a, b);
	sx = a.x + SDL_min(P(SIDE_W), (b.x - a.x) * 0.4f);
	dl->AddLine(ImVec2(sx, my), ImVec2(sx, b.y), LINE, P(1));
	if (S.mode == M_SYNTH) {
		draw_synth_side(dl, ImVec2(a.x, my), ImVec2(sx, b.y));
		draw_inventory(dl, ImVec2(sx + P(1), my), b);
	} else {
		draw_history_side(dl, ImVec2(a.x, my), ImVec2(sx, b.y));
		draw_history(dl, ImVec2(sx + P(1), my), b);
	}
}

int synth_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return SYNTH_BACK;
	case MENU_TAP_CLOSE:
		return SYNTH_CLOSE;
	case MENU_TAP_BODY:
		break;
	default:
		return SYNTH_STAY;
	}
	switch (i / 10000) {
	case B_SEG:
		if (S.mode != i % 10000) {
			S.mode = i % 10000;
			menu_list_reset(&S.list);
			read_history();
		}
		break;
	case B_SLOT:
		if (i % 10000 == 0)
			clear(); /* the crystal holds the rest */
		else
			take(i % 10000 - 1);
		break;
	case B_ITEM:
		if (i % 10000 < S.ninv) {
			const Inv *v = &S.inv[i % 10000];

			if (v->crystal && !v->busy) {
				if (v->slot != S.crystal_slot)
					S.npick = 0;
				S.crystal_slot = v->slot;
				S.crystal_id = v->id;
			} else {
				add(v);
			}
		}
		break;
	case B_ROW:
		S.hsel = i % 10000 < S.nhist ? i % 10000 : -1;
		S.hkey = -1;
		break;
	case B_KEY:
		press_key(i % 10000);
		break;
	default:
		break;
	}
	return SYNTH_STAY;
}
