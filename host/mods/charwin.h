/*
 * Merit points, job points and a checked player, through the game's own
 * windows (charwin.c), for the screen that draws them (charpage.cpp).
 * Game thread.
 *
 * The game's windows still open and run. charwin reads them and hands
 * them the inputs their keys would. The yes or no before points are
 * spent is answered on the Prompts card (yesno.cpp).
 *
 * XI_MODS_FAKE_MERIT, XI_MODS_FAKE_JOBPOINT and XI_MODS_FAKE_INSPECT
 * show sample data with no game window, log what a tap would do and send
 * nothing. Leaving a fake shows it again 5 s later.
 */
#ifndef MOD_CHARWIN_H
#define MOD_CHARWIN_H

#ifdef __cplusplus
extern "C" {
#endif

enum char_kind { CHAR_NONE, CHAR_MERIT, CHAR_JP, CHAR_INSPECT };

enum {
	CHAR_ROWS = 64,
	CHAR_SIDE = 32,
	CHAR_SLOTS = 16,
	CHAR_TEXT = 96,
	CHAR_HELP = 320,
};

/* A merit or a job point category. Text is UTF-8. */
struct char_row {
	int id;
	int level, max;
	int cost; /* points for the next level; 0 at the most */
	int up, down; /* the game takes a raise, a lower */
	char name[CHAR_TEXT], help[CHAR_HELP];
};

/* A merit category, or a job for job points. */
struct char_side {
	int id;
	int dim; /* the game greys it */
	char name[CHAR_TEXT]; /* merit categories only */
};

struct char_view {
	int kind; /* enum char_kind */
	int leaving; /* char_leave is closing the game's windows */
	int side_on; /* the side entry's id open in the list, -1 none */
	int nside, n;
	struct char_side side[CHAR_SIDE];
	struct char_row row[CHAR_ROWS];
	/* merits */
	int points, limit_mode;
	/* job points, of the job open */
	int jp, spent, cp;
	/* a checked player */
	char who[CHAR_TEXT], jobs[CHAR_TEXT], ls[CHAR_TEXT];
	unsigned int equip[CHAR_SLOTS]; /* item ids, by equipment slot */
};

/* The build has the windows of kind, or its fake is set. */
int char_ready(int kind);
/*
 * Reads what is up and moves the game's windows toward what was asked.
 * Returns the kind shown, CHAR_NONE when none.
 */
int char_read(struct char_view *v);
/* Opens a merit category or a job's job points. */
void char_side(int id);
/* Merits: 0 to earn EXP, 1 to earn limit points (merit2's rows). */
void char_mode(int limit);
/* Raises (up) or lowers a merit, or raises a job point category. */
void char_spend(int id, int up);
/* Closes the windows of the kind shown, as the game's cancel key does. */
void char_leave(void);
/*
 * 1 when Escape went down since the last call, read from the keyboard as
 * the game reads it.
 */
int char_escape_key(void);

#ifdef __cplusplus
}
#endif

#endif
