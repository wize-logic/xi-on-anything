/*
 * Monstrosity: big keys over the game's Monstrosity windows, which come
 * from monio.c. The ability lists are the main menu mod's (actlist.cpp).
 *
 *  - After a K.O., the window's title over its two rows, each a key with
 *    the row's help line. A tap picks through the window's own input.
 *  - Over Customize's list, a panel on the left. Rows are dim outside the
 *    Feretory, where the game takes no change. Cancel closes the list.
 *     - Species: each species you have. A tap picks through the list's
 *       own input, which asks the game's yes or no when the family
 *       changes (the yes/no mod shows it). The species you are is dim.
 *     - Instincts: the twelve slots over the instincts you have, with
 *       their points. Tap a slot, then an instinct to put it there, or the
 *       one it holds to take it out; with no slot picked the first empty
 *       one takes it. A row of the instincts' costs narrows the list to
 *       one cost. Remove All is the list's own row.
 *     - Names: the name's two words over the words; a tap sets the one
 *       picked.
 *    Species and instincts have a family key, which lists the families of
 *    the game's family filter, as it does.
 *
 * The panel does not hold the mods' prompt: the game's window behind it
 * still takes the game's keys.
 *
 * The game's text: "K.O." (table 0xd, 57), the help lines (0xe, 695, 694,
 * 701, 703), "Cancel." (0xe, 379), "(Remove All)" (9, 227), "Cost" (9,
 * 258), species and instinct item names and the name words. The family
 * names, "Unsort", "Descriptor 1" and "Descriptor 2" are the game's
 * pictures (keytops3 and windowps), typed out.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "mods.h"
#include "monio.h"
#include "ui.hpp"
#include "../svc/game.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_LABEL = 9,
	CAT_TITLE = 0xd,
	CAT_HELP = 0xe,
	T_KO = 57,
	H_RETRY = 695,
	H_END = 694,
	H_SPECIES = 701,
	H_NAME = 703,
	H_CANCEL = 379,
	L_REMOVE_ALL = 227,
	L_COST = 258,
	LABEL = 128,
	NAME = 80,
	COSTS = 32,
	/* frames between reads of the game's windows */
	READ_EVERY = 6,
	K_CANCEL = 1000,
	K_RETRY,
	K_END,
	K_REMOVE_ALL,
	K_FAMILY,
	K_PART = 1100, /* + part */
	K_SLOT = 1200, /* + slot */
	K_PICK_FAMILY = 1300, /* + row of FAMILIES */
	K_COST = 1400, /* + cost */
};

/* The family filter's rows (mp_mntp2) and what each writes. */
const struct {
	const char *name;
	int family;
} FAMILIES[] = {
	{ "Unsort", -1 },   { "Aquans", 1 },	 { "Amorphs", 2 },
	{ "Arcana", 3 },    { "Archaia", 4 },	 { "Undead", 5 },
	{ "Vermin", 6 },    { "Vorageans", 7 },	 { "Elementals", 8 },
	{ "Empty", 9 },	    { "Demons", 10 },	 { "Dragons", 11 },
	{ "Birds", 12 },    { "Beasts", 13 },	 { "Plantoids", 14 },
	{ "Lizards", 15 },  { "Luminians", 16 }, { "Luminions", 17 },
	{ "Beastmen", 18 }, { "Other", 19 },
};
const int NFAMILIES = (int)SDL_arraysize(FAMILIES);

const char *const PARTS[MON_PARTS] = { "Descriptor 1", "Descriptor 2" };

/* points */
const float PANEL_W = 420, PAD = 14, ROW_H = 44, KEY_H = 56, TEXT = 15,
	    SMALL = 13, ICON = 32, DEAD_W = 420, CHIP_H = 36, SLOT_H = 40;
/* clear of the status icons above and the buff lists on the right */
const float PANEL_X = 64, PANEL_Y = 100, PANEL_MAX_H = 0.78f;

const ImU32 CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30),
	    LIT = IM_COL32(224, 192, 96, 255);

struct Spot {
	int what;
	ImVec2 a, b;
};

struct St {
	bool labels;
	char ko[LABEL], retry[LABEL], end[LABEL], species[LABEL],
		name_help[LABEL], cancel[LABEL], remove_all[LABEL], cost[LABEL];
	struct mon_view v;
	char names[MON_ROWS][NAME];
	char slots[MON_SLOTS][NAME];
	char words[MON_PARTS][NAME];
	int shown[MON_ROWS], nshown;
	int costs[COSTS], ncosts;
	int wait, last_kind, last_n;
	bool families; /* the family rows are shown */
	int pick_slot = -1; /* instincts: the slot picked */
	int cost_only = -1; /* instincts: the one cost shown, -1 all */
	float pt = 1, scroll, scroll_max;
	Spot spots[MON_ROWS + 64];
	int nspots;
	int held = -1, held_id = -1;
	float y0, scroll0;
	bool dragged;
	struct mod_rect hits[2];
	int nhits;
} S;

float P(float points)
{
	return points * S.pt;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
	fprintf(stderr, "[monster] text 0x%x/%d: %s\n", cat, id, out);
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

void word_name(int n, char *out, size_t cap)
{
	char raw[32];

	mon_word(n, raw, sizeof(raw));
	res_utf8(raw, (size_t)-1, out, cap, 0);
}

const char *family_name(int family)
{
	for (int i = 0; i < NFAMILIES; ++i)
		if (FAMILIES[i].family == family)
			return FAMILIES[i].name;
	return FAMILIES[0].name;
}

void add_cost(int c)
{
	for (int i = 0; i < S.ncosts; ++i)
		if (S.costs[i] == c)
			return;
	if (S.ncosts < COSTS)
		S.costs[S.ncosts++] = c;
}

/* The rows shown: all, or the instincts of the one cost picked. */
void make_shown(void)
{
	S.nshown = 0;
	S.ncosts = 0;
	for (int i = 0; i < S.v.n; ++i) {
		const struct mon_row *r = &S.v.row[i];

		if (S.v.kind == MON_INSTINCTS)
			add_cost(r->cost);
		if (S.v.kind == MON_INSTINCTS && S.cost_only >= 0 &&
		    r->cost != S.cost_only)
			continue;
		S.shown[S.nshown++] = i;
	}
	SDL_qsort(S.costs, (size_t)S.ncosts, sizeof(S.costs[0]),
		  [](const void *a, const void *b) {
			  return *(const int *)a - *(const int *)b;
		  });
}

void make_names(void)
{
	bool fresh = S.v.kind != S.last_kind || S.v.n != S.last_n;

	for (int i = 0; i < S.v.n; ++i) {
		const struct mon_row *r = &S.v.row[i];

		if (S.v.kind == MON_NAME)
			word_name(r->word, S.names[i], sizeof(S.names[i]));
		else
			item_name(r->item, S.names[i], sizeof(S.names[i]));
		if (fresh)
			fprintf(stderr, "[monster] row %d: 0x%x %s %d%s%s\n",
				r->index, r->item ? r->item : (unsigned)r->word,
				S.names[i], r->cost, r->now ? " (now)" : "",
				r->dim ? " dim" : "");
	}
	for (int s = 0; s < MON_SLOTS; ++s)
		item_name(S.v.slot[s], S.slots[s], sizeof(S.slots[s]));
	for (int p = 0; p < MON_PARTS; ++p)
		word_name(S.v.words[p], S.words[p], sizeof(S.words[p]));
	if (fresh && S.v.kind != S.last_kind) {
		fprintf(stderr, "[monster] window %d shown\n", S.v.kind);
		S.families = false;
		S.pick_slot = -1;
		S.cost_only = -1;
		S.scroll = 0;
	}
	S.last_kind = S.v.kind;
	S.last_n = S.v.n;
	make_shown();
}

void frame(void)
{
	if (!S.labels) {
		S.labels = true;
		game_text(CAT_TITLE, T_KO, S.ko, sizeof(S.ko));
		game_text(CAT_HELP, H_RETRY, S.retry, sizeof(S.retry));
		game_text(CAT_HELP, H_END, S.end, sizeof(S.end));
		game_text(CAT_HELP, H_SPECIES, S.species, sizeof(S.species));
		game_text(CAT_HELP, H_NAME, S.name_help, sizeof(S.name_help));
		game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
		game_text(CAT_LABEL, L_REMOVE_ALL, S.remove_all,
			  sizeof(S.remove_all));
		game_text(CAT_LABEL, L_COST, S.cost, sizeof(S.cost));
	}
	if (--S.wait > 0)
		return;
	S.wait = READ_EVERY;
	mon_read(&S.v);
	make_names();
}

/* A help line, wrapped to w. Returns its height. */
float wrapped(ImDrawList *dl, ImVec2 at, float w, const char *t)
{
	ImFont *f = mod_font(0);

	dl->AddText(f, P(TEXT), at, MOD_TEXT, t, NULL, w);
	return f->CalcTextSizeA(P(TEXT), FLT_MAX, w, t).y;
}

void spot(int what, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)SDL_arraysize(S.spots))
		S.spots[S.nspots++] = Spot{ what, a, b };
}

bool held_on(int what)
{
	return S.held >= 0 && S.spots[S.held].what == what;
}

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, bool dim = false)
{
	dl->AddRectFilled(a, b, held_on(what) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, lit ? LIT : MOD_KEY_EDGE, 0, 0, P(lit ? 2 : 1));
	mod_text(dl, true, P(TEXT),
		 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), dim ? MOD_TEXT_DIM : MOD_TEXT, t, true);
	if (!dim)
		spot(what, a, b);
}

/* The K.O. title over its two rows, at the top in the middle. */
void draw_dead(ImDrawList *dl, float w)
{
	float kw = SDL_min(P(DEAD_W), w - 2 * P(PAD)), kh = P(KEY_H);
	float th = P(TEXT) + 2 * P(PAD);
	ImVec2 a((w - kw) / 2, P(PANEL_Y));
	float h = th + 2 * kh + 2 * P(PAD);

	dl->AddRectFilled(a, ImVec2(a.x + kw, a.y + h), CARD);
	dl->AddRect(a, ImVec2(a.x + kw, a.y + h), EDGE, 0, 0, P(1));
	mod_text(dl, true, P(TEXT), ImVec2(a.x + P(PAD), a.y + P(PAD)),
		 kw - 2 * P(PAD), MOD_TEXT, S.ko);
	key(dl, K_RETRY, ImVec2(a.x + P(PAD), a.y + th),
	    ImVec2(a.x + kw - P(PAD), a.y + th + kh), S.retry);
	key(dl, K_END, ImVec2(a.x + P(PAD), a.y + th + kh + P(PAD)),
	    ImVec2(a.x + kw - P(PAD), a.y + th + 2 * kh + P(PAD)), S.end);
	S.hits[S.nhits++] = mod_rect{ a.x, a.y, kw, h };
}

void row_base(ImDrawList *dl, int what, ImVec2 a, ImVec2 b)
{
	if (held_on(what))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
}

void draw_row(ImDrawList *dl, int i, ImVec2 a, ImVec2 b)
{
	const struct mon_row *r = &S.v.row[i];
	ImU32 ink = r->dim ? MOD_TEXT_DIM : r->now ? LIT : MOD_TEXT;
	float x = a.x + P(8), cy = (a.y + b.y - P(TEXT)) / 2, right = b.x;
	char c[16];

	row_base(dl, i, a, b);
	if (ImTextureID t = r->item ? mod_item_icon(r->item) : 0) {
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, a.y + (P(ROW_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    a.y + (P(ROW_H) + P(ICON)) / 2),
			     ImVec2(0, 0), ImVec2(1, 1),
			     r->dim ? IM_COL32(255, 255, 255, 110) :
				      IM_COL32(255, 255, 255, 255));
		x += P(ICON) + P(10);
	}
	if (S.v.kind == MON_INSTINCTS) {
		snprintf(c, sizeof(c), "%d", r->cost);
		mod_text(dl, true, P(TEXT), ImVec2(b.x - P(40), cy), P(32), ink,
			 c);
		right = b.x - P(44);
	}
	mod_text(dl, r->now, P(TEXT), ImVec2(x, cy), right - P(8) - x, ink,
		 S.names[i]);
	if (!r->dim)
		spot(i, a, b);
}

void draw_family_row(ImDrawList *dl, int f, ImVec2 a, ImVec2 b)
{
	bool now = FAMILIES[f].family == S.v.family;

	row_base(dl, K_PICK_FAMILY + f, a, b);
	mod_text(dl, now, P(TEXT),
		 ImVec2(a.x + P(8), (a.y + b.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), now ? LIT : MOD_TEXT, FAMILIES[f].name);
	spot(K_PICK_FAMILY + f, a, b);
}

/* The twelve slots, four across, then the points. Returns its height. */
float draw_slots(ImDrawList *dl, float x, float y, float w)
{
	float cw = (w - 3 * P(4)) / 4;
	char t[48];

	for (int s = 0; s < MON_SLOTS; ++s) {
		ImVec2 a(x + (float)(s % 4) * (cw + P(4)),
			 y + (float)(s / 4) * (P(SLOT_H) + P(4)));
		ImVec2 b(a.x + cw, a.y + P(SLOT_H));
		bool lit = s == S.pick_slot;

		dl->AddRectFilled(a, b,
				  held_on(K_SLOT + s) ? MOD_KEY_BG_DOWN :
							MOD_KEY_BG);
		dl->AddRect(a, b, lit ? LIT : MOD_KEY_EDGE, 0, 0,
			    P(lit ? 2 : 1));
		mod_text(dl, false, P(SMALL),
			 ImVec2(a.x + P(4), a.y + (P(SLOT_H) - P(SMALL)) / 2),
			 cw - P(8), MOD_TEXT, S.slots[s][0] ? S.slots[s] : "-");
		if (S.v.feretory)
			spot(K_SLOT + s, a, b);
	}
	y += 3 * (P(SLOT_H) + P(4));
	snprintf(t, sizeof(t), "%s %d/%d", S.cost, S.v.used, S.v.most);
	mod_text(dl, true, P(TEXT), ImVec2(x, y + P(4)), w, MOD_TEXT, t);
	return 3 * (P(SLOT_H) + P(4)) + P(TEXT) + P(10);
}

/* One chip per cost the instincts have; the lit one narrows the list. */
float draw_costs(ImDrawList *dl, float x, float y, float w)
{
	float cx = x, cw = P(44);
	char t[16];

	for (int i = 0; i < S.ncosts && cx + cw <= x + w; ++i) {
		snprintf(t, sizeof(t), "%d", S.costs[i]);
		key(dl, K_COST + S.costs[i], ImVec2(cx, y),
		    ImVec2(cx + cw, y + P(CHIP_H)), t,
		    S.costs[i] == S.cost_only);
		cx += cw + P(4);
	}
	return P(CHIP_H) + P(6);
}

/* The name's two words, each a key that picks which the list sets. */
float draw_parts(ImDrawList *dl, float x, float y, float w)
{
	float kw = (w - P(6)) / 2;
	char t[2 * NAME];

	for (int p = 0; p < MON_PARTS; ++p) {
		ImVec2 a(x + (float)p * (kw + P(6)), y);

		snprintf(t, sizeof(t), "%s: %s", PARTS[p],
			 S.words[p][0] ? S.words[p] : "-");
		key(dl, K_PART + p, a, ImVec2(a.x + kw, a.y + P(KEY_H)), t,
		    p == S.v.part);
	}
	return P(KEY_H) + P(8);
}

void draw_list(ImDrawList *dl, float w, float h)
{
	float pw = SDL_min(P(PANEL_W), w - 2 * P(PAD));
	float x = SDL_min(P(PANEL_X), w - pw - P(PAD)), y = P(PANEL_Y);
	float iw = pw - 2 * P(PAD), cy = y + P(PAD);
	float most = SDL_min(h * PANEL_MAX_H, h - y - P(PAD));
	float foot = P(ROW_H) + P(PAD), body, by, top;
	int n = S.families ? NFAMILIES : S.nshown;
	bool family = S.v.kind != MON_NAME;

	/* the card's height is known once its top is laid out: draw over */
	dl->ChannelsSplit(2);
	dl->ChannelsSetCurrent(1);
	if (S.v.kind == MON_SPECIES)
		cy += wrapped(dl, ImVec2(x + P(PAD), cy), iw, S.species) + P(8);
	else if (S.v.kind == MON_NAME)
		cy += wrapped(dl, ImVec2(x + P(PAD), cy), iw, S.name_help) +
		      P(8);
	if (S.v.kind == MON_INSTINCTS)
		cy += draw_slots(dl, x + P(PAD), cy, iw);
	if (S.v.kind == MON_NAME)
		cy += draw_parts(dl, x + P(PAD), cy, iw);
	if (family) {
		key(dl, K_FAMILY, ImVec2(x + P(PAD), cy),
		    ImVec2(x + pw - P(PAD), cy + P(CHIP_H)),
		    family_name(S.v.family), S.families);
		cy += P(CHIP_H) + P(6);
	}
	if (S.v.kind == MON_INSTINCTS && !S.families)
		cy += draw_costs(dl, x + P(PAD), cy, iw);
	by = cy;
	body = SDL_min((float)n * P(ROW_H),
		       SDL_max(P(ROW_H), most - (by - y) - foot));
	S.scroll_max = SDL_max(0.0f, (float)n * P(ROW_H) - body);
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
	dl->PushClipRect(ImVec2(x, by), ImVec2(x + pw, by + body), true);
	for (int i = 0; i < n; ++i) {
		ImVec2 a, b;

		top = by + (float)i * P(ROW_H) - S.scroll;
		if (top + P(ROW_H) < by || top > by + body)
			continue;
		a = ImVec2(x, top);
		b = ImVec2(x + pw, top + P(ROW_H));
		if (S.families)
			draw_family_row(dl, i, a, b);
		else
			draw_row(dl, S.shown[i], a, b);
	}
	dl->PopClipRect();
	if (S.v.kind == MON_INSTINCTS && S.v.remove_all >= 0) {
		float half = (pw - 3 * P(PAD)) / 2;

		key(dl, K_REMOVE_ALL,
		    ImVec2(x + P(PAD), by + body + P(PAD) / 2),
		    ImVec2(x + P(PAD) + half, by + body + foot - P(PAD) / 2),
		    S.remove_all, false, !S.v.feretory);
		key(dl, K_CANCEL,
		    ImVec2(x + pw - P(PAD) - half, by + body + P(PAD) / 2),
		    ImVec2(x + pw - P(PAD), by + body + foot - P(PAD) / 2),
		    S.cancel);
	} else {
		key(dl, K_CANCEL, ImVec2(x + P(PAD), by + body + P(PAD) / 2),
		    ImVec2(x + pw - P(PAD), by + body + foot - P(PAD) / 2),
		    S.cancel);
	}
	dl->ChannelsSetCurrent(0);
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + pw, by + body + foot), CARD);
	dl->AddRect(ImVec2(x, y), ImVec2(x + pw, by + body + foot), EDGE, 0, 0,
		    P(1));
	dl->ChannelsMerge();
	S.hits[S.nhits++] = mod_rect{ x, y, pw, by + body + foot - y };
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();

	S.pt = mod_points(w);
	S.nspots = 0;
	S.nhits = 0;
	if (S.v.kind == MON_DEAD)
		draw_dead(dl, w);
	else if (S.v.kind != MON_NONE)
		draw_list(dl, w, h);
	mods_set_hits(&MOD_MONSTER, S.nhits ? S.hits : NULL, S.nhits);
}

int spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i)
		if (x >= S.spots[i].a.x && x < S.spots[i].b.x &&
		    y >= S.spots[i].a.y && y < S.spots[i].b.y)
			return i;
	return -1;
}

/* The slot a picked instinct goes to: the one picked, else the first
 * empty one, else -1.
 */
int slot_for(void)
{
	if (S.pick_slot >= 0)
		return S.pick_slot;
	for (int s = 0; s < MON_SLOTS; ++s)
		if (!S.v.slot[s])
			return s;
	return -1;
}

void tap_row(const struct mon_row *r)
{
	int s;

	switch (S.v.kind) {
	case MON_SPECIES:
		mon_species_pick(r->index);
		break;
	case MON_INSTINCTS:
		s = slot_for();
		if (s >= 0 && mon_instinct_set(s, r->item))
			S.pick_slot = -1;
		break;
	case MON_NAME:
		mon_name_pick(r->word);
		break;
	default:
		break;
	}
}

void tap(int what)
{
	if (what == K_RETRY) {
		mon_dead_pick(MON_RETRY);
	} else if (what == K_END) {
		mon_dead_pick(MON_END);
	} else if (what == K_CANCEL) {
		if (S.families)
			S.families = false;
		else
			mon_cancel(S.v.kind);
	} else if (what == K_REMOVE_ALL) {
		mon_instinct_remove_all(&S.v);
	} else if (what == K_FAMILY) {
		S.families = !S.families;
		S.scroll = 0;
	} else if (what >= K_COST) {
		S.cost_only = what - K_COST == S.cost_only ? -1 : what - K_COST;
		S.scroll = 0;
	} else if (what >= K_PICK_FAMILY) {
		mon_family(FAMILIES[what - K_PICK_FAMILY].family);
		S.families = false;
		S.scroll = 0;
	} else if (what >= K_SLOT) {
		int s = what - K_SLOT;

		/* the picked slot again takes its instinct out */
		if (s == S.pick_slot && S.v.slot[s])
			mon_instinct_set(s, S.v.slot[s]);
		S.pick_slot = s == S.pick_slot ? -1 : s;
	} else if (what >= K_PART) {
		mon_name_part(what - K_PART);
	} else if (what >= 0 && what < S.v.n) {
		tap_row(&S.v.row[what]);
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
		S.scroll0 = S.scroll;
		S.dragged = false;
		return;
	}
	if (id != S.held_id)
		return;
	if (phase == MOD_MOVE) {
		if (SDL_fabsf(y - S.y0) > P(8))
			S.dragged = true;
		if (S.dragged) {
			S.scroll = SDL_clamp(S.scroll0 - (y - S.y0), 0.0f,
					     S.scroll_max);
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

void on(int up)
{
	(void)up;
	S.held = -1;
}

} // namespace

extern "C" const struct mod MOD_MONSTER = {
	"monster",
	"Monstrosity",
	"Big keys over the K.O. choice and Customize's species, instincts "
	"and names.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
