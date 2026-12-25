/*
 * The game's Emote List (emoteio.c), for the Emotes screen
 * (emotepage.cpp). Game thread.
 *
 * The rows, their text and their help come from the game's emote DAT,
 * which its list loads. A perform is formatted as the
 * game's list formats it and goes to the game's command parser.
 *
 * Every call returns 0, or an empty list, when the build lacks the
 * addresses.
 */
#ifndef MOD_EMOTEIO_H
#define MOD_EMOTEIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum { EIO_TEXT = 64, EIO_HELP = 256 };

/* One emote. */
struct eio_row {
	int id;
	char command[20]; /* "bow", with no slash */
	char arg[12]; /* the target the game adds, such as "<t>" */
	char text[EIO_TEXT]; /* the row as the game shows it */
	char help[EIO_HELP];
	int dim; /* the game draws it grey */
	int blocked; /* the game refuses it with a message */
};

int eio_ready(void);
/* Opens the game's list afresh, which loads the emotes. */
int eio_open(void);
/* Closes the game's list and its options. */
void eio_close(void);
/* Starts a read of the rows: call it, then eio_row for each. */
int eio_count(void);
/* Texts the last read did not get yet; read again soon if not 0. */
int eio_missing(void);
int eio_row(int i, struct eio_row *out);
/*
 * Performs row i on the current target, as the game's list sends it.
 * motion adds "motion" for the emote with no text. Returns 0 for a row
 * the game refuses.
 */
int eio_perform(int i, int motion);
/* Opens the game's sort options, as its Option key does. */
int eio_options(void);
/* The game's list is open. */
int eio_shown(void);
/*
 * The game's sort tab drew: win is its window. A close fades the window
 * out over some frames, still drawing; only a tab that is not closing
 * counts.
 */
void eio_tab_drawn(uint32_t win);
/* Closes the sort tab if a live one drew; 1 if it did. */
int eio_shut_options(void);

#ifdef __cplusplus
}
#endif

#endif
