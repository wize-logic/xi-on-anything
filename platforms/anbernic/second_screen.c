/*
 * The second screen's window, touchscreen and thread. See second_screen.h.
 *
 *   - touch_ui.c has the controls, panel_draw.c their look, and panel_game.c
 *     what they show of the game.
 *   - The render thread shows the picture (gfx_panel_show, gfx_gl.c). Two
 *     threads that flip screens can take each other's "flip done" events
 *     from DRM, and the one left waiting never wakes.
 *   - The touchscreen is read here, straight from /dev/input. SDL finds
 *     touchscreens through udev, which BananaOS does not have.
 *   - Keys go to the game as SDL events, as a real keyboard's would. The
 *     camera is the first pad's right stick (input_touch_look).
 *
 * FFXI_SECOND_SCREEN=0 leaves the second screen alone.
 * FFXI_TOUCH_DEVICE=<path> reads touches from there (tests use a pipe).
 */
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "gfx.h"
#include "gfx/gfx_panel.h"
#include "panel_draw.h"
#include "panel_game.h"
#include "second_screen.h"
#include "touch_ui.h"
#include "winapi/input.h"

enum {
	/* a tap is held this long: the game reads its keys once a frame */
	HOLD_MS = 100,
	REOPEN_MS = 1000,
	MAX_HELD = 32,
};

struct slot {
	int id; /* the finger's tracking id, -1 none */
	int x, y;
	int down; /* tui_touch has been told */
	int moved;
};

static struct {
	SDL_Window *window;
	SDL_WindowID id;
	SDL_AtomicInt game; /* the game window's id */
	SDL_AtomicInt page; /* 1 + the page asked for, 0 none */
	int w, h;
	struct tui ui;
	struct tui_game shown;
	uint32_t *px;
	char game_dir[1024];
	int fd;
	int min_x, min_y, span_x, span_y;
	int slot;
	struct slot slots[TUI_FINGERS];
	Uint64 pressed[SDL_SCANCODE_COUNT];
	struct {
		int code;
		Uint64 at;
	} up[MAX_HELD]; /* releases to come */
	int nup;
} g;

/* --- to the game --- */

static void send_key(int code, int down)
{
	SDL_Event e;

	SDL_zero(e);
	e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	e.key.windowID = (SDL_WindowID)SDL_GetAtomicInt(&g.game);
	e.key.scancode = (SDL_Scancode)code;
	e.key.key = SDL_GetKeyFromScancode((SDL_Scancode)code, SDL_KMOD_NONE,
					   false);
	e.key.down = down != 0;
	SDL_PushEvent(&e);
}

/* Sends the releases whose keys have been down long enough. */
static void send_ups(Uint64 now)
{
	int left = 0;

	for (int i = 0; i < g.nup; ++i) {
		if (g.up[i].at <= now)
			send_key(g.up[i].code, 0);
		else
			g.up[left++] = g.up[i];
	}
	g.nup = left;
}

static void on_key(int code, int down)
{
	Uint64 now = SDL_GetTicks();

	if (down) {
		/* pressed again before its release went out */
		for (int i = 0; i < g.nup; ++i)
			if (g.up[i].code == code)
				g.up[i].at = 0;
		send_ups(now);
		g.pressed[code] = now;
		send_key(code, 1);
	} else if (now - g.pressed[code] >= HOLD_MS || g.nup == MAX_HELD) {
		send_key(code, 0);
	} else {
		g.up[g.nup].code = code;
		g.up[g.nup++].at = g.pressed[code] + HOLD_MS;
	}
}

static void on_text(const char *text)
{
	SDL_Event e;

	SDL_zero(e);
	e.type = SDL_EVENT_TEXT_INPUT;
	e.text.windowID = (SDL_WindowID)SDL_GetAtomicInt(&g.game);
	e.text.text = text;
	SDL_PushEvent(&e);
}

/*
 * Keeps this window's own events from the game, which would take its focus
 * for another app's. Also notes which window is the game's.
 */
static bool SDLCALL keep_event(void *user, SDL_Event *e)
{
	(void)user;
	if (e->type >= SDL_EVENT_KEY_DOWN && e->type <= SDL_EVENT_TEXT_INPUT) {
		/* a real keyboard's, typed while this window has the focus */
		if (e->key.windowID == g.id)
			e->key.windowID =
				(SDL_WindowID)SDL_GetAtomicInt(&g.game);
		return true;
	}
	if (e->type < SDL_EVENT_WINDOW_FIRST || e->type > SDL_EVENT_WINDOW_LAST)
		return SDL_GetWindowFromEvent(e) != g.window;
	if (e->window.windowID == g.id)
		return false;
	SDL_SetAtomicInt(&g.game, (int)e->window.windowID);
	return e->type != SDL_EVENT_WINDOW_FOCUS_LOST;
}

/* --- the touchscreen --- */

static int has_bit(const unsigned long *bits, int b)
{
	const int n = 8 * (int)sizeof(*bits);

	return bits[b / n] >> (b % n) & 1;
}

static int is_touchscreen(int fd)
{
	unsigned long abs[ABS_CNT / (8 * sizeof(long)) + 1] = { 0 };

	return ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs) >= 0 &&
	       has_bit(abs, ABS_MT_POSITION_X) && has_bit(abs, ABS_MT_SLOT);
}

/*
 * Where a device sits is in its sysfs path. On the RG DS, whose two screens
 * both have touch, the bottom one's is on this bus. BananaOS names it.
 */
static int is_bottom(int n)
{
	const char *bus = getenv("BANANA_TOUCH");
	char link[64], path[PATH_MAX];

	snprintf(link, sizeof(link), "/sys/class/input/event%d", n);
	return realpath(link, path) &&
	       strstr(path, bus && *bus ? bus : "fe5e0000.i2c") != NULL;
}

static void span(int fd, int axis, int size, int *min, int *n)
{
	struct input_absinfo a;

	if (ioctl(fd, EVIOCGABS(axis), &a) < 0 || a.maximum <= a.minimum) {
		*min = 0;
		*n = size;
		return;
	}
	*min = a.minimum;
	*n = a.maximum - a.minimum + 1;
}

static void open_touch(void)
{
	const char *given = getenv("FFXI_TOUCH_DEVICE");
	int found = -1;

	if (given && *given)
		found = open(given, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	for (int n = 0; !(given && *given) && n < 32; ++n) {
		char path[32];
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", n);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (!is_touchscreen(fd) || (found >= 0 && !is_bottom(n))) {
			close(fd);
			continue;
		}
		if (found >= 0)
			close(found);
		found = fd;
	}
	g.fd = found;
	if (found < 0)
		return;
	span(found, ABS_MT_POSITION_X, g.w, &g.min_x, &g.span_x);
	span(found, ABS_MT_POSITION_Y, g.h, &g.min_y, &g.span_y);
	for (int i = 0; i < TUI_FINGERS; ++i)
		g.slots[i] = (struct slot){ .id = -1 };
	g.slot = 0;
	fprintf(stderr, "[touch] the second screen's touchscreen: %dx%d\n",
		g.span_x, g.span_y);
}

static void drop_fingers(void)
{
	tui_release(&g.ui);
	for (int i = 0; i < TUI_FINGERS; ++i)
		g.slots[i] = (struct slot){ .id = -1 };
}

/* One report is whole: tells the controls what changed. */
static void report(void)
{
	for (int i = 0; i < TUI_FINGERS; ++i) {
		struct slot *s = &g.slots[i];
		int x = (s->x - g.min_x) * g.w / g.span_x;
		int y = (s->y - g.min_y) * g.h / g.span_y;

		if (s->id < 0 && s->down)
			tui_touch(&g.ui, i, TUI_UP, x, y);
		else if (s->id >= 0 && !s->down)
			tui_touch(&g.ui, i, TUI_DOWN, x, y);
		else if (s->id >= 0 && s->moved)
			tui_touch(&g.ui, i, TUI_MOVE, x, y);
		s->down = s->id >= 0;
		s->moved = 0;
	}
}

static void event(const struct input_event *e)
{
	struct slot *s =
		g.slot >= 0 && g.slot < TUI_FINGERS ? &g.slots[g.slot] : NULL;

	if (e->type == EV_SYN && e->code == SYN_REPORT) {
		report();
	} else if (e->type == EV_SYN && e->code == SYN_DROPPED) {
		drop_fingers();
	} else if (e->type == EV_ABS && e->code == ABS_MT_SLOT) {
		g.slot = e->value;
	} else if (e->type == EV_ABS && s) {
		if (e->code == ABS_MT_TRACKING_ID)
			s->id = e->value;
		else if (e->code == ABS_MT_POSITION_X)
			s->x = e->value, s->moved = 1;
		else if (e->code == ABS_MT_POSITION_Y)
			s->y = e->value, s->moved = 1;
	}
}

static void read_touch(void)
{
	struct input_event e[64];

	for (;;) {
		ssize_t n = read(g.fd, e, sizeof(e));

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && errno != EAGAIN) {
			/* gone: sleep can take the device away */
			drop_fingers();
			close(g.fd);
			g.fd = -1;
		}
		if (n <= 0)
			return;
		for (size_t i = 0; i < (size_t)n / sizeof(*e); ++i)
			event(&e[i]);
	}
}

/* --- the thread --- */

static int SDLCALL run(void *user)
{
	Uint64 tried = 0;

	(void)user;
	if (!panel_art_load(g.game_dir, 1))
		fprintf(stderr,
			"[touch] no window art in %s: the controls are plain\n",
			g.game_dir);
	for (;;) {
		Uint64 now = SDL_GetTicks();
		int page = SDL_SetAtomicInt(&g.page, 0);

		if (page)
			tui_set_page(&g.ui, (enum tui_page)(page - 1));
		if (g.fd < 0 && (!tried || now - tried >= REOPEN_MS)) {
			tried = now;
			open_touch();
		}
		send_ups(now);
		if (panel_game_read(&g.shown) && g.ui.page != TUI_PAGE_KEYS)
			g.ui.dirty = 1;
		g.ui.macro_set = g.shown.macro_page;
		if (g.ui.dirty) {
			panel_draw(&g.ui, &g.shown, g.px);
			gfx_panel_show(g.window, g.px, g.w, g.h);
		}
		struct pollfd p = { .fd = g.fd, .events = POLLIN };

		poll(&p, 1, g.nup ? 10 : 100);
		if (g.fd >= 0 && p.revents)
			read_touch();
	}
	return 0;
}

/* The display that is not the game's (the first). */
static SDL_DisplayID second_display(void)
{
	int n = 0;
	SDL_DisplayID *all = SDL_GetDisplays(&n), found = 0;

	for (int i = 0; all && i < n && !found; ++i)
		if (all[i] != SDL_GetPrimaryDisplay())
			found = all[i];
	SDL_free(all);
	return found;
}

void second_screen_open(int typing, const char *game_dir)
{
	static const struct tui_ops OPS = { on_key, on_text, input_touch_look,
					    panel_game_command };
	static int tried;
	const char *off = getenv("FFXI_SECOND_SCREEN");
	const SDL_DisplayMode *mode;
	SDL_DisplayID display;

	SDL_SetAtomicInt(&g.page, 1 + (typing ? TUI_PAGE_KEYS : TUI_PAGE_MAIN));
	if (tried)
		return;
	tried = 1;
	display = off && *off == '0' ? 0 : second_display();
	mode = display ? SDL_GetDesktopDisplayMode(display) : NULL;
	if (!mode)
		return;
	SDL_PropertiesID p = SDL_CreateProperties();

	g.w = mode->w;
	g.h = mode->h;
	SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
			      "XI on Anything: touch");
	SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER,
			      SDL_WINDOWPOS_CENTERED_DISPLAY(display));
	SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
			      SDL_WINDOWPOS_CENTERED_DISPLAY(display));
	SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, g.w);
	SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, g.h);
	SDL_SetNumberProperty(
		p, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
		(Sint64)(gfx_window_flags() | SDL_WINDOW_BORDERLESS |
			 SDL_WINDOW_FULLSCREEN | SDL_WINDOW_NOT_FOCUSABLE));
	g.window = SDL_CreateWindowWithProperties(p);
	SDL_DestroyProperties(p);
	g.px = (uint32_t *)malloc((size_t)g.w * g.h * 4);
	if (!g.window || !g.px) {
		fprintf(stderr, "[touch] no window on the second screen: %s\n",
			SDL_GetError());
		return;
	}
	g.id = SDL_GetWindowID(g.window);
	g.fd = -1;
	SDL_SetEventFilter(keep_event, NULL);
	tui_init(&g.ui, g.w, g.h, &OPS);
	snprintf(g.game_dir, sizeof(g.game_dir), "%s", game_dir);
	panel_game_start();
	SDL_DetachThread(SDL_CreateThread(run, "second screen", NULL));
	fprintf(stderr, "[touch] controls on the second screen (%dx%d)\n", g.w,
		g.h);
}

void second_screen_game(SDL_Window *game)
{
	const int at =
		(int)SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetPrimaryDisplay());

	if (game && g.window)
		SDL_SetWindowPosition(game, at, at);
}
