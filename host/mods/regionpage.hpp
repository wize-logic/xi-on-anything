/*
 * Region Info (regionpage.cpp): the game's own map for a Region Info row,
 * with touch keys over it. The main menu mod (hub.cpp) shows it in place
 * of its sheet. The map, its boxes and its help line stay the game's.
 * Game thread.
 */
#ifndef MOD_REGIONPAGE_H
#define MOD_REGIONPAGE_H

#include "imgui.h"

/* What a tap or a frame asks of the hub. */
enum RegionTap {
	REGION_STAY,
	REGION_BACK, /* also when the map closed by itself */
	REGION_CLOSE, /* close the sheet */
};

/* The build has the map. */
bool region_ready(void);
/* Opens the row last shown, Conquest the first time. */
void region_open(void);
/* Closes the map as its Escape does. */
void region_close(void);
/* Returns enum RegionTap. */
int region_frame(void);
/* Over the whole screen, w x h. */
void region_draw(ImDrawList *dl, float w, float h, float pt);
/* Every pointer while the map shows. Returns enum RegionTap. */
int region_pointer(int id, int phase, float x, float y);

#endif
