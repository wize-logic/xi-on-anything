/*
 * The player's own macros, read from the game's files, and a runner that
 * sends their lines to the game one at a time.
 *
 * The game keeps a character's macros in USER/<id>/: one file per set, ten
 * sets to a book. Set s of book b (both from 0) is mcr<n>.dat with
 * n = b * 10 + s, and mcr.dat for n = 0. A file is a 24-byte header, then
 * 20 macros of 380 bytes: Ctrl 1-0, then Alt 1-0. A macro is 4 bytes, 6 lines
 * of 61 bytes, then a name of 10 (Shift-JIS, each zero-ended).
 *
 * The runner follows the game's /wait <seconds> lines and <wait N> at a
 * line's end.
 */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "macros.h"
#include "plat.h"
#include "../svc/xi.h"

enum {
	HEADER = 24,
	MACRO = 380,
	LINE = 61,
	NAME = 10,
	FILE_SIZE = HEADER + 20 * MACRO,
};

static char g_user[1100]; /* USER/<id>/, "" until found */

/*
 * The character's folder: the one under USER whose macros changed last.
 * The game writes them there as the player edits them.
 */
static int find_user(void)
{
	char root[1100], path[1200];
	uint64_t best = 0;
	const char *e;
	PlatDir *d;
	PlatStat st;

	snprintf(root, sizeof(root), "%sUSER", xi_game_dir());
	d = plat_dir_open(root);
	if (!d)
		return 0;
	while ((e = plat_dir_next(d))) {
		snprintf(path, sizeof(path), "%s/%s/mcr.dat", root, e);
		if (plat_stat(path, &st) && st.mtime_ms >= best) {
			best = st.mtime_ms;
			snprintf(g_user, sizeof(g_user), "%s/%s/", root, e);
		}
	}
	plat_dir_close(d);
	return g_user[0] != 0;
}

const char *macros_user_dir(void)
{
	if (!g_user[0])
		find_user();
	return g_user;
}

static void copy_text(char *out, size_t n, const uint8_t *in, size_t max)
{
	size_t i;

	for (i = 0; i < max && in[i] && i + 1 < n; ++i)
		out[i] = (char)in[i];
	out[i] = 0;
}

int macros_load(int book, int set, struct macro_set *out)
{
	static uint8_t buf[FILE_SIZE];
	int n = book * 10 + set;
	char path[1200];
	PlatFile *f;
	int64_t got;

	memset(out, 0, sizeof(*out));
	if (!g_user[0] && !find_user())
		return 0;
	if (n)
		snprintf(path, sizeof(path), "%smcr%d.dat", g_user, n);
	else
		snprintf(path, sizeof(path), "%smcr.dat", g_user);
	f = plat_file_open(path, PLAT_READ);
	if (!f)
		return 0;
	got = plat_file_read(f, buf, sizeof(buf));
	plat_file_close(f);
	if (got != FILE_SIZE)
		return 0;
	for (int m = 0; m < 20; ++m) {
		const uint8_t *p = buf + HEADER + m * MACRO;
		struct macro *mc = &out->m[m];

		for (int l = 0; l < MACRO_LINES; ++l)
			copy_text(mc->line[l], sizeof(mc->line[l]),
				  p + 4 + l * LINE, LINE);
		copy_text(mc->name, sizeof(mc->name), p + 4 + 6 * LINE, NAME);
	}
	return 1;
}

/* --- running ------------------------------------------------------------- */

static struct macro g_run;
static int g_line = MACRO_LINES; /* the next line; MACRO_LINES when idle */
static double g_wait; /* seconds left before it */

void macros_run(const struct macro *m)
{
	g_run = *m;
	g_line = 0;
	g_wait = 0;
}

int macros_running(void)
{
	return g_line < MACRO_LINES;
}

/* "/wait 1.5": its seconds, or -1. */
static double wait_line(const char *s)
{
	if (strncmp(s, "/wait", 5) || (s[5] && !isspace((unsigned char)s[5])))
		return -1;
	return atof(s + 5);
}

/* A trailing "<wait N>": cut from s, its seconds returned. */
static double trailing_wait(char *s)
{
	char *w = strstr(s, "<wait");
	double v;

	if (!w)
		return 0;
	v = atof(w + 5);
	while (w > s && isspace((unsigned char)w[-1]))
		--w;
	*w = 0;
	return v;
}

void macros_frame(double dt)
{
	char line[LINE + 1];
	double w;

	while (g_line < MACRO_LINES) {
		if (g_wait > 0) {
			g_wait -= dt;
			return;
		}
		snprintf(line, sizeof(line), "%s", g_run.line[g_line++]);
		if (!line[0])
			continue;
		w = wait_line(line);
		if (w >= 0) {
			g_wait = w;
			continue;
		}
		g_wait = trailing_wait(line);
		xi_chat_queue(1, line);
	}
}
