/*
 * Macros (macropage.cpp): the game's macros of the current set as a
 * screen of the main menu mod (hub.cpp), drawn in its sheet with the menu
 * list. Game thread.
 */
#ifndef MOD_MACROPAGE_H
#define MOD_MACROPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum MacroTap {
	MACRO_STAY,
	MACRO_BACK,
	MACRO_CLOSE, /* close the sheet */
};

/* The build can edit the macros. */
bool macro_ready(void);
void macro_open(void);
/* Edit Equip. Set: the build can write sets, and shows them after open. */
bool macro_sets_ready(void);
void macro_show_sets(void);
void macro_close(void);
void macro_frame(void);
/*
 * Every frame, whether the screen is up or not: hands the game back after
 * its own macro windows.
 */
void macro_watch(void);
void macro_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum MacroTap. */
int macro_pointer(int id, int phase, float x, float y);

#endif
