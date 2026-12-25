/*
 * Crash dumps on the card: a CPU exception's registers and callers go to
 * the game's log and to crash.txt before the crash screen (crash_dump.c).
 */
#pragma once

/*
 * Puts the dump first in libogc's panic chain. Call it once the log is
 * open. FFXI_WII_CRASHTEST=<seconds> crashes a thread on purpose that
 * long after, to check the dump on a console.
 */
void xi_crash_dump_install(void);
