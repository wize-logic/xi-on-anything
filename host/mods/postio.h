/*
 * The Delivery Box's receive side, as the game's own box window drives it
 * (postio.c). Game thread.
 *
 * postio_open makes the game's checks, with its messages, then asks
 * the server for the box and pulls waiting items into free slots. Take,
 * Dispose and Return send the game's delivery packets and wait for the
 * server's answer; postio_frame moves them along. Only one runs at a
 * time. Everything is refused while a game post window is
 * up, so the game's window and this never drive the box together.
 *
 * XI_MODS_FAKE_POST=1 shows sample items and logs what would be sent.
 */
#ifndef MOD_POSTIO_H
#define MOD_POSTIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	POSTIO_SLOTS = 8,
	POSTIO_NAME = 32,
	POSTIO_GIL = 0xffff, /* the item id of money */
};
enum { POSTIO_RECV = 1, POSTIO_SEND = 2 }; /* the game's box numbers */
enum { POSTIO_TAKE, POSTIO_DISPOSE, POSTIO_RETURN };

struct postio_slot {
	int used, can; /* shown, and Take, Dispose and Return apply */
	uint16_t item;
	uint32_t count;
	char from[POSTIO_NAME]; /* the game's text, not UTF-8 */
};

int postio_ready(void);
int postio_fake(void);
/* A game post window is up. */
int postio_game_window(void);
/* No game post window, in your Mog House, and nothing in flight. */
int postio_idle(void);
/*
 * The game's checks before a post window opens, with its messages: 1 when
 * it may open.
 */
int postio_gate(void);
int postio_open(void);
void postio_close(void);
void postio_frame(void);
int postio_read(int box, struct postio_slot out[POSTIO_SLOTS]);
/* Items still waiting for a free slot. */
int postio_waiting(void);
int postio_act(int what, int slot);
/* Opens the game's send window, as its /sendpost does. */
int postio_send_window(void);

#ifdef __cplusplus
}
#endif

#endif
