/*
 * Linkshell (lspage.cpp): the game's Linkshell menu as a screen of the main
 * menu mod (hub.cpp), drawn in its sheet with the menu list. Your linkshell
 * items are on the left; the rows the game shows for the picked one, its
 * Link List and Name Link are beside them. Game thread.
 */
#ifndef MOD_LSPAGE_H
#define MOD_LSPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum LsTap {
	LS_STAY,
	LS_BACK,
	LS_CLOSE, /* close the sheet */
};

/* The build has the Linkshell menu's data, or XI_MODS_FAKE_LS is set. */
bool ls_ready(void);
void ls_open(void);
void ls_close(void);
void ls_frame(void);
void ls_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum LsTap. */
int ls_pointer(int id, int phase, float x, float y);
/* Escape: true when a question or Name Link was open and closed instead. */
bool ls_escape(void);

#endif
