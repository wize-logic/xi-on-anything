/*
 * Journal (journal.cpp): the game's Missions, Quests and Key Items windows
 * as screens of the main menu mod (hub.cpp), drawn in its sheet with the
 * menu list. The lists are on the left, the picked list's entries in the
 * middle and the picked entry's description on the right. Game thread.
 */
#ifndef MOD_JOURNAL_H
#define MOD_JOURNAL_H

#include "imgui.h"

enum JournalPage { JOURNAL_MISSIONS, JOURNAL_QUESTS, JOURNAL_KEY_ITEMS };

/* What a tap asks of the hub. */
enum JournalTap {
	JOURNAL_STAY,
	JOURNAL_BACK,
	JOURNAL_CLOSE, /* close the sheet */
};

/* The build can read the page's log. */
bool journal_ready(int page);
void journal_open(int page);
void journal_close(void);
void journal_frame(void);
void journal_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum JournalTap. */
int journal_pointer(int id, int phase, float x, float y);

#endif
