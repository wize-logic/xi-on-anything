/*
 * Trust Ascension: big keys over the game's Trust Ascension windows,
 * which come from ascendio.c. The Status list's Trust Ascension row opens
 * them.
 *
 *  - The menu: Alter Ego Points and the six alter ego types, each a key
 *    with its help line, dim where the game greys the row.
 *  - Alter ego points: your points over the categories, then a
 *    category's entries with their level, most and next cost. A tap on
 *    an entry asks the game's own question, which the yes/no mod shows.
 *    Entries maxed, too dear, or where spending is not taken are dim.
 *  - Celestite: the six types as keys, the ten slots of the one shown and
 *    the celestite you own. Tap a slot and a celestite, in either order,
 *    to put it there; the slot's own celestite, or the marked slot again,
 *    empties it. Cancel first unmarks what is marked. The
 *    game sends each change. Locked slots and celestite your level or the
 *    type will not take are dim.
 *
 * The panel does not hold the mods' prompt: the game's windows behind it
 * still take the game's keys.
 *
 * The game's text: "Trust Ascension" (table 0xd, 201), the help lines
 * (0xe, 1096, 1100 to 1105, 1106 to 1111), "Cancel." (0xe, 379), the
 * categories' and entries' names, celestite item names. The rows' names
 * of the menu are its pictures, typed out. "%d/1000" is the game's points
 * line; the level, most and cost numbers are the game's columns.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "ascendio.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/game.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_TITLE = 0xd,
	CAT_HELP = 0xe,
	T_ASCENSION = 201,
	H_POINTS = 1096,
	H_TYPES = 1100,
	H_SLOTS = 1106,
	H_CANCEL = 379,
	POINTS_MOST = 1000,
	LABEL = 160,
	NAME = 96,
	READ_EVERY = 6,
	K_CANCEL = 1000,
	K_MAIN = 1100, /* + row 1 to 7 */
	K_TYPE = 1200, /* + type */
	K_SLOT = 1300, /* + slot */
	K_STONE = 1400, /* + index in owned */
};

/* fe_main's rows: their pictures */
const char *const MAIN_ROWS[ASC_MAIN_ROWS] = {
	"Alter Ego Points", "Tank",   "Melee Fighter", "Ranged Fighter",
	"Offensive Caster", "Healer", "Support",
};

/* points */
const float PANEL_W = 440, PAD = 14, ROW_H = 44, KEY_H = 56, TEXT = 15,
	    SMALL = 12, ICON = 28, CHIP_H = 36, SLOT_H = 40;
const float PANEL_X = 64, PANEL_Y = 90, PANEL_MAX_H = 0.8f;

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
	char title[LABEL], cancel[LABEL], helps[ASC_MAIN_ROWS][LABEL],
		slot_help[ASC_TYPES][LABEL];
	struct asc_view v;
	char cats[ASC_CATS_MAX][NAME], entries[ASC_ENTRIES_MAX][NAME];
	char stones[ASC_OWNED][NAME];
	int wait, last_kind;
	int pick_slot = -1, pick_stone = -1; /* the slot, or celestite id */
	float pt = 1, scroll, scroll_max;
	Spot spots[ASC_OWNED + 64];
	int nspots;
	int held = -1, held_id = -1;
	float y0, scroll0;
	bool dragged;
	struct mod_rect hits[1];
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

const char *stone_name(int id)
{
	for (int i = 0; i < S.v.nowned; ++i)
		if (S.v.owned[i].id == id)
			return S.stones[i];
	return "";
}

void make_names(void)
{
	for (int i = 0; i < S.v.ncats; ++i)
		res_utf8(S.v.cat[i].name, (size_t)-1, S.cats[i],
			 sizeof(S.cats[i]), 0);
	for (int i = 0; i < S.v.nentries; ++i)
		res_utf8(S.v.entry[i].name, (size_t)-1, S.entries[i],
			 sizeof(S.entries[i]), 0);
	for (int i = 0; i < S.v.nowned; ++i)
		item_name(S.v.owned[i].item, S.stones[i], sizeof(S.stones[i]));
	if (S.v.kind != S.last_kind) {
		fprintf(stderr, "[ascend] window %d shown\n", S.v.kind);
		S.pick_slot = S.pick_stone = -1;
		S.scroll = 0;
	}
	S.last_kind = S.v.kind;
}

void frame(void)
{
	if (!S.labels) {
		S.labels = true;
		game_text(CAT_TITLE, T_ASCENSION, S.title, sizeof(S.title));
		game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
		game_text(CAT_HELP, H_POINTS, S.helps[0], sizeof(S.helps[0]));
		for (int t = 0; t < ASC_TYPES; ++t) {
			game_text(CAT_HELP, H_TYPES + t, S.helps[t + 1],
				  sizeof(S.helps[t + 1]));
			game_text(CAT_HELP, H_SLOTS + t, S.slot_help[t],
				  sizeof(S.slot_help[t]));
		}
	}
	if (--S.wait > 0)
		return;
	S.wait = READ_EVERY;
	asc_read(&S.v);
	make_names();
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
	 const char *help = NULL, bool lit = false, bool dim = false)
{
	ImU32 ink = dim ? MOD_TEXT_DIM : MOD_TEXT;

	dl->AddRectFilled(a, b, held_on(what) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, lit ? LIT : MOD_KEY_EDGE, 0, 0, P(lit ? 2 : 1));
	if (help && help[0]) {
		mod_text(dl, true, P(TEXT), ImVec2(a.x + P(8), a.y + P(6)),
			 b.x - a.x - P(16), ink, t);
		mod_text(dl, false, P(SMALL),
			 ImVec2(a.x + P(8), b.y - P(SMALL) - P(7)),
			 b.x - a.x - P(16), MOD_TEXT_DIM, help);
	} else {
		mod_text(dl, true, P(TEXT),
			 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
			 b.x - a.x - P(16), ink, t, true);
	}
	if (!dim)
		spot(what, a, b);
}

/* One list row: a name, and up to two numbers on the right. */
void row(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *name,
	 const char *n1, const char *n2, unsigned int icon, bool dim, bool lit)
{
	ImU32 ink = dim ? MOD_TEXT_DIM : lit ? LIT : MOD_TEXT;
	float x = a.x + P(8), cy = (a.y + b.y - P(TEXT)) / 2, right = b.x;

	if (held_on(what))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
	if (ImTextureID t = icon ? mod_item_icon(icon) : 0) {
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, a.y + (P(ROW_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    a.y + (P(ROW_H) + P(ICON)) / 2));
		x += P(ICON) + P(10);
	}
	if (n2) {
		mod_text(dl, true, P(TEXT), ImVec2(right - P(52), cy), P(46),
			 ink, n2);
		right -= P(56);
	}
	if (n1) {
		mod_text(dl, true, P(TEXT), ImVec2(right - P(64), cy), P(58),
			 ink, n1);
		right -= P(68);
	}
	mod_text(dl, lit, P(TEXT), ImVec2(x, cy), right - P(8) - x, ink, name);
	if (!dim)
		spot(what, a, b);
}

/* The rows between top and bottom, scrolled by drag. */
void rows(ImDrawList *dl, float x, float w, float top, float bottom, int n)
{
	char a[24], b[24];

	S.scroll_max = SDL_max(0.0f, (float)n * P(ROW_H) - (bottom - top));
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int i = 0; i < n; ++i) {
		ImVec2 p(x, top + (float)i * P(ROW_H) - S.scroll);
		ImVec2 q(x + w, p.y + P(ROW_H));

		if (q.y < top || p.y > bottom)
			continue;
		if (S.v.kind == ASC_CATS) {
			row(dl, i, p, q, S.cats[i], NULL, NULL, 0, false,
			    false);
		} else if (S.v.kind == ASC_ENTRIES) {
			const struct asc_entry *e = &S.v.entry[i];
			bool maxed = e->level >= e->most;

			snprintf(a, sizeof(a), "%d/%d", e->level, e->most);
			snprintf(b, sizeof(b), "%d", e->cost);
			row(dl, i, p, q, S.entries[i], a, maxed ? "" : b, 0,
			    e->dim, maxed);
		} else {
			const struct asc_stone *s = &S.v.owned[i];
			bool in = s->id == S.pick_stone;

			for (int k = 0; k < ASC_SLOTS; ++k)
				in = in || S.v.slot_id[k] == s->id;
			row(dl, K_STONE + i, p, q, S.stones[i], NULL, NULL,
			    s->item, s->dim, in);
		}
	}
	dl->PopClipRect();
}

/* The six types, then the ten slots, two across. Returns the height. */
float slots(ImDrawList *dl, float x, float y, float w)
{
	float cw = (w - 2 * P(4)) / 3, sw = (w - P(4)) / 2, top = y;
	char t[NAME + 16];

	for (int i = 0; i < ASC_TYPES; ++i) {
		ImVec2 a(x + (float)(i % 3) * (cw + P(4)),
			 y + (float)(i / 3) * (P(CHIP_H) + P(4)));

		key(dl, K_TYPE + i, a, ImVec2(a.x + cw, a.y + P(CHIP_H)),
		    MAIN_ROWS[i + 1], NULL, i == S.v.type);
	}
	y += 2 * (P(CHIP_H) + P(4)) + P(4);
	for (int s = 0; s < ASC_SLOTS; ++s) {
		ImVec2 a(x + (float)(s % 2) * (sw + P(4)),
			 y + (float)(s / 2) * (P(SLOT_H) + P(4)));
		const char *n = S.v.slot_id[s] ? stone_name(S.v.slot_id[s]) :
						 "-";

		snprintf(t, sizeof(t), "%d  %s", S.v.slot_level[s], n);
		key(dl, K_SLOT + s, a, ImVec2(a.x + sw, a.y + P(SLOT_H)),
		    S.v.slot_level[s] ? t : "-", NULL, s == S.pick_slot,
		    !S.v.slot_level[s] || !S.v.edit);
	}
	y += 5 * (P(SLOT_H) + P(4));
	return y - top;
}

float wrapped(ImDrawList *dl, ImVec2 at, float w, const char *t)
{
	ImFont *f = mod_font(0);

	dl->AddText(f, P(TEXT), at, MOD_TEXT, t, NULL, w);
	return f->CalcTextSizeA(P(TEXT), FLT_MAX, w, t).y;
}

void draw_panel(ImDrawList *dl, float w, float h)
{
	float pw = SDL_min(P(PANEL_W), w - 2 * P(PAD));
	float x = SDL_min(P(PANEL_X), w - pw - P(PAD)), y = P(PANEL_Y);
	float iw = pw - 2 * P(PAD), cy = y + P(PAD);
	float most = SDL_min(h * PANEL_MAX_H, h - y - P(PAD));
	float foot = P(ROW_H) + P(PAD), body = 0;
	int n = 0;
	char t[32];

	dl->ChannelsSplit(2);
	dl->ChannelsSetCurrent(1);
	mod_text(dl, true, P(TEXT), ImVec2(x + P(PAD), cy), iw, MOD_TEXT,
		 S.title);
	cy += P(TEXT) + P(10);
	switch (S.v.kind) {
	case ASC_MAIN:
		for (int r = 0; r < ASC_MAIN_ROWS; ++r) {
			key(dl, K_MAIN + r + 1, ImVec2(x + P(PAD), cy),
			    ImVec2(x + pw - P(PAD), cy + P(KEY_H)),
			    MAIN_ROWS[r], S.helps[r], false, S.v.main_dim[r]);
			cy += P(KEY_H) + P(4);
		}
		break;
	case ASC_CATS:
	case ASC_ENTRIES:
		snprintf(t, sizeof(t), "%d/%d", S.v.points, POINTS_MOST);
		mod_text(dl, true, P(TEXT), ImVec2(x + P(PAD), cy), iw,
			 S.v.points >= POINTS_MOST ? LIT : MOD_TEXT, t);
		cy += P(TEXT) + P(8);
		if (S.v.kind == ASC_CATS)
			cy += wrapped(dl, ImVec2(x + P(PAD), cy), iw,
				      S.helps[0]) +
			      P(8);
		n = S.v.kind == ASC_CATS ? S.v.ncats : S.v.nentries;
		break;
	case ASC_CELESTITE:
		cy += wrapped(dl, ImVec2(x + P(PAD), cy), iw,
			      S.slot_help[S.v.type]) +
		      P(8);
		cy += slots(dl, x + P(PAD), cy, iw);
		n = S.v.nowned;
		break;
	default:
		break;
	}
	if (n) {
		body = SDL_min((float)n * P(ROW_H),
			       SDL_max(P(ROW_H), most - (cy - y) - foot));
		rows(dl, x, pw, cy, cy + body, n);
		cy += body;
	}
	key(dl, K_CANCEL, ImVec2(x + P(PAD), cy + P(PAD) / 2),
	    ImVec2(x + pw - P(PAD), cy + foot - P(PAD) / 2), S.cancel);
	cy += foot;
	dl->ChannelsSetCurrent(0);
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + pw, cy), CARD);
	dl->AddRect(ImVec2(x, y), ImVec2(x + pw, cy), EDGE, 0, 0, P(1));
	dl->ChannelsMerge();
	S.hits[S.nhits++] = mod_rect{ x, y, pw, cy - y };
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();

	S.pt = mod_points(w);
	S.nspots = 0;
	S.nhits = 0;
	if (S.v.kind != ASC_NONE)
		draw_panel(dl, w, h);
	mods_set_hits(&MOD_ASCEND, S.nhits ? S.hits : NULL, S.nhits);
}

int spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i)
		if (x >= S.spots[i].a.x && x < S.spots[i].b.x &&
		    y >= S.spots[i].a.y && y < S.spots[i].b.y)
			return i;
	return -1;
}

void tap(int what)
{
	if (what == K_CANCEL) {
		/* a marked slot or celestite clears first, as the game's does */
		if (S.pick_slot >= 0 || S.pick_stone >= 0) {
			fprintf(stderr,
				"[ascend] cancel: slot %d, celestite %d "
				"unmarked\n",
				S.pick_slot, S.pick_stone);
			S.pick_slot = S.pick_stone = -1;
		} else {
			asc_back(S.v.kind);
		}
	} else if (what >= K_STONE) {
		const struct asc_stone *s = &S.v.owned[what - K_STONE];

		if (S.pick_slot >= 0) {
			asc_set(&S.v, S.pick_slot, s->id);
			S.pick_slot = -1;
		} else {
			S.pick_stone = s->id == S.pick_stone ? -1 : s->id;
			fprintf(stderr, "[ascend] celestite %d marked\n",
				S.pick_stone);
		}
	} else if (what >= K_SLOT) {
		int s = what - K_SLOT;

		if (S.pick_stone >= 0) {
			asc_set(&S.v, s, S.pick_stone);
			S.pick_stone = -1;
		} else if (s == S.pick_slot) {
			/* the marked slot again empties it */
			fprintf(stderr, "[ascend] slot %d tapped again\n", s);
			if (S.v.slot_id[s])
				asc_set(&S.v, s, 0);
			S.pick_slot = -1;
		} else {
			S.pick_slot = s;
			fprintf(stderr, "[ascend] slot %d marked\n", s);
		}
	} else if (what >= K_TYPE) {
		asc_type(what - K_TYPE);
		S.pick_slot = S.pick_stone = -1;
	} else if (what >= K_MAIN) {
		asc_main_pick(what - K_MAIN);
	} else if (S.v.kind == ASC_CATS && what < S.v.ncats) {
		asc_cat_pick(S.v.cat[what].id);
		S.scroll = 0;
	} else if (S.v.kind == ASC_ENTRIES && what < S.v.nentries) {
		asc_raise(&S.v, S.v.entry[what].id);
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

extern "C" const struct mod MOD_ASCEND = {
	"ascend",
	"Trust Ascension",
	"Big keys over Trust Ascension: alter ego points and celestite.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
