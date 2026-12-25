/*
 * The Puppetmaster's automaton: head, frame and attachments, read and
 * changed for the Attachments card (pupcard.cpp) through the game's own
 * windows (pupio.c). Game thread.
 *
 * The game's windows ("automato" and the rest) open as always. pupio
 * reads the slots, each element's capacity and the owned list, and hands
 * the windows the picks their keys would: an item, then a slot. Picking
 * the attachment a slot holds takes it off. The category filter is the
 * game's own window ("pupsibor"), whose rows are pictures, so the card
 * steps aside while it is up.
 *
 * XI_MODS_FAKE_PUP=1 shows sample parts with no game window, logs each
 * change and keeps it in a copy. XI_MODS_GAME_PUP=1 leaves the game's
 * windows to themselves.
 */
#ifndef MOD_PUPIO_H
#define MOD_PUPIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
	PUP_SLOTS = 14, /* head, frame, then 12 attachments */
	PUP_HEAD = 0,
	PUP_FRAME = 1,
	PUP_ELEMENTS = 8,
	PUP_MAX = 256,
};

struct pup_part {
	int id; /* item id */
	int kind; /* PUP_HEAD, PUP_FRAME, or 2 for an attachment */
	int cost[PUP_ELEMENTS]; /* attachments: capacity per element */
	int slot; /* the slot it is in, or -1 */
	int row; /* in the game's owned list */
};

struct pup {
	int open; /* the game's windows are up */
	int filtering; /* the game's category filter is up */
	int locked; /* the automaton is out: the game refuses changes */
	int slot[PUP_SLOTS]; /* item id, 0 for none */
	int used[PUP_ELEMENTS], max[PUP_ELEMENTS];
	int n;
	struct pup_part part[PUP_MAX];
	unsigned int menu; /* changes each time the windows open */
};

int pup_read(struct pup *out);
/* Puts owned part i (in out->part) in slot `slot`. */
void pup_set(const struct pup *p, int i, int slot);
/* Takes the attachment off slot `slot`. */
void pup_remove(const struct pup *p, int slot);
/* The game's "remove all", which asks its question first. */
void pup_remove_all(const struct pup *p);
/* Opens the game's category filter, as the list's filter row does. */
void pup_filter(const struct pup *p);
/*
 * Opens the game's windows as pupequip's Attachments row does, with its
 * job checks. 0 when this build cannot.
 */
int pup_open(void);
/* Closes the game's windows, as their cancel key does. */
void pup_close(void);

#ifdef __cplusplus
}
#endif

#endif
