/*
 * Draws the bottom screen with the game's own art, read from the player's
 * install (host/ui/datui.h): a window theme, the menus' gauge bar and
 * buttons, and the game's font. It draws on the CPU, into plain texels.
 */
#pragma once

#include <stdint.h>

#include "touch_ui.h"

/*
 * Reads the art from the FINAL FANTASY XI folder. theme is 1 to 8, as in the
 * game's Config. 0 if it is not all there: panel_draw then draws plain boxes.
 */
int panel_art_load(const char *game_dir, int theme);

/* The whole screen, t->w x t->h RGBA texels. */
void panel_draw(struct tui *t, const struct tui_game *game, uint32_t *px);
