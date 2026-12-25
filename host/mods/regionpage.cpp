/*
 * Region Info: the game's map with touch keys over it. See regionpage.hpp.
 *
 * The game draws the map in code, with its boxes and its help line, and
 * asks the server for the data itself. This page only adds what a finger
 * needs:
 *  - a panel at the bottom left with the Region Info list's four rows,
 *    which change maps through the list's own row code, and Back and
 *    Close;
 *  - a 44 pt pin on each place the game's cursor stops at. A tap puts
 *    the game's cursor on that place, so the game updates its own help
 *    line and boxes;
 *  - a drag pans the map inside the game's bounds, as its cursor keys
 *    do at the map's edges.
 * The map has no zoom key a finger could stand in for, so there is no
 * pinch.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "mods.h"
#include "regionpage.hpp"
#include "ui.hpp"

namespace
{

/* The Region Info list's rows (ROM/119/51.DAT, "region"). */
const char *const ROWS[] = { "Conquest", "Besieged", "Campaign",
			     "Colonization" };

enum { NPINS = 192, NSPOTS = 8 + NPINS };

/* points */
const float HEAD_H = 28, KEY_H = 44, SIDE_W = 176, ROW_H = 44, PIN = 44,
	    PAD = 10, DRAG = 8;

const ImU32 BAR = IM_COL32(10, 10, 10, 220), LIT = IM_COL32(38, 38, 38, 235),
	    INK = IM_COL32(207, 207, 207, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    RING = IM_COL32(255, 255, 255, 200);

enum Kind { K_NONE, K_BACK, K_CLOSE, K_ROW, K_PIN, K_MAP };

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct St {
	int row = 0; /* last shown, kept for the next open */
	int want = -1; /* a row to open once the map has closed */
	bool seen; /* the map has been up since region_open */
	int wait;
	float pt = 1, w = 1, h = 1;
	struct mod_region_pin pins[NPINS];
	int npins;
	Spot spots[NSPOTS];
	int nspots;
	int held = -1;
	Spot press;
	ImVec2 at;
	bool dragging;
	bool stuck; /* a drag found no room to pan, logged once a map */
	int on = -2; /* the pin under the game's cursor, for test logs */
	char crumb[64];
} S;

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < NSPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.dragging && S.press.kind == k &&
	       S.press.i == i;
}

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit)
{
	float th = mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, "A").y;

	dl->AddRectFilled(a, b,
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
			  lit		? LIT :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(12), ImVec2(a.x + P(PAD), (a.y + b.y - th) / 2),
		 b.x - a.x - 2 * P(PAD), lit ? WHITE : INK, t, k != K_ROW);
	spot(k, i, a, b);
}

/* Opens row r now, or once the map on screen has closed. */
void show(int r)
{
	int now = mods_region_row();

	S.row = r;
	S.seen = false;
	S.wait = 60;
	if (now == r)
		return;
	if (now >= 0) {
		mods_region_close();
		S.want = r;
		return;
	}
	S.want = mods_region_open(r) ? -1 : r;
}

/* Arrow keys go to the game: this shows they still move its cursor. */
void log_cursor(void)
{
	int on = -1;

	for (int i = 0; i < S.npins; ++i)
		if (S.pins[i].sel) {
			on = i;
			break;
		}
	if (on == S.on)
		return;
	S.on = on;
	fprintf(stderr, "[region] cursor on %d %s\n", on,
		on >= 0 ? S.pins[on].name : "");
}

} // namespace

bool region_ready(void)
{
	return mods_region_row() != -2;
}

void region_open(void)
{
	/* the game opened the map itself: keep the one it shows */
	if (mods_region_row() >= 0)
		S.row = mods_region_row();
	S.held = -1;
	S.dragging = false;
	show(S.row);
}

void region_close(void)
{
	S.want = -1;
	S.held = -1;
	if (mods_region_row() >= 0)
		mods_region_close();
}

int region_frame(void)
{
	int now = mods_region_row();

	/* the old map takes a few frames to close */
	if (S.want >= 0 && now < 0 && mods_region_open(S.want))
		S.want = -1;
	if (now >= 0) {
		S.seen = true;
		S.row = now;
		S.npins = mods_region_pins(S.pins, NPINS);
		log_cursor();
		return REGION_STAY;
	}
	S.npins = 0;
	S.on = -2;
	S.stuck = false;
	if (S.want >= 0 || (!S.seen && --S.wait > 0))
		return REGION_STAY;
	return REGION_BACK;
}

void region_draw(ImDrawList *dl, float w, float h, float pt)
{
	float th, top, half;

	S.pt = pt;
	S.w = w;
	S.h = h;
	S.nspots = 0;
	/* the map takes drags; keys and pins go over it */
	spot(K_MAP, 0, ImVec2(0, 0), ImVec2(w, h));
	for (int i = 0; i < S.npins; ++i) {
		const struct mod_region_pin *p = &S.pins[i];
		ImVec2 c(p->x * w, p->y * h);

		if (c.y < 0 || c.y > h || c.x < 0 || c.x > w)
			continue;
		spot(K_PIN, i, ImVec2(c.x - P(PIN) / 2, c.y - P(PIN) / 2),
		     ImVec2(c.x + P(PIN) / 2, c.y + P(PIN) / 2));
		if (p->sel || pressed(K_PIN, i))
			dl->AddCircle(c, P(PIN) / 2 - P(2), RING, 0, P(1.5f));
	}

	/*
	 * Bottom left: the game's help line runs along the top and its boxes
	 * sit at the bottom right.
	 */
	top = h - P(PAD) - P(KEY_H) - 4 * P(ROW_H) - P(HEAD_H);
	dl->AddRectFilled(ImVec2(0, top), ImVec2(P(SIDE_W), h - P(PAD)), BAR);
	snprintf(S.crumb, sizeof(S.crumb), "Region Info / %s",
		 ROWS[SDL_clamp(S.row, 0, 3)]);
	th = mod_font(1)->CalcTextSizeA(P(11), FLT_MAX, 0, "A").y;
	mod_text(dl, true, P(11), ImVec2(P(PAD), top + (P(HEAD_H) - th) / 2),
		 P(SIDE_W) - 2 * P(PAD), INK, S.crumb);
	top += P(HEAD_H);
	for (int i = 0; i < 4; ++i) {
		float y = top + (float)i * P(ROW_H);

		key(dl, K_ROW, i, ImVec2(0, y), ImVec2(P(SIDE_W), y + P(ROW_H)),
		    ROWS[i], i == S.row);
		if (i == S.row)
			dl->AddLine(ImVec2(P(1), y), ImVec2(P(1), y + P(ROW_H)),
				    WHITE, P(2));
	}
	top += 4 * P(ROW_H);
	half = P(SIDE_W) / 2;
	key(dl, K_BACK, 0, ImVec2(0, top), ImVec2(half, top + P(KEY_H)), "Back",
	    false);
	key(dl, K_CLOSE, 0, ImVec2(half, top),
	    ImVec2(P(SIDE_W), top + P(KEY_H)), "Close", false);
}

int region_pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return REGION_STAY;
		S.held = id;
		S.press = s ? *s : Spot{};
		S.at = ImVec2(x, y);
		S.dragging = false;
		return REGION_STAY;
	}
	if (id != S.held)
		return REGION_STAY;
	if (phase == MOD_MOVE) {
		bool map = S.press.kind == K_MAP || S.press.kind == K_PIN;

		if (!S.dragging && map &&
		    fabsf(x - S.at.x) + fabsf(y - S.at.y) >= P(DRAG))
			S.dragging = true;
		if (S.dragging) {
			if (!mods_region_pan((x - S.at.x) / S.w,
					     (y - S.at.y) / S.h) &&
			    !S.stuck) {
				S.stuck = true;
				fprintf(stderr, "[region] drag: no room to "
						"pan\n");
			}
			S.at = ImVec2(x, y);
		}
		return REGION_STAY;
	}
	Spot p = S.press;
	bool dragged = S.dragging;
	const Spot *over = spot_at(x, y);

	S.held = -1;
	S.press = Spot{};
	S.dragging = false;
	if (phase == MOD_CANCEL || dragged || !over || over->kind != p.kind ||
	    over->i != p.i)
		return REGION_STAY;
	switch (p.kind) {
	case K_BACK:
		return REGION_BACK;
	case K_CLOSE:
		return REGION_CLOSE;
	case K_ROW:
		if (p.i != S.row || mods_region_row() < 0)
			show(p.i);
		return REGION_STAY;
	case K_PIN:
		mods_region_goto(p.i);
		return REGION_STAY;
	default:
		return REGION_STAY;
	}
}
