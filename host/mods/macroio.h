/*
 * The game's macros of the current set (macroio.c), for the Macros screen
 * (macropage.cpp). Game thread.
 *
 * The game keeps the set it uses in memory and saves it to mcr<n>.dat.
 * mcio_write changes that copy through the game's own setters, then saves
 * it with the game's own save, so the next set change does not undo it.
 * Writes are refused while any of the game's macro windows is open or a
 * macro runs.
 *
 * XI_MODS_FAKE_MACRO=1 logs each write, save and set change instead, and
 * keeps the change in a copy the screen reads back.
 *
 * Every call returns 0 when the build lacks the addresses.
 */
#ifndef MOD_MACROIO_H
#define MOD_MACROIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
	MCIO_MACROS = 20, /* Ctrl 1-0, then Alt 1-0 */
	MCIO_LINES = 6,
	MCIO_LINE = 61, /* bytes, with the zero: 60 letters */
	MCIO_NAME = 9, /* bytes, with the zero: 8 letters */
	MCIO_SETS = 10,
};

/* A macro as the game stores it: Shift-JIS, zero-ended. */
struct mcio_macro {
	char name[MCIO_NAME];
	char lines[MCIO_LINES][MCIO_LINE];
};

/* The build has the macros and the game's layout matches ours. */
int mcio_ready(void);
/* The current book (0-39) and set (0-9). */
int mcio_where(int *book, int *set);
int mcio_read(int n, struct mcio_macro *out);
/* Writes are allowed now: no macro window open, no macro running. */
int mcio_editable(void);
/* Puts m in macro n and saves the set. */
int mcio_write(int n, const struct mcio_macro *m);
/* Changes to set (0-9) of the current book, saving the one left. */
int mcio_set(int set);
/* XI_MODS_FAKE_MACRO is set. */
int mcio_fake(void);
/*
 * Opens the game's equipment sets, as its Macros menu does. When they
 * close, mcio_frame closes that menu too, so taps come back to the hub.
 * Call mcio_frame every frame.
 */
int mcio_equip_sets(void);
void mcio_frame(void);

#ifdef __cplusplus
}
#endif

#endif
