/*
 * Races: the chocobo race panels an event opens, big enough to read,
 * with a key that closes them. The panels come from chocoio.c.
 *
 *  - The toteboard shows the game's lines: the race's name and number,
 *    the time left to bet or that betting is closed, and when the odds
 *    next change. Under them sit the 28 odds in a grid, one column per
 *    first chocobo, in the game's colours.
 *  - The race card lists the eight chocobos' names.
 *
 * The panel does not hold the mods' prompt: the event behind it still
 * takes the game's keys.
 *
 * The game's text: table 0xa 0x64, 0x65 and 0x66, table 0xb 0xba and
 * 0xbb, "Back" (table 9, 199), and the names. The chocobo numbers over
 * the grid's columns and rows and in front of the names are ours.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "chocoio.h"
#include "imgui.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/res.h"

namespace
{

enum {
	CAT_LABEL = 9,
	CAT_FORMAT = 0xa,
	CAT_TEXT = 0xb,
	L_BACK = 199,
	F_UPDATE = 0x64,
	F_BETTING = 0x65,
	F_TITLE = 0x66,
	T_ENDING = 0xba,
	T_CLOSED = 0xbb,
	LABEL = 160,
	READ_EVERY = 6,
	FPS = 60,
	/* fewer frames to bet than this: the game's "ending" line */
	ENDING = 60,
	COLS = CHOCO_RUNNERS - 1,
};

/* points */
const float PANEL_W = 470, PAD = 14, LINE_H = 30, CELL_H = 30, HEAD_W = 34,
	    KEY_H = 48, TEXT = 15, TOP = 12, NAME_H = 40;

const ImU32 CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70),
	    LINE = IM_COL32(255, 255, 255, 30);

/* The game's odds colours (0x1033c424), at full brightness. */
const ImU32 GRADE[4] = {
	IM_COL32(160, 255, 160, 255),
	IM_COL32(255, 255, 255, 255),
	IM_COL32(255, 255, 128, 255),
	IM_COL32(255, 128, 64, 255),
};

struct St {
	bool labels;
	char back[LABEL], update[LABEL], betting[LABEL], title[LABEL],
		ending[LABEL], closed[LABEL];
	struct choco_view v;
	char race[CHOCO_NAME * 2], runner[CHOCO_RUNNERS][CHOCO_NAME * 2];
	char line_title[LABEL * 2], line_bet[LABEL * 2], line_update[LABEL * 2];
	int wait, last_kind, last_number;
	char last_race[CHOCO_NAME];
	float pt = 1;
	ImVec2 key_a, key_b;
	bool key_up, held;
	int held_id = -1;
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
	fprintf(stderr, "[races] text 0x%x/%d: %s\n", cat, id, out);
}

/*
 * The game's format with each %s or %d filled in turn from args. Done by
 * hand so game text is never a printf format.
 */
void fill(const char *fmt, const char *const *args, int nargs, char *out,
	  size_t n)
{
	size_t k = 0;
	int a = 0;

	for (const char *p = fmt; *p && k + 1 < n; ++p) {
		if (p[0] == '%' && (p[1] == 's' || p[1] == 'd') && a < nargs) {
			for (const char *s = args[a++]; *s && k + 1 < n; ++s)
				out[k++] = *s;
			++p;
			continue;
		}
		out[k++] = *p;
	}
	out[k] = 0;
}

/* The game's clock (0x101caa80): "%d:%02d", or "%d:%02d:%02d" from an hour. */
void game_clock(int frames, char *out, size_t n)
{
	int s = SDL_max(frames, 0) / FPS;

	if (s >= 3600)
		snprintf(out, n, "%d:%02d:%02d", s / 3600, s % 3600 / 60,
			 s % 60);
	else
		snprintf(out, n, "%d:%02d", s / 60, s % 60);
}

void make_lines(void)
{
	const struct choco_view *v = &S.v;
	char num[16], t[16];
	const char *args[2];
	bool fresh;

	if (v->kind == CHOCO_CARD) {
		fresh = S.last_kind != v->kind;
		for (int i = 0; i < CHOCO_RUNNERS; ++i) {
			res_utf8(v->runner[i], (size_t)-1, S.runner[i],
				 sizeof(S.runner[i]), 0);
			if (fresh)
				fprintf(stderr, "[races] runner %d: %s\n",
					i + 1, S.runner[i]);
		}
		S.last_kind = v->kind;
		return;
	}
	res_utf8(v->race, (size_t)-1, S.race, sizeof(S.race), 0);
	snprintf(num, sizeof(num), "%d", v->number);
	args[0] = S.race;
	args[1] = num;
	fill(S.title, args, 2, S.line_title, sizeof(S.line_title));
	if (v->bet_frames <= 0) {
		snprintf(S.line_bet, sizeof(S.line_bet), "%s", S.closed);
	} else if (v->bet_frames < ENDING) {
		snprintf(S.line_bet, sizeof(S.line_bet), "%s", S.ending);
	} else {
		game_clock(v->bet_frames, t, sizeof(t));
		args[0] = t;
		fill(S.betting, args, 1, S.line_bet, sizeof(S.line_bet));
	}
	game_clock(v->update_frames, t, sizeof(t));
	args[0] = t;
	fill(S.update, args, 1, S.line_update, sizeof(S.line_update));
	fresh = S.last_kind != v->kind || S.last_number != v->number ||
		strcmp(S.last_race, v->race) != 0;
	if (fresh) {
		fprintf(stderr, "[races] board: %s\n", S.line_title);
		for (int i = 0; i < CHOCO_PAIRS; ++i)
			fprintf(stderr, "[races] odds %d: %d (%d)\n", i,
				v->odds[i], v->grade[i]);
	}
	S.last_kind = v->kind;
	S.last_number = v->number;
	snprintf(S.last_race, sizeof(S.last_race), "%s", v->race);
}

void frame(void)
{
	if (!S.labels) {
		S.labels = true;
		game_text(CAT_LABEL, L_BACK, S.back, sizeof(S.back));
		game_text(CAT_FORMAT, F_UPDATE, S.update, sizeof(S.update));
		game_text(CAT_FORMAT, F_BETTING, S.betting, sizeof(S.betting));
		game_text(CAT_FORMAT, F_TITLE, S.title, sizeof(S.title));
		game_text(CAT_TEXT, T_ENDING, S.ending, sizeof(S.ending));
		game_text(CAT_TEXT, T_CLOSED, S.closed, sizeof(S.closed));
	}
	if (--S.wait > 0)
		return;
	S.wait = READ_EVERY;
	choco_read(&S.v);
	if (!S.v.kind) {
		S.last_kind = CHOCO_NONE;
		return;
	}
	make_lines();
}

/* Pair (a, b), from 0, a < b: its place in the game's odds. */
int pair(int a, int b)
{
	return a * COLS - a * (a - 1) / 2 + (b - a - 1);
}

void draw_line(ImDrawList *dl, float x, float &y, float w, ImU32 ink,
	       const char *t)
{
	mod_text(dl, false, P(TEXT), ImVec2(x, y + (P(LINE_H) - P(TEXT)) / 2),
		 w, ink, t);
	y += P(LINE_H);
}

float draw_board(ImDrawList *dl, float x, float y, float pw)
{
	float in = x + P(PAD), iw = pw - 2 * P(PAD);
	float cw = (iw - P(HEAD_W)) / COLS;
	char n[16];

	draw_line(dl, in, y, iw, MOD_TEXT, S.line_title);
	draw_line(dl, in, y, iw, MOD_TEXT, S.line_bet);
	for (int a = 0; a < COLS; ++a) {
		snprintf(n, sizeof(n), "%d", a + 1);
		mod_text(dl, true, P(TEXT),
			 ImVec2(in + P(HEAD_W) + (float)a * cw,
				y + (P(CELL_H) - P(TEXT)) / 2),
			 cw, MOD_TEXT_DIM, n, true);
	}
	y += P(CELL_H);
	for (int b = 1; b < CHOCO_RUNNERS; ++b) {
		float cy = y + (P(CELL_H) - P(TEXT)) / 2;

		dl->AddLine(ImVec2(in, y), ImVec2(in + iw, y), LINE, P(1));
		snprintf(n, sizeof(n), "%d", b + 1);
		mod_text(dl, true, P(TEXT), ImVec2(in, cy), P(HEAD_W),
			 MOD_TEXT_DIM, n, true);
		for (int a = 0; a < b; ++a) {
			int i = pair(a, b);

			snprintf(n, sizeof(n), "%d", S.v.odds[i]);
			mod_text(dl, false, P(TEXT),
				 ImVec2(in + P(HEAD_W) + (float)a * cw, cy), cw,
				 GRADE[S.v.grade[i] & 3], n, true);
		}
		y += P(CELL_H);
	}
	if (S.v.bet_frames > 0)
		draw_line(dl, in, y, iw, MOD_TEXT_DIM, S.line_update);
	return y;
}

float draw_card(ImDrawList *dl, float x, float y, float pw)
{
	float in = x + P(PAD), iw = pw - 2 * P(PAD);
	char n[8];

	for (int i = 0; i < CHOCO_RUNNERS; ++i) {
		float cy = y + (P(NAME_H) - P(TEXT)) / 2;

		if (i)
			dl->AddLine(ImVec2(in, y), ImVec2(in + iw, y), LINE,
				    P(1));
		snprintf(n, sizeof(n), "%d", i + 1);
		mod_text(dl, true, P(TEXT), ImVec2(in, cy), P(HEAD_W),
			 MOD_TEXT_DIM, n);
		mod_text(dl, false, P(TEXT), ImVec2(in + P(HEAD_W), cy),
			 iw - P(HEAD_W), MOD_TEXT, S.runner[i]);
		y += P(NAME_H);
	}
	return y;
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	float pw, x, y, y0, end;
	bool down = S.held;

	S.pt = mod_points(w);
	S.nhits = 0;
	S.key_up = false;
	if (S.v.kind) {
		pw = SDL_min(P(PANEL_W), w - 2 * P(PAD));
		x = w - pw - P(PAD);
		y0 = y = P(TOP);
		/* the frame goes under the rows, sized once they are laid out */
		dl->ChannelsSplit(2);
		dl->ChannelsSetCurrent(1);
		y += P(PAD) / 2;
		y = S.v.kind == CHOCO_BOARD ? draw_board(dl, x, y, pw) :
					      draw_card(dl, x, y, pw);
		S.key_a = ImVec2(x + P(PAD), y + P(PAD) / 2);
		S.key_b = ImVec2(x + pw - P(PAD), S.key_a.y + P(KEY_H));
		dl->AddRectFilled(S.key_a, S.key_b,
				  down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
		dl->AddRect(S.key_a, S.key_b, MOD_KEY_EDGE, 0, 0, P(1));
		mod_text(dl, true, P(TEXT),
			 ImVec2(S.key_a.x,
				S.key_a.y + (P(KEY_H) - P(TEXT)) / 2),
			 S.key_b.x - S.key_a.x, MOD_TEXT, S.back, true);
		S.key_up = true;
		end = SDL_min(S.key_b.y + P(PAD) / 2, h);
		dl->ChannelsSetCurrent(0);
		dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + pw, end), CARD);
		dl->AddRect(ImVec2(x, y0), ImVec2(x + pw, end), EDGE, 0, 0,
			    P(1));
		dl->ChannelsMerge();
		S.hits[S.nhits++] = mod_rect{ x, y0, pw, end - y0 };
	}
	mods_set_hits(&MOD_RACES, S.nhits ? S.hits : NULL, S.nhits);
}

bool on_key(float x, float y)
{
	return S.key_up && x >= S.key_a.x && x < S.key_b.x && y >= S.key_a.y &&
	       y < S.key_b.y;
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		S.held = on_key(x, y);
		S.held_id = id;
		return;
	}
	if (id != S.held_id || phase == MOD_MOVE)
		return;
	if (phase == MOD_UP && S.held && on_key(x, y)) {
		choco_close();
		S.wait = 0;
	}
	S.held = false;
	S.held_id = -1;
}

void on(int up)
{
	(void)up;
	S.held = false;
	S.held_id = -1;
}

} // namespace

extern "C" const struct mod MOD_RACES = {
	"races",
	"Races",
	"Big panels over a chocobo race's toteboard and race card, with a "
	"key to close them.",
	0,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
