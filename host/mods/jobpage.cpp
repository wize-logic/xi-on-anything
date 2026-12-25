/*
 * Change Jobs: the game's two rows on the left, its jobs as a grid. See
 * jobpage.hpp. Jobs come from and change through jobio.c.
 *
 * Main Job and Support Job pick which job a tap sets, as the game's rows
 * do. A job you have not unlocked is dim, and so is the job the other row
 * has, as the game's grid refuses them. Once a pick differs from what you
 * have, the game's own question shows over the Change key. Its data
 * holds only a placeholder name there, so jobio.c hides it.
 *
 * "Change" and the "Lv." before levels are ours. The row names, help
 * lines, question and job names are the game's.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "jobio.h"
#include "jobpage.hpp"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The "jobchang" layout's rows: titles (0xd) and help lines (0xe). */
enum {
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	T_MAIN = 65,
	T_SUB = 66,
	H_MAIN = 273,
	H_SUB = 274,
	T_CHANGE_JOBS = 67,
};
enum { SIDE_MAIN, SIDE_SUB, NSIDE };

const char *const CHANGE = "Change";

enum { B_CELL = 1, B_KEY };
enum { NAME = 64, HELP = 320 };

/* points */
const float PAD = 14, CELL_H = 48, GAP = 6, KEY_H = 44, HELP_H = 40,
	    FOOT_H = 64;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    GREY = IM_COL32(85, 85, 85, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct St {
	MenuList list;
	struct jobio now;
	int side, pick[NSIDE]; /* the picks: main, then support */
	bool asked; /* the first question asked was logged */
	int wait;
	char names[JOBIO_JOBS + 1][NAME], abbr[JOBIO_JOBS + 1][16];
	char side_names[NSIDE][NAME], helps[NSIDE][HELP], tags[NSIDE][16];
	const char *side_p[NSIDE], *tag_p[NSIDE];
	char title[NAME], crumb[96], question[HELP];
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

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

void job_names(void)
{
	for (int j = 1; j <= JOBIO_JOBS; ++j) {
		const ResJob *r = res_job((uint32_t)j);
		const char *n = r ? r->name[lang()] : NULL;
		const char *a = r ? r->abbr[lang()] : NULL;

		snprintf(S.names[j], sizeof(S.names[j]), "%s", n ? n : "");
		snprintf(S.abbr[j], sizeof(S.abbr[j]), "%s", a ? a : "");
	}
}

bool changed(void)
{
	return S.pick[SIDE_MAIN] != S.now.main || S.pick[SIDE_SUB] != S.now.sub;
}

void update_question(void)
{
	char raw[HELP];

	char *q = S.question;

	S.question[0] = 0;
	if (!changed())
		return;
	if (!S.asked) {
		S.asked = true;
		fprintf(stderr,
			"[job] asking: main %d -> %d, support %d -> %d\n",
			S.now.main, S.pick[SIDE_MAIN], S.now.sub,
			S.pick[SIDE_SUB]);
	}
	jobio_question(S.pick[SIDE_MAIN], raw, sizeof(raw));
	if (raw[0])
		res_utf8(raw, (size_t)-1, S.question, sizeof(S.question), 0);
	/* the game's dialog text breaks lines; the footer has one */
	for (char *c = q; *c; ++c)
		if ((unsigned char)*c < 0x20)
			*c = ' ';
	while (*q == ' ')
		++q;
	memmove(S.question, q, strlen(q) + 1);
}

void read_jobs(bool reset)
{
	jobio_read(&S.now);
	if (reset) {
		S.pick[SIDE_MAIN] = S.now.main;
		S.pick[SIDE_SUB] = S.now.sub;
	}
	for (int i = 0; i < NSIDE; ++i)
		snprintf(S.tags[i], sizeof(S.tags[i]), "%s",
			 S.pick[i] > 0 && S.pick[i] <= JOBIO_JOBS ?
				 S.abbr[S.pick[i]] :
				 "");
	update_question();
}

/* As the game's grid: unlocked, and not the other row's job. */
bool pickable(int j)
{
	return S.now.unlocked >> j & 1 && j != S.pick[!S.side];
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD);
	int cols = w > P(560) ? 4 : 3;
	float cw = (w - (float)(cols - 1) * P(GAP)) / (float)cols;
	int lines = (JOBIO_JOBS + cols - 1) / cols;
	float scroll = menu_list_body_area(
		&S.list, MENU_AREA_ROWS, a, b,
		(float)lines * (P(CELL_H) + P(GAP)) + 2 * P(PAD), false);
	char lv[16];

	dl->PushClipRect(a, b, true);
	for (int j = 1; j <= JOBIO_JOBS; ++j) {
		int n = j - 1;
		ImVec2 ca(a.x + P(PAD) + (float)(n % cols) * (cw + P(GAP)),
			  a.y + P(PAD) +
				  (float)(n / cols) * (P(CELL_H) + P(GAP)) -
				  scroll);
		ImVec2 cb(ca.x + cw, ca.y + P(CELL_H));
		bool on = j == S.pick[S.side], can = pickable(j);
		bool locked = !(S.now.unlocked >> j & 1);
		int spot = B_CELL * 10000 + j;

		if (cb.y < a.y || ca.y > b.y)
			continue;
		dl->AddRectFilled(ca, cb,
				  menu_list_body_pressed(&S.list, spot, -1) ?
					  MOD_KEY_BG_DOWN :
				  on ? LIT :
				       CELL_BG);
		dl->AddRect(ca, cb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
		mod_text(dl, on, P(13), ImVec2(ca.x + P(8), ca.y + P(6)),
			 cw - P(16),
			 on  ? WHITE :
			 can ? INK :
			       GREY,
			 S.names[j]);
		lv[0] = 0;
		if (!locked && S.now.level[j] > 0)
			snprintf(lv, sizeof(lv), "Lv.%d", S.now.level[j]);
		mod_text(dl, false, P(11),
			 ImVec2(ca.x + P(8), cb.y - text_h(11) - P(6)),
			 cw - P(16), can ? DIM : GREY, lv);
		if (can)
			menu_list_body_spot(&S.list, spot, -1, ca, cb,
					    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float kw = P(150), x = a.x + P(PAD), right = b.x - P(PAD);
	float y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	bool on = jobio_can(&S.now, S.pick[SIDE_MAIN], S.pick[SIDE_SUB]);

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	dl->AddText(mod_font(0), P(13),
		    ImVec2(x, a.y + (P(FOOT_H) - text_h(13)) / 2), INK,
		    S.question, NULL, right - kw - P(GAP) - x);
	menu_list_body_key(&S.list, dl, B_KEY * 10000, -1,
			   ImVec2(right - kw, y), ImVec2(right, y + P(KEY_H)),
			   CHANGE, on, !on);
}

} // namespace

bool job_ready(void)
{
	return jobio_ready() != 0;
}

void job_open(void)
{
	S.side = SIDE_MAIN;
	S.wait = 0;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_CHANGE_JOBS, S.title, sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Mog House / %s", S.title);
	game_text(CAT_TITLES, T_MAIN, S.side_names[SIDE_MAIN], NAME);
	game_text(CAT_TITLES, T_SUB, S.side_names[SIDE_SUB], NAME);
	game_text(CAT_HELP, H_MAIN, S.helps[SIDE_MAIN], HELP);
	game_text(CAT_HELP, H_SUB, S.helps[SIDE_SUB], HELP);
	for (int i = 0; i < NSIDE; ++i) {
		S.side_p[i] = S.side_names[i];
		S.tag_p[i] = S.tags[i];
	}
	job_names();
	read_jobs(true);
}

void job_close(void)
{
	menu_list_reset(&S.list);
}

/* Levels and the gate change while the screen is up. */
void job_frame(void)
{
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_jobs(false);
}

void job_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side_p;
	v.nside = NSIDE;
	v.side_lit = S.side;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.tag_p;
	v.side_warn = 0;
	v.side_grey = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	dl->AddText(mod_font(0), P(13),
		    ImVec2(a.x + P(PAD), a.y + (P(HELP_H) - text_h(13)) / 2),
		    INK, S.helps[S.side], NULL, b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
	draw_grid(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)),
		  ImVec2(b.x, b.y - P(FOOT_H)));
	draw_foot(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int job_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return JOB_BACK;
	case MENU_TAP_CLOSE:
		return JOB_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < NSIDE)
			S.side = i;
		return JOB_STAY;
	case MENU_TAP_BODY:
		break;
	default:
		return JOB_STAY;
	}
	switch (i / 10000) {
	case B_CELL:
		if (pickable(i % 10000)) {
			S.pick[S.side] = i % 10000;
			read_jobs(false);
		}
		break;
	case B_KEY:
		/* the server answers a little later: show what it took then */
		if (jobio_change(S.pick[SIDE_MAIN], S.pick[SIDE_SUB])) {
			S.wait = 30;
			read_jobs(false);
		}
		break;
	default:
		break;
	}
	return JOB_STAY;
}
