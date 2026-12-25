/*
 * Changing jobs in your Mog House, as the game's Change Jobs window does
 * (jobio.c). Game thread.
 *
 * jobio_change makes the window's client checks, then answers its
 * question with yes, so the game sends the change and waits for the
 * server as it does after its own window.
 *
 * XI_MODS_FAKE_JOB=1 logs the change instead and keeps it in a copy.
 * With XI_MODS_FAKE_MOGHOUSE=1 the Mog House checks pass anywhere.
 */
#ifndef MOD_JOBIO_H
#define MOD_JOBIO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { JOBIO_JOBS = 22 }; /* job ids 1-22 */

struct jobio {
	int main, sub; /* job ids, 0 for none */
	uint32_t unlocked; /* bit n: job n */
	int level[JOBIO_JOBS + 1];
	int ok; /* in your Mog House and the game takes the change now */
};

int jobio_ready(void);
/*
 * The Mog House menu's checks before any of its rows: your own Mog House,
 * the game's gate and the menu's timer. quiet: no game message.
 */
int jobio_gate(int quiet);
int jobio_fake(void);
int jobio_read(struct jobio *out);
/*
 * Main and sub unlocked, not the same, and not what you have now, and
 * jobio_read's ok. jobio_change makes these checks again, with the game's
 * own message when its gate refuses.
 */
int jobio_can(const struct jobio *j, int main, int sub);
int jobio_change(int main, int sub);
/* The game's question for the change, for main. "" if it has none. */
void jobio_question(int main, char *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif
