/*
 * Config (settings.cpp): the game's Config pages as one screen of the main
 * menu mod (hub.cpp), drawn in its sheet with the menu list. The pages are
 * on the left; each setting is a row that changes in place. The hub owns
 * the sheet and the page names, and hands the screen the pointers that
 * land on it. Game thread.
 */
#ifndef MOD_SETTINGS_H
#define MOD_SETTINGS_H

#include "imgui.h"

/* In the game's Config menu order; the hub's page names follow it. */
enum ConfigPage {
	CONFIG_GAMEPLAY,
	CONFIG_FILTERS,
	CONFIG_COLORS,
	CONFIG_WINDOWS,
	CONFIG_LOG,
	CONFIG_MISC,
	CONFIG_MISC2,
	CONFIG_MISC3,
	CONFIG_MISC4,
	CONFIG_EFFECTS,
	CONFIG_MOUSE,
	CONFIG_GLOBAL,
	CONFIG_GAMEPAD,
	CONFIG_ADVANCED, /* host/modern.c's, only where it is there */
	CONFIG_PAGES,
};

/* What a tap asks of the hub. */
enum ConfigTap {
	CONFIG_STAY,
	CONFIG_BACK,
	CONFIG_CLOSE, /* close the sheet */
	CONFIG_GAME, /* close the sheet and open config_page()'s game page */
};

/* The build can read and set Config, and the values are the character's. */
bool config_ready(void);
void config_open(int page);
/* Leaving the screen: sends what the game sends when its page closes. */
void config_close(void);
int config_page(void);
/* Reads the page's values. */
void config_frame(void);
/* names and helps: the pages', npages of them, in enum ConfigPage order. */
void config_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
		 const char *const *names, const char *const *helps,
		 int npages);
/* A pointer that went down on the sheet. Returns enum ConfigTap. */
int config_pointer(int id, int phase, float x, float y);

#endif
