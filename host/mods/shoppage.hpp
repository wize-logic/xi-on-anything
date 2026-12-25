/*
 * Shop (shoppage.cpp): an NPC or guild shop as a screen of the main menu
 * mod (hub.cpp). It opens on its own when the game opens a shop, and
 * closes when the shop closes. Buy and Sell, the item list, and the count.
 * The yes or no after the count is the Prompts card's. Game thread.
 */
#ifndef MOD_SHOPPAGE_H
#define MOD_SHOPPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum ShopTap {
	SHOP_STAY,
	SHOP_CLOSE, /* the shop was left: close the sheet */
};

/*
 * The build can run a shop and XI_MODS_GAME_SHOP is not set, or
 * XI_MODS_FAKE_SHOP is set.
 */
bool shoppage_ready(void);
/* The game's shop is up. */
bool shoppage_active(void);
void shoppage_open(void);
void shoppage_close(void);
/* Reads the shop and Escape. Returns enum ShopTap. */
int shoppage_frame(void);
void shoppage_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum ShopTap. */
int shoppage_pointer(int id, int phase, float x, float y);
/* Escape: true when the count was up and was cancelled instead. */
bool shoppage_escape(void);
/* Leaves the shop, as the game's cancel key does. */
void shoppage_leave(void);

#endif
