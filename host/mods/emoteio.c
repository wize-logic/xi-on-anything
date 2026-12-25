/*
 * The game's Emote List for the Emotes screen. See emoteio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The list object is [0x1066831c]:
 *  - +0x08 its window while open;
 *  - +0x20 its rows, 8 bytes each, the first dword an emote id; +0x44
 *    the row count; +0x30 the cursor row;
 *  - +0x64 the emote DAT: a dword count, then 0x20-byte entries;
 *  - +0x68 the DAT's strings, read with 0x101c9b10.
 * An entry has its id at +0, the row text's string at +2, the help's at
 * +4, its group at +6, the command at +8 and the target at +0x18. A
 * header has no command.
 *
 * The game's rows hold only the page its list shows, so the screen lists
 * the DAT's entries instead: every emote, in the DAT's order, with no
 * group headers.
 *
 * The strings (0x101c9b10) come from a small cache the game fills from
 * the DAT a few frames after the first ask, and a miss gives nothing. So
 * the texts are kept here once read, and only a few misses are asked for
 * at a time, so they do not push each other out of the game's cache.
 *
 * Enter (0x10227380) sends job emotes (ids 0x4c-0x61) at once, refuses
 * chair emotes (0x63-0x6e) whose bit in [0x10668324] is clear, and asks
 * for a target for the rest. 0x102272a0 formats "/%s %s" and calls
 * parse_input (line, 0).
 *
 * The list opens with its sort tab, "menu    abisortw" ([0x106682fc]).
 * When the list's cursor moves (0x102276a0), a mouse over that tab sends
 * the list its Option event (8), which moves the keys into the sort
 * options. Under our sheet the game's mouse can sit anywhere, so the tab
 * is shut as the list opens, and again if a live one draws later. It is
 * opened again only for our Sort.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "build.h"
#include "emoteio.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "../svc/chat.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_EMOTE_OPEN) && defined(FFXI_MODS_EMOTE_LIST_OBJ) &&   \
	defined(FFXI_MODS_EMOTE_TEXT) && defined(FFXI_MODS_EMOTE_JOBS) &&   \
	defined(FFXI_MODS_EMOTE_CHAIRS) && defined(FFXI_MODS_MENU_CLOSE) && \
	defined(FFXI_MODS_MENU_MGR)
#define EMOTE 1
#endif

enum {
	O_WINDOW = 0x08,
	O_DAT = 0x64,
	O_STRINGS = 0x68,
	E_SIZE = 0x20,
	E_TEXT = 0x02,
	E_HELP = 0x04,
	E_COMMAND = 0x08,
	E_ARG = 0x18,
	JOB_FIRST = 0x4c,
	JOB_LAST = 0x61,
	CHAIR_FIRST = 0x63,
	CHAIR_LAST = 0x6e,
	/* string misses asked of the game's cache per pass */
	ASKS = 6,
	CACHE = 1024,
	EV_OPTION = 8,
	VT_INPUT = 0x18,
	MAX_ROWS = 512,
};

#if defined(EMOTE)
static uint32_t list(void)
{
	uint32_t o = rd32(FFXI_MODS_EMOTE_LIST_OBJ);

	return o && xi_mapped(o, 0x70) ? o : 0;
}

/* The DAT's entries, as 0x10226d10 walks them; 0 if not loaded. */
static uint32_t entries(uint32_t o, uint32_t *n)
{
	uint32_t dat = rd32(o + O_DAT);

	*n = 0;
	if (!dat || !rd32(o + O_STRINGS) || !xi_mapped(dat, 4))
		return 0;
	*n = rd32(dat);
	if (*n > MAX_ROWS || !xi_mapped(dat + 4, *n * E_SIZE)) {
		*n = 0;
		return 0;
	}
	return dat + 4;
}

/* The emotes' DAT entries, as the last eio_count found them. */
static uint32_t g_rows[MAX_ROWS];
/* A sort tab drew that is not closing: shut it on the next frame. */
static int g_tab_live;
static int g_nrows;

static void copy(uint32_t from, char *out, size_t n)
{
	size_t i = 0;

	while (from && i + 1 < n && xi_mapped(from + i, 1) && rd8(from + i)) {
		out[i] = (char)rd8(from + i);
		++i;
	}
	out[i] = 0;
}

/* Strings read so far, by index; a slot's text is "" until read. */
static struct {
	int asks, missing;
	int16_t key[CACHE];
	char text[CACHE][EIO_HELP];
} C;

static void text(uint32_t o, uint32_t index, char *out, size_t n)
{
	uint32_t s, k = index % CACHE;

	out[0] = 0;
	if (C.key[k] == (int16_t)index && C.text[k][0]) {
		snprintf(out, n, "%s", C.text[k]);
		return;
	}
	if (C.asks <= 0) {
		++C.missing;
		return;
	}
	--C.asks;
	s = guest_thiscall(FFXI_MODS_EMOTE_TEXT, rd32(o + O_STRINGS), 1,
			   &index);
	copy(s, out, n);
	if (!out[0]) {
		++C.missing;
		return;
	}
	C.key[k] = (int16_t)index;
	snprintf(C.text[k], sizeof(C.text[k]), "%s", out);
}

static int input(uint32_t o, int ev)
{
	uint32_t vt = rd32(o);

	if (!vt || !xi_mapped(vt + VT_INPUT, 4))
		return 0;
	guest_thiscall(rd32(vt + VT_INPUT), o, 2,
		       (uint32_t[]){ (uint32_t)ev, 0 });
	return 1;
}

static void shut(const char *name)
{
	uint32_t s = gheap_strdup(name);

	if (s)
		guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &s);
}
#endif

int eio_ready(void)
{
#if defined(EMOTE)
	return list() != 0;
#else
	return 0;
#endif
}

int eio_open(void)
{
#if defined(EMOTE)
	uint32_t o = list();

	if (!o)
		return 0;
	/* one left open from Sort may still be sorting: open it afresh */
	if (rd32(o + O_WINDOW))
		eio_close();
	mods_emote_list();
	shut("menu    abisortw");
	g_tab_live = 0;
	return 1;
#else
	return 0;
#endif
}

void eio_close(void)
{
#if defined(EMOTE)
	uint32_t o = list();

	if (!o || !rd32(o + O_WINDOW))
		return;
	/* the two windows 0x10226b70 opens */
	shut("menu    abisortw");
	shut("menu    emote   ");
#endif
}

int eio_count(void)
{
#if defined(EMOTE)
	uint32_t o = list(), n, e = o ? entries(o, &n) : 0;

	C.asks = ASKS;
	C.missing = 0;
	g_nrows = 0;
	for (uint32_t i = 0; e && i < n; ++i, e += E_SIZE)
		if (rd8(e + E_COMMAND))
			g_rows[g_nrows++] = e;
	return g_nrows;
#else
	return 0;
#endif
}

int eio_missing(void)
{
#if defined(EMOTE)
	return C.missing;
#else
	return 0;
#endif
}

int eio_row(int i, struct eio_row *out)
{
#if defined(EMOTE)
	uint32_t o = list(), e, bit;
	int id;

	memset(out, 0, sizeof(*out));
	if (!o || i < 0 || i >= g_nrows)
		return 0;
	e = g_rows[i];
	id = (int)rd16(e);
	out->id = id;
	copy(e + E_COMMAND, out->command, sizeof(out->command));
	copy(e + E_ARG, out->arg, sizeof(out->arg));
	text(o, rd16(e + E_TEXT), out->text, sizeof(out->text));
	text(o, rd16(e + E_HELP), out->help, sizeof(out->help));
	/* 0x10226af0 and 0x10226b40: a clear bit greys the row */
	if (id >= JOB_FIRST && id <= JOB_LAST) {
		bit = 1u << (id - JOB_FIRST);
		out->dim = !(rd32(FFXI_MODS_EMOTE_JOBS) & bit);
	} else if (id >= CHAIR_FIRST && id <= CHAIR_LAST) {
		bit = 1u << (id - CHAIR_FIRST);
		out->dim = !(rd16(FFXI_MODS_EMOTE_CHAIRS) & bit);
		out->blocked = out->dim;
	}
	return 1;
#else
	(void)i;
	memset(out, 0, sizeof(*out));
	return 0;
#endif
}

/* The current target's name for the log, as target.cpp reads it. */
static void target_name(char *out, size_t n)
{
	enum { ENT_NAME = 0x7c, NAME = 24 };
	uint32_t t = xi_game_char() ? xi_game_target() : 0;
	uint32_t index = t ? xi_game_rd32(t) : 0;
	uint32_t ent = index ? xi_game_entity(index) : 0;
	char name[NAME + 1] = "";

	if (ent)
		xi_game_rd(ent + ENT_NAME, name, NAME);
	snprintf(out, n, "%s", ent ? name : "no target");
}

int eio_perform(int i, int motion)
{
	char who[32];
	struct eio_row r;
	char line[64];
	int n;

	if (!eio_row(i, &r) || r.blocked || !r.command[0]) {
		fprintf(stderr, "[emote] row %d not sent: %s\n", i,
			!r.command[0] ? "no command" : "the game refuses it");
		return 0;
	}
	/* the game asks for a target first; Perform uses the current one */
	if (r.arg[0] == '<' && !strncmp(r.arg, "<st", 3))
		snprintf(r.arg, sizeof(r.arg), "<t>");
	n = snprintf(line, sizeof(line), "/%s", r.command);
	if (r.arg[0])
		n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", r.arg);
	if (motion)
		snprintf(line + n, sizeof(line) - (size_t)n, " motion");
	target_name(who, sizeof(who));
	fprintf(stderr, "[emote] send %s (<t> = %s)\n", line, who);
	xi_chat_queue_game(0, line);
	return 1;
}

int eio_shown(void)
{
#if defined(EMOTE)
	uint32_t o = list();

	return o && rd32(o + O_WINDOW);
#else
	return 0;
#endif
}

void eio_tab_drawn(uint32_t win)
{
#if defined(EMOTE)
	enum { WIN_CLOSING = 0x6e }; /* set by the close (0x1015fe50) */

	if (win && !rd8(win + WIN_CLOSING))
		g_tab_live = 1;
#else
	(void)win;
#endif
}

int eio_shut_options(void)
{
#if defined(EMOTE)
	if (!g_tab_live)
		return 0;
	g_tab_live = 0;
	shut("menu    abisortw");
	return 1;
#else
	return 0;
#endif
}

int eio_options(void)
{
#if defined(EMOTE)
	uint32_t o = list();

	if (!o || !rd32(o + O_WINDOW))
		return 0;
	/* the options need the sort tab, shut while ours showed */
	mods_emote_list();
	return input(o, EV_OPTION);
#else
	return 0;
#endif
}
