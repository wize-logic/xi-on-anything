/*
 * Magic and Abilities (actlist.cpp): the game's magic and ability lists as
 * screens of the main menu mod (hub.cpp), drawn in its sheet with the menu
 * list. The lists of the game's sub-menu are on the left; the list shows as
 * rows with a card for the picked one. Game thread.
 */
#ifndef MOD_ACTLIST_H
#define MOD_ACTLIST_H

#include "imgui.h"

/* ACT_MONSTER: Monstrosity's ability lists, in place of its "mp_mnabi" */
enum ActScreen { ACT_MAGIC, ACT_ABILITIES, ACT_MONSTER, ACT_SCREENS };

/* What a tap asks of the hub. */
enum ActTap {
	ACT_STAY,
	ACT_BACK,
	ACT_CLOSE, /* close the sheet */
	ACT_TRUSTS, /* close the sheet and open the Trust list */
	/* close the sheet and run the game's row for the list (act_row) */
	ACT_GAME,
};

/* The build has the game's checks, and you are in the world. */
bool act_ready(void);
/*
 * Opens a screen on list i: the index of the hub's MAGIC_ROWS or
 * ABILITY_ROWS, in the same order.
 */
void act_open(int screen, int i);
void act_close(void);
void act_frame(void);
void act_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum ActTap. */
int act_pointer(int id, int phase, float x, float y);
/* Escape: steps back inside the screen. False when there is nothing left. */
bool act_escape(void);
/* The screen and list shown, for Recent and the game's rows. */
int act_screen(void);
int act_list(void);

#endif
