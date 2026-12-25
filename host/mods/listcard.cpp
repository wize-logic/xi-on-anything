/*
 * Lists: the game's lists with no menu of their own, and a key to cancel
 * the log out countdown. The lists and the countdown come from listio.c.
 *
 *  - A ranking an event shows sits in a panel on the right, big enough to
 *    read, and scrolls by drag. It takes no taps: the event closes it.
 *  - An NPC's "bank" list sits in the same panel with its items' icons.
 *    A tap picks through the list's own input; Cancel cancels it.
 *  - While a log out or shut down counts down, a key at the top asks the
 *    game's own question to cancel it, with the game's Yes and No. Yes
 *    runs the command again, as the Log Out row's yes does.
 *
 * The panel does not hold the mods' prompt: the event or the NPC behind
 * it still takes the game's keys.
 *
 * The game's text: ranking names, item names, "Cancel." (table 0xe, 379),
 * the countdown's questions (0xe, 0x49 and 0x278), "Yes" and "No" (9,
 * 108 and 109). The numbers are
 * the game's own fields with no label.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "listio.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/game.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_HELP = 0xe,
	CAT_LABEL = 9,
	L_YES = 108,
	L_NO = 109,
	H_CANCEL = 379,
	H_CANCEL_LOGOUT = 0x49,
	H_CANCEL_SHUTDOWN = 0x278,
	LABEL = 128,
	/* frames between reads of the game's lists */
	READ_EVERY = 6,
	K_CANCEL = 1000,
	K_COUNTDOWN,
	K_YES,
	K_NO,
};

/* points */
const float PANEL_W = 360, PAD = 14, ROW_H = 44, KEY_H = 48, TEXT = 15,
	    ICON = 32, TOP = 12;
/*
 * The panel sits on the left, clear of the game's status icons above it
 * and of the buff and recast lists on the right.
 */
const float PANEL_X = 64, PANEL_Y = 120, PANEL_MAX_H = 0.62f;

const ImU32 CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30);

struct Spot {
	int what;
	ImVec2 a, b;
};

struct St {
	bool labels;
	char cancel[LABEL], logout[LABEL], shutdown[LABEL], yes[LABEL],
		no[LABEL];
	bool asking; /* the countdown's question is up */
	struct list_view v;
	char names[LIST_ROWS][LIST_NAME * 2];
	int wait, last_kind, last_n;
	float pt = 1, scroll, scroll_max;
	Spot spots[LIST_ROWS + 4];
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
	fprintf(stderr, "[lists] text 0x%x/%d: %s\n", cat, id, out);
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

void make_names(void)
{
	bool fresh = S.v.kind != S.last_kind || S.v.n != S.last_n;

	for (int i = 0; i < S.v.n; ++i) {
		const struct list_row *r = &S.v.row[i];

		if (S.v.kind == LIST_BANK)
			item_name(r->id, S.names[i], sizeof(S.names[i]));
		else if (r->name[0])
			res_utf8(r->name, (size_t)-1, S.names[i],
				 sizeof(S.names[i]), 0);
		else
			S.names[i][0] = 0;
		if (fresh)
			fprintf(stderr, "[lists] row %d: %d %s %d\n", i,
				r->rank, S.names[i], r->score);
	}
	if (fresh && S.v.kind != S.last_kind)
		fprintf(stderr, "[lists] list %d shown\n", S.v.kind);
	S.last_kind = S.v.kind;
	S.last_n = S.v.n;
}

void frame(void)
{
	if (!S.labels) {
		S.labels = true;
		game_text(CAT_HELP, H_CANCEL, S.cancel, sizeof(S.cancel));
		game_text(CAT_HELP, H_CANCEL_LOGOUT, S.logout,
			  sizeof(S.logout));
		game_text(CAT_HELP, H_CANCEL_SHUTDOWN, S.shutdown,
			  sizeof(S.shutdown));
		game_text(CAT_LABEL, L_YES, S.yes, sizeof(S.yes));
		game_text(CAT_LABEL, L_NO, S.no, sizeof(S.no));
	}
	if (--S.wait > 0)
		return;
	S.wait = READ_EVERY;
	list_read(&S.v);
	if (!S.v.countdown)
		S.asking = false;
	if (!S.v.kind)
		S.scroll = 0;
	make_names();
}

void spot(int what, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ what, a, b };
}

void key(ImDrawList *dl, int what, ImVec2 a, ImVec2 b, const char *t)
{
	bool down = S.held >= 0 && S.spots[S.held].what == what;

	dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(TEXT),
		 ImVec2(a.x + P(8), a.y + (b.y - a.y - P(TEXT)) / 2),
		 b.x - a.x - P(16), MOD_TEXT, t, true);
	spot(what, a, b);
}

void draw_row(ImDrawList *dl, int i, ImVec2 a, ImVec2 b)
{
	const struct list_row *r = &S.v.row[i];
	ImU32 ink = r->dim ? MOD_TEXT_DIM : MOD_TEXT;
	float x = a.x + P(8), cy = (a.y + b.y - P(TEXT)) / 2;
	bool down = S.held >= 0 && S.spots[S.held].what == i;
	char n[24];

	if (down)
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	dl->AddLine(ImVec2(a.x, b.y), b, LINE, P(1));
	if (S.v.kind == LIST_RANKING) {
		snprintf(n, sizeof(n), "%d", r->rank);
		mod_text(dl, true, P(TEXT), ImVec2(x, cy), P(36), ink, n);
		x += P(44);
		snprintf(n, sizeof(n), "%d", r->score);
		mod_text(dl, false, P(TEXT), ImVec2(b.x - P(98), cy), P(90),
			 ink, n);
		mod_text(dl, false, P(TEXT), ImVec2(x, cy), b.x - P(106) - x,
			 ink, S.names[i]);
		return;
	}
	if (ImTextureID t = mod_item_icon(r->id)) {
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, a.y + (P(ROW_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    a.y + (P(ROW_H) + P(ICON)) / 2),
			     ImVec2(0, 0), ImVec2(1, 1),
			     r->dim ? IM_COL32(255, 255, 255, 110) :
				      IM_COL32(255, 255, 255, 255));
		x += P(ICON) + P(10);
	}
	mod_text(dl, false, P(TEXT), ImVec2(x, cy), b.x - P(8) - x, ink,
		 S.names[i]);
	if (!r->dim)
		spot(i, a, b);
}

void draw_panel(ImDrawList *dl, float w, float h)
{
	float pw = SDL_min(P(PANEL_W), w - 2 * P(PAD));
	float x = SDL_min(P(PANEL_X), w - pw - P(PAD)), y = P(PANEL_Y);
	float foot = S.v.kind == LIST_BANK ? P(KEY_H) + P(PAD) : 0;
	float body = SDL_min((float)S.v.n * P(ROW_H),
			     SDL_min(h * PANEL_MAX_H, h - y - P(PAD)) - foot);
	float top;

	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + pw, y + body + foot), CARD);
	dl->AddRect(ImVec2(x, y), ImVec2(x + pw, y + body + foot), EDGE, 0, 0,
		    P(1));
	S.scroll_max = SDL_max(0.0f, (float)S.v.n * P(ROW_H) - body);
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
	dl->PushClipRect(ImVec2(x, y), ImVec2(x + pw, y + body), true);
	for (int i = 0; i < S.v.n; ++i) {
		top = y + (float)i * P(ROW_H) - S.scroll;
		if (top + P(ROW_H) < y || top > y + body)
			continue;
		draw_row(dl, i, ImVec2(x, top), ImVec2(x + pw, top + P(ROW_H)));
	}
	dl->PopClipRect();
	if (foot > 0)
		key(dl, K_CANCEL, ImVec2(x + P(PAD), y + body + P(PAD) / 2),
		    ImVec2(x + pw - P(PAD), y + body + foot - P(PAD) / 2),
		    S.cancel);
	S.hits[S.nhits++] = mod_rect{ x, y, pw, body + foot };
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();

	S.pt = mod_points(w);
	S.nspots = 0;
	S.nhits = 0;
	if (S.v.countdown) {
		const char *t = S.v.countdown == COUNTDOWN_SHUTDOWN ?
					S.shutdown :
					S.logout;
		float kw = SDL_min(P(420), w - 2 * P(PAD));
		ImVec2 a((w - kw) / 2, P(TOP));

		float kh = P(KEY_H), half = (kw - P(PAD)) / 2;

		if (!S.asking) {
			key(dl, K_COUNTDOWN, a, ImVec2(a.x + kw, a.y + kh), t);
			S.hits[S.nhits++] = mod_rect{ a.x, a.y, kw, kh };
		} else {
			/* the question over its Yes and No */
			dl->AddRectFilled(
				a, ImVec2(a.x + kw, a.y + 2 * kh + P(PAD)),
				CARD);
			mod_text(dl, true, P(TEXT),
				 ImVec2(a.x + P(8), a.y + (kh - P(TEXT)) / 2),
				 kw - P(16), MOD_TEXT, t, true);
			key(dl, K_YES, ImVec2(a.x, a.y + kh + P(PAD)),
			    ImVec2(a.x + half, a.y + 2 * kh + P(PAD)), S.yes);
			key(dl, K_NO,
			    ImVec2(a.x + kw - half, a.y + kh + P(PAD)),
			    ImVec2(a.x + kw, a.y + 2 * kh + P(PAD)), S.no);
			S.hits[S.nhits++] =
				mod_rect{ a.x, a.y, kw, 2 * kh + P(PAD) };
		}
	}
	if (S.v.kind && S.v.n)
		draw_panel(dl, w, h);
	mods_set_hits(&MOD_LISTS, S.nhits ? S.hits : NULL, S.nhits);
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
	if (what == K_COUNTDOWN && list_countdown_asks()) {
		S.asking = true;
		fprintf(stderr, "[lists] countdown: asks\n");
	} else if (what == K_COUNTDOWN) {
		list_countdown_cancel();
	} else if (what == K_YES || what == K_NO) {
		S.asking = false;
		fprintf(stderr, "[lists] countdown: %s\n",
			what == K_YES ? "yes" : "no");
		if (what == K_YES)
			list_countdown_cancel();
	} else if (what == K_CANCEL) {
		list_cancel();
	} else if (S.v.kind == LIST_BANK && what >= 0 && what < S.v.n) {
		list_pick(S.v.row[what].index);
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

extern "C" const struct mod MOD_LISTS = {
	"lists",
	"Lists",
	"Big rows over an event's ranking and an NPC's storage list, and a "
	"key to cancel logging out.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
