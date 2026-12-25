/*
 * Delivery Box (postpage.cpp): the Mog House's Delivery Box as a screen
 * of the main menu mod (hub.cpp), drawn in its sheet. Game thread.
 */
#ifndef MOD_POSTPAGE_H
#define MOD_POSTPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum PostTap {
	POST_STAY,
	POST_BACK,
	POST_CLOSE,
	POST_GAME, /* the game's send window opened: close the sheet */
};

bool post_ready(void);
void post_open(void);
void post_close(void);
void post_frame(void);
void post_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* Escape: true while typing, when it only ends the typing. */
bool post_escape(void);
/* A pointer that went down on the sheet. Returns enum PostTap. */
int post_pointer(int id, int phase, float x, float y);

#endif
