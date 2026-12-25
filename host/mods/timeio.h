/*
 * The game's clock (timeio.c), for the Current Time screen
 * (timepage.cpp). Game thread.
 *
 * The time is the one the game's on-screen clock and its /clock line
 * show, worked out the same way from the game's clock.
 */
#ifndef MOD_TIMEIO_H
#define MOD_TIMEIO_H

#ifdef __cplusplus
extern "C" {
#endif

struct tio_now {
	int hour, minute;
	int weekday; /* 0 to 7: string table 0x10 */
	int year, month, day;
	int moon; /* the phase, 0 to 11: string table 0x11 */
	int moon_pct;
};

/* Vana'diel now. Returns 0 when the build lacks the game's clock. */
int tio_now(struct tio_now *out);
/* The on-screen clock: 1 on, 0 off, -1 unknown. */
int tio_clock_on(void);
/* Turns the on-screen clock on or off through the game's /clock. */
void tio_set_clock(int on);

#ifdef __cplusplus
}
#endif

#endif
