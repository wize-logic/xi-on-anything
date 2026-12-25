/*
 * Attachments: big rows over the Puppetmaster's automaton windows. The
 * parts and capacity come from pupio.c, and a tap changes them through
 * the game's own windows, which stay hidden.
 *
 * Each element's capacity, used and most, runs along the top. The head,
 * the frame and the 12 attachment slots are on the left; the owned parts
 * are on the right. A tap on a slot marks it; a tap on a part puts it in
 * the marked slot if it fits there, or where it goes (the head's, the
 * frame's, or the first empty attachment slot). A tap on an attachment
 * that is in, or on a filled attachment slot, takes it off. While the automaton is out the game
 * refuses changes, and the card dims them.
 *
 * The game's text: item names, the filter row's help line (table 0xe,
 * 0x289) as the filter key, "Remove All" (table 9, 0xe3) and "Cancel."
 * (table 0xe, 379). The game draws its title and element names as
 * pictures, so the card shows each element as a colour with its numbers.
 * Slot numbers are ours.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "mods.h"
#include "pupio.h"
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
	H_FILTER = 0x289,
	H_CANCEL = 379,
	LABEL = 128,
	NAME = 64,
	READ_EVERY = 6,
};

/* Tap targets: slots, then parts, then keys. */
enum { T_SLOT = 0, T_PART = 100, K_REMOVE_ALL = 1000, K_CANCEL, K_FILTER };

const char *const HIDE = "automato,statpup,bluinven,bluehelp";

/* points */
const float CARD_W = 760, PAD = 16, ROW_H = 46, KEY_H = 52, GAP = 10, TEXT = 16,
	    SMALL = 12, ICON = 28, CHIP = 10;

const ImU32 SHADE = IM_COL32(0, 0, 0, 90), CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30);

/* Fire, ice, wind, earth, thunder, water, light, dark (H: the order). */
const ImU32 ELEMENT[PUP_ELEMENTS] = {
	IM_COL32(230, 80, 60, 255),   IM_COL32(120, 200, 240, 255),
	IM_COL32(90, 200, 110, 255),  IM_COL32(200, 160, 80, 255),
	IM_COL32(180, 110, 230, 255), IM_COL32(70, 120, 230, 255),
	IM_COL32(240, 240, 240, 255), IM_COL32(110, 90, 130, 255),
};

struct Spot {
	int what;
	ImVec2 a, b;
};

struct St {
	bool labels, hidden, modal;
	char remove_all[LABEL], cancel[LABEL], filter[LABEL];
	struct pup p;
	char names[PUP_MAX][NAME];
	unsigned int names_of;
	int names_n, wait, mark = -1;
	float pt = 1, scroll[2], scroll_max[2], split;
	Spot spots[PUP_SLOTS + PUP_MAX + 4];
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

void item_name(int id, char *out, size_t n)
{
	const ResItem *r = id ? res_item((uint32_t)id) : NULL;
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
	if (--S.wait <= 0 || !S.p.open) {
		unsigned int was = S.p.menu;

		S.wait = READ_EVERY;
		pup_read(&S.p);
		if (S.p.open && S.p.menu != was) {
			S.mark = -1;
			S.scroll[0] = S.scroll[1] = 0;
			fprintf(stderr, "[pup] shown: %d parts\n", S.p.n);
		}
		if (S.names_of != S.p.menu || S.names_n != S.p.n) {
			for (int i = 0; i < S.p.n; ++i)
				item_name(S.p.part[i].id, S.names[i], NAME);
			S.names_of = S.p.menu;
			S.names_n = S.p.n;
		}
	}
	open = S.p.open && !S.p.filtering;
	if (open != S.hidden) {
		S.hidden = open;
		if (open)
			gameui_hide(HIDE);
		else
			gameui_show(HIDE);
	}
	if (open != S.modal) {
		S.modal = open;
		mods_modal(&MOD_PUP, open);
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
		mods_modal(&MOD_PUP, 0);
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

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t, bool off)
{
	dl->AddRectFilled(a, b, down(what) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(TEXT),
		 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), off ? MOD_TEXT_DIM : MOD_TEXT, t, true);
	if (!off)
		spot(what, a, b);
}

/* An element's chip and number, for a part's cost. */
float costs(ImDrawList *dl, const int *cost, float right, float cy)
{
	for (int e = PUP_ELEMENTS - 1; e >= 0; --e) {
		char n[4];
		float tw;

		if (!cost[e])
			continue;
		snprintf(n, sizeof(n), "%d", cost[e]);
		tw = mod_font(1)->CalcTextSizeA(P(SMALL), FLT_MAX, 0, n).x;
		dl->AddText(mod_font(1), P(SMALL),
			    ImVec2(right - tw, cy - P(SMALL) / 2), MOD_TEXT, n);
		right -= tw + P(3);
		dl->AddRectFilled(ImVec2(right - P(CHIP), cy - P(CHIP) / 2),
				  ImVec2(right, cy + P(CHIP) / 2), ELEMENT[e]);
		right -= P(CHIP) + P(6);
	}
	return right;
}

void row(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *lead, int id,
	 const char *name, const int *cost, bool lit, bool dim, bool tap)
{
	ImU32 ink = dim ? MOD_TEXT_DIM : MOD_TEXT;
	float x = a.x + P(8), right = b.x - P(8), cy = (a.y + b.y) / 2;
	ImTextureID t = id ? mod_item_icon((uint32_t)id) : 0;

	if (down(what))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	if (lit)
		dl->AddRect(a, b, MOD_KEY_LIT, 0, 0, P(2));
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
	if (lead[0]) {
		mod_text(dl, false, P(SMALL), ImVec2(x, cy - P(SMALL) / 2),
			 P(22), MOD_TEXT_DIM, lead);
		x += P(24);
	}
	if (t)
		dl->AddImage(ImTextureRef(t), ImVec2(x, cy - P(ICON) / 2),
			     ImVec2(x + P(ICON), cy + P(ICON) / 2));
	x += P(ICON) + P(8);
	if (cost)
		right = costs(dl, cost, right, cy);
	mod_text(dl, true, P(TEXT), ImVec2(x, cy - P(TEXT) / 2), right - x, ink,
		 name);
	if (tap)
		spot(what, a, b);
}

const struct pup_part *part_of(int id, int *index)
{
	for (int i = 0; i < S.p.n; ++i)
		if (S.p.part[i].id == id) {
			if (index)
				*index = i;
			return &S.p.part[i];
		}
	return NULL;
}

void draw_slots(ImDrawList *dl, float x, float top, float w, float bottom)
{
	float full = (float)PUP_SLOTS * P(ROW_H);

	S.scroll_max[0] = SDL_max(0.0f, full - (bottom - top));
	S.scroll[0] = SDL_clamp(S.scroll[0], 0.0f, S.scroll_max[0]);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int s = 0; s < PUP_SLOTS; ++s) {
		ImVec2 a(x, top + (float)s * P(ROW_H) - S.scroll[0]);
		ImVec2 b(x + w, a.y + P(ROW_H));
		int id = S.p.slot[s], i = -1;
		const struct pup_part *p = id ? part_of(id, &i) : NULL;
		char lead[8] = "", name[NAME] = "";

		if (b.y <= top || a.y >= bottom)
			continue;
		if (s >= 2)
			snprintf(lead, sizeof(lead), "%d", s - 1);
		if (i >= 0)
			snprintf(name, sizeof(name), "%s", S.names[i]);
		else if (id)
			item_name(id, name, sizeof(name));
		row(dl, T_SLOT + s, a, b, lead, id, name, p ? p->cost : NULL,
		    s == S.mark, S.p.locked, !S.p.locked);
	}
	dl->PopClipRect();
}

/* 1 when the part's capacity fits what is left. */
bool fits(const struct pup_part *p)
{
	const struct pup_part *out = NULL;

	if (S.mark >= 2 && S.p.slot[S.mark])
		out = part_of(S.p.slot[S.mark], NULL);
	for (int e = 0; e < PUP_ELEMENTS; ++e) {
		int left = S.p.max[e] - S.p.used[e] + (out ? out->cost[e] : 0);

		if (p->cost[e] > left)
			return false;
	}
	return true;
}

void draw_parts(ImDrawList *dl, float x, float top, float w, float bottom)
{
	float full = (float)S.p.n * P(ROW_H);

	S.scroll_max[1] = SDL_max(0.0f, full - (bottom - top));
	S.scroll[1] = SDL_clamp(S.scroll[1], 0.0f, S.scroll_max[1]);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int i = 0; i < S.p.n; ++i) {
		const struct pup_part *p = &S.p.part[i];
		ImVec2 a(x, top + (float)i * P(ROW_H) - S.scroll[1]);
		ImVec2 b(x + w, a.y + P(ROW_H));
		bool in = p->slot >= 0;
		bool dim = S.p.locked || (!in && !fits(p));

		if (b.y <= top || a.y >= bottom)
			continue;
		row(dl, T_PART + i, a, b, "", p->id, S.names[i], p->cost, in,
		    dim, !dim);
	}
	dl->PopClipRect();
}

/* Each element's chip with "used/most", along the top. */
void draw_capacity(ImDrawList *dl, float x, float y, float w)
{
	float step = w / PUP_ELEMENTS;

	for (int e = 0; e < PUP_ELEMENTS; ++e) {
		float ex = x + (float)e * step, cy = y + P(KEY_H) / 2;
		char t[12];

		snprintf(t, sizeof(t), "%d/%d", S.p.used[e], S.p.max[e]);
		dl->AddRectFilled(ImVec2(ex, cy - P(CHIP) / 2),
				  ImVec2(ex + P(CHIP), cy + P(CHIP) / 2),
				  ELEMENT[e]);
		mod_text(dl, true, P(TEXT),
			 ImVec2(ex + P(CHIP + 4), cy - P(TEXT) / 2),
			 step - P(CHIP + 6), MOD_TEXT, t);
	}
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hit;
	float cw, ch, x, y, top, col, body;

	S.pt = mod_points(w);
	S.nspots = 0;
	if (!S.p.open || S.p.filtering) {
		mods_set_hits(&MOD_PUP, NULL, 0);
		return;
	}
	cw = SDL_min(P(CARD_W), w - 2 * P(PAD));
	ch = SDL_min(h - 2 * P(PAD), h * 0.9f);
	x = (w - cw) / 2;
	top = (h - ch) / 2;
	col = (cw - 3 * P(PAD)) / 2;
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SHADE);
	dl->AddRectFilled(ImVec2(x, top), ImVec2(x + cw, top + ch), CARD);
	dl->AddRect(ImVec2(x, top), ImVec2(x + cw, top + ch), EDGE, 0, 0, P(1));
	y = top + P(PAD);
	draw_capacity(dl, x + P(PAD), y, cw - 2 * P(PAD));
	y += P(KEY_H) + P(GAP);
	body = top + ch - P(PAD) - 2 * (P(KEY_H) + P(GAP)) - y;
	S.split = x + P(PAD) + col + P(PAD) / 2;
	draw_slots(dl, x + P(PAD), y, col, y + body);
	draw_parts(dl, x + 2 * P(PAD) + col, y, col, y + body);
	y += body + P(GAP);
	key(dl, K_FILTER, ImVec2(x + 2 * P(PAD) + col, y),
	    ImVec2(x + 2 * P(PAD) + 2 * col, y + P(KEY_H)), S.filter, false);
	key(dl, K_REMOVE_ALL, ImVec2(x + P(PAD), y),
	    ImVec2(x + P(PAD) + col, y + P(KEY_H)), S.remove_all, S.p.locked);
	y += P(KEY_H) + P(GAP);
	key(dl, K_CANCEL, ImVec2(x + P(PAD), y),
	    ImVec2(x + cw - P(PAD), y + P(KEY_H)), S.cancel, false);
	hit = mod_rect{ x, top, cw, ch };
	mods_set_hits(&MOD_PUP, &hit, 1);
}

int spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i)
		if (x >= S.spots[i].a.x && x < S.spots[i].b.x &&
		    y >= S.spots[i].a.y && y < S.spots[i].b.y)
			return i;
	return -1;
}

/* Heads go in slot 0, frames in 1, attachments in 2 to 13. */
bool takes(int slot, const struct pup_part *p)
{
	return p->kind == 2 ? slot >= 2 : slot == p->kind;
}

/* Where a part goes when no slot is marked, or the mark cannot take it. */
int slot_for(const struct pup_part *p)
{
	if (p->kind != 2)
		return p->kind;
	for (int s = 2; s < PUP_SLOTS; ++s)
		if (!S.p.slot[s])
			return s;
	return -1;
}

void tap(int what)
{
	if (what == K_CANCEL) {
		pup_close();
	} else if (what == K_REMOVE_ALL) {
		pup_remove_all(&S.p);
	} else if (what == K_FILTER) {
		pup_filter(&S.p);
	} else if (what >= T_PART) {
		const struct pup_part *p = &S.p.part[what - T_PART];
		int slot = S.mark >= 0 && takes(S.mark, p) ? S.mark :
							     slot_for(p);

		if (p->slot >= 2)
			pup_remove(&S.p, p->slot);
		else if (p->slot < 0 && slot >= 0)
			pup_set(&S.p, what - T_PART, slot);
		S.mark = -1;
	} else {
		int s = what - T_SLOT;

		if (s >= 2 && S.p.slot[s]) {
			pup_remove(&S.p, s);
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

extern "C" const struct mod MOD_PUP = {
	"pup",
	"Attachments",
	"Big rows over the Puppetmaster's automaton parts.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
