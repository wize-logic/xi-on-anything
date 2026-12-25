/*
 * Current Time: the facts of the game's /clock line as tiles. See
 * timepage.hpp. The time comes from timeio.c.
 *
 * The switch turns the game's on-screen clock and weekday on or off
 * through /clock, and reads the game's state back, so it shows what the
 * game shows.
 *
 * The tile labels, "On-screen clock", "On", "Off" and how the times and
 * the date are written are ours. The weekday and moon names and the help
 * line are the game's (string tables 0x10, 0x11 and 0xe).
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "timeio.h"
#include "timepage.hpp"
#include "ui.hpp"

namespace
{

enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	CAT_WEEKDAYS = 0x10,
	CAT_MOONS = 0x11,
	T_CURRENT_TIME = 111,
	H_CURRENT_TIME = 477,
	NAME = 64,
	HELP = 320,
	NTILES = 5,
};

const char *const LABELS[NTILES] = { "Vana'diel", "Earth", "Weekday", "Moon",
				     "Date" };
const char *const CLOCK = "On-screen clock", *const ON = "On",
		  *const OFF = "Off";

enum { B_KEY = 1 };

/* points */
const float PAD = 14, TILE_H = 72, GAP = 6, KEY_H = 44, HELP_H = 40,
	    FOOT_H = 64, KEY_W = 130;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct St {
	MenuList list;
	char title[NAME], crumb[96], help[HELP];
	char value[NTILES][NAME];
	const char *side[1];
	int on; /* the on-screen clock, -1 unknown */
	int wait;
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
	char raw[HELP];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void read_time(void)
{
	struct tio_now t;
	SDL_Time now;
	SDL_DateTime dt;
	char moon[NAME];

	for (int i = 0; i < NTILES; ++i)
		S.value[i][0] = 0;
	if (tio_now(&t)) {
		snprintf(S.value[0], NAME, "%d:%02d", t.hour, t.minute);
		game_text(CAT_WEEKDAYS, t.weekday, S.value[2], NAME);
		game_text(CAT_MOONS, t.moon, moon, sizeof(moon));
		snprintf(S.value[3], NAME, "%s %d%%", moon, t.moon_pct);
		snprintf(S.value[4], NAME, "%d/%d/%d", t.year, t.month, t.day);
	}
	if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
		snprintf(S.value[1], NAME, "%d:%02d", dt.hour, dt.minute);
	S.on = tio_clock_on();
}

void draw_help(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = a.y + (P(HELP_H) - text_h(13)) / 2;

	dl->AddText(mod_font(0), P(13), ImVec2(a.x + P(PAD), y), INK, S.help,
		    NULL, b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
}

void draw_tiles(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD);
	float cw = (w - P(GAP)) / 2;

	for (int i = 0; i < NTILES; ++i) {
		ImVec2 ca(a.x + P(PAD) + (float)(i % 2) * (cw + P(GAP)),
			  a.y + P(PAD) + (float)(i / 2) * (P(TILE_H) + P(GAP)));
		ImVec2 cb(ca.x + cw, ca.y + P(TILE_H));

		if (ca.y > b.y)
			break;
		dl->AddRectFilled(ca, cb, CELL_BG);
		dl->AddRect(ca, cb, CELL_EDGE, 0, 0, P(1));
		mod_text(dl, true, P(22), ImVec2(ca.x + P(10), ca.y + P(12)),
			 cw - P(20), WHITE, S.value[i]);
		menu_list_caps(&S.list, dl,
			       ImVec2(ca.x + P(10), cb.y - P(10) - text_h(11)),
			       cw - P(20), DIM, LABELS[i]);
	}
}

void draw_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	float kx = b.x - P(PAD) - P(KEY_W);

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	mod_text(dl, false, P(13),
		 ImVec2(x, a.y + (P(FOOT_H) - text_h(13)) / 2), kx - P(GAP) - x,
		 INK, CLOCK);
	menu_list_body_key(&S.list, dl, B_KEY * 10000, -1, ImVec2(kx, y),
			   ImVec2(kx + P(KEY_W), y + P(KEY_H)),
			   S.on == 1 ? ON : OFF, S.on == 1, S.on < 0);
}

} // namespace

bool time_ready(void)
{
	struct tio_now t;

	return tio_now(&t) != 0;
}

void time_open(void)
{
	S.wait = 0;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_CURRENT_TIME, S.title, sizeof(S.title));
	game_text(CAT_HELP, H_CURRENT_TIME, S.help, sizeof(S.help));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.title);
	S.side[0] = S.title;
	read_time();
}

void time_close(void)
{
	menu_list_reset(&S.list);
}

/* A Vana'diel minute is 2.4 Earth seconds. */
void time_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_time();
}

void time_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side;
	v.nside = 1;
	v.side_lit = 0;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	draw_help(dl, a, b);
	draw_tiles(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)),
		   ImVec2(b.x, b.y - P(FOOT_H)));
	draw_foot(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int time_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return TIME_BACK;
	case MENU_TAP_CLOSE:
		return TIME_CLOSE;
	case MENU_TAP_BODY:
		if (i / 10000 == B_KEY && S.on >= 0) {
			tio_set_clock(!S.on);
			/* the game sets it when it runs the line next frame */
			S.wait = 2;
		}
		break;
	default:
		break;
	}
	return TIME_STAY;
}
