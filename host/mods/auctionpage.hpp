/*
 * Auction (auctionpage.cpp): the auction house as a screen of the main
 * menu mod (hub.cpp). It opens on its own when the game opens the
 * auction house, and closes when it closes. The yes or no after a price
 * is the Prompts card's. Game thread.
 */
#ifndef MOD_AUCTIONPAGE_H
#define MOD_AUCTIONPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum AuctionTap {
	AUCTION_STAY,
	AUCTION_CLOSE, /* the auction house is closing: close the sheet */
};

/*
 * The build can run the auction house and XI_MODS_GAME_AUCTION is not
 * set, or XI_MODS_FAKE_AUCTION is set.
 */
bool auctionpage_ready(void);
/* The game's auction house is up and not closing. */
bool auctionpage_active(void);
void auctionpage_open(void);
void auctionpage_close(void);
/* Reads the windows and Escape. Returns enum AuctionTap. */
int auctionpage_frame(void);
void auctionpage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum AuctionTap. */
int auctionpage_pointer(int id, int phase, float x, float y);

#endif
