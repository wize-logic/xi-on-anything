/* The bottom screen's layout and touches. See touch_ui.h. */
#include <SDL3/SDL_scancode.h>
#include <stdlib.h>
#include <string.h>

#include "touch_ui.h"

enum tui_code {
	CODE_PAGE = 1000, /* from the keyboard, back to the page before */
	CODE_SHIFT,
	CODE_CTRL,
	CODE_ALT,
};

enum {
	GAP = 6,
	/* how far from where it landed a finger is the whole stick */
	LOOK_REACH = 140,
	LOOK_REST = 12,
};

struct cell {
	const char *label, *shifted;
	int code;
	int units; /* its width, in quarters of a key */
};

#define K(a, b, name) { a, b, SDL_SCANCODE_##name, 4 }

static const struct cell ROW_1[] = {
	K("`", "~", GRAVE),  K("1", "!", 1),
	K("2", "@", 2),	     K("3", "#", 3),
	K("4", "$", 4),	     K("5", "%", 5),
	K("6", "^", 6),	     K("7", "&", 7),
	K("8", "*", 8),	     K("9", "(", 9),
	K("0", ")", 0),	     K("-", "_", MINUS),
	K("=", "+", EQUALS), { "Back", NULL, SDL_SCANCODE_BACKSPACE, 8 },
};
static const struct cell ROW_2[] = {
	{ "Tab", NULL, SDL_SCANCODE_TAB, 6 },
	K("q", "Q", Q),
	K("w", "W", W),
	K("e", "E", E),
	K("r", "R", R),
	K("t", "T", T),
	K("y", "Y", Y),
	K("u", "U", U),
	K("i", "I", I),
	K("o", "O", O),
	K("p", "P", P),
	K("[", "{", LEFTBRACKET),
	K("]", "}", RIGHTBRACKET),
	{ "\\", "|", SDL_SCANCODE_BACKSLASH, 6 },
};
static const struct cell ROW_3[] = {
	{ "Esc", NULL, SDL_SCANCODE_ESCAPE, 7 },
	K("a", "A", A),
	K("s", "S", S),
	K("d", "D", D),
	K("f", "F", F),
	K("g", "G", G),
	K("h", "H", H),
	K("j", "J", J),
	K("k", "K", K),
	K("l", "L", L),
	K(";", ":", SEMICOLON),
	K("'", "\"", APOSTROPHE),
	{ "Enter", NULL, SDL_SCANCODE_RETURN, 9 },
};
static const struct cell ROW_4[] = {
	{ "Shift", NULL, CODE_SHIFT, 9 },
	K("z", "Z", Z),
	K("x", "X", X),
	K("c", "C", C),
	K("v", "V", V),
	K("b", "B", B),
	K("n", "N", N),
	K("m", "M", M),
	K(",", "<", COMMA),
	K(".", ">", PERIOD),
	K("/", "?", SLASH),
	{ "Up", NULL, SDL_SCANCODE_UP, 11 },
};
static const struct cell ROW_5[] = {
	{ "Game", NULL, CODE_PAGE, 8 },
	{ "Ctrl", NULL, CODE_CTRL, 6 },
	{ "Alt", NULL, CODE_ALT, 6 },
	{ "Space", NULL, SDL_SCANCODE_SPACE, 22 },
	{ "Left", NULL, SDL_SCANCODE_LEFT, 6 },
	{ "Down", NULL, SDL_SCANCODE_DOWN, 6 },
	{ "Right", NULL, SDL_SCANCODE_RIGHT, 6 },
};
#define ROW(a) { a, sizeof(a) / sizeof(*(a)) }
static const struct {
	const struct cell *cell;
	size_t n;
} ROWS[] = { ROW(ROW_1), ROW(ROW_2), ROW(ROW_3), ROW(ROW_4), ROW(ROW_5) };

/* The pages' buttons: keys the game knows, and its chat commands. */
struct action {
	const char *label, *command;
	int code;
};
static const struct action MAIN_ACTIONS[6] = {
	{ "Menu", NULL, SDL_SCANCODE_KP_MINUS },
	{ "Target", NULL, SDL_SCANCODE_TAB },
	{ "NPC", "/targetnpc", 0 },
	{ "Map", "/map", 0 },
	{ "Cancel", NULL, SDL_SCANCODE_ESCAPE },
	{ "OK", NULL, SDL_SCANCODE_RETURN },
};
static const struct action COMMANDS[6] = {
	{ "Attack", "/attack <t>", 0 }, { "Check", "/check <t>", 0 },
	{ "Lock On", "/lockon", 0 },	{ "Follow", "/follow <t>", 0 },
	{ "Heal", "/heal", 0 },		{ "Cancel", NULL, SDL_SCANCODE_ESCAPE },
};
static const char *const TAB[TUI_PAGES] = { "Main", "Macros", "Commands",
					    "Keyboard" };

static const char *const MEMBER[TUI_PARTY] = {
	"/target <me>", "/target <p1>", "/target <p2>",
	"/target <p3>", "/target <p4>", "/target <p5>",
};

static const char *const MACRO_SET[10] = {
	"/macro set 1", "/macro set 2",	 "/macro set 3", "/macro set 4",
	"/macro set 5", "/macro set 6",	 "/macro set 7", "/macro set 8",
	"/macro set 9", "/macro set 10",
};

static struct tui_key *new_key(struct tui *t, enum tui_kind kind, int x, int y,
			       int w, int h)
{
	/* the last one is written over when there is no room */
	struct tui_key *k = &t->keys[t->nkeys];

	if (t->nkeys < TUI_MAX_KEYS - 1)
		t->nkeys++;
	memset(k, 0, sizeof(*k));
	k->kind = kind;
	k->r = (struct tui_rect){ x + GAP / 2, y + GAP / 2, w - GAP, h - GAP };
	return k;
}

/* A row of the keyboard, each key as wide as its units ask. */
static void add_row(struct tui *t, const struct cell *c, size_t n, int y, int h)
{
	int sum = 0, at = 0;

	for (size_t i = 0; i < n; ++i)
		sum += c[i].units;
	for (size_t i = 0; i < n; ++i) {
		int x0 = at * t->w / sum, x1 = (at + c[i].units) * t->w / sum;
		struct tui_key *k = new_key(t, TUI_KEY, x0, y, x1 - x0, h);

		k->label = c[i].label;
		k->shifted = c[i].shifted;
		k->code = c[i].code;
		at += c[i].units;
	}
}

static struct tui_rect part(const struct tui *t, int x0, int y0, int x1, int y1)
{
	/* in 1024ths across and 768ths down: the RG DS Plus's own pixels */
	x0 = x0 * t->w / 1024 + GAP / 2;
	x1 = x1 * t->w / 1024 - GAP / 2;
	y0 = y0 * t->h / 768 + GAP / 2;
	y1 = y1 * t->h / 768 - GAP / 2;
	return (struct tui_rect){ x0, y0, x1 - x0, y1 - y0 };
}

/* A key over a part of the screen, in part()'s units. */
static struct tui_key *key_at(struct tui *t, enum tui_kind kind, int n, int x0,
			      int y0, int x1, int y1)
{
	struct tui_key *k = new_key(t, kind, 0, 0, 0, 0);

	k->r = part(t, x0, y0, x1, y1);
	k->n = n;
	k->label = "";
	return k;
}

/* Six buttons in a part of the screen, so many across. */
static void add_actions(struct tui *t, const struct action a[6], int across,
			int x0, int y0, int x1, int y1)
{
	const int w = (x1 - x0) / across, h = (y1 - y0) * across / 6;

	for (int i = 0; i < 6; ++i) {
		const int x = x0 + i % across * w, y = y0 + i / across * h;
		struct tui_key *k = key_at(t, TUI_PILL, i, x, y, x + w, y + h);

		k->label = a[i].label;
		k->command = a[i].command;
		k->code = a[i].code;
	}
}

/* Where the pages start and end: the strip above, the tabs below. */
enum { PAGE_TOP = 96, PAGE_END = 680 };

static void lay_out_main(struct tui *t)
{
	const int row = (PAGE_END - PAGE_TOP) / TUI_PARTY;

	t->party = part(t, 0, PAGE_TOP, 464, PAGE_END);
	t->pad = part(t, 464, PAGE_TOP, 1024, 488);
	for (int i = 0; i < TUI_PARTY; ++i)
		key_at(t, TUI_MEMBER, i, 0, PAGE_TOP + i * row, 464,
		       PAGE_TOP + (i + 1) * row)
			->command = MEMBER[i];
	add_actions(t, MAIN_ACTIONS, 3, 464, 488, 1024, PAGE_END);
}

/* Ctrl's ten in two rows of five, then Alt's, under the set and its arrows. */
static void lay_out_macros(struct tui *t)
{
	const int top = PAGE_TOP + 80, row = (PAGE_END - top) / 4;

	key_at(t, TUI_ARROW, -1, 0, PAGE_TOP, 205, top);
	key_at(t, TUI_ARROW, 1, 819, PAGE_TOP, 1024, top);
	t->set = part(t, 205, PAGE_TOP, 819, top);
	for (int i = 0; i < TUI_MACROS; ++i) {
		const int y = top + i / 5 * row;
		struct tui_key *k = key_at(t, TUI_MACRO, i, i % 5 * 1024 / 5, y,
					   (i % 5 + 1) * 1024 / 5, y + row);

		k->code = SDL_SCANCODE_1 + i % 10;
		k->with = i < 10 ? SDL_SCANCODE_LCTRL : SDL_SCANCODE_LALT;
	}
}

static void lay_out(struct tui *t)
{
	const int nrows = (int)(sizeof(ROWS) / sizeof(*ROWS));
	const struct tui_rect none = { 0, 0, 0, 0 };

	t->nkeys = 0;
	t->you = t->target = t->party = t->pad = t->set = t->info = none;
	if (t->page == TUI_PAGE_KEYS) {
		for (int i = 0; i < nrows; ++i)
			add_row(t, ROWS[i].cell, ROWS[i].n, i * t->h / nrows,
				t->h / nrows);
		return;
	}
	t->you = part(t, 0, 0, 512, PAGE_TOP);
	t->target = part(t, 512, 0, 1024, PAGE_TOP);
	if (t->page == TUI_PAGE_MAIN) {
		lay_out_main(t);
	} else if (t->page == TUI_PAGE_MACROS) {
		lay_out_macros(t);
	} else {
		t->info = part(t, 0, PAGE_TOP, 1024, 340);
		add_actions(t, COMMANDS, 2, 0, 340, 1024, PAGE_END);
	}
	for (int i = 0; i < TUI_PAGES; ++i)
		key_at(t, TUI_TAB, i, i * 256, PAGE_END, (i + 1) * 256, 768)
			->label = TAB[i];
}

void tui_init(struct tui *t, int w, int h, const struct tui_ops *ops)
{
	memset(t, 0, sizeof(*t));
	t->ops = *ops;
	t->w = w;
	t->h = h;
	for (int i = 0; i < TUI_FINGERS; ++i)
		t->finger[i].id = -1;
	lay_out(t);
	t->dirty = 1;
}

static int inside(const struct tui_rect *r, int x, int y)
{
	return x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static int key_held(const struct tui *t, int key)
{
	for (int i = 0; i < TUI_FINGERS; ++i)
		if (t->finger[i].id >= 0 && t->finger[i].key == key)
			return 1;
	return 0;
}

/* Ctrl or Alt is on until the next key, which it is held with. */
static void toggle(struct tui *t, int *on, int scancode)
{
	*on = !*on;
	t->ops.key(scancode, *on);
}

static void press(struct tui *t, int key)
{
	const struct tui_key *k = &t->keys[key];

	if (k->kind == TUI_ARROW) {
		const int set = t->macro_set ? t->macro_set - 1 : 0;

		t->ops.command(MACRO_SET[(set + k->n + 10) % 10]);
		return;
	}
	if (k->command) {
		t->ops.command(k->command);
		return;
	}
	if (k->kind == TUI_TAB)
		return; /* on release, so the new page gets no stray touch */
	switch (k->code) {
	case CODE_PAGE:
		return; /* the same */
	case CODE_SHIFT:
		t->shift = (t->shift + 1) % 3;
		if (t->shift != 2)
			t->ops.key(SDL_SCANCODE_LSHIFT, t->shift);
		return;
	case CODE_CTRL:
		toggle(t, &t->ctrl, SDL_SCANCODE_LCTRL);
		return;
	case CODE_ALT:
		toggle(t, &t->alt, SDL_SCANCODE_LALT);
		return;
	}
	if (k->with)
		t->ops.key(k->with, 1);
	t->ops.key(k->code, 1);
	if (t->page != TUI_PAGE_KEYS || t->ctrl || t->alt)
		return;
	if (k->code == SDL_SCANCODE_SPACE)
		t->ops.text(" ");
	else if (k->shifted)
		t->ops.text(t->shift ? k->shifted : k->label);
}

static void let_go(struct tui *t, int key)
{
	const struct tui_key *k = &t->keys[key];

	if (k->kind == TUI_TAB || k->code == CODE_PAGE) {
		tui_set_page(t, k->kind == TUI_TAB ? (enum tui_page)k->n :
						     t->back);
		return;
	}
	if (k->command || !k->code || k->code >= CODE_PAGE)
		return;
	t->ops.key(k->code, 0);
	if (k->with)
		t->ops.key(k->with, 0);
	if (t->shift == 1) {
		t->shift = 0;
		t->ops.key(SDL_SCANCODE_LSHIFT, 0);
	}
	if (t->ctrl)
		toggle(t, &t->ctrl, SDL_SCANCODE_LCTRL);
	if (t->alt)
		toggle(t, &t->alt, SDL_SCANCODE_LALT);
}

static int stick(int d)
{
	int mag = abs(d) - LOOK_REST;

	if (mag <= 0)
		return 0;
	if (mag > LOOK_REACH - LOOK_REST)
		mag = LOOK_REACH - LOOK_REST;
	mag = mag * 32767 / (LOOK_REACH - LOOK_REST);
	return d < 0 ? -mag : mag;
}

static void finger_up(struct tui *t, int i)
{
	int key = t->finger[i].key;

	if (t->finger[i].look)
		t->ops.look(0, 0);
	t->finger[i].id = -1;
	t->finger[i].key = -1;
	t->finger[i].look = 0;
	if (key >= 0 && !key_held(t, key)) {
		let_go(t, key);
		t->dirty = 1;
	}
}

static void finger_down(struct tui *t, int i, int id, int x, int y)
{
	t->finger[i].id = id;
	t->finger[i].key = -1;
	t->finger[i].x = x;
	t->finger[i].y = y;
	if (inside(&t->pad, x, y)) {
		int turning = 0;

		for (int j = 0; j < TUI_FINGERS; ++j)
			turning |= j != i && t->finger[j].look;
		t->finger[i].look = !turning;
		return;
	}
	for (int k = 0; k < t->nkeys; ++k) {
		if (!inside(&t->keys[k].r, x, y))
			continue;
		int held = key_held(t, k);

		t->finger[i].key = k;
		if (!held)
			press(t, k);
		t->dirty = 1;
		return;
	}
}

void tui_touch(struct tui *t, int id, enum tui_phase phase, int x, int y)
{
	int at = -1, spare = -1;

	for (int i = 0; i < TUI_FINGERS; ++i) {
		if (t->finger[i].id == id)
			at = i;
		else if (t->finger[i].id < 0)
			spare = i;
	}
	if (phase == TUI_DOWN) {
		if (at >= 0)
			finger_up(t, at);
		else
			at = spare;
		if (at >= 0)
			finger_down(t, at, id, x, y);
	} else if (at >= 0 && phase == TUI_UP) {
		finger_up(t, at);
	} else if (at >= 0 && t->finger[at].look) {
		t->ops.look(stick(x - t->finger[at].x),
			    stick(y - t->finger[at].y));
	}
}

void tui_release(struct tui *t)
{
	for (int i = 0; i < TUI_FINGERS; ++i)
		if (t->finger[i].id >= 0)
			finger_up(t, i);
}

void tui_set_page(struct tui *t, enum tui_page page)
{
	if (t->page == page)
		return;
	for (int i = 0; i < TUI_FINGERS; ++i)
		t->finger[i].key = -1;
	tui_release(t);
	if (t->shift)
		t->ops.key(SDL_SCANCODE_LSHIFT, 0);
	t->shift = 0;
	if (t->ctrl)
		toggle(t, &t->ctrl, SDL_SCANCODE_LCTRL);
	if (t->alt)
		toggle(t, &t->alt, SDL_SCANCODE_LALT);
	if (t->page != TUI_PAGE_KEYS)
		t->back = t->page;
	t->page = page;
	lay_out(t);
	t->dirty = 1;
}

int tui_lit(const struct tui *t, int key)
{
	if (t->keys[key].kind == TUI_TAB && t->keys[key].n == (int)t->page)
		return 1;
	switch (t->keys[key].code) {
	case CODE_SHIFT:
		return t->shift;
	case CODE_CTRL:
		return t->ctrl;
	case CODE_ALT:
		return t->alt;
	}
	return key_held(t, key);
}
