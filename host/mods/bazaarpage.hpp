/*
 * Bazaar (bazaarpage.cpp): the game's Set Bazaar prices as a screen of the
 * main menu mod (hub.cpp), drawn in its sheet with the menu list. Game
 * thread.
 */
#ifndef MOD_BAZAARPAGE_H
#define MOD_BAZAARPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum BazaarTap {
	BAZAAR_STAY,
	BAZAAR_BACK,
	BAZAAR_CLOSE, /* close the sheet */
};

/* The build can price a bazaar. */
bool bazaar_ready(void);
void bazaar_open(void);
/* Sends the end of pricing when anything is on sale. */
void bazaar_close(void);
void bazaar_frame(void);
void bazaar_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum BazaarTap. */
int bazaar_pointer(int id, int phase, float x, float y);

#endif
