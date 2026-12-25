/*
 * The Blue Mage's set spells, read and changed for the Set Spells card
 * (blucard.cpp) through the game's own windows (bluio.c). Game thread.
 *
 * The game's windows ("bluequip" and the rest) open as always, from the
 * Blue Magic list's sort key. bluio reads the set slots, the points and
 * the learned list, and hands the windows the picks their keys would:
 * a spell, then a slot. Picking the spell a slot holds takes it off.
 * The category filter is the game's own window ("bluesibo"): its rows
 * are pictures with no text, so the card steps aside while it is up.
 *
 * XI_MODS_FAKE_BLU=1 shows sample slots and learned spells with no game
 * window, logs each change and keeps it in a copy. XI_MODS_GAME_BLU=1
 * leaves the game's windows to themselves.
 */
#ifndef MOD_BLUIO_H
#define MOD_BLUIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum { BLU_SLOTS = 20, BLU_MAX = 256 };

struct blu_spell {
	int id; /* spell id, as res_spell */
	int cost; /* blue magic points */
	int slot; /* the slot it is set in, or -1 */
	int row; /* in the game's learned list */
};

struct blu {
	int open; /* the game's set windows are up */
	int usable; /* slots the level allows */
	int used, max; /* points */
	int slot[BLU_SLOTS]; /* spell id, 0 for none */
	int n;
	struct blu_spell spell[BLU_MAX];
	unsigned int menu; /* changes each time the windows open */
	int filtering; /* the game's category filter is up */
};

/* 1 while the game's set windows are open (or the fake is on). */
int blu_read(struct blu *out);
/* Sets learned spell i (in out->spell) into slot `slot`. */
void blu_set(const struct blu *b, int i, int slot);
/* Takes the spell off slot `slot`. */
void blu_remove(const struct blu *b, int slot);
/* Asks the game's "remove all", which asks its question first. */
void blu_remove_all(const struct blu *b);
/* Opens the game's category filter, as the list's filter row does. */
void blu_filter(const struct blu *b);
/*
 * Opens the game's set windows as blusortw's Blue Magic row does, with
 * its job checks. 0 when this build cannot.
 */
int blu_open(void);
/* Closes the game's windows, as their cancel key does. */
void blu_close(void);

#ifdef __cplusplus
}
#endif

#endif
