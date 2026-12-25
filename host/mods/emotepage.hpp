/*
 * Emotes (emotepage.cpp): the game's Emote List as a grid of keys, a
 * screen of the main menu mod (hub.cpp) drawn in its sheet with the menu
 * list. Game thread.
 */
#ifndef MOD_EMOTEPAGE_H
#define MOD_EMOTEPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum EmoteTap {
	EMOTE_STAY,
	EMOTE_BACK,
	EMOTE_CLOSE, /* close the sheet */
};

/* The build has the game's list. */
bool emote_ready(void);
void emote_open(void);
void emote_close(void);
/* Returns EMOTE_BACK when the game's list closed under the screen. */
int emote_frame(void);
void emote_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum EmoteTap. */
int emote_pointer(int id, int phase, float x, float y);

#endif
