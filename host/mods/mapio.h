/*
 * The game's area map (mapio.c), for the Map screen (mappage.cpp). Game
 * thread.
 *
 * The map is the game's own screen: its "map0" menu (Markers, Wide Scan,
 * Change Map) and the windows those open. These run the windows' own
 * rows, so the game does the work and draws the map. Text comes back in
 * game text (res_utf8 turns it into UTF-8).
 *
 * Every call returns 0, or an empty list, when the build lacks the
 * addresses.
 */
#ifndef MOD_MAPIO_H
#define MOD_MAPIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The map's windows. */
enum MioWin {
	MIO_MENU, /* map0: Markers, Wide Scan, Change Map */
	MIO_MARKS, /* the ten marker slots */
	MIO_MARK_ACTS, /* centre, place or remove, rename */
	MIO_SCAN, /* the wide scan list */
	MIO_SCAN_ACTS, /* track, remote scan */
	MIO_AREAS, /* other maps, two levels */
	MIO_WINS
};

enum {
	MIO_MARKERS = 10,
	MIO_CELLS = 4, /* the list rows' text columns read */
	MIO_NUMBER = 2, /* mio_list_cell: a number, written as digits */
};

/* The build has the map. */
int mio_ready(void);
/* The map is on screen. */
int mio_shown(void);
/* Window w is open. */
int mio_open(int w);
/* Closes the map, as Escape on its menu does. */
int mio_close(void);
/* Runs row (from 1) of a window that is not a list, as Enter there. */
int mio_row(int w, int row);
/* Closes window w as the game's code does, without running a row. */
int mio_shut(int w);

/* MIO_SCAN and MIO_AREAS: rows, and the text of row i's column col. */
int mio_list_count(int w);
/* Returns 1 for text, MIO_NUMBER for a number, 0 for an empty column. */
int mio_list_cell(int w, int i, int col, char *out, int cap);
/* Puts the list's cursor on row i and presses Enter there. */
int mio_list_pick(int w, int i);
/* The row under the list's cursor, -1 for none. */
int mio_list_cursor(int w);
/*
 * Escape on window w, the game's own step back: actions go back to their
 * list, Change Map goes up a level, and a list goes back to the menu.
 */
int mio_back(int w);

/* Marker slot i: 1 placed, 0 empty, -1 unknown. name: its label. */
int mio_marker(int i, char *name, int cap);
/*
 * The map is moving or changing. Its windows drop input until it is done
 * (0x101fd780 checks the frame's +0x10a).
 */
int mio_busy(void);
/* What the map waits for. */
enum {
	MIO_IDLE,
	MIO_PLACING, /* a spot for the marker: Enter on the map places it */
	MIO_NAMING, /* the new marker's name: Escape keeps it */
	MIO_SCANNING, /* a spot for a remote scan: Enter on the map scans */
};
int mio_mode(void);
/* Enter (1) or Escape (0) on the map itself. */
int mio_frame_key(int enter);
/* Puts the game's cursor on a point, as fractions of the screen. */
int mio_point(float fx, float fy);
/* The area the map shows, a zone id; -1 when none. */
int mio_zone(void);
/* The game's "(G-6)" for where you stand, or "". */
int mio_grid(char *out, int cap);

/*
 * The map's places, as Region Info's pins (mods.h): x and y are
 * fractions of the screen, sel marks the one under the game's cursor.
 */
struct mio_pin {
	float x, y;
	int sel;
	char name[48]; /* game text */
};
int mio_pins(struct mio_pin *out, int cap);
/* Puts the game's cursor on pin i. */
int mio_goto(int i);
/* Moves the map by a fraction of the screen; 0 when it did not move. */
int mio_pan(float dx, float dy);

#ifdef __cplusplus
}
#endif

#endif
