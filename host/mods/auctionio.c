/*
 * The auction house. See auctionio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The windows' handlers sit side by side from 0x106645b8, in enum
 * auc_win's order. The menus take a confirm with their row id, and their
 * cancel goes back one window. auc1's row 1 opens the categories, row 2
 * the item list to sell from (source [0x106645f8]), row 3 your own sales
 * in auclist, once the server answers. A row of a category menu opens a
 * smaller menu or fills auclist with that category's items. While the
 * server is asked, word 0x10386acc is not 4 and the menus refuse picks.
 *
 * auclist is the item list's class (shopio.c): rows at [+0x38], 0x54
 * apart, how many at word +0x20, the first row shown at word +0x1e, the
 * menu's cursor at word [[+8]+0x4c]. Byte +0x898 is 1 for your own
 * sales, byte +0x89a set once the rows are in. For items on sale a row's
 * +0x48 points at the entry: kind 3 for one, 4 for a stack; the item id
 * at +4; how many singles at +8, stacks at +0xc. For your own a row's
 * +0x48 is the sale's slot, at [0x104e0f48] + 0x2cc8c, 0x28 apart: item
 * at +0x14, how many at +0x16, price at +0x18. Its +0x4c is the help id
 * of the sale's state. A confirm opens auc3 (rows 1 history, 2 Bid) or
 * auc4 (1 history, 2 Stop Sale).
 *
 * auchisto is the same class. Its columns hold the date (seconds since
 * 1970), the seller's and the buyer's names, and the price plus 1 in
 * column 4, at +0x28 + 4 * column.
 *
 * Bid and the sell list's pick open the gil window (gamewin.c). Its
 * amount goes on to the "comyn" or "shopsell" yes or no.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../runtime/portable/winapi/input.h"
#include "aucbid.h"
#include "auctionio.h"
#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "yesnoio.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_AUC_WINS) &&         \
	defined(FFXI_MODS_AUC_SELL_SOURCE) && defined(FFXI_MODS_AUC_FETCH) && \
	defined(FFXI_MODS_AUC_ROOT)
#define AUCTION 1
#endif

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum {
	EV_CONFIRM = 5,
	VT_INPUT = 0x18,
	WIN_MENU = 0x8,
	WIN_TOP = 0x1e,
	WIN_COUNT = 0x20,
	WIN_TOP_MAX = 0x22,
	WIN_ROWS = 0x38,
	MENU_CURSOR = 0x4c,
	ROW_SIZE = 0x54,
	ROW_VALUE = 0x28,
	ROW_ENTRY = 0x48,
	ROW_STATE = 0x4c,
	LIST_MINE = 0x898,
	LIST_LOADED = 0x89a,
	ENTRY_KIND = 0x0,
	ENTRY_ID = 0x4,
	ENTRY_SINGLES = 0x8,
	ENTRY_STACKS = 0xc,
	KIND_STACK = 4,
	SLOTS = 0x2cc8c,
	SLOT_SIZE = 0x28,
	SLOT_ITEM = 0x14,
	SLOT_COUNT = 0x16,
	SLOT_PRICE = 0x18,
	MAX_SLOTS = 8,
	COL_DATE = 0,
	COL_SELLER = 1,
	COL_BUYER = 3,
	COL_PRICE = 4,
	FETCH_IDLE = 4,
	MAX_STEPS = 8,
	/* ms a window gets to open or close before the next step */
	STEP = 250,
	/* ms a pick that opened nothing yet is waited on */
	GIVE_UP = 2000,
	FAKE_AGAIN = 5000,
	FAKE_GIL = 50000,
	SELL_MOST = 999999999,
	DIK_ESCAPE = 0x01,
};

static const char *const NAMES[AUC_WINS] = {
	"menu    auc1    ", "menu    auc2    ", "menu    aucweapo",
	"menu    aucammo ", "menu    aucarmor", "menu    aucmagic",
	"menu    aucmater", "menu    aucfood ", "menu    aucmeals",
	"menu    aucitem ", "menu    auclist ", "menu    auchisto",
	"menu    auc3    ", "menu    auc4    ", "",
};

/* How deep each window sits: a cancel closes the deepest first. */
static const int DEPTH[AUC_WINS] = {
	0, 1, 2, 3, 2, 2, 2, 2, 3, 2, 4, 6, 5, 5, 4
};

/*
 * The tree. Labels are the row sprites of the client's English layouts
 * (ROM/119/51.DAT), help ids their help lines.
 */
static const struct auc_entry TOP_ROWS[] = {
	{ 1, "Bid", 515, AUC_CATS },
	{ 2, "Sell", 516, AUC_SELL },
	{ 3, "Sales Status", 517, AUC_LIST },
};
static const struct auc_entry CATS[] = {
	{ 1, "Weapons", 518, AUC_WEAPONS },
	{ 2, "Armor", 519, AUC_ARMOR },
	{ 3, "Scrolls", 520, AUC_MAGIC },
	{ 4, "Medicines", 521, -1 },
	{ 5, "Furnishings", 522, -1 },
	{ 6, "Materials", 523, AUC_MATERIALS },
	{ 7, "Food", 524, AUC_FOOD },
	{ 8, "Crystals", 525, -1 },
	{ 9, "Others", 526, AUC_ITEMS },
};
static const struct auc_entry WEAPONS[] = {
	{ 1, "Hand-to-Hand", 574, -1 },
	{ 2, "Daggers", 575, -1 },
	{ 3, "Swords", 576, -1 },
	{ 4, "Great Swords", 577, -1 },
	{ 5, "Axes", 578, -1 },
	{ 6, "Great Axes", 579, -1 },
	{ 7, "Scythes", 580, -1 },
	{ 8, "Polearms", 581, -1 },
	{ 9, "Katana", 582, -1 },
	{ 10, "Great Katana", 583, -1 },
	{ 11, "Clubs", 584, -1 },
	{ 12, "Staves", 585, -1 },
	{ 13, "Ranged", 586, -1 },
	{ 14, "Instruments", 587, -1 },
	{ 15, "Ammo&Misc.", 588, AUC_AMMO },
};
static const struct auc_entry AMMO[] = {
	{ 1, "Ammunition", 531, -1 },
	{ 2, "Fishing Gear", 532, -1 },
	{ 3, "Pet Items", 533, -1 },
	{ 4, "Grips", 655, -1 },
};
static const struct auc_entry ARMOR[] = {
	{ 1, "Shields", 534, -1 }, { 2, "Head", 535, -1 },
	{ 3, "Neck", 536, -1 },	   { 4, "Body", 537, -1 },
	{ 5, "Hands", 538, -1 },   { 6, "Waist", 539, -1 },
	{ 7, "Legs", 540, -1 },	   { 8, "Feet", 541, -1 },
	{ 9, "Back", 542, -1 },	   { 10, "Earrings", 543, -1 },
	{ 11, "Rings", 544, -1 },
};
static const struct auc_entry MAGIC[] = {
	{ 1, "White Magic", 555, -1 }, { 2, "Black Magic", 556, -1 },
	{ 3, "Songs", 557, -1 },       { 4, "Ninjutsu", 558, -1 },
	{ 5, "Summoning", 559, -1 },   { 6, "Dice", 639, -1 },
	{ 7, "Geomancy", 699, -1 },
};
static const struct auc_entry MATERIALS[] = {
	{ 1, "Smithing", 560, -1 },   { 2, "Goldsmithing", 561, -1 },
	{ 3, "Clothcraft", 562, -1 }, { 4, "Leathercraft", 563, -1 },
	{ 5, "Bonecraft", 564, -1 },  { 6, "Woodworking", 565, -1 },
	{ 7, "Alchemy", 566, -1 },    { 8, "Alchemy 2", 805, -1 },
};
static const struct auc_entry FOOD[] = {
	{ 1, "Meals", 545, AUC_MEALS },
	{ 2, "Ingredients", 546, -1 },
	{ 3, "Fish", 547, -1 },
};
static const struct auc_entry MEALS[] = {
	{ 1, "Meat & Eggs", 567, -1 },	 { 2, "Seafood", 568, -1 },
	{ 3, "Vegetables", 569, -1 },	 { 4, "Soups", 570, -1 },
	{ 5, "Breads & Rice", 571, -1 }, { 6, "Sweets", 572, -1 },
	{ 7, "Drinks", 573, -1 },
};
static const struct auc_entry ITEMS[] = {
	{ 1, "Misc.", 549, -1 },	{ 7, "Misc. 2", 806, -1 },
	{ 8, "Misc. 3", 987, -1 },	{ 2, "Beast-made", 550, -1 },
	{ 3, "Cards", 551, -1 },	{ 4, "Ninja Tools", 552, -1 },
	{ 5, "Cursed Items", 553, -1 }, { 6, "Automaton", 652, -1 },
};

static const struct {
	const struct auc_entry *rows;
	int n;
} MENUS[AUC_WINS] = {
	[AUC_TOP] = { TOP_ROWS, (int)ARRAY_SIZE(TOP_ROWS) },
	[AUC_CATS] = { CATS, (int)ARRAY_SIZE(CATS) },
	[AUC_WEAPONS] = { WEAPONS, (int)ARRAY_SIZE(WEAPONS) },
	[AUC_AMMO] = { AMMO, (int)ARRAY_SIZE(AMMO) },
	[AUC_ARMOR] = { ARMOR, (int)ARRAY_SIZE(ARMOR) },
	[AUC_MAGIC] = { MAGIC, (int)ARRAY_SIZE(MAGIC) },
	[AUC_MATERIALS] = { MATERIALS, (int)ARRAY_SIZE(MATERIALS) },
	[AUC_FOOD] = { FOOD, (int)ARRAY_SIZE(FOOD) },
	[AUC_MEALS] = { MEALS, (int)ARRAY_SIZE(MEALS) },
	[AUC_ITEMS] = { ITEMS, (int)ARRAY_SIZE(ITEMS) },
};

int auc_menu(int win, const struct auc_entry **out)
{
	if (win < 0 || win >= AUC_WINS || !MENUS[win].rows) {
		*out = NULL;
		return 0;
	}
	*out = MENUS[win].rows;
	return MENUS[win].n;
}

/* the menu and its row that open win */
static int parent_row(int win, int *row)
{
	for (int m = 0; m < AUC_WINS; ++m)
		for (int i = 0; MENUS[m].rows && i < MENUS[m].n; ++i)
			if (MENUS[m].rows[i].child == win) {
				*row = MENUS[m].rows[i].row;
				return m;
			}
	return -1;
}

int auc_parent(int win)
{
	int row;

	return parent_row(win, &row);
}

/* --- what was asked ------------------------------------------------------ */

struct step {
	int win, row; /* for AUC_LIST, row is the list's index */
};

static struct {
	struct step step[MAX_STEPS];
	int n;
	int end; /* the window the steps open, -1 for none */
	int strip; /* close windows this deep first, -1 none */
	int leave;
	uint64_t next;
	int last_win; /* the window last picked on, and when */
	uint64_t last_at;
} want = { .end = -1, .strip = -1, .last_win = -1 };

static int picked = -1; /* the list row the item menu is for */

static void ask(int end, int strip)
{
	want.end = end;
	want.strip = strip;
	want.leave = 0;
	want.next = 0;
	want.last_win = -1;
}

static void add(int win, int row)
{
	if (want.n < MAX_STEPS)
		want.step[want.n++] = (struct step){ win, row };
}

/* --- the fake ------------------------------------------------------------ */

struct fake_item {
	unsigned int id;
	int stack, stock;
};

/* XI_MODS_FAKE_AUCTION's goods, history, sales and bag */
static const struct fake_item FAKE_LIST[] = {
	{ 4112, 0, 12 },  { 4112, 1, 3 },  { 4128, 0, 5 },
	{ 17318, 1, 40 }, { 13014, 0, 1 },
};
static const struct {
	unsigned int date;
	int price;
	const char *seller, *buyer;
} FAKE_HISTORY[] = {
	{ 1797000000u, 900, "Seller", "Buyer" },
	{ 1796900000u, 850, "Seller", "Buyer" },
	{ 1796800000u, 1200, "Seller", "Buyer" },
};
static const struct {
	unsigned int id;
	int count, price, state;
} FAKE_MINE[] = {
	{ 4112, 1, 1000, 0x3c },
	{ 17318, 99, 300, 0x3d },
};
static const unsigned int FAKE_BAG[] = { 4112, 4509, 17318, 13014 };

static struct {
	int read, on;
	unsigned int up;
	int mine, gil, gil_most, bid;
	uint64_t back;
} fake;

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_AUCTION");

		fake.read = 1;
		fake.on = v && v[0] && strcmp(v, "0") != 0;
		fake.up = 1u << AUC_TOP;
	}
	return fake.on;
}

static void fake_pick(int win, int row)
{
	const struct auc_entry *e = NULL;

	for (int i = 0; MENUS[win].rows && i < MENUS[win].n; ++i)
		if (MENUS[win].rows[i].row == row)
			e = &MENUS[win].rows[i];
	if (win == AUC_TOP) {
		fake.mine = row == 3;
		fake.up |= 1u << (row == 1 ? AUC_CATS :
				  row == 2 ? AUC_SELL :
					     AUC_LIST);
	} else if (e) {
		fake.up |= 1u << (e->child >= 0 ? e->child : AUC_LIST);
	} else if (win == AUC_LIST) {
		fake.up |= 1u << (fake.mine ? AUC_MINE : AUC_ITEM);
	} else if (row == 1) {
		fake.up |= 1u << AUC_HISTORY;
	} else if (win == AUC_ITEM && row == 2) {
		fake.gil = 1;
		fake.bid = 1;
		fake.gil_most = FAKE_GIL;
	} else {
		fprintf(stderr, "[auction] fake: %s row %d\n", NAMES[win], row);
	}
}

static void fake_cancel(int win)
{
	fake.up &= ~(1u << win);
	if (win == AUC_TOP) {
		fake.up = 0;
		fake.back = SDL_GetTicks() + FAKE_AGAIN;
		fprintf(stderr, "[auction] fake left\n");
	}
}

static void fake_rows(struct auc_view *v)
{
	if (v->list == AUC_LIST_ITEMS) {
		for (unsigned int i = 0; i < ARRAY_SIZE(FAKE_LIST); ++i) {
			struct auc_row *r = &v->row[v->n++];

			r->index = (int)i;
			r->id = FAKE_LIST[i].id;
			r->stack = FAKE_LIST[i].stack;
			r->stock = FAKE_LIST[i].stock;
		}
	} else if (v->list == AUC_LIST_HISTORY) {
		for (unsigned int i = 0; i < ARRAY_SIZE(FAKE_HISTORY); ++i) {
			struct auc_row *r = &v->row[v->n++];

			r->index = (int)i;
			r->date = FAKE_HISTORY[i].date;
			r->price = FAKE_HISTORY[i].price;
			snprintf(r->seller, sizeof(r->seller), "%s",
				 FAKE_HISTORY[i].seller);
			snprintf(r->buyer, sizeof(r->buyer), "%s",
				 FAKE_HISTORY[i].buyer);
		}
	} else if (v->list == AUC_LIST_MINE) {
		for (unsigned int i = 0; i < ARRAY_SIZE(FAKE_MINE); ++i) {
			struct auc_row *r = &v->row[v->n++];

			r->index = (int)i;
			r->id = FAKE_MINE[i].id;
			r->stack = FAKE_MINE[i].count > 1;
			r->stock = FAKE_MINE[i].count;
			r->price = FAKE_MINE[i].price;
			r->status = FAKE_MINE[i].state;
		}
	} else if (v->list == AUC_LIST_SELL) {
		for (unsigned int i = 0; i < ARRAY_SIZE(FAKE_BAG); ++i) {
			struct auc_row *r = &v->row[v->n++];

			r->index = (int)i;
			r->id = FAKE_BAG[i];
			r->dim = i == 1;
		}
	}
}

/* --- the game's windows -------------------------------------------------- */

#if defined(AUCTION)
static uint32_t held[AUC_WINS];

static uint32_t holder(int win)
{
	return FFXI_MODS_AUC_WINS + 4 * (uint32_t)win;
}

static uint32_t sell_list(void)
{
	return gamewin_list(FFXI_MODS_AUC_SELL_SOURCE);
}

static uint32_t list_win(int win)
{
	uint32_t w = rd32(holder(win));

	return w && rd32(w + WIN_MENU) ? w : 0;
}

static uint32_t cell(uint32_t row, int col)
{
	return rd32(row + ROW_VALUE + 4 * (uint32_t)col);
}

static void raw_text(uint32_t p, char *out, size_t n)
{
	size_t k = 0;

	for (; p && k + 1 < n; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}

static void read_items(uint32_t w, struct auc_view *v)
{
	uint32_t rows = rd32(w + WIN_ROWS);
	int n = (int16_t)rd16(w + WIN_COUNT);

	for (int i = 0; rows && i < n && v->n < AUC_ROWS; ++i) {
		uint32_t row = rows + (uint32_t)i * ROW_SIZE;
		uint32_t e = rd32(row + ROW_ENTRY);
		struct auc_row *r = &v->row[v->n];

		if (!e)
			continue;
		r->index = i;
		r->id = rd16(e + ENTRY_ID);
		r->stack = rd32(e + ENTRY_KIND) == KIND_STACK;
		r->stock = (int)rd32(e +
				     (r->stack ? ENTRY_STACKS : ENTRY_SINGLES));
		if (r->id)
			++v->n;
	}
}

static void read_mine(uint32_t w, struct auc_view *v)
{
	uint32_t rows = rd32(w + WIN_ROWS), root = rd32(FFXI_MODS_AUC_ROOT);
	int n = (int16_t)rd16(w + WIN_COUNT);

	for (int i = 0; rows && root && i < n && v->n < AUC_ROWS; ++i) {
		uint32_t row = rows + (uint32_t)i * ROW_SIZE;
		uint32_t slot = rd32(row + ROW_ENTRY), s;
		struct auc_row *r = &v->row[v->n];

		if (slot >= MAX_SLOTS)
			continue;
		s = root + SLOTS + slot * SLOT_SIZE;
		r->index = i;
		r->id = rd16(s + SLOT_ITEM);
		r->stock = rd8(s + SLOT_COUNT);
		r->stack = r->stock > 1;
		r->price = (int)rd32(s + SLOT_PRICE);
		r->status = rd16(row + ROW_STATE);
		if (r->id)
			++v->n;
	}
}

static void read_history(uint32_t w, struct auc_view *v)
{
	uint32_t rows = rd32(w + WIN_ROWS);
	int n = (int16_t)rd16(w + WIN_COUNT);

	for (int i = 0; rows && i < n && v->n < AUC_ROWS; ++i) {
		uint32_t row = rows + (uint32_t)i * ROW_SIZE;
		struct auc_row *r = &v->row[v->n++];

		r->index = i;
		r->date = cell(row, COL_DATE);
		r->price = (int)cell(row, COL_PRICE) - 1;
		raw_text(cell(row, COL_SELLER), r->seller, sizeof(r->seller));
		raw_text(cell(row, COL_BUYER), r->buyer, sizeof(r->buyer));
	}
}

static void read_sell(struct auc_view *v)
{
	struct gamewin_item it[AUC_ROWS];
	int n = gamewin_list_rows(sell_list(), it, AUC_ROWS);

	for (int i = 0; i < n; ++i) {
		struct auc_row *r = &v->row[v->n++];

		r->index = it[i].index;
		r->id = it[i].id;
		r->dim = it[i].dim;
	}
}

static int game_up(int win)
{
	if (win == AUC_SELL)
		return sell_list() != 0;
	return rd32(holder(win)) && gamewin_menu_open(NAMES[win], &held[win]);
}

static void list_pick(uint32_t w, int index)
{
	uint32_t args[2] = { EV_CONFIRM, 0 };
	int top = index, most = (int16_t)rd16(w + WIN_TOP_MAX);

	if (top > most)
		top = most;
	if (top < 0)
		top = 0;
	wr16(w + WIN_TOP, (uint16_t)top);
	wr16(rd32(w + WIN_MENU) + MENU_CURSOR, (uint16_t)(index - top + 1));
	guest_thiscall(rd32(rd32(w) + VT_INPUT), w, 2, args);
}
#endif

/* --- reading and the steps ----------------------------------------------- */

static int up_bit(const struct auc_view *v, int win)
{
	return v->up >> win & 1;
}

static void pick(int win, int row)
{
	fprintf(stderr, "[auction] %s row %d\n",
		win == AUC_SELL ? "sell list" : NAMES[win] + 8, row);
	if (win == AUC_LIST)
		picked = row;
	if (fake_on()) {
		fake_pick(win, row);
		return;
	}
#if defined(AUCTION)
	if (win == AUC_LIST || win == AUC_HISTORY) {
		uint32_t w = list_win(win);

		if (w)
			list_pick(w, row);
	} else {
		gamewin_menu_pick(holder(win), row);
	}
#endif
}

static void cancel(int win)
{
	fprintf(stderr, "[auction] %s closed\n",
		win == AUC_SELL ? "sell list" : NAMES[win] + 8);
	if (fake_on()) {
		fake_cancel(win);
		return;
	}
#if defined(AUCTION)
	if (win == AUC_SELL)
		gamewin_list_cancel(sell_list());
	else
		gamewin_menu_cancel(holder(win));
#endif
}

static void gil_pick(int n)
{
	if (fake_on()) {
		const struct fake_item *it = &FAKE_LIST[0];

		fprintf(stderr, "[auction] fake gil %d\n", n);
		if (picked >= 0 && picked < (int)ARRAY_SIZE(FAKE_LIST))
			it = &FAKE_LIST[picked];
		if (fake.bid && n > 0)
			aucbid_fake_bid(it->id, it->stack, (unsigned int)n);
		fake.gil = 0;
		return;
	}
	gamewin_gil_pick(n);
}

static int deepest(const struct auc_view *v)
{
	int d = -1;

	for (int w = 0; w < AUC_WINS; ++w)
		if (up_bit(v, w) && (d < 0 || DEPTH[w] > DEPTH[d]))
			d = w;
	return d;
}

static int on_way(int win)
{
	if (win == want.end || DEPTH[win] < DEPTH[want.step[0].win])
		return 1;
	for (int i = 0; i < want.n; ++i)
		if (want.step[i].win == win)
			return 1;
	return 0;
}

static void done(void)
{
	want.n = 0;
	want.end = -1;
}

static void steps(const struct auc_view *v)
{
	uint64_t now = SDL_GetTicks();
	int d = deepest(v);
	struct yn y;

	if (d < 0 || now < want.next || yn_read(&y) != YN_NONE)
		return;
	want.next = now + STEP;
	if (v->gil) {
		if (want.leave || want.strip >= 0)
			gil_pick(0);
		return;
	}
	if (want.leave) {
		cancel(d);
		return;
	}
	if (want.strip >= 0) {
		if (DEPTH[d] >= want.strip && d != AUC_TOP) {
			cancel(d);
			return;
		}
		want.strip = -1;
	}
	if (!want.n)
		return;
	if (d == want.end) {
		done();
		return;
	}
	if (!on_way(d)) {
		cancel(d);
		return;
	}
	for (int i = 0; i < want.n; ++i) {
		if (want.step[i].win != d)
			continue;
		/* the server is asked, or the window has not moved on yet */
		if (v->busy ||
		    (d == want.last_win && now < want.last_at + GIVE_UP))
			return;
		want.last_win = d;
		want.last_at = now;
		pick(d, want.step[i].row);
		if (i == want.n - 1 && want.end < 0)
			done();
		return;
	}
	/* the first step's window is gone: nothing to go on from */
	done();
}

int auc_ready(void)
{
#if defined(AUCTION)
	return 1;
#else
	return fake_on();
#endif
}

static void read_up(struct auc_view *v)
{
	if (fake_on()) {
		if (fake.back && SDL_GetTicks() >= fake.back) {
			fake.back = 0;
			fake.up = 1u << AUC_TOP;
			fprintf(stderr, "[auction] fake shown again\n");
		}
		v->up = fake.up;
		v->gil = fake.gil;
		v->gil_most = fake.gil_most;
		v->loaded = 1;
		return;
	}
#if defined(AUCTION)
	for (int w = 0; w < AUC_WINS; ++w)
		if (game_up(w))
			v->up |= 1u << w;
	v->gil = gamewin_gil(&v->gil_n, &v->gil_most);
	v->busy = rd16(FFXI_MODS_AUC_FETCH) != FETCH_IDLE;
#endif
}

static void read_list(struct auc_view *v)
{
	if (up_bit(v, AUC_HISTORY))
		v->list = AUC_LIST_HISTORY;
	else if (up_bit(v, AUC_SELL))
		v->list = AUC_LIST_SELL;
	else if (up_bit(v, AUC_LIST))
		v->list = AUC_LIST_ITEMS;
	if (fake_on()) {
		if (v->list == AUC_LIST_ITEMS && fake.mine)
			v->list = AUC_LIST_MINE;
		fake_rows(v);
		return;
	}
#if defined(AUCTION)
	{
		uint32_t w = list_win(AUC_LIST);

		if (v->list == AUC_LIST_ITEMS && w && rd8(w + LIST_MINE))
			v->list = AUC_LIST_MINE;
		v->loaded = v->list == AUC_LIST_SELL ||
			    v->list == AUC_LIST_HISTORY ||
			    (w && rd8(w + LIST_LOADED));
		if (v->list == AUC_LIST_HISTORY && list_win(AUC_HISTORY))
			read_history(list_win(AUC_HISTORY), v);
		else if (v->list == AUC_LIST_SELL)
			read_sell(v);
		else if (v->list == AUC_LIST_MINE && w)
			read_mine(w, v);
		else if (v->list == AUC_LIST_ITEMS && w)
			read_items(w, v);
	}
#endif
}

int auc_read(struct auc_view *v)
{
	memset(v, 0, sizeof(*v));
	v->pick = -1;
	read_up(v);
	v->open = up_bit(v, AUC_TOP) || v->up;
	if (!v->open) {
		done();
		want.leave = 0;
		want.strip = -1;
		picked = -1;
		return 0;
	}
	read_list(v);
	if (up_bit(v, AUC_ITEM) || up_bit(v, AUC_MINE))
		v->pick = picked;
	steps(v);
	v->leaving = want.leave;
	v->busy = v->busy || want.n || want.strip >= 0 || want.leave;
	return 1;
}

void auc_browse(int win, int row)
{
	int path[MAX_STEPS], rows[MAX_STEPS], n = 0, at = win, r = row;

	/* from the leaf up to auc1, then down again as steps */
	while (at >= 0 && n < MAX_STEPS) {
		path[n] = at;
		rows[n++] = r;
		at = parent_row(at, &r);
	}
	want.n = 0;
	for (int i = n - 1; i >= 0; --i)
		add(path[i], rows[i]);
	ask(AUC_LIST, DEPTH[AUC_LIST]);
}

void auc_top(int row)
{
	want.n = 0;
	add(AUC_TOP, row);
	ask(row == 2 ? AUC_SELL : AUC_LIST, DEPTH[AUC_LIST]);
}

void auc_item(int index)
{
	want.n = 0;
	add(AUC_LIST, index);
	ask(fake_on() ? (fake.mine ? AUC_MINE : AUC_ITEM) : -1,
	    DEPTH[AUC_ITEM]);
#if defined(AUCTION)
	if (!fake_on()) {
		uint32_t w = list_win(AUC_LIST);

		want.end = w && rd8(w + LIST_MINE) ? AUC_MINE : AUC_ITEM;
	}
#endif
}

void auc_item_row(int row)
{
	struct auc_view v;
	int win;

	/* the menu up is the one to pick on: auc3 or auc4 */
	memset(&v, 0, sizeof(v));
	read_up(&v);
	win = up_bit(&v, AUC_MINE) ? AUC_MINE : AUC_ITEM;
	want.n = 0;
	add(win, row);
	ask(row == 1 ? AUC_HISTORY : -1, DEPTH[AUC_HISTORY]);
}

void auc_sell_pick(int index)
{
	fprintf(stderr, "[auction] sell list row %d\n", index);
	if (fake_on()) {
		fake.gil = 1;
		fake.bid = 0;
		fake.gil_most = SELL_MOST;
		return;
	}
#if defined(AUCTION)
	gamewin_list_pick(sell_list(), index);
#endif
}

void auc_gil(int n)
{
	fprintf(stderr, "[auction] gil %d\n", n);
	gil_pick(n);
}

void auc_back_to(int win)
{
	done();
	ask(-1, DEPTH[win] + 1);
}

void auc_leave(void)
{
	done();
	ask(-1, -1);
	want.leave = 1;
	fprintf(stderr, "[auction] leaving\n");
}

int auc_escape_key(void)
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
