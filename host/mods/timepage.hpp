/*
 * Current Time (timepage.cpp): the game's /clock line as tiles, with the
 * on-screen clock switch, a screen of the main menu mod (hub.cpp) drawn
 * in its sheet. Game thread.
 */
#ifndef MOD_TIMEPAGE_H
#define MOD_TIMEPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum TimeTap {
	TIME_STAY,
	TIME_BACK,
	TIME_CLOSE, /* close the sheet */
};

/* The build has the game's clock. */
bool time_ready(void);
void time_open(void);
void time_close(void);
void time_frame(void);
void time_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum TimeTap. */
int time_pointer(int id, int phase, float x, float y);

#endif
