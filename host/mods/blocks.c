/*
 * The game's side of the mods: the parts of the game a mod turns off, and
 * the game functions a mod calls (recomp/meta/builds.json "wraps" and
 * "addresses", mods_*). A build without them keeps its own menu and
 * palettes, and the mods run the game's text commands instead.
 *
 *   menu_open     window *__thiscall (mgr, const char name[16], bool, bool),
 *                 ret 0xc
 * Every way the command menu opens comes here: confirm with or without a
 * target, by key, pad or mouse, and the Check window closing. Refusing its
 * two names ("playermo", and "mp_pmode" in Monstrosity) leaves nothing set:
 * the callers only skip a sound when no window came back.
 *
 *   macro_update  void __thiscall (ctl), once a frame from the main loop
 * Everything the game's macros do: the pad palettes, the Ctrl / Alt ones,
 * Ctrl / Alt + 1-0, the set keys, and running a macro's lines. Skipped while
 * blocked, after closing a palette left open and stopping a macro left
 * running.
 *
 *   The game's windows (svc/gameui.h)
 * The chat log windows stay open, so the input line, the event window and
 * the party list keep their places, and the event window keeps the "more"
 * arrow it borrows from the log. gameui only skips their drawing, the way
 * the game skips windows under an expanded event window.
 * The party lists stay open the same way, so F1-F6, the party picks of
 * <stpt> and <stal>, and the party menus still work.
 * The target window stays open too: it keeps the target's arrows and the
 * sub-target pick. Its draw also draws those arrows, so a wrap on
 * menu_window_draw draws them in its place.
 *
 *   chat_add      the chat log's add-line method (svc/chat.c)
 * Runs after the chat service's wrap, so the mods see each line as the log
 * gets it, after the addons changed it, and never one they blocked.
 *
 *   magic_open    void __cdecl (int type, int arrange, int skip)
 * Opens a magic list: from the command menu and from the main menu's
 * Magic. Type 8 is Trust, and skip is a mask of types to leave out. The
 * Trusts mod opens its sheet in place of every Trust list. Its Arrange
 * key opens the game's own list in arrange mode, the only place to order
 * trusts.
 *
 *   tgt_icons_draw void __thiscall (icons), from the buff window's draw
 * The target's status icons. They have no window of their own.
 *
 *   equip_open    void (void), plain ret; callers pass ecx, unused
 * Opens the equipment window: from the main menu, the puppetmaster's
 * Equipment menu and the Equipment key. The Equipment mod opens in its
 * place once the game's own checks pass. When they fail, the game's call
 * shows its message.
 *
 *   key_action    bool __cdecl (int set, int action, int mode, int slot)
 * Asks whether a key action is down. Layout's touch keys answer for set
 * 0x42 (layoutio.c), so they need no keyboard binding.
 *
 *   auc_bid_result void __cdecl (packet), auction packet 0x4c sub 0x0e
 *   auc_bid_send  bool __cdecl (int slot, int item, int price, int stack)
 * An Auction House bid and its answer. The answer shows at once, not
 * after the game's hold. A fake bid is never sent (aucbid.c).
 *
 *   main_menu_open bool (void), plain ret; loads its own ecx
 * The main menu key: event 7 with no menu focused, from the menu manager
 * and the command menus. It refuses during a target pick, while typing,
 * and in a few other states; else it opens "menuwind". No caller reads
 * the result. The main menu mod opens in its place: while it runs, menu_open
 * refuses "menuwind". Other code opens "menuwind" directly (page 2,
 * windows that return to the menu) and stays the game's.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks.h"
#include "build.h"
#include "../svc/game.h"
#include "../svc/gameui.h"
#include "../svc/sites.h"
#include "gthread.h"
#include "gwin.h"
#include "host.h"
#include "mods.h"
#include "monio.h"
#include "yesnoio.h"

#if defined(FFXI_MODS_SEARCH_HOLDER) && defined(FFXI_MODS_SEARCH_STORE) &&    \
	defined(FFXI_MODS_SEARCH_STATE) && defined(FFXI_MODS_SEARCH_SHOWN) && \
	defined(FFXI_MODS_MENU_CLOSE) && defined(FFXI_MODS_MENU_MGR)
#define SEARCH 1
#endif
#if defined(FFXI_MODS_FRIEND_MGR) && defined(FFXI_WRAP_MENU_OPEN)
#define FRIENDS 1
#endif

#if defined(FFXI_MODS_INVITE_HOLDER) && defined(FFXI_MODS_INVITE_INPUT) && \
	defined(FFXI_MODS_MENU_IS_OPEN)
#define INVITE 1
#endif

#if FFXI_MODERN && defined(FFXI_MODS_TGT_PICK_COLOR) && \
	defined(FFXI_WRAP_MENU_WINDOW_DRAW) && defined(FFXI_MENU_WINDOW_TICK)
#define TARGET_ARROWS 1
#endif

#if defined(FFXI_WRAP_MENU_OPEN) || defined(TARGET_ARROWS)
static int name_is(uint32_t p, const char *name)
{
	for (int i = 0; i < 16; ++i)
		if (!xi_mapped(p + (uint32_t)i, 1) ||
		    rd8(p + (uint32_t)i) != (uint8_t)name[i])
			return 0;
	return 1;
}
#endif

#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
static int g_main_key; /* inside main_menu_open: "menuwind" is the mod's */
static int g_main_pass; /* the next main menu is the game's own */

static int monstrosity(void)
{
#if defined(FFXI_MODS_MONSTROSITY)
	return guest_call(FFXI_MODS_MONSTROSITY, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

/*
 * Monstrosity has its own menu rows, which the main menu mod follows.
 * XI_MODS_GAME_MONSTER=1 keeps the game's menu there.
 */
static int game_monster(void)
{
	const char *v = getenv("XI_MODS_GAME_MONSTER");

	return v && v[0] && strcmp(v, "0") && monstrosity();
}

static void wrap_main_menu_open(Guest *g)
{
	if (!mods_blocks(MOD_BLOCK_MAIN_MENU) || g_main_pass ||
	    game_monster()) {
		g_main_pass = 0;
		RT_NEXT(main_menu_open, wrap_main_menu_open, g);
		return;
	}
	g_main_key = 1;
	RT_NEXT(main_menu_open, wrap_main_menu_open, g);
	g_main_key = 0;
}
#endif

#if defined(FRIENDS)
static int g_friends_open; /* the game asked for its Friend List */
#endif

#if defined(FFXI_WRAP_MENU_OPEN)
static void wrap_menu_open(Guest *g)
{
	uint32_t name = rt_arg(g, 0);

#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	if (g_main_key && name_is(name, "menu    menuwind")) {
		mods_request_open(MOD_BLOCK_MAIN_MENU);
		rt_return(g, 0, 0xc);
		return;
	}
#endif
	if (mods_blocks(MOD_BLOCK_COMMAND_MENU) &&
	    (name_is(name, "menu    playermo") ||
	     name_is(name, "menu    mp_pmode"))) {
		rt_return(g, 0, 0xc);
		return;
	}
	/* Monstrosity's Abilities row: the main menu mod's lists instead */
	if (mods_blocks(MOD_BLOCK_MAIN_MENU) &&
	    name_is(name, "menu    mp_mnabi") && mon_abilities_ask()) {
		rt_return(g, 0, 0xc);
		return;
	}
	/* the full log opens only from the log's own input, which checks */
	if (mods_blocks(MOD_BLOCK_CHAT_LOG) &&
	    name_is(name, "menu    fulllog ")) {
		rt_return(g, 0, 0xc);
		return;
	}
#if defined(FRIENDS)
	if (mods_blocks(MOD_BLOCK_MAIN_MENU) &&
	    name_is(name, "menu    flistmai")) {
		g_friends_open = 1;
		rt_return(g, 0, 0xc);
		return;
	}
#endif
	RT_NEXT(menu_open, wrap_menu_open, g);
}
#endif

#if defined(FFXI_WRAP_MACRO_UPDATE) && defined(FFXI_MODS_MENU_CLOSE) && \
	defined(FFXI_MODS_MACRO_CLOSE_PAD) && defined(FFXI_MODS_MENU_MGR)
#define MACRO_BLOCK 1

enum {
	CTL_CONTAINER = 0x4, /* the macros of the current set */
	CTL_PAD = 0xc, /* a pad palette is open */
	CTL_HELD = 0xd, /* a Ctrl / Alt palette is shown: 1 or 2 */
	RUN_LINE = 0x21c4, /* the running macro's next line, -1 idle */
};

static void close_menu(const char *name)
{
	static uint32_t names[2];
	int k = name[11] == '1' ? 0 : 1; /* "menu    mcr1pall" or mcr2 */

	if (!names[k])
		names[k] = gheap_strdup(name);
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &names[k]);
}

static void wrap_macro_update(Guest *g)
{
	uint32_t ctl = g->ecx, c;

	if (!mods_blocks(MOD_BLOCK_MACROS)) {
		RT_NEXT(macro_update, wrap_macro_update, g);
		return;
	}
	if (rd8(ctl + CTL_PAD))
		guest_thiscall(FFXI_MODS_MACRO_CLOSE_PAD, ctl, 0, NULL);
	if (rd8(ctl + CTL_HELD)) {
		close_menu("menu    mcr1pall");
		close_menu("menu    mcr2pall");
		wr8(ctl + CTL_HELD, 0);
	}
	c = rd32(ctl + CTL_CONTAINER);
	if (c && rd32(c + RUN_LINE) != 0xffffffffu)
		wr32(c + RUN_LINE, 0xffffffffu);
	rt_return(g, 0, 0);
}
#endif

/* entries of hide_test()'s list, then the ones hidden by other rules */
enum {
	WIN_PARTY = 4,
	WIN_TARGET = 7,
	WIN_RESULTS = 8,
	WIN_INVITE = 9,
	WIN_BUFFS = 10,
};

static int g_search_hide, g_trade_hide, g_ls_hide, g_shop_hide, g_char_hide,
	g_auction_hide;

/* The windows a block hides, by name; -1 when none. */
static int hidden_window(const char *name)
{
	static const struct {
		int block;
		char name[9];
	} wins[WIN_RESULTS] = {
		{ MOD_BLOCK_CHAT_LOG, "logwindo" },
		{ MOD_BLOCK_CHAT_LOG, "logwin2" },
		{ MOD_BLOCK_CHAT_LOG, "spoolmsg" },
		{ MOD_BLOCK_CHAT_LOG, "splmsg2" },
		{ MOD_BLOCK_PARTY_LIST, "partywin" },
		{ MOD_BLOCK_PARTY_LIST, "raid1" },
		{ MOD_BLOCK_PARTY_LIST, "raid2" },
		{ MOD_BLOCK_TARGET, "targetwi" },
	};

	for (unsigned int i = 0; i < WIN_RESULTS; ++i)
		if (mods_blocks(wins[i].block) && !strcmp(name, wins[i].name))
			return (int)i;
	/*
	 * The prompt mod asks the window's question in its own card. The
	 * window is only hidden: it still takes the answer.
	 */
	if (mods_blocks(MOD_BLOCK_PROMPTS)) {
		char full[17];

		snprintf(full, sizeof(full), "menu    %-8s", name);
		if (yn_prompt_name(full))
			return WIN_BUFFS;
	}
	/* the typing line: the chat mod's sheet shows what is typed */
	if (mods_blocks(MOD_BLOCK_CHAT_LOG) && !strcmp(name, "inline"))
		return WIN_RESULTS;
	/*
	 * The Search screen draws the results in their place. Opening them
	 * also titles the screen and its help line at the top (2026-12-03
	 * 0x1020d6a0, 0x1020c0e0).
	 */
	if (g_search_hide &&
	    (!strcmp(name, "scresult") || !strcmp(name, "titlewin") ||
	     !strcmp(name, "helpwind")))
		return WIN_RESULTS;
	/* Link List's windows (2026-12-03 0x101e6660 opens both) */
	if (g_ls_hide && (!strcmp(name, "link12") || !strcmp(name, "link6") ||
			  !strcmp(name, "link5") || !strcmp(name, "titlewin") ||
			  !strcmp(name, "helpwind")))
		return WIN_RESULTS;
	/* the trade (0x10153370 opens all three) */
	if (g_trade_hide && (!strcmp(name, "trade") || !strcmp(name, "gift") ||
			     !strcmp(name, "money")))
		return WIN_RESULTS;
	/*
	 * A shop's windows (0x102123b0 and 0x10211d60 open them), and the
	 * count window the Shop screen draws in its place.
	 */
	if (g_shop_hide &&
	    (!strcmp(name, "shopmain") || !strcmp(name, "guildsho") ||
	     !strcmp(name, "shop") || !strcmp(name, "money") ||
	     !strcmp(name, "itemctrl") || !strcmp(name, "titlewin") ||
	     !strcmp(name, "helpwind")))
		return WIN_RESULTS;
	/*
	 * The auction house's windows, the gil window and the item list to
	 * sell from, while the Auction screen draws them (auctionio.c).
	 */
	if (g_auction_hide &&
	    (!strncmp(name, "auc", 3) || !strcmp(name, "wepsort") ||
	     !strcmp(name, "armsort") || !strcmp(name, "money") ||
	     !strcmp(name, "inventor") || !strcmp(name, "titlewin") ||
	     !strcmp(name, "helpwind")))
		return WIN_RESULTS;
	/* merit points, job points and a checked player (charwin.c) */
	if (g_char_hide &&
	    (!strncmp(name, "merit", 5) || !strcmp(name, "levmerit") ||
	     !strcmp(name, "levmeri2") || !strcmp(name, "jbpcat") ||
	     !strcmp(name, "inspect") || !strcmp(name, "iteminfo") ||
	     !strcmp(name, "titlewin") || !strcmp(name, "helpwind")) &&
	    strcmp(name, "merityn"))
		return WIN_RESULTS;
	/* the party rail shows the player's own status icons */
	if (mods_blocks(MOD_BLOCK_PARTY_LIST) && !strcmp(name, "buff"))
		return WIN_BUFFS;
	/*
	 * The network status sits where the party card goes, and the party
	 * card shows the player's HP, MP and TP that the gauge shows.
	 */
	if (mods_blocks(MOD_BLOCK_PARTY_LIST) &&
	    (!strcmp(name, "netstat") || !strcmp(name, "gaugewin")))
		return WIN_BUFFS;
#if defined(INVITE)
	/* the party mod asks in its own card; this window still takes keys */
	if (mods_blocks(MOD_BLOCK_PARTY_LIST) && !strcmp(name, "prtyjoin"))
		return WIN_INVITE;
#endif
	return -1;
}

/* gameui asks this for each window as it draws. */
static int hide_test(const char *name, uint32_t win)
{
	int which = hidden_window(name);
	uint32_t h;

	if (which < 0)
		return GAMEUI_PASS;
	h = rd32(win + 0xc);
	/* The fishing and event gauges stay the game's. */
	if (which == WIN_TARGET && h && rd8(h + 0x65))
		return GAMEUI_PASS;
	/*
	 * The target's status icons step above the party list by its left
	 * edge, which only its drawing writes: put that edge off screen.
	 * Only partywin's handler has the field.
	 */
	if (which == WIN_PARTY && h && xi_mapped(h + 0x5c, 2))
		wr16(h + 0x5c, 0x7fff);
	return GAMEUI_HIDE;
}

#if defined(TARGET_ARROWS)
enum {
	PICK_FOE = 0xe0d04040u, /* the pick colour on a foe */
	ARROW_SUB = 0xe04040d0u,
	ARROW_MAIN = 0xe0808080u,
};

static void sprite(uint32_t shape, uint16_t x, uint16_t y, uint32_t colour)
{
	guest_thiscall(FFXI_MODERN_SPRITE_DRAW, shape, 5,
		       (uint32_t[]){ (uint32_t)(int32_t)(int16_t)x,
				     (uint32_t)(int32_t)(int16_t)y, colour, 0,
				     0 });
}

/*
 * The last lines of the target window's draw, kept while it is hidden:
 * the arrow over the target and, during a sub-target pick, the arrow
 * over the pick and its highlight. The window's per-frame step still
 * runs, so the arrows' places stay current.
 */
static void target_arrows(uint32_t win)
{
	uint32_t h = rd32(win + 0xc), log = rd32(FFXI_MODERN_LOG_INST);
	uint32_t ev = log ? rd32(log + 0x20) : 0, t = xi_game_target();
	uint32_t act, me, shape, colour = ARROW_SUB, id = 0x99;
	int32_t self = xi_game_player_index();

	/* the game draws nothing under an open event window */
	if (ev && rd8(ev + 0x48) && rd32(ev + 8) != win &&
	    !(rd8(win + 0x34) & 0x40))
		return;
	/* nor while the window closes */
	if (!h || !rd8(win + 0x6a) || rd32(win + 0x10) == 0xe)
		return;
	act = t && rd8(t + 0x20) ? rd32(t + 0xc) : 0;
	if (rd8(h + 0xb8)) {
		me = self >= 0 ? xi_game_entity((uint32_t)self) : 0;
		me = me ? rd32(me + 0xa0) : 0;
		colour = guest_thiscall(FFXI_MODS_TGT_PICK_COLOR, h, 5,
					(uint32_t[]){ me, act, ARROW_SUB,
						      PICK_FOE, 0xe0d0d040u });
		/* Config 0x99 bit 7 turns the highlight off; never on foes */
		if (!(guest_call(FFXI_MODERN_CONFIG_GET, 1, &id) & 0x80) &&
		    colour != PICK_FOE && act)
			wr32(act + 0x88, rd32(act + 0x88) | 0x600);
	}
	shape = rd32(h + 0x78 + 4u * rd8(h + 0xba));
	if (!shape)
		return;
	if (rd16(h + 0xbc))
		sprite(shape, rd16(h + 0xbc), rd16(h + 0xbe), ARROW_MAIN);
	if (rd8(h + 0xb8))
		sprite(shape, rd16(h + 0xc0), rd16(h + 0xc2), colour);
}

/* Before gameui's, so the arrows go on after the hidden window's timers. */
static void wrap_window_draw(Guest *g)
{
	uint32_t win = g->ecx, layout = rd32(win + 4), h;
	int ours = layout && name_is(layout + 0x46, "menu    targetwi") &&
		   hidden_window("targetwi") == WIN_TARGET;

	h = ours ? rd32(win + 0xc) : 0;
	if (h && rd8(h + 0x65))
		ours = 0;
	RT_NEXT(menu_window_draw, wrap_window_draw, g);
	if (ours)
		target_arrows(win);
}
#endif

#if defined(FFXI_WRAP_TGT_ICONS_DRAW)
/* The target's status icons, drawn by the buff window's draw. */
static void wrap_tgt_icons_draw(Guest *g)
{
	if (!mods_blocks(MOD_BLOCK_TARGET)) {
		RT_NEXT(tgt_icons_draw, wrap_tgt_icons_draw, g);
		return;
	}
	rt_return(g, 0, 0);
}
#endif

#if defined(FFXI_WRAP_MAGIC_OPEN)
static int g_trust_pass; /* the next Trust list is the game's own */

static void wrap_magic_open(Guest *g)
{
	/*
	 * No caller reads anything back, and the game itself returns without
	 * opening a list at times, so every caller copes (2026-12-03
	 * 0x10140bd6, 0x10140ca5).
	 */
	if (mods_blocks(MOD_BLOCK_TRUST_LIST) && rt_arg(g, 0) == 8 &&
	    !g_trust_pass) {
		mods_request_open(MOD_BLOCK_TRUST_LIST);
		rt_return(g, 0, 0);
		return;
	}
	g_trust_pass = 0;
	RT_NEXT(magic_open, wrap_magic_open, g);
}
#endif

#if defined(FFXI_WRAP_EQUIP_OPEN) && defined(FFXI_MODS_EQUIP_HOLDER)
/* entity_t, inventory_t (host/addons/game_fields.inc) */
enum {
	ENT_STATUS_SERVER = 0x16c,
	ENT_STATUS = 0x170,
	INV_UPDATE_FLAGS = 0x10064,
};

/* The checks the game makes before its window (2026-12-03 0x10134620). */
static int equip_open_ok(void)
{
	int32_t pi = xi_game_player_index();
	uint32_t e = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;
	uint32_t inv = xi_game_inventory();
	uint32_t h = rd32(FFXI_MODS_EQUIP_HOLDER);

	if (e && (xi_game_rd32(e + ENT_STATUS_SERVER) == 44 ||
		  xi_game_rd32(e + ENT_STATUS) == 6))
		return 0;
	return inv && xi_game_rd32(inv + INV_UPDATE_FLAGS) & 1 && h &&
	       xi_mapped(h + 0x1a, 2) && !rd16(h + 0x1a);
}

static void wrap_equip_open(Guest *g)
{
	if (mods_blocks(MOD_BLOCK_EQUIP_WINDOW) && equip_open_ok()) {
		mods_request_open(MOD_BLOCK_EQUIP_WINDOW);
		rt_return(g, 0, 0);
		return;
	}
	RT_NEXT(equip_open, wrap_equip_open, g);
}
#endif

int mods_game_trust_list(void)
{
#if defined(FFXI_WRAP_MAGIC_OPEN)
	/* the main menu's own call: the list with its arrange window */
	const uint32_t args[3] = { 8, 1, 0 };

	g_trust_pass = 1;
	guest_call(FFXI_WRAP_MAGIC_OPEN, 3, args);
	g_trust_pass = 0;
	return 1;
#else
	return 0;
#endif
}

/* --- the main menu ------------------------------------------------------- */

int mods_main_menu_key(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	guest_call(FFXI_WRAP_MAIN_MENU_OPEN, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_game_main_menu(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	g_main_pass = 1;
	guest_call(FFXI_WRAP_MAIN_MENU_OPEN, 0, NULL);
	g_main_pass = 0;
	return 1;
#else
	return 0;
#endif
}

#if defined(FFXI_MODS_MAIN_MENU_INPUT) &&       \
	defined(FFXI_MODS_MAIN_MENU_HOLDER) &&  \
	defined(FFXI_MODS_SOCIAL_MENU_INPUT) && \
	defined(FFXI_MODS_SOCIAL_MENU_HOLDER)
#define MENU_ROWS 1
#endif

/*
 * The menus' input handlers live as long as the interface, so a row runs
 * while its menu is closed. The rows open their own windows and never use
 * the menu's, except Trade (page 0 row 7) and the page arrows (2026-12-03
 * 0x101418f0, 0x1014fe70).
 */
int mods_main_menu_row(int page, int row)
{
#if defined(MENU_ROWS)
	uint32_t h = rd32(page ? FFXI_MODS_SOCIAL_MENU_HOLDER :
				 FFXI_MODS_MAIN_MENU_HOLDER);
	uint32_t args[2] = { 5, (uint32_t)row }; /* event 5: confirm */

	if (!h || row < 1 || row > 12 || (page == 0 && row == 7))
		return 0;
	guest_thiscall(page ? FFXI_MODS_SOCIAL_MENU_INPUT :
			      FFXI_MODS_MAIN_MENU_INPUT,
		       h, 2, args);
	return 1;
#else
	(void)page;
	(void)row;
	return 0;
#endif
}

/* Row 12 reads its mode from the menu, set when the menu opens. */
void mods_map_mode(int mog)
{
#if defined(MENU_ROWS)
	uint32_t h = rd32(FFXI_MODS_MAIN_MENU_HOLDER);

	if (h)
		wr32(h + 0x14, mog ? 1 : 0);
#else
	(void)mog;
#endif
}

/*
 * The sub-menus' handlers live as long as the interface too, and are set
 * up with it. Their input (vtable slot 6) only opens the row's screen on a
 * confirm; none reads the window. A row runs through the handler's slot 6
 * as it is now, as a confirm in the game does: Config > Advanced
 * (host/modern.c) gives the Config list a vtable copy whose input adds its
 * own rows. input is the game's own, to tell the two apart.
 */
static int sub_menu(int menu, uint32_t *holder, uint32_t *input)
{
	switch (menu) {
#if defined(FFXI_MODS_STATUS_MENU_HOLDER) && \
	defined(FFXI_MODS_STATUS_MENU_INPUT)
	case MOD_SUB_STATUS:
		*holder = FFXI_MODS_STATUS_MENU_HOLDER;
		*input = FFXI_MODS_STATUS_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MAGIC_MENU_HOLDER) && defined(FFXI_MODS_MAGIC_MENU_INPUT)
	case MOD_SUB_MAGIC:
		*holder = FFXI_MODS_MAGIC_MENU_HOLDER;
		*input = FFXI_MODS_MAGIC_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_ABILITY_MENU_HOLDER) && \
	defined(FFXI_MODS_ABILITY_MENU_INPUT)
	case MOD_SUB_ABILITIES:
		*holder = FFXI_MODS_ABILITY_MENU_HOLDER;
		*input = FFXI_MODS_ABILITY_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MISSION_MENU_HOLDER) && \
	defined(FFXI_MODS_MISSION_MENU_INPUT)
	case MOD_SUB_MISSIONS:
		*holder = FFXI_MODS_MISSION_MENU_HOLDER;
		*input = FFXI_MODS_MISSION_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MACRO_MENU_HOLDER) && defined(FFXI_MODS_MACRO_MENU_INPUT)
	case MOD_SUB_MACROS:
		*holder = FFXI_MODS_MACRO_MENU_HOLDER;
		*input = FFXI_MODS_MACRO_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_COMM_MENU_HOLDER) && defined(FFXI_MODS_COMM_MENU_INPUT)
	case MOD_SUB_COMM:
		*holder = FFXI_MODS_COMM_MENU_HOLDER;
		*input = FFXI_MODS_COMM_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_CONFIG_MENU_HOLDER) && \
	defined(FFXI_MODS_CONFIG_MENU_INPUT)
	case MOD_SUB_CONFIG:
		*holder = FFXI_MODS_CONFIG_MENU_HOLDER;
		*input = FFXI_MODS_CONFIG_MENU_INPUT;
		return 1;
#endif
#if defined(FFXI_MODS_MOG_MENU_HOLDER) && defined(FFXI_MODS_MOG_MENU_INPUT)
	case MOD_SUB_MOGHOUSE:
		*holder = FFXI_MODS_MOG_MENU_HOLDER;
		*input = FFXI_MODS_MOG_MENU_INPUT;
		return 1;
#endif
	default:
		(void)holder;
		(void)input;
		return 0;
	}
}

/* The main menu row that opens each sub-menu, and the sub-menu's window. */
static const struct {
	int page, row;
	char name[17];
} SUB_MENUS[MOD_SUB_COUNT] = {
	[MOD_SUB_STATUS] = { 0, 1, "menu    statcom2" },
	[MOD_SUB_MAGIC] = { 0, 3, "menu    mgcmenu " },
	[MOD_SUB_ABILITIES] = { 0, 5, "menu    abimenu " },
	[MOD_SUB_MISSIONS] = { 1, 1, "menu    missionm" },
	[MOD_SUB_MACROS] = { 1, 6, "menu    mcrmenu " },
	[MOD_SUB_COMM] = { 1, 9, "menu    commenu " },
	[MOD_SUB_CONFIG] = { 1, 7, "menu    configwi" },
	[MOD_SUB_MOGHOUSE] = { 0, 12, "menu    myroom  " },
};

int mods_sub_menu_driven(int menu)
{
#if defined(MENU_ROWS) && defined(FFXI_MODS_MENU_IS_OPEN)
	uint32_t holder, input;

	return menu >= 0 && menu < MOD_SUB_COUNT &&
	       sub_menu(menu, &holder, &input);
#else
	(void)menu;
	return 0;
#endif
}

/* The input of the handler at holder, or 0. */
static uint32_t sub_menu_input(uint32_t holder, uint32_t *h)
{
	uint32_t vt;

	*h = rd32(holder);
	vt = *h && xi_mapped(*h, 4) ? rd32(*h) : 0;
	return vt && xi_mapped(vt + 0x18, 4) ? rd32(vt + 0x18) : 0;
}

/* The handler at holder, when its window is open. */
static uint32_t sub_menu_ready(int menu, uint32_t holder, uint32_t *input)
{
#if defined(FFXI_MODS_MENU_IS_OPEN)
	static uint32_t names[MOD_SUB_COUNT];
	uint32_t h;

	*input = sub_menu_input(holder, &h);
	if (!*input)
		return 0;
	if (!names[menu])
		names[menu] = gheap_strdup(SUB_MENUS[menu].name);
	if (!names[menu] ||
	    !(guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &names[menu]) &
	      0xff))
		return 0;
	return h;
#else
	(void)menu;
	(void)holder;
	(void)input;
	return 0;
#endif
}

int mods_sub_menu_close(int menu)
{
#if defined(MENU_ROWS) && defined(FFXI_MODS_MENU_CLOSE) && \
	defined(FFXI_MODS_MENU_MGR)
	uint32_t holder, input, name;

	if (menu < 0 || menu >= MOD_SUB_COUNT ||
	    !sub_menu(menu, &holder, &input) ||
	    !sub_menu_ready(menu, holder, &input))
		return 0;
	name = gheap_strdup(SUB_MENUS[menu].name);
	if (!name)
		return 0;
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &name);
	gheap_free(name);
	return 1;
#else
	(void)menu;
	return 0;
#endif
}

int mods_config_advanced(void)
{
	uint32_t holder, input, h, now;

	if (!mods_sub_menu_driven(MOD_SUB_CONFIG) ||
	    !sub_menu(MOD_SUB_CONFIG, &holder, &input))
		return 0;
	now = sub_menu_input(holder, &h);
	return now && now != input;
}

/*
 * The sub-menu stays open under the row's screen, as when a player picks
 * the row, so closing that screen goes back to it as the game expects.
 * The row runs only when the sub-menu really opened: the main menu row
 * may refuse with a message instead.
 */
int mods_sub_menu_row(int menu, int row)
{
	uint32_t holder = 0, input = 0, h;
	uint32_t args[2] = { 5, (uint32_t)row }; /* event 5: confirm */

	if (menu < 0 || menu >= MOD_SUB_COUNT)
		return 0;
	/* row 12 is the map unless this is set, and in a Mog House */
	if (menu == MOD_SUB_MOGHOUSE)
		mods_map_mode(1);
	if (!mods_main_menu_row(SUB_MENUS[menu].page, SUB_MENUS[menu].row))
		return 0;
	if (row < 1 || !sub_menu(menu, &holder, &input))
		return 1;
	h = sub_menu_ready(menu, holder, &input);
	if (!h)
		return 1;
	guest_thiscall(input, h, 2, args);
	return 2;
}

/* The menu's open slot closes it again in these (2026-12-03 0x10141580). */
int mods_main_menu_ok(void)
{
#if defined(FFXI_MODS_EVENT_BUSY)
	enum { ENT_STATUS_NOW = 0x170 }; /* entity_t */
	uint32_t zero = 0, st;
	int32_t pi = xi_game_player_index();
	uint32_t e = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;

	if (guest_call(FFXI_MODS_EVENT_BUSY, 1, &zero) & 0xff)
		return 0;
	st = e ? xi_game_rd32(e + ENT_STATUS_NOW) : 0;
	return st != 2 && st != 3; /* dead */
#else
	return 0;
#endif
}

int mods_party_trusts_only(void)
{
#if defined(FFXI_MODS_PARTY_TRUSTS_ONLY)
	return guest_call(FFXI_MODS_PARTY_TRUSTS_ONLY, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

int mods_mog_house(int *own)
{
	*own = 0;
#if defined(FFXI_MODS_IN_MOG_HOUSE) && defined(FFXI_MODS_MOG_ZONE) && \
	defined(FFXI_MODS_OWN_MOG_HOUSE)
	if (!(guest_call(FFXI_MODS_IN_MOG_HOUSE, 0, NULL) & 0xff))
		return 0;
	*own = (guest_call(FFXI_MODS_MOG_ZONE, 0, NULL) & 0xff) &&
	       (guest_call(FFXI_MODS_OWN_MOG_HOUSE, 0, NULL) & 0xff);
	return 1;
#else
	return 0;
#endif
}

int mods_mog_house_open(void)
{
#if defined(FFXI_MODS_MOG_IS_OPEN) && defined(FFXI_MODS_HOUSE_CHAR)
	uint32_t c = rd32(FFXI_MODS_HOUSE_CHAR);

	/* what the Mog House menu's Open Mog House row asks */
	return c && (guest_call(FFXI_MODS_MOG_IS_OPEN, 1, &c) & 0xff);
#else
	return 0;
#endif
}

int mods_emote_list(void)
{
#if defined(FFXI_MODS_EMOTE_OPEN)
	uint32_t one = 1; /* what Communication > Emote List passes */

	guest_call(FFXI_MODS_EMOTE_OPEN, 1, &one);
	return 1;
#else
	/* Communication, which lists the emotes */
	return mods_main_menu_row(1, 9);
#endif
}

#if defined(FFXI_WRAP_CHAT_ADD)
/* thiscall (text, mode_block, ...): the mode is mode_block's first byte */
static void wrap_chat_add(Guest *g)
{
	static char line[1024];
	uint32_t text = rt_arg(g, 0), block = rt_arg(g, 1);
	unsigned int i = 0;

	if (text && block && xi_mapped(block, 1)) {
		while (i + 1 < sizeof(line) && xi_mapped(text + i, 1) &&
		       rd8(text + i))
			line[i] = (char)rd8(text + i), ++i;
		line[i] = 0;
		mods_chat_line(rd8(block), line);
	}
	RT_NEXT(chat_add, wrap_chat_add, g);
}
#endif

/*
 * Every handler passes on when its mod is off, so the order only matters
 * where another handler shares the site: gameui's window draw (early) and
 * the chat service's chat_add (normal).
 */
void mods_hooks_init(void)
{
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
	RT_WRAP(main_menu_open, RT_ORDER_NORMAL, wrap_main_menu_open);
#endif
#if defined(FFXI_WRAP_EQUIP_OPEN) && defined(FFXI_MODS_EQUIP_HOLDER)
	RT_WRAP(equip_open, RT_ORDER_NORMAL, wrap_equip_open);
#endif
#if defined(FFXI_WRAP_MAGIC_OPEN)
	RT_WRAP(magic_open, RT_ORDER_NORMAL, wrap_magic_open);
#endif
#if defined(FFXI_WRAP_MENU_OPEN)
	RT_WRAP(menu_open, RT_ORDER_NORMAL, wrap_menu_open);
#endif
#if defined(MACRO_BLOCK)
	RT_WRAP(macro_update, RT_ORDER_NORMAL, wrap_macro_update);
#endif
	gameui_add_test(hide_test);
#if defined(TARGET_ARROWS)
	RT_WRAP(menu_window_draw, RT_ORDER_FIRST, wrap_window_draw);
#endif
#if defined(FFXI_WRAP_TGT_ICONS_DRAW)
	RT_WRAP(tgt_icons_draw, RT_ORDER_NORMAL, wrap_tgt_icons_draw);
#endif
#if defined(FFXI_WRAP_CHAT_ADD)
	RT_WRAP(chat_add, RT_ORDER_LATE, wrap_chat_add);
#endif
#if defined(FFXI_WRAP_KEY_ACTION)
	RT_WRAP(key_action, RT_ORDER_NORMAL, layoutio_key_action);
#endif
#if defined(FFXI_WRAP_AUC_BID_RESULT) && defined(FFXI_WRAP_AUC_BID_SEND) && \
	defined(FFXI_MODS_AUC_BID_SHOW) && defined(FFXI_MODS_AUC_BID_HELD)
	RT_WRAP(auc_bid_result, RT_ORDER_NORMAL, aucbid_result);
	RT_WRAP(auc_bid_send, RT_ORDER_NORMAL, aucbid_send);
#endif
}

int mods_game_hooks(void)
{
#if defined(FFXI_WRAP_MENU_OPEN) && defined(MACRO_BLOCK) && \
	defined(FFXI_MODS_CMD_ACTION)
	return 1;
#else
	return 0;
#endif
}

int mods_cmd_action(int id)
{
#if defined(FFXI_MODS_CMD_ACTION)
	uint32_t arg = (uint32_t)id;

	guest_thiscall(FFXI_MODS_CMD_ACTION, 0, 1, &arg);
	return 1;
#else
	(void)id;
	return 0;
#endif
}

int mods_macro_now(int *book, int *set)
{
#if defined(FFXI_MODS_MACRO_CTL)
	uint32_t ctl = rd32(FFXI_MODS_MACRO_CTL), c = ctl ? rd32(ctl + 4) : 0;

	if (!c || !xi_mapped(c + 0x1dc0, 4))
		return 0;
	*set = (int)(rd32(c + 0x1db8) / 2);
	*book = (int)rd32(c + 0x1dc0);
	return *set >= 0 && *set < 10 && *book >= 0 && *book < 40;
#else
	(void)book;
	(void)set;
	return 0;
#endif
}

/* --- party picks and targets --------------------------------------------- */

#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
/* The party pick's cursor block (P) and its fields. */
enum {
	PICK_CALLBACK = 0x4, /* non-zero while a party pick is open */
	PICK_HI = 0x13, /* rows [lo, hi), int8; lo -1 allows the fellow */
	PICK_LO = 0x14,
	PICK_HI2 = 0x15, /* the same, at the alliance stage */
	PICK_LO2 = 0x16,
	PICK_STAGE = 0x1c,
};

static void pick_range(int *lo, int *hi)
{
	uint32_t p = FFXI_MODS_PARTY_PICK;
	int stage = rd32(p + PICK_STAGE) != 0;

	*hi = (int8_t)rd8(p + (stage ? PICK_HI2 : PICK_HI));
	*lo = (int8_t)rd8(p + (stage ? PICK_LO2 : PICK_LO));
}
#endif

int mods_party_pick(int *row, int *lo, int *hi)
{
#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
	if (!rd32(FFXI_MODS_PARTY_PICK + PICK_CALLBACK))
		return 0;
	*row = (int32_t)rd32(FFXI_MODS_PARTY_PICK);
	pick_range(lo, hi);
	return 1;
#else
	(void)row;
	(void)lo;
	(void)hi;
	return 0;
#endif
}

/* Event 5 confirms the party pick, 6 cancels it, as keys and pad do. */
static int pick_event(int event, int row)
{
#if defined(FFXI_MODS_PARTY_PICK) && defined(FFXI_MODS_PARTY_LIST)
	uint32_t h = rd32(FFXI_MODS_PARTY_LIST), vt = h ? rd32(h) : 0;
	uint32_t args[2];

	if (!vt || !xi_mapped(vt + 0x48, 4) ||
	    !rd32(FFXI_MODS_PARTY_PICK + PICK_CALLBACK))
		return 0;
	if (event == 5) {
		/* the game's own mouse path: move the cursor, then confirm */
		wr32(FFXI_MODS_PARTY_PICK, (uint32_t)row);
		args[0] = (uint32_t)row;
		args[1] = 1;
		guest_thiscall(rd32(vt + 0x48), h, 2, args);
	}
	args[0] = (uint32_t)event;
	args[1] = 0;
	guest_thiscall(rd32(vt + 0x18), h, 2, args);
	return 1;
#else
	(void)event;
	(void)row;
	return 0;
#endif
}

int mods_party_pick_row(int row)
{
	int r, lo, hi;

	if (!mods_party_pick(&r, &lo, &hi) || row < lo || row >= hi)
		return 0;
	return pick_event(5, row);
}

void mods_party_pick_cancel(void)
{
	pick_event(6, 0);
}

int mods_target_member(uint32_t index, int row)
{
	uint32_t t = xi_game_target_manager();
	int r;

	if (!t)
		return 0;
#if defined(FFXI_MODS_TGT_CONFIRM)
	/* a <st> pick: only the rows it allows, as F1-F6 check */
	if (rd32(t + 0xc4) && !rd8(t + 0x59)) {
		uint32_t allow = rd32(t + 0x60);
		uint32_t need = row == 0 ? 0x200 : row < 6 ? 4 : 8;
		uint32_t zero = 0;

		if (!(allow & need))
			return 0;
		r = xi_game_set_target_as(index, 0);
		if (r == 1)
			guest_thiscall(FFXI_MODS_TGT_CONFIRM, t, 1, &zero);
		return r == 1;
	}
#endif
	(void)row;
	r = xi_game_set_target_as(index, 0);
	return r >= 0;
}

double mods_game_seconds(void)
{
	return xi_game_vana_seconds();
}

/* --- equipment ----------------------------------------------------------- */

int mods_equip(int slot, int bag, int index)
{
#if defined(FFXI_MODS_EQUIP_HOLDER) && defined(FFXI_MODS_EQUIP)
	uint32_t h = rd32(FFXI_MODS_EQUIP_HOLDER), item = 0;
	uint32_t args[4];

	if (!h || slot < 0 || slot > 15 || bag < 0 || bag > 16 || index < 0 ||
	    index > 80)
		return 0;
	if (index) {
		item = xi_game_container_item((uint32_t)bag, (uint32_t)index);
		if (!item)
			return 0;
	}
	/*
	 * refuse_same stays 0, as in the game's own window: 1 also refuses
	 * another copy of the same item (2026-12-03 0x101340e7).
	 */
	args[0] = item;
	args[1] = (uint32_t)slot;
	args[2] = (uint32_t)bag;
	args[3] = 0;
	return guest_thiscall(FFXI_MODS_EQUIP, h, 4, args) & 0xff;
#else
	(void)slot;
	(void)bag;
	(void)index;
	return 0;
#endif
}

int mods_equip_open(void)
{
#if defined(FFXI_MODS_EQUIP_KEY) && defined(FFXI_WRAP_EQUIP_OPEN)
	/* it skips Monstrosity, then runs the opener (2026-12-03 0x101afec0) */
	guest_call(FFXI_MODS_EQUIP_KEY, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_equip_level(void)
{
#if defined(FFXI_MODS_EQUIP_LEVEL)
	return (int)(guest_call(FFXI_MODS_EQUIP_LEVEL, 0, NULL) & 0xff);
#else
	return 0;
#endif
}

uint32_t mods_equip_block(void)
{
#if defined(FFXI_MODS_EQUIP_BLOCK)
	return guest_call(FFXI_MODS_EQUIP_BLOCK, 0, NULL);
#else
	return 0;
#endif
}

int mods_wardrobe_open(int bag)
{
	if (bag < 11 || bag > 16)
		return 1;
#if defined(FFXI_MODS_WARDROBE_ACCESS)
	{
		uint32_t a = rd32(FFXI_MODS_WARDROBE_ACCESS);

		/*
		 * Equip refuses these bags without a message (2026-12-03
		 * 0x10133f7f).
		 */
		return a && xi_mapped(a + 0xb4, 4) &&
		       rd32(a + 0xb4) >> (bag - 9) & 1;
	}
#else
	return 0;
#endif
}

int mods_eqset_list_open(void)
{
#if defined(FFXI_MODS_MENU_IS_OPEN)
	static uint32_t name;

	if (!name)
		name = gheap_strdup("menu    mcres20 ");
	return name &&
	       guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &name) & 0xff;
#else
	return 0;
#endif
}

int mods_eqset_apply(int set)
{
#if defined(FFXI_MODS_EQSET_APPLY) && defined(FFXI_MODS_MENU_IS_OPEN)
	uint32_t args[2] = { (uint32_t)set, 1 };

	if (set < 0 || set >= 200 || mods_eqset_list_open())
		return 0;
	/* echo 1, as the game's set menu passes (2026-12-03 0x101a9850) */
	return guest_call(FFXI_MODS_EQSET_APPLY, 2, args) & 0xff;
#else
	(void)set;
	return 0;
#endif
}

/* The set's look as your own: Equip. Set row 8 (2026-12-03 0x101a9a1c). */
int mods_eqset_style(int set)
{
#if defined(FFXI_MODS_EQSET_STYLE) && defined(FFXI_MODS_MENU_IS_OPEN)
	uint32_t args[2] = { (uint32_t)set, 1 };

	if (set < 0 || set >= 200 || mods_eqset_list_open())
		return 0;
	return guest_call(FFXI_MODS_EQSET_STYLE, 2, args) & 0xff;
#else
	(void)set;
	return 0;
#endif
}

#if defined(FFXI_MODS_EQSET_OBJ) && defined(FFXI_MODS_EQSET_RECORD) && \
	defined(FFXI_MODS_EQSET_SAVE_CURRENT) &&                       \
	defined(FFXI_MODS_EQSET_PAGE_LOAD) &&                          \
	defined(FFXI_MODS_EQSET_PAGE_DEFAULTS) &&                      \
	defined(FFXI_MODS_EQSET_PAGE_SAVE) && defined(FFXI_MODS_MENU_IS_OPEN)
#define EQSET_SAVE 1
#endif

int mods_eqset_save(int set)
{
#if defined(EQSET_SAVE)
	uint32_t obj = rd32(FFXI_MODS_EQSET_OBJ), page, rec, idx;

	if (!obj || set < 0 || set >= 200 || mods_eqset_list_open())
		return 0;
	/*
	 * The game writes a set page from its cache, which holds 20 records
	 * in no fixed order. Load the page first so the cache is that page,
	 * and never while the game's set list is open: it keeps its own page
	 * there and writes it back when it closes.
	 */
	page = (uint32_t)set / 20;
	if (!(guest_thiscall(FFXI_MODS_EQSET_PAGE_LOAD, obj, 1, &page) & 0xff))
		guest_thiscall(FFXI_MODS_EQSET_PAGE_DEFAULTS, obj, 1, &page);
	idx = (uint32_t)set;
	rec = guest_thiscall(FFXI_MODS_EQSET_RECORD, obj, 1, &idx);
	if (!rec)
		return 0;
	guest_call(FFXI_MODS_EQSET_SAVE_CURRENT, 1, &rec);
	return guest_thiscall(FFXI_MODS_EQSET_PAGE_SAVE, obj, 1, &page) & 0xff;
#else
	(void)set;
	return 0;
#endif
}

/* --- search and the friend list ------------------------------------------ */

/* The game's input line, opened with text, as Tell on a result opens it. */
int mods_chat_open(const char *text)
{
#if defined(FFXI_MODS_INPUT_OPENER)
	uint32_t o = rd32(FFXI_MODS_INPUT_OPENER), vt, s;

	vt = o && xi_mapped(o, 4) ? rd32(o) : 0;
	if (!vt || !xi_mapped(vt + 0x24, 4))
		return 0;
	/* it copies the text: the game frees its own after the call */
	s = gheap_strdup(text);
	if (!s)
		return 0;
	guest_thiscall(rd32(vt + 0x24), o, 1, &s);
	gheap_free(s);
	return 1;
#else
	(void)text;
	return 0;
#endif
}

/* zone_info: the zone at +0x3c400, your character's id at +0x3c440 */
uint32_t mods_own_id(void)
{
#if defined(FFXI_MODS_ZONE_INFO)
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO);

	return z && xi_mapped(z + 0x3c440, 4) ? rd32(z + 0x3c440) : 0;
#else
	return 0;
#endif
}

#if defined(SEARCH)
static void close_window(const char *name)
{
	uint32_t n = gheap_strdup(name);

	if (!n)
		return;
	guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &n);
	gheap_free(n);
}

/* The results window; open while a search runs and after. */
static int results_open(void)
{
	uint32_t h = rd32(FFXI_MODS_SEARCH_HOLDER);

	return h && xi_mapped(h + 8, 4) && rd32(h + 8);
}
#endif

int mods_search_ready(void)
{
#if defined(SEARCH)
	return 1;
#else
	return 0;
#endif
}

/* The game's search state: 4 is idle (2026-12-03 0x1020bb20). */
int mods_search_busy(void)
{
#if defined(SEARCH)
	return rd16(FFXI_MODS_SEARCH_STATE) != 4;
#else
	return 0;
#endif
}

int mods_search_window(void)
{
#if defined(SEARCH)
	return results_open();
#else
	return 0;
#endif
}

/*
 * The /search command does nothing while the results window is open, and
 * closing it also closes the result's option windows (2026-12-03
 * 0x1020d720).
 */
void mods_search_close(void)
{
#if defined(SEARCH)
	if (results_open())
		close_window("menu    scresult");
#endif
}

void mods_search_hide(int on)
{
	g_search_hide = on;
}

/* The result store's entries (2026-12-03 0x1020c340). */
enum {
	SR_COUNT = 0x8, /* entries, with group headers */
	SR_TOTAL = 0xc, /* people found, more than kept when cut */
	SR_ENTRIES = 0x20,
	SE_SIZE = 0x4c,
	SE_KIND = 0x0, /* 0 a person, else a group header */
	SE_RECORD = 0x4,
	SE_NAME = 0x8,
	SE_ID = 0x1c,
	SE_ZONE = 0x2c,
	SE_FLAGS = 0x34,
	SE_RANKS = 0x3c, /* a Link List's: the rank in each of 3 groups */
	SE_GROUPS = 0x40,
};

int mods_search_results(struct mod_search_row *out, int cap, int *total,
			int *cut)
{
#if defined(SEARCH)
	uint32_t s = rd32(FFXI_MODS_SEARCH_STORE), ents, n, e;
	int k = 0;

	*total = 0;
	*cut = 0;
	if (!s || !xi_mapped(s, SR_ENTRIES + 4))
		return 0;
	n = rd32(s + SR_COUNT);
	ents = rd32(s + SR_ENTRIES);
	if (!ents || n > 4096)
		return 0;
	/* the window's note, "The list of people found has been truncated." */
	*cut = n + rd32(FFXI_MODS_SEARCH_SHOWN) - 1 < rd32(s + SR_TOTAL);
	for (uint32_t i = 0; i < n && k < cap; ++i) {
		struct mod_search_row *r = &out[k];

		e = ents + i * SE_SIZE;
		if (!xi_mapped(e, SE_SIZE) || rd32(e + SE_KIND))
			continue;
		for (int c = 0; c < 16; ++c)
			r->name[c] = (char)rd8(e + SE_NAME + (uint32_t)c);
		r->name[16] = 0;
		r->id = rd32(e + SE_ID);
		r->zone = rd16(e + SE_ZONE);
		r->flags = rd32(e + SE_FLAGS);
		xi_game_rd(e + SE_RECORD, r->record, sizeof(r->record));
		++k;
	}
	*total = k;
	return k;
#else
	(void)out;
	(void)cap;
	*total = 0;
	*cut = 0;
	return 0;
#endif
}

/* Send Message on a result: the message window, to that person. */
int mods_search_message(const struct mod_search_row *r)
{
#if defined(FFXI_MODS_POL_MSG) && defined(FFXI_MODS_SEND_MESSAGE)
	static uint32_t rec;
	uint32_t m = rd32(FFXI_MODS_POL_MSG), args[2];

	if (!m)
		return 0;
	/* ours, not the store's: the next search reuses the store */
	if (!rec)
		rec = gheap_alloc(sizeof(r->record), 1);
	if (!rec)
		return 0;
	xi_game_wr(rec, r->record, sizeof(r->record));
	args[0] = rec;
	args[1] = 0;
	guest_thiscall(FFXI_MODS_SEND_MESSAGE, m, 2, args);
	return 1;
#else
	(void)r;
	return 0;
#endif
}

/* Search > Edit comment: the comment's category, then its lines. */
int mods_search_comment(void)
{
#if defined(FFXI_MODS_COMMENT_HOLDER) && defined(FFXI_MODS_COMMENT_OPEN)
	uint32_t h = rd32(FFXI_MODS_COMMENT_HOLDER), zero = 0;

	if (!h)
		return 0;
	guest_thiscall(FFXI_MODS_COMMENT_OPEN, h, 1, &zero);
	return 1;
#else
	return 0;
#endif
}

/*
 * The friend list (2026-12-03 0x101ec7a0, which builds the game's window).
 * A friend is 0x100 bytes; the manager keeps them in list order.
 */
enum {
	FM_SORTED = 0x830, /* s16 count, then s16 slots */
	FM_SLOTS = 0x832,
	FM_FRIENDS = 0xa90,
	FM_WORLD = 0x130, /* u16, your world */
	FR_ID = 0x0, /* u64 */
	FR_FLAGS = 0x8,
	FR_VALID = 0x98, /* bit 0 */
	FR_WORLD = 0x9c, /* bits 13-18: the world's byte the calls take */
	FR_HANDLE = 0xa0, /* the PlayOnline handle, 16 bytes */
	FR_CHAR = 0xb0, /* bit 0: the character's name follows */
	FR_CHAR_NAME = 0xb4,
	FR_ZONE = 0xd8, /* u16 */
	FR_PENDING = 0xf8, /* byte */
	FR_MAIL = 0xfc, /* bit 1: has messages; bit 0: in a world */
};

int mods_friends_ready(void)
{
#if defined(FRIENDS)
	return 1;
#else
	return 0;
#endif
}

#if defined(FRIENDS)
/*
 * A friend in FFXI who shares the character: its record holds the name
 * and zone. The world's slot is (flags >> 17) & 7 (2026-12-03 0x100e7a40,
 * 0x100e7aa0, 0x100e7b30).
 */
static int shares_char(uint32_t f, uint32_t mgr)
{
	uint32_t lo = rd32(f + FR_FLAGS), w = (lo >> 17 & 7) * 16;

	if (!(lo >> 16 & 1) || rd16(f + w + 0x1a) != 1)
		return 0;
	return rd32(f + FR_MAIL) & 1 &&
	       rd8(f + w + 0x1e) == rd16(mgr + FM_WORLD);
}

static void copy16(char *out, uint32_t a)
{
	for (int c = 0; c < 16; ++c)
		out[c] = (char)rd8(a + (uint32_t)c);
	out[16] = 0;
}
#endif

int mods_friends(struct mod_friend *out, int cap)
{
#if defined(FRIENDS)
	uint32_t mgr = rd32(FFXI_MODS_FRIEND_MGR), f, lo;
	int n, k = 0, st;

	if (!mgr || !xi_mapped(mgr + FM_SLOTS, 0x200))
		return 0;
	n = (int16_t)rd16(mgr + FM_SORTED);
	for (int i = 0; i < n && i < 256 && k < cap; ++i) {
		struct mod_friend *r = &out[k];
		int slot = (int16_t)rd16(mgr + FM_SLOTS + 2 * (uint32_t)i);

		f = mgr + FM_FRIENDS + (uint32_t)slot * 0x100;
		if (slot < 0 || !xi_mapped(f, 0x100) ||
		    !(rd8(f + FR_VALID) & 1))
			continue;
		lo = rd32(f + FR_FLAGS);
		st = lo >> 13 & 7;
		/* the window's groups: pending, no FFXI, away, on, off */
		if (rd8(f + FR_PENDING) || lo & 0x10000000)
			r->state = MOD_FRIEND_OFFLINE;
		else if ((lo & 0xe000) == 0x8000)
			r->state = MOD_FRIEND_AWAY;
		else if (st >= 1 && st <= 3)
			r->state = MOD_FRIEND_ONLINE;
		else
			r->state = MOD_FRIEND_OFFLINE;
		copy16(r->handle, f + FR_HANDLE);
		r->name[0] = 0;
		r->zone = -1;
		r->tell = r->state == MOD_FRIEND_ONLINE && shares_char(f, mgr);
		if (r->tell && rd8(f + FR_CHAR) & 1) {
			copy16(r->name, f + FR_CHAR_NAME);
			r->zone = rd16(f + FR_ZONE);
		}
		if (!r->name[0])
			r->tell = 0;
		r->id[0] = rd32(f + FR_ID);
		r->id[1] = rd32(f + FR_ID + 4);
		r->world = (uint8_t)(rd32(f + FR_WORLD) >> 13 & 0x3f);
		r->mail = (rd32(f + FR_MAIL) & 2) != 0;
		r->no_send = (lo & 0x10000000) != 0;
		++k;
	}
	return k;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

/* The game's "no messages" line, when the message list does not open. */
static void no_messages(void)
{
#if defined(FFXI_MODS_UI_MSG_HOLDER) && defined(FFXI_MODS_UI_MSG)
	uint32_t h = rd32(FFXI_MODS_UI_MSG_HOLDER), id = 0x7a;

	if (h)
		guest_thiscall(FFXI_MODS_UI_MSG, h, 1, &id);
#endif
}

int mods_friend_send(const struct mod_friend *f)
{
#if defined(FFXI_MODS_POL_MSG) && defined(FFXI_MODS_SEND_TO_FRIEND)
	uint32_t m = rd32(FFXI_MODS_POL_MSG);
	uint32_t args[3] = { f->id[0], f->id[1], f->world };

	if (!m)
		return 0;
	guest_thiscall(FFXI_MODS_SEND_TO_FRIEND, m, 3, args);
	return 1;
#else
	(void)f;
	return 0;
#endif
}

int mods_friend_messages(const struct mod_friend *f)
{
#if defined(FFXI_MODS_POL_MSG_LIST) && defined(FFXI_MODS_MESSAGE_LIST)
	uint32_t m = rd32(FFXI_MODS_POL_MSG_LIST);
	uint32_t args[3] = { 0, 0, 0 };

	if (!m)
		return 0;
	if (f) {
		args[0] = f->id[0];
		args[1] = f->id[1];
		args[2] = f->world;
	}
	if (!(guest_thiscall(FFXI_MODS_MESSAGE_LIST, m, 3, args) & 0xff))
		no_messages();
	return 1;
#else
	(void)f;
	return 0;
#endif
}

/* olstat's rows give the status 0, 1 or 4 (2026-12-03 0x101ed3e0). */
int mods_online_status(void)
{
#if defined(FFXI_MODS_POL_STATUS)
	uint32_t p = rd32(FFXI_MODS_POL_STATUS), s;

	if (!p || !xi_mapped(p + 0xc, 4))
		return -1;
	s = rd32(p + 0xc);
	return s == 0 ? 0 : s == 1 ? 1 : s == 4 ? 2 : -1;
#else
	return -1;
#endif
}

int mods_set_online_status(int s)
{
#if defined(FFXI_MODS_POL_STATUS) && defined(FFXI_MODS_POL_STATUS_SET) && \
	defined(FFXI_MODS_POL_AWAY_NOTE)
	static const uint32_t VALUES[3] = { 0, 1, 4 };
	uint32_t v, args[2];

	if (s < 0 || s > 2 || !rd32(FFXI_MODS_POL_STATUS))
		return 0;
	v = VALUES[s];
	guest_call(FFXI_MODS_POL_STATUS_SET, 1, &v);
	args[0] = 1;
	args[1] = v == 1;
	guest_call(FFXI_MODS_POL_AWAY_NOTE, 2, args);
	return 1;
#else
	(void)s;
	return 0;
#endif
}

int mods_take_friends(void)
{
#if defined(FRIENDS)
	int r = g_friends_open;

	g_friends_open = 0;
	return r;
#else
	return 0;
#endif
}

/* --- messaging ----------------------------------------------------------- */

int mods_game_string(int cat, int idx, char *out, int cap)
{
#if defined(FFXI_MODS_GET_STRING)
	uint32_t args[2] = { (uint32_t)cat, (uint32_t)idx }, s;
	int n = 0;

	if (cap <= 0)
		return 0;
	s = guest_call(FFXI_MODS_GET_STRING, 2, args);
	for (; s && n + 1 < cap && xi_mapped(s + (uint32_t)n, 1); ++n) {
		out[n] = (char)rd8(s + (uint32_t)n);
		if (!out[n])
			break;
	}
	out[n] = 0;
	return n > 0;
#else
	(void)cat;
	(void)idx;
	if (cap > 0)
		out[0] = 0;
	return 0;
#endif
}

#if defined(INVITE)
/* prtyjoin's handler keeps the inviter's name (2026-12-03 0x10205160) */
enum { INVITE_NAME = 0x14 };

static uint32_t invite_handler(void)
{
	static uint32_t name;
	uint32_t h = rd32(FFXI_MODS_INVITE_HOLDER);

	if (!name)
		name = gheap_strdup("menu    prtyjoin");
	if (!h || !name ||
	    !(guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &name) & 0xff))
		return 0;
	return h;
}
#endif

int mods_party_invite(char *name, int name_cap, char *text, int text_cap)
{
#if defined(INVITE)
	uint32_t h = invite_handler();
	int idx = 1;

	name[0] = 0;
	text[0] = 0;
	if (!h || name_cap < 17)
		return 0;
	for (int c = 0; c < 16; ++c)
		name[c] = (char)rd8(h + INVITE_NAME + (uint32_t)c);
	name[16] = 0;
#if defined(FFXI_MODS_INVITE_KIND)
	/* the window's line picks one of two strings (0x10207a60) */
	idx = rd8(FFXI_MODS_INVITE_KIND) ? 0 : 1;
#endif
	mods_game_string(0xa, idx, text, text_cap);
	return 1;
#else
	(void)name_cap;
	(void)text_cap;
	name[0] = 0;
	text[0] = 0;
	return 0;
#endif
}

/* Row 1 accepts, row 2 declines; either closes the window. */
int mods_party_invite_answer(int yes)
{
#if defined(INVITE)
	uint32_t h = invite_handler(), args[2] = { 5, yes ? 1u : 2u };

	if (!h)
		return 0;
	guest_thiscall(FFXI_MODS_INVITE_INPUT, h, 2, args);
	return 1;
#else
	(void)yes;
	return 0;
#endif
}

/*
 * The blacklist, in zone_info (2026-12-03 0x100e0d60, 0x100e0de0): a
 * state byte (1 loaded), then a chain of 0x1c-byte entries from a head
 * index. An entry holds the next index and, after an id, the name.
 */
enum {
	BL_STATE = 0x1a698,
	BL_HEAD = 0x1a6a0,
	BL_ENTRIES = 0x1a6a4,
	BE_SIZE = 0x1c,
	BE_NEXT = 0x0,
	BE_USED = 0x4, /* 0xffff: none */
	BE_NAME = 0xc,
	BL_MAX = 300, /* the game's window has this many rows */
};

int mods_blacklist(struct mod_name *out, int cap)
{
#if defined(FFXI_MODS_ZONE_INFO)
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO), e;
	uint16_t idx;
	int n = 0, st;

	if (!z || !xi_mapped(z + BL_STATE, BL_ENTRIES - BL_STATE))
		return -1;
	st = rd8(z + BL_STATE);
	if (st != 1 && st != 2) {
#if defined(FFXI_MODS_BLACKLIST_LOAD)
		/* it asks once a minute at most */
		guest_call(FFXI_MODS_BLACKLIST_LOAD, 0, NULL);
#endif
		return -1;
	}
	idx = rd16(z + BL_HEAD);
	for (int k = 0; idx != 0xffff && k < BL_MAX && n < cap; ++k) {
		e = z + BL_ENTRIES + (uint32_t)idx * BE_SIZE;
		if (!xi_mapped(e, BE_SIZE) || rd16(e + BE_USED) == 0xffff)
			break;
		for (int c = 0; c < 16; ++c)
			out[n].name[c] = (char)rd8(e + BE_NAME + (uint32_t)c);
		out[n].name[16] = 0;
		if (out[n].name[0])
			++n;
		idx = rd16(e + BE_NEXT);
	}
	return n;
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

/*
 * Warn, Thumbs Up, Mute and Unmute send a name with the action. The game
 * passes " " as the note (2026-12-03 0x1013a440, 0x1020e470).
 */
int mods_assist(const char *name, int act)
{
#if defined(FFXI_MODS_ASSIST_ACT)
	static uint32_t note;
	uint32_t args[4], s;

	if (act < MOD_ASSIST_THUMBS_UP || act > MOD_ASSIST_UNMUTE || !name[0])
		return 0;
	if (!note)
		note = gheap_strdup(" ");
	s = gheap_strdup(name);
	if (!note || !s)
		return 0;
	args[0] = s;
	args[1] = (uint32_t)act;
	args[2] = 0;
	args[3] = note;
	s = guest_call(FFXI_MODS_ASSIST_ACT, 4, args) & 0xff;
	gheap_free(args[0]);
	return (int)s;
#else
	(void)name;
	(void)act;
	return 0;
#endif
}

/* --- config -------------------------------------------------------------- */

#if defined(FFXI_MODERN_CONFIG_GET) && defined(FFXI_MODERN_CONFIG_SET)
#define CONFIG
#endif

int mods_config_get(int id)
{
#if defined(CONFIG)
	uint32_t a = (uint32_t)id;

	return (int32_t)guest_call(FFXI_MODERN_CONFIG_GET, 1, &a);
#else
	(void)id;
	return -1;
#endif
}

void mods_config_set(int id, int v)
{
#if defined(CONFIG)
	guest_call(FFXI_MODERN_CONFIG_SET, 2,
		   (uint32_t[]){ (uint32_t)id, (uint32_t)v });
#else
	(void)id;
	(void)v;
#endif
}

/* Before the world the values are defaults; host/modern.c waits the same. */
int mods_config_ready(void)
{
#if defined(CONFIG)
	int v = mods_config_get(60);

	return v >= 25 && v <= 51;
#else
	return 0;
#endif
}

/* n: 1 the font colours, 2 the log windows' messages. */
void mods_config_reset(int n)
{
#if defined(FFXI_MODS_CONFIG_RESET)
	uint32_t a = (uint32_t)n;

	guest_call(FFXI_MODS_CONFIG_RESET, 1, &a);
#else
	(void)n;
#endif
}

/* Character Information: player flag 0, not a Config id. */
int mods_char_info(void)
{
#if defined(FFXI_MODS_PLAYER_FLAG) && defined(FFXI_MODS_POL_AWAY_NOTE)
	uint32_t a = 0;

	return (int)(guest_call(FFXI_MODS_PLAYER_FLAG, 1, &a) & 0xff);
#else
	return -1;
#endif
}

/* Sends it to the server, which sets the flag when it answers. */
void mods_char_info_set(int hide)
{
#if defined(FFXI_MODS_PLAYER_FLAG) && defined(FFXI_MODS_POL_AWAY_NOTE)
	uint32_t sent = guest_call(FFXI_MODS_POL_AWAY_NOTE, 2,
				   (uint32_t[]){ 0, (uint32_t)(hide != 0) });

	/* the flag changes only when the server answers */
	fprintf(stderr, "[mods] character information %s: %s\n",
		hide ? "hide" : "show", sent & 0xff ? "sent" : "not sent");
#else
	(void)hide;
#endif
}

#if defined(CONFIG) && defined(FFXI_MODS_STYLE_LOCK) && \
	defined(FFXI_MODS_STYLE_LOCK_WAIT) &&           \
	defined(FFXI_MODS_STYLE_LOCK_BUSY)
#define STYLE_LOCK
#endif

/* The page greys Style lock during an event and for 9 s after a change. */
int mods_style_lock_ok(void)
{
#if defined(STYLE_LOCK)
	return !(guest_call(FFXI_MODS_STYLE_LOCK_BUSY, 0, NULL) & 0xff) &&
	       (guest_call(FFXI_MODS_STYLE_LOCK_WAIT, 0, NULL) & 0xff);
#else
	return 0;
#endif
}

/* As its page does (2026-12-03 0x1019d0cc): the server answers with 191. */
void mods_style_lock(int fix)
{
#if defined(STYLE_LOCK)
	int old = mods_config_get(191);
	uint32_t mode = fix ? (old != 1 ? 4u : 1u) : 0u;

	mods_config_set(191, fix != 0);
	guest_call(FFXI_MODS_STYLE_LOCK, 3, (uint32_t[]){ mode, 0, 0 });
#else
	(void)fix;
#endif
}

/* Also arms the idle timer, which config id 65 alone does not. 0: off. */
void mods_auto_disconnect(int seconds)
{
#if defined(FFXI_MODS_AUTO_DISCONNECT)
	uint32_t a = (uint32_t)seconds;

	guest_call(FFXI_MODS_AUTO_DISCONNECT, 1, &a);
#else
	(void)seconds;
#endif
}

/* Misc. 4 greys the compact software keyboard while this is set. */
int mods_compact_keyboard_ok(void)
{
#if defined(FFXI_MODS_KEYBOARD_HOLDER)
	uint32_t h = rd32(FFXI_MODS_KEYBOARD_HOLDER);

	return !h || !xi_mapped(h + 8, 4) || !rd32(h + 8);
#else
	return 1;
#endif
}

/* --- items --------------------------------------------------------------- */

/*
 * The packets the game's item windows send. The server answers with the
 * bags' new contents. 0x52 lets the server pick the slot, as the storage
 * windows do (2026-12-03 0x101dd040).
 */
int mods_item_move(int from_bag, int from_index, int to_bag, int count)
{
#if defined(FFXI_MODS_ITEM_MOVE)
	return (int)(guest_call(FFXI_MODS_ITEM_MOVE, 5,
				(uint32_t[]){ (uint32_t)from_bag,
					      (uint32_t)from_index,
					      (uint32_t)to_bag, 0x52,
					      (uint32_t)count }) &
		     0xff);
#else
	(void)from_bag;
	(void)from_index;
	(void)to_bag;
	(void)count;
	return 0;
#endif
}

/* As Drop's yes does (0x101f46c0). Most items go to the Recycle Bin. */
int mods_item_drop(int bag, int index, int count)
{
#if defined(FFXI_MODS_ITEM_DROP)
	return (int)(guest_call(FFXI_MODS_ITEM_DROP, 3,
				(uint32_t[]){ (uint32_t)bag, (uint32_t)index,
					      (uint32_t)count }) &
		     0xff);
#else
	(void)bag;
	(void)index;
	(void)count;
	return 0;
#endif
}

int mods_items_native(void)
{
#if defined(FFXI_MODS_ITEM_MOVE) && defined(FFXI_MODS_ITEM_DROP) && \
	defined(FFXI_MODS_ITEM_SORT)
	return 1;
#else
	return 0;
#endif
}

/* Auto-sort: the server sorts the bag (0x101f4e50). */
int mods_item_sort(int bag)
{
#if defined(FFXI_MODS_ITEM_SORT)
	uint32_t a = (uint32_t)bag;

	return (int)(guest_call(FFXI_MODS_ITEM_SORT, 1, &a) & 0xff);
#else
	(void)bag;
	return 0;
#endif
}

/*
 * The magic and ability lists (2026-12-03). The checks are the ones the
 * game's lists grey a row by and refuse a confirm with (spell 0x1022e640,
 * ability 0x10226280, mount 0x10228490): 0 means it can be used now.
 */
int mods_spell_check(int spell)
{
#if defined(FFXI_MODS_SPELL_CHECK)
	uint32_t a = (uint32_t)spell;

	return (int)guest_call(FFXI_MODS_SPELL_CHECK, 1, &a);
#else
	(void)spell;
	return -1;
#endif
}

int mods_ability_check(int id, int list)
{
#if defined(FFXI_MODS_ABILITY_CHECK)
	uint32_t a[2] = { (uint32_t)id, (uint32_t)list };

	return (int)guest_call(FFXI_MODS_ABILITY_CHECK, 2, a);
#else
	(void)id;
	(void)list;
	return -1;
#endif
}

int mods_mount_check(int mount)
{
#if defined(FFXI_MODS_MOUNT_CHECK)
	uint32_t a = (uint32_t)mount;

	return (int)guest_call(FFXI_MODS_MOUNT_CHECK, 1, &a);
#else
	(void)mount;
	return -1;
#endif
}

#if defined(FFXI_MODS_SPELL_ORDER) || defined(FFXI_MODS_ABILITY_ORDER) || \
	defined(FFXI_MODS_MOUNT_ORDER)
/* An order the game keeps: n ids at `at` in the object at holder. */
static int read_order(uint32_t holder, uint32_t at, uint32_t count_at, int most,
		      uint16_t *out, int cap)
{
	uint32_t o = rd32(holder);
	int n;

	if (!o || !xi_mapped(o, at + (uint32_t)most * 2) ||
	    (count_at && !xi_mapped(o + count_at, 4)))
		return -1;
	n = count_at ? (int)rd32(o + count_at) : most;
	if (n < 0 || n > most)
		return -1;
	n = n < cap ? n : cap;
	for (int i = 0; i < n; ++i)
		out[i] = rd16(o + at + (uint32_t)i * 2);
	return n;
}
#endif

/*
 * The magic list's order (0x1022d740): spell ids, in the player's own
 * order after a Manual Sort. Synced with the known spells when the game's
 * list opens, so it can lack the newest.
 */
int mods_spell_order(uint16_t *out, int cap)
{
#if defined(FFXI_MODS_SPELL_ORDER)
	return read_order(FFXI_MODS_SPELL_ORDER, 0x80, 0x880, 0x400, out, cap);
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

/* The ability list's (0x102253a0), the same way. */
int mods_ability_order(uint16_t *out, int cap)
{
#if defined(FFXI_MODS_ABILITY_ORDER)
	return read_order(FFXI_MODS_ABILITY_ORDER, 0x160, 0x1760, 0xb00, out,
			  cap);
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

/* The mount list's: 64 mount ids (0x10227d10). */
int mods_mount_order(uint16_t *out, int cap)
{
#if defined(FFXI_MODS_MOUNT_ORDER)
	return read_order(FFXI_MODS_MOUNT_ORDER, 0, 0, 64, out, cap);
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

/* The mounts you have, a bit each (0x100e6400). Returns 0 if unknown. */
int mods_mounts_known(uint64_t *bits)
{
#if defined(FFXI_MODS_ZONE_INFO) && defined(FFXI_MODS_MOUNT_ORDER)
	uint32_t z = rd32(FFXI_MODS_ZONE_INFO);

	*bits = 0;
	if (!z || !xi_mapped(z + 0x2cf4b, 9) || !rd8(z + 0x2cf53))
		return 0;
	for (int i = 0; i < 8; ++i)
		*bits |= (uint64_t)rd8(z + 0x2cf4b + (uint32_t)i) << (8 * i);
	return 1;
#else
	*bits = 0;
	return 0;
#endif
}

/* mgcsortw's Auto-sort after its yes (0x1022e950): one type, by default. */
int mods_spell_autosort(int type)
{
#if defined(FFXI_MODS_SPELL_ORDER) && defined(FFXI_MODS_SPELL_AUTOSORT)
	uint32_t o = rd32(FFXI_MODS_SPELL_ORDER);
	uint32_t a[2] = { (uint32_t)type, 0 };

	if (!o)
		return 0;
	guest_thiscall(FFXI_MODS_SPELL_AUTOSORT, o, 2, a);
	return 1;
#else
	(void)type;
	return 0;
#endif
}

/*
 * blusortw's Blue Magic row (0x101e06e0): the game's set window, or its
 * message when neither job is Blue Mage.
 */
int mods_blue_magic_set(void)
{
#if defined(FFXI_MODS_BLUE_SET_HOLDER) && defined(FFXI_MODS_BLUE_SET_OPEN)
	uint32_t h = rd32(FFXI_MODS_BLUE_SET_HOLDER);

	if (!h)
		return 0;
	guest_thiscall(FFXI_MODS_BLUE_SET_OPEN, h, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_lists_native(void)
{
#if defined(FFXI_MODS_SPELL_CHECK) && defined(FFXI_MODS_ABILITY_CHECK) && \
	defined(FFXI_MODS_MOUNT_CHECK)
	return 1;
#else
	return 0;
#endif
}

/*
 * Currencies and Currencies 2 (evitem in modes 1 and 2, 0x1022bd30). The
 * window asks the server (packets 0x10f, 0x115) and reads each row from
 * the answer (0x113, 0x118) with the game's decoder. Its rows are a table
 * of { field, label, help }, labels in string table 0xc.
 */
#if defined(FFXI_MODS_CURRENCY_ASK) && defined(FFXI_MODS_CURRENCY2_ASK) && \
	defined(FFXI_MODS_CURRENCY_READ) &&                                \
	defined(FFXI_MODS_CURRENCY2_READ) &&                               \
	defined(FFXI_MODS_CURRENCY_ROWS) &&                                \
	defined(FFXI_MODS_CURRENCY2_ROWS) && defined(FFXI_MODS_CURRENCY2_END)
#define CURRENCY 1

/* The second table follows the first. */
static int currency_table(int two, uint32_t *rows)
{
	*rows = two ? FFXI_MODS_CURRENCY2_ROWS : FFXI_MODS_CURRENCY_ROWS;
	return (int)(((two ? FFXI_MODS_CURRENCY2_END :
			     FFXI_MODS_CURRENCY2_ROWS) -
		      *rows) /
		     8);
}
#endif

int mods_currency_ask(int two)
{
#if defined(CURRENCY)
	guest_call(two ? FFXI_MODS_CURRENCY2_ASK : FFXI_MODS_CURRENCY_ASK, 0,
		   NULL);
	return 1;
#else
	(void)two;
	return 0;
#endif
}

int mods_currency_read(int two, const uint8_t *pkt, size_t n,
		       struct mod_currency *out, int cap)
{
#if defined(CURRENCY)
	static uint32_t buf;
	uint8_t copy[0x200] = { 0 };
	uint32_t rows, args[3];
	int count = currency_table(two, &rows), i;
	const uint32_t zero[2] = { 0, 0 };

	if (n > sizeof(copy))
		n = sizeof(copy);
	/* the packet, then the row the decoder writes */
	if (!buf)
		buf = gheap_alloc(sizeof(copy) + 8, 1);
	if (!buf || !n)
		return 0;
	memcpy(copy, pkt, n);
	xi_game_wr(buf, copy, sizeof(copy));
	for (i = 0; i < count && i < cap; ++i) {
		xi_game_wr(buf + sizeof(copy), zero, sizeof(zero));
		args[0] = (uint32_t)i;
		args[1] = buf + sizeof(copy);
		args[2] = buf;
		guest_call(two ? FFXI_MODS_CURRENCY2_READ :
				 FFXI_MODS_CURRENCY_READ,
			   3, args);
		out[i].label = rd16(rows + (uint32_t)i * 8 + 4);
		out[i].help = rd16(rows + (uint32_t)i * 8 + 6);
		out[i].value = rd32(buf + sizeof(copy));
	}
	return i;
#else
	(void)two;
	(void)pkt;
	(void)n;
	(void)out;
	(void)cap;
	return 0;
#endif
}

#if defined(FFXI_MODS_MONSTER_ON) && defined(FFXI_MODS_MONSTER_RANK) &&    \
	defined(FFXI_MODS_PRESTIGE) && defined(FFXI_MODS_MONSTER_RANKS) && \
	defined(FFXI_MODS_ZONE_INFO)
#define MONSTROSITY
#endif

/* As the profile window reads it, from 0x10149303 on. */
int mods_monstrosity(struct mod_monstrosity *out)
{
#ifdef MONSTROSITY
	uint32_t zi = rd32(FFXI_MODS_ZONE_INFO);
	uint32_t r = (rd32(FFXI_MODS_MONSTER_RANK) >> 2) & 3;
	uint32_t s = r <= 2 ? rd32(FFXI_MODS_MONSTER_RANKS + 4 * r) : 0;
	size_t i = 0;

	memset(out, 0, sizeof(*out));
	if (!rd8(FFXI_MODS_MONSTER_ON))
		return 0;
	out->prestige = rd16(FFXI_MODS_PRESTIGE);
	/* the zone object holds the Mastery Rank */
	out->mastery = zi ? rd8(zi + 0x40e9c) : 0;
	for (; s && i + 1 < sizeof(out->rank) && rd8(s + (uint32_t)i); ++i)
		out->rank[i] = (char)rd8(s + (uint32_t)i);
	out->rank[i] = 0;
	return 1;
#else
	(void)out;
	return 0;
#endif
}

/* As mp_stat reads it (0x10145d20). */
int mods_monster_tier(int rank, char *name, int cap, int *points)
{
#if defined(FFXI_MODS_MONSTER_RANK) && defined(FFXI_MODS_MONSTER_TIERS) && \
	defined(FFXI_MODS_MONSTER_TIER_POINTS)
	uint32_t s = 0;
	int i = 0;

	if (rank < 0)
		rank = (int)(rd32(FFXI_MODS_MONSTER_RANK) & 3);
	/* the table has three names; outside Monstrosity the rank is junk */
	if (rank < 3)
		s = rd32(FFXI_MODS_MONSTER_TIERS + 4 * (uint32_t)rank);
	for (; s && i + 1 < cap && rd8(s + (uint32_t)i); ++i)
		name[i] = (char)rd8(s + (uint32_t)i);
	if (cap)
		name[i] = 0;
	*points = rd16(FFXI_MODS_MONSTER_TIER_POINTS);
	return i > 0;
#else
	if (cap)
		name[0] = 0;
	*points = 0;
	return 0;
#endif
}

/* --- party --------------------------------------------------------------- */

#if defined(FFXI_MODS_ALLIANCE) && defined(FFXI_MODS_ZONE_INFO)
#define PARTY_MENU 1
#endif

/* Which window the Party row opens (2026-12-03 0x10202df0). */
int mods_party_menu(struct mod_party *out)
{
#if defined(PARTY_MENU)
	uint32_t me = mods_own_id();

	out->alliance = rd32(FFXI_MODS_ALLIANCE);
	out->leader = rd32(FFXI_MODS_ALLIANCE + 4);
	if (out->alliance && out->alliance == me)
		out->menu = MOD_PARTY_LEADER;
	else if (out->leader && out->leader == me)
		out->menu = out->alliance ? MOD_PARTY_ALLIED : MOD_PARTY_LEADER;
	else if (out->leader)
		out->menu = MOD_PARTY_MEMBER;
	else
		out->menu = MOD_PARTY_SOLO;
	return me != 0;
#else
	memset(out, 0, sizeof(*out));
	return 0;
#endif
}

int mods_party_flag(int k)
{
#if defined(FFXI_MODS_PLAYER_FLAG)
	uint32_t a = (uint32_t)k;

	return (int)(guest_call(FFXI_MODS_PLAYER_FLAG, 1, &a) & 0xff);
#else
	(void)k;
	return -1;
#endif
}

int mods_party_set_flag(int k, int on)
{
#if defined(FFXI_MODS_POL_AWAY_NOTE)
	return (int)(guest_call(FFXI_MODS_POL_AWAY_NOTE, 2,
				(uint32_t[]){ (uint32_t)k,
					      (uint32_t)(on != 0) }) &
		     0xff);
#else
	(void)k;
	(void)on;
	return 0;
#endif
}

/* The count the Request row checks (2026-12-03 0x102065f0). */
int mods_party_requests(void)
{
#if defined(FFXI_MODS_REQUEST_HIST)
	uint32_t h = rd32(FFXI_MODS_REQUEST_HIST);

	return h && xi_mapped(h + 4, 4) ? (int32_t)rd32(h + 4) : 0;
#else
	return 0;
#endif
}

/* The Request question's yes (2026-12-03 0x10206650). */
void mods_party_requests_clear(void)
{
#if defined(FFXI_MODS_REQUEST_RESET) && defined(FFXI_MODS_SEARCH_HOLDER)
	uint32_t h = rd32(FFXI_MODS_SEARCH_HOLDER);

	if (h)
		guest_thiscall(FFXI_MODS_REQUEST_RESET, h, 0, NULL);
#endif
}

#if defined(FFXI_MODS_PARTY_FIRST) && defined(FFXI_MODS_PARTY_NEXT)
/*
 * The game's walk over your party's entries: a name at +2 and flags at
 * +0x34. The walk's place is kept in the zone object, as the game's rows
 * use it.
 */
static uint32_t party_walk(uint32_t e)
{
	uint32_t kind = 0;

	return e ? guest_call(FFXI_MODS_PARTY_NEXT, 0, NULL) :
		   guest_call(FFXI_MODS_PARTY_FIRST, 1, &kind);
}

static int entry_is(uint32_t e, const char *name)
{
	for (uint32_t i = 0; i < 16; ++i) {
		uint8_t c = rd8(e + 2 + i);

		if (c != (uint8_t)name[i])
			return 0;
		if (!c)
			return 1;
	}
	return 1;
}
#endif

int mods_party_member_flags(const char *name)
{
#if defined(FFXI_MODS_PARTY_FIRST) && defined(FFXI_MODS_PARTY_NEXT)
	for (uint32_t e = party_walk(0); e; e = party_walk(e))
		if (xi_mapped(e, 0x38) && entry_is(e, name))
			return (int)rd32(e + 0x34);
#endif
	(void)name;
	return -1;
}

int mods_party_dist_locked(void)
{
#if defined(FFXI_MODS_PARTY_DIST_LOCKED)
	return guest_call(FFXI_MODS_PARTY_DIST_LOCKED, 0, NULL) & 0xff;
#else
	return 0;
#endif
}

#if defined(FFXI_MODS_PARTY_CMD) || defined(FFXI_MODS_PARTY_KICK)
/*
 * The packet takes the name from guest memory. list is 0 for the party,
 * 1 for the linkshell.
 */
static int name_call(uint32_t fn, int list, const char *name, int what,
		     unsigned int nargs)
{
	uint32_t n = gheap_strdup(name), r;

	if (!n)
		return 0;
	r = guest_call(fn, nargs,
		       (uint32_t[]){ (uint32_t)list, n, (uint32_t)what });
	gheap_free(n);
	return (int)(r & 0xff);
}
#endif

int mods_party_cmd(const char *name, int what)
{
#if defined(FFXI_MODS_PARTY_CMD)
	return name_call(FFXI_MODS_PARTY_CMD, 0, name, what, 3);
#else
	(void)name;
	(void)what;
	return 0;
#endif
}

/* Lottery: as 2026-12-03 0x10206a20, each quartermaster loses it. */
int mods_party_lottery(void)
{
#if defined(FFXI_MODS_PARTY_FIRST) && defined(FFXI_MODS_PARTY_NEXT) && \
	defined(FFXI_MODS_PARTY_CMD)
	char names[6][17];
	int n = 0;

	/* the packet's call would move the walk: names first */
	for (uint32_t e = party_walk(0); e && n < 6; e = party_walk(e)) {
		if (!xi_mapped(e, 0x38) ||
		    !(rd32(e + 0x34) & MOD_PM_QUARTERMASTER))
			continue;
		for (uint32_t i = 0; i < 16; ++i)
			names[n][i] = (char)rd8(e + 2 + i);
		names[n++][16] = 0;
	}
	for (int i = 0; i < n; ++i)
		mods_party_cmd(names[i], MOD_PC_LOTTERY);
	return 1;
#else
	return 0;
#endif
}

int mods_party_kick(const char *name)
{
#if defined(FFXI_MODS_PARTY_KICK)
	return name_call(FFXI_MODS_PARTY_KICK, 0, name, 0, 2);
#else
	(void)name;
	return 0;
#endif
}

int mods_party_leave(int alliance)
{
#if defined(FFXI_MODS_PARTY_LEAVE)
	uint32_t a = alliance ? 5 : 0;

	return guest_call(FFXI_MODS_PARTY_LEAVE, 1, &a) & 0xff;
#else
	(void)alliance;
	return 0;
#endif
}

/* The game checks that you may: it sends nothing otherwise. */
int mods_party_breakup(int alliance)
{
#if defined(FFXI_MODS_PARTY_BREAKUP)
	uint32_t a = alliance ? 5 : 0;

	return guest_call(FFXI_MODS_PARTY_BREAKUP, 1, &a) & 0xff;
#else
	(void)alliance;
	return 0;
#endif
}

/* Rearrange (2026-12-03 0x100e9be0) takes list places, found by id. */
int mods_party_move(uint32_t id, uint32_t to_id)
{
#if defined(FFXI_MODS_PARTY_SLOT) && defined(FFXI_MODS_PARTY_MOVE)
	uint32_t a = guest_call(FFXI_MODS_PARTY_SLOT, 1, &id);
	uint32_t b = guest_call(FFXI_MODS_PARTY_SLOT, 1, &to_id);

	if (!a || !b)
		return 0;
	return guest_call(FFXI_MODS_PARTY_MOVE, 2, (uint32_t[]){ a, b }) & 0xff;
#else
	(void)id;
	(void)to_id;
	return 0;
#endif
}

/* Find Member with a player targeted invites them. */
int mods_party_invite_target(void)
{
#if defined(FFXI_MODS_PARTY_INVITE_TGT)
	guest_call(FFXI_MODS_PARTY_INVITE_TGT, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

/* Alliance > Form: invites the targeted party's leader. */
int mods_alliance_form(void)
{
#if defined(FFXI_MODS_ALLIANCE_FORM)
	guest_call(FFXI_MODS_ALLIANCE_FORM, 0, NULL);
	return 1;
#else
	return 0;
#endif
}

int mods_party_window(int which)
{
	uint32_t zero = 0;

	switch (which) {
#if defined(FFXI_MODS_PARTY_MEMBER_LIST)
	case MOD_PW_MEMBERS:
		guest_call(FFXI_MODS_PARTY_MEMBER_LIST, 1, &zero);
		return 1;
#endif
#if defined(FFXI_MODS_REQUEST_VIEW)
	case MOD_PW_REQUESTS:
		guest_call(FFXI_MODS_REQUEST_VIEW, 0, NULL);
		return 1;
#endif
#if defined(FFXI_MODS_LEVEL_SYNC)
	case MOD_PW_LEVEL_SYNC:
		guest_call(FFXI_MODS_LEVEL_SYNC, 0, NULL);
		return 1;
#endif
	default:
		(void)zero;
		return 0;
	}
}

/*
 * The language rows' bits by client language, five a language
 * (2026-12-03 0x10207220).
 */
int mods_party_language_bit(int row)
{
#if defined(FFXI_MODS_PARTY_LANG_BITS) && defined(FFXI_MODS_KEYBOARD_HOLDER)
	uint32_t h = rd32(FFXI_MODS_KEYBOARD_HOLDER);
	uint32_t lang = h && xi_mapped(h + 8, 4) ? rd32(h + 8) : 0;

	if (row < 0 || row >= 5 || lang > 8)
		return -1;
	return rd8(FFXI_MODS_PARTY_LANG_BITS + lang * 5 + (uint32_t)row);
#else
	(void)row;
	return -1;
#endif
}

int mods_party_set_languages(int mask)
{
#if defined(CONFIG) && defined(FFXI_MODS_PARTY_LANG_SEND)
	uint32_t m = (uint32_t)mask;

	mods_config_set(0x98, mask);
	guest_call(FFXI_MODS_PARTY_LANG_SEND, 1, &m);
	return 1;
#else
	(void)mask;
	return 0;
#endif
}

/* As the alarm window's rows (2026-12-03 0x102073d0): a sample plays. */
void mods_party_set_alarm(int v)
{
#if defined(CONFIG) && defined(FFXI_MODS_ALARM_STOP) && \
	defined(FFXI_MODS_ALARM_PLAY)
	uint32_t a = (uint32_t)v;

	if (!v)
		guest_call(FFXI_MODS_ALARM_STOP, 0, NULL);
	guest_call(FFXI_MODS_ALARM_PLAY, 1, &a);
	mods_config_set(0xc7, v);
#else
	(void)v;
#endif
}

/* --- trade --------------------------------------------------------------- */

#if defined(FFXI_MODS_TRADE_MGR) && defined(FFXI_MODS_TRADE_ITEM) &&         \
	defined(FFXI_MODS_TRADE_UNCONFIRM) && defined(FFXI_MODS_TRADE_OK) && \
	defined(FFXI_MODS_TRADE_CANCEL) && defined(FFXI_MODS_ZONE_INFO)
#define TRADE 1
#endif

/*
 * The trade window's handler lives as long as the interface. Its state
 * at +0xc0 (yours) and +0xc4 (the other player's), the other player at
 * +0x6c, +0x70 and +0x7c, their slots at +0xc8. Your slots are in the
 * zone object at 0x194c0 (2026-12-03 0x100ecbd0).
 */
enum {
	TM_STATE = 0xc0,
	TM_PARTNER_STATE = 0xc4,
	TM_PARTNER_NAME = 0x7c,
	TM_THEIRS = 0xc8,
	ZI_MINE = 0x194c0,
};

int mods_trade(struct mod_trade *out)
{
	memset(out, 0, sizeof(*out));
#if defined(TRADE)
	uint32_t m = rd32(FFXI_MODS_TRADE_MGR);
	uint32_t zi = rd32(FFXI_MODS_ZONE_INFO);

	if (!m || !zi || !xi_mapped(m + TM_THEIRS, 9 * 8))
		return 0;
	out->state = (int)rd32(m + TM_STATE);
	out->partner_state = (int)rd32(m + TM_PARTNER_STATE);
	for (uint32_t i = 0; i + 1 < sizeof(out->partner); ++i) {
		out->partner[i] = (char)rd8(m + TM_PARTNER_NAME + i);
		if (!out->partner[i])
			break;
	}
	for (uint32_t k = 0; k < 9; ++k) {
		uint32_t t = m + TM_THEIRS + k * 8, y = zi + ZI_MINE + k * 8;

		out->theirs[k].id = rd16(t);
		out->theirs[k].count = rd32(t + 4);
		out->mine[k].count = rd32(y);
		out->mine[k].id = rd16(y + 4);
		out->mine[k].index = rd8(y + 6);
	}
	return 1;
#else
	return 0;
#endif
}

/*
 * As the window's own put (2026-12-03 0x10152860): a change after your OK
 * takes it back first, and any change clears both OKs.
 */
int mods_trade_put(int index, uint32_t count, int slot)
{
#if defined(TRADE)
	uint32_t m = rd32(FFXI_MODS_TRADE_MGR), r;

	if (!m || slot < 0 || slot > 8)
		return 0;
	if (rd32(m + TM_STATE) != 3)
		guest_call(FFXI_MODS_TRADE_UNCONFIRM, 0, NULL);
	r = guest_call(FFXI_MODS_TRADE_ITEM, 3,
		       (uint32_t[]){ (uint32_t)index, count, (uint32_t)slot });
	wr32(m + TM_STATE, 3);
	wr32(m + TM_PARTNER_STATE, 3);
	return (int)(r & 0xff);
#else
	(void)index;
	(void)count;
	(void)slot;
	return 0;
#endif
}

int mods_trade_ok(void)
{
#if defined(TRADE)
	uint32_t m = rd32(FFXI_MODS_TRADE_MGR);

	return m ? (int)(guest_thiscall(FFXI_MODS_TRADE_OK, m, 0, NULL) &
			 0xff) :
		   0;
#else
	return 0;
#endif
}

int mods_trade_cancel(void)
{
#if defined(TRADE)
	uint32_t m = rd32(FFXI_MODS_TRADE_MGR), zero = 0;

	return m ? (int)(guest_thiscall(FFXI_MODS_TRADE_CANCEL, m, 1, &zero) &
			 0xff) :
		   0;
#else
	return 0;
#endif
}

void mods_trade_hide(int on)
{
	g_trade_hide = on;
}

void mods_shop_hide(int on)
{
	g_shop_hide = on;
}

void mods_char_hide(int on)
{
	g_char_hide = on;
}

void mods_auction_hide(int on)
{
	g_auction_hide = on;
}

/* --- linkshells ---------------------------------------------------------- */

#if defined(FFXI_MODS_LS_DATA) && defined(FFXI_MODS_LS_SLOT) &&          \
	defined(FFXI_MODS_LS_NAME_GET) && defined(FFXI_MODS_ITEM_RES) && \
	defined(FFXI_MODS_ITEM_RES_HOLDER)
#define LINKSHELL 1
#endif

/* A linkshell item's data (2026-12-03 0x101cce60): the item's extra. */
enum {
	LD_GROUP = 0x0,
	LD_COLOR = 0x6, /* R, G in the low byte; B in the next */
	LD_KIND = 0x8,
	LD_NAME = 0x9, /* packed */
	ITEM_LINKSHELL = 6, /* the item record's type */
	ITEM_BAZAAR = 0x19, /* the item's flags */
	NBAGS = 4,
	NWINS = 7, /* the Link List's windows */
};

#if defined(LINKSHELL)
/* The worn item in a slot: its data, bag and index. */
static uint32_t ls_worn(int slot, int *bag, int *index)
{
	uint32_t out = gheap_alloc(12, 1), d = 0;

	if (!out)
		return 0;
	if (guest_call(FFXI_MODS_LS_SLOT, 4,
		       (uint32_t[]){ out, out + 4, out + 8, (uint32_t)slot }) &
	    0xff) {
		d = rd32(out);
		*index = rd8(out + 4);
		*bag = rd8(out + 8);
	}
	gheap_free(out);
	return d && xi_mapped(d, LD_NAME + 15) ? d : 0;
}

static uint32_t ls_data(int bag, int index)
{
	uint32_t d = guest_call(FFXI_MODS_LS_DATA, 2,
				(uint32_t[]){ (uint32_t)bag, (uint32_t)index });

	return d && xi_mapped(d, LD_NAME + 15) ? d : 0;
}

static int is_linkshell(uint16_t id)
{
	uint32_t h = rd32(FFXI_MODS_ITEM_RES_HOLDER), a = id, r;

	if (!h)
		return 0;
	r = guest_thiscall(FFXI_MODS_ITEM_RES, h, 1, &a);
	return r && xi_mapped(r + 4, 2) && rd16(r + 4) == ITEM_LINKSHELL;
}

/* As the list's rows (0x101e5210): kind by the data, "Broken" past 3. */
static void ls_fill(struct mod_ls_item *it, uint32_t d)
{
	uint32_t s;
	int k;

	it->kind = MOD_LS_NONE;
	it->name[0] = 0;
	if (!d)
		return;
	k = rd8(d + LD_KIND);
	it->kind = k <= MOD_LS_PEARL ? k : MOD_LS_BROKEN;
	it->group = rd32(d + LD_GROUP);
	it->rgb[0] = rd8(d + LD_COLOR) & 0xf;
	it->rgb[1] = rd8(d + LD_COLOR) >> 4;
	it->rgb[2] = rd8(d + LD_COLOR + 1) & 0xf;
	if (it->kind == MOD_LS_NEW || it->kind == MOD_LS_BROKEN)
		return;
	s = guest_call(FFXI_MODS_LS_NAME_GET, 1, (uint32_t[]){ d + LD_NAME });
	for (k = 0; s && k < (int)sizeof(it->name) - 1 && rd8(s + (uint32_t)k);
	     ++k)
		it->name[k] = (char)rd8(s + (uint32_t)k);
	it->name[k] = 0;
}
#endif

/* The bags the game's list walks, in its order (0x101e5190). */
int mods_ls_items(struct mod_ls_item *out, int cap)
{
#if defined(LINKSHELL)
	static const int BAGS[NBAGS] = { 0, 5, 6, 7 };
	uint32_t worn[3] = { 0 };
	int wb[3], wi[3], n = 0;

	for (int s = 1; s <= 2; ++s)
		worn[s] = ls_worn(s, &wb[s], &wi[s]);
	for (unsigned int b = 0; b < NBAGS; ++b) {
		int max = xi_game_container_max((uint32_t)BAGS[b]);

		for (int i = 1; i < max && n < cap; ++i) {
			uint32_t e = xi_game_container_item((uint32_t)BAGS[b],
							    (uint32_t)i);
			struct mod_ls_item *it = &out[n];
			uint16_t id;

			if (!e || !xi_mapped(e, 0x10))
				continue;
			id = rd16(e);
			if (!id || rd8(e + 8) == ITEM_BAZAAR ||
			    !is_linkshell(id))
				continue;
			memset(it, 0, sizeof(*it));
			it->bag = BAGS[b];
			it->index = i;
			it->item = id;
			ls_fill(it, ls_data(it->bag, i));
			for (int s = 1; s <= 2; ++s) {
				if (!worn[s])
					continue;
				if (wb[s] == it->bag && wi[s] == i)
					it->slot = s;
				else if (rd32(worn[s] + LD_GROUP) == it->group)
					it->twin = 1;
			}
			++n;
		}
	}
	return n;
#else
	(void)out;
	(void)cap;
	return -1;
#endif
}

int mods_ls_worn(int slot, uint32_t *group, int *kind)
{
#if defined(LINKSHELL)
	int bag, index;
	uint32_t d = ls_worn(slot, &bag, &index);

	if (!d)
		return 0;
	*group = rd32(d + LD_GROUP);
	*kind = rd8(d + LD_KIND);
	return 1;
#else
	(void)slot;
	(void)group;
	(void)kind;
	return 0;
#endif
}

/*
 * Packet 0xc4 (0x100e9810): the slot, the item, on or off, then a name
 * and color that only naming uses. The game's own rows pass "dummy".
 */
#if defined(FFXI_MODS_LS_EQUIP)
static int ls_send(int slot, int bag, int index, int on, uint32_t name, int r,
		   int g, int b)
{
	return (int)(guest_call(FFXI_MODS_LS_EQUIP, 8,
				(uint32_t[]){ (uint32_t)slot, (uint32_t)bag,
					      (uint32_t)index, (uint32_t)on,
					      name, (uint32_t)r, (uint32_t)g,
					      (uint32_t)b }) &
		     0xff);
}
#endif

int mods_ls_equip(const struct mod_ls_item *it, int slot, int on)
{
#if defined(FFXI_MODS_LS_EQUIP)
	uint32_t s = gheap_strdup("dummy");
	int r;

	if (!s)
		return 0;
	r = ls_send(slot, it->bag, it->index, on, s, 0, 0, 0);
	gheap_free(s);
	return r;
#else
	(void)it;
	(void)slot;
	(void)on;
	return 0;
#endif
}

/* As link11's OK (0x101e6b60): the packed name, then the color. */
int mods_ls_name(const struct mod_ls_item *it, const char *name, int r, int g,
		 int b)
{
#if defined(FFXI_MODS_LS_EQUIP) && defined(FFXI_MODS_LS_NAME_PUT)
	uint32_t s = gheap_strdup(name), p;
	int ok;

	if (!s)
		return 0;
	p = guest_call(FFXI_MODS_LS_NAME_PUT, 1, &s);
	ok = p && ls_send(1, it->bag, it->index, 1, p, r, g, b);
	gheap_free(s);
	return ok;
#else
	(void)it;
	(void)name;
	(void)r;
	(void)g;
	(void)b;
	return 0;
#endif
}

/* Packet 0xc3, as Create Pearl (0x101e72e0). */
int mods_ls_pearl(int slot)
{
#if defined(FFXI_MODS_LS_PEARL)
	return (int)(guest_call(FFXI_MODS_LS_PEARL, 2,
				(uint32_t[]){ (uint32_t)slot, 0 }) &
		     0xff);
#else
	(void)slot;
	return 0;
#endif
}

int mods_ls_ask_members(int slot)
{
#if defined(FFXI_MODS_LS_ASK_LIST) && defined(FFXI_MODS_LS_LIST)
	uint32_t a = (uint32_t)slot;

	/* the list's window object, made with the interface */
	if (!rd32(FFXI_MODS_LS_LIST))
		return 0;
	guest_call(FFXI_MODS_LS_ASK_LIST, 1, &a);
	return 1;
#else
	(void)slot;
	return 0;
#endif
}

#if defined(SEARCH) && defined(FFXI_MODS_MENU_IS_OPEN)
static void close_if_open(const char *name)
{
	uint32_t n = gheap_strdup(name);

	if (!n)
		return;
	if (guest_thiscall(FFXI_MODS_MENU_IS_OPEN, 0, 1, &n) & 0xff)
		guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1, &n);
	gheap_free(n);
}
#endif

/* The Link List's rows: ranks by the groups each member wears. */
int mods_ls_members(int slot, struct mod_ls_member *out, int cap)
{
#if defined(LINKSHELL) && defined(SEARCH) && defined(FFXI_MODS_MENU_IS_OPEN)
	static const char *const WINS[NWINS] = {
		"menu    link12  ", "menu    link7   ", "menu    link8   ",
		"menu    link9   ", "menu    link10  ", "menu    link6   ",
		"menu    link5   ",
	};
	uint32_t s = rd32(FFXI_MODS_SEARCH_STORE), ents, n, e, group;
	int kind, k = 0;

	if (!mods_ls_worn(slot, &group, &kind))
		return 0;
	if (s && xi_mapped(s, SR_ENTRIES + 4)) {
		n = rd32(s + SR_COUNT);
		ents = rd32(s + SR_ENTRIES);
		for (uint32_t i = 0; ents && n <= 4096 && i < n && k < cap;
		     ++i) {
			struct mod_ls_member *m = &out[k];
			int g;

			e = ents + i * SE_SIZE;
			if (!xi_mapped(e, SE_SIZE) || rd32(e + SE_KIND))
				continue;
			for (g = 0; g < 3; ++g)
				if (rd32(e + SE_GROUPS + (uint32_t)g * 4) ==
				    group)
					break;
			if (g == 3)
				continue;
			for (int c = 0; c < 16; ++c)
				m->name[c] =
					(char)rd8(e + SE_NAME + (uint32_t)c);
			m->name[16] = 0;
			m->id = rd32(e + SE_ID);
			m->zone = rd16(e + SE_ZONE);
			m->rank = rd8(e + SE_RANKS + (uint32_t)g);
			m->first = g == 0;
			++k;
		}
	}
	/* hidden, they would still take keys */
	for (unsigned int i = 0; i < NWINS; ++i)
		close_if_open(WINS[i]);
	return k;
#else
	(void)slot;
	(void)out;
	(void)cap;
	return 0;
#endif
}

void mods_ls_hide(int on)
{
	g_ls_hide = on;
}

int mods_ls_rank(const char *name, int rank)
{
#if defined(FFXI_MODS_PARTY_CMD)
	return name_call(FFXI_MODS_PARTY_CMD, 1, name, rank, 3);
#else
	(void)name;
	(void)rank;
	return 0;
#endif
}

int mods_ls_kick(const char *name)
{
#if defined(FFXI_MODS_PARTY_KICK)
	return name_call(FFXI_MODS_PARTY_KICK, 1, name, 0, 2);
#else
	(void)name;
	return 0;
#endif
}

/* --- Region Info ---------------------------------------------------------- */

#if defined(FFXI_MODS_REGION_ROW) && defined(FFXI_MODS_REGION_FRAME) && \
	defined(FFXI_MODS_UI_VIEWPORT)
#define REGION 1
#endif

/*
 * cnqframe's handler (2026-12-03 0x101e8680) is built on the map frame
 * (0x101ef900). A place is under the cursor when it lies within 5 of the
 * map point there (0x101f11f0). Places are drawn at (x - LEFT - PAN) * SCALE
 * (0x101efe80). The cursor keys move the cursor inside its bounds and pan
 * the map at the edges, both clamped (0x101ef1c0).
 */
enum {
	RF_WINDOW = 0x08,
	RF_FLAGS = 0x14, /* 0x40 while it closes */
	RF_CURSOR_X = 0x1c, /* screen, s16 */
	RF_CURSOR_Y = 0x1e,
	RF_PAN_X = 0x24, /* float */
	RF_PAN_Y = 0x28,
	RF_PAN_X0 = 0x34, /* float bounds: x 0x34-0x3c, y 0x38-0x40 */
	RF_PAN_Y0 = 0x38,
	RF_PAN_X1 = 0x3c,
	RF_PAN_Y1 = 0x40,
	RF_CUR_X0 = 0x44, /* float bounds: x 0x44-0x4c, y 0x48-0x50 */
	RF_CUR_Y0 = 0x48,
	RF_CUR_X1 = 0x4c,
	RF_CUR_Y1 = 0x50,
	RF_SCALE = 0x58, /* float */
	RF_LEFT = 0x6c, /* s16 */
	RF_TOP = 0x6e,
	RF_COUNT = 0x7a, /* s16 */
	RF_PLACES = 0x94,
	RF_ROW = 0x160,
	PLACE_SIZE = 0x20,
	PLACE_X = 0x06, /* s16, map */
	PLACE_Y = 0x08,
	PLACE_LABEL = 0x18, /* game text */
	PLACE_SKIP = 0x800,
	PLACE_ON = 0x1,
	PLACE_OFF = 0x20,
	NEAR = 5,
};

#if defined(REGION)
static uint32_t region_frame(void)
{
	uint32_t h = rd32(FFXI_MODS_REGION_FRAME);

	return h && xi_mapped(h, 0x178) && rd32(h + RF_WINDOW) &&
			       !(rd8(h + RF_FLAGS) & 0x40) ?
		       h :
		       0;
}

static float rdf(uint32_t a)
{
	uint32_t v = rd32(a);
	float f;

	memcpy(&f, &v, sizeof(f));
	return f;
}

static void wrf(uint32_t a, float f)
{
	uint32_t v;

	memcpy(&v, &f, sizeof(v));
	wr32(a, v);
}

/* f clamped between the two floats at a and b, in either order. */
static float clampf_at(float f, uint32_t a, uint32_t b)
{
	float lo = rdf(a), hi = rdf(b), t;

	if (lo > hi) {
		t = lo;
		lo = hi;
		hi = t;
	}
	return f < lo ? lo : f > hi ? hi : f;
}

/* The places the cursor can stop at, as the game's hover test takes them. */
static uint32_t region_place(uint32_t h, int i)
{
	int count = (int16_t)rd16(h + RF_COUNT), k = 0;
	uint32_t t = rd32(h + RF_PLACES);

	for (int j = 0; t && j < count && j < 512; ++j) {
		uint32_t p = t + (uint32_t)j * PLACE_SIZE;
		uint16_t f;

		if (!xi_mapped(p, PLACE_SIZE))
			break;
		f = rd16(p);
		if ((f & PLACE_SKIP) || (!(f & PLACE_ON) && (f & PLACE_OFF)))
			continue;
		if (k++ == i)
			return p;
	}
	return 0;
}

/* Once per map: what the pins are built from, for test logs. */
static void region_log(uint32_t h, int n)
{
	static uint32_t last_h;
	static int last_row = -1;
	int row = (int)rd32(h + RF_ROW);
	uint32_t p;

	if (h == last_h && row == last_row)
		return;
	last_h = h;
	last_row = row;
	fprintf(stderr, "[region] frame %08x row %d places %d of %d at %08x\n",
		h, row, n, (int16_t)rd16(h + RF_COUNT), rd32(h + RF_PLACES));
	fprintf(stderr, "[region] scale %.3f pan %.1f,%.1f x %.1f-%.1f\n",
		(double)rdf(h + RF_SCALE), (double)rdf(h + RF_PAN_X),
		(double)rdf(h + RF_PAN_Y), (double)rdf(h + RF_PAN_X0),
		(double)rdf(h + RF_PAN_X1));
	fprintf(stderr, "[region] y %.1f-%.1f\n", (double)rdf(h + RF_PAN_Y0),
		(double)rdf(h + RF_PAN_Y1));
	for (int i = 0; i < 4 && (p = region_place(h, i)); ++i)
		fprintf(stderr, "[region]   place %d at %d,%d flags %04x\n", i,
			(int16_t)rd16(p + PLACE_X), (int16_t)rd16(p + PLACE_Y),
			rd16(p));
}
#endif

int mods_region_row(void)
{
#if defined(REGION)
	uint32_t h = region_frame();

	return h ? (int)rd32(h + RF_ROW) : -1;
#else
	return -2;
#endif
}

/* The Region Info list's input (0x10141c70): confirm on row 1-4. */
int mods_region_open(int row)
{
#if defined(REGION)
	uint32_t h = rd32(FFXI_MODS_REGION_FRAME);

	if (row < 0 || row > 3 || !h || !xi_mapped(h, 0x178) ||
	    rd32(h + RF_WINDOW) || !xi_game_char())
		return 0;
	guest_call(FFXI_MODS_REGION_ROW, 2,
		   (uint32_t[]){ 5, (uint32_t)row + 1 });
	return 1;
#else
	(void)row;
	return 0;
#endif
}

/* The map's own Escape: input slot 6, event 6. */
int mods_region_close(void)
{
#if defined(REGION)
	uint32_t h = region_frame(), vt = h ? rd32(h) : 0;

	if (!vt || !xi_mapped(vt + 0x18, 4))
		return 0;
	guest_thiscall(rd32(vt + 0x18), h, 2, (uint32_t[]){ 6, 0 });
	return 1;
#else
	return 0;
#endif
}

int mods_region_pins(struct mod_region_pin *out, int cap)
{
#if defined(REGION)
	uint32_t h = region_frame(), v = FFXI_MODS_UI_VIEWPORT, p, s;
	float scale, px, py, w, hh;
	int n = 0, k, x, y, mx, my;

	if (!h)
		return 0;
	scale = rdf(h + RF_SCALE);
	w = (float)((int16_t)rd16(v + 4) - (int16_t)rd16(v));
	hh = (float)((int16_t)rd16(v + 6) - (int16_t)rd16(v + 2));
	if (!(scale > 0.01f) || w < 1 || hh < 1)
		return 0;
	px = rdf(h + RF_PAN_X) + (float)(int16_t)rd16(h + RF_LEFT);
	py = rdf(h + RF_PAN_Y) + (float)(int16_t)rd16(h + RF_TOP);
	/* the map point under the cursor, truncated as the game does */
	mx = (int)((float)(int16_t)rd16(h + RF_CURSOR_X) / scale + px + 0.5f);
	my = (int)((float)(int16_t)rd16(h + RF_CURSOR_Y) / scale + py + 0.5f);
	while (n < cap && (p = region_place(h, n))) {
		struct mod_region_pin *o = &out[n];

		x = (int16_t)rd16(p + PLACE_X);
		y = (int16_t)rd16(p + PLACE_Y);
		o->x = (((float)x - px) * scale + 0.5f) / w;
		o->y = (((float)y - py) * scale + 0.5f) / hh;
		o->sel = x - mx < NEAR && mx - x < NEAR && y - my < NEAR &&
			 my - y < NEAR;
		s = rd32(p + PLACE_LABEL);
		for (k = 0; s && k < (int)sizeof(o->name) - 1 &&
			    xi_mapped(s + k, 1) && rd8(s + (uint32_t)k);
		     ++k)
			o->name[k] = (char)rd8(s + (uint32_t)k);
		o->name[k] = 0;
		++n;
	}
	region_log(h, n);
	return n;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

/*
 * Puts the cursor on place i: the map pans as far as its bounds let it,
 * and the cursor moves the rest, as the cursor keys do.
 */
int mods_region_goto(int i)
{
#if defined(REGION)
	uint32_t h = region_frame(), p = h ? region_place(h, i) : 0;
	float scale, pan_x, pan_y, cx, cy;
	int x, y;

	if (!p)
		return 0;
	scale = rdf(h + RF_SCALE);
	if (!(scale > 0.01f))
		return 0;
	x = (int16_t)rd16(p + PLACE_X) - (int16_t)rd16(h + RF_LEFT);
	y = (int16_t)rd16(p + PLACE_Y) - (int16_t)rd16(h + RF_TOP);
	pan_x = clampf_at((float)x -
				  (float)(int16_t)rd16(h + RF_CURSOR_X) / scale,
			  h + RF_PAN_X0, h + RF_PAN_X1);
	pan_y = clampf_at((float)y -
				  (float)(int16_t)rd16(h + RF_CURSOR_Y) / scale,
			  h + RF_PAN_Y0, h + RF_PAN_Y1);
	cx = clampf_at(((float)x - pan_x) * scale, h + RF_CUR_X0,
		       h + RF_CUR_X1);
	cy = clampf_at(((float)y - pan_y) * scale, h + RF_CUR_Y0,
		       h + RF_CUR_Y1);
	wrf(h + RF_PAN_X, pan_x);
	wrf(h + RF_PAN_Y, pan_y);
	wr16(h + RF_CURSOR_X, (uint16_t)(int16_t)(cx + 0.5f));
	wr16(h + RF_CURSOR_Y, (uint16_t)(int16_t)(cy + 0.5f));
	return 1;
#else
	(void)i;
	return 0;
#endif
}

int mods_region_pan(float dx, float dy)
{
#if defined(REGION)
	uint32_t h = region_frame(), v = FFXI_MODS_UI_VIEWPORT;
	float scale = h ? rdf(h + RF_SCALE) : 0;
	float w = (float)((int16_t)rd16(v + 4) - (int16_t)rd16(v));
	float hh = (float)((int16_t)rd16(v + 6) - (int16_t)rd16(v + 2));
	float x, y, ox, oy;

	if (!(scale > 0.01f) || w < 1 || hh < 1)
		return 0;
	ox = rdf(h + RF_PAN_X);
	oy = rdf(h + RF_PAN_Y);
	x = clampf_at(ox - dx * w / scale, h + RF_PAN_X0, h + RF_PAN_X1);
	y = clampf_at(oy - dy * hh / scale, h + RF_PAN_Y0, h + RF_PAN_Y1);
	wrf(h + RF_PAN_X, x);
	wrf(h + RF_PAN_Y, y);
	return x != ox || y != oy;
#else
	(void)dx;
	(void)dy;
	return 0;
#endif
}
