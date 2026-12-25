/*
 * The game's own small windows that Mog House rows open: picture menus,
 * the safe picker, the shared item list, and the count and gil windows
 * (gamewin.c). Our rows read them and pick through each window's own
 * input, as a confirm on it does. Game thread.
 */
#ifndef MOD_GAMEWIN_H
#define MOD_GAMEWIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* name: 16 bytes, as "menu    rmlo1   ". *held keeps its guest copy. */
int gamewin_menu_open(const char *name, uint32_t *held);
/* Confirms row `row` (from 1) on the menu whose handler is at [at]. */
void gamewin_menu_pick(uint32_t at, int row);
/* Cancels that menu, as the game's cancel key does. */
void gamewin_menu_cancel(uint32_t at);
/*
 * Closes a window by name, for menus whose input ignores a cancel and
 * leave it to the game's cancel key.
 */
void gamewin_menu_close(const char *name);

/* Rows of the game's safe picker, as its own row ids. */
enum gamewin_safe {
	GAMEWIN_MOG_SAFE = 1,
	GAMEWIN_SAFE_2 = 2,
};

/* 1 while the safe picker is open. *safe2: Safe 2 can be picked. */
int gamewin_safes(int *safe2);
/* Picks a row of enum gamewin_safe, or 0 to cancel. */
void gamewin_pick_safe(int row);

/* A row of the game's item list. */
struct gamewin_item {
	int index; /* in the game's list */
	unsigned int id; /* item id */
	int dim; /* the game greys it and refuses it */
};

/* The item list while its source is [source], else 0. */
uint32_t gamewin_list(uint32_t source);
/* Up to max rows from the game's first one shown; returns how many. */
int gamewin_list_rows(uint32_t list, struct gamewin_item *out, int max);
/* Picks a row by index, as a confirm on the list does. */
void gamewin_list_pick(uint32_t list, int index);
/* Cancels the list, as the game's cancel key does. */
void gamewin_list_cancel(uint32_t list);

/* 1 while the game's count window is open, with its count and most. */
int gamewin_count(int *n, int *max);
/* Confirms n there, or cancels it when n is 0. */
void gamewin_count_pick(int n);
/* The callback the count window answers to, which names who opened it. */
uint32_t gamewin_count_owner(void);

/* 1 while the game's gil window is open, with its amount and most. */
int gamewin_gil(int *n, int *max);
/* Confirms n gil there, or cancels it when n is 0. */
void gamewin_gil_pick(int n);

#ifdef __cplusplus
}
#endif

#endif
