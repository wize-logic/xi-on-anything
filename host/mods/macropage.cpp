/*
 * Macros: the current set's twenty macros as a grid. See macropage.hpp.
 * The macros come from and go back through macroio.c.
 *
 * Pick a macro to see its lines. Copy, Paste and Delete work on the whole
 * macro; Edit lists its six lines, where Copy Line, Paste Line and Delete
 * Line work as the game's line options do. The set keys change the set as
 * the game's set keys do. Edit Equip. Set shows eqsetpage.cpp's screen,
 * or opens the game's own where the build cannot write sets.
 *
 * In Edit, a tap on a line, or on the name bar, opens the game's input
 * line with that text (lineedit.c). Enter writes it as the game's editor
 * does, Escape leaves it as it was.
 *
 * The keys wait for the game's macro windows to be closed, and are dim
 * until then. "Edit Macro" and "Edit Equip. Set" are pictures in
 * the game's window, written out here. The other key words are ours.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "eqsetpage.hpp"
#include "lineedit.h"
#include "macroio.h"
#include "macropage.hpp"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* The game's strings: cat 0xe (55651, help lines). */
enum {
	CAT_HELP = 0xe,
	H_EDIT_MACRO = 829,
	H_COPY_LINE = 660,
	H_PASTE_LINE = 320,
	H_DELETE_LINE = 319,
};

/* The Macro Palette window's rows (windowps:698, 699). */
const char *const MODES[] = { "Edit Macro", "Edit Equip. Set" };
const char *const MACRO_KEYS[] = { "Copy", "Paste", "Delete", "Edit" };
const char *const LINE_KEYS[] = { "Copy Line", "Paste Line", "Delete Line",
				  "Done" };

enum { TEXT = 96, HELP = 320 };

/* Body spot ids: kind * 10000 + a number. */
enum { B_SEG = 1, B_SET, B_CELL, B_LINE, B_KEY, B_NAME };
/* What is being typed: a line, the name, or nothing. */
enum { TYPE_NONE = -1, TYPE_NAME = MCIO_LINES };
enum { K_COPY, K_PASTE, K_DELETE, K_EDIT };
enum { SET_LESS, SET_MORE };

/* points */
const float PAD = 14, SEG_H = 40, GAP = 6, KEY_H = 44, CELL_H = 44, LINE_H = 40,
	    HELP_H = 52;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    GREY = IM_COL32(85, 85, 85, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

enum { MODE_MACRO, MODE_EQSET };

struct St {
	MenuList list;
	int mode;
	struct mcio_macro m[MCIO_MACROS];
	char names[MCIO_MACROS][TEXT];
	int book, set, sel, line;
	bool editing, editable;
	struct mcio_macro clip;
	bool have_clip;
	char clip_line[MCIO_LINE];
	bool have_line;
	int wait;
	int typing; /* TYPE_NONE, a line, or TYPE_NAME */
	char typed[MCIO_LINE]; /* game text */
	char crumb[64], title[64], help[4][HELP];
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void game_text(int id, char *out, size_t n)
{
	char raw[512];

	out[0] = 0;
	if (mods_game_string(CAT_HELP, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void utf8(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

/* "Ctrl 1" .. "Alt 0", as the palettes name the keys. */
void key_name(int n, char *out, size_t cap)
{
	snprintf(out, cap, "%s %d", n < 10 ? "Ctrl" : "Alt", (n + 1) % 10);
}

void read_all(void)
{
	if (!mcio_where(&S.book, &S.set))
		S.book = S.set = 0;
	for (int n = 0; n < MCIO_MACROS; ++n) {
		mcio_read(n, &S.m[n]);
		utf8(S.m[n].name, S.names[n], sizeof(S.names[n]));
	}
	S.editable = mcio_editable() != 0;
	snprintf(S.title, sizeof(S.title), "Book %d, Set %d", S.book + 1,
		 S.set + 1);
}

void stop_typing(void)
{
	if (S.typing != TYPE_NONE)
		le_end();
	S.typing = TYPE_NONE;
}

/* Opens the input line with line k's text, or the name's. */
void start_typing(int k)
{
	const struct mcio_macro *m = &S.m[S.sel];

	if (!S.editable || le_active())
		return;
	if (le_begin(k == TYPE_NAME ? m->name : m->lines[k],
		     k == TYPE_NAME ? MCIO_NAME - 1 : MCIO_LINE - 1)) {
		S.typing = k;
		snprintf(S.typed, sizeof(S.typed), "%s",
			 k == TYPE_NAME ? m->name : m->lines[k]);
	}
}

/* Writes macro m in the picked slot, then reads back what the game has. */
void put(const struct mcio_macro *m)
{
	if (S.sel >= 0 && mcio_write(S.sel, m))
		read_all();
}

/* Enter writes the typed text in its line or the name; Escape drops it. */
void poll_typing(void)
{
	struct mcio_macro m;
	char t[MCIO_LINE];
	int r, k = S.typing;

	if (k == TYPE_NONE)
		return;
	r = le_poll(t, sizeof(t));
	if (r == LE_TYPING) {
		snprintf(S.typed, sizeof(S.typed), "%s", t);
		return;
	}
	S.typing = TYPE_NONE;
	if (r != LE_DONE || S.sel < 0)
		return;
	m = S.m[S.sel];
	if (k == TYPE_NAME)
		snprintf(m.name, sizeof(m.name), "%s", t);
	else
		snprintf(m.lines[k], sizeof(m.lines[k]), "%s", t);
	put(&m);
}

/* --- drawing ------------------------------------------------------------- */

float draw_head(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = a.x + P(PAD), y = a.y + P(8), w = P(150), sw = P(44);
	float rx = b.x - P(PAD) - 2 * sw - P(GAP) - P(110);

	for (int i = 0; i < 2; ++i)
		menu_list_body_key(&S.list, dl, B_SEG * 10000 + i, -1,
				   ImVec2(x + (float)i * (w + P(GAP)), y),
				   ImVec2(x + (float)i * (w + P(GAP)) + w,
					  y + P(SEG_H)),
				   MODES[i], i == S.mode, false);
	if (S.mode == MODE_EQSET) {
		y += P(SEG_H) + P(8);
		dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
		return y;
	}
	/* the set keys, as the game's Ctrl+Up and Down */
	menu_list_body_key(&S.list, dl, B_SET * 10000 + SET_LESS, -1,
			   ImVec2(rx, y), ImVec2(rx + sw, y + P(SEG_H)), "<",
			   false, !S.editable || S.set == 0);
	mod_text(dl, true, P(13),
		 ImVec2(rx + sw + P(GAP) + P(8),
			y + (P(SEG_H) - text_h(13)) / 2),
		 P(110) - P(16), WHITE, S.title);
	menu_list_body_key(&S.list, dl, B_SET * 10000 + SET_MORE, -1,
			   ImVec2(rx + sw + P(110) + 2 * P(GAP), y),
			   ImVec2(rx + 2 * sw + P(110) + 2 * P(GAP),
				  y + P(SEG_H)),
			   ">", false, !S.editable || S.set == MCIO_SETS - 1);
	y += P(SEG_H) + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

/* In Edit, the bar names the macro and a tap on it types the name. */
void draw_name(ImDrawList *dl, ImVec2 a, float w)
{
	char key[16], name[TEXT], t[HELP];
	bool on = S.typing == TYPE_NAME;
	ImVec2 na(a.x + P(PAD), a.y + P(6)),
		nb(a.x + w - P(PAD), a.y + P(HELP_H) - P(6));

	key_name(S.sel, key, sizeof(key));
	utf8(on ? S.typed : S.m[S.sel].name, name, sizeof(name));
	snprintf(t, sizeof(t), "%s  %s", key, name);
	dl->AddRectFilled(na, nb,
			  menu_list_body_pressed(&S.list, B_NAME * 10000, -1) ?
				  MOD_KEY_BG_DOWN :
			  on ? LIT :
			       CELL_BG);
	dl->AddRect(na, nb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
	mod_text(dl, false, P(13),
		 ImVec2(na.x + P(8), na.y + (nb.y - na.y - text_h(13)) / 2),
		 nb.x - na.x - P(16), WHITE, t);
	menu_list_body_spot(&S.list, B_NAME * 10000, -1, na, nb, -1);
}

void draw_help(ImDrawList *dl, ImVec2 a, float w)
{
	char key[16], t[HELP], first[TEXT];
	const char *help = S.help[0];

	if (S.editing && S.sel >= 0) {
		draw_name(dl, a, w);
		return;
	}
	if (S.sel >= 0) {
		key_name(S.sel, key, sizeof(key));
		utf8(S.m[S.sel].lines[0], first, sizeof(first));
		snprintf(t, sizeof(t), "%s  %s%s%s", key,
			 S.names[S.sel][0] ? S.names[S.sel] : "",
			 first[0] ? "  " : "", first);
		help = t;
	}
	dl->AddText(mod_font(0), P(13),
		    ImVec2(a.x + P(PAD), a.y + (P(HELP_H) - text_h(13)) / 2),
		    INK, help, NULL, w - 2 * P(PAD));
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD), cw = (w - 4 * P(GAP)) / 5;
	char key[16];

	for (int n = 0; n < MCIO_MACROS; ++n) {
		ImVec2 ca(a.x + P(PAD) + (float)(n % 5) * (cw + P(GAP)),
			  a.y + P(PAD) + (float)(n / 5) * (P(CELL_H) + P(GAP)));
		ImVec2 cb(ca.x + cw, ca.y + P(CELL_H));
		int spot = B_CELL * 10000 + n;
		bool on = n == S.sel;

		dl->AddRectFilled(ca, cb,
				  menu_list_body_pressed(&S.list, spot, -1) ?
					  MOD_KEY_BG_DOWN :
				  on ? LIT :
				       CELL_BG);
		dl->AddRect(ca, cb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
		key_name(n, key, sizeof(key));
		mod_text(dl, true, P(10), ImVec2(ca.x + P(6), ca.y + P(5)),
			 cw - P(12), DIM, key);
		mod_text(dl, false, P(13),
			 ImVec2(ca.x + P(6), cb.y - text_h(13) - P(5)),
			 cw - P(12), S.names[n][0] ? WHITE : GREY, S.names[n]);
		menu_list_body_spot(&S.list, spot, -1, ca, cb, -1);
	}
}

void draw_lines(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x - 2 * P(PAD);
	char t[TEXT], n[4];

	for (int k = 0; k < MCIO_LINES; ++k) {
		ImVec2 la(a.x + P(PAD), a.y + P(PAD) + (float)k * P(LINE_H));
		ImVec2 lb(la.x + w, la.y + P(LINE_H) - P(2));
		int spot = B_LINE * 10000 + k;
		bool on = k == S.line, typing = k == S.typing;

		dl->AddRectFilled(la, lb,
				  menu_list_body_pressed(&S.list, spot, -1) ?
					  MOD_KEY_BG_DOWN :
				  on ? LIT :
				       CELL_BG);
		dl->AddRect(la, lb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
		snprintf(n, sizeof(n), "%d", k + 1);
		mod_text(dl, true, P(11),
			 ImVec2(la.x + P(8),
				la.y + (P(LINE_H) - text_h(11)) / 2),
			 P(20), DIM, n);
		utf8(typing ? S.typed : S.m[S.sel].lines[k], t, sizeof(t));
		mod_text(dl, false, P(13),
			 ImVec2(la.x + P(32),
				la.y + (P(LINE_H) - text_h(13)) / 2),
			 w - P(40), t[0] ? WHITE : GREY, t);
		menu_list_body_spot(&S.list, spot, -1, la, lb, -1);
	}
	/* the game's help for the three line keys */
	for (int i = 0; i < 3; ++i)
		dl->AddText(mod_font(0), P(12),
			    ImVec2(a.x + P(PAD),
				   a.y + 2 * P(PAD) +
					   (float)MCIO_LINES * P(LINE_H) +
					   (float)i * (text_h(12) + P(4))),
			    DIM, S.help[1 + i], NULL, w);
}

void draw_keys(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const char *const *t = S.editing ? LINE_KEYS : MACRO_KEYS;
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD);
	float kw = (w - 3 * P(GAP)) / 4, y = b.y - P(PAD) - P(KEY_H);
	bool on[4];

	if (S.editing) {
		on[0] = S.editable && S.line >= 0;
		on[1] = S.editable && S.line >= 0 && S.have_line;
		on[2] = S.editable && S.line >= 0;
		on[3] = true;
	} else {
		on[0] = S.editable && S.sel >= 0;
		on[1] = S.editable && S.sel >= 0 && S.have_clip;
		on[2] = S.editable && S.sel >= 0;
		on[3] = S.editable && S.sel >= 0;
	}
	for (int i = 0; i < 4; ++i)
		menu_list_body_key(&S.list, dl, B_KEY * 10000 + i, -1,
				   ImVec2(x + (float)i * (kw + P(GAP)), y),
				   ImVec2(x + (float)i * (kw + P(GAP)) + kw,
					  y + P(KEY_H)),
				   t[i], i == 3 && on[i], !on[i]);
}

void press_key(int k)
{
	struct mcio_macro m;

	/* a game macro window is open: every key but Done waits for it */
	if (S.sel < 0 || (!S.editable && !(S.editing && k == 3)))
		return;
	m = S.m[S.sel];
	if (!S.editing) {
		switch (k) {
		case K_COPY:
			S.clip = m;
			S.have_clip = true;
			break;
		case K_PASTE:
			if (S.have_clip)
				put(&S.clip);
			break;
		case K_DELETE:
			memset(&m, 0, sizeof(m));
			put(&m);
			break;
		case K_EDIT:
			S.editing = true;
			S.line = -1;
			break;
		default:
			break;
		}
		return;
	}
	if (k == 3) {
		stop_typing();
		S.editing = false;
		return;
	}
	if (S.line < 0)
		return;
	if (k == 0) {
		snprintf(S.clip_line, sizeof(S.clip_line), "%s",
			 m.lines[S.line]);
		S.have_line = true;
	} else if (k == 1 && S.have_line) {
		snprintf(m.lines[S.line], sizeof(m.lines[0]), "%s",
			 S.clip_line);
		put(&m);
	} else if (k == 2) {
		m.lines[S.line][0] = 0;
		put(&m);
	}
}

} // namespace

void macro_watch(void)
{
	le_frame();
	mcio_frame();
}

bool macro_ready(void)
{
	return mcio_ready() != 0;
}

void macro_open(void)
{
	S.mode = MODE_MACRO;
	S.sel = -1;
	S.line = -1;
	S.editing = false;
	S.wait = 0;
	S.typing = TYPE_NONE;
	menu_list_reset(&S.list);
	read_all();
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Macros");
	game_text(H_EDIT_MACRO, S.help[0], sizeof(S.help[0]));
	game_text(H_COPY_LINE, S.help[1], sizeof(S.help[1]));
	game_text(H_PASTE_LINE, S.help[2], sizeof(S.help[2]));
	game_text(H_DELETE_LINE, S.help[3], sizeof(S.help[3]));
}

bool macro_sets_ready(void)
{
	return eqset_ready();
}

void macro_show_sets(void)
{
	stop_typing();
	S.editing = false;
	S.mode = MODE_EQSET;
	menu_list_reset(&S.list);
	eqset_open(&S.list);
}

void macro_close(void)
{
	stop_typing();
	eqset_close();
	menu_list_reset(&S.list);
}

/* A set key or the game's own palette can change the set at any time. */
void macro_frame(void)
{
	if (S.mode == MODE_EQSET) {
		eqset_frame();
		return;
	}
	poll_typing();
	if (--S.wait > 0)
		return;
	S.wait = 15;
	read_all();
}

void macro_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	float y;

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
	y = draw_head(dl, a, b);
	if (S.mode == MODE_EQSET) {
		eqset_draw(dl, ImVec2(a.x, y), b);
		return;
	}
	draw_help(dl, ImVec2(a.x, y), b.x - a.x);
	y += P(HELP_H);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	if (S.editing && S.sel >= 0)
		draw_lines(dl, ImVec2(a.x, y), b);
	else
		draw_grid(dl, ImVec2(a.x, y), b);
	draw_keys(dl, a, b);
}

int macro_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		if (S.mode == MODE_EQSET && eqset_back())
			return MACRO_STAY;
		if (S.editing) {
			stop_typing();
			S.editing = false;
			return MACRO_STAY;
		}
		return MACRO_BACK;
	case MENU_TAP_CLOSE:
		return MACRO_CLOSE;
	case MENU_TAP_BODY:
		break;
	default:
		return MACRO_STAY;
	}
	if (i / 10000 >= EQSET_SPOT) {
		eqset_tap(i);
		return MACRO_STAY;
	}
	switch (i / 10000) {
	case B_SEG:
		if (i % 10000 == S.mode)
			break;
		if (i % 10000 == MODE_MACRO) {
			eqset_close();
			S.mode = MODE_MACRO;
			menu_list_reset(&S.list);
			read_all();
			break;
		}
		if (eqset_ready()) {
			macro_show_sets();
			break;
		}
		if (mcio_equip_sets())
			return MACRO_CLOSE;
		break;
	case B_SET:
		stop_typing();
		if (mcio_set(S.set + (i % 10000 == SET_MORE ? 1 : -1))) {
			S.sel = -1;
			S.editing = false;
			S.wait = 0;
		}
		break;
	case B_CELL:
		S.sel = i % 10000;
		break;
	case B_LINE:
		S.line = i % 10000;
		start_typing(S.line);
		break;
	case B_NAME:
		start_typing(TYPE_NAME);
		break;
	case B_KEY:
		press_key(i % 10000);
		break;
	default:
		break;
	}
	return MACRO_STAY;
}
