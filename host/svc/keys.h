/*
 * The input service (keys.c). Every SDL event reaches it first, through
 * user32_event_hook (user32.c). An optional layer (the addon host's overlay)
 * sees input before anyone else and may take it. Then come binds, then key
 * and mouse events on the bus (events.h).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * A layer over the game, such as an overlay. Each returns 1 when it takes
 * the input. wants_mouse says whether the pointer is over it now.
 */
struct xi_input_layer {
	int (*mouse)(int msg, int x, int y, int delta);
	int (*key)(uint32_t scancode, int down, uint32_t dik);
	int (*text)(const char *utf8);
	void (*focus)(int on);
	void (*mouse_leave)(void);
	int (*wants_mouse)(void);
};

/* Installs the input hooks. Call once, before the game starts. */
void xi_input_init(void);
/* At most one layer. NULL takes it away. */
void xi_input_set_layer(const struct xi_input_layer *layer);
/* Called when the player closes the window, before the game ends. */
void xi_input_on_quit(void (*fn)(void));

/*
 * xi_ui_scale is the size of the addons' pixel in back buffer pixels
 * (Config > Interface > Addons, modern_addon_scale). xi_ui_size is the
 * screen in addon pixels: the back buffer's size over the scale. Addons
 * draw, place and get the mouse in these units. The overlay scales them
 * up as it draws (gui.cpp).
 */
float xi_ui_scale(void);
void xi_ui_size(uint32_t *w, uint32_t *h);
/* A point in window coordinates (window ww x wh), in the addons' pixels. */
void xi_window_to_ui(float px, float py, int ww, int wh, float *x, float *y);

/*
 * Binds in Ashita's /bind or Windower's bind syntax, with key text like
 * "^!f1". Returns 1 if parsed.
 */
int xi_bind(const char *key, const char *command, int down_too);
int xi_unbind(const char *key);
void xi_bind_list(void);
/* DIK key state as the game last read it. */
int xi_key_down(uint32_t dik);
/*
 * The DIK code of a key name as binds take it ("enter", "numpad5", "f1",
 * or "0x1C" for a DIK code). -1 if unknown.
 */
int xi_key_code(const char *name);
/*
 * Presses (down 1) or releases a key for the game, as the keyboard would,
 * whether or not the window has focus.
 */
void xi_key_inject(uint32_t dik, int down);
/*
 * Presses or releases a test gamepad button: a b x y lb rb lt rt back
 * start guide ls rs up down left right. The pad is an SDL virtual Xbox
 * pad, attached on first use, or at start with FFXI_TEST_PAD set. Returns
 * 0 for no such button.
 */
int xi_pad_inject(const char *name, int down);

#ifdef __cplusplus
}
#endif
