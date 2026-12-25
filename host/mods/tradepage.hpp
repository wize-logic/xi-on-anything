/*
 * Trade (tradepage.cpp): the game's trade window as a screen of the main
 * menu mod (hub.cpp). It opens on its own when a trade opens, however it
 * started, and closes when the trade ends. Both offers side by side, your
 * inventory under them. Game thread.
 */
#ifndef MOD_TRADEPAGE_H
#define MOD_TRADEPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum TradeTap {
	TRADE_STAY,
	TRADE_CLOSE, /* the trade was cancelled: close the sheet */
};

/*
 * The build can run the trade, and XI_MODS_GAME_TRADE is not set; or
 * XI_MODS_FAKE_TRADE is.
 */
bool trade_ready(void);
/* A trade is open: both windows are up. */
bool trade_active(void);
/* XI_MODS_FAKE_TRADE: starts a sample trade. False when it is not set. */
bool trade_fake_start(void);
void trade_open(void);
void trade_close(void);
void trade_frame(void);
void trade_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum TradeTap. */
int trade_pointer(int id, int phase, float x, float y);
/* Escape: true when the count picker was open and closed instead. */
bool trade_escape(void);
/* Cancels the trade, as the game's Cancel does. */
void trade_cancel(void);

#endif
