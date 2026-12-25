/*
 * The game's View House (houseio.c), for the View House screen
 * (housepage.cpp). Game thread.
 *
 * The rows are the game's, in its order on screen. Opening one runs the
 * game's own row, which opens the game's bag window for that storage, so
 * the game decides what can move and says why not.
 *
 * Every call returns 0 when the build lacks the addresses.
 */
#ifndef MOD_HOUSEIO_H
#define MOD_HOUSEIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum { HIO_ROWS = 15 };

/* A storage, with the game's string ids for its name and help line. */
struct hio_row {
	int row; /* the game's row, 1 to 15 */
	int bag; /* its container */
	int title; /* string table 0xd */
	int name; /* "Move an item to your <name>.", string table 0xe */
	int help; /* string table 0xe */
	int home; /* moves only inside your Mog House */
};

int hio_ready(void);
/* Row i in screen order, 0 to HIO_ROWS - 1. Works without the build. */
const struct hio_row *hio_row(int i);
/* The game would grey row i: a storage you do not have. */
int hio_grey(int i);
/* Runs row i as Enter on it in the game's View House. */
int hio_open(int i);

#ifdef __cplusplus
}
#endif

#endif
