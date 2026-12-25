/*
 * The game's mission, quest and key item logs (journalio.c), for the
 * journal screens (journal.cpp). Game thread.
 *
 * The packets 0x55 and 0x56 fill these at login and zone-in; the game's
 * windows only read them. Where the game decides what a list shows, these
 * ask the game's own code, so the screens show what its windows show.
 * Text comes back in game text (res_utf8 turns it into UTF-8).
 *
 * Every call returns 0, or an empty list, when the build lacks the
 * addresses.
 */
#ifndef MOD_JOURNALIO_H
#define MOD_JOURNALIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	JIO_MISSION_LISTS = 15, /* the game's table order */
	JIO_QUEST_AREAS = 11,
	/* jio_mission_current, as the game's list rows */
	JIO_NOT_ALLOWED = -3, /* another nation's list */
	JIO_NONE = -4,
};

/* The build has the logs. */
int jio_ready(void);
/* The quest and mission logs have all arrived. */
int jio_log_ready(void);
/* 0 San d'Oria, 1 Bastok, 2 Windurst. */
int jio_nation(void);

/*
 * Missions, by list (0-14). shown: the game's list steps to it (the
 * expansion is owned, and The Voracious Resurgence once it opens).
 * current: the entry under "Current:", or JIO_NOT_ALLOWED or JIO_NONE.
 * done: the entry is under "Completed:".
 */
int jio_mission_shown(int list);
int jio_mission_count(int list);
int jio_mission_current(int list);
int jio_mission_done(int list, int entry);
int jio_mission_title(int list, int entry, char *out, int cap);
int jio_mission_text(int list, int entry, char *out, int cap);

/* Quests, by area (0-10), as the game's Current and Completed lists. */
int jio_quest_count(int area);
int jio_quest_current(int area, int entry);
int jio_quest_done(int area, int entry);
/* The title keeps the game's leading '+' for a repeatable quest. */
int jio_quest_title(int area, int entry, char *out, int cap);
int jio_quest_text(int area, int entry, char *out, int cap);

/* The figures under the game's Quests window and its Records of Eminence. */
struct jio_totals {
	int roe_now, roe_max; /* Current n/max */
	int vanabout; /* the Vana'Bout row is open */
	uint32_t sparks, accolades, deeds, plaudits, completed;
};
int jio_totals(struct jio_totals *t);
/*
 * Unity accolades, as ut_point draws them (0x1014da00). 0 until the
 * server has sent the data.
 */
int jio_accolades(uint32_t *n);
/*
 * Key items, in the game's list order. Entries named "-..." end a
 * category and name it (jio_ki_entry returns 1 for them). The entries
 * before the first are the first category.
 */
int jio_ki_count(void);
int jio_ki_entry(int i, int *id, char *name, int cap);
int jio_ki_owned(int id);
int jio_ki_seen(int id);
/* The game's Examine Yes: marks id seen and tells the server. */
int jio_ki_examine(int id);

#ifdef __cplusplus
}
#endif
#endif
