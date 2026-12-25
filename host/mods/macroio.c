/*
 * The game's macros of the current set for the Macros screen. See
 * macroio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The container is c = [[0x10663954] + 4] (0x101a30e0 builds
 * it):
 *  - macro n (0-19) at c + 4 + n * 0x17c: line k (0-5) at +4 + k * 0x3d,
 *    the name at +0x172;
 *  - +0x1db8 the set * 2, +0x1dbc the book * 20 + the set * 2, +0x1dc0
 *    the book; +0x21c4 the running macro's next line, -1 when none.
 * The game's editor (0x101a7460) commits with SetName (0x101a32c0, at
 * most 8 letters) and SetLine (0x101a3250, at most 60). Set changes
 * (0x101a3f50 (c, set * 2), as the set keys call it) save the set left
 * with 0x101a3d20 (c, [c + 0x1dbc] / 2, "").
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "macroio.h"
#include "mods.h"
#include "../svc/gameui.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_MACRO_CTL) && defined(FFXI_MODS_MACRO_GET_LINE) &&      \
	defined(FFXI_MODS_MACRO_SET_LINE) &&                                  \
	defined(FFXI_MODS_MACRO_SET_NAME) && defined(FFXI_MODS_MACRO_SAVE) && \
	defined(FFXI_MODS_MACRO_SET_SET)
#define MACRO 1
#endif

enum {
	CTL_CONTAINER = 0x4,
	C_MACROS = 0x4,
	MACRO_SIZE = 0x17c,
	M_LINES = 0x4,
	M_NAME = 0x172,
	C_SET2 = 0x1db8,
	C_FILE2 = 0x1dbc,
	C_BOOK = 0x1dc0,
	C_RUN_LINE = 0x21c4,
	C_SIZE = 0x21c8,
};

enum { NWINDOWS = 10, NCHECKS = 3 };

/*
 * The game's equipment set windows. Its Macros menu stays open under them
 * and takes the keys after them, so it is closed when they are.
 */
static const char *const EQSETS[] = { "mcresmn", "mcresed", "mcres20" };

/* Frames the equipment set windows get to show before we give up. */
enum { EQSET_WAIT = 300 };

static struct {
	int wait; /* frames left for them to show; 0 when not waiting */
	int seen;
} eq;

static struct {
	int checked, ok; /* the layout check, once */
	int fake;
	int fake_set; /* fake: the set changed to, plus 1; 0 for none */
	int faked[MCIO_MACROS]; /* fake: macro n is in copy[n] */
	struct mcio_macro copy[MCIO_MACROS];
} g;

int mcio_fake(void)
{
	static int read;
	const char *v;

	if (!read) {
		read = 1;
		v = getenv("XI_MODS_FAKE_MACRO");
		g.fake = v && v[0] && strcmp(v, "0") != 0;
	}
	return g.fake;
}

#if defined(MACRO)
/* The game's macro windows: none may be open while we write. */
static const char *const WINDOWS[NWINDOWS] = {
	"mcrmenu",  "mcrselec", "mcrselop", "mcr1edit", "mcr2edit",
	"mcr1edlo", "mcr2edlo", "mcrbedit", "mcrledit", "macro",
};

static uint32_t container(void)
{
	uint32_t ctl = rd32(FFXI_MODS_MACRO_CTL);
	uint32_t c = ctl ? rd32(ctl + CTL_CONTAINER) : 0;

	return c && xi_mapped(c, C_SIZE) ? c : 0;
}

static uint32_t macro_at(uint32_t c, int n)
{
	return c + C_MACROS + (uint32_t)n * MACRO_SIZE;
}

static void copy_in(uint32_t a, char *out, size_t n)
{
	size_t i = 0;

	while (i + 1 < n && rd8(a + i)) {
		out[i] = (char)rd8(a + i);
		++i;
	}
	out[i] = 0;
}

/* Our layout against the game's own GetLine (0x101a3290). */
static int layout_ok(uint32_t c)
{
	static const int at[NCHECKS][2] = { { 0, 0 }, { 7, 3 }, { 19, 5 } };

	for (int i = 0; i < NCHECKS; ++i) {
		int n = at[i][0], k = at[i][1];
		uint32_t want =
			macro_at(c, n) + M_LINES + (uint32_t)k * MCIO_LINE;
		uint32_t got = guest_thiscall(FFXI_MODS_MACRO_GET_LINE, c, 2,
					      (uint32_t[]){ (uint32_t)n,
							    (uint32_t)k });

		if (got != want)
			return 0;
	}
	return 1;
}

static uint32_t guest_text(const char *s)
{
	return gheap_strdup(s);
}
#endif

int mcio_ready(void)
{
#if defined(MACRO)
	uint32_t c = container();

	if (!c)
		return 0;
	if (!g.checked) {
		g.checked = 1;
		g.ok = layout_ok(c);
		for (unsigned int i = 0; i < NWINDOWS; ++i)
			gameui_watch(WINDOWS[i]);
		if (!g.ok)
			fprintf(stderr, "[macro] the game's layout differs; "
					"editing is off\n");
	}
	return g.ok;
#else
	return 0;
#endif
}

int mcio_where(int *book, int *set)
{
#if defined(MACRO)
	uint32_t c = container();

	if (!c)
		return 0;
	*book = (int)rd32(c + C_BOOK);
	*set = (int)rd32(c + C_SET2) / 2;
	if (mcio_fake() && g.fake_set)
		*set = g.fake_set - 1;
	return *book >= 0 && *book < 40 && *set >= 0 && *set < MCIO_SETS;
#else
	(void)book;
	(void)set;
	return 0;
#endif
}

int mcio_read(int n, struct mcio_macro *out)
{
	memset(out, 0, sizeof(*out));
	if (n < 0 || n >= MCIO_MACROS || !mcio_ready())
		return 0;
	if (mcio_fake() && g.faked[n]) {
		*out = g.copy[n];
		return 1;
	}
#if defined(MACRO)
	{
		uint32_t m = macro_at(container(), n);

		copy_in(m + M_NAME, out->name, sizeof(out->name));
		for (int k = 0; k < MCIO_LINES; ++k)
			copy_in(m + M_LINES + (uint32_t)k * MCIO_LINE,
				out->lines[k], sizeof(out->lines[k]));
	}
	return 1;
#else
	return 0;
#endif
}

int mcio_editable(void)
{
#if defined(MACRO)
	uint32_t c = container();

	/* without the window sites we cannot see the editor: no writes */
	if (!c || !mcio_ready() || !gameui_ready())
		return 0;
	if (rd32(c + C_RUN_LINE) != 0xffffffffu)
		return 0;
	for (unsigned int i = 0; i < NWINDOWS; ++i)
		if (gameui_window_up(WINDOWS[i]))
			return 0;
	return 1;
#else
	return 0;
#endif
}

int mcio_write(int n, const struct mcio_macro *m)
{
	if (n < 0 || n >= MCIO_MACROS || !mcio_editable())
		return 0;
	if (strlen(m->name) >= MCIO_NAME)
		return 0;
	for (int k = 0; k < MCIO_LINES; ++k)
		if (strlen(m->lines[k]) >= MCIO_LINE)
			return 0;
	if (mcio_fake()) {
		g.copy[n] = *m;
		g.faked[n] = 1;
		fprintf(stderr, "[macro] fake: write %s %d \"%s\"\n",
			n < 10 ? "Ctrl" : "Alt", (n + 1) % 10, m->name);
		for (int k = 0; k < MCIO_LINES; ++k)
			fprintf(stderr, "[macro] fake:   %d \"%s\"\n", k + 1,
				m->lines[k]);
		fprintf(stderr, "[macro] fake: save (not done)\n");
		return 1;
	}
#if defined(MACRO)
	{
		uint32_t c = container(), t, ok = 1;
		uint32_t blank = guest_text("");

		t = guest_text(m->name);
		if (!t || !blank) {
			if (t)
				gheap_free(t);
			if (blank)
				gheap_free(blank);
			return 0;
		}
		ok &= guest_thiscall(FFXI_MODS_MACRO_SET_NAME, c, 2,
				     (uint32_t[]){ (uint32_t)n, t }) == 1;
		gheap_free(t);
		for (int k = 0; k < MCIO_LINES; ++k) {
			t = guest_text(m->lines[k]);
			if (!t) {
				gheap_free(blank);
				return 0;
			}
			ok &= guest_thiscall(FFXI_MODS_MACRO_SET_LINE, c, 3,
					     (uint32_t[]){ (uint32_t)n,
							   (uint32_t)k, t }) ==
			      1;
			gheap_free(t);
		}
		guest_thiscall(FFXI_MODS_MACRO_SAVE, c, 2,
			       (uint32_t[]){ rd32(c + C_FILE2) / 2, blank });
		gheap_free(blank);
		return (int)ok;
	}
#else
	return 0;
#endif
}

int mcio_equip_sets(void)
{
	if (mods_sub_menu_row(MOD_SUB_MACROS, 2) != 2)
		return 0;
	/* without the window sites we cannot tell when they close */
	if (!gameui_ready())
		return 1;
	for (unsigned int i = 0; i < sizeof(EQSETS) / sizeof(*EQSETS); ++i)
		gameui_watch(EQSETS[i]);
	eq.wait = EQSET_WAIT;
	eq.seen = 0;
	return 1;
}

void mcio_frame(void)
{
	int up = 0;

	if (!eq.wait)
		return;
	for (unsigned int i = 0; i < sizeof(EQSETS) / sizeof(*EQSETS); ++i)
		up |= gameui_window_up(EQSETS[i]);
	if (up) {
		eq.seen = 1;
		return;
	}
	if (!eq.seen && --eq.wait > 0)
		return;
	eq.wait = 0;
	if (mods_sub_menu_close(MOD_SUB_MACROS))
		fprintf(stderr, "[macro] closed the game's Macros menu\n");
}

int mcio_set(int set)
{
	if (set < 0 || set >= MCIO_SETS || !mcio_editable())
		return 0;
	if (mcio_fake()) {
		fprintf(stderr, "[macro] fake: change to set %d (not done)\n",
			set + 1);
		/* the label moves; the macros shown are still the game's */
		g.fake_set = set + 1;
		memset(g.faked, 0, sizeof(g.faked));
		return 1;
	}
#if defined(MACRO)
	guest_thiscall(FFXI_MODS_MACRO_SET_SET, container(), 1,
		       (uint32_t[]){ (uint32_t)set * 2 });
	return 1;
#else
	return 0;
#endif
}
