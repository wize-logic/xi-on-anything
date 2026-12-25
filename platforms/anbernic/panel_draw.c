/*
 * The bottom screen's drawing. See panel_draw.h.
 *
 * The art and its places are the sign-in screen's (host/signin/signin.c):
 * theme windows from ROM/0/14..21.DAT, the font and gauge from ROM/0/1.DAT,
 * the lobby's button from ROM/119/50.DAT.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panel_draw.h"
#include "ui/datui.h"
#include "vfs.h"

enum { MAX_IMAGES = 8, FONT_ROWS = 48 };

static struct {
	int ready;
	struct {
		char name[12];
		DatImage px;
	} image[MAX_IMAGES];
	int nimages;
	DatSheet win00;
	UiFont font;
} g_art;

struct canvas {
	uint32_t *px;
	int w, h;
};

static const uint8_t WHITE[4] = { 255, 255, 255, 255 },
		     DIM[4] = { 150, 158, 190, 255 },
		     GOLD[4] = { 255, 200, 96, 255 },
		     SHADE[4] = { 0, 0, 0, 200 };

/* --- the art --- */

static int open_dat(const char *game_dir, const char *name, DatFile *f)
{
	char path[1024];

	snprintf(path, sizeof(path), "%s/%s", game_dir, name);
	vfs_match_case(path);
	return dat_read(path, f);
}

static int add_image(const DatFile *f, const char *category, const char *name)
{
	const int n = g_art.nimages;

	if (n == MAX_IMAGES ||
	    !dat_image(f, category, name, &g_art.image[n].px))
		return 0;
	snprintf(g_art.image[n].name, sizeof(g_art.image[n].name), "%s", name);
	g_art.nimages++;
	return 1;
}

/*
 * The font's letters without their dark outline, as alpha on white, so that
 * any color goes on them. Only the rows with ASCII are kept: all of it is
 * 8 MB.
 */
static int add_font(const DatFile *f)
{
	const int n = g_art.nimages;
	DatImage *m = &g_art.image[n].px;

	if (!add_image(f, "font", "moji"))
		return 0;
	if (!ui_font(m, &g_art.font) || m->h < FONT_ROWS)
		return 0;
	m->h = FONT_ROWS;
	uint8_t *small = (uint8_t *)realloc(m->rgba, (size_t)m->w * m->h * 4);

	if (small)
		m->rgba = small;
	for (size_t i = 0; i < (size_t)m->w * m->h; ++i) {
		uint8_t *p = m->rgba + i * 4;
		int a = (p[0] - 60) * 255 / (173 - 60);

		a = a < 0 ? 0 : a > 255 ? 255 : a;
		p[3] = (uint8_t)(a * p[3] / 255);
		memset(p, 255, 3);
	}
	return 1;
}

int panel_art_load(const char *game_dir, int theme)
{
	static const char *const FRAME[] = { "newtex", "corner", "hfr1",
					     "vfr1" };
	char name[32];
	DatFile f;
	int ok;

	if (g_art.ready || !open_dat(game_dir, "ROM/0/1.DAT", &f))
		return g_art.ready;
	ok = add_font(&f) && add_image(&f, "menu", "gauge");
	dat_free(&f);
	snprintf(name, sizeof(name), "ROM/0/%d.DAT",
		 13 + (theme >= 1 && theme <= 8 ? theme : 1));
	if (!ok || !open_dat(game_dir, name, &f))
		return 0;
	for (int i = 0; i < 4; ++i)
		ok = ok && add_image(&f, "menu", FRAME[i]);
	ok = ok && dat_sheet(&f, "win00", &g_art.win00);
	dat_free(&f);
	if (!ok || !open_dat(game_dir, "ROM/119/50.DAT", &f))
		return 0;
	ok = add_image(&f, "menu", "b1n");
	dat_free(&f);
	g_art.ready = ok;
	return ok;
}

/* --- quads --- */

static const DatImage *find_image(const char *name)
{
	for (int i = 0; i < g_art.nimages; ++i)
		if (!strcmp(g_art.image[i].name, name))
			return &g_art.image[i].px;
	return NULL;
}

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* Where a row or column of a quad reads its picture, filtered. */
struct step {
	int a, b; /* the two texels */
	int k; /* how much of the second, of 256 */
};

enum { MAX_ACROSS = 4096 };

/*
 * n steps from u0 to u1 over size texels. A quad inside its picture stays
 * inside its own texels: the font's neighbors must not show at the edges.
 */
static void make_steps(struct step *s, int n, float from, float per, float u0,
		       float u1, int size)
{
	const float lo = fminf(u0, u1), hi = fmaxf(u0, u1);
	const int tiled = hi > (float)size;

	for (int i = 0; i < n; ++i) {
		float u = from + per * (float)i - 0.5f;

		if (!tiled)
			u = clampf(u, lo, hi - 1);
		const int at = (int)floorf(u);

		s[i].k = (int)((u - (float)at) * 256);
		s[i].a = (at % size + size) % size;
		s[i].b = (s[i].a + 1) % size;
	}
}

static uint32_t blend(uint32_t under, const int over[4], int how)
{
	const int a = over[3] + (over[3] >> 7); /* 0 to 256 */
	uint32_t out = 0xFF000000u;

	for (int c = 0; c < 3; ++c) {
		int d = (int)(under >> (8 * c) & 255);

		if (how == UI_BLEND_ADD)
			d += over[c] * a >> 8;
		else if (how == UI_BLEND_SUBTRACT)
			d -= over[c] * a >> 8;
		else
			d += (over[c] - d) * a >> 8;
		d = d < 0 ? 0 : d > 255 ? 255 : d;
		out |= (uint32_t)d << (8 * c);
	}
	return out;
}

static void draw_quad(const struct canvas *c, const UiQuad *q)
{
	static struct step across[MAX_ACROSS]; /* one thread draws */
	const DatImage *m = find_image(q->image);
	const float w = q->x1 - q->x0, h = q->y1 - q->y0;

	if (!m || w <= 0 || h <= 0 || c->w > MAX_ACROSS)
		return;
	const int x0 = (int)fmaxf(0, ceilf(q->x0 - 0.5f)),
		  y0 = (int)fmaxf(0, ceilf(q->y0 - 0.5f)),
		  x1 = (int)fminf((float)c->w, ceilf(q->x1 - 0.5f)),
		  y1 = (int)fminf((float)c->h, ceilf(q->y1 - 0.5f));
	const float du = (q->u1 - q->u0) / w, dv = (q->v1 - q->v0) / h;

	make_steps(across, x1 - x0, q->u0 + ((float)x0 + 0.5f - q->x0) * du, du,
		   q->u0, q->u1, (int)m->w);
	for (int y = y0; y < y1; ++y) {
		const int ty = (int)(((float)y + 0.5f - q->y0) / h * 256);
		int left[4], right[4];
		struct step down;

		make_steps(&down, 1, q->v0 + ((float)y + 0.5f - q->y0) * dv, 0,
			   q->v0, q->v1, (int)m->h);
		for (int i = 0; i < 4; ++i) {
			left[i] = q->color[0][i] * (256 - ty) +
				  q->color[2][i] * ty;
			right[i] = q->color[1][i] * (256 - ty) +
				   q->color[3][i] * ty;
		}
		const uint8_t *top = m->rgba + 4 * (size_t)down.a * m->w,
			      *low = m->rgba + 4 * (size_t)down.b * m->w;

		for (int x = x0; x < x1; ++x) {
			const struct step *s = &across[x - x0];
			const int tx = (x - x0) * 256 / (x1 - x0);
			int t[4];

			for (int i = 3; i >= 0; --i) {
				const int u = top[4 * s->a + i] * (256 - s->k) +
					      top[4 * s->b + i] * s->k,
					  v = low[4 * s->a + i] * (256 - s->k) +
					      low[4 * s->b + i] * s->k;
				const int px =
					(u * (256 - down.k) + v * down.k) >> 16;
				const int col = (left[i] * (256 - tx) +
						 right[i] * tx) >>
						16;

				t[i] = px * (col + (col >> 7)) >> 8;
				if (i == 3 && !t[3])
					break;
			}
			if (!t[3])
				continue;
			uint32_t *d = &c->px[y * c->w + x];
			*d = blend(*d, t, q->blend);
		}
	}
}

static void tint(UiQuad *q, const uint8_t rgba[4])
{
	for (int v = 0; v < 4; ++v)
		memcpy(q->color[v], rgba, 4);
}

/* --- the game's pieces --- */

static void plain_box(const struct canvas *c, const struct tui_rect *r, int lit)
{
	for (int y = r->y; y < r->y + r->h; ++y)
		for (int x = r->x; x < r->x + r->w; ++x)
			c->px[y * c->w + x] = lit ? 0xFF3C8CC4u : 0xFF54322Cu;
}

/* A window of the game's, in the theme. */
static void window(const struct canvas *c, const struct tui_rect *r,
		   int focused)
{
	/* the sheet's sprites in ui_window's order */
	static const int SPRITE[] = { 0, 1, 3, 6, 8, 2, 7, 4, 5 };
	UiQuad q[UI_WINDOW_QUADS];
	unsigned int n;

	if (!g_art.ready) {
		plain_box(c, r, focused);
		return;
	}
	n = ui_window(&g_art.win00, (float)r->x, (float)r->y, (float)r->w,
		      (float)r->h, 1, focused, q);
	for (unsigned int i = 0; i < n; ++i) {
		const int s = i ? SPRITE[i] : focused ? 9 : 0;
		const DatPart *p = g_art.win00.sprites[s].parts;

		for (int j = 0; j < 16; ++j) {
			const int v = p->color[j / 4][j % 4] * 2;

			q[i].color[j / 4][j % 4] = (uint8_t)(v > 255 ? 255 : v);
		}
		q[i].blend = (uint8_t)ui_part_blend(p);
		draw_quad(c, &q[i]);
	}
}

/* Text at x, y (the top of its line), cut to fit wide pixels (0: no limit). */
static void text(const struct canvas *c, const char *s, float x, float y,
		 float scale, float wide, const uint8_t rgba[4])
{
	UiQuad q[96];
	unsigned int n;

	if (!g_art.ready)
		return;
	for (int pass = 0; pass < 2; ++pass) {
		const float d = pass ? 0 : scale;

		n = ui_text(&g_art.font, s, x + d, y + d, scale,
			    pass ? rgba : SHADE, q, 96);
		for (unsigned int i = 0; i < n; ++i)
			if (wide <= 0 || q[i].x1 <= x + wide + 8 * scale)
				draw_quad(c, &q[i]);
	}
}

static float text_width(const char *s, float scale)
{
	return g_art.ready ? ui_text_width(&g_art.font, s, scale) : 0;
}

static void text_right(const struct canvas *c, const char *s, float right,
		       float y, float scale, const uint8_t rgba[4])
{
	text(c, s, right - text_width(s, scale), y, scale, 0, rgba);
}

/* Centered in a box, made smaller when it is too wide. */
static void text_center(const struct canvas *c, const char *s,
			const struct tui_rect *r, float scale,
			const uint8_t rgba[4])
{
	const float room = (float)(r->w - 8);
	float w = text_width(s, scale);

	if (w > room) {
		scale *= room / w;
		w = room;
	}
	text(c, s, (float)r->x + ((float)r->w - w) / 2,
	     (float)r->y + ((float)r->h - 16 * scale) / 2, scale, 0, rgba);
}

/*
 * The menus' bar ("gauge", texels 9 to 63 across, 9 to 15 down): its ends
 * as they are, the part up to percent in a color, the rest dark.
 */
static void gauge(const struct canvas *c, float x, float y, float w, float k,
		  int percent, const uint8_t rgba[4])
{
	static const uint8_t EMPTY[4] = { 40, 44, 66, 255 };
	const float end = 3 * k, h = 6 * k;
	const float full = (w - 2 * end) * clampf((float)percent, 0, 100) / 100;
	UiQuad q = { .y0 = y, .y1 = y + h, .v0 = 9, .v1 = 15, .image = "gauge" };

	if (!g_art.ready)
		return;
	q.x0 = x + end;
	q.x1 = x + w - end;
	q.u0 = 26;
	q.u1 = 38;
	tint(&q, EMPTY);
	draw_quad(c, &q);
	q.x1 = q.x0 + full;
	q.u1 = 26 + 12 * full / (w - 2 * end);
	tint(&q, rgba);
	draw_quad(c, &q);
	tint(&q, WHITE);
	q.x0 = x;
	q.x1 = x + end;
	q.u0 = 9;
	q.u1 = 12;
	draw_quad(c, &q);
	q.x0 = x + w - end;
	q.x1 = x + w;
	q.u0 = 60;
	q.u1 = 63;
	draw_quad(c, &q);
}

/*
 * The lobby's button (Accept, Decline): the "b1n" pill in three parts added
 * in blue over its own shadow. Orange when it is pressed.
 */
static void pill(const struct canvas *c, const struct tui_rect *r,
		 const char *label, int lit)
{
	static const uint8_t BLUE[4] = { 192, 192, 254, 224 },
			     ORANGE[4] = { 192, 120, 64, 224 },
			     SHADOW[4] = { 0, 0, 0, 224 };
	static const float U[3][2] = { { 0, 96 }, { 32, 74 }, { 32, 128 } };
	const float k = (float)r->h / 24;
	const float end = fminf(38 * k, (float)r->w / 2);
	const float x[4] = { (float)r->x, (float)r->x + end,
			     (float)(r->x + r->w) - end, (float)(r->x + r->w) };

	if (!g_art.ready) {
		plain_box(c, r, lit);
		return;
	}
	for (int i = 0; i < 6; ++i) {
		const int shadow = i < 3;
		const float d = shadow ? 2 : lit ? 1 : 0;
		UiQuad q = { .x0 = x[i % 3] + d,
			     .x1 = x[i % 3 + 1] + d,
			     .y0 = (float)r->y + d,
			     .y1 = (float)(r->y + r->h) + d,
			     .u0 = U[i % 3][0],
			     .u1 = U[i % 3][1],
			     .v1 = 64,
			     .image = "b1n",
			     .blend = shadow ? UI_BLEND_ALPHA : UI_BLEND_ADD };

		tint(&q, shadow ? SHADOW : lit ? ORANGE : BLUE);
		draw_quad(c, &q);
	}
	text_center(c, label, r, 2.1f, lit ? GOLD : WHITE);
}

/* --- the page --- */

static const uint8_t *hp_color(int percent)
{
	static const uint8_t PINK[4] = { 255, 136, 136, 255 },
			     YELLOW[4] = { 243, 243, 124, 255 },
			     AMBER[4] = { 248, 186, 128, 255 },
			     RED[4] = { 252, 80, 80, 255 };

	return percent > 75 ? PINK :
	       percent > 50 ? YELLOW :
	       percent > 25 ? AMBER :
			      RED;
}

/* What the game colors a number by: how much of it is left. */
static const uint8_t *number_color(int percent)
{
	return percent > 75 ? WHITE : hp_color(percent);
}

static const uint8_t MP_BAR[4] = { 216, 216, 120, 255 },
		     TP_READY[4] = { 96, 220, 255, 255 },
		     CAST[4] = { 140, 200, 255, 255 };

/* A number over its bar, wide pixels across. */
static void counter(const struct canvas *c, float x, float y, float wide,
		    int value, int percent, const uint8_t bar[4])
{
	char s[16];

	snprintf(s, sizeof(s), "%d", value);
	text_right(c, s, x + wide - 4, y, 1.6f, number_color(percent));
	gauge(c, x, y + 26, wide, 2, percent, bar);
}

static void points(const struct canvas *c, int tp, float right, float y)
{
	char s[16];

	snprintf(s, sizeof(s), "%d", tp);
	text_right(c, s, right, y, 1.6f, tp >= 1000 ? TP_READY : DIM);
}

static void member(const struct canvas *c, const struct tui_rect *r,
		   const struct tui_member *m, int lit)
{
	const float x = (float)r->x + 14;
	const float y = (float)r->y + ((float)r->h - 72) / 2;
	const float right = (float)(r->x + r->w) - 14;

	if (!m->name[0])
		return;
	text(c, m->name, x, y, 1.8f, 300,
	     lit || m->targeted ? GOLD :
	     m->here		? WHITE :
				  DIM);
	if (!m->here) {
		text(c, "Another area", x, y + 38, 1.5f, 0, DIM);
		return;
	}
	points(c, m->tp, right, y + 2);
	counter(c, x, y + 34, 240, m->hp, m->hp_percent,
		hp_color(m->hp_percent));
	counter(c, x + 256, y + 34, right - x - 256, m->mp, m->mp_percent,
		MP_BAR);
}

/* The strip on top, left: your own numbers, or the spell being cast. */
static void you(const struct canvas *c, const struct tui_rect *r,
		const struct tui_game *g)
{
	const struct tui_member *m = &g->party[0];
	const float x = (float)r->x + 14, y = (float)r->y + 6;
	const float right = (float)(r->x + r->w) - 14;
	char s[32];

	if (!m->name[0])
		return;
	text(c, "HP", x, y + 4, 1.2f, 0, DIM);
	text(c, "MP", x + 210, y + 4, 1.2f, 0, DIM);
	text(c, "TP", x + 390, y + 4, 1.2f, 0, DIM);
	counter(c, x, y + 16, 190, m->hp, m->hp_percent,
		hp_color(m->hp_percent));
	counter(c, x + 210, y + 16, 160, m->mp, m->mp_percent, MP_BAR);
	points(c, m->tp, right, y + 16);
	if (g->casting < 0)
		return;
	snprintf(s, sizeof(s), "Casting %d%%", g->casting);
	text(c, s, x, y + 60, 1.2f, 0, WHITE);
	gauge(c, x + 130, y + 64, right - x - 130, 2, g->casting, CAST);
}

/* The strip on top, right. */
static void target(const struct canvas *c, const struct tui_rect *r,
		   const struct tui_game *g)
{
	const float x = (float)r->x + 14, y = (float)r->y + 6;
	const float right = (float)(r->x + r->w) - 14;
	char s[32];

	text(c, g->locked ? "Target (locked)" : "Target", x, y + 4, 1.2f, 0,
	     DIM);
	if (!g->target[0])
		return;
	snprintf(s, sizeof(s), "%d.%d yalms", g->target_yalms10 / 10,
		 g->target_yalms10 % 10);
	text_right(c, s, right, y + 4, 1.2f, DIM);
	text(c, g->target, x, y + 26, 1.8f, right - x - 90, WHITE);
	snprintf(s, sizeof(s), "%d%%", g->target_hp);
	text_right(c, s, right, y + 28, 1.6f, number_color(g->target_hp));
	gauge(c, x, y + 62, right - x, 2.5f, g->target_hp,
	      hp_color(g->target_hp));
}

static void info(const struct canvas *c, const struct tui_rect *r,
		 const struct tui_game *g)
{
	const float x = (float)r->x + 24, y = (float)r->y + 24;

	text(c, "Area", x, y, 1.4f, 0, DIM);
	text(c, g->zone[0] ? g->zone : "-", x, y + 30, 2.2f, 0, WHITE);
	text(c, "Job", x, y + 100, 1.4f, 0, DIM);
	text(c, g->job[0] ? g->job : "-", x, y + 130, 2.2f, 0, WHITE);
}

static void macro_set(const struct canvas *c, const struct tui_rect *r,
		      const struct tui_game *g)
{
	char s[48];

	if (!g->macro_page)
		return;
	snprintf(s, sizeof(s), "Macro book %d, set %d", g->macro_book,
		 g->macro_page);
	text_center(c, s, r, 1.9f, WHITE);
}

/* Points left for the set before, right for the next. */
static void arrow(const struct canvas *c, const struct tui_key *k, int lit)
{
	const int mx = k->r.x + k->r.w / 2, my = k->r.y + k->r.h / 2, size = 20;

	for (int i = 0; i < size; ++i) {
		const int x = k->n < 0 ? mx - size / 2 + i : mx + size / 2 - i;

		for (int y = my - i; y <= my + i; ++y)
			c->px[y * c->w + x] = lit ? 0xFF60C8FFu : 0xFFF0E8E8u;
	}
}

/* A key without what the game puts on it. */
static void draw_key(const struct canvas *c, const struct tui *t,
		     const struct tui_key *k, int lit)
{
	struct tui_rect top = k->r;
	char s[12];

	switch (k->kind) {
	case TUI_MEMBER:
		return;
	case TUI_PILL:
		pill(c, &k->r, k->label, lit);
		return;
	case TUI_ARROW:
		window(c, &k->r, lit);
		arrow(c, k, lit);
		return;
	case TUI_MACRO:
		window(c, &k->r, lit);
		top.y += 12;
		top.h = 26;
		snprintf(s, sizeof(s), "%s %d", k->n < 10 ? "Ctrl" : "Alt",
			 (k->n % 10 + 1) % 10);
		text_center(c, s, &top, 1.4f, DIM);
		return;
	default:
		window(c, &k->r, lit);
		text_center(c, t->shift && k->shifted ? k->shifted : k->label,
			    &k->r, 2, lit ? GOLD : WHITE);
	}
}

/* What stays the same while a page is up: windows, buttons, labels. */
static void draw_page(const struct canvas *c, const struct tui *t)
{
	for (int i = 0; i < c->w * c->h; ++i)
		c->px[i] = 0xFF1C0E0Cu;
	const struct tui_rect *const windows[] = { &t->you,   &t->target,
						   &t->party, &t->pad,
						   &t->set,   &t->info };

	for (size_t i = 0; i < sizeof(windows) / sizeof(*windows); ++i)
		if (windows[i]->w)
			window(c, windows[i], 0);
	if (t->pad.w)
		text_center(c, "Drag here to turn the camera", &t->pad, 1.6f,
			    DIM);
	for (int i = 0; i < t->nkeys; ++i)
		draw_key(c, t, &t->keys[i], 0);
}

/*
 * Drawing a page takes the handheld most of a frame, so it is kept, and only
 * what is pressed and what the game shows is drawn over a copy.
 */
void panel_draw(struct tui *t, const struct tui_game *g, uint32_t *px)
{
	static uint32_t *kept;
	static int kept_page = -1, kept_shift;
	const struct canvas c = { px, t->w, t->h };
	const size_t size = (size_t)t->w * t->h * 4;

	t->dirty = 0;
	if (!kept)
		kept = (uint32_t *)malloc(size);
	if (!kept)
		return;
	if (kept_page != (int)t->page || kept_shift != !!t->shift) {
		const struct canvas page = { kept, t->w, t->h };

		draw_page(&page, t);
		kept_page = (int)t->page;
		kept_shift = !!t->shift;
	}
	memcpy(px, kept, size);
	if (t->you.w) {
		you(&c, &t->you, g);
		target(&c, &t->target, g);
	}
	if (t->info.w)
		info(&c, &t->info, g);
	if (t->set.w)
		macro_set(&c, &t->set, g);
	for (int i = 0; i < t->nkeys; ++i) {
		const struct tui_key *k = &t->keys[i];
		const int lit = tui_lit(t, i);

		if (lit)
			draw_key(&c, t, k, lit);
		if (k->kind == TUI_MEMBER) {
			member(&c, &k->r, &g->party[k->n], lit);
		} else if (k->kind == TUI_MACRO && g->macro[k->n][0]) {
			struct tui_rect r = k->r;

			r.y += 36;
			r.h -= 44;
			text_center(&c, g->macro[k->n], &r, 2.3f,
				    lit ? GOLD : WHITE);
		}
	}
}
