/*
 * An NPC shop or a guild shop. See shopio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * An NPC shop opens "shopmain" (0x102123b0), whose handler [0x106656c4]
 * takes row 1 for Buy and 2 for Sell, and cancels the whole shop. A guild
 * shop's menu [0x10664864] does the same (0x101eee00). Both hand the item
 * list [0x106656c0] ("shop") a source: [0x106656d0] or [0x10664868] to
 * buy, [0x106656d4] or [0x1066486c] to sell, kept at +0x54.
 *
 * The list keeps its menu at [+8], the first row shown at word +0x1e,
 * its rows at [+0x38] and how many at word +0x20. Rows are 0x54 apart,
 * with a kind byte per column at +0, a colour at +8 and a value at +0x28,
 * 4 apart. Column 0 is the item: kind 0x16 points at its id word, 0x15
 * holds the id. Column 1 is the name, greyed 0x80404040 when the game
 * refuses the row. Column 2 is the price plus 1, 0 for none yet.
 *
 * Its input at vtable +0x18 (0x101f8380) hands event 5 to the source with
 * the row at its menu's cursor, word [[+8]+0x4c] from 1, plus the first
 * row shown, less 1. Buying opens the count window, then the "shopbuy"
 * yes or no. Selling an item with no price yet asks the NPC for one
 * first; the next pick opens the count window, then "shopsell". Event 6
 * closes the list and leaves the Buy and Sell menu up.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../runtime/portable/winapi/input.h"
#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "shopio.h"

#if defined(FFXI_MODS_SHOP_WIN) && defined(FFXI_MODS_SHOP_MAIN) &&     \
	defined(FFXI_MODS_SHOP_BUY) && defined(FFXI_MODS_SHOP_SELL) && \
	defined(FFXI_MODS_MENU_IS_OPEN)
#define SHOP 1
#endif
#if defined(SHOP) && defined(FFXI_MODS_GUILD_MAIN) && \
	defined(FFXI_MODS_GUILD_BUY) && defined(FFXI_MODS_GUILD_SELL)
#define GUILD 1
#endif

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum {
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	VT_INPUT = 0x18,
	WIN_MENU = 0x8,
	WIN_TOP = 0x1e,
	WIN_COUNT = 0x20,
	WIN_TOP_MAX = 0x22,
	WIN_ROWS = 0x38,
	WIN_SOURCE = 0x54,
	MENU_CURSOR = 0x4c,
	ROW_SIZE = 0x54,
	ROW_KIND = 0x0,
	ROW_COLOUR = 0x8,
	ROW_VALUE = 0x28,
	COL_ITEM = 0,
	COL_NAME = 1,
	COL_PRICE = 2,
	KIND_ITEM_AT = 0x16,
	KIND_ITEM_ID = 0x15,
	KIND_PRICE = 0xa,
	KIND_SELL_PRICE = 0xb,
	ROW_BUY = 1,
	ROW_SELL = 2,
	/* ms before the fake shop shows again */
	FAKE_AGAIN = 5000,
	/* ms before the menu is asked again for a list that did not show */
	ASK_AGAIN = 500,
	DIK_ESCAPE = 0x01,
};

static const uint32_t GREY = 0x80404040u;

struct fake_good {
	unsigned int id;
	int price;
};

/*
 * XI_MODS_FAKE_SHOP's goods: Potion, Ether, Antidote, Echo Drops,
 * Distilled Water, Wooden Arrow, and a Hi-Potion that costs more than
 * the fake's gil, so it is greyed. It buys back three, one with no price
 * yet.
 */
static const struct fake_good FAKE_BUY[] = {
	{ 4112, 910 }, { 4128, 4832 }, { 4148, 316 },	{ 4151, 736 },
	{ 4509, 10 },  { 17318, 3 },   { 4116, 99999 },
};
static const struct fake_good FAKE_SELL[] = {
	{ 4112, 227 },
	{ 4509, -1 },
	{ 17318, 1 },
};

static struct {
	int read, on, tab, counting, count, most, row;
	uint64_t back;
} fake;

/* what the fake shopper has, for its greyed rows */
static const int fake_gil = 50000;

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_SHOP");

		fake.read = 1;
		fake.on = v && v[0] && strcmp(v, "0") != 0;
		if (fake.on)
			fake.tab = SHOP_BUY;
	}
	return fake.on;
}

static int want; /* the list asked for, until it shows */
static uint64_t asked;

#if defined(SHOP)
static uint32_t held_shop, held_main, held_guild;

static int up(const char *name, uint32_t *held)
{
	return gamewin_menu_open(name, held);
}

static uint32_t list_win(void)
{
	uint32_t w = rd32(FFXI_MODS_SHOP_WIN);

	if (!w || !rd32(w + WIN_MENU) || !up("menu    shop    ", &held_shop))
		return 0;
	return w;
}

static int guild_up(void)
{
#if defined(GUILD)
	return up("menu    guildsho", &held_guild);
#else
	return 0;
#endif
}

static int tab_of(uint32_t w)
{
	uint32_t src = w ? rd32(w + WIN_SOURCE) : 0;

	if (!src)
		return SHOP_NONE;
	if (src == rd32(FFXI_MODS_SHOP_BUY))
		return SHOP_BUY;
	if (src == rd32(FFXI_MODS_SHOP_SELL))
		return SHOP_SELL;
#if defined(GUILD)
	if (src == rd32(FFXI_MODS_GUILD_BUY))
		return SHOP_BUY;
	if (src == rd32(FFXI_MODS_GUILD_SELL))
		return SHOP_SELL;
#endif
	return SHOP_NONE;
}

static uint32_t main_at(void)
{
#if defined(GUILD)
	if (guild_up())
		return FFXI_MODS_GUILD_MAIN;
#endif
	return FFXI_MODS_SHOP_MAIN;
}

static void list_input(uint32_t w, int event)
{
	uint32_t args[2] = { (uint32_t)event, 0 };

	guest_thiscall(rd32(rd32(w) + VT_INPUT), w, 2, args);
}

/* The list's own cursor moves to the row the tap asked for. */
static void move_to(uint32_t w, int index)
{
	int top = index, most = (int16_t)rd16(w + WIN_TOP_MAX);

	if (top > most)
		top = most;
	if (top < 0)
		top = 0;
	wr16(w + WIN_TOP, (uint16_t)top);
	wr16(rd32(w + WIN_MENU) + MENU_CURSOR, (uint16_t)(index - top + 1));
}
#endif

int shop_ready(void)
{
#if defined(SHOP)
	return 1;
#else
	return fake_on();
#endif
}

static int fake_read(struct shop *out)
{
	if (fake.back && SDL_GetTicks() < fake.back)
		return 0;
	if (fake.back) {
		fake.back = 0;
		fake.tab = SHOP_BUY;
		fprintf(stderr, "[shop] fake shop shown again\n");
	}
	out->open = 1;
	out->tab = fake.tab;
	out->counting = fake.counting;
	out->count = fake.count;
	out->most = fake.most;
	return 1;
}

int shop_read(struct shop *out)
{
	memset(out, 0, sizeof(*out));
	if (fake_on())
		return fake_read(out);
#if defined(SHOP)
	{
		uint32_t w = list_win();

		out->guild = guild_up();
		out->open = w || out->guild ||
			    up("menu    shopmain", &held_main);
		if (!out->open) {
			want = SHOP_NONE;
			return 0;
		}
		out->tab = tab_of(w);
		out->counting = gamewin_count(&out->count, &out->most);
		if (want && out->tab == want) {
			want = SHOP_NONE;
		} else if (want && w && !out->counting) {
			/* the other list closes first; its menu is back next */
			list_input(w, EV_CANCEL);
		} else if (want && !w && SDL_GetTicks() >= asked) {
			asked = SDL_GetTicks() + ASK_AGAIN;
			gamewin_menu_pick(main_at(), want == SHOP_BUY ?
							     ROW_BUY :
							     ROW_SELL);
			fprintf(stderr, "[shop] %s list asked for\n",
				want == SHOP_BUY ? "Buy" : "Sell");
		}
		return 1;
	}
#else
	return 0;
#endif
}

#if defined(SHOP)
static uint32_t cell(uint32_t row, int col, int at)
{
	return at == ROW_KIND ? rd8(row + ROW_KIND + (uint32_t)col) :
				rd32(row + (uint32_t)at + 4 * (uint32_t)col);
}

static int read_row(uint32_t r, struct shop_row *out)
{
	uint32_t kind = cell(r, COL_ITEM, ROW_KIND),
		 v = cell(r, COL_ITEM, ROW_VALUE), price;

	if (kind == KIND_ITEM_AT)
		out->id = v ? rd16(v) : 0;
	else if (kind == KIND_ITEM_ID)
		out->id = v & 0xffff;
	else
		out->id = 0;
	kind = cell(r, COL_PRICE, ROW_KIND);
	price = cell(r, COL_PRICE, ROW_VALUE);
	out->price = (kind == KIND_PRICE || kind == KIND_SELL_PRICE) && price ?
			     (int)(price - 1) :
			     -1;
	out->dim = cell(r, COL_NAME, ROW_COLOUR) == GREY;
	return out->id != 0;
}
#endif

int shop_rows(struct shop_row *out, int max)
{
	int n = 0;

	if (fake_on()) {
		int many = fake.tab == SHOP_BUY	 ? (int)ARRAY_SIZE(FAKE_BUY) :
			   fake.tab == SHOP_SELL ? (int)ARRAY_SIZE(FAKE_SELL) :
						   0;

		for (int i = 0; i < many && n < max; ++i, ++n) {
			out[n].index = i;
			out[n].id = fake.tab == SHOP_BUY ? FAKE_BUY[i].id :
							   FAKE_SELL[i].id;
			out[n].price = fake.tab == SHOP_BUY ?
					       FAKE_BUY[i].price :
					       FAKE_SELL[i].price;
			out[n].dim = out[n].price > fake_gil;
		}
		return n;
	}
#if defined(SHOP)
	{
		uint32_t w = list_win(), rows = w ? rd32(w + WIN_ROWS) : 0;
		int count = w ? (int16_t)rd16(w + WIN_COUNT) : 0;

		for (int i = 0; rows && i < count && n < max; ++i) {
			out[n].index = i;
			if (read_row(rows + (uint32_t)i * ROW_SIZE, &out[n]))
				++n;
		}
	}
#endif
	return n;
}

void shop_tab(int tab)
{
	if (fake_on()) {
		fake.tab = tab;
		fake.counting = 0;
		return;
	}
	want = tab;
	asked = 0;
}

void shop_pick(int index)
{
	if (fake_on()) {
		if (fake.tab == SHOP_SELL && index >= 0 &&
		    index < (int)ARRAY_SIZE(FAKE_SELL) &&
		    FAKE_SELL[index].price < 0) {
			fprintf(stderr, "[shop] fake: asks the price of %u\n",
				FAKE_SELL[index].id);
			return;
		}
		fake.counting = 1;
		fake.count = 1;
		fake.most = fake.tab == SHOP_BUY ? 12 : 3;
		fake.row = index;
		return;
	}
#if defined(SHOP)
	{
		uint32_t w = list_win();
		int count = w ? (int16_t)rd16(w + WIN_COUNT) : 0;

		if (!w || index < 0 || index >= count)
			return;
		move_to(w, index);
		list_input(w, EV_CONFIRM);
		fprintf(stderr, "[shop] row %d picked\n", index);
	}
#else
	(void)index;
#endif
}

void shop_count(int n)
{
	if (fake_on()) {
		int buy = fake.tab == SHOP_BUY;
		int r = fake.row;

		if (n > 0 && r >= 0)
			fprintf(stderr, "[shop] fake %s: item %u x%d, %d gil\n",
				buy ? "buy" : "sell",
				buy ? FAKE_BUY[r].id : FAKE_SELL[r].id, n,
				n * (buy ? FAKE_BUY[r].price :
					   FAKE_SELL[r].price));
		fake.counting = 0;
		return;
	}
	gamewin_count_pick(n);
}

void shop_leave(void)
{
	if (fake_on()) {
		fake.back = SDL_GetTicks() + FAKE_AGAIN;
		fake.counting = 0;
		fprintf(stderr, "[shop] fake shop left\n");
		return;
	}
#if defined(SHOP)
	int n, most;

	want = SHOP_NONE;
	if (gamewin_count(&n, &most))
		gamewin_count_pick(0);
	gamewin_menu_cancel(main_at());
	fprintf(stderr, "[shop] left\n");
#endif
}

int shop_escape_key(void)
{
	static uint32_t keys;
	static int keys_set;
	InputEvent ev[16];
	unsigned int got;
	int lost, hit = 0;

	if (!keys_set) {
		keys = input_cursor_now(INPUT_KEYBOARD);
		keys_set = 1;
	}
	while ((got = input_events(INPUT_KEYBOARD, &keys, ev, 16, &lost)))
		for (unsigned int i = 0; i < got; ++i)
			if (ev[i].ofs == DIK_ESCAPE && ev[i].data & 0x80)
				hit = 1;
	return hit;
}
