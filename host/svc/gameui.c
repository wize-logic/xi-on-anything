/*
 * Hides the game's windows (gameui.h).
 *
 * The menu manager's draw loop calls menu_window_draw once per open window
 * (thiscall, the window in ecx, no arguments). Input and logic run in the
 * manager's update, so a hidden window still takes keys and runs its
 * handler. The draw first runs menu_window_tick (the open and slide
 * animation) and counts down +0x56. The game skips the drawing that way
 * itself for windows behind a modal one, and the wrap does the same.
 *
 * A window's name is 16 bytes at [window+4]+0x46.
 *
 * The game tests the pointer against a window in four functions (thiscall,
 * the window in ecx). The first three find what is under the pointer, so a
 * hidden window would hover its rows. The last gives the cursor row's
 * point, where the game warps the pointer. They miss for a hidden window.
 */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/portable/gthread.h"
#include "../../runtime/portable/winapi/d3d8.h"
#include "gameui.h"
#include "sites.h"

#if defined(FFXI_WRAP_MENU_WINDOW_DRAW) && defined(FFXI_MENU_WINDOW_TICK)
#define HAVE_HIDE 1
#endif
#if defined(HAVE_HIDE) && defined(FFXI_WRAP_WINDOW_HIT) && \
	defined(FFXI_WRAP_WINDOW_HIT_IN) &&                \
	defined(FFXI_WRAP_WINDOW_ROW_AT) &&                \
	defined(FFXI_WRAP_WINDOW_ROW_POINT)
#define HAVE_HIT 1
#endif

enum {
	FULL_LEN = 16,
	PREFIX_LEN = 8, /* "menu    " */
	NAME_LEN = FULL_LEN - PREFIX_LEN,
	MAX_HIDE = 64,
	MAX_SEEN = 256,
	MAX_WATCH = 64,
	MAX_TESTS = 16,
	MAX_DRAWN = 128, /* open windows the pointer tests remember */
	UP_NS = 250000000, /* a watched window that drew this recently is up */
};

static char g_hide[MAX_HIDE][NAME_LEN + 1];
static int g_nhide, g_hide_all, g_log_names, g_installed;
static struct {
	char name[NAME_LEN + 1];
	uint64_t drew; /* rt_monotonic_ns, 0: not yet */
} g_watch[MAX_WATCH];
static int g_nwatch;
/* The game thread reads up to the count. */
static int (*_Atomic g_test[MAX_TESTS])(const char *name, uint32_t win);
static atomic_int g_ntests;
static void (*_Atomic g_sink)(const char *name, int n, uint32_t text);

static void trim(const char **s, size_t *n)
{
	while (*n && **s == ' ')
		++*s, --*n;
	while (*n && (*s)[*n - 1] == ' ')
		--*n;
}

static int find_hide(const char *s, size_t n)
{
	for (int i = 0; i < g_nhide; ++i)
		if (strlen(g_hide[i]) == n && !memcmp(g_hide[i], s, n))
			return i;
	return -1;
}

static void install(void);

static void edit_list(const char *s, int hide)
{
	while (*s) {
		size_t n = strcspn(s, ",");
		const char *w = s;
		size_t len = n;
		int at;

		trim(&w, &len);
		at = len ? find_hide(w, len) : -1;
		if (len == 3 && !memcmp(w, "all", 3)) {
			g_hide_all = hide;
		} else if (!len || len > NAME_LEN) {
			if (len)
				fprintf(stderr,
					"[gameui] \"%.*s\" is longer than a window name\n",
					(int)len, w);
		} else if (hide && at < 0 && g_nhide < MAX_HIDE) {
			memcpy(g_hide[g_nhide], w, len);
			g_hide[g_nhide++][len] = '\0';
		} else if (!hide && at >= 0) {
			memmove(g_hide[at], g_hide[at + 1],
				(size_t)(g_nhide - at - 1) * sizeof(g_hide[0]));
			--g_nhide;
		}
		s += n;
		if (*s == ',')
			++s;
	}
	install();
}

void gameui_hide(const char *names)
{
	edit_list(names, 1);
}

void gameui_show(const char *names)
{
	edit_list(names, 0);
}

int gameui_add_test(int (*fn)(const char *name, uint32_t win))
{
	int n = atomic_load(&g_ntests);

	if (n == MAX_TESTS)
		return -1;
	g_test[n] = fn;
	atomic_store(&g_ntests, n + 1);
	install();
	return 0;
}

void gameui_watch(const char *name)
{
	for (int i = 0; i < g_nwatch; ++i)
		if (!strcmp(g_watch[i].name, name))
			return;
	if (strlen(name) > NAME_LEN || g_nwatch == MAX_WATCH)
		return;
	strcpy(g_watch[g_nwatch++].name, name);
	install();
}

int gameui_window_up(const char *name)
{
	for (int i = 0; i < g_nwatch; ++i)
		if (!strcmp(g_watch[i].name, name))
			return g_watch[i].drew &&
			       rt_monotonic_ns() - g_watch[i].drew < UP_NS;
	return 0;
}

void gameui_text_sink(void (*fn)(const char *name, int n, uint32_t text))
{
	atomic_store(&g_sink, fn);
	install();
}

#if defined(HAVE_HIDE)
static char g_seen[MAX_SEEN][FULL_LEN];
static int g_nseen;

/* The name after "menu    ", trailing spaces and NULs dropped. */
static void short_name(const char *full, char *out)
{
	int n = NAME_LEN;

	memcpy(out, full + PREFIX_LEN, NAME_LEN);
	while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\0'))
		--n;
	out[n] = '\0';
}

static void log_name(const char *full)
{
	for (int i = 0; i < g_nseen; ++i)
		if (!memcmp(g_seen[i], full, FULL_LEN))
			return;
	if (g_nseen == MAX_SEEN)
		return;
	memcpy(g_seen[g_nseen++], full, FULL_LEN);
	fprintf(stderr, "[gameui] window \"%.16s\"\n", full);
}

static void note_up(const char *name)
{
	for (int i = 0; i < g_nwatch; ++i)
		if (!strcmp(g_watch[i].name, name))
			g_watch[i].drew = rt_monotonic_ns();
}

/* What happens to a window as it draws. */
static int decide(const char *name, uint32_t win)
{
	int n = atomic_load(&g_ntests);

	for (int i = 0; i < n; ++i) {
		int r = g_test[i](name, win);

		if (r != GAMEUI_PASS)
			return r;
	}
	if (g_hide_all)
		return GAMEUI_HIDE;
	for (int i = 0; i < g_nhide; ++i)
		if (!strcmp(g_hide[i], name))
			return GAMEUI_HIDE;
	return GAMEUI_SHOW;
}

/* The muted window now, and its lines so far. Game thread only. */
static char g_muted[NAME_LEN + 1];
static int g_muted_n, g_in_mute;

#if defined(FFXI_WRAP_MENU_TEXT_DRAW)
/* The lobby windows' text: cdecl (text, rect, flags). */
static void text_wrap(Guest *g)
{
	void (*fn)(const char *name, int n, uint32_t text) =
		atomic_load(&g_sink);

	if (g_in_mute && fn)
		fn(g_muted, g_muted_n++, rt_arg(g, 0));
	RT_NEXT(menu_text_draw, text_wrap, g);
}
#endif

#if defined(HAVE_HIT)
/*
 * Whether each window was off last frame, with its layout: a window the
 * game makes again for another layout is not the same. Game thread only.
 */
static struct {
	uint32_t win, layout;
	int off;
} g_drawn[MAX_DRAWN];
static int g_ndrawn, g_next;

static void note_drawn(uint32_t win, uint32_t layout, int off)
{
	int i = 0;

	while (i < g_ndrawn && g_drawn[i].win != win)
		++i;
	if (i == MAX_DRAWN)
		i = g_next++ % MAX_DRAWN;
	else if (i == g_ndrawn)
		++g_ndrawn;
	g_drawn[i].win = win;
	g_drawn[i].layout = layout;
	g_drawn[i].off = off;
}

/* A window not drawn yet goes by the rules the draw will use. */
static int pointer_off(uint32_t win)
{
	const uint32_t layout = rd32(win + 4);
	char name[NAME_LEN + 1];

	if (!layout)
		return 0;
	for (int i = 0; i < g_ndrawn; ++i)
		if (g_drawn[i].win == win && g_drawn[i].layout == layout)
			return g_drawn[i].off;
	short_name((const char *)GUEST_PTR(layout + 0x46), name);
	return decide(name, win) != GAMEUI_SHOW;
}

/* (point): 1 when the point is in the window. */
static void hit_wrap(Guest *g)
{
	if (pointer_off(g->ecx))
		rt_return(g, g->eax & ~0xffu, 4);
	else
		RT_NEXT(window_hit, hit_wrap, g);
}

/* (point, offsets): window_hit with each edge moved by an offset. */
static void hit_in_wrap(Guest *g)
{
	if (pointer_off(g->ecx))
		rt_return(g, g->eax & ~0xffu, 8);
	else
		RT_NEXT(window_hit_in, hit_in_wrap, g);
}

/* (point, out): the row under the point, -1 for none. */
static void row_at_wrap(Guest *g)
{
	if (pointer_off(g->ecx))
		rt_return(g, g->eax | 0xffffu, 8);
	else
		RT_NEXT(window_row_at, row_at_wrap, g);
}

/* (out): the cursor row's point. 0 when there is none. */
static void row_point_wrap(Guest *g)
{
	if (pointer_off(g->ecx))
		rt_return(g, g->eax & ~0xffu, 4);
	else
		RT_NEXT(window_row_point, row_point_wrap, g);
}
#else
static void note_drawn(uint32_t win, uint32_t layout, int off)
{
	(void)win;
	(void)layout;
	(void)off;
}
#endif

static void draw_wrap(Guest *g)
{
	const uint32_t win = g->ecx, layout = rd32(win + 4);
	const char *full;
	char name[NAME_LEN + 1];
	int r;

	if (!layout) {
		RT_NEXT(menu_window_draw, draw_wrap, g);
		return;
	}
	full = (const char *)GUEST_PTR(layout + 0x46);
	if (g_log_names)
		log_name(full);
	short_name(full, name);
	note_up(name);
	r = decide(name, win);
	note_drawn(win, layout, r != GAMEUI_SHOW);
	if (r == GAMEUI_SHOW) {
		RT_NEXT(menu_window_draw, draw_wrap, g);
		return;
	}
	if (r == GAMEUI_MUTE) {
		strcpy(g_muted, name);
		g_muted_n = 0;
		g_in_mute = 1;
		d3d8_mute_ui(1);
		RT_NEXT(menu_window_draw, draw_wrap, g);
		d3d8_mute_ui(0);
		g_in_mute = 0;
		return;
	}
	guest_thiscall(FFXI_MENU_WINDOW_TICK, win, 0, NULL);
	const int16_t t = (int16_t)rd16(win + 0x56);

	if (t > 0)
		wr16(win + 0x56, (uint16_t)(t - 1));
	rt_return(g, g->eax, 0);
}

#if defined(FFXI_WRAP_COMPASS_DRAW)
static int g_compass_x = -1, g_compass_y;
enum { COMPASS_SHOWN = 0xd }; /* u8, 0 while a menu or an event covers it */

/*
 * The compass and its clock are one draw (thiscall, no arguments). The game
 * calls it even when the compass is not on screen. It sets the anchor at
 * +0x28 and +0x2a when the log moves, so a new place holds for this draw only.
 */
static void compass_wrap(Guest *g)
{
	const uint32_t o = g->ecx;
	uint16_t x, y;

	if (*(const uint8_t *)GUEST_PTR(o + COMPASS_SHOWN))
		note_up("compass");
	if (decide("compass", 0) != GAMEUI_SHOW) {
		rt_return(g, g->eax, 0);
		return;
	}
	if (g_compass_x < 0) {
		RT_NEXT(compass_draw, compass_wrap, g);
		return;
	}
	x = rd16(o + 0x28), y = rd16(o + 0x2a);
	wr16(o + 0x28, (uint16_t)g_compass_x);
	wr16(o + 0x2a, (uint16_t)g_compass_y);
	RT_NEXT(compass_draw, compass_wrap, g);
	wr16(o + 0x28, x);
	wr16(o + 0x2a, y);
}
#endif
#endif

void gameui_compass_at(int x, int y)
{
#if defined(FFXI_WRAP_COMPASS_DRAW)
	if (x >= 0)
		install();
	g_compass_x = x;
	g_compass_y = y;
#else
	(void)x;
	(void)y;
#endif
}

static float g_spot_left = -1, g_spot_bottom;

void gameui_compass_spot_set(float left, float bottom)
{
	g_spot_left = left;
	g_spot_bottom = bottom;
}

int gameui_compass_spot(float *left, float *bottom)
{
	float l = g_spot_left, b = g_spot_bottom;

	if (l < 0)
		return 0;
	*left = l;
	*bottom = b;
	return 1;
}

int gameui_ready(void)
{
#if defined(HAVE_HIDE)
	return 1;
#else
	return 0;
#endif
}

/*
 * Takes the window sites on first use, so they cost nothing until then.
 * Early, so a hidden window skips the other handlers on its site too.
 */
static void install(void)
{
	if (g_installed)
		return;
	g_installed = 1;
#if defined(HAVE_HIDE)
	RT_WRAP(menu_window_draw, RT_ORDER_EARLY, draw_wrap);
#if defined(FFXI_WRAP_COMPASS_DRAW)
	RT_WRAP(compass_draw, RT_ORDER_EARLY, compass_wrap);
#endif
#if defined(FFXI_WRAP_MENU_TEXT_DRAW)
	RT_WRAP(menu_text_draw, RT_ORDER_EARLY, text_wrap);
#endif
#if defined(HAVE_HIT)
	RT_WRAP(window_hit, RT_ORDER_EARLY, hit_wrap);
	RT_WRAP(window_hit_in, RT_ORDER_EARLY, hit_in_wrap);
	RT_WRAP(window_row_at, RT_ORDER_EARLY, row_at_wrap);
	RT_WRAP(window_row_point, RT_ORDER_EARLY, row_point_wrap);
#endif
#else
	fprintf(stderr, "[gameui] this build has no window sites\n");
#endif
}

void gameui_init(void)
{
	const char *hide = getenv("FFXI_HIDE_WINDOWS");
	const char *names = getenv("FFXI_WINDOW_NAMES");

	g_log_names = names && strcmp(names, "0");
	if (g_log_names)
		install();
	if (hide)
		gameui_hide(hide);
}
