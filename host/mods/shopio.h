/*
 * An NPC shop or a guild shop, through the game's own windows (shopio.c),
 * for the Shop screen (shoppage.cpp). Game thread.
 *
 * The game's windows still open and run: the Buy and Sell menu, the item
 * list, the count window and the yes or no. shopio reads them and hands
 * them the inputs their keys would. The yes or no is answered on the
 * Prompts card (yesno.cpp).
 *
 * XI_MODS_FAKE_SHOP=1 shows a sample shop with no NPC, logs each buy and
 * sell and sends nothing.
 */
#ifndef MOD_SHOPIO_H
#define MOD_SHOPIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum shop_tab { SHOP_NONE, SHOP_BUY, SHOP_SELL };

enum { SHOP_ROWS = 80 };

/* A row of the game's item list. */
struct shop_row {
	int index; /* in the game's list */
	unsigned int id; /* item id */
	int price; /* gil each; -1 until the NPC names a price */
	int dim; /* the game greys it and refuses it */
};

struct shop {
	int open; /* the game's shop is up */
	int guild;
	int tab; /* enum shop_tab: the list shown, SHOP_NONE for the menu */
	int counting; /* the count window is up */
	int count, most;
};

int shop_ready(void);
int shop_read(struct shop *out);
/* Up to max rows of the list shown; returns how many. */
int shop_rows(struct shop_row *out, int max);
/* Shows the Buy or Sell list, through the game's own menu. */
void shop_tab(int tab);
/* Picks a row by index, as a confirm on the list does. */
void shop_pick(int index);
/* Confirms n in the count window, or cancels it when n is 0. */
void shop_count(int n);
/*
 * Leaves the shop, as the game's cancel key on its menu does. The fake
 * shop shows again 5 s later.
 */
void shop_leave(void);
/*
 * 1 when Escape went down since the last call, read from the keyboard as
 * the game reads it, so keys sent below SDL count too.
 */
int shop_escape_key(void);

#ifdef __cplusplus
}
#endif

#endif
