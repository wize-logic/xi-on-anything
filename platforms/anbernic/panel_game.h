/*
 * What the bottom screen shows of the game, and the commands it runs. The
 * game's thread fills a copy a few times a second, and the screen's thread
 * reads that.
 */
#pragma once

#include "touch_ui.h"

/* Starts it. Call on the game's thread. Once is enough. */
void panel_game_start(void);
/* The latest copy. 1 when it is not what out already held. */
int panel_game_read(struct tui_game *out);
/* Runs a chat command at the game's next frame. line stays valid. */
void panel_game_command(const char *line);
