/*
 * Set Spells: big rows over the Blue Mage's set spells windows. The
 * slots and the learned spells come from bluio.c, and a tap changes them
 * through the game's own windows, which stay hidden.
 *
 * The set slots are on the left, with the points used and the most the
 * level allows. The learned spells are on the right, each with its
 * points. A tap on an empty slot marks it; a tap on a learned spell sets
 * it in the marked slot, or the first empty one. A tap on a set slot, or
 * on a spell that is set, takes it off.
 *
 * The filter key opens the game's own category window, whose rows are
 * pictures; the card steps aside until it closes.
 *
 * The game's text: spell names, the filter row's help line (table 0xe,
 * 0x28a) as the filter key, "Remove All" (table 9, 0xe3) and
 * "Cancel." (table 0xe, 379). The game draws its title and points label
 * as pictures, so the card shows the numbers alone. Slot numbers are
 * ours.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "bluio.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/game.h"
#include "../svc/gameui.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_LABELS = 9,
	CAT_HELP = 0xe,
	L_REMOVE_ALL = 0xe3,
	H_FILTER = 0x28a,
	H_CANCEL = 379,
	LABEL = 128,
	NAME = 64,
	READ_EVERY = 6,
};

/* Tap targets: slots, then spells, then keys. */
enum { T_SLOT = 0, T_SPELL = 100, K_REMOVE_ALL = 1000, K_CANCEL, K_FILTER };

const char *const HIDE = "bluequip,bluinven,bluepoin,bluehelp,persona";

/* points */
const float CARD_W = 760, PAD = 16, ROW_H = 46, KEY_H = 52, GAP = 10, TEXT = 16,
	    SMALL = 12;

const ImU32 SHADE = IM_COL32(0, 0, 0, 90), CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30);

struct Spot {
	int what;
	ImVec2 a, b;
};

struct St {
	bool labels, hidden, modal;
	char remove_all[LABEL], cancel[LABEL], filter[LABEL];
	struct blu b;
	char names[BLU_MAX][NAME];
	unsigned int names_of;
	int names_n, wait, mark = -1;
	float pt = 1, scroll[2], scroll_max[2];
	float split; /* x between the two lists */
	Spot spots[BLU_SLOTS + BLU_MAX + 4];
	int nspots;
	int held = -1, held_id = -1, col;
	float y0, scroll0;
	bool dragged;
} S;

float P(float points)
{
	return points * S.pt;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[256];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void spell_name(int id, char *out, size_t n)
{
	const ResSpell *r = res_spell((uint32_t)id);
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void frame(void)
{
	bool open;

	if (!S.labels) {
		S.labels = true;
		game_text(CAT_LABELS, L_REMOVE_ALL, S.remove_all,
			  sizeof(S.remove_all));
		game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
		game_text(CAT_HELP, H_FILTER, S.filter, sizeof(S.filter));
	}
	if (--S.wait <= 0 || !S.b.open) {
		unsigned int was = S.b.menu;

		S.wait = READ_EVERY;
		blu_read(&S.b);
		if (S.b.open && S.b.menu != was) {
			S.mark = -1;
			S.scroll[0] = S.scroll[1] = 0;
			fprintf(stderr, "[blu] shown: %d slots, %d/%d points\n",
				S.b.usable, S.b.used, S.b.max);
		}
		if (S.names_of != S.b.menu || S.names_n != S.b.n) {
			for (int i = 0; i < S.b.n; ++i)
				spell_name(S.b.spell[i].id, S.names[i], NAME);
			S.names_of = S.b.menu;
			S.names_n = S.b.n;
		}
	}
	open = S.b.open && !S.b.filtering;
	if (open != S.hidden) {
		S.hidden = open;
		if (open)
			gameui_hide(HIDE);
		else
			gameui_show(HIDE);
	}
	if (open != S.modal) {
		S.modal = open;
		mods_modal(&MOD_BLU, open);
		S.held = -1;
	}
}

void on(int up)
{
	if (up)
		return;
	if (S.hidden) {
		S.hidden = false;
		gameui_show(HIDE);
	}
	if (S.modal) {
		S.modal = false;
		mods_modal(&MOD_BLU, 0);
	}
}

void spot(int what, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ what, a, b };
}

bool down(int what)
{
	return S.held >= 0 && S.spots[S.held].what == what;
}

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t)
{
	dl->AddRectFilled(a, b, down(what) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(TEXT),
		 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), MOD_TEXT, t, true);
	spot(what, a, b);
}

/* One row: a name on the left, points on the right. */
void row(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *lead,
	 const char *name, int cost, bool lit, bool dim, bool tap)
{
	ImU32 ink = dim ? MOD_TEXT_DIM : MOD_TEXT;
	float x = a.x + P(10), right = b.x - P(10);
	char n[12];

	if (down(what))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	if (lit)
		dl->AddRect(a, b, MOD_KEY_LIT, 0, 0, P(2));
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
	if (lead[0]) {
		mod_text(dl, false, P(SMALL),
			 ImVec2(x, a.y + (P(ROW_H) - P(SMALL)) / 2), P(24),
			 MOD_TEXT_DIM, lead);
		x += P(28);
	}
	if (cost > 0) {
		float tw;

		snprintf(n, sizeof(n), "%d", cost);
		tw = mod_font(1)->CalcTextSizeA(P(TEXT), FLT_MAX, 0, n).x;
		dl->AddText(mod_font(1), P(TEXT),
			    ImVec2(right - tw, a.y + (P(ROW_H) - P(TEXT)) / 2),
			    ink, n);
		right -= tw + P(10);
	}
	mod_text(dl, true, P(TEXT), ImVec2(x, a.y + (P(ROW_H) - P(TEXT)) / 2),
		 right - x, ink, name);
	if (tap)
		spot(what, a, b);
}

const char *name_of(int id)
{
	for (int i = 0; i < S.b.n; ++i)
		if (S.b.spell[i].id == id)
			return S.names[i];
	return "";
}

int cost_of(int id)
{
	for (int i = 0; i < S.b.n; ++i)
		if (S.b.spell[i].id == id)
			return S.b.spell[i].cost;
	return 0;
}

void draw_slots(ImDrawList *dl, float x, float top, float w, float bottom)
{
	float full = (float)BLU_SLOTS * P(ROW_H);

	S.scroll_max[0] = SDL_max(0.0f, full - (bottom - top));
	S.scroll[0] = SDL_clamp(S.scroll[0], 0.0f, S.scroll_max[0]);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int s = 0; s < BLU_SLOTS; ++s) {
		ImVec2 a(x, top + (float)s * P(ROW_H) - S.scroll[0]);
		ImVec2 b(x + w, a.y + P(ROW_H));
		bool usable = s < S.b.usable;
		char lead[8];
		int id = S.b.slot[s];

		if (b.y <= top || a.y >= bottom)
			continue;
		snprintf(lead, sizeof(lead), "%d", s + 1);
		row(dl, T_SLOT + s, a, b, lead, id ? name_of(id) : "",
		    id ? cost_of(id) : 0, s == S.mark, !usable, usable);
	}
	dl->PopClipRect();
}

void draw_spells(ImDrawList *dl, float x, float top, float w, float bottom)
{
	float full = (float)S.b.n * P(ROW_H);
	int left = S.b.max - S.b.used;

	if (S.mark >= 0 && S.b.slot[S.mark])
		left += cost_of(S.b.slot[S.mark]);
	S.scroll_max[1] = SDL_max(0.0f, full - (bottom - top));
	S.scroll[1] = SDL_clamp(S.scroll[1], 0.0f, S.scroll_max[1]);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int i = 0; i < S.b.n; ++i) {
		const struct blu_spell *p = &S.b.spell[i];
		ImVec2 a(x, top + (float)i * P(ROW_H) - S.scroll[1]);
		ImVec2 b(x + w, a.y + P(ROW_H));
		bool set = p->slot >= 0, dim = !set && p->cost > left;

		if (b.y <= top || a.y >= bottom)
			continue;
		row(dl, T_SPELL + i, a, b, "", S.names[i], p->cost, set, dim,
		    !dim);
	}
	dl->PopClipRect();
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hit;
	float cw, ch, x, y, top, col, body;
	char points[32];

	S.pt = mod_points(w);
	S.nspots = 0;
	if (!S.b.open || S.b.filtering) {
		mods_set_hits(&MOD_BLU, NULL, 0);
		return;
	}
	cw = SDL_min(P(CARD_W), w - 2 * P(PAD));
	ch = SDL_min(h - 2 * P(PAD), h * 0.86f);
	x = (w - cw) / 2;
	top = (h - ch) / 2;
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SHADE);
	dl->AddRectFilled(ImVec2(x, top), ImVec2(x + cw, top + ch), CARD);
	dl->AddRect(ImVec2(x, top), ImVec2(x + cw, top + ch), EDGE, 0, 0, P(1));
	y = top + P(PAD);
	col = (cw - 3 * P(PAD)) / 2;
	snprintf(points, sizeof(points), "%d / %d", S.b.used, S.b.max);
	mod_text(dl, true, P(TEXT + 2),
		 ImVec2(x + P(PAD), y + (P(KEY_H) - P(TEXT + 2)) / 2), col,
		 MOD_TEXT, points);
	key(dl, K_FILTER, ImVec2(x + 2 * P(PAD) + col, y),
	    ImVec2(x + 2 * P(PAD) + 2 * col, y + P(KEY_H)), S.filter);
	y += P(KEY_H) + P(GAP);
	body = top + ch - P(PAD) - P(KEY_H) - P(GAP) - y;
	S.split = x + P(PAD) + col + P(PAD) / 2;
	draw_slots(dl, x + P(PAD), y, col, y + body);
	draw_spells(dl, x + 2 * P(PAD) + col, y, col, y + body);
	y += body + P(GAP);
	key(dl, K_REMOVE_ALL, ImVec2(x + P(PAD), y),
	    ImVec2(x + P(PAD) + col, y + P(KEY_H)), S.remove_all);
	key(dl, K_CANCEL, ImVec2(x + 2 * P(PAD) + col, y),
	    ImVec2(x + 2 * P(PAD) + 2 * col, y + P(KEY_H)), S.cancel);
	hit = mod_rect{ x, top, cw, ch };
	mods_set_hits(&MOD_BLU, &hit, 1);
}

int spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i)
		if (x >= S.spots[i].a.x && x < S.spots[i].b.x &&
		    y >= S.spots[i].a.y && y < S.spots[i].b.y)
			return i;
	return -1;
}

int first_empty(void)
{
	for (int s = 0; s < S.b.usable; ++s)
		if (!S.b.slot[s])
			return s;
	return -1;
}

void tap(int what)
{
	if (what == K_CANCEL) {
		blu_close();
	} else if (what == K_FILTER) {
		blu_filter(&S.b);
	} else if (what == K_REMOVE_ALL) {
		blu_remove_all(&S.b);
	} else if (what >= T_SPELL) {
		const struct blu_spell *p = &S.b.spell[what - T_SPELL];
		int slot = S.mark >= 0 ? S.mark : first_empty();

		if (p->slot >= 0)
			blu_remove(&S.b, p->slot);
		else if (slot >= 0)
			blu_set(&S.b, what - T_SPELL, slot);
		S.mark = -1;
	} else {
		int s = what - T_SLOT;

		if (S.b.slot[s]) {
			blu_remove(&S.b, s);
			S.mark = -1;
		} else {
			S.mark = s == S.mark ? -1 : s;
		}
	}
	S.wait = 0;
}

void pointer(int id, int phase, float x, float y)
{
	int k;

	if (phase == MOD_DOWN) {
		S.held = spot_at(x, y);
		S.held_id = id;
		S.y0 = y;
		S.col = x >= S.split ? 1 : 0;
		S.scroll0 = S.scroll[S.col];
		S.dragged = false;
		return;
	}
	if (id != S.held_id)
		return;
	if (phase == MOD_MOVE) {
		if (SDL_fabsf(y - S.y0) > P(8))
			S.dragged = true;
		if (S.dragged) {
			S.scroll[S.col] = SDL_clamp(S.scroll0 - (y - S.y0),
						    0.0f, S.scroll_max[S.col]);
			S.held = -1;
		}
		return;
	}
	k = S.held;
	S.held = -1;
	S.held_id = -1;
	if (phase == MOD_UP && !S.dragged && k >= 0 && k == spot_at(x, y))
		tap(S.spots[k].what);
}

} // namespace

extern "C" const struct mod MOD_BLU = {
	"blu", "Set Spells", "Big rows over the Blue Mage's set spells.",
	0,     on,	     frame,
	draw,  pointer,	     NULL,
};
