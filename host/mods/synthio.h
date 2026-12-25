/*
 * The game's synthesis (synthio.c), for the Synthesis screen
 * (synthpage.cpp). Game thread.
 *
 * sio_synthesize fills the game's trade struct as its own synthesis
 * window does and runs the game's checks and send, so the game builds and
 * sends packet 0x96 itself and handles the result as always. The history
 * is the game's own list of the last ten synthesis results.
 *
 * Every call returns 0, or an empty list, when the build lacks the
 * addresses.
 */
#ifndef MOD_SYNTHIO_H
#define MOD_SYNTHIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	SIO_ITEMS = 8, /* ingredients the game takes */
	SIO_SLOTS = 10, /* inventory slots in the trade struct */
	SIO_HISTORY = 10,
	SIO_CRYSTAL = 8, /* ResItem.type of a crystal */
};

/* One inventory slot and how many of its items go in. */
struct sio_pick {
	int slot, id, count;
};

/* The build can synthesize and read the history. */
int sio_ready(void);
/*
 * Synthesizes the crystal in inventory slot crystal_slot with n picks.
 * Returns 1 when the game sent it, 0 when the game refused (busy, or an
 * item moved or ran out) or the build lacks it. The game prints its own
 * message for a refusal.
 */
int sio_synthesize(int crystal_slot, int crystal_id,
		   const struct sio_pick *picks, int n);

/* A history entry: item ids, 0 for none. */
struct sio_recipe {
	int product, crystal;
	int items[SIO_ITEMS];
	int favorite;
};
/* Up to cap entries, in the order of the game's History list. */
int sio_history(struct sio_recipe *out, int cap);
/* Sets or clears entry i's favorite mark, as the game's Options do. */
int sio_favorite(int i, int on);

#ifdef __cplusplus
}
#endif

#endif
