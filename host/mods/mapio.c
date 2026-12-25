/*
 * The game's area map for the Map screen. See mapio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The map's objects stay up once made (0x101f9dd0):
 *  - [0x10664a3c] map0, the menu; [0x10664a40] the map frame;
 *  - [0x10664a44] the marker slots ("mapv3"); [0x10664a48] a slot's
 *    actions ("mapv2"); [0x10664a4c] the scan list; [0x10664a50] a scan
 *    row's actions ("mapscan"); [0x10664a54] Change Map ("maplist").
 * Each has its window at +8 while open and takes input at vtable +0x18
 * as (event, row): 5 is Enter, 6 is Escape. The marker actions, the scan
 * list and a scan row's actions take only Enter there. The game's Escape
 * closes them by name and hands the keys to the window under, as
 * 0x101fd93d does for the marker slots.
 *
 * The frame also has a mode at +0x16. Place (0x101fa230) sets 1: Enter on
 * the frame places the marker at the cursor (0x101fa2a0), then the slots
 * ask for its name (+0x38 holds the text box until Enter or Escape). A
 * remote scan sets 7: Enter scans at the cursor. Escape on the frame
 * leaves either mode.
 *
 * The frame is built on the same map frame as Region Info's (0x101ef900),
 * so its pan, cursor and places read as blocks.c reads Region Info's.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "mapio.h"
#include "../svc/game.h"
#include "../svc/gameui.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_MAP_MENU) && defined(FFXI_MODS_MAP_FRAME) &&          \
	defined(FFXI_MODS_MAP_MARKS) && defined(FFXI_MODS_MAP_MARK_ACTS) && \
	defined(FFXI_MODS_MAP_SCAN) && defined(FFXI_MODS_MAP_SCAN_ACTS) &&  \
	defined(FFXI_MODS_MAP_AREAS) && defined(FFXI_MODS_MAP_LIST_GOTO) && \
	defined(FFXI_MODS_MENU_CLOSE) && defined(FFXI_MODS_MENU_MGR) &&     \
	defined(FFXI_MODS_UI_VIEWPORT)
#define MAP 1
#endif

enum {
	O_WINDOW = 0x08,
	EV_ENTER = 5,
	EV_ESCAPE = 6,
	VT_INPUT = 0x18,
	/* the frame (see blocks.c's Region Info) */
	F_SIZE = 0x6c0,
	F_FLAGS = 0x14, /* 0x40 while it closes */
	F_CLOSE = 0x10d, /* set: close on the next tick */
	F_CURSOR_X = 0x1c, /* screen, s16 */
	F_CURSOR_Y = 0x1e,
	F_PAN_X = 0x24, /* float */
	F_PAN_Y = 0x28,
	F_PAN_X0 = 0x34, /* float bounds: x 0x34-0x3c, y 0x38-0x40 */
	F_PAN_Y0 = 0x38,
	F_PAN_X1 = 0x3c,
	F_PAN_Y1 = 0x40,
	F_CUR_X0 = 0x44,
	F_CUR_Y0 = 0x48,
	F_CUR_X1 = 0x4c,
	F_CUR_Y1 = 0x50,
	F_SCALE = 0x58, /* float */
	F_LEFT = 0x6c, /* s16 */
	F_TOP = 0x6e,
	F_COUNT = 0x7a, /* s16 */
	F_PLACES = 0x94,
	/*
	 * The marker window's rows (drawn by 0x101fd5d0): ten of 0x20 bytes
	 * per kind of map, the kind at +0x106. The top bit of a row's first
	 * byte is set for a placed marker; +0x18 is its label.
	 */
	F_MODE = 0x16, /* s16 */
	MODE_PLACE = 1,
	MODE_SCAN = 7,
	F_ZONE = 0x100, /* s16, set as the map opens (0x101fb160) */
	F_KIND = 0x106, /* s16, 0-3 */
	F_BUSY = 0x10a, /* u8 */
	/*
	 * Each slot is kept twice, ten per kind of map. The saved copy
	 * (0x101fa400, 0x101fa540) is 0x16 bytes: x, y, the label, then 1 at
	 * +0x10 past the label for a placed one. The drawn copy (0x101fd5d0)
	 * is 0x20 bytes: the top bit of its first byte for a placed one, and
	 * a pointer to its label at +0x18. The slots window draws a marker
	 * icon for a placed slot, then that label if there is one.
	 */
	F_MARKS = 0x6d8,
	F_MARKS_END = 0xa48,
	MARK_SIZE = 0x16,
	MARK_PLACED = 0x10,
	MARK_LABEL = 15,
	F_DRAWN = 0x174,
	DRAWN_KIND = 0x140,
	DRAWN_SIZE = 0x20,
	DRAWN_LABEL = 0x18,
	/* the slots' window: the name's text box while one is named */
	MARKS_NAMING = 0x38,
	PLACE_SIZE = 0x20,
	PLACE_X = 0x06, /* s16, map */
	PLACE_Y = 0x08,
	PLACE_LABEL = 0x18,
	PLACE_SKIP = 0x800,
	PLACE_ON = 0x1,
	PLACE_OFF = 0x20,
	NEAR = 5,
	/*
	 * The lists' base (0x101f8380): rows at +0x38, count +0x20 (s16),
	 * top row +0x1e; the window's cursor row (from 1) at +0x4c. A row
	 * (0x54 bytes, 0x101f61c0) has eight columns: a position byte at
	 * +col, the text at +0x28 + col * 4 (a number for some columns).
	 */
	L_ROWS = 0x38,
	L_COUNT = 0x20,
	L_TOP = 0x1e,
	W_CURSOR = 0x4c,
	ROW_SIZE = 0x54,
	ROW_TEXT = 0x28,
};

#if defined(MAP)
static const uint32_t HOLDERS[MIO_WINS] = {
	FFXI_MODS_MAP_MENU, FFXI_MODS_MAP_MARKS,     FFXI_MODS_MAP_MARK_ACTS,
	FFXI_MODS_MAP_SCAN, FFXI_MODS_MAP_SCAN_ACTS, FFXI_MODS_MAP_AREAS,
};

/* The windows' names, as the game opens and closes them. */
static const char *const NAMES[MIO_WINS] = {
	"menu    map0    ", "menu    mapv3   ", "menu    mapv2   ",
	"menu    scanlist", "menu    mapscan ", "menu    maplist ",
};

/* The same, as gameui names them. */
static const char *const SHORT[MIO_WINS] = {
	"map0", "mapv3", "mapv2", "scanlist", "mapscan", "maplist",
};

/* Where Escape hands the keys back, for the windows that take only Enter. */
static const int PARENT[MIO_WINS] = {
	-1, -1, MIO_MARKS, MIO_MENU, MIO_SCAN, -1
};

static uint32_t holder(int w)
{
	uint32_t o;

	if (w < 0 || w >= MIO_WINS)
		return 0;
	o = rd32(HOLDERS[w]);
	return o && xi_mapped(o, 0x70) ? o : 0;
}

static int input(uint32_t o, int ev, int row)
{
	uint32_t vt = o ? rd32(o) : 0;

	if (!vt || !xi_mapped(vt + VT_INPUT, 4))
		return 0;
	guest_thiscall(rd32(vt + VT_INPUT), o, 2,
		       (uint32_t[]){ (uint32_t)ev, (uint32_t)row });
	return 1;
}

static uint32_t frame(void)
{
	uint32_t h = rd32(FFXI_MODS_MAP_FRAME);

	return h && xi_mapped(h, F_SIZE) && rd32(h + O_WINDOW) &&
			       !(rd8(h + F_FLAGS) & 0x40) ?
		       h :
		       0;
}

static float rdf(uint32_t a)
{
	uint32_t v = rd32(a);
	float f;

	memcpy(&f, &v, sizeof(f));
	return f;
}

static void wrf(uint32_t a, float f)
{
	uint32_t v;

	memcpy(&v, &f, sizeof(v));
	wr32(a, v);
}

/* f clamped between the two floats at a and b, in either order. */
static float clampf_at(float f, uint32_t a, uint32_t b)
{
	float lo = rdf(a), hi = rdf(b), t;

	if (lo > hi) {
		t = lo;
		lo = hi;
		hi = t;
	}
	return f < lo ? lo : f > hi ? hi : f;
}

/* The places the cursor can stop at, as the game's hover test takes them. */
static uint32_t place(uint32_t h, int i)
{
	int count = (int16_t)rd16(h + F_COUNT), k = 0;
	uint32_t t = rd32(h + F_PLACES);

	for (int j = 0; t && j < count && j < 512; ++j) {
		uint32_t p = t + (uint32_t)j * PLACE_SIZE;
		uint16_t f;

		if (!xi_mapped(p, PLACE_SIZE))
			break;
		f = rd16(p);
		if ((f & PLACE_SKIP) || (!(f & PLACE_ON) && (f & PLACE_OFF)))
			continue;
		if (k++ == i)
			return p;
	}
	return 0;
}

static int copy_text(uint32_t a, char *out, int cap)
{
	int k = 0;

	while (a && k < cap - 1 && xi_mapped(a + (uint32_t)k, 1) &&
	       rd8(a + (uint32_t)k)) {
		out[k] = (char)rd8(a + (uint32_t)k);
		++k;
	}
	if (cap > 0)
		out[k] = 0;
	return k;
}

static uint32_t list_row(int w, int i)
{
	uint32_t o = holder(w), rows;

	if (!o || (w != MIO_SCAN && w != MIO_AREAS) || i < 0 ||
	    i >= (int16_t)rd16(o + L_COUNT))
		return 0;
	rows = rd32(o + L_ROWS);
	if (!rows || !xi_mapped(rows + (uint32_t)i * ROW_SIZE, ROW_SIZE))
		return 0;
	return rows + (uint32_t)i * ROW_SIZE;
}
#endif

int mio_ready(void)
{
#if defined(MAP)
	return 1;
#else
	return 0;
#endif
}

int mio_shown(void)
{
#if defined(MAP)
	return frame() != 0;
#else
	return 0;
#endif
}

/*
 * A closed list can keep its window pointer, so a window also has to
 * have drawn lately to count as open.
 */
int mio_open(int w)
{
#if defined(MAP)
	static int watched;
	uint32_t o = holder(w);

	if (!o || !rd32(o + O_WINDOW))
		return 0;
	if (!gameui_ready())
		return 1;
	if (!watched) {
		for (int i = 0; i < MIO_WINS; ++i)
			gameui_watch(SHORT[i]);
		watched = 1;
	}
	return gameui_window_up(SHORT[w]);
#else
	(void)w;
	return 0;
#endif
}

/*
 * As map0's Escape asks (0x101fbb20): the frame closes the map and all
 * its windows on its next tick (0x101fc010), whichever window has focus.
 */
int mio_close(void)
{
#if defined(MAP)
	uint32_t f = frame();

	if (!f)
		return 0;
	wr8(f + F_CLOSE, 1);
	return 1;
#else
	return 0;
#endif
}

int mio_row(int w, int row)
{
#if defined(MAP)
	if (w == MIO_SCAN || w == MIO_AREAS || row < 1 || !mio_open(w))
		return 0;
	return input(holder(w), EV_ENTER, row);
#else
	(void)w;
	(void)row;
	return 0;
#endif
}

/* As 0x101fbb30 closes the map's windows: by name, with the manager. */
int mio_shut(int w)
{
#if defined(MAP)
	static uint32_t names[MIO_WINS];

	if (w < 0 || w >= MIO_WINS || !mio_open(w))
		return 0;
	if (!names[w])
		names[w] = gheap_strdup(NAMES[w]);
	if (!names[w])
		return 0;
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &names[w]);
	return 1;
#else
	(void)w;
	return 0;
#endif
}

int mio_list_count(int w)
{
#if defined(MAP)
	uint32_t o = holder(w);
	int n;

	if (!o || (w != MIO_SCAN && w != MIO_AREAS) || !rd32(o + L_ROWS))
		return 0;
	n = (int16_t)rd16(o + L_COUNT);
	return n > 0 && n < 0x1000 ? n : 0;
#else
	(void)w;
	return 0;
#endif
}

/*
 * A column holds text or, as Change Map's area counts do, a plain number:
 * a value below 0x10000 cannot be a game address.
 */
int mio_list_cell(int w, int i, int col, char *out, int cap)
{
#if defined(MAP)
	uint32_t r = list_row(w, i), v;

	if (cap > 0)
		out[0] = 0;
	if (!r || col < 0 || col >= MIO_CELLS)
		return 0;
	v = rd32(r + ROW_TEXT + (uint32_t)col * 4);
	if (!v)
		return 0;
	if (v < 0x10000) {
		snprintf(out, (size_t)cap, "%u", v);
		return MIO_NUMBER;
	}
	return copy_text(v, out, cap) > 0;
#else
	(void)w;
	(void)i;
	(void)col;
	(void)out;
	(void)cap;
	return 0;
#endif
}

/*
 * 0x101f8790(top, row 0) scrolls row i into view with the cursor on it.
 * Enter then goes through the list's own input, which acts on the row
 * under the cursor.
 */
int mio_list_pick(int w, int i)
{
#if defined(MAP)
	uint32_t o = holder(w), win;

	if (!list_row(w, i) || !mio_open(w))
		return 0;
	guest_thiscall(FFXI_MODS_MAP_LIST_GOTO, o, 2,
		       (uint32_t[]){ (uint32_t)i, 0 });
	win = rd32(o + O_WINDOW);
	if (!win || mio_list_cursor(w) != i)
		return 0;
	return input(o, EV_ENTER, (int16_t)rd16(win + W_CURSOR));
#else
	(void)w;
	(void)i;
	return 0;
#endif
}

int mio_list_cursor(int w)
{
#if defined(MAP)
	uint32_t o = holder(w), win = o ? rd32(o + O_WINDOW) : 0;

	if (!win || !xi_mapped(win + W_CURSOR, 2))
		return -1;
	return (int16_t)rd16(win + W_CURSOR) + (int16_t)rd16(o + L_TOP) - 1;
#else
	(void)w;
	return -1;
#endif
}

/*
 * Change Map's Escape (0x101fe4a0) goes from the areas to the regions,
 * then closes; the others close back to the window under them.
 */
int mio_back(int w)
{
#if defined(MAP)
	uint32_t up;

	if (w < 0 || w >= MIO_WINS || !mio_open(w))
		return 0;
#if defined(FFXI_MODS_MENU_FOCUS)
	if (PARENT[w] >= 0) {
		up = holder(PARENT[w]);
		up = up ? rd32(up + O_WINDOW) : 0;
		if (!mio_shut(w))
			return 0;
		if (up)
			guest_thiscall(FFXI_MODS_MENU_FOCUS, FFXI_MODS_MENU_MGR,
				       2, (uint32_t[]){ up, 0 });
		return 1;
	}
#else
	(void)up;
#endif
	return input(holder(w), EV_ESCAPE, 0);
#else
	(void)w;
	return 0;
#endif
}

int mio_busy(void)
{
#if defined(MAP)
	uint32_t h = frame();

	return h && rd8(h + F_BUSY) != 0;
#else
	return 0;
#endif
}

int mio_mode(void)
{
#if defined(MAP)
	uint32_t h = frame(), m = holder(MIO_MARKS);
	int mode = h ? (int16_t)rd16(h + F_MODE) : 0;

	if (mode == MODE_PLACE)
		return MIO_PLACING;
	if (mode == MODE_SCAN)
		return MIO_SCANNING;
	if (m && mio_open(MIO_MARKS) && rd32(m + MARKS_NAMING))
		return MIO_NAMING;
	return MIO_IDLE;
#else
	return MIO_IDLE;
#endif
}

int mio_frame_key(int enter)
{
#if defined(MAP)
	uint32_t h = frame();

	return h && input(h, enter ? EV_ENTER : EV_ESCAPE, 0);
#else
	(void)enter;
	return 0;
#endif
}

int mio_point(float fx, float fy)
{
#if defined(MAP)
	uint32_t h = frame(), v = FFXI_MODS_UI_VIEWPORT;
	float w = (float)((int16_t)rd16(v + 4) - (int16_t)rd16(v));
	float hh = (float)((int16_t)rd16(v + 6) - (int16_t)rd16(v + 2));
	float x, y;

	if (!h || w < 1 || hh < 1)
		return 0;
	x = clampf_at(fx * w, h + F_CUR_X0, h + F_CUR_X1);
	y = clampf_at(fy * hh, h + F_CUR_Y0, h + F_CUR_Y1);
	wr16(h + F_CURSOR_X, (uint16_t)(int16_t)(x + 0.5f));
	wr16(h + F_CURSOR_Y, (uint16_t)(int16_t)(y + 0.5f));
	return 1;
#else
	(void)fx;
	(void)fy;
	return 0;
#endif
}

/*
 * Change Map's pick (0x101f9490) asks for a zone at +0x110, then reopens
 * the map, which takes it and keeps the zone it shows at +0x100.
 */
int mio_zone(void)
{
#if defined(MAP)
	uint32_t h = frame();

	return h ? (int16_t)rd16(h + F_ZONE) : -1;
#else
	return -1;
#endif
}

#if defined(MAP)
/* XI_MODS_LOG_MARKERS=1 logs a slot's bytes each time they change. */
static void log_marker(int kind, int i, uint32_t saved, uint32_t drawn)
{
	static int on = -1;
	static uint8_t last[4 * MIO_MARKERS][MARK_SIZE + DRAWN_SIZE];
	uint8_t now[MARK_SIZE + DRAWN_SIZE];
	char hex[3 * sizeof(now) + 1];
	int k = kind * MIO_MARKERS + i;

	if (on < 0) {
		const char *v = getenv("XI_MODS_LOG_MARKERS");

		on = v && v[0] && strcmp(v, "0") != 0;
	}
	if (!on)
		return;
	for (int j = 0; j < MARK_SIZE; ++j)
		now[j] = rd8(saved + (uint32_t)j);
	for (int j = 0; j < DRAWN_SIZE; ++j)
		now[MARK_SIZE + j] = rd8(drawn + (uint32_t)j);
	if (!memcmp(now, last[k], sizeof(now)))
		return;
	memcpy(last[k], now, sizeof(now));
	for (size_t j = 0; j < sizeof(now); ++j)
		snprintf(hex + 3 * j, 4, "%02x%s", now[j],
			 j == MARK_SIZE - 1 ? "|" : " ");
	fprintf(stderr, "[map] marker kind %d slot %d: %s\n", kind, i + 1, hex);
}
#endif

int mio_marker(int i, char *name, int cap)
{
#if defined(MAP)
	uint32_t h = frame(), saved, drawn;
	int kind, n = 0;

	if (cap > 0)
		name[0] = 0;
	if (!h || i < 0 || i >= MIO_MARKERS || !xi_mapped(h, F_MARKS_END))
		return -1;
	kind = (int16_t)rd16(h + F_KIND);
	if (kind < 0 || kind > 3)
		return -1;
	saved = h + F_MARKS + (uint32_t)(kind * MIO_MARKERS + i) * MARK_SIZE;
	drawn = h + F_DRAWN + (uint32_t)kind * DRAWN_KIND +
		(uint32_t)i * DRAWN_SIZE;
	log_marker(kind, i, saved, drawn);
	if (rd32(drawn + DRAWN_LABEL))
		n = copy_text(rd32(drawn + DRAWN_LABEL), name, cap);
	if (!n)
		copy_text(saved, name,
			  cap < MARK_LABEL + 1 ? cap : MARK_LABEL + 1);
	return (rd8(drawn) & 0x80) || rd8(saved + MARK_PLACED) == 1;
#else
	(void)i;
	(void)name;
	(void)cap;
	return -1;
#endif
}

/* 0x101f8d10(0) writes "(G-6)" for where you stand, "(?-?)" off the map. */
int mio_grid(char *out, int cap)
{
	return xi_game_map_grid(out, cap);
}

int mio_pins(struct mio_pin *out, int cap)
{
#if defined(MAP)
	uint32_t h = frame(), v = FFXI_MODS_UI_VIEWPORT, p;
	float scale, px, py, w, hh;
	int n = 0, x, y, mx, my;

	if (!h)
		return 0;
	scale = rdf(h + F_SCALE);
	w = (float)((int16_t)rd16(v + 4) - (int16_t)rd16(v));
	hh = (float)((int16_t)rd16(v + 6) - (int16_t)rd16(v + 2));
	if (!(scale > 0.01f) || w < 1 || hh < 1)
		return 0;
	px = rdf(h + F_PAN_X) + (float)(int16_t)rd16(h + F_LEFT);
	py = rdf(h + F_PAN_Y) + (float)(int16_t)rd16(h + F_TOP);
	/* the map point under the cursor, truncated as the game does */
	mx = (int)((float)(int16_t)rd16(h + F_CURSOR_X) / scale + px + 0.5f);
	my = (int)((float)(int16_t)rd16(h + F_CURSOR_Y) / scale + py + 0.5f);
	while (n < cap && (p = place(h, n))) {
		struct mio_pin *o = &out[n];

		x = (int16_t)rd16(p + PLACE_X);
		y = (int16_t)rd16(p + PLACE_Y);
		o->x = (((float)x - px) * scale + 0.5f) / w;
		o->y = (((float)y - py) * scale + 0.5f) / hh;
		o->sel = x - mx < NEAR && mx - x < NEAR && y - my < NEAR &&
			 my - y < NEAR;
		copy_text(rd32(p + PLACE_LABEL), o->name, sizeof(o->name));
		++n;
	}
	return n;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

/* The map pans as far as its bounds let it; the cursor moves the rest. */
int mio_goto(int i)
{
#if defined(MAP)
	uint32_t h = frame(), p = h ? place(h, i) : 0;
	float scale, pan_x, pan_y, cx, cy;
	int x, y;

	if (!p)
		return 0;
	scale = rdf(h + F_SCALE);
	if (!(scale > 0.01f))
		return 0;
	x = (int16_t)rd16(p + PLACE_X) - (int16_t)rd16(h + F_LEFT);
	y = (int16_t)rd16(p + PLACE_Y) - (int16_t)rd16(h + F_TOP);
	pan_x = clampf_at((float)x -
				  (float)(int16_t)rd16(h + F_CURSOR_X) / scale,
			  h + F_PAN_X0, h + F_PAN_X1);
	pan_y = clampf_at((float)y -
				  (float)(int16_t)rd16(h + F_CURSOR_Y) / scale,
			  h + F_PAN_Y0, h + F_PAN_Y1);
	cx = clampf_at(((float)x - pan_x) * scale, h + F_CUR_X0, h + F_CUR_X1);
	cy = clampf_at(((float)y - pan_y) * scale, h + F_CUR_Y0, h + F_CUR_Y1);
	wrf(h + F_PAN_X, pan_x);
	wrf(h + F_PAN_Y, pan_y);
	wr16(h + F_CURSOR_X, (uint16_t)(int16_t)(cx + 0.5f));
	wr16(h + F_CURSOR_Y, (uint16_t)(int16_t)(cy + 0.5f));
	return 1;
#else
	(void)i;
	return 0;
#endif
}

int mio_pan(float dx, float dy)
{
#if defined(MAP)
	uint32_t h = frame(), v = FFXI_MODS_UI_VIEWPORT;
	float scale = h ? rdf(h + F_SCALE) : 0;
	float w = (float)((int16_t)rd16(v + 4) - (int16_t)rd16(v));
	float hh = (float)((int16_t)rd16(v + 6) - (int16_t)rd16(v + 2));
	float x, y, ox, oy;

	if (!(scale > 0.01f) || w < 1 || hh < 1)
		return 0;
	ox = rdf(h + F_PAN_X);
	oy = rdf(h + F_PAN_Y);
	x = clampf_at(ox - dx * w / scale, h + F_PAN_X0, h + F_PAN_X1);
	y = clampf_at(oy - dy * hh / scale, h + F_PAN_Y0, h + F_PAN_Y1);
	wrf(h + F_PAN_X, x);
	wrf(h + F_PAN_Y, y);
	return x != ox || y != oy;
#else
	(void)dx;
	(void)dy;
	return 0;
#endif
}
