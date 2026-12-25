/*
 * Party (partypage.cpp): the game's Party menu as a screen of the main
 * menu mod (hub.cpp), drawn in its sheet with the menu list. The rows of
 * the window the game would open for your party state are on the left;
 * the party's members are beside them. Game thread.
 */
#ifndef MOD_PARTYPAGE_H
#define MOD_PARTYPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum PartyTap {
	PARTY_STAY,
	PARTY_BACK,
	PARTY_CLOSE, /* close the sheet */
	PARTY_GAME, /* close the sheet and open party_game()'s window */
	PARTY_SEARCH, /* open Search as Find Member does */
};

/* The build has the Party menu's state, or XI_MODS_FAKE_PARTY is set. */
bool party_ready(void);
void party_open(void);
void party_close(void);
void party_frame(void);
void party_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum PartyTap. */
int party_pointer(int id, int phase, float x, float y);
/* Escape: true when a question was open and closed instead. */
bool party_escape(void);
/* The game window PARTY_GAME asks for (enum ModPartyWindow). */
int party_game(void);

#endif
