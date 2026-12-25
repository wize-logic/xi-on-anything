/*
 * The chocobo race panels an event opens (chocoio.c), for the Races card
 * (chococard.cpp). Game thread.
 *
 *  - "chocobor": the toteboard. The race's name and number, the time
 *    left to bet, and the odds of the 28 pairs of eight chocobos.
 *  - "racecard": the race card. The eight chocobos' names; the rest of
 *    the card is icons.
 *
 * The event opens and closes both. A close runs the game's own closer,
 * the one the event runs, which does nothing when run again.
 *
 * XI_MODS_FAKE_CHOCOBO shows a sample toteboard ("card": a race card)
 * with no game window, logs each tap and sends nothing.
 */
#ifndef MOD_CHOCOIO_H
#define MOD_CHOCOIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum choco_kind { CHOCO_NONE, CHOCO_BOARD, CHOCO_CARD };

enum {
	CHOCO_RUNNERS = 8,
	CHOCO_PAIRS = 28,
	CHOCO_NAME = 64,
};

struct choco_view {
	int kind; /* enum choco_kind */
	/* toteboard */
	char race[CHOCO_NAME]; /* raw game text */
	int number;
	int bet_frames; /* frames left to bet, 60 a second */
	int update_frames; /* frames to the next odds */
	/*
	 * Pair (a, b), a < b, in the game's order: 1-2 .. 1-8, 2-3 .. 2-8,
	 * up to 7-8.
	 */
	int odds[CHOCO_PAIRS];
	int grade[CHOCO_PAIRS]; /* the game's colour, 0 to 3 */
	/* race card */
	char runner[CHOCO_RUNNERS][CHOCO_NAME]; /* raw game text */
};

int choco_read(struct choco_view *v);
/* Closes the panel shown, as the event does. */
void choco_close(void);

#ifdef __cplusplus
}
#endif

#endif
