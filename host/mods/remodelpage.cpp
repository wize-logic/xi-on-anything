/*
 * Remodel: the game's house styles on the left, its question and a key on
 * the right. See remodelpage.hpp. Styles change through remodelio.c.
 *
 * A style you may not pick is dim, as the game's list draws it. Picking
 * one shows the game's question over the key that answers yes.
 *
 * Every label is the game's. The key is the row's own title.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "menulist.hpp"
#include "mods.h"
#include "remodelio.h"
#include "remodelpage.hpp"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	T_MOG_HOUSE = 9,
	T_REMODEL = 182,
	H_REMODEL = 936,
	NAME = 96,
	HELP = 320,
};

enum { B_KEY = 2 };

/* points */
const float PAD = 14, KEY_H = 44, HELP_H = 40, FOOT_H = 64;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255);

struct St {
	MenuList list;
	int sel, wait;
	bool ok;
	unsigned grey;
	char names[REMODELIO_STYLES][NAME];
	const char *side[REMODELIO_STYLES];
	char title[NAME], crumb[160], help[HELP], question[HELP];
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void utf8(const char *raw, char *out, size_t n)
{
	res_utf8(raw, (size_t)-1, out, n, 0);
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[HELP];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		utf8(raw, out, n);
}

void read_state(void)
{
	S.ok = remodelio_ok() != 0;
	S.grey = 0;
	for (int i = 0; i < REMODELIO_STYLES; ++i)
		if (!remodelio_open(i))
			S.grey |= 1u << i;
	if (S.sel >= 0 && S.grey >> S.sel & 1)
		S.sel = -1;
}

} // namespace

bool remodel_ready(void)
{
	return remodelio_ready() != 0;
}

void remodel_open(void)
{
	char raw[HELP], mog[NAME];

	S.sel = -1;
	S.wait = 0;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_REMODEL, S.title, sizeof(S.title));
	game_text(CAT_TITLES, T_MOG_HOUSE, mog, sizeof(mog));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s / %s", mog, S.title);
	game_text(CAT_HELP, H_REMODEL, S.help, sizeof(S.help));
	for (int i = 0; i < REMODELIO_STYLES; ++i) {
		remodelio_name(i, raw, sizeof(raw));
		utf8(raw, S.names[i], sizeof(S.names[i]));
		S.side[i] = S.names[i];
	}
	remodelio_question(raw, sizeof(raw));
	utf8(raw, S.question, sizeof(S.question));
	read_state();
}

void remodel_close(void)
{
	menu_list_reset(&S.list);
}

/* The gate and the key item can change while the screen is up. */
void remodel_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_state();
}

void remodel_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float kw, y;
	bool on;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side;
	v.nside = REMODELIO_STYLES;
	v.side_lit = S.sel;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.side_grey = S.grey;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	dl->AddText(mod_font(0), P(13),
		    ImVec2(a.x + P(PAD), a.y + (P(HELP_H) - text_h(13)) / 2),
		    INK, S.help, NULL, b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
	if (S.sel >= 0)
		dl->AddText(mod_font(0), P(15),
			    ImVec2(a.x + P(PAD), a.y + P(HELP_H) + P(PAD)), INK,
			    S.question, NULL, b.x - a.x - 2 * P(PAD));
	kw = P(150);
	y = b.y - P(FOOT_H) + (P(FOOT_H) - P(KEY_H)) / 2;
	dl->AddLine(ImVec2(a.x, b.y - P(FOOT_H)), ImVec2(b.x, b.y - P(FOOT_H)),
		    LINE, P(1));
	on = S.ok && S.sel >= 0;
	menu_list_body_key(&S.list, dl, B_KEY * 10000, -1,
			   ImVec2(b.x - P(PAD) - kw, y),
			   ImVec2(b.x - P(PAD), y + P(KEY_H)), S.title, on,
			   !on);
}

int remodel_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return REMODEL_BACK;
	case MENU_TAP_CLOSE:
		return REMODEL_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < REMODELIO_STYLES && !(S.grey >> i & 1))
			S.sel = i;
		return REMODEL_STAY;
	case MENU_TAP_BODY:
		/* the game closes its list once the change is sent */
		if (i / 10000 == B_KEY && S.sel >= 0 && remodelio_change(S.sel))
			return REMODEL_CLOSE;
		return REMODEL_STAY;
	default:
		return REMODEL_STAY;
	}
}
