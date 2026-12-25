/*
 * Status (statpage.cpp): the game's status window and its Status list
 * (statcom2) as screens of the main menu mod (hub.cpp), drawn in its sheet
 * with the menu list. The pages are on the left, Status first; a page opens
 * beside them. Game thread.
 */
#ifndef MOD_STATPAGE_H
#define MOD_STATPAGE_H

#include "imgui.h"

/* Page 0 is the status window; page i + 1 is the Status list's row i. */
enum { STAT_STATUS, STAT_PAGES = 14 };

/* What a tap asks of the hub. */
enum StatTap {
	STAT_STAY,
	STAT_BACK,
	STAT_CLOSE, /* close the sheet */
	/* close the sheet and run the game's Status row for stat_go() */
	STAT_GAME,
};

/* The build has player data, and you are in the world. */
bool stat_ready(void);
/* Opens on a page: -1 for the last one shown. */
void stat_open(int page);
void stat_close(void);
void stat_frame(void);
/*
 * names and helps: the Status list's rows, in the game's order (13). The
 * pages after Status use them.
 */
void stat_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
	       const char *const *names, const char *const *helps, int n);
/* A pointer that went down on the sheet. Returns enum StatTap. */
int stat_pointer(int id, int phase, float x, float y);
/* A chat log line, for the page that ran /playtime. */
void stat_chat(int mode, const char *text);
int stat_page(void);
/* The page whose game window STAT_GAME asks for. */
int stat_go(void);
/* The page has no screen of its own: open its game window instead. */
bool stat_direct(int page);

#endif
