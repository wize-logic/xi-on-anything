/*
 * The game's clock for the Current Time screen. See timeio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The game's clock (0x10103c20) counts Vana'diel seconds;
 * a day is 3456 of them. The math is the game's own helpers, which both
 * the on-screen clock (0x10221900) and /clock (0x1007cc90) use:
 *  - hour 0x10103d50, minute 0x10103d70, weekday 0x10103d20;
 *  - year 0x10103cc0 (+886), month 0x10103cd0 and day 0x10103cf0
 *    (+1 each, as 0x100bacd0 adds);
 *  - moon phase 0x10103da0 and percent 0x10103de0.
 *
 * The clock object [0x1066803c] draws the clock while its byte +0x2e is
 * set. /clock on and /clock off set it.
 */
#include <stdint.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "timeio.h"
#include "../svc/chat.h"
#include "../svc/xi.h"

enum {
	DAY = 3456,
	HOUR = 144,
	WEEK = 8 * DAY,
	MONTH = 30 * DAY,
	YEAR = 12 * MONTH,
	FIRST_YEAR = 886,
	LUNAR_DAYS = 84,
	O_CLOCK_ON = 0x2e,
};

/* 0x10103de0: the moon's fullness in percent, rounded half away from 0. */
static int moon_pct(uint32_t t)
{
	int d = (int)(t / DAY % LUNAR_DAYS);
	double v = (double)(d - 4) * (200.0 / LUNAR_DAYS);
	int r = (int)(v >= 0 ? v + 0.5 : v - 0.5);

	if (d < 4)
		return -r;
	if (d <= 46)
		return r;
	return 200 - r;
}

int tio_now(struct tio_now *out)
{
	double s = mods_game_seconds();
	uint32_t t;

	if (s < 0)
		return 0;
	t = (uint32_t)s;
	out->hour = (int)(t % DAY / HOUR);
	out->minute = (int)(t % HOUR * 60 / HOUR);
	out->weekday = (int)(t % WEEK / DAY);
	out->year = (int)(t / YEAR) + FIRST_YEAR;
	out->month = (int)(t % YEAR / MONTH) + 1;
	out->day = (int)(t % MONTH / DAY) + 1;
	out->moon = (int)(t / DAY / 7 % 12);
	out->moon_pct = moon_pct(t);
	return 1;
}

int tio_clock_on(void)
{
#if defined(FFXI_MODS_CLOCK_OBJ)
	uint32_t o = rd32(FFXI_MODS_CLOCK_OBJ);

	return o && xi_mapped(o + O_CLOCK_ON, 1) ? rd8(o + O_CLOCK_ON) != 0 :
						   -1;
#else
	return -1;
#endif
}

void tio_set_clock(int on)
{
	xi_chat_queue_game(0, on ? "/clock on" : "/clock off");
}
