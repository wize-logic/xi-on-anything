/*
 * Help Desk: the game's Help Desk rows. See helppage.hpp.
 *
 * The rows are the first ones the game's Help Desk lists (0x10214ad0),
 * with the lines it shows for them, from string table 9. Config opens our
 * Config screen. The others open the game's own Help Desk and pick the
 * row with the same label there.
 *
 * Q&A is a keyword screen of ours over the game's first list: its line on
 * how to search, a field that types through lineedit.c, then a search
 * as the game's own keyword line does (helpio.c). The results and an
 * answer are the game's text. Back and Escape go one step back; at the
 * first list they leave the Help Desk. Its mentor and primer windows
 * stay the game's.
 *
 * "OK" is ours. "Cancel." is the game's help line 379.
 */
#include <float.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"

#include "helpio.h"
#include "helppage.hpp"
#include "lineedit.h"
#include "menulist.hpp"
#include "mods.h"
#include "ui.hpp"
#include "../svc/res.h"

namespace
{

enum {
	CAT_HELPDESK = 9,
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	H_CANCEL = 379,
	L_KEYWORD = 0xc4, /* "Please enter a keyword." */
	H_KEYWORDS = 0xd6, /* how keywords are searched */
	/* frames for the game's window to open */
	OPEN_WAIT = 120,
	T_HELP_DESK = 60,
	SOCIAL_PAGE = 1,
	SOCIAL_HELP_DESK = 8,
	NAME = 64,
	HELP = 320,
	NROWS = 5,
	ROW_QA = 0,
	ROW_CONFIG = 4,
};

/* Label and line ids in string table 9, in the game's order. */
const int LABEL[NROWS] = { 0xc3, 0x12b, 0xcf, 0xc5, 0xc6 };
const int LINE[NROWS] = { 0xd5, 0x12c, 0xd8, 0xd7, 0xd9 };

enum { K_OK, K_CANCEL, K_FIELD };

/* points */
const float PAD = 14, KEY_W = 110, KEY_H = 44, FOOT_H = 64, FIELD_H = 48,
	    TITLE_H = 44;

const ImU32 RULE = IM_COL32(42, 42, 42, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

/* The game's window, while the sheet shows it. */
struct Game {
	bool on, seen;
	int want, wait, step;
	/* our keyword screen over its first list, and the typed keywords */
	bool keyword, typing;
	char kw_raw[HELPIO_KEYWORDS], kw[HELPIO_KEYWORDS * 3];
	MenuRow rows[HELPIO_ROWS];
	char text[HELPIO_ROWS][HELPIO_ROW];
	int nrows;
	char title[HELP], answer[HELPIO_TEXT * 2];
	char cancel[NAME], prompt[NAME], how[HELP];
};

struct St {
	MenuList list;
	MenuRow rows[NROWS];
	char label[NROWS][NAME], help[NROWS][HELP];
	char title[NAME], crumb[96];
	Game g;
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[HELP];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void utf8(const char *raw, char *out, size_t n)
{
	res_utf8(raw, (size_t)-1, out, n, 0);
}

void read_game(void)
{
	Game *g = &S.g;
	char raw[HELPIO_ROWS][HELPIO_ROW], t[HELP];
	static char a[HELPIO_TEXT * 2];

	g->nrows = g->step == HELPIO_FOUND ? helpio_rows(raw, HELPIO_ROWS) : 0;
	for (int i = 0; i < g->nrows; ++i) {
		utf8(raw[i], g->text[i], HELPIO_ROW);
		g->rows[i] = MenuRow{ g->text[i], NULL, MENU_END_NAV, false, 0,
				      NULL,	  0 };
	}
	g->title[0] = g->answer[0] = 0;
	if (g->step == HELPIO_ANSWER) {
		helpio_answer(t, sizeof(t), a, sizeof(a));
		utf8(t, g->title, sizeof(g->title));
		utf8(a, g->answer, sizeof(g->answer));
	}
}

void start_game(int row)
{
	Game *g = &S.g;

	if (!helpio_open())
		return;
	g->on = true;
	g->seen = false;
	g->want = row;
	g->wait = OPEN_WAIT;
	g->step = HELPIO_NONE;
	g->keyword = g->typing = false;
	g->kw_raw[0] = g->kw[0] = 0;
	game_text(CAT_HELP, H_CANCEL, g->cancel, sizeof(g->cancel));
	game_text(CAT_HELPDESK, L_KEYWORD, g->prompt, sizeof(g->prompt));
	game_text(CAT_HELPDESK, H_KEYWORDS, g->how, sizeof(g->how));
	/* Escape presses from before do not count */
	helpio_escape_key();
	menu_list_reset(&S.list);
}

void stop_typing(void)
{
	if (S.g.typing)
		le_end();
	S.g.typing = false;
}

/* Back, the Back key and Escape: one step back. Returns enum HelpTap. */
int back(void)
{
	Game *g = &S.g;

	if (g->keyword) {
		stop_typing();
		g->keyword = false;
		menu_list_reset(&S.list);
		return HELPDESK_STAY;
	}
	helpio_back();
	if (g->step == HELPIO_MENU || g->step == HELPIO_NONE) {
		/* its first list: leave the Help Desk with it */
		g->on = false;
		return HELPDESK_BACK;
	}
	return HELPDESK_STAY;
}

/* A row of the first list, ours or the game's. Returns enum HelpTap. */
int pick_first(int i)
{
	Game *g = &S.g;

	if (i == ROW_CONFIG) {
		if (g->on)
			helpio_back();
		g->on = false;
		return HELPDESK_CONFIG;
	}
	if (i == ROW_QA) {
		if (!helpio_qa_ready()) {
			fprintf(stderr, "[helpdesk] no Q&A: %s\n",
				"the game did not load its Q&A files");
			return HELPDESK_STAY;
		}
		g->keyword = true;
		menu_list_reset(&S.list);
	} else if (i > 0 && i < NROWS) {
		helpio_pick_label(LABEL[i]);
	}
	return HELPDESK_STAY;
}

void key(ImDrawList *dl, int k, int at, ImVec2 fa, ImVec2 b, const char *t,
	 bool lit)
{
	float right = b.x - P(PAD) - (float)at * (P(KEY_W) + P(PAD));
	float y = fa.y + (P(FOOT_H) - P(KEY_H)) / 2;

	menu_list_body_key(&S.list, dl, k, -1, ImVec2(right - P(KEY_W), y),
			   ImVec2(right, y + P(KEY_H)), t, lit, false);
}

/* The body's title line, as the rows' title is drawn. */
float draw_title(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	mod_text(dl, true, P(15), ImVec2(a.x + P(PAD), a.y + P(13)),
		 b.x - a.x - 2 * P(PAD), WHITE, S.title);
	dl->AddLine(ImVec2(a.x, a.y + P(TITLE_H)),
		    ImVec2(b.x, a.y + P(TITLE_H)), RULE, P(1));
	return a.y + P(TITLE_H);
}

/* Wrapped text that scrolls by drag, between a and b. */
void draw_text(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *head,
	       const char *text)
{
	ImFont *f = mod_font(0);
	float w = b.x - a.x - 2 * P(PAD), hh = 0, th, scroll;

	if (head[0])
		hh = mod_font(1)->CalcTextSizeA(P(15), FLT_MAX, w, head).y +
		     P(10);
	th = f->CalcTextSizeA(P(14), FLT_MAX, w, text).y;
	scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
				     hh + th + 2 * P(PAD), false);
	dl->PushClipRect(a, b, true);
	if (head[0])
		dl->AddText(mod_font(1), P(15),
			    ImVec2(a.x + P(PAD), a.y + P(PAD) - scroll), WHITE,
			    head, NULL, w);
	dl->AddText(f, P(14), ImVec2(a.x + P(PAD), a.y + P(PAD) + hh - scroll),
		    INK, text, NULL, w);
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* The keyword screen: the game's line on how to search, then a field. */
void draw_keyword(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	Game *g = &S.g;
	ImVec2 fa(a.x, b.y - P(FOOT_H));
	float w = b.x - a.x - 2 * P(PAD), y;
	ImVec2 c, d;

	y = draw_title(dl, a, b) + P(PAD);
	dl->AddText(mod_font(0), P(14), ImVec2(a.x + P(PAD), y), INK, g->how,
		    NULL, w);
	y += mod_font(0)->CalcTextSizeA(P(14), FLT_MAX, w, g->how).y + P(PAD);
	c = ImVec2(a.x + P(PAD), y);
	d = ImVec2(b.x - P(PAD), y + P(FIELD_H));
	dl->AddRectFilled(c, d, IM_COL32(0, 0, 0, 120));
	dl->AddRect(c, d, g->typing ? WHITE : RULE, 0, 0, P(1));
	mod_text(dl, false, P(15), ImVec2(c.x + P(12), c.y + P(15)),
		 d.x - c.x - P(24), g->kw[0] ? WHITE : INK,
		 g->kw[0] ? g->kw : g->prompt);
	menu_list_body_spot(&S.list, K_FIELD, -1, c, d, -1);
	dl->AddLine(fa, ImVec2(b.x, fa.y), RULE, P(1));
	key(dl, K_OK, 0, fa, b, "OK", g->kw_raw[0] != 0);
	key(dl, K_CANCEL, 1, fa, b, g->cancel, false);
}

void draw_game(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	Game *g = &S.g;
	MenuListView v;
	bool first = g->step == HELPIO_MENU && !g->keyword;
	bool rows = first || g->step == HELPIO_FOUND;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = "";
	v.side = NULL;
	v.nside = 0;
	v.side_lit = -1;
	v.rows = first ? S.rows : rows ? g->rows : NULL;
	v.nrows = first ? NROWS : rows ? g->nrows : 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.body = !rows;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	if (rows)
		return;
	a = S.list.body_a;
	b = S.list.body_b;
	if (g->keyword || g->step == HELPIO_TYPING) {
		draw_keyword(dl, a, b);
		return;
	}
	a.y = draw_title(dl, a, b);
	if (g->step == HELPIO_ANSWER)
		draw_text(dl, a, b, g->title, g->answer);
}

int game_pointer(int id, int phase, float x, float y)
{
	Game *g = &S.g;
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return back();
	case MENU_TAP_CLOSE:
		stop_typing();
		return HELPDESK_CLOSE;
	case MENU_TAP_ROW:
		if (g->step == HELPIO_MENU && !g->keyword)
			return pick_first(i);
		helpio_pick(i);
		break;
	case MENU_TAP_BODY:
		if (i == K_FIELD && !g->typing) {
			g->typing = le_begin(g->kw_raw, HELPIO_KEYWORDS - 1);
		} else if (i == K_OK && g->kw_raw[0]) {
			stop_typing();
			/* the screen stays if the game would not search */
			if (helpio_search(g->kw_raw))
				g->keyword = false;
		} else if (i == K_CANCEL) {
			return back();
		}
		break;
	default:
		break;
	}
	return HELPDESK_STAY;
}

} // namespace

bool helpdesk_ready(void)
{
	char raw[NAME];

	return mods_game_string(CAT_HELPDESK, LABEL[0], raw, sizeof(raw)) != 0;
}

void helpdesk_open(void)
{
	/* Escape presses from before do not count */
	helpio_escape_key();
	helpio_mark();
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_HELP_DESK, S.title, sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", S.title);
	for (int i = 0; i < NROWS; ++i) {
		game_text(CAT_HELPDESK, LABEL[i], S.label[i], NAME);
		game_text(CAT_HELPDESK, LINE[i], S.help[i], HELP);
		S.rows[i] = MenuRow{ S.label[i], S.help[i], MENU_END_NAV,
				     false,	 0,	    NULL,
				     0 };
	}
}

void helpdesk_close(void)
{
	stop_typing();
	if (S.g.on)
		helpio_close();
	/* and the primer, mentor or help windows its rows opened */
	helpio_close_opened();
	S.g.on = false;
	S.rows[ROW_QA].grey = false;
	menu_list_reset(&S.list);
}

int helpdesk_frame(void)
{
	Game *g = &S.g;
	int was = g->step, k;

	if (!g->on) {
		if (!helpio_escape_key())
			return HELPDESK_STAY;
		fprintf(stderr, "[helpdesk] Escape on our rows\n");
		return HELPDESK_BACK;
	}
	g->step = helpio_step();
	if (g->step != was)
		fprintf(stderr, "[helpdesk] step %d -> %d\n", was, g->step);
	if (g->step != HELPIO_NONE) {
		g->seen = true;
	} else if (g->seen || --g->wait <= 0) {
		/* the game's window closed: our own rows again */
		stop_typing();
		g->on = false;
		menu_list_reset(&S.list);
		return HELPDESK_STAY;
	}
	if (g->typing) {
		char raw[HELPIO_KEYWORDS];

		k = le_poll(raw, sizeof(raw));
		if (k == LE_TYPING || k == LE_DONE) {
			memcpy(g->kw_raw, raw, sizeof(raw));
			utf8(g->kw_raw, g->kw, sizeof(g->kw));
		}
		if (k == LE_DONE || k == LE_CANCEL)
			g->typing = false;
	} else if (helpio_escape_key()) {
		/*
		 * lineedit takes Escape while typing. The game's window sees
		 * the key too and goes back by itself, so only our own
		 * screens and the fake window need it here.
		 */
		fprintf(stderr, "[helpdesk] Escape (step %d)\n", g->step);
		if ((g->keyword || helpio_fake()) && back() == HELPDESK_BACK)
			return HELPDESK_BACK;
	}
	if (g->step == HELPIO_MENU) {
		bool grey = !helpio_qa_ready();

		if (grey && !S.rows[ROW_QA].grey)
			fprintf(stderr, "[helpdesk] Q&A greyed: %s\n",
				"the game did not load its Q&A files");
		S.rows[ROW_QA].grey = grey;
	}
	if (g->step == HELPIO_MENU && g->want >= 0) {
		pick_first(g->want);
		g->want = -1;
	}
	if (g->step != was)
		menu_list_rows_top(&S.list);
	read_game();
	return HELPDESK_STAY;
}

bool helpdesk_escape(void)
{
	/*
	 * helpdesk_frame reads Escape from the keyboard, which an SDL
	 * Escape reaches too, so this one is only noted.
	 */
	fprintf(stderr, "[helpdesk] Escape from the sheet (window %s)\n",
		S.g.on ? "up" : "closed");
	return true;
}

void helpdesk_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	if (S.g.on) {
		draw_game(dl, a, b, pt);
		return;
	}

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = "";
	v.side = NULL;
	v.nside = 0;
	v.side_lit = -1;
	v.rows = S.rows;
	v.nrows = NROWS;
	v.side_tags = NULL;
	v.side_warn = 0;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
}

int helpdesk_pointer(int id, int phase, float x, float y)
{
	int i = -1, t;

	if (S.g.on)
		return game_pointer(id, phase, x, y);
	t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return HELPDESK_BACK;
	case MENU_TAP_CLOSE:
		return HELPDESK_CLOSE;
	case MENU_TAP_ROW:
		if (i == ROW_CONFIG)
			return HELPDESK_CONFIG;
		if (i >= 0 && i < NROWS && helpio_ready()) {
			start_game(i);
			break;
		}
		if (i >= 0 && i < NROWS &&
		    mods_main_menu_row(SOCIAL_PAGE, SOCIAL_HELP_DESK))
			return HELPDESK_CLOSE;
		break;
	default:
		break;
	}
	return HELPDESK_STAY;
}
