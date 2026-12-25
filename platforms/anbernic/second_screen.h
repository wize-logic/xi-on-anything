/*
 * The second screen of a handheld with two (the RG DS Plus): touch controls
 * for the game on the first. Does nothing on a device with one screen.
 */
#pragma once

#include <SDL3/SDL_video.h>

/*
 * Opens it, once. SDL's video is up and the caller is about to make the
 * game's window: this window comes first so that the game's has the focus.
 * typing: start on the keyboard (the sign-in screen). game_dir is the FINAL
 * FANTASY XI folder, whose art it is drawn with. Call on the game's thread.
 */
void second_screen_open(int typing, const char *game_dir);

/*
 * Puts the game's window, just made, on the first screen. Wayland opens a
 * full screen window wherever it likes otherwise.
 */
void second_screen_game(SDL_Window *game);
