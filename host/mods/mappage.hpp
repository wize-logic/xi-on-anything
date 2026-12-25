/*
 * Map (mappage.cpp): the game's area map with touch keys over it, as
 * Region Info has. The main menu mod (hub.cpp) shows it in place of its
 * sheet. The map, its menu and its help line stay the game's. Not in a
 * Mog House, where the row is the game's Mog House menu. Game thread.
 */
#ifndef MOD_MAPPAGE_H
#define MOD_MAPPAGE_H

#include "imgui.h"

/* What a tap or a frame asks of the hub. */
enum MapTap {
	MAP_STAY,
	MAP_BACK, /* also when the map closed by itself */
	MAP_CLOSE, /* close the sheet */
};

/* The build has the map. */
bool map_ready(void);
/* The game's map is up, opened here or by the game. */
bool map_shown(void);
/* Opens the game's map of the area you are in. */
void map_open(void);
/* Closes the map as Escape on its menu does. */
void map_close(void);
/* Returns enum MapTap. */
int map_frame(void);
/* Escape: steps out of the game's map windows, then asks to leave. */
int map_back(void);
/* Over the whole screen, w x h. */
void map_draw(ImDrawList *dl, float w, float h, float pt);
/* Every pointer while the map shows. Returns enum MapTap. */
int map_pointer(int id, int phase, float x, float y);

#endif
