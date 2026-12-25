/*
 * Monstrosity's windows (monio.c), for the Monstrosity card (moncard.cpp)
 * and the main menu mod (hub.cpp, actlist.cpp). Game thread.
 *
 *  - "mp_dead": the choice after a K.O., to retry in the same area or end
 *    the bout. A pick goes to the window's own input.
 *  - "mp_invnt", Customize's list, on one of its three sources:
 *     - species: a pick goes to the list's own input, which asks the
 *       game's yes or no when the family changes;
 *     - instincts: a pick puts one in a slot, or takes it out, as the
 *       game's slot grid does, within the instinct points;
 *     - names: a pick sets one of the name's two words.
 *    Customize's window "mp_cstm" sends each change on its next frame.
 *  - "mp_mnabi", the Abilities row of the Monstrosity menu: our ability
 *    lists open in its place.
 *
 * XI_MODS_FAKE_MONSTER shows sample data, logs each pick and sends
 * nothing: dead, cust (species), inst (instincts) or name show that
 * window; abil opens the monster lists from our Abilities rows; menu
 * makes our main menu act as in Monstrosity.
 */
#ifndef MOD_MONIO_H
#define MOD_MONIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum mon_kind { MON_NONE, MON_DEAD, MON_SPECIES, MON_INSTINCTS, MON_NAME };

enum { MON_ROWS = 512, MON_SLOTS = 12, MON_FAMILIES = 19, MON_PARTS = 2 };

/* mp_dead's rows, as the window numbers them */
enum mon_dead { MON_RETRY = 1, MON_END = 2 };

struct mon_row {
	int index; /* in the game's list */
	/* species: its item id from 0xf000; instincts: from 0x7400 */
	unsigned int item;
	int word; /* names: the word's number, 0 for none */
	int cost; /* instincts: its points */
	int dim; /* the game refuses it */
	int now; /* species: you are it; instincts: in a slot; names: a word */
};

struct mon_view {
	int kind; /* enum mon_kind */
	int n;
	struct mon_row row[MON_ROWS];
	int family; /* species and instincts: the list's family, -1 all */
	int feretory; /* changes are taken only in the Feretory */
	/* instincts */
	unsigned int slot[MON_SLOTS]; /* item ids, 0 empty */
	int used, most; /* instinct points */
	int remove_all; /* the list's row that removes them all, or -1 */
	/* names */
	int part; /* the word being picked, 0 or 1 */
	int words[MON_PARTS]; /* the name you have */
};

int mon_read(struct mon_view *v);
/* Picks MON_RETRY or MON_END after a K.O. */
void mon_dead_pick(int row);
/* Picks species row `index`, as a confirm on the list does. */
void mon_species_pick(int index);
/* Shows family 1 to MON_FAMILIES on the species and instinct lists, or -1
 * for all, as the game's family filter does.
 */
void mon_family(int family);
/*
 * Puts instinct `item` in slot (0 to 11), or takes it out when the slot
 * holds it already. 0 when the game refuses: it is in another slot, or
 * the points run out.
 */
int mon_instinct_set(int slot, unsigned int item);
/* The list's Remove All row, which asks the game's yes or no. */
void mon_instinct_remove_all(const struct mon_view *v);
/* Picks which of the name's words the list sets. */
void mon_name_part(int part);
void mon_name_pick(int word);
/* Word n of the names, raw game text from the client. */
void mon_word(int n, char *out, unsigned int cap);
/* Closes the list shown, as the game's cancel key does. */
void mon_cancel(int kind);

/* 1 in Monstrosity, or with XI_MODS_FAKE_MONSTER=menu. */
int mon_active(void);
/* 1 with XI_MODS_FAKE_MONSTER=menu: Monstrosity's menu without its data. */
int mon_menu_fake(void);
/*
 * Monstrosity's Equipment row, Customization: the game's row, or with
 * XI_MODS_FAKE_MONSTER=menu the fake species list. 0 to run the game's.
 */
int mon_customize_fake(void);

/*
 * blocks.c, as the game opens "mp_mnabi": 1 when our lists open in its
 * place. The main menu mod takes the request with mon_take_abilities().
 */
int mon_abilities_ask(void);
int mon_take_abilities(void);
/* XI_MODS_FAKE_MONSTER=abil or menu: our Abilities rows open the monster
 * lists.
 */
int mon_abilities_fake(void);

#ifdef __cplusplus
}
#endif

#endif
