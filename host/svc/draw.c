#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../addons/d3d_ffi.h"
#include "draw.h"

#define STEPS_MAX 32
#define IMAGES_MAX 256
#define FONT "Arial"
#define SRC_ALPHA 5 /* D3DBLEND_SRCALPHA */
#define INV_SRC_ALPHA 6 /* D3DBLEND_INVSRCALPHA */
#define MAX_VERTS 384 /* a draw's, a multiple of 3 */
/* Gui texture ids for mods' images, apart from the addons' own. */
#define IMAGE_ID_BASE 0x7D000000u
/* Ids for images made from pixels. Each is used once. */
#define MADE_ID_BASE 0x7D800000u

static struct {
	const char *name;
	int layer;
	void (*fn)(uint32_t w, uint32_t h);
} g_steps[STEPS_MAX];
static int g_nsteps;

static struct {
	char path[512];
	uint32_t id;
} g_images[IMAGES_MAX];
static int g_nimages;

int draw_add(const char *name, int layer, void (*fn)(uint32_t w, uint32_t h))
{
	for (int i = 0; i < g_nsteps; ++i)
		if (g_steps[i].fn == fn)
			return 0;
	if (g_nsteps == STEPS_MAX || layer < DRAW_UNDER || layer > DRAW_TOP)
		return -1;
	g_steps[g_nsteps].name = name;
	g_steps[g_nsteps].layer = layer;
	g_steps[g_nsteps++].fn = fn;
	return 0;
}

void draw_layer(int layer)
{
	xi_gui_d3d_layer(layer);
}

void draw_run(uint32_t w, uint32_t h)
{
	for (int i = 0; i < g_nsteps; ++i) {
		xi_gui_d3d_layer(g_steps[i].layer);
		g_steps[i].fn(w, h);
	}
	xi_gui_d3d_layer(DRAW_OVER);
}

void draw_triangles(uint32_t image, const struct draw_vert *v, uint32_t n)
{
	XiD3DVert out[MAX_VERTS];

	for (uint32_t at = 0; at < n;) {
		uint32_t k = n - at < MAX_VERTS ? n - at : MAX_VERTS;

		for (uint32_t i = 0; i < k; ++i, ++at) {
			out[i].x = v[at].x;
			out[i].y = v[at].y;
			out[i].u = v[at].u;
			out[i].v = v[at].v;
			out[i].argb = v[at].argb;
		}
		xi_gui_d3d_triangles(image, out, k, 1, SRC_ALPHA,
				     INV_SRC_ALPHA);
	}
}

static void quad(uint32_t tex, float x0, float y0, float x1, float y1,
		 uint32_t argb)
{
	XiD3DVert v[6] = {
		{ x0, y0, 0, 0, argb }, { x1, y0, 1, 0, argb },
		{ x1, y1, 1, 1, argb }, { x0, y0, 0, 0, argb },
		{ x1, y1, 1, 1, argb }, { x0, y1, 0, 1, argb },
	};

	xi_gui_d3d_triangles(tex, v, 6, 1, SRC_ALPHA, INV_SRC_ALPHA);
}

void draw_rect(float x0, float y0, float x1, float y1, uint32_t argb)
{
	quad(0, x0, y0, x1, y1, argb);
}

/* bi: bold italic. show: draw it, not only measure. Returns the width. */
static float text(float x, float y, float size, uint32_t argb, const char *utf8,
		  int bi, int show)
{
	float w = 0, h = 0;

	xi_gui_d3d_text(FONT, size, bi, bi, utf8, strlen(utf8), x, y, argb, &w,
			&h, show);
	return w;
}

float draw_text(float x, float y, float size, uint32_t argb, const char *utf8)
{
	return text(x, y, size, argb, utf8, 0, 1);
}

float draw_text_width(float size, const char *utf8)
{
	return text(0, 0, size, 0, utf8, 0, 0);
}

float draw_text_bi(float x, float y, float size, uint32_t argb,
		   const char *utf8)
{
	return text(x, y, size, argb, utf8, 1, 1);
}

float draw_text_bi_width(float size, const char *utf8)
{
	return text(0, 0, size, 0, utf8, 1, 0);
}

static uint32_t upload(const char *path, uint32_t id)
{
	FILE *f = fopen(path, "rb");
	XiImageInfo info;
	uint8_t *file, *px = NULL;
	long n;

	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	file = n > 0 ? malloc((size_t)n) : NULL;
	if (file && fread(file, 1, (size_t)n, f) == (size_t)n)
		px = xi_image_decode(file, (size_t)n, &info);
	fclose(f);
	free(file);
	if (!px)
		return 0;
	if (!xi_gui_d3d_texture_new(id, (int)info.width, (int)info.height)) {
		free(px);
		return 0;
	}
	xi_gui_d3d_texture_upload(id, px, 0, 0, (int)info.width,
				  (int)info.height, 4 * (int)info.width);
	free(px);
	return id;
}

uint32_t draw_image_load(const char *path)
{
	for (int i = 0; i < g_nimages; ++i)
		if (!strcmp(g_images[i].path, path))
			return g_images[i].id;
	if (g_nimages == IMAGES_MAX || strlen(path) >= sizeof(g_images[0].path))
		return 0;
	snprintf(g_images[g_nimages].path, sizeof(g_images[0].path), "%s",
		 path);
	g_images[g_nimages].id = upload(path, IMAGE_ID_BASE + g_nimages);
	return g_images[g_nimages++].id;
}

uint32_t draw_image_new(const uint8_t *rgba, int w, int h)
{
	static uint32_t made;
	uint32_t id = MADE_ID_BASE + made;
	size_t n = (size_t)w * (size_t)h * 4;
	uint8_t *bgra;

	if (w <= 0 || h <= 0)
		return 0;
	bgra = malloc(n);
	if (!bgra)
		return 0;
	for (size_t i = 0; i < n; i += 4) {
		bgra[i] = rgba[i + 2];
		bgra[i + 1] = rgba[i + 1];
		bgra[i + 2] = rgba[i];
		bgra[i + 3] = rgba[i + 3];
	}
	if (xi_gui_d3d_texture_new(id, w, h)) {
		xi_gui_d3d_texture_upload(id, bgra, 0, 0, w, h, 4 * w);
		++made;
	} else {
		id = 0;
	}
	free(bgra);
	return id;
}

void draw_image_free(uint32_t image)
{
	if (image)
		xi_gui_d3d_texture_free(image);
}

void draw_image(uint32_t image, float x0, float y0, float x1, float y1,
		uint32_t argb)
{
	if (image)
		quad(image, x0, y0, x1, y1, argb);
}

float draw_points(uint32_t w)
{
	SDL_Window *win = SDL_GetKeyboardFocus();
	int pw = 0;
	float ds;

	if (!win || !SDL_GetWindowSizeInPixels(win, &pw, NULL) || pw <= 0)
		return 1;
	ds = SDL_GetWindowDisplayScale(win);
	if (ds <= 0)
		ds = 1;
	return (float)w / ((float)pw / ds);
}
