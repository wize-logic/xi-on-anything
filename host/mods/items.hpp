/*
 * Items (items.cpp): the game's Items window as a screen of the main menu
 * mod (hub.cpp), drawn in its sheet with the menu list. Every bag is on
 * the left; the bag shows as a grid of icons with a card for the picked
 * item. Switch opens a second screen that moves items between Inventory
 * and another bag. Game thread.
 */
#ifndef MOD_ITEMS_H
#define MOD_ITEMS_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum ItemsTap {
	ITEMS_STAY,
	ITEMS_BACK,
	ITEMS_CLOSE, /* close the sheet */
	ITEMS_EQUIP, /* close the sheet and open Equipment */
	ITEMS_GAME, /* close the sheet and open the game's Items window */
};

/* The build can send the item packets, and the bags are there. */
bool items_ready(void);
void items_open(void);
void items_close(void);
/* Reads the bags. */
void items_frame(void);
void items_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum ItemsTap. */
int items_pointer(int id, int phase, float x, float y);
/* Escape: steps back inside the screen. False when there is nothing left. */
bool items_escape(void);

#endif
