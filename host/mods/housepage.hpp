/*
 * View House (housepage.cpp): every storage of the game's View House in
 * one list, with its items beside it, a screen of the main menu mod
 * (hub.cpp) drawn in its sheet. Game thread.
 */
#ifndef MOD_HOUSEPAGE_H
#define MOD_HOUSEPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum HouseTap {
	HOUSE_STAY,
	HOUSE_BACK,
	HOUSE_CLOSE, /* close the sheet, also after a game window opened */
};

/* The build has the game's View House. */
bool house_ready(void);
void house_open(void);
void house_close(void);
void house_frame(void);
void house_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum HouseTap. */
int house_pointer(int id, int phase, float x, float y);

#endif
