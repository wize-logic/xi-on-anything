/*
 * Journal: the game's Missions, Quests and Key Items windows as screens.
 * See journal.hpp. The logs come from journalio.c.
 *
 * Missions lists the game's 15 mission lists in its own order, under the
 * rows of its Missions window. A list shows what the game's list window
 * shows: "Current:" and its entry, then "Completed:" and its entries, or
 * the game's lines for none and for another nation's list. Lists of
 * expansions you do not have are left out, as the game's window skips
 * them. The group names are drawn as pictures in the game's window, so
 * they are written out here.
 *
 * Quests lists the game's 11 areas, named by the start of the game's
 * titles ("San d'Oria" of "San d'Oria: Current Quests"), and the Records
 * of Eminence rows of its Quests window. Those rows open the game's own
 * window: their lists are the game's to show. The figures under the
 * description are the ones the game's Quests window shows.
 *
 * Key Items lists the owned key items by the game's categories. Picking
 * one shows its description and marks it seen, as Examine's Yes does.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "journal.hpp"
#include "../svc/game.h"
#include "journalio.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The game's strings: cat 0xc (55653), 0xd (55652) and 9 (55648). */
enum {
	CAT_MENU = 0xc,
	CAT_TITLES = 0xd,
	CAT_ASK = 9,
	S_CURRENT_HEAD = 54, /* "Current:" */
	S_COMPLETED_HEAD = 55,
	S_NOT_ALLOWED = 56,
	S_NO_CURRENT = 57,
	S_NO_COMPLETED = 58,
	S_CURRENT = 59,
	S_COMPLETED = 60,
	S_ROE = 108,
	S_ROE_CURRENT = 109,
	S_ROE_LIST = 110,
	S_SPARKS = 120,
	S_ACCOLADES = 121,
	S_DEEDS = 122,
	S_DONE_COUNT = 130,
	S_VANABOUT = 520,
	S_PLAUDITS = 521,
	S_NO_KEY_ITEMS = 96, /* cat 9 */
	S_PREPARING = 97,
	S_WAIT = 98,
	S_NO_CURRENT_QUESTS = 99,
	S_NO_COMPLETED_QUESTS = 100,
	T_MISSIONS = 85, /* cat 0xd */
	T_QUESTS = 100,
	T_KEY_ITEMS = 59,
};

/* The mission lists' titles (cat 0xd), in the game's table order. */
const int MISSION_TITLES[JIO_MISSION_LISTS] = {
	21, 22, 23, 24, 131, 134, 135, 143, 144, 159, 183, 188, 152, 153, 154,
};

/* The rows of the game's Missions window (sprites in menu windowps). */
const struct {
	const char *name;
	int first, n;
} GROUPS[] = {
	{ "Nations", 0, 3 },	{ "Zilart", 3, 1 }, { "Promathia", 4, 1 },
	{ "Aht Urhgan", 5, 2 }, { "Altana", 7, 2 }, { "Adoulin", 9, 1 },
	{ "Add-ons", 10, 5 },
};

/* The quest areas' titles (cat 0xd): current, completed. */
const int QUEST_TITLES[JIO_QUEST_AREAS][2] = {
	{ 25, 31 },   { 26, 32 },   { 27, 33 },	  { 28, 34 },
	{ 29, 35 },   { 30, 36 },   { 136, 137 }, { 145, 146 },
	{ 156, 157 }, { 160, 161 }, { 163, 164 },
};

/* The Records of Eminence rows of the game's Quests window. */
enum { ROE_CURRENT = 100, ROE_LIST, ROE_VANABOUT };
/* The game's Quests window, main menu page 1 row 2 (hub.cpp). */
enum { QUESTS_PAGE = 1, QUESTS_ROW = 2 };

enum { NSIDE = 48, NLINES = 1024, NITEMS = 1536, NCATS = 16, TEXT = 96 };

/* points */
const float PAD = 14, SIDE_W = 170, INFO_W = 250, HEAD_H = 30, ROW_H = 44,
	    SEG_H = 40, GAP = 6, INDENT = 12, DOT = 7, STAT_H = 22;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    GREY = IM_COL32(119, 119, 119, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    DOT_CURRENT = IM_COL32(232, 160, 200, 255),
	    DOT_DONE = IM_COL32(154, 154, 154, 255),
	    DOT_KEY = IM_COL32(184, 208, 96, 255);

/* Body spot ids: kind * 10000 + a number. */
enum { B_SIDE = 1, B_ROW, B_SEG };

/* A row on the left: a head, or a list to pick. */
struct Side {
	bool head, grey;
	int key; /* the list, area, category or ROE_* */
	char text[TEXT];
	char tag[16];
};

enum LineKind { L_HEAD, L_NOTE, L_CURRENT, L_DONE, L_KEY };

/* A line in the middle. */
struct Line {
	int kind, entry, indent;
	char text[TEXT];
};

struct Item {
	int id, cat;
	bool seen;
	char name[TEXT];
};

struct St {
	int page;
	MenuList list;
	Side side[NSIDE];
	int nside, pick; /* pick: the key of the side row shown */
	Line line[NLINES];
	int nline, sel; /* sel: the line picked, or -1 */
	bool done; /* Quests: the Completed list */
	char crumb[160], dtitle[TEXT], desc[4096];
	struct jio_totals tot;
	bool has_tot;
	int ready_wait; /* frames until the next look at the log */
	bool log_ready;
	Item item[NITEMS];
	int nitem;
	char cat[NCATS][TEXT];
	int ncat;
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
	char raw[512];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void utf8(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw && raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

Side *add_side(bool head, int key, const char *text)
{
	Side *s;

	if (S.nside >= NSIDE)
		return NULL;
	s = &S.side[S.nside++];
	memset(s, 0, sizeof(*s));
	s->head = head;
	s->key = key;
	snprintf(s->text, sizeof(s->text), "%s", text);
	return s;
}

Line *add_line(int kind, int entry, int indent, const char *text)
{
	Line *l;

	if (S.nline >= NLINES)
		return NULL;
	l = &S.line[S.nline++];
	l->kind = kind;
	l->entry = entry;
	l->indent = indent;
	snprintf(l->text, sizeof(l->text), "%s", text);
	return l;
}

void add_game_line(int kind, int cat, int id)
{
	char t[TEXT];

	game_text(cat, id, t, sizeof(t));
	add_line(kind, -1, 0, t);
}

/* --- missions ------------------------------------------------------------ */

void mission_side(void)
{
	char t[TEXT];

	for (unsigned int g = 0; g < SDL_arraysize(GROUPS); ++g) {
		bool any = false;

		for (int i = 0; i < GROUPS[g].n; ++i) {
			int list = GROUPS[g].first + i;

			if (!jio_mission_shown(list))
				continue;
			if (!any)
				add_side(true, -1, GROUPS[g].name);
			any = true;
			game_text(CAT_TITLES, MISSION_TITLES[list], t,
				  sizeof(t));
			add_side(false, list, t);
		}
	}
}

/*
 * The game draws titles that start with '_' without them, indented by
 * their count, except the current entry's.
 */
void mission_line(int kind, int list, int entry)
{
	char raw[256], t[TEXT];
	int n = 0;

	jio_mission_title(list, entry, raw, sizeof(raw));
	while (raw[n] == '_')
		++n;
	utf8(raw + n, t, sizeof(t));
	add_line(kind, entry, kind == L_CURRENT ? 0 : n, t);
}

void mission_lines(void)
{
	int list = S.pick, cur = jio_mission_current(list), done = 0;

	add_game_line(L_HEAD, CAT_MENU, S_CURRENT_HEAD);
	if (cur >= 0)
		mission_line(L_CURRENT, list, cur);
	else
		add_game_line(L_NOTE, CAT_MENU,
			      cur == JIO_NOT_ALLOWED ? S_NOT_ALLOWED :
						       S_NO_CURRENT);
	add_game_line(L_HEAD, CAT_MENU, S_COMPLETED_HEAD);
	for (int i = 0, n = jio_mission_count(list); i < n; ++i)
		if (jio_mission_done(list, i)) {
			mission_line(L_DONE, list, i);
			++done;
		}
	if (!done)
		add_game_line(L_NOTE, CAT_MENU, S_NO_COMPLETED);
}

/* --- quests -------------------------------------------------------------- */

void quest_side(void)
{
	char t[TEXT], *colon;

	for (int a = 0; a < JIO_QUEST_AREAS; ++a) {
		game_text(CAT_TITLES, QUEST_TITLES[a][0], t, sizeof(t));
		colon = strchr(t, ':');
		if (colon)
			*colon = 0;
		add_side(false, a, t);
	}
	game_text(CAT_MENU, S_ROE, t, sizeof(t));
	add_side(true, -1, t);
	game_text(CAT_MENU, S_ROE_CURRENT, t, sizeof(t));
	add_side(false, ROE_CURRENT, t);
	game_text(CAT_MENU, S_ROE_LIST, t, sizeof(t));
	add_side(false, ROE_LIST, t);
	game_text(CAT_MENU, S_VANABOUT, t, sizeof(t));
	add_side(false, ROE_VANABOUT, t);
}

/* The figures, and the Records of Eminence rows that follow them. */
void quest_totals(void)
{
	S.has_tot = jio_totals(&S.tot) != 0;
	for (int i = 0; i < S.nside; ++i) {
		Side *s = &S.side[i];

		if (s->key == ROE_CURRENT && S.has_tot)
			snprintf(s->tag, sizeof(s->tag), "%d/%d", S.tot.roe_now,
				 S.tot.roe_max);
		if (s->key == ROE_VANABOUT)
			s->grey = !S.tot.vanabout;
	}
}

void quest_lines(void)
{
	int a = S.pick, n = 0;
	char raw[256], t[TEXT];

	game_text(CAT_TITLES, QUEST_TITLES[a][S.done], t, sizeof(t));
	add_line(L_HEAD, -1, 0, t);
	if (!S.log_ready) {
		add_game_line(L_NOTE, CAT_ASK, S_PREPARING);
		add_game_line(L_NOTE, CAT_ASK, S_WAIT);
		return;
	}
	for (int i = 0, c = jio_quest_count(a); i < c; ++i) {
		if (!(S.done ? jio_quest_done(a, i) : jio_quest_current(a, i)))
			continue;
		jio_quest_title(a, i, raw, sizeof(raw));
		/* '+' marks a quest that can be done again */
		utf8(raw[0] == '+' ? raw + 1 : raw, t, sizeof(t));
		add_line(S.done ? L_DONE : L_CURRENT, i, 0, t);
		++n;
	}
	if (!n)
		add_game_line(L_NOTE, CAT_ASK,
			      S.done ? S_NO_COMPLETED_QUESTS :
				       S_NO_CURRENT_QUESTS);
}

/* --- key items ----------------------------------------------------------- */

/*
 * The game's list closes each category with a "-Name" entry. Entries
 * without a name and id 0 (the file's first) are not key items.
 */
void read_key_items(void)
{
	char raw[256];
	int id;

	S.nitem = 0;
	S.ncat = 0;
	for (int i = 0, n = jio_ki_count(); i < n; ++i) {
		if (jio_ki_entry(i, &id, raw, sizeof(raw))) {
			if (S.ncat < NCATS)
				utf8(raw + 1, S.cat[S.ncat++], TEXT);
			continue;
		}
		if (id <= 0 || !raw[0] || !jio_ki_owned(id) ||
		    S.nitem >= NITEMS)
			continue;
		S.item[S.nitem].id = id;
		S.item[S.nitem].cat = S.ncat;
		S.item[S.nitem].seen = jio_ki_seen(id) != 0;
		utf8(raw, S.item[S.nitem].name, TEXT);
		++S.nitem;
	}
}

void key_side(void)
{
	for (int c = 0; c < S.ncat; ++c)
		add_side(false, c, S.cat[c]);
}

/* An empty category gets the game's line for no key items. */
void key_lines(void)
{
	for (int i = 0; i < S.nitem; ++i)
		if (S.item[i].cat == S.pick)
			add_line(L_KEY, i, 0, S.item[i].name);
	if (!S.nline)
		add_game_line(L_NOTE, CAT_ASK, S_NO_KEY_ITEMS);
}

/* --- the page ------------------------------------------------------------ */

void fill_lines(void)
{
	S.nline = 0;
	if (S.page == JOURNAL_MISSIONS && S.pick >= 0)
		mission_lines();
	else if (S.page == JOURNAL_QUESTS && S.pick >= 0)
		quest_lines();
	else if (S.page == JOURNAL_KEY_ITEMS)
		key_lines();
}

void fill_side(void)
{
	S.nside = 0;
	if (S.page == JOURNAL_MISSIONS)
		mission_side();
	else if (S.page == JOURNAL_QUESTS)
		quest_side();
	else
		key_side();
}

void clear_info(void)
{
	S.sel = -1;
	S.dtitle[0] = 0;
	S.desc[0] = 0;
}

void pick_side(int key)
{
	S.pick = key;
	clear_info();
	fill_lines();
	menu_list_rows_top(&S.list);
	/* a mission list opens on its current entry */
	for (int i = 0; S.page == JOURNAL_MISSIONS && i < S.nline; ++i)
		if (S.line[i].kind == L_CURRENT) {
			S.sel = i;
			break;
		}
}

void read_desc(void)
{
	static char raw[4096];
	const Line *l = S.sel >= 0 && S.sel < S.nline ? &S.line[S.sel] : NULL;

	S.dtitle[0] = 0;
	S.desc[0] = 0;
	if (!l || l->entry < 0)
		return;
	snprintf(S.dtitle, sizeof(S.dtitle), "%s", l->text);
	raw[0] = 0;
	if (S.page == JOURNAL_MISSIONS) {
		jio_mission_text(S.pick, l->entry, raw, sizeof(raw));
	} else if (S.page == JOURNAL_QUESTS) {
		jio_quest_text(S.pick, l->entry, raw, sizeof(raw));
	} else {
		const char *d = res_string("keyitems.descriptions",
					   (uint32_t)S.item[l->entry].id,
					   RES_LANG_DEFAULT);

		snprintf(raw, sizeof(raw), "%s", d ? d : "");
	}
	utf8(raw, S.desc, sizeof(S.desc));
}

void pick_line(int i)
{
	Item *it;

	if (i < 0 || i >= S.nline || S.line[i].entry < 0)
		return;
	S.sel = i;
	read_desc();
	if (S.page != JOURNAL_KEY_ITEMS)
		return;
	it = &S.item[S.line[i].entry];
	if (!it->seen && jio_ki_examine(it->id))
		it->seen = true;
}

/* The first row to show: your nation's missions, your nation's quests. */
int first_pick(void)
{
	int nation = jio_nation();

	if (S.page == JOURNAL_KEY_ITEMS) {
		for (int c = 0; c < S.ncat; ++c)
			for (int i = 0; i < S.nitem; ++i)
				if (S.item[i].cat == c)
					return c;
		return S.ncat ? 0 : -1;
	}
	for (int i = 0; i < S.nside; ++i)
		if (!S.side[i].head && S.side[i].key == nation)
			return nation;
	for (int i = 0; i < S.nside; ++i)
		if (!S.side[i].head)
			return S.side[i].key;
	return -1;
}

/* --- drawing ------------------------------------------------------------- */

void draw_side(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y, content = 0, scroll;

	for (int i = 0; i < S.nside; ++i)
		content += P(S.side[i].head ? HEAD_H : ROW_H);
	scroll = menu_list_body_area(&S.list, MENU_AREA_SIDE, a, b, content,
				     false);
	dl->PushClipRect(a, b, true);
	y = a.y - scroll;
	for (int i = 0; i < S.nside; ++i) {
		const Side *s = &S.side[i];
		float h = P(s->head ? HEAD_H : ROW_H), tw = 0;
		ImVec2 ra(a.x, y), rb(b.x, y + h);
		bool lit = !s->head && s->key == S.pick;

		y += h;
		if (s->head) {
			menu_list_caps(
				&S.list, dl,
				ImVec2(ra.x + P(PAD), rb.y - text_h(11) - P(6)),
				b.x - a.x - 2 * P(PAD), DIM, s->text, false);
			continue;
		}
		if (lit ||
		    menu_list_body_pressed(&S.list, B_SIDE * 10000 + i, -1))
			dl->AddRectFilled(ra, rb, lit ? LIT : MOD_KEY_BG_DOWN);
		if (s->tag[0]) {
			tw = mod_font(1)
				     ->CalcTextSizeA(P(11), FLT_MAX, 0, s->tag)
				     .x;
			mod_text(dl, true, P(11),
				 ImVec2(rb.x - P(PAD) - tw,
					ra.y + (h - text_h(11)) / 2),
				 tw + P(2), DIM, s->tag);
			tw += P(6);
		}
		mod_text(dl, lit, P(13),
			 ImVec2(ra.x + P(PAD), ra.y + (h - text_h(13)) / 2),
			 b.x - a.x - 2 * P(PAD) - tw,
			 s->grey ? GREY :
			 lit	 ? WHITE :
				   INK,
			 s->text);
		menu_list_body_spot(&S.list, B_SIDE * 10000 + i, -1, ra, rb,
				    MENU_AREA_SIDE);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_SIDE);
}

/* Quests: the game's Current and Completed. */
float draw_segment(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	char t[2][32];
	float x = a.x + P(PAD), y = a.y + P(8), w = P(110);

	game_text(CAT_MENU, S_CURRENT, t[0], sizeof(t[0]));
	game_text(CAT_MENU, S_COMPLETED, t[1], sizeof(t[1]));
	for (int i = 0; i < 2; ++i)
		menu_list_body_key(&S.list, dl, B_SEG * 10000 + i, -1,
				   ImVec2(x + (float)i * (w + P(GAP)), y),
				   ImVec2(x + (float)i * (w + P(GAP)) + w,
					  y + P(SEG_H)),
				   t[i], S.done == (i == 1), false);
	y += P(SEG_H) + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

ImU32 dot_col(int kind)
{
	return kind == L_CURRENT ? DOT_CURRENT :
	       kind == L_DONE	 ? DOT_DONE :
				   DOT_KEY;
}

void draw_lines(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y, content = 0, scroll;

	for (int i = 0; i < S.nline; ++i)
		content += P(S.line[i].kind == L_HEAD ? HEAD_H : ROW_H);
	scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b, content,
				     false);
	dl->PushClipRect(a, b, true);
	y = a.y - scroll;
	for (int i = 0; i < S.nline; ++i) {
		const Line *l = &S.line[i];
		float h = P(l->kind == L_HEAD ? HEAD_H : ROW_H);
		float x = a.x + P(PAD) + (float)l->indent * P(INDENT);
		ImVec2 ra(a.x, y), rb(b.x, y + h);
		bool lit = i == S.sel, seen;

		y += h;
		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (l->kind == L_HEAD) {
			menu_list_caps(&S.list, dl,
				       ImVec2(x, rb.y - text_h(11) - P(6)),
				       b.x - x - P(PAD), DIM, l->text, false);
			continue;
		}
		if (l->kind == L_NOTE) {
			mod_text(dl, false, P(13),
				 ImVec2(x, ra.y + (h - text_h(13)) / 2),
				 b.x - x - P(PAD), GREY, l->text);
			continue;
		}
		if (lit ||
		    menu_list_body_pressed(&S.list, B_ROW * 10000 + i, -1))
			dl->AddRectFilled(ra, rb, lit ? LIT : MOD_KEY_BG_DOWN);
		dl->AddLine(ImVec2(a.x, rb.y), ImVec2(b.x, rb.y), ROW_LINE,
			    P(1));
		/* a key item's dot is its unseen mark, as the game's list */
		seen = l->kind == L_KEY && S.item[l->entry].seen;
		if (!seen)
			dl->AddCircleFilled(ImVec2(x + P(DOT) / 2,
						   (ra.y + rb.y) / 2),
					    P(DOT) / 2, dot_col(l->kind));
		mod_text(dl, lit, P(13),
			 ImVec2(x + P(DOT) + P(10),
				ra.y + (h - text_h(13)) / 2),
			 b.x - x - P(DOT) - P(10) - P(PAD), lit ? WHITE : INK,
			 l->text);
		menu_list_body_spot(&S.list, B_ROW * 10000 + i, -1, ra, rb,
				    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* Quests: the figures under the game's Quests window. */
float draw_stats(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int LABELS[] = { S_PLAUDITS, S_SPARKS, S_ACCOLADES,
				      S_DEEDS, S_DONE_COUNT };
	uint32_t v[] = { S.tot.plaudits, S.tot.sparks, S.tot.accolades,
			 S.tot.deeds, S.tot.completed };
	float y = b.y - P(PAD) - (float)SDL_arraysize(LABELS) * P(STAT_H);
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD);
	char t[64], n[16];

	if (!S.has_tot)
		return b.y;
	dl->AddLine(ImVec2(a.x, y - P(8)), ImVec2(b.x, y - P(8)), LINE, P(1));
	for (unsigned int i = 0; i < SDL_arraysize(LABELS); ++i) {
		float nw;

		game_text(CAT_MENU, LABELS[i], t, sizeof(t));
		snprintf(n, sizeof(n), "%u", v[i]);
		nw = mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, n).x;
		mod_text(dl, false, P(12), ImVec2(x, y), w - nw - P(8), DIM, t);
		mod_text(dl, true, P(12), ImVec2(x + w - nw, y), nw + P(2),
			 WHITE, n);
		y += P(STAT_H);
	}
	return b.y - P(PAD) - (float)SDL_arraysize(LABELS) * P(STAT_H) - P(16);
}

void draw_info(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD), y, th, scroll;
	ImVec2 ta;

	if (S.page == JOURNAL_QUESTS)
		b.y = draw_stats(dl, a, b);
	if (!S.dtitle[0])
		return;
	th = mod_font(0)->CalcTextSizeA(P(13), FLT_MAX, w, S.desc).y;
	ta = ImVec2(a.x, a.y + P(PAD));
	y = ta.y;
	mod_text(dl, true, P(15), ImVec2(x, y), w, WHITE, S.dtitle);
	y += text_h(15) + P(10);
	scroll = menu_list_body_area(&S.list, MENU_AREA_BODY2, ImVec2(a.x, y),
				     b, th + P(PAD), false);
	dl->PushClipRect(ImVec2(a.x, y), b, true);
	dl->AddText(mod_font(0), P(13), ImVec2(x, y - scroll), INK, S.desc,
		    NULL, w);
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_BODY2);
}

int title_id(void)
{
	return S.page == JOURNAL_MISSIONS ? T_MISSIONS :
	       S.page == JOURNAL_QUESTS	  ? T_QUESTS :
					    T_KEY_ITEMS;
}

/* A Records of Eminence row: the game's Quests window, over the sheet. */
int roe_row(int key)
{
	const Side *s = NULL;

	for (int i = 0; i < S.nside; ++i)
		if (S.side[i].key == key)
			s = &S.side[i];
	if (!s || s->grey)
		return JOURNAL_STAY;
	return mods_main_menu_row(QUESTS_PAGE, QUESTS_ROW) ? JOURNAL_CLOSE :
							     JOURNAL_STAY;
}

} // namespace

bool journal_ready(int page)
{
	if (!xi_game_char())
		return false;
	switch (page) {
	case JOURNAL_MISSIONS:
		return jio_mission_count(0) > 0;
	case JOURNAL_QUESTS:
		return jio_quest_count(0) > 0;
	case JOURNAL_KEY_ITEMS:
		return jio_ki_count() > 0;
	default:
		return false;
	}
}

void journal_open(int page)
{
	char t[TEXT];

	S.page = page;
	S.done = false;
	S.ready_wait = 0;
	S.log_ready = jio_log_ready() != 0;
	menu_list_reset(&S.list);
	if (page == JOURNAL_KEY_ITEMS)
		read_key_items();
	fill_side();
	if (page == JOURNAL_QUESTS)
		quest_totals();
	game_text(CAT_TITLES, title_id(), t, sizeof(t));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / %s", t);
	pick_side(first_pick());
	read_desc();
}

void journal_close(void)
{
	clear_info();
	menu_list_reset(&S.list);
}

/* The logs change rarely: a look twice a second keeps the page current. */
void journal_frame(void)
{
	bool was = S.log_ready;

	if (--S.ready_wait > 0)
		return;
	S.ready_wait = 30;
	S.log_ready = jio_log_ready() != 0;
	if (S.page == JOURNAL_QUESTS) {
		quest_totals();
		if (S.log_ready != was) {
			fill_lines();
			clear_info();
		}
	}
	if (S.page == JOURNAL_KEY_ITEMS)
		for (int i = 0; i < S.nitem; ++i)
			S.item[i].seen = jio_ki_seen(S.item[i].id) != 0;
}

void journal_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float sx, ix, my;

	v.crumb = S.crumb;
	v.title = S.crumb;
	v.side_title = "";
	v.side = NULL;
	v.nside = 0;
	v.side_lit = -1;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	sx = a.x + SDL_min(P(SIDE_W), (b.x - a.x) * 0.28f);
	ix = b.x - SDL_min(P(INFO_W), (b.x - a.x) * 0.36f);
	dl->AddLine(ImVec2(sx, a.y), ImVec2(sx, b.y), LINE, P(1));
	dl->AddLine(ImVec2(ix, a.y), ImVec2(ix, b.y), LINE, P(1));
	draw_side(dl, a, ImVec2(sx, b.y));
	my = a.y;
	if (S.page == JOURNAL_QUESTS && S.pick >= 0 && S.pick < JIO_QUEST_AREAS)
		my = draw_segment(dl, ImVec2(sx + P(1), a.y), ImVec2(ix, b.y));
	draw_lines(dl, ImVec2(sx + P(1), my), ImVec2(ix, b.y));
	draw_info(dl, ImVec2(ix + P(1), a.y), b);
}

int journal_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return JOURNAL_BACK;
	case MENU_TAP_CLOSE:
		return JOURNAL_CLOSE;
	case MENU_TAP_BODY:
		break;
	default:
		return JOURNAL_STAY;
	}
	if (i / 10000 == B_SIDE && i % 10000 < S.nside) {
		const Side *s = &S.side[i % 10000];

		if (s->head)
			return JOURNAL_STAY;
		if (S.page == JOURNAL_QUESTS && s->key >= ROE_CURRENT)
			return roe_row(s->key);
		pick_side(s->key);
		read_desc();
	} else if (i / 10000 == B_ROW) {
		pick_line(i % 10000);
	} else if (i / 10000 == B_SEG) {
		S.done = i % 10000 == 1;
		pick_side(S.pick);
	}
	return JOURNAL_STAY;
}
