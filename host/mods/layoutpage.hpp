/*
 * Layout and Gardening (layoutpage.cpp): touch keys over the game's own
 * Layout mode and Gardening windows in your Mog House. The main menu mod
 * (hub.cpp) shows it in place of its sheet. The room, the game's windows
 * and its help line stay the game's. Game thread.
 */
#ifndef MOD_LAYOUTPAGE_H
#define MOD_LAYOUTPAGE_H

#include "imgui.h"
#include "mods.h"

/* What a tap or a frame asks of the hub. */
enum LayoutTap {
	LAYOUT_STAY,
	LAYOUT_BACK, /* also when Layout ended, or never began */
	LAYOUT_CLOSE,
};

bool layout_ready(void);
/* Runs the game's Layout row. */
void layout_open(void);
bool garden_ready(void);
/* Runs the game's Gardening row; the rest is as for Layout. */
void garden_open(void);
/* Lets go of every key; the game stays in Layout. */
void layout_close(void);
/* Returns enum LayoutTap. */
int layout_frame(void);
/* Over the whole screen, w x h. *hit: where the keys are. */
void layout_draw(ImDrawList *dl, float w, float h, float pt,
		 struct mod_rect *hit);
/* Every pointer while Layout shows. Returns enum LayoutTap. */
int layout_pointer(int id, int phase, float x, float y);

#endif
