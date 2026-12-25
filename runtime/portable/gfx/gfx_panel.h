/*
 * A still picture on a second window (gfx_gl.c with GFX_GLES): the touch
 * controls on a handheld's second screen (platforms/anbernic).
 */
#pragma once

#include <stdint.h>

/*
 * Shows w x h RGBA texels on an SDL_Window made with gfx_window_flags. Copies
 * them and returns at once, from any thread. The render thread shows the
 * latest after the game's next frame.
 */
void gfx_panel_show(void *sdl_window, const uint32_t *px, int w, int h);
