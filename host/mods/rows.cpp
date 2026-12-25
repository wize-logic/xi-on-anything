/*
 * Menus: big rows over the game's small row menus, from any screen. The
 * rows and the windows come from rowsio.c, and a tap picks through the
 * window's own input.
 *
 * The treasure pool lists the items with your lot and the highest one; a
 * row asks Lot or Pass. While the game's pass-all window is up, a key
 * passes on every item at once; the game draws its label as a picture, so
 * the key shows its help line (table 0xe, 922). The mount list, the event
 * item picker and an event's options are rows, the options under the
 * event's question. The Mog House door's rows and its areas sit under its
 * title, and its style list is rows too. The Friend List's online status,
 * the equipment's storage picker and Level Sync's party list are rows
 * under their titles; Level Sync then asks on the game's yes or no. A
 * trade to an NPC that asks how many gets - and +.
 *
 * The card holds the mods' prompt (mods_modal) while it is up. Escape,
 * read from the keyboard ring, goes back one step as the game's cancel
 * key does.
 *
 * The game's text: item names, mount names and help lines, the item
 * picker's names, an event's question and options, the door's title, rows
 * and area names, the other windows' titles and rows, the job
 * abbreviations under Level Sync's names, "%d :" before the highest lot's
 * holder, the mount list's empty line (table 9, 0x4f) and "Cancel." (table
 * 0xe, 379). The mount list and the item picker show no title of their
 * own, so the card shows none. "Lot" and "Pass" are pictures in the game's
 * window, so their words are written out here; "OK", "-" and "+" are ours.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "mods.h"
#include "rowsio.h"
#include "ui.hpp"
#include "../svc/game.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_LABELS = 9,
	CAT_HELP = 0xe,
	L_NO_MOUNTS = 0x4f,
	H_CANCEL = 379,
	H_PASS_ALL = 922, /* lnowin's help: its row's label is a picture */
	LABEL = 128,
	/* frames between reads of the game's rows */
	READ_EVERY = 6,
};

const char *const LOT = "Lot", *const PASS = "Pass", *const OK = "OK";

/* Tap targets: rows are their index, keys below. */
enum { K_CANCEL = 1000, K_LOT, K_PASS, K_LESS, K_MORE, K_OK, K_PASS_ALL };

/* points */
const float CARD_W = 440, PAD = 16, ROW_H = 52, KEY_H = 52, GAP = 10, TEXT = 16,
	    SMALL = 12, ICON = 32;

const ImU32 SHADE = IM_COL32(0, 0, 0, 90), CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30);

struct Spot {
	int what;
	ImVec2 a, b;
};

struct St {
	bool labels;
	char no_mounts[LABEL], cancel[LABEL], pass_all[LABEL * 2];
	struct rows r;
	char names[ROWS_MAX][ROWS_TEXT * 2], helps[ROWS_MAX][ROWS_TEXT * 2];
	char prompt[ROWS_PROMPT * 2];
	unsigned int names_of;
	int names_n, names_sub, wait, n;
	bool modal;
	float pt = 1, scroll, scroll_max;
	Spot spots[ROWS_MAX + 8];
	int nspots;
	int held = -1, held_id = -1;
	float y0, scroll0;
	bool dragged;
} S;

float P(float points)
{
	return points * S.pt;
}

void utf8(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		utf8(raw, out, n);
	fprintf(stderr, "[rows] text 0x%x/%d: %s\n", cat, id, out);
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

void read_labels(void)
{
	if (S.labels)
		return;
	S.labels = true;
	game_text(CAT_LABELS, L_NO_MOUNTS, S.no_mounts, sizeof(S.no_mounts));
	game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
	game_text(CAT_HELP, H_PASS_ALL, S.pass_all, sizeof(S.pass_all));
}

/* The rows' words, made again when the rows change. */
void make_names(void)
{
	/* the item picker's kinds and items are one menu, two steps */
	bool fresh = S.names_of != S.r.menu || S.names_n != S.r.n ||
		     S.names_sub != S.r.sub;

	for (int i = 0; i < S.r.n; ++i) {
		const struct rows_row *w = &S.r.row[i];
		char *t = S.names[i];

		if (S.r.kind == ROWS_LOOT) {
			item_name(w->id, t, sizeof(S.names[i]));
			S.helps[i][0] = 0;
			if (w->best && w->who[0]) {
				char who[64];

				utf8(w->who, who, sizeof(who));
				/* the game's own "%d :" before the name */
				snprintf(S.helps[i], sizeof(S.helps[i]),
					 "%d : %s", w->best, who);
			}
			continue;
		}
		if (!fresh)
			continue;
		utf8(w->text, t, sizeof(S.names[i]));
		utf8(w->help, S.helps[i], sizeof(S.helps[i]));
		fprintf(stderr, "[rows] row %d: %s\n", i, t);
	}
	if (fresh) {
		utf8(S.r.prompt, S.prompt, sizeof(S.prompt));
		if (S.prompt[0])
			fprintf(stderr, "[rows] prompt: %s\n", S.prompt);
	}
	S.names_of = S.r.menu;
	S.names_n = S.r.n;
	S.names_sub = S.r.sub;
}

void frame(void)
{
	bool modal;
	unsigned int was = S.r.menu;
	int kind = S.r.kind;

	read_labels();
	if (--S.wait <= 0 || !S.r.kind) {
		S.wait = READ_EVERY;
		rows_read(&S.r);
		if (S.r.kind && (S.r.menu != was || !kind)) {
			/* Escape presses from before the menu do not count */
			rows_escape_key();
			S.scroll = 0;
			S.n = S.r.count > 0 ? S.r.count : 1;
			fprintf(stderr, "[rows] menu %d shown\n", S.r.kind);
		}
		make_names();
	}
	if (rows_escape_key() && S.r.kind) {
		fprintf(stderr, "[rows] Escape (menu %d)\n", S.r.kind);
		rows_back(&S.r);
		S.wait = 0;
	}
	modal = S.r.kind != ROWS_NONE;
	if (modal != S.modal) {
		S.modal = modal;
		mods_modal(&MOD_ROWS, modal);
		S.held = -1;
	}
}

void on(int up)
{
	if (!up && S.modal) {
		S.modal = false;
		mods_modal(&MOD_ROWS, 0);
	}
}

void spot(int what, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ what, a, b };
}

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t, bool lit,
	 bool off)
{
	bool down = S.held >= 0 && S.spots[S.held].what == what;

	dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, lit ? MOD_KEY_LIT : MOD_KEY_EDGE, 0, 0,
		    P(lit ? 2 : 1));
	mod_text(dl, true, P(TEXT),
		 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), off ? MOD_TEXT_DIM : MOD_TEXT, t, true);
	if (!off)
		spot(what, a, b);
}

void draw_row(ImDrawList *dl, int i, ImVec2 a, ImVec2 b)
{
	const struct rows_row *w = &S.r.row[i];
	ImU32 ink = w->dim ? MOD_TEXT_DIM : MOD_TEXT;
	float x = a.x + P(10), right = b.x - P(10);
	bool down = S.held >= 0 && S.spots[S.held].what == i;
	char tag[24] = "";

	if (down)
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	else if (S.r.kind != ROWS_LOOT && i == S.r.cursor)
		dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
	if (S.r.kind == ROWS_LOOT) {
		ImTextureID t = mod_item_icon(w->id);

		if (t)
			dl->AddImage(ImTextureRef(t),
				     ImVec2(x, a.y + (P(ROW_H) - P(ICON)) / 2),
				     ImVec2(x + P(ICON),
					    a.y + (P(ROW_H) + P(ICON)) / 2));
		x += P(ICON) + P(10);
		if (w->lot > 0)
			snprintf(tag, sizeof(tag), "%d", w->lot);
		if (w->count > 1) {
			char n[12];

			snprintf(n, sizeof(n), "%d", w->count);
			mod_text(dl, false, P(SMALL),
				 ImVec2(x - P(18), b.y - P(SMALL) - P(6)),
				 P(18), ink, n);
		}
	}
	if (tag[0]) {
		float tw =
			mod_font(1)->CalcTextSizeA(P(TEXT), FLT_MAX, 0, tag).x;

		dl->AddText(mod_font(1), P(TEXT),
			    ImVec2(right - tw, a.y + (P(ROW_H) - P(TEXT)) / 2),
			    MOD_TEXT, tag);
		right -= tw + P(10);
	}
	if (S.helps[i][0]) {
		mod_text(dl, true, P(TEXT), ImVec2(x, a.y + P(7)), right - x,
			 ink, S.names[i]);
		mod_text(dl, false, P(SMALL), ImVec2(x, b.y - P(SMALL) - P(7)),
			 right - x, MOD_TEXT_DIM, S.helps[i]);
	} else {
		mod_text(dl, true, P(TEXT),
			 ImVec2(x, a.y + (P(ROW_H) - P(TEXT)) / 2), right - x,
			 ink, S.names[i]);
	}
	if (!w->dim)
		spot(i, a, b);
}

/* The rows between top and bottom, scrolled by drag. Returns the end. */
void draw_rows(ImDrawList *dl, float x, float top, float w, float bottom)
{
	float full = (float)S.r.n * P(ROW_H);

	S.scroll_max = SDL_max(0.0f, full - (bottom - top));
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
	dl->PushClipRect(ImVec2(x, top), ImVec2(x + w, bottom), true);
	for (int i = 0; i < S.r.n; ++i) {
		ImVec2 a(x, top + (float)i * P(ROW_H) - S.scroll);
		ImVec2 b(x + w, a.y + P(ROW_H));

		if (b.y <= top || a.y >= bottom)
			continue;
		draw_row(dl, i, a, b);
	}
	dl->PopClipRect();
}

/* A key whose label is the game's help line, wrapped. */
void draw_pass_all(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	bool down = S.held >= 0 && S.spots[S.held].what == K_PASS_ALL;

	dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddText(mod_font(0), P(SMALL + 2), ImVec2(a.x + P(10), a.y + P(10)),
		    MOD_TEXT, S.pass_all, NULL, b.x - a.x - 2 * P(10));
	spot(K_PASS_ALL, a, b);
}

void draw_count(ImDrawList *dl, float x, float y, float w)
{
	float k = P(KEY_H);
	char t[24];

	snprintf(t, sizeof(t), "%d / %d", S.n, S.r.most);
	key(dl, K_LESS, ImVec2(x, y), ImVec2(x + k, y + k), "-", false,
	    S.n <= 1);
	mod_text(dl, true, P(TEXT + 2), ImVec2(x + k, y + (k - P(TEXT)) / 2),
		 w - 2 * k, MOD_TEXT, t, true);
	key(dl, K_MORE, ImVec2(x + w - k, y), ImVec2(x + w, y + k), "+", false,
	    S.n >= S.r.most);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const char *title = "";
	struct mod_rect hit;
	float cw, tw, x, y, top, body, rows_h, ch, ph = 0, pa = 0;
	bool choosing = S.r.kind == ROWS_LOOT && S.r.choose >= 0 &&
			S.r.choose < S.r.n;

	S.pt = mod_points(w);
	S.nspots = 0;
	if (!S.r.kind) {
		mods_set_hits(&MOD_ROWS, NULL, 0);
		return;
	}
	if (S.r.kind == ROWS_MOUNT && !S.r.n)
		title = S.no_mounts;
	cw = SDL_min(P(CARD_W), w - 2 * P(PAD));
	tw = cw - 2 * P(PAD);
	x = (w - cw) / 2;
	if (S.r.kind == ROWS_COUNT || choosing)
		body = P(KEY_H) + P(GAP);
	else
		body = SDL_min((float)S.r.n * P(ROW_H), h * 0.6f);
	rows_h = body;
	if (S.r.kind != ROWS_LOOT && S.prompt[0])
		ph = mod_font(0)
			     ->CalcTextSizeA(P(TEXT), FLT_MAX, tw, S.prompt)
			     .y +
		     P(GAP);
	if (S.r.kind == ROWS_LOOT && !choosing && S.pass_all[0] &&
	    rows_pass_all_ready())
		pa = mod_font(0)
			     ->CalcTextSizeA(P(SMALL + 2), FLT_MAX,
					     tw - 2 * P(10), S.pass_all)
			     .y +
		     2 * P(10) + P(GAP);
	ch = 2 * P(PAD) + ph + (title[0] ? P(SMALL) + P(10) : 0) +
	     (choosing ? P(TEXT) + P(GAP) : 0) + body + pa + P(KEY_H);
	top = (h - ch) / 2;
	y = top;
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SHADE);
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + ch), CARD);
	dl->AddRect(ImVec2(x, y), ImVec2(x + cw, y + ch), EDGE, 0, 0, P(1));
	y += P(PAD);
	if (title[0]) {
		dl->AddText(mod_font(1), P(SMALL), ImVec2(x + P(PAD), y),
			    MOD_TEXT_DIM, title, NULL, tw);
		y += P(SMALL) + P(10);
	}
	x += P(PAD);
	if (ph > 0) {
		dl->AddText(mod_font(0), P(TEXT), ImVec2(x, y), MOD_TEXT,
			    S.prompt, NULL, tw);
		y += ph;
	}
	if (S.r.kind == ROWS_COUNT) {
		draw_count(dl, x, y, tw);
		y += body;
		key(dl, K_CANCEL, ImVec2(x, y),
		    ImVec2(x + (tw - P(GAP)) / 2, y + P(KEY_H)), S.cancel,
		    false, false);
		key(dl, K_OK, ImVec2(x + (tw + P(GAP)) / 2, y),
		    ImVec2(x + tw, y + P(KEY_H)), OK, true, false);
	} else if (choosing) {
		mod_text(dl, true, P(TEXT), ImVec2(x, y), tw, MOD_TEXT,
			 S.names[S.r.choose]);
		y += P(TEXT) + P(GAP);
		key(dl, K_LOT, ImVec2(x, y),
		    ImVec2(x + (tw - P(GAP)) / 2, y + P(KEY_H)), LOT, true,
		    false);
		key(dl, K_PASS, ImVec2(x + (tw + P(GAP)) / 2, y),
		    ImVec2(x + tw, y + P(KEY_H)), PASS, false, false);
		y += body;
		key(dl, K_CANCEL, ImVec2(x, y), ImVec2(x + tw, y + P(KEY_H)),
		    S.cancel, false, false);
	} else {
		draw_rows(dl, x, y, tw, y + rows_h);
		y += rows_h;
		if (pa > 0) {
			draw_pass_all(dl, ImVec2(x, y + P(GAP) / 2),
				      ImVec2(x + tw, y + pa - P(GAP) / 2));
			y += pa;
		}
		/* some events take no cancel: the game refuses it */
		key(dl, K_CANCEL, ImVec2(x, y + P(GAP) / 2),
		    ImVec2(x + tw, y + P(KEY_H)), S.cancel, false,
		    S.r.no_cancel != 0);
	}
	hit = mod_rect{ (w - cw) / 2, top, cw, ch };
	mods_set_hits(&MOD_ROWS, &hit, 1);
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
	switch (what) {
	case K_CANCEL:
		rows_back(&S.r);
		break;
	case K_LOT:
	case K_PASS:
		rows_lot(what == K_LOT);
		break;
	case K_LESS:
		if (S.n > 1)
			--S.n;
		return;
	case K_MORE:
		if (S.n < S.r.most)
			++S.n;
		return;
	case K_OK:
		rows_count(S.n);
		break;
	case K_PASS_ALL:
		rows_pass_all();
		break;
	default:
		if (S.r.kind != ROWS_COUNT)
			rows_pick(&S.r, what);
		break;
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

} // namespace

extern "C" const struct mod MOD_ROWS = {
	"rows",
	"Menus",
	"Big rows over NPC choices, the treasure pool, the mount list and "
	"other small menus.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
