/*
 * A log of the game's windows. See winlog.h.
 *
 * The window manager [0x106229f0] lists its open windows: each node has
 * the next one at +0, a skip byte at +0x14 and the window at +0x10. A
 * window's layout is at [+4], its name at +0x46, as "menu    logwindo".
 * A window that closes stays in the list a while with state 0xe at +0x10
 * or byte +0x70 set; it counts as closed then.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "winlog.h"
#include "../svc/xi.h"

enum {
	NODE_SKIP = 0x14,
	NODE_WIN = 0x10,
	WIN_LAYOUT = 0x4,
	WIN_STATE = 0x10,
	WIN_CLOSED = 0x70,
	LAYOUT_NAME = 0x46,
	STATE_CLOSED = 0xe,
	NAME = 8, /* the name after "menu    " */
	MAX_WINS = 96,
};

#if defined(FFXI_MODS_MENU_MGR)
struct win {
	uint32_t at;
	char name[NAME + 1];
};

static struct {
	int read, on;
	int n;
	struct win w[MAX_WINS];
} g;

static int on(void)
{
	const char *v;

	if (!g.read) {
		g.read = 1;
		v = getenv("XI_MODS_WINLOG");
		g.on = v && v[0] && strcmp(v, "0") != 0;
	}
	return g.on;
}

static void name_of(uint32_t layout, char *out)
{
	int k = 0;

	/* skip "menu    " */
	for (int i = 0; i < NAME; ++i) {
		char c = (char)rd8(layout + LAYOUT_NAME + 8 + (uint32_t)i);

		if (c < ' ' || c > '~')
			break;
		out[k++] = c;
	}
	while (k > 0 && out[k - 1] == ' ')
		--k;
	out[k] = 0;
}

static int find(const struct win *list, int n, const struct win *w)
{
	for (int i = 0; i < n; ++i)
		if (list[i].at == w->at && !strcmp(list[i].name, w->name))
			return i;
	return -1;
}
#endif

void winlog_frame(void)
{
#if defined(FFXI_MODS_MENU_MGR)
	struct win now[MAX_WINS];
	int n = 0;

	if (!on())
		return;
	for (uint32_t node = rd32(FFXI_MODS_MENU_MGR); node && n < MAX_WINS;
	     node = rd32(node)) {
		uint32_t w = rd32(node + NODE_WIN), layout;

		if (rd8(node + NODE_SKIP) || !w || rd8(w + WIN_CLOSED) ||
		    rd32(w + WIN_STATE) == STATE_CLOSED)
			continue;
		layout = rd32(w + WIN_LAYOUT);
		if (!layout)
			continue;
		now[n].at = w;
		name_of(layout, now[n].name);
		if (find(now, n, &now[n]) < 0)
			++n;
	}
	for (int i = 0; i < n; ++i)
		if (find(g.w, g.n, &now[i]) < 0)
			fprintf(stderr, "[win] open %s\n", now[i].name);
	for (int i = 0; i < g.n; ++i)
		if (find(now, n, &g.w[i]) < 0)
			fprintf(stderr, "[win] close %s\n", g.w[i].name);
	memcpy(g.w, now, sizeof(now[0]) * (size_t)n);
	g.n = n;
#endif
}
