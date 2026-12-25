/*
 * The game's small row menus (rowsio.c), for the Menus card (rows.cpp):
 * the treasure pool and its Lot or Pass, the mount list, the event item
 * picker, the count window when a trade to an NPC opens it, an event's
 * choice of options, the Mog House door and its style list, the Friend
 * List's online status, the equipment's storage picker and Level Sync's
 * party list. Game thread.
 *
 * The game's windows still open and run. rowsio reads their rows and
 * hands them the inputs their keys would.
 *
 * XI_MODS_FAKE_ROWS=loot, mount, evitem, count, event, door, room, online,
 * bag or sync shows that menu with sample rows, logs each pick and sends
 * nothing. A pick or cancel that closes the game's menu closes the fake
 * too, for 5 s.
 */
#ifndef MOD_ROWSIO_H
#define MOD_ROWSIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum rows_kind {
	ROWS_NONE,
	ROWS_LOOT,
	ROWS_MOUNT,
	ROWS_EVITEM,
	ROWS_COUNT,
	ROWS_EVENT,
	ROWS_DOOR,
	ROWS_ROOM,
	ROWS_ONLINE,
	ROWS_BAG,
	ROWS_SYNC,
};

enum { ROWS_MAX = 64, ROWS_TEXT = 160, ROWS_NAME = 16, ROWS_PROMPT = 512 };

struct rows_row {
	unsigned int id; /* loot: the item; mount: the mount */
	int count; /* loot: the stack, 0 when it does not stack */
	int dim; /* the game greys it and refuses it */
	int lot; /* loot: yours, 0 none, -1 passed */
	int best; /* loot: the highest lot, 0 none */
	char who[ROWS_NAME]; /* loot: who holds it, game text */
	/* mount and evitem: the name; event: the option. Game text. */
	char text[ROWS_TEXT];
	char help[ROWS_TEXT]; /* mount: its help line, game text */
};

struct rows {
	int kind;
	unsigned int menu; /* changes each time the window opens */
	int n, cursor;
	struct rows_row row[ROWS_MAX];
	int choose; /* loot: the row Lot or Pass is asked for, else -1 */
	/* evitem: 1 the kinds, 2 the items of one; door: 1, 2 the areas */
	int sub;
	int count, most; /* count */
	/* event: the question; the others: the title. Game text. */
	char prompt[ROWS_PROMPT];
	int no_cancel; /* event: the game refuses a cancel */
	int busy; /* event: the window still moves and takes no input */
};

int rows_read(struct rows *out);
/* Picks row i, as a confirm on it does. */
void rows_pick(const struct rows *r, int i);
/* loot, while a row is chosen: 1 lots, 0 passes. */
void rows_lot(int lot);
/* loot: 1 while the game's pass-all window is up, and its row. */
int rows_pass_all_ready(void);
void rows_pass_all(void);
/* count: confirms n, or cancels when n is 0. */
void rows_count(int n);
/* Goes back one step, as the game's cancel key does. */
void rows_back(const struct rows *r);
/*
 * 1 when Escape went down since the last call, read from the keyboard as
 * the game reads it, so keys sent below SDL count too.
 */
int rows_escape_key(void);

#ifdef __cplusplus
}
#endif

#endif
