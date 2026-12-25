/*
 * The Mog House's Layout mode, driven with the game's own key actions
 * (layoutio.c). Game thread.
 *
 * Layout reads its moves from the game's key actions, not from its
 * windows. A touch key answers the game's query for its action, so the
 * game moves, turns and places as for a key, with no binding needed.
 * XI_MODS_GAME_LAYOUT=1 holds the bound keyboard key instead.
 *
 * XI_MODS_FAKE_LAYOUT=1 logs each key instead and acts as if Layout were
 * on, as a placed piece changes the room on the server. Its OK key shows
 * the spot menu, then a safe, then a sample furniture list.
 */
#ifndef MOD_LAYOUTIO_H
#define MOD_LAYOUTIO_H

#include "gamewin.h"

#ifdef __cplusplus
extern "C" {
#endif

enum layoutio_key {
	LAYOUTIO_UP,
	LAYOUTIO_DOWN,
	LAYOUTIO_LEFT,
	LAYOUTIO_RIGHT,
	LAYOUTIO_ROTATE,
	LAYOUTIO_OK,
	LAYOUTIO_CANCEL,
	LAYOUTIO_VIEW,
	LAYOUTIO_KEYS,
};

int layoutio_ready(void);
int layoutio_fake(void);
/* Runs the Mog House menu's Layout row: 1 when it ran. */
int layoutio_start(void);
/* 1 while the game is in Layout. */
int layoutio_on(void);
/* A piece is picked up and moves, not the cursor. */
int layoutio_placing(void);
/* The game will take the key: always, unless it needs a binding. */
int layoutio_bound(int key);
/* Holds or lets go of key's action. */
void layoutio_hold(int key, int down);
/* Lets go of every key held. */
void layoutio_release(void);
/* Runs the fake's key repeat. Call once a frame. */
void layoutio_frame(void);

/* Rows of the game's furniture picker, as its own row ids. */
enum layoutio_safe {
	LAYOUTIO_MOG_SAFE = GAMEWIN_MOG_SAFE,
	LAYOUTIO_SAFE_2 = GAMEWIN_SAFE_2,
};

/*
 * 1 while the game asks which safe to place furniture from (its Place
 * row). *safe2: Safe 2 can be picked.
 */
int layoutio_safes(int *safe2);
/* Picks a row of enum layoutio_safe, or 0 to cancel, as the game's does. */
void layoutio_pick_safe(int row);

/*
 * The game's Layout menus: "rmlo1" on an empty spot, "rmlo2" on a piece,
 * "rmlo4" on a mannequin. Rows are the game's row ids, from 1.
 */
enum layoutio_menu {
	LAYOUTIO_MENU_NONE,
	LAYOUTIO_MENU_SPOT,
	LAYOUTIO_MENU_PIECE,
	LAYOUTIO_MENU_MANNEQUIN,
};

/* The Layout menu open now, enum layoutio_menu. */
int layoutio_menu(void);
/* Runs row `row` of that menu as a confirm on it does. */
void layoutio_menu_pick(int menu, int row);

/*
 * 1 while the game lists a safe's furniture. Fills up to max rows from
 * the game's first visible one; *n is how many.
 */
int layoutio_items(struct gamewin_item *out, int max, int *n);
/* Picks a row by index, as a confirm on the game's list does. */
void layoutio_pick_item(int index);

#ifdef __cplusplus
}
#endif

#endif
