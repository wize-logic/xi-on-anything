/*
 * The game's lists with no menu of their own, and the log out countdown
 * (listio.c), for the Lists card (listcard.cpp). Game thread.
 *
 *  - "ranking": a ranking an event shows while the NPC talks. Read only;
 *    the event closes it.
 *  - "bank": a list of ten items an NPC's storage shows. A pick and a
 *    cancel go to the list's own input.
 *  - The log out and shut down countdowns, which the main menu's Log Out
 *    row cancels.
 *
 * XI_MODS_FAKE_RANKING, XI_MODS_FAKE_BANK and XI_MODS_FAKE_LOGOUT show
 * sample data with no game window, log each tap and send nothing.
 */
#ifndef MOD_LISTIO_H
#define MOD_LISTIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum list_kind { LIST_NONE, LIST_RANKING, LIST_BANK };

enum { LIST_ROWS = 100, LIST_NAME = 40 };

enum list_countdown { COUNTDOWN_NONE, COUNTDOWN_LOGOUT, COUNTDOWN_SHUTDOWN };

struct list_row {
	int index; /* in the game's list */
	unsigned int id; /* bank: item id */
	int rank, score; /* ranking */
	int dim; /* the game greys it */
	char name[LIST_NAME]; /* ranking: raw game text */
};

struct list_view {
	int kind; /* enum list_kind */
	int n;
	struct list_row row[LIST_ROWS];
	int countdown; /* enum list_countdown */
};

int list_read(struct list_view *v);
/* Picks bank row `index`, as a confirm on the list does. */
void list_pick(int index);
/* Cancels the bank list, as the game's cancel key does. */
void list_cancel(void);
/*
 * After the game's question is answered yes: runs /logout or /shutdown
 * again, which cancels the countdown, as the Log Out row's yes does.
 * XI_MODS_GAME_LOGOUT=1 runs the Log Out row instead, which asks on the
 * game's own yes or no.
 */
void list_countdown_cancel(void);
/* 1 when the card asks the question itself. */
int list_countdown_asks(void);

#ifdef __cplusplus
}
#endif

#endif
