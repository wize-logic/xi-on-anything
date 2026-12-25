/*
 * Merit points, job points and a checked player (charpage.cpp), as a
 * screen of the main menu mod (hub.cpp). It opens on its own when the
 * game opens one of their windows, and closes when they close. The yes
 * or no before points are spent is the Prompts card's. Game thread.
 */
#ifndef MOD_CHARPAGE_H
#define MOD_CHARPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum CharTap {
	CHARPAGE_STAY,
	CHARPAGE_CLOSE, /* the windows are closing: close the sheet */
};

/*
 * One of the kinds can run in this build and its XI_MODS_GAME_* is not
 * set, or its XI_MODS_FAKE_* is set.
 */
bool charpage_ready(void);
/*
 * One of the game's windows is up and not closing. Reads them: call it
 * each frame, so their steps run while the sheet is closed too.
 */
bool charpage_active(void);
void charpage_open(void);
void charpage_close(void);
/* Reads Escape. Returns enum CharTap. */
int charpage_frame(void);
void charpage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum CharTap. */
int charpage_pointer(int id, int phase, float x, float y);
/* Closes the game's windows, as their cancel key does. */
void charpage_leave(void);

#endif
