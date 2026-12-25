/*
 * The game's equipment sets for the Edit Equip. Set screen. See
 * eqsetio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The set object [0x1066398c] caches one page of 20 records
 * of 0x50 bytes, as the files hold them: the name, then 4 bytes a slot
 * (kind | bag << 2, index, item id). Record (0x101aa100) gives a set's
 * record in that cache. Page load (0x101a9ee0) fills the cache from the
 * file, or defaults (0x101a9e60) when there is none, and page save
 * (0x101a9f90) writes it back.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "eqsetio.h"
#include "gthread.h"
#include "mods.h"
#include "../svc/gameui.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_EQSET_OBJ) && defined(FFXI_MODS_EQSET_RECORD) && \
	defined(FFXI_MODS_EQSET_PAGE_LOAD) &&                          \
	defined(FFXI_MODS_EQSET_PAGE_DEFAULTS) &&                      \
	defined(FFXI_MODS_EQSET_PAGE_SAVE) && defined(FFXI_MODS_MENU_IS_OPEN)
#define EQSET 1
#endif

enum { RECORD = 0x50, R_SLOTS = 0x10 };

/* The set menu and slot grid open over the set list. */
static const char *const WINDOWS[] = { "mcresmn", "mcresed" };

static struct {
	int fake;
	unsigned char faked[EQIO_SETS];
	struct eqset copy[EQIO_SETS];
} g;

int eqio_fake(void)
{
	static int read;
	const char *v;

	if (!read) {
		read = 1;
		v = getenv("XI_MODS_FAKE_EQSET");
		g.fake = v && v[0] && strcmp(v, "0") != 0;
	}
	return g.fake;
}

int eqio_ready(void)
{
#if defined(EQSET)
	return 1;
#else
	return eqio_fake();
#endif
}

int eqio_editable(void)
{
	static int watched;

	if (!eqio_ready() || mods_eqset_list_open())
		return 0;
	if (!watched) {
		for (unsigned int i = 0; i < sizeof(WINDOWS) / sizeof(*WINDOWS);
		     ++i)
			gameui_watch(WINDOWS[i]);
		watched = 1;
	}
	for (unsigned int i = 0; i < sizeof(WINDOWS) / sizeof(*WINDOWS); ++i)
		if (gameui_window_up(WINDOWS[i]))
			return 0;
	return 1;
}

int eqio_read(int page, struct eqset out[EQSET_PER_PAGE])
{
	int have = eqsets_load(page, out);

	if (!eqio_fake() || page < 0 || page >= EQSET_PAGES)
		return have;
	for (int i = 0; i < EQSET_PER_PAGE; ++i) {
		int set = page * EQSET_PER_PAGE + i;

		if (g.faked[set]) {
			out[i] = g.copy[set];
			have = 1;
		}
	}
	return have;
}

#if defined(EQSET)
static void put(uint32_t rec, const struct eqset *s)
{
	size_t n = strnlen(s->name, EQIO_NAME);

	for (size_t i = 0; i < R_SLOTS; ++i)
		wr8(rec + (uint32_t)i, i < n ? (uint8_t)s->name[i] : 0);
	for (int k = 0; k < 16; ++k) {
		uint32_t e = rec + R_SLOTS + 4 * (uint32_t)k;
		int item = s->slot[k].kind == EQSET_ITEM;

		wr8(e, (uint8_t)((s->slot[k].kind & 3) |
				 (item ? s->slot[k].bag << 2 : 0)));
		wr8(e + 1, item ? s->slot[k].index : 0);
		wr16(e + 2, item ? s->slot[k].id : 0);
	}
}
#endif

int eqio_write(int set, const struct eqset *s)
{
	if (set < 0 || set >= EQIO_SETS || !eqio_editable())
		return 0;
	if (eqio_fake()) {
		g.copy[set] = *s;
		g.copy[set].name[EQIO_NAME] = 0;
		g.faked[set] = 1;
		fprintf(stderr, "[eqset] fake write set %d \"%s\"\n", set + 1,
			g.copy[set].name);
		for (int k = 0; k < 16; ++k)
			if (s->slot[k].kind != EQSET_LEAVE)
				fprintf(stderr,
					"[eqset]   slot %d: %d %d %d item %d\n",
					k, s->slot[k].kind, s->slot[k].bag,
					s->slot[k].index, s->slot[k].id);
		return 1;
	}
#if defined(EQSET)
	{
		uint32_t obj = rd32(FFXI_MODS_EQSET_OBJ), page, rec, idx;

		if (!obj)
			return 0;
		/* the save writes the cached page: make the cache that page */
		page = (uint32_t)set / EQSET_PER_PAGE;
		if (!(guest_thiscall(FFXI_MODS_EQSET_PAGE_LOAD, obj, 1, &page) &
		      0xff))
			guest_thiscall(FFXI_MODS_EQSET_PAGE_DEFAULTS, obj, 1,
				       &page);
		idx = (uint32_t)set;
		rec = guest_thiscall(FFXI_MODS_EQSET_RECORD, obj, 1, &idx);
		if (!rec || !xi_mapped(rec, RECORD))
			return 0;
		put(rec, s);
		return guest_thiscall(FFXI_MODS_EQSET_PAGE_SAVE, obj, 1,
				      &page) &
		       0xff;
	}
#else
	return 0;
#endif
}

int eqio_use_current(int set)
{
	if (eqio_fake()) {
		fprintf(stderr, "[eqset] fake use current for set %d\n",
			set + 1);
		return 1;
	}
	return eqio_editable() && mods_eqset_save(set);
}

int eqio_equip(int set)
{
	if (eqio_fake()) {
		fprintf(stderr, "[eqset] fake equip set %d\n", set + 1);
		return 1;
	}
	return mods_eqset_apply(set);
}

int eqio_style(int set)
{
	if (eqio_fake()) {
		fprintf(stderr, "[eqset] fake style lock set %d\n", set + 1);
		return 1;
	}
	return mods_eqset_style(set);
}
