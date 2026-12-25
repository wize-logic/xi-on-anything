/*
 * Prompts: big keys over the game's yes/no windows, its one-key notice and
 * the K.O. window, from any screen. The question and the window come from
 * yesnoio.c, and a key answers through the window's own input.
 *
 * A yes/no or notice holds the mods' prompt (mods_modal) while it is up:
 * it draws over the sheet and takes every tap, and Escape cancels the
 * game's window. The K.O. window stays up
 * for minutes, so its card takes only its own taps.
 *
 * Labels are the game's: Yes and No (table 9, 108 and 109), Confirm
 * (table 0xb, 105) for the notice, and for K.O. the title (table 0xd, 57),
 * its help line (table 0xe, 241) and "Return to Home Point?" (table 0xe,
 * 70) on its key.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "mods.h"
#include "ui.hpp"
#include "yesnoio.h"
#include "../svc/res.h"

namespace
{

enum {
	CAT_LABELS = 9,
	CAT_CONFIRM = 0xb,
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	L_YES = 108,
	L_NO = 109,
	L_CONFIRM = 105,
	T_KO = 57,
	H_KO = 241,
	H_HOME_POINT = 70,
	LABEL = 128,
	NKEYS = 2,
};

/* points */
const float CARD_W = 380, PAD = 18, KEY_H = 56, GAP = 12, TEXT = 17, TAG = 13;

const ImU32 SHADE = IM_COL32(0, 0, 0, 90), CARD = IM_COL32(16, 18, 22, 235),
	    EDGE = IM_COL32(255, 255, 255, 70);

struct Key {
	int row;
	const char *label;
	ImVec2 a, b;
};

struct St {
	bool labels;
	char yes[LABEL], no[LABEL], confirm[LABEL], ko[LABEL], ko_help[YN_TEXT],
		home[LABEL];
	struct yn now; /* the game's prompt, read each frame */
	char text[YN_TEXT * 2]; /* its question as UTF-8 */
	unsigned int text_of; /* the window text was made for */
	bool modal;
	float pt = 1;
	Key keys[NKEYS];
	int nkeys;
	int held = -1, held_id = -1;
} S;

float P(float points)
{
	return points * S.pt;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[YN_TEXT];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void read_labels(void)
{
	if (S.labels)
		return;
	S.labels = true;
	game_text(CAT_LABELS, L_YES, S.yes, sizeof(S.yes));
	game_text(CAT_LABELS, L_NO, S.no, sizeof(S.no));
	game_text(CAT_CONFIRM, L_CONFIRM, S.confirm, sizeof(S.confirm));
	game_text(CAT_TITLES, T_KO, S.ko, sizeof(S.ko));
	game_text(CAT_HELP, H_KO, S.ko_help, sizeof(S.ko_help));
	game_text(CAT_HELP, H_HOME_POINT, S.home, sizeof(S.home));
}

void frame(void)
{
	bool modal;
	int sdl;

	read_labels();
	yn_read(&S.now);
	if (S.now.kind && S.now.menu != S.text_of) {
		/* Escape presses from before the prompt do not count */
		yn_escape_key();
		S.text_of = S.now.menu;
		S.text[0] = 0;
		if (S.now.text[0])
			res_utf8(S.now.text, (size_t)-1, S.text, sizeof(S.text),
				 0);
	}
	if (!S.now.kind)
		S.text_of = 0;
	/*
	 * Escape through SDL also reaches the keyboard the game reads, so
	 * the keyboard alone decides. The game's window sees the key too;
	 * yn_cancel does nothing once that window has closed.
	 */
	sdl = mods_take_escape(&MOD_YESNO);
	if (yn_escape_key() && S.now.kind) {
		fprintf(stderr, "[yesno] Escape on %s%s\n", S.now.name,
			sdl ? " (also through SDL)" : "");
		yn_cancel(&S.now);
	}
	modal = S.now.kind == YN_ASK || S.now.kind == YN_OK;
	if (modal != S.modal) {
		S.modal = modal;
		mods_modal(&MOD_YESNO, modal);
		S.held = -1;
	}
}

void on(int up)
{
	if (!up && S.modal) {
		S.modal = false;
		mods_modal(&MOD_YESNO, 0);
	}
}

void add_key(int row, const char *label)
{
	if (S.nkeys < NKEYS)
		S.keys[S.nkeys++] = Key{ row, label, ImVec2(), ImVec2() };
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const char *title = "", *text = S.text;
	struct mod_rect hit;
	float cw, tw, th = 0, hh = 0, kw, x, y, top;
	ImFont *f = mod_font(0), *fb = mod_font(1);

	S.pt = mod_points(w);
	S.nkeys = 0;
	switch (S.now.kind) {
	case YN_ASK:
		add_key(YN_ROW_YES, S.yes);
		add_key(YN_ROW_NO, S.no);
		break;
	case YN_OK:
		add_key(YN_ROW_YES, S.confirm);
		break;
	case YN_DEAD:
		title = S.ko;
		text = S.ko_help;
		add_key(YN_ROW_YES, S.home);
		break;
	default:
		mods_set_hits(&MOD_YESNO, NULL, 0);
		return;
	}

	cw = SDL_min(P(CARD_W), w - 2 * P(PAD));
	tw = cw - 2 * P(PAD);
	if (title[0])
		hh = fb->CalcTextSizeA(P(TAG), FLT_MAX, tw, title).y + P(8);
	if (text[0])
		th = f->CalcTextSizeA(P(TEXT), FLT_MAX, tw, text).y + P(PAD);
	x = (w - cw) / 2;
	/* the K.O. card sits high, clear of the game's own window */
	top = S.now.kind == YN_DEAD ?
		      P(PAD) * 4 :
		      (h - (hh + th + P(KEY_H) + 2 * P(PAD))) / 2;
	y = top;
	if (S.now.kind != YN_DEAD)
		dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SHADE);
	dl->AddRectFilled(ImVec2(x, y),
			  ImVec2(x + cw, y + hh + th + P(KEY_H) + 2 * P(PAD)),
			  CARD);
	dl->AddRect(ImVec2(x, y),
		    ImVec2(x + cw, y + hh + th + P(KEY_H) + 2 * P(PAD)), EDGE,
		    0, 0, P(1));
	y += P(PAD);
	if (title[0])
		dl->AddText(fb, P(TAG), ImVec2(x + P(PAD), y), MOD_TEXT_DIM,
			    title, NULL, tw);
	if (text[0])
		dl->AddText(f, P(TEXT), ImVec2(x + P(PAD), y + hh), MOD_TEXT,
			    text, NULL, tw);
	y += hh + th;
	kw = (tw - (float)(S.nkeys - 1) * P(GAP)) / (float)S.nkeys;
	for (int i = 0; i < S.nkeys; ++i) {
		Key *k = &S.keys[i];
		bool down = S.held == i;
		/* the game's cursor row */
		bool lit = S.now.cursor == k->row;

		k->a = ImVec2(x + P(PAD) + (float)i * (kw + P(GAP)), y);
		k->b = ImVec2(k->a.x + kw, y + P(KEY_H));
		dl->AddRectFilled(k->a, k->b,
				  down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
		dl->AddRect(k->a, k->b, lit ? MOD_KEY_LIT : MOD_KEY_EDGE, 0, 0,
			    P(lit ? 2 : 1));
		mod_text(dl, true, P(TEXT),
			 ImVec2(k->a.x + P(8),
				k->a.y + (P(KEY_H) - P(TEXT)) / 2),
			 kw - P(16), MOD_TEXT, k->label, true);
	}
	hit = mod_rect{ x, top, cw, y + P(KEY_H) + P(PAD) - top };
	mods_set_hits(&MOD_YESNO, &hit, 1);
}

int key_at(float x, float y)
{
	for (int i = 0; i < S.nkeys; ++i)
		if (x >= S.keys[i].a.x && x < S.keys[i].b.x &&
		    y >= S.keys[i].a.y && y < S.keys[i].b.y)
			return i;
	return -1;
}

void pointer(int id, int phase, float x, float y)
{
	int k;

	if (phase == MOD_DOWN) {
		S.held = key_at(x, y);
		S.held_id = id;
		return;
	}
	if (id != S.held_id)
		return;
	if (phase == MOD_MOVE) {
		if (key_at(x, y) != S.held)
			S.held = -1;
		return;
	}
	k = S.held;
	S.held = -1;
	S.held_id = -1;
	if (phase == MOD_UP && k >= 0 && k == key_at(x, y))
		yn_answer(&S.now, S.keys[k].row);
}

} // namespace

extern "C" const struct mod MOD_YESNO = {
	"yesno",
	"Prompts",
	"Big Yes and No keys over the game's questions, from any screen.",
	1u << MOD_BLOCK_PROMPTS,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
