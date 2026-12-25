/*
 * The Mog House's Gardening. See gardenio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The Mog House row runs "/garden", which lists the pots: the
 * item list with the pot source [0x106655d8]. A pot opens "plnt1" to
 * "plnt6", whose handlers are at 0x106655c0 + 4 * (n - 1) (0x10208360 and
 * on). Each sends its own packets (0xfc to 0xff). Sow opens the safe
 * picker with the callback 0x102083e0, which lists that safe's seeds with
 * the seed source [0x106655dc]. The windows are in gamewin.c.
 *
 * Without the windows, this does what they do:
 *  - A pot is an item whose resource type (+4) is 0xc and whose flags
 *    (+0x11) have 0x40, placed. Its growth stage is +0x10. The menu is
 *    "plnt6" with flag 0x80, else the stage's entry of 0x103865bc, a
 *    menu name. Stage 12 and up has no menu.
 *  - Seeds are resource type 0xb; crystals are items 0x1000 to 0x1007.
 *  - Examine (0x10207f40) reads the pot from the pot source: its record
 *    at +0xc and its container at +4. It sends packet 0xfd and prints
 *    the pot's message.
 *  - Sow and Crystal send 0xfc (0x100f0fd0), Harvest and Abandon 0xfe
 *    (0x100f10a0, flag 0 or 1), Dry 0xff (0x100f1100), after the game's
 *    question 0xc/0x30 to 0x34. The game waits for no answer.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "build.h"
#include "gamewin.h"
#include "gardenio.h"
#include "gthread.h"
#include "mods.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_GARDEN_MENUS) && defined(FFXI_MODS_GARDEN_POTS) && \
	defined(FFXI_MODS_GARDEN_SEEDS)
#define GARDEN 1
#endif

#if defined(GARDEN) && defined(FFXI_MODS_GARDEN_CRYSTALS) &&                   \
	defined(FFXI_MODS_GARDEN_EXAMINE) &&                                   \
	defined(FFXI_MODS_GARDEN_PLANT_PKT) &&                                 \
	defined(FFXI_MODS_GARDEN_CROP_PKT) &&                                  \
	defined(FFXI_MODS_GARDEN_DRY_PKT) &&                                   \
	defined(FFXI_MODS_GARDEN_STAGE_MENUS) && defined(FFXI_MODS_ITEM_AT) && \
	defined(FFXI_MODS_HOUSE_BAG) && defined(FFXI_MODS_ITEM_RES) &&         \
	defined(FFXI_MODS_ITEM_RES_HOLDER) && defined(FFXI_MODS_HOUSE_CHAR) && \
	defined(FFXI_MODS_HOUSE_SAFE2)
#define NATIVE 1
#endif

enum {
	MENUS = 6,
	ROW_GARDEN = 4, /* the "myroom" row */
	MENU_ROWS = 5,
	MOG_SAFE = 1, /* containers */
	SAFE_2 = 9,
	LIST_MAX = 81,
	REC_ID = 0,
	REC_INDEX = 2,
	REC_STAGE = 0x10,
	REC_FLAGS = 0x11,
	PLACED = 0x40,
	WITHERED = 0x80, /* has only Examine and Abandon */
	STAGES = 12,
	NAME_DIGIT = 12, /* "menu    plnt1   " */
	RES_TYPE = 4,
	TYPE_POT = 0xc,
	TYPE_SEED = 0xb,
	CRYSTAL_FIRST = 0x1000,
	CRYSTAL_LAST = 0x1007,
	SRC_CONTAINER = 4,
	SRC_RECORD = 0xc,
	RELIST_MS = 250,
};

enum step {
	N_OFF,
	N_POT_SAFES,
	N_POTS,
	N_MENU,
	N_ITEM_SAFES,
	N_ITEMS,
	N_ASK,
};

enum act {
	A_NONE,
	A_EXAMINE,
	A_SOW,
	A_RETURN,
	A_DRY,
	A_ABANDON,
	A_CRYSTAL,
	A_HARVEST
};

/* What each row of "plnt1" to "plnt6" does, from row 1. */
static const unsigned char ACTS[MENUS][MENU_ROWS] = {
	{ A_EXAMINE, A_SOW, A_RETURN },
	{ A_EXAMINE, A_DRY, A_ABANDON, A_RETURN },
	{ A_EXAMINE, A_CRYSTAL, A_DRY, A_ABANDON, A_RETURN },
	{ A_EXAMINE, A_HARVEST, A_DRY, A_ABANDON, A_RETURN },
	{ A_EXAMINE, A_HARVEST, A_RETURN },
	{ A_EXAMINE, A_ABANDON, A_RETURN },
};

/* The game's question before each act, table 0xc. */
static const int ASK[] = {
	[A_SOW] = 0x30,	    [A_DRY] = 0x31,	[A_CRYSTAL] = 0x32,
	[A_HARVEST] = 0x33, [A_ABANDON] = 0x34,
};

static const char *const ACT_NAMES[] = {
	"", "examine", "sow", "return", "dry", "abandon", "crystal", "harvest",
};

struct spot {
	int c, slot;
	uint16_t id;
};

#if defined(GARDEN)
static const char *const NAMES[MENUS] = {
	"menu    plnt1   ", "menu    plnt2   ", "menu    plnt3   ",
	"menu    plnt4   ", "menu    plnt5   ", "menu    plnt6   ",
};
#endif

static struct {
	int fake; /* the fake's menu, 1 to 6 */
	int fake_menu; /* the fake menu open, 0 for none */
	int fake_safes;
	int fake_act, fake_ask; /* the act a question waits on */
	int windows_read, windows; /* XI_MODS_GAME_GARDEN */
} g;

/* Gardening without the game's windows. */
static struct {
	int step, act, menu, ask, top;
	int c; /* the safe the list shows */
	struct spot pot, item;
	struct spot list[LIST_MAX];
	int n;
	uint64_t listed;
} nat;

int gardenio_fake(void)
{
	static int read;
	const char *v;

	if (!read) {
		read = 1;
		v = getenv("XI_MODS_FAKE_GARDEN");
		g.fake = v && v[0] ? atoi(v) : 0;
		if (g.fake > MENUS ||
		    (g.fake < 1 && v && v[0] && strcmp(v, "0") != 0))
			g.fake = 1;
	}
	return g.fake;
}

static int native(void)
{
#if defined(NATIVE)
	const char *v;

	if (gardenio_fake())
		return 0;
	if (!g.windows_read) {
		g.windows_read = 1;
		v = getenv("XI_MODS_GAME_GARDEN");
		g.windows = v && v[0] && strcmp(v, "0") != 0;
	}
	return !g.windows;
#else
	return 0;
#endif
}

#if defined(NATIVE)
static uint32_t record(int c, int slot)
{
	uint32_t args[2] = { (uint32_t)c, (uint32_t)slot };

	return guest_call(FFXI_MODS_ITEM_AT, 2, args);
}

static int res_type(uint16_t id)
{
	uint32_t h = rd32(FFXI_MODS_ITEM_RES_HOLDER), a = id, r;

	if (!h)
		return -1;
	r = guest_thiscall(FFXI_MODS_ITEM_RES, h, 1, &a);
	return r ? rd16(r + RES_TYPE) : -1;
}

/* The pot's menu, 1 to 6, or 0 when the game opens none. */
static int pot_menu(uint32_t rec)
{
	int stage = rd8(rec + REC_STAGE), m;
	uint32_t name;

	if (rd8(rec + REC_FLAGS) & WITHERED)
		return MENUS;
	if (stage >= STAGES)
		return 0;
	name = rd32(FFXI_MODS_GARDEN_STAGE_MENUS + (uint32_t)stage * 4);
	m = name ? rd8(name + NAME_DIGIT) - '0' : 0;
	return m >= 1 && m <= MENUS ? m : 0;
}

static int keeps(uint32_t rec, uint16_t id)
{
	if (nat.step == N_POTS)
		return res_type(id) == TYPE_POT &&
		       rd8(rec + REC_FLAGS) & PLACED;
	if (nat.act == A_CRYSTAL)
		return id >= CRYSTAL_FIRST && id <= CRYSTAL_LAST;
	return res_type(id) == TYPE_SEED;
}

/* The safe's pots, seeds or crystals, as the game's lists keep them. */
static void relist(void)
{
	uint64_t now = SDL_GetTicks();
	uint32_t c = (uint32_t)nat.c;
	int size;

	if (nat.listed && now - nat.listed < RELIST_MS)
		return;
	nat.listed = now;
	nat.n = 0;
	size = (int)(guest_call(FFXI_MODS_HOUSE_BAG, 1, &c) & 0xff);
	/* slot 0 holds no furniture or seeds; the game fills an empty one */
	for (int i = 1; i < size && nat.n < LIST_MAX; ++i) {
		uint32_t rec = record(nat.c, i);
		uint16_t id = rec ? rd16(rec + REC_ID) : 0;

		if (id && keeps(rec, id))
			nat.list[nat.n++] = (struct spot){ nat.c,
							   rd8(rec + REC_INDEX),
							   id };
	}
	if (nat.top > nat.n - 1)
		nat.top = nat.n > 0 ? nat.n - 1 : 0;
}

static void go(int step)
{
	/* back at the pots: the safe the pot came from */
	if (step == N_POTS && nat.pot.id)
		nat.c = nat.pot.c;
	nat.step = step;
	nat.top = 0;
	nat.listed = 0;
	nat.ask = 0;
}

/* The pot's record, or 0 when it moved or went. */
static uint32_t pot_now(void)
{
	uint32_t rec = record(nat.pot.c, nat.pot.slot);

	return rec && rd16(rec + REC_ID) == nat.pot.id ? rec : 0;
}

static void examine(uint32_t rec)
{
	uint32_t src = rd32(FFXI_MODS_GARDEN_POTS);

	if (!src)
		return;
	wr32(src + SRC_CONTAINER, (uint32_t)nat.pot.c);
	wr32(src + SRC_RECORD, rec);
	guest_call(FFXI_MODS_GARDEN_EXAMINE, 0, NULL);
}

/* After the game's yes: the act's packet. */
static void act_now(void)
{
	uint32_t a[6] = {
		(uint32_t)nat.pot.c,  (uint32_t)nat.pot.slot,  nat.pot.id,
		(uint32_t)nat.item.c, (uint32_t)nat.item.slot, nat.item.id
	};
	int sent = 0;

	switch (nat.act) {
	case A_SOW:
	case A_CRYSTAL:
		sent = guest_call(FFXI_MODS_GARDEN_PLANT_PKT, 6, a) & 0xff;
		break;
	case A_HARVEST:
	case A_ABANDON:
		a[3] = nat.act == A_ABANDON;
		sent = guest_call(FFXI_MODS_GARDEN_CROP_PKT, 4, a) & 0xff;
		break;
	case A_DRY:
		sent = guest_call(FFXI_MODS_GARDEN_DRY_PKT, 3, a) & 0xff;
		break;
	}
	fprintf(stderr, "[garden] %s pot %d/%d (%u) item %d/%d (%u): %s\n",
		ACT_NAMES[nat.act], nat.pot.c, nat.pot.slot, nat.pot.id,
		nat.item.c, nat.item.slot, nat.item.id,
		sent ? "sent" : "not sent");
}
#endif

int gardenio_ready(void)
{
#if defined(GARDEN)
	return 1;
#else
	return gardenio_fake();
#endif
}

int gardenio_start(void)
{
	if (gardenio_fake()) {
		fprintf(stderr, "[garden] fake start\n");
		g.fake_menu = g.fake;
		g.fake_safes = 0;
		g.fake_ask = 0;
		return 1;
	}
	if (native()) {
#if defined(NATIVE)
		fprintf(stderr, "[garden] start\n");
		memset(&nat, 0, sizeof(nat));
		go(N_POT_SAFES);
#endif
		return 1;
	}
	return mods_sub_menu_row(MOD_SUB_MOGHOUSE, ROW_GARDEN) == 2;
}

static uint32_t list_of(int *which)
{
#if defined(GARDEN)
	uint32_t w = gamewin_list(FFXI_MODS_GARDEN_POTS);

	*which = GARDENIO_POTS;
	if (w)
		return w;
	*which = GARDENIO_SEEDS;
	w = gamewin_list(FFXI_MODS_GARDEN_SEEDS);
	if (w)
		return w;
#endif
	*which = 0;
	return 0;
}

int gardenio_menu(void)
{
	static uint32_t names[MENUS];

	if (gardenio_fake())
		return g.fake_safes ? 0 : g.fake_menu;
	if (native())
		return nat.step == N_MENU ? nat.menu : 0;
#if defined(GARDEN)
	for (int i = 0; i < MENUS; ++i)
		if (gamewin_menu_open(NAMES[i], &names[i]))
			return i + 1;
#else
	(void)names;
#endif
	return 0;
}

int gardenio_safes(int *safe2)
{
	if (gardenio_fake()) {
		*safe2 = 1;
		return g.fake_safes;
	}
#if defined(NATIVE)
	if (native()) {
		uint32_t c = rd32(FFXI_MODS_HOUSE_CHAR);

		*safe2 = 0;
		if (nat.step != N_POT_SAFES && nat.step != N_ITEM_SAFES)
			return 0;
		*safe2 = c && guest_call(FFXI_MODS_HOUSE_SAFE2, 1, &c) & 1;
		return 1;
	}
#endif
	return gamewin_safes(safe2);
}

int gardenio_on(void)
{
	int which, safe2;

	if (gardenio_fake())
		return g.fake_menu != 0;
	if (native())
		return nat.step != N_OFF;
	return gardenio_menu() || gardenio_safes(&safe2) ||
	       list_of(&which) != 0;
}

void gardenio_menu_pick(int menu, int row)
{
	if (gardenio_fake()) {
		int act = row >= 1 && row <= MENU_ROWS ?
				  ACTS[g.fake - 1][row - 1] :
				  A_NONE;

		fprintf(stderr, "[garden] fake menu %d row %d: %s\n", menu, row,
			ACT_NAMES[act]);
		g.fake_act = act;
		if (act == A_RETURN)
			g.fake_menu = 0;
		else if (act == A_SOW || act == A_CRYSTAL)
			g.fake_safes = 1;
		else if (act != A_EXAMINE && act != A_NONE)
			g.fake_ask = ASK[act];
		return;
	}
#if defined(NATIVE)
	if (native()) {
		uint32_t rec = pot_now();

		if (nat.step != N_MENU || menu != nat.menu || row < 1 ||
		    row > MENU_ROWS || !ACTS[menu - 1][row - 1])
			return;
		nat.act = ACTS[menu - 1][row - 1];
		fprintf(stderr, "[garden] menu %d row %d: %s\n", menu, row,
			ACT_NAMES[nat.act]);
		if (!rec || nat.act == A_RETURN) {
			go(N_POTS);
		} else if (nat.act == A_EXAMINE) {
			examine(rec);
		} else if (nat.act == A_SOW || nat.act == A_CRYSTAL) {
			go(N_ITEM_SAFES);
		} else {
			nat.step = N_ASK;
			nat.ask = ASK[nat.act];
		}
		return;
	}
#endif
#if defined(GARDEN)
	if (menu < 1 || menu > MENUS || gardenio_menu() != menu)
		return;
	fprintf(stderr, "[garden] menu %d row %d\n", menu, row);
	gamewin_menu_pick(FFXI_MODS_GARDEN_MENUS + (uint32_t)(menu - 1) * 4,
			  row);
#else
	(void)row;
#endif
}

void gardenio_pick_safe(int row)
{
	if (gardenio_fake()) {
		fprintf(stderr, "[garden] fake safe row %d\n", row);
		g.fake_safes = 0;
		/* the seed or crystal list is the game's: go to its question */
		if (row && (g.fake_act == A_SOW || g.fake_act == A_CRYSTAL))
			g.fake_ask = ASK[g.fake_act];
		return;
	}
	fprintf(stderr, "[garden] safe row %d\n", row);
#if defined(NATIVE)
	if (native()) {
		int was = nat.step;

		if (!row) {
			gardenio_cancel();
			return;
		}
		if (was != N_POT_SAFES && was != N_ITEM_SAFES)
			return;
		go(was == N_POT_SAFES ? N_POTS : N_ITEMS);
		nat.c = row == GAMEWIN_SAFE_2 ? SAFE_2 : MOG_SAFE;
		return;
	}
#endif
	gamewin_pick_safe(row);
}

int gardenio_items(struct gamewin_item *out, int max, int *n)
{
	int which;
	uint32_t w;

	*n = 0;
	if (gardenio_fake())
		return 0;
#if defined(NATIVE)
	if (native()) {
		if (nat.step != N_POTS && nat.step != N_ITEMS)
			return 0;
		relist();
		for (int i = nat.top; i < nat.n && *n < max; ++i)
			out[(*n)++] =
				(struct gamewin_item){ i, nat.list[i].id, 0 };
		return nat.step == N_POTS ? GARDENIO_POTS : GARDENIO_SEEDS;
	}
#endif
	w = list_of(&which);
	if (!w)
		return 0;
	*n = gamewin_list_rows(w, out, max);
	return which;
}

void gardenio_pick_item(int index)
{
	int which;
	uint32_t w;

	if (gardenio_fake())
		return;
#if defined(NATIVE)
	if (native()) {
		uint32_t rec;

		if ((nat.step != N_POTS && nat.step != N_ITEMS) || index < 0 ||
		    index >= nat.n)
			return;
		rec = record(nat.list[index].c, nat.list[index].slot);
		fprintf(stderr, "[garden] list row %d: item %u\n", index,
			nat.list[index].id);
		if (!rec || rd16(rec + REC_ID) != nat.list[index].id)
			return;
		if (nat.step == N_ITEMS) {
			nat.item = nat.list[index];
			nat.step = N_ASK;
			nat.ask = ASK[nat.act];
			return;
		}
		nat.pot = nat.list[index];
		nat.menu = pot_menu(rec);
		fprintf(stderr, "[garden] pot stage %d flags %#x: menu %d\n",
			rd8(rec + REC_STAGE), rd8(rec + REC_FLAGS), nat.menu);
		if (nat.menu)
			go(N_MENU);
		return;
	}
#endif
	w = list_of(&which);
	fprintf(stderr, "[garden] list %d row %d\n", which, index);
	gamewin_list_pick(w, index);
}

void gardenio_cancel(void)
{
	int which, safe2, menu;
	uint32_t w;

	if (gardenio_fake()) {
		fprintf(stderr, "[garden] fake cancel\n");
		if (g.fake_ask)
			g.fake_ask = 0;
		else if (g.fake_safes)
			g.fake_safes = 0;
		else
			g.fake_menu = 0;
		return;
	}
#if defined(NATIVE)
	if (native()) {
		/* each step goes back to the one before, as the game's do */
		static const int BACK[] = {
			[N_OFF] = N_OFF,	 [N_POT_SAFES] = N_OFF,
			[N_POTS] = N_POT_SAFES,	 [N_MENU] = N_POTS,
			[N_ITEM_SAFES] = N_MENU, [N_ITEMS] = N_ITEM_SAFES,
		};
		int was = nat.step;

		if (was == N_ASK) {
			gardenio_answer(0);
			return;
		}
		fprintf(stderr, "[garden] cancel\n");
		go(BACK[was]);
		return;
	}
#endif
	if (gardenio_safes(&safe2)) {
		gamewin_pick_safe(0);
		return;
	}
	menu = gardenio_menu();
#if defined(GARDEN)
	if (menu) {
		gamewin_menu_cancel(FFXI_MODS_GARDEN_MENUS +
				    (uint32_t)(menu - 1) * 4);
		return;
	}
#else
	(void)menu;
#endif
	w = list_of(&which);
	if (w)
		gamewin_list_cancel(w);
}

int gardenio_ask(void)
{
	if (gardenio_fake())
		return g.fake_ask;
	return native() && nat.step == N_ASK ? nat.ask : 0;
}

void gardenio_answer(int yes)
{
	if (gardenio_fake()) {
		fprintf(stderr, "[garden] fake answer %s: %s not sent\n",
			yes ? "yes" : "no", ACT_NAMES[g.fake_act]);
		g.fake_ask = 0;
		return;
	}
#if defined(NATIVE)
	if (!native() || nat.step != N_ASK)
		return;
	fprintf(stderr, "[garden] answer %s\n", yes ? "yes" : "no");
	if (yes && pot_now())
		act_now();
	/* yes or no, the game shows the pots again */
	go(N_POTS);
#else
	(void)yes;
#endif
}

void gardenio_scroll(int rows)
{
	if (!native())
		return;
	nat.top += rows;
	if (nat.top > nat.n - 1)
		nat.top = nat.n - 1;
	if (nat.top < 0)
		nat.top = 0;
}
