/*
 * The game's equipment sets, for the Edit Equip. Set screen (eqsetio.c).
 * Game thread.
 *
 * Sets are read from the files the game saves (eqsets.c). eqio_write puts
 * a set in the game's own copy and saves its page with the game's own
 * save, as its editor does when its set list closes. Writes are refused
 * while any of the game's set windows is open: that list keeps its own
 * page and writes it back when it closes.
 *
 * XI_MODS_FAKE_EQSET=1 logs each write, Equip and Style Lock instead, and
 * keeps written sets in a copy the screen reads back.
 */
#ifndef MOD_EQSETIO_H
#define MOD_EQSETIO_H

#include "eqsets.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { EQIO_SETS = EQSET_PAGES * EQSET_PER_PAGE, EQIO_NAME = 15 };

/* The build can write sets, or XI_MODS_FAKE_EQSET is set. */
int eqio_ready(void);
int eqio_fake(void);
/* Writes are allowed now: none of the game's set windows is open. */
int eqio_editable(void);
/* The 20 sets of page (0-9). 0 when the page has no file. */
int eqio_read(int page, struct eqset out[EQSET_PER_PAGE]);
int eqio_write(int set, const struct eqset *s);
/* The set's rows of the game's set menu. */
int eqio_use_current(int set);
int eqio_equip(int set);
int eqio_style(int set);

#ifdef __cplusplus
}
#endif

#endif
