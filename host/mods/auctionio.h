/*
 * The auction house, through the game's own windows (auctionio.c), for
 * the Auction screen (auctionpage.cpp). Game thread.
 *
 * The game's windows still open and run: the menus of the category tree,
 * the item list, an item's menu, the price history, the gil window and
 * the item list to sell from. auctionio reads them and hands them the
 * inputs their keys would. The yes or no after a price is answered on the
 * Prompts card (yesno.cpp).
 *
 * A screen asks for a place (auc_browse, auc_item, ...). Each frame
 * auc_read cancels the windows that are not on the way there and picks
 * the rows that are, one step at a time.
 *
 * XI_MODS_FAKE_AUCTION=1 runs a sample auction house with no NPC. It logs
 * each bid, sale and cancel and sends nothing.
 */
#ifndef MOD_AUCTIONIO_H
#define MOD_AUCTIONIO_H

#ifdef __cplusplus
extern "C" {
#endif

/* The windows, in the order the game keeps their handlers. */
enum auc_win {
	AUC_TOP, /* auc1: Bid, Sell, Sales Status */
	AUC_CATS, /* auc2: the categories */
	AUC_WEAPONS,
	AUC_AMMO,
	AUC_ARMOR,
	AUC_MAGIC,
	AUC_MATERIALS,
	AUC_FOOD,
	AUC_MEALS,
	AUC_ITEMS,
	AUC_LIST, /* auclist: items for sale, or your own */
	AUC_HISTORY, /* auchisto: an item's recent sales */
	AUC_ITEM, /* auc3: Price History, Bid, Sort */
	AUC_MINE, /* auc4: Price History, Stop Sale */
	AUC_SELL, /* the item list to sell from */
	AUC_WINS
};

/* A row of a menu of the tree. Labels are the client's (ROM/119/51.DAT). */
struct auc_entry {
	int row; /* the game's row id */
	const char *label;
	int help; /* table 0xe */
	int child; /* the menu it opens, or -1 for a list of items */
};

/* The rows of a menu, in screen order; returns how many. */
int auc_menu(int win, const struct auc_entry **out);
/* The menu whose row opens win, -1 for none. */
int auc_parent(int win);

enum auc_list {
	AUC_LIST_NONE,
	AUC_LIST_ITEMS, /* items for sale */
	AUC_LIST_MINE, /* your own sales */
	AUC_LIST_HISTORY,
	AUC_LIST_SELL, /* your items to sell */
};

enum { AUC_ROWS = 100, AUC_TEXT = 40 };

struct auc_row {
	int index; /* in the game's list */
	unsigned int id; /* item id */
	int stack; /* a stack, not one */
	int stock; /* how many on sale */
	int price; /* -1 none */
	int dim; /* the game greys it and refuses it */
	unsigned int date; /* history: seconds since 1970 */
	int status; /* your own: the game's help id for it, 0 none */
	char seller[AUC_TEXT], buyer[AUC_TEXT]; /* history, raw game text */
};

struct auc_view {
	int open; /* the auction house is up */
	unsigned int up; /* bits of enum auc_win open */
	int busy; /* a step is under way, or the server is asked */
	int leaving; /* auc_leave is closing the windows */
	int list; /* enum auc_list shown */
	int loaded; /* the list has its rows */
	int n;
	struct auc_row row[AUC_ROWS];
	int gil, gil_n, gil_most; /* the gil window: up, its amount, most */
	int pick; /* the list row the item menu is for, -1 none */
};

int auc_ready(void);
int auc_read(struct auc_view *v);
/* The items of the leaf at row `row` of menu `win`. */
void auc_browse(int win, int row);
/* Sell or Sales Status (auc1's rows 2 and 3). */
void auc_top(int row);
/* Opens the menu of list row `index`: Bid and history, or Stop Sale. */
void auc_item(int index);
/* The item menu's rows: 1 history, 2 Bid (or Stop Sale on your own). */
void auc_item_row(int row);
/* Picks an item of the sell list by index. */
void auc_sell_pick(int index);
/* Confirms n in the gil window, or cancels it when n is 0. */
void auc_gil(int n);
/* Closes every window deeper than `win`'s depth, as the cancel key does. */
void auc_back_to(int win);
/* Leaves the auction house. The fake shows again 5 s later. */
void auc_leave(void);
/*
 * 1 when Escape went down since the last call, read from the keyboard as
 * the game reads it.
 */
int auc_escape_key(void);

#ifdef __cplusplus
}
#endif

#endif
