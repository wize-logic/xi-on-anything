/*
 * The bottom screen's controls: what is where, and what a touch does. Tabs
 * along the bottom change the page. Your numbers and the target stay on top.
 * The keyboard has the whole screen, and a key back to the page before.
 * second_screen.c gives it the touchscreen's fingers and does what it asks
 * for. panel_draw.c draws it.
 */
#pragma once

#include <stdint.h>

enum tui_page {
	TUI_PAGE_MAIN, /* the party, the camera, the buttons used most */
	TUI_PAGE_MACROS,
	TUI_PAGE_COMMANDS,
	TUI_PAGE_KEYS,
	TUI_PAGES,
};

enum tui_phase { TUI_DOWN, TUI_MOVE, TUI_UP };

enum { TUI_FINGERS = 10, TUI_MAX_KEYS = 80, TUI_PARTY = 6, TUI_MACROS = 20 };

/* What the controls ask for. All are called from tui_touch. */
struct tui_ops {
	/* a key's SDL_Scancode, pressed or released */
	void (*key)(int scancode, int down);
	/* typed text: one character, a string that stays valid */
	void (*text)(const char *utf8);
	/* the camera stick, -32767 to 32767 each way. 0, 0: at rest */
	void (*look)(int x, int y);
	/* a chat command, such as "/map". It stays valid */
	void (*command)(const char *line);
};

struct tui_rect {
	int x, y, w, h;
};

/* How a key looks */
enum tui_kind {
	TUI_KEY, /* the keyboard's */
	TUI_PILL, /* a button, as in the game's menus */
	TUI_MACRO, /* number n of the page's 20, Ctrl's first */
	TUI_MEMBER, /* a party member's row, n from 0 (you) */
	TUI_TAB, /* page n */
	TUI_ARROW, /* another macro set: n -1 the one before, 1 the next */
};

struct tui_key {
	struct tui_rect r;
	enum tui_kind kind;
	int n;
	const char *label, *shifted; /* shifted: NULL when the same */
	const char *command; /* what it runs, NULL: it is a key */
	int code; /* an SDL_Scancode, or one of touch_ui.c's own */
	int with; /* a scancode held with it (a macro's Ctrl or Alt) */
};

/* The game as last seen. */
struct tui_game {
	int in_game;
	struct tui_member {
		char name[20]; /* "" for an empty place */
		int hp, mp, tp; /* TP 0 to 3000 */
		int hp_percent, mp_percent;
		int here; /* in your zone: the numbers are live */
		int targeted;
	} party[TUI_PARTY];
	char target[52]; /* "" for none */
	int target_hp; /* percent */
	int target_yalms10; /* tenths of a yalm */
	int locked;
	int casting; /* percent, -1 when not */
	char zone[52];
	char job[24]; /* "WAR99/NIN49" */
	int macro_book, macro_page; /* from 1, 0 not known */
	char macro[TUI_MACROS][12]; /* the page's names, Ctrl's ten first */
};

struct tui {
	struct tui_ops ops;
	int w, h;
	enum tui_page page;
	enum tui_page back; /* the page the keyboard goes back to */
	int shift; /* 1 for the next key, 2 until pressed again */
	int ctrl, alt; /* held for the next key */
	int macro_set; /* the game's, from 1. The caller keeps it so */
	int nkeys;
	struct tui_key keys[TUI_MAX_KEYS];
	/* the windows. Empty when the page does not have them */
	struct tui_rect you, target; /* the strip on top */
	struct tui_rect party, pad; /* Main */
	struct tui_rect set; /* Macros: the book and set */
	struct tui_rect info; /* Commands: the zone, your job, a spell */
	struct {
		int id; /* -1: free */
		int key; /* the key it holds, -1 none */
		int look, x, y; /* it turns the camera, from here */
	} finger[TUI_FINGERS];
	int dirty; /* to be drawn again */
};

void tui_init(struct tui *t, int w, int h, const struct tui_ops *ops);
void tui_set_page(struct tui *t, enum tui_page page);
void tui_touch(struct tui *t, int id, enum tui_phase phase, int x, int y);
/* Every finger up: the device lost track of them, or went away. */
void tui_release(struct tui *t);
/* A key is held or switched on: it is drawn lit. */
int tui_lit(const struct tui *t, int key);
