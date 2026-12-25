/*
 * Drawing for mods: rectangles, text and images over the game, in back
 * buffer pixels. A mod adds a draw step, and calls these only from it. The
 * steps run inside the overlay's frame, so they need the addon host (on
 * unless FFXI_ADDONS=0).
 */
#ifndef XI_SVC_DRAW_H
#define XI_SVC_DRAW_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Where a step's drawing goes. */
enum {
	DRAW_UNDER, /* under everything the addons draw */
	DRAW_OVER, /* with the addons' drawing, under their windows */
	DRAW_TOP, /* over every window, such as a pointer */
};

/*
 * name is shown in logs and must outlive the entry. 0, or -1 if full or
 * layer is not one of the above.
 */
int draw_add(const char *name, int layer, void (*fn)(uint32_t w, uint32_t h));
/* Moves the rest of this step's drawing to another layer. */
void draw_layer(int layer);
/* Runs the steps. The addon host calls it inside the overlay's frame. */
void draw_run(uint32_t w, uint32_t h);

/* Colours are 0xAARRGGBB. */
void draw_rect(float x0, float y0, float x1, float y1, uint32_t argb);
struct draw_vert {
	float x, y, u, v; /* u, v: the place on the image, 0 to 1 */
	uint32_t argb;
};
/* n vertices, three a triangle, with an image or plain (0). */
void draw_triangles(uint32_t image, const struct draw_vert *v, uint32_t n);
/*
 * Pixels per point of the window, for drawing w pixels wide: 1 on a
 * desktop at 100%, 2 or 3 on a phone. Sizes in points read the same
 * everywhere.
 */
float draw_points(uint32_t w);
/* Text at size pixels. Returns its width. */
float draw_text(float x, float y, float size, uint32_t argb, const char *utf8);
float draw_text_width(float size, const char *utf8);
/* The same in bold italic. */
float draw_text_bi(float x, float y, float size, uint32_t argb,
		   const char *utf8);
float draw_text_bi_width(float size, const char *utf8);

/* A PNG file, loaded once. 0 if it cannot be read. */
uint32_t draw_image_load(const char *path);
/*
 * An image from w x h R, G, B, A bytes, rows top down. The mod frees it with
 * draw_image_free. 0 on failure.
 */
uint32_t draw_image_new(const uint8_t *rgba, int w, int h);
void draw_image_free(uint32_t image);
void draw_image(uint32_t image, float x0, float y0, float x1, float y1,
		uint32_t argb);

#ifdef __cplusplus
}
#endif

#endif
