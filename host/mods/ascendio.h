/*
 * Trust Ascension's windows (ascendio.c), for the Ascension card
 * (ascendcard.cpp). Game thread.
 *
 *  - "fe_main": Alter Ego Points and the six alter ego types.
 *  - "fp_cat" and "fp_cat2": the point categories, then their entries.
 *    A raise asks the game's own yes or no, which sends it.
 *  - "fe_equip": one type's ten celestite slots, and the celestite you
 *    own. A change is sent at once, as the game's slots send it.
 *
 * The Status list's Trust Ascension row (statcom2 row 13) opens fe_main.
 *
 * XI_MODS_FAKE_ASCEND=main, points or celest shows that window with
 * sample data, logs each tap and sends nothing.
 */
#ifndef MOD_ASCENDIO_H
#define MOD_ASCENDIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum asc_kind { ASC_NONE, ASC_MAIN, ASC_CATS, ASC_ENTRIES, ASC_CELESTITE };

enum {
	ASC_MAIN_ROWS = 7,
	ASC_CATS_MAX = 8,
	ASC_ENTRIES_MAX = 16,
	ASC_SLOTS = 10,
	ASC_TYPES = 6,
	ASC_OWNED = 256,
	ASC_NAME = 64,
};

struct asc_entry {
	int id;
	int level, most, cost;
	int dim; /* maxed, too dear, or no spending here */
	char name[ASC_NAME]; /* raw game text */
};

struct asc_stone {
	int id; /* celestite id, its item is 0x72f0 + id */
	unsigned int item;
	int dim; /* your level or its type will not take it */
};

struct asc_view {
	int kind; /* enum asc_kind */
	int edit; /* changes are taken here */
	/* main: rows 1 to 7, as the window numbers them, less 1 */
	int main_dim[ASC_MAIN_ROWS];
	/* points */
	int points;
	int ncats;
	struct asc_entry cat[ASC_CATS_MAX];
	int cat_now; /* entries: the category shown */
	int nentries;
	struct asc_entry entry[ASC_ENTRIES_MAX];
	/* celestite */
	int type; /* 0 to 5, fe_main's rows 2 to 7 */
	int slot_level[ASC_SLOTS]; /* 0 locked */
	int slot_id[ASC_SLOTS]; /* 0 empty */
	int nowned;
	struct asc_stone owned[ASC_OWNED];
};

int asc_read(struct asc_view *v);
/* fe_main's row, 1 to 7, as a confirm on it. */
void asc_main_pick(int row);
/* Opens the entries of category id, as fp_cat's confirm does. */
void asc_cat_pick(int id);
/* Asks the game's yes or no to raise entry id, as fp_cat2's confirm does. */
void asc_raise(const struct asc_view *v, int id);
/*
 * Puts celestite id in slot of the type shown, or empties the slot when id
 * is 0 or already there; the game sends it.
 */
void asc_set(const struct asc_view *v, int slot, int id);
/* Shows another alter ego type, 0 to 5. */
void asc_type(int type);
/* Closes the window shown, as the game's cancel key does. */
void asc_back(int kind);

#ifdef __cplusplus
}
#endif

#endif
