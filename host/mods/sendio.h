/*
 * The Delivery Box's send side (sendio.c). Game thread.
 *
 * It takes the inputs the game's send window's keys would: a slot, Send
 * or Cancel, the recipient's name, an item from its list, a count, or an
 * answer about a slot already sent. The name step can also enter the
 * game's cancel delivery mode, where a sent slot asks to be called back.
 *
 * sendio runs the window's steps itself and calls the game's delivery
 * packet functions, in the window's order, with its checks and
 * messages. No game window opens. sendio_frame moves the steps along
 * every frame, also after the screen closes, so leaving still takes the
 * unsent items back. XI_MODS_GAME_SEND=1 opens the game's window instead
 * and hands it the inputs.
 *
 * XI_MODS_FAKE_POST=1 walks the same steps with sample items, logs each
 * input and sends nothing.
 */
#ifndef MOD_SENDIO_H
#define MOD_SENDIO_H

#include <stdint.h>

#include "gamewin.h"
#include "postio.h"

#ifdef __cplusplus
extern "C" {
#endif

enum sendio_step {
	SENDIO_NONE, /* no send window */
	SENDIO_BUSY, /* the game is talking to the server */
	SENDIO_NAME, /* asks for the recipient */
	SENDIO_SLOTS, /* waits for a slot, Send or Cancel */
	SENDIO_ITEMS, /* the item list is up for an empty slot */
	SENDIO_COUNT, /* asks how many of a stack */
	SENDIO_GIL, /* asks how much gil */
	SENDIO_ASK, /* asks about a slot already in the box */
};

/* The window's rows, as the game numbers them. */
enum { SENDIO_ROW_SEND = 9, SENDIO_ROW_CANCEL = 10, SENDIO_ROW_GIL = 11 };

struct sendio_slot {
	int used;
	uint16_t item;
	uint32_t count;
	int label; /* the game's "Recipient (...)" label id, 0 for none */
	char to[POSTIO_NAME]; /* game text */
};

struct sendio {
	int step;
	int cancel_mode; /* the game's cancel delivery mode */
	char to[POSTIO_NAME]; /* the recipient, game text */
	struct sendio_slot slot[POSTIO_SLOTS];
	int count, most; /* SENDIO_COUNT and SENDIO_GIL */
	int ask; /* SENDIO_ASK: its slot, from 0 */
};

int sendio_ready(void);
/* Every frame, screen or not. */
void sendio_frame(void);
/* Our own steps run: the receive side waits. */
int sendio_on(void);
/* Opens the game's send window, as its /sendpost does. */
int sendio_open(void);
void sendio_read(struct sendio *out);
/* The item list's rows while SENDIO_ITEMS; returns how many. */
int sendio_items(struct gamewin_item *out, int max);
/* A row from 1: slots 1-8, or SENDIO_ROW_SEND, _CANCEL or _GIL. */
void sendio_tap(int row);
/* The recipient in game text, or NULL to cancel. */
void sendio_name(const char *name);
/* An item list index, or -1 to cancel. */
void sendio_pick(int index);
/* How many, or 0 to cancel. */
void sendio_count(int n);
/* How much gil, or 0 to cancel. */
void sendio_gil(int n);
/* At the name: the game's cancel delivery mode instead. */
void sendio_cancel_mode(void);
void sendio_answer(int yes);
/* Cancels the window if it waits for us. */
void sendio_close(void);

#ifdef __cplusplus
}
#endif

#endif
