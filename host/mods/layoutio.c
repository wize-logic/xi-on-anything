/*
 * The Mog House's Layout mode. See layoutio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The Mog House row runs "/layout". Layout's object
 * [0x1066438c] keeps its mode at +0x1c: 0 off, 1 the cursor, more while
 * a piece is placed or moved. Each frame (0x101d6450, 0x101cfa20) it asks
 * the game's key actions of set 0x42 (0x10124ff0):
 *  - 0x31-0x34: up, down, right, left, for the cursor and the piece;
 *  - 0x8d: turn the piece;
 *  - 0x8f: pick the piece under the cursor, or set the piece down;
 *  - 0xf: leave Layout, and 0x90: put the piece back;
 *  - 0xa7: the next view.
 * An action's bindings are 3 words at 0x1036e6e8 + action * 6: a DIK code
 * in the low byte, flags in the high one. 0x80 is a key with no Shift,
 * Ctrl or Alt, and the low 4 bits ask for those.
 *
 * The touch keys answer that query (key_action, 0x10124ff0) themselves,
 * so the game runs its own moves, checks and sounds with no keyboard key
 * held. Its modes: 0 pressed with repeat, 1 pressed this frame, 2 and 3
 * the same, 4 held, 5 let go. The query first refuses while the chat
 * line is open (unless mode 4), and for an action whose group
 * (0x1036df98) is off in 0x1036f3d8; the answers here make the same
 * checks. XI_MODS_GAME_LAYOUT=1 holds the bound keyboard key instead.
 *
 * OK on an empty spot opens "rmlo1"; its Place row (0x101f5e20) opens the
 * safe picker with the callback 0x101f60d0, which opens that safe's
 * furniture list: the item list with the Layout source [0x10664948].
 * The Layout menus' handlers are [0x1066493c] ("rmlo1"), [0x10664940]
 * ("rmlo2") and [0x10664944] ("rmlo4"). The windows are in gamewin.c.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "blocks.h"
#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "layoutio.h"
#include "mods.h"
#include "../svc/xi.h"
#include "../../runtime/portable/winapi/input.h"

#if defined(FFXI_MODS_LAYOUT_OBJ) && defined(FFXI_MODS_KEY_ACTIONS)
#define LAYOUT 1
#endif
#if defined(LAYOUT) && defined(FFXI_WRAP_KEY_ACTION) &&                        \
	defined(FFXI_MODS_CHAT_INPUT) && defined(FFXI_MODS_KEY_GROUPS) &&      \
	defined(FFXI_MODS_KEY_GROUP_ON) && defined(FFXI_MODS_KEY_BLOCK_OBJ) && \
	defined(FFXI_MODS_KEY_BLOCK_TEST)
#define TOUCH 1
#endif
#if defined(FFXI_MODS_LAYOUT_RMLO1) && defined(FFXI_MODS_LAYOUT_RMLO2) && \
	defined(FFXI_MODS_LAYOUT_RMLO4)
#define MENUS 1
#endif

enum {
	MODE = 0x1c,
	MODE_CURSOR = 1,
	SLOTS = 3,
	PLAIN = 0x80,
	MODIFIERS = 0x0f,
	ROW_LAYOUT = 5, /* the "myroom" row */
	ACT_LEAVE = 0xf,
	ACT_PUT_BACK = 0x90,
	SET_LAYOUT = 0x42,
	/* the query's modes */
	Q_REPEAT = 0,
	Q_PRESSED = 1,
	Q_TAKE_REPEAT = 2,
	Q_TAKE_PRESSED = 3,
	Q_HELD = 4,
	/* groups the query checks one more way */
	GROUP_BLOCKABLE = 0x41,
	/* ms: a tap the game has not asked about by then is dropped */
	TAP_KEEP = 250,
	/* ms: our own key repeat for a held arrow */
	REPEAT_AFTER = 400,
	REPEAT_EVERY = 110,
};

enum { FAKE_NONE, FAKE_SPOT, FAKE_SAFES, FAKE_ITEMS };

/* Furnishings for the fake list: their names come from the game's data. */
static const unsigned int FAKE_ITEMS_IDS[] = { 1, 2, 3, 4 };

/* The game's action for each key; cancel depends on the mode. */
static const int ACTIONS[LAYOUTIO_KEYS] = {
	[LAYOUTIO_UP] = 0x31,	       [LAYOUTIO_DOWN] = 0x32,
	[LAYOUTIO_LEFT] = 0x34,	       [LAYOUTIO_RIGHT] = 0x33,
	[LAYOUTIO_ROTATE] = 0x8d,      [LAYOUTIO_OK] = 0x8f,
	[LAYOUTIO_CANCEL] = ACT_LEAVE, [LAYOUTIO_VIEW] = 0xa7,
};

static const char *const NAMES[LAYOUTIO_KEYS] = {
	"up", "down", "left", "right", "rotate", "ok", "cancel", "view",
};

/* A touch key, as the game's key query sees it. */
struct touch {
	int act; /* the action it answers, fixed while down */
	int held;
	int pressed, first; /* not yet answered for modes 1 and 0 */
	uint64_t down_ms, next_ms;
};

static struct {
	int fake, fake_on, fake_stage;
	int keys_read, game_keys; /* XI_MODS_GAME_LAYOUT */
	uint8_t held[LAYOUTIO_KEYS]; /* the DIK code held, 0 for none */
	struct touch t[LAYOUTIO_KEYS];
} g;

int layoutio_fake(void)
{
	static int read;
	const char *v;

	if (!read) {
		read = 1;
		v = getenv("XI_MODS_FAKE_LAYOUT");
		g.fake = v && v[0] && strcmp(v, "0") != 0;
	}
	return g.fake;
}

/* The touch keys answer the game's key query, else hold keyboard keys. */
static int touch(void)
{
#if defined(TOUCH)
	const char *v;

	if (!g.keys_read) {
		g.keys_read = 1;
		v = getenv("XI_MODS_GAME_LAYOUT");
		g.game_keys = v && v[0] && strcmp(v, "0") != 0;
	}
	return !g.game_keys;
#else
	return 0;
#endif
}

int layoutio_ready(void)
{
#if defined(LAYOUT)
	return 1;
#else
	return layoutio_fake();
#endif
}

int layoutio_start(void)
{
	if (layoutio_fake()) {
		fprintf(stderr, "[layout] fake start\n");
		g.fake_on = 1;
		return 1;
	}
	return mods_sub_menu_row(MOD_SUB_MOGHOUSE, ROW_LAYOUT) == 2;
}

static int mode(void)
{
#if defined(LAYOUT)
	uint32_t o = rd32(FFXI_MODS_LAYOUT_OBJ);

	return o ? (int)(int16_t)rd16(o + MODE) : 0;
#else
	return 0;
#endif
}

int layoutio_on(void)
{
	if (layoutio_fake())
		return g.fake_on;
	return mode() != 0;
}

int layoutio_placing(void)
{
	return !layoutio_fake() && mode() > MODE_CURSOR;
}

static int action(int key)
{
	if (key == LAYOUTIO_CANCEL && layoutio_placing())
		return ACT_PUT_BACK;
	return ACTIONS[key];
}

/* The first plain binding, else the first that needs no modifier. */
static uint8_t dik_of(int act)
{
#if defined(LAYOUT)
	uint8_t any = 0;

	for (int i = 0; i < SLOTS; ++i) {
		uint16_t b = rd16(FFXI_MODS_KEY_ACTIONS +
				  (uint32_t)(act * SLOTS + i) * 2);
		uint8_t dik = b & 0xff, flags = b >> 8;

		if (!dik || flags & MODIFIERS)
			continue;
		if (flags & PLAIN)
			return dik;
		if (!any)
			any = dik;
	}
	return any;
#else
	(void)act;
	return 0;
#endif
}

int layoutio_bound(int key)
{
	if (key < 0 || key >= LAYOUTIO_KEYS)
		return 0;
	return layoutio_fake() || touch() || dik_of(action(key)) != 0;
}

static void touch_hold(int key, int down)
{
	struct touch *t = &g.t[key];
	uint64_t now = SDL_GetTicks();

	if (!down) {
		t->held = 0;
		return;
	}
	if (t->held)
		return;
	*t = (struct touch){ action(key), 1, 1, 1, now, now + REPEAT_AFTER };
	fprintf(stderr, "[layout] touch %s (action %#x)\n", NAMES[key], t->act);
}

#if defined(TOUCH)
/* The game's own refusals before it looks at the keys. */
static int query_open(int act, int mode)
{
	uint16_t group;
	uint32_t o;

	if (rd8(FFXI_MODS_CHAT_INPUT) == 1 && mode != Q_HELD)
		return 0;
	group = rd16(FFXI_MODS_KEY_GROUPS + (uint32_t)act * 2);
	if (!(group & rd32(FFXI_MODS_KEY_GROUP_ON)))
		return 0;
	o = rd32(FFXI_MODS_KEY_BLOCK_OBJ);
	if (group & GROUP_BLOCKABLE && o &&
	    guest_thiscall(FFXI_MODS_KEY_BLOCK_TEST, o, 0, NULL) & 0xff)
		return 0;
	return 1;
}

/* 1 when a touch key answers the query for act in this mode. */
static int touch_answer(int act, int mode)
{
	uint64_t now = SDL_GetTicks();

	for (int k = 0; k < LAYOUTIO_KEYS; ++k) {
		struct touch *t = &g.t[k];
		int fresh = now - t->down_ms < TAP_KEEP;

		if (t->act != act || !(t->held || t->pressed || t->first))
			continue;
		if (mode == Q_HELD && t->held)
			return 1;
		if ((mode == Q_PRESSED || mode == Q_TAKE_PRESSED) &&
		    t->pressed) {
			t->pressed = 0;
			return fresh;
		}
		if (mode == Q_REPEAT || mode == Q_TAKE_REPEAT) {
			if (t->first) {
				t->first = 0;
				if (fresh)
					return 1;
			}
			if (t->held && now >= t->next_ms) {
				t->next_ms = now + REPEAT_EVERY;
				return 1;
			}
		}
	}
	return 0;
}
#endif

#if defined(FFXI_WRAP_KEY_ACTION)
void layoutio_key_action(Guest *gu)
{
#if defined(TOUCH)
	int set = (int)rt_arg(gu, 0), act = (int)rt_arg(gu, 1),
	    mode = (int)rt_arg(gu, 2);

	if (set == SET_LAYOUT && touch() && layoutio_on() &&
	    query_open(act, mode) && touch_answer(act, mode)) {
		rt_return(gu, 1, 0);
		return;
	}
#endif
	RT_NEXT(key_action, layoutio_key_action, gu);
}
#endif

void layoutio_hold(int key, int down)
{
	uint8_t dik;

	if (key < 0 || key >= LAYOUTIO_KEYS)
		return;
	if (layoutio_fake()) {
		touch_hold(key, down);
		if (down)
			fprintf(stderr, "[layout] fake %s (action %#x)\n",
				NAMES[key], action(key));
		if (down && key == LAYOUTIO_CANCEL && g.fake_stage) {
			fprintf(stderr, "[layout] fake cancel\n");
			g.fake_stage = FAKE_NONE;
		} else if (down && key == LAYOUTIO_CANCEL) {
			g.fake_on = 0;
		}
		if (down && key == LAYOUTIO_OK && !g.fake_stage)
			g.fake_stage = FAKE_SPOT;
		return;
	}
	if (touch()) {
		touch_hold(key, down);
		return;
	}
	if (!down) {
		if (g.held[key])
			input_inject_key(g.held[key], 0);
		g.held[key] = 0;
		return;
	}
	dik = dik_of(action(key));
	if (!dik || g.held[key])
		return;
	g.held[key] = dik;
	input_inject_key(dik, 1);
}

void layoutio_frame(void)
{
	uint64_t now = SDL_GetTicks();

	if (!layoutio_fake())
		return;
	/* the repeats the game would ask for, on the same clock */
	for (int k = 0; k < LAYOUTIO_KEYS; ++k) {
		struct touch *t = &g.t[k];

		if (!t->held || now < t->next_ms)
			continue;
		t->next_ms = now + REPEAT_EVERY;
		fprintf(stderr, "[layout] fake repeat %s (action %#x)\n",
			NAMES[k], t->act);
	}
}

void layoutio_release(void)
{
	for (int k = 0; k < LAYOUTIO_KEYS; ++k)
		layoutio_hold(k, 0);
	memset(g.t, 0, sizeof(g.t));
}

int layoutio_safes(int *safe2)
{
	if (layoutio_fake()) {
		*safe2 = 1;
		return g.fake_stage == FAKE_SAFES;
	}
	return gamewin_safes(safe2);
}

void layoutio_pick_safe(int row)
{
	if (layoutio_fake()) {
		fprintf(stderr, "[layout] fake safe row %d (%s)\n", row,
			row == LAYOUTIO_MOG_SAFE ? "container 1" :
			row == LAYOUTIO_SAFE_2	 ? "container 9" :
						   "cancel");
		g.fake_stage = row ? FAKE_ITEMS : FAKE_NONE;
		return;
	}
	fprintf(stderr, "[layout] safe row %d\n", row);
	gamewin_pick_safe(row);
}

#if defined(MENUS)
static const uint32_t MENU_AT[] = {
	[LAYOUTIO_MENU_SPOT] = FFXI_MODS_LAYOUT_RMLO1,
	[LAYOUTIO_MENU_PIECE] = FFXI_MODS_LAYOUT_RMLO2,
	[LAYOUTIO_MENU_MANNEQUIN] = FFXI_MODS_LAYOUT_RMLO4,
};
#endif

int layoutio_menu(void)
{
	static uint32_t names[3];

	if (layoutio_fake())
		return g.fake_stage == FAKE_SPOT ? LAYOUTIO_MENU_SPOT :
						   LAYOUTIO_MENU_NONE;
#if defined(MENUS)
	if (gamewin_menu_open("menu    rmlo1   ", &names[0]))
		return LAYOUTIO_MENU_SPOT;
	if (gamewin_menu_open("menu    rmlo2   ", &names[1]))
		return LAYOUTIO_MENU_PIECE;
	if (gamewin_menu_open("menu    rmlo4   ", &names[2]))
		return LAYOUTIO_MENU_MANNEQUIN;
#else
	(void)names;
#endif
	return LAYOUTIO_MENU_NONE;
}

void layoutio_menu_pick(int menu, int row)
{
	if (layoutio_fake()) {
		fprintf(stderr, "[layout] fake menu %d row %d\n", menu, row);
		g.fake_stage = menu == LAYOUTIO_MENU_SPOT && row == 1 ?
				       FAKE_SAFES :
				       FAKE_NONE;
		return;
	}
#if defined(MENUS)
	if (menu <= LAYOUTIO_MENU_NONE || menu > LAYOUTIO_MENU_MANNEQUIN ||
	    layoutio_menu() != menu)
		return;
	fprintf(stderr, "[layout] menu %d row %d\n", menu, row);
	gamewin_menu_pick(MENU_AT[menu], row);
#else
	(void)row;
#endif
}

static uint32_t furniture(void)
{
#if defined(FFXI_MODS_LAYOUT_SOURCE)
	return gamewin_list(FFXI_MODS_LAYOUT_SOURCE);
#else
	return 0;
#endif
}

int layoutio_items(struct gamewin_item *out, int max, int *n)
{
	uint32_t w;

	*n = 0;
	if (layoutio_fake()) {
		if (g.fake_stage != FAKE_ITEMS)
			return 0;
		for (int i = 0; i < (int)(sizeof(FAKE_ITEMS_IDS) /
					  sizeof(FAKE_ITEMS_IDS[0])) &&
				*n < max;
		     ++i)
			out[(*n)++] = (struct gamewin_item){ i,
							     FAKE_ITEMS_IDS[i],
							     i == 3 };
		return 1;
	}
	w = furniture();
	if (!w)
		return 0;
	*n = gamewin_list_rows(w, out, max);
	return 1;
}

void layoutio_pick_item(int index)
{
	if (layoutio_fake()) {
		fprintf(stderr, "[layout] fake furniture row %d\n", index);
		g.fake_stage = FAKE_NONE;
		return;
	}
	fprintf(stderr, "[layout] furniture row %d\n", index);
	gamewin_list_pick(furniture(), index);
}
