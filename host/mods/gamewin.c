/*
 * The game's small Mog House windows. See gamewin.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * Picture menus ("rmlo1", "plnt1" and the rest) keep a handler object in
 * a global. Its input at vtable +0x18 takes (event, row): 5 confirms a
 * row, 6 cancels.
 *
 * The safe picker [0x1066439c] ("bankmenu") keeps its caller's callback
 * at +0x14 while open. Its input (0x101d83d0, event, row) calls back with
 * container 1 for row 1 and 9 for row 2. Row 2 is greyed unless
 * 0x100f99d0([0x104e0f48]) has bit 0.
 *
 * The item list [0x106648f8] shows the entries of its source at +0x5c.
 * Its entries are at [+0x58], 0x54 apart, [+0x50] of them, each with its
 * item at +0x48 (id word at +0, slot byte at +2). Their colours are at
 * [+0x38] + 0xc, the same apart: 0x80404040 and 0x80602020 are refused.
 * Its input (0x101f4280) hands event 6 to the source as a cancel. Event
 * 5 takes the entry at the menu's cursor, word [[+8]+0x4c] from 1, plus
 * the first entry shown, word [+0x1e] from 0, less 1.
 *
 * The count window [0x105793b8] ("itemctrl") asks how many of a stack.
 * While open it keeps its caller's callback at +0x24, the most at byte
 * +0x22 and the count at byte +0x23. Its input (0x1013bbb0) calls back
 * with that count on event 5 row 1, and with -1 on event 6.
 *
 * The gil window [0x10579404] ("moneyctr") is the same, with dwords: the
 * callback at +0x2c, the most at +0x24 and the amount at +0x28. Its
 * input is 0x101420b0.
 */
#include <stdint.h>
#include <stdio.h>

#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"

#if defined(FFXI_MODS_SAFE_PICKER) && defined(FFXI_MODS_SAFE_PICKER_INPUT) && \
	defined(FFXI_MODS_HOUSE_SAFE2) && defined(FFXI_MODS_HOUSE_CHAR)
#define SAFES 1
#endif
#if defined(FFXI_MODS_ITEM_WIN) && defined(FFXI_MODS_ITEM_WIN_INPUT)
#define ITEMS 1
#endif
#if defined(FFXI_MODS_COUNT_WIN) && defined(FFXI_MODS_COUNT_WIN_INPUT)
#define COUNTS 1
#endif
#if defined(FFXI_MODS_GIL_WIN) && defined(FFXI_MODS_GIL_WIN_INPUT)
#define GIL 1
#endif

enum {
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	VT_INPUT = 0x18,
	PICKER_CALLBACK = 0x14,
	WIN_MENU = 0x8,
	WIN_TOP = 0x1e,
	WIN_COLOURS = 0x38,
	WIN_COUNT = 0x50,
	WIN_ENTRIES = 0x58,
	WIN_SOURCE = 0x5c,
	MENU_CURSOR = 0x4c,
	ROW_SIZE = 0x54,
	ROW_ENTRY = 0x48,
	ROW_COLOUR = 0xc,
	COUNT_MOST = 0x22,
	COUNT_NOW = 0x23,
	COUNT_CALLBACK = 0x24,
	GIL_MOST = 0x24,
	GIL_NOW = 0x28,
	GIL_CALLBACK = 0x2c,
};

/* the item list's colours for a row it refuses */
static const uint32_t GREY = 0x80404040u, GREY_RED = 0x80602020u;

int gamewin_menu_open(const char *name, uint32_t *held)
{
#if defined(FFXI_MODS_MENU_IS_OPEN)
	if (!*held)
		*held = gheap_strdup(name);
	return *held &&
	       guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, held) & 0xff;
#else
	(void)name;
	(void)held;
	return 0;
#endif
}

static void menu_input(uint32_t at, int event, int row)
{
	uint32_t h = at ? rd32(at) : 0;
	uint32_t args[2] = { (uint32_t)event, (uint32_t)row };

	if (h)
		guest_thiscall(rd32(rd32(h) + VT_INPUT), h, 2, args);
}

void gamewin_menu_pick(uint32_t at, int row)
{
	menu_input(at, EV_CONFIRM, row);
}

void gamewin_menu_cancel(uint32_t at)
{
	menu_input(at, EV_CANCEL, 0);
}

void gamewin_menu_close(const char *name)
{
#if defined(FFXI_MODS_MENU_CLOSE) && defined(FFXI_MODS_MENU_MGR)
	uint32_t n = gheap_strdup(name);

	if (!n)
		return;
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &n);
	gheap_free(n);
#else
	(void)name;
#endif
}

int gamewin_safes(int *safe2)
{
#if defined(SAFES)
	uint32_t p = rd32(FFXI_MODS_SAFE_PICKER), arg;

	*safe2 = 0;
	if (!p || !rd32(p + PICKER_CALLBACK))
		return 0;
	arg = rd32(FFXI_MODS_HOUSE_CHAR);
	*safe2 = guest_call(FFXI_MODS_HOUSE_SAFE2, 1, &arg) & 1;
	return 1;
#else
	*safe2 = 0;
	return 0;
#endif
}

void gamewin_pick_safe(int row)
{
#if defined(SAFES)
	uint32_t p = rd32(FFXI_MODS_SAFE_PICKER);
	uint32_t args[2] = { row ? EV_CONFIRM : EV_CANCEL, (uint32_t)row };

	if (!p || !rd32(p + PICKER_CALLBACK))
		return;
	guest_thiscall(FFXI_MODS_SAFE_PICKER_INPUT, p, 2, args);
#else
	(void)row;
#endif
}

uint32_t gamewin_list(uint32_t source)
{
#if defined(ITEMS)
	uint32_t w = rd32(FFXI_MODS_ITEM_WIN), src = rd32(source);

	if (!w || !src || !rd32(w + WIN_MENU) || rd32(w + WIN_SOURCE) != src)
		return 0;
	return w;
#else
	(void)source;
	return 0;
#endif
}

static uint32_t entry_of(uint32_t w, int i)
{
	uint32_t rows = rd32(w + WIN_ENTRIES);

	if (!rows || i < 0 || i >= (int16_t)rd16(w + WIN_COUNT))
		return 0;
	return rd32(rows + (uint32_t)i * ROW_SIZE + ROW_ENTRY);
}

static int refused(uint32_t w, int i)
{
	uint32_t cols = rd32(w + WIN_COLOURS), c;

	if (!cols)
		return 0;
	c = rd32(cols + (uint32_t)i * ROW_SIZE + ROW_COLOUR);
	return c == GREY || c == GREY_RED;
}

int gamewin_list_rows(uint32_t list, struct gamewin_item *out, int max)
{
	int n = 0, top, count;
	uint32_t e;

	if (!list)
		return 0;
	top = (int16_t)rd16(list + WIN_TOP);
	count = (int16_t)rd16(list + WIN_COUNT);
	for (int i = top > 0 ? top : 0; i < count && n < max; ++i) {
		e = entry_of(list, i);
		if (!e || !rd8(e + 2))
			continue;
		out[n++] =
			(struct gamewin_item){ i, rd16(e), refused(list, i) };
	}
	return n;
}

void gamewin_list_pick(uint32_t list, int index)
{
#if defined(ITEMS)
	uint32_t menu, args[2] = { EV_CONFIRM, 0 };
	int top;

	if (!list || !entry_of(list, index))
		return;
	menu = rd32(list + WIN_MENU);
	top = (int16_t)rd16(list + WIN_TOP);
	if (index < top) {
		wr16(list + WIN_TOP, (uint16_t)index);
		top = index;
	}
	/* the cursor the game's confirm reads */
	wr16(menu + MENU_CURSOR, (uint16_t)(index - top + 1));
	guest_thiscall(FFXI_MODS_ITEM_WIN_INPUT, list, 2, args);
#else
	(void)list;
	(void)index;
#endif
}

void gamewin_list_cancel(uint32_t list)
{
#if defined(ITEMS)
	uint32_t args[2] = { EV_CANCEL, 0 };

	if (list)
		guest_thiscall(FFXI_MODS_ITEM_WIN_INPUT, list, 2, args);
#else
	(void)list;
#endif
}

#if defined(COUNTS)
static uint32_t count_win(void)
{
	uint32_t p = rd32(FFXI_MODS_COUNT_WIN);

	return p && rd32(p + WIN_MENU) && rd32(p + COUNT_CALLBACK) ? p : 0;
}
#endif

int gamewin_count(int *n, int *max)
{
#if defined(COUNTS)
	uint32_t p = count_win();

	*n = p ? (int8_t)rd8(p + COUNT_NOW) : 0;
	*max = p ? (int8_t)rd8(p + COUNT_MOST) : 0;
	return p != 0;
#else
	*n = *max = 0;
	return 0;
#endif
}

void gamewin_count_pick(int n)
{
#if defined(COUNTS)
	uint32_t p = count_win(), args[2] = { EV_CONFIRM, 1 };
	int max;

	if (!p)
		return;
	if (n <= 0) {
		args[0] = EV_CANCEL;
		args[1] = 0;
	} else {
		max = (int8_t)rd8(p + COUNT_MOST);
		wr8(p + COUNT_NOW, (uint8_t)(n < max ? n : max));
	}
	guest_thiscall(FFXI_MODS_COUNT_WIN_INPUT, p, 2, args);
#else
	(void)n;
#endif
}

uint32_t gamewin_count_owner(void)
{
#if defined(COUNTS)
	uint32_t p = count_win();

	return p ? rd32(p + COUNT_CALLBACK) : 0;
#else
	return 0;
#endif
}

#if defined(GIL)
static uint32_t gil_win(void)
{
	uint32_t p = rd32(FFXI_MODS_GIL_WIN);

	return p && rd32(p + WIN_MENU) && rd32(p + GIL_CALLBACK) ? p : 0;
}
#endif

int gamewin_gil(int *n, int *max)
{
#if defined(GIL)
	uint32_t p = gil_win();

	*n = p ? (int32_t)rd32(p + GIL_NOW) : 0;
	*max = p ? (int32_t)rd32(p + GIL_MOST) : 0;
	return p != 0;
#else
	*n = *max = 0;
	return 0;
#endif
}

void gamewin_gil_pick(int n)
{
#if defined(GIL)
	uint32_t p = gil_win(), args[2] = { EV_CONFIRM, 1 };
	int max;

	if (!p)
		return;
	if (n <= 0) {
		args[0] = EV_CANCEL;
		args[1] = 0;
	} else {
		max = (int32_t)rd32(p + GIL_MOST);
		wr32(p + GIL_NOW, (uint32_t)(n < max ? n : max));
	}
	guest_thiscall(FFXI_MODS_GIL_WIN_INPUT, p, 2, args);
#else
	(void)n;
#endif
}
