/*
 * Main menu: the game's main menu as one touch sheet.
 *
 *  - The menu key, or the Menu key above the macro launchers, opens a grid
 *    of the rows of both pages of the game's menu, in place of that menu
 *    (blocks.c). A tile runs the game's own row, so its checks, sounds and
 *    messages stay. Equipment and Trusts open those mods when they are on.
 *  - Status, Magic, Abilities, Missions, Macros, Communication and Config
 *    open as lists (menulist.cpp). A row opens the game's sub-menu by its
 *    main menu row and runs the sub-menu's row, so the game's own screen
 *    opens. Builds that cannot run those rows open the game's sub-menu.
 *  - Status opens our own screen (statpage.cpp) once you are in the world:
 *    the status window, then a page per row of its list.
 *  - Party opens our own screen (partypage.cpp): the rows of the game's
 *    Party menu for your party state, with the members beside them.
 *  - A trade opens our own screen (tradepage.cpp) on its own, however it
 *    started, and the sheet closes when the trade ends.
 *  - Linkshell opens our own screen (lspage.cpp): your linkshell items,
 *    the game's rows for each, and the Link List.
 *  - Region Info opens the game's own map with touch keys over it
 *    (regionpage.cpp), in place of the sheet.
 *  - Missions, Quests and Key Items open our own screens (journal.cpp)
 *    where the build can read their logs: the game's lists, their entries
 *    and the picked one's description.
 *  - Synthesis opens our own screen (synthpage.cpp) that runs the game's
 *    synthesis. Map opens the game's area map with touch keys over it
 *    (mappage.cpp), as Region Info does. In your Mog House it opens the
 *    Mog House list: Open Mog House is a switch, and the other rows open
 *    our screens (housepage.cpp, postpage.cpp, jobpage.cpp,
 *    layoutpage.cpp, remodelpage.cpp).
 *  - Bazaar, Macros > Edit Macro and Edit Equip. Set, and Communication >
 *    Emote List open our own screens (bazaarpage.cpp, macropage.cpp with
 *    eqsetpage.cpp, emotepage.cpp).
 *  - View House, Help Desk and the Time key open our own screens
 *    (housepage.cpp, helppage.cpp, timepage.cpp). Help Desk's Config row
 *    opens our Config list.
 *  - Tiles show what changed: job and levels, bag space, party size, the
 *    zone, macro set, tells and new linkshell lines.
 *  - Search and Communication > Friend List open our own screens
 *    (social.cpp) where the build has them. The game asking for its
 *    Friend List opens ours too. The Friend List's Messages tab opens
 *    Messages: tells, PlayOnline messages, linkshell messages, blocked.
 *  - Recent lists the last rows, equip sets and tells, newest first. A
 *    tell opens Messages at that person's tells.
 *  - Game menu opens the game's own menu.
 *
 * Its key in mods.cfg stays "hub", so the saved on or off carries over.
 * In Monstrosity the sheet stands in for its menu: Equipment is the
 * game's Customization, Abilities the monster lists, and Party and
 * Synthesis are grey, as the game's rows are. Its Abilities row opens our
 * monster lists too. Game data is read in frame() on the game thread.
 * draw() uses only that.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "actlist.hpp"
#include "aucbid.h"
#include "winlog.h"
#include "auctionpage.hpp"
#include "bazaarpage.hpp"
#include "charpage.hpp"
#include "emotepage.hpp"
#include "items.hpp"
#include "journal.hpp"
#include "mappage.hpp"
#include "settings.hpp"
#include "shoppage.hpp"
#include "../svc/game.h"
#include "host.h"
#include "menulist.hpp"
#include "lspage.hpp"
#include "helppage.hpp"
#include "housepage.hpp"
#include "jobpage.hpp"
#include "layoutpage.hpp"
#include "macropage.hpp"
#include "timepage.hpp"
#include "mods.h"
#include "monio.h"
#include "partypage.hpp"
#include "postpage.hpp"
#include "sendio.h"
#include "remodelpage.hpp"
#include "regionpage.hpp"
#include "../svc/res.h"
#include "social.hpp"
#include "statpage.hpp"
#include "synthpage.hpp"
#include "tradepage.hpp"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* player_t, partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PL_MAIN_JOB = 0x8,
	PL_MAIN_LEVEL = 0x9,
	PL_SUB_JOB = 0xa,
	PL_SUB_LEVEL = 0xb,
	PM_TARGET_INDEX = 0x1c,
	PM_ZONE = 0x32,
	PM_ACTIVE = 0x7a,
};

/* In the design's order. */
enum Tile {
	T_STATUS,
	T_EQUIP,
	T_MAGIC,
	T_ITEMS,
	T_ABILITIES,
	T_TRUSTS,
	T_PARTY,
	T_TRADE,
	T_SEARCH,
	T_LINKSHELL,
	T_SYNTHESIS,
	T_REGION,
	T_MAP,
	T_MISSIONS,
	T_QUESTS,
	T_KEY_ITEMS,
	T_VIEW_HOUSE,
	T_BAZAAR,
	T_MACROS,
	T_COMM,
	T_HELP_DESK,
	T_CONFIG,
	T_LOG_OUT,
	T_SHUT_DOWN,
	NTILES,
};

/* A tile: its main menu page and row, and the list it opens (-1 none). */
struct TileDef {
	const char *name;
	int page, row, sub;
};

const TileDef TILES[NTILES] = {
	{ "Status", 0, 1, MOD_SUB_STATUS },
	{ "Equipment", 0, 2, -1 },
	{ "Magic", 0, 3, MOD_SUB_MAGIC },
	{ "Items", 0, 4, -1 },
	{ "Abilities", 0, 5, MOD_SUB_ABILITIES },
	{ "Trusts", -1, 0, -1 },
	{ "Party", 0, 6, -1 },
	{ "Trade", 0, 7, -1 },
	{ "Search", 0, 8, -1 },
	{ "Linkshell", 0, 9, -1 },
	{ "Synthesis", 0, 10, -1 },
	{ "Region Info", 0, 11, -1 },
	{ "Map", 0, 12, -1 },
	{ "Missions", 1, 1, MOD_SUB_MISSIONS },
	{ "Quests", 1, 2, -1 },
	{ "Key Items", 1, 3, -1 },
	{ "View House", 1, 4, -1 },
	{ "Bazaar", 1, 5, -1 },
	{ "Macros", 1, 6, MOD_SUB_MACROS },
	{ "Communication", 1, 9, MOD_SUB_COMM },
	{ "Help Desk", 1, 8, -1 },
	{ "Config", 1, 7, MOD_SUB_CONFIG },
	{ "Log Out", 1, 12, -1 },
	{ "Shut Down", 1, 11, -1 },
};

/*
 * A sub-menu row: its label and help line from the client's English
 * layouts (ROM/119/51.DAT, help table 55651), and the row id its input
 * handler takes. In screen order.
 */
struct Entry {
	const char *label, *help;
	int row;
};

const Entry STATUS_ROWS[] = {
	{ "Profile",
	  "View your profile including current allegiance and title.", 1 },
	{ "Job Levels", "View all job levels achieved so far.", 2 },
	{ "Master Levels", "View all master levels achieved so far.", 12 },
	{ "Combat Skl.", "View current combat skills.", 3 },
	{ "Magic Skl.", "View current magic skills.", 4 },
	{ "Craft Skl.", "View current craft skills.", 5 },
	{ "Currencies",
	  "Displays the currencies earned from various pieces of content.", 6 },
	{ "Currencies 2",
	  "Displays the currencies earned from various pieces of content.",
	  10 },
	{ "Unity", "Display a list of items related to Unity Concord.", 11 },
	{ "Play Time", "Display total time spent in Vana'diel.", 9 },
	{ "Merit Points",
	  "Specialize your character by trading merit points for various skill and attribute adjustments.",
	  7 },
	{ "Job Points",
	  "Displays the list of jobs to which you may apply job points.", 8 },
	{ "Trust Ascension",
	  "View alter ego points and change celestite for each alter ego type.",
	  13 },
};

enum { MAGIC_TRUST = 8, ABILITY_RANGED = 4 };

const Entry MAGIC_ROWS[] = {
	{ "White Magic", "View list of white magic.", 1 },
	{ "Black Magic", "View list of black magic.", 2 },
	{ "Songs", "View list of bard songs.", 3 },
	{ "Ninjutsu", "View list of ninjutsu.", 4 },
	{ "Summoning", "View list of summoning magic.", 5 },
	{ "Blue Magic",
	  "View list of blue magic. Exceeding certain values (8/16/24) allows the bestowal of Job Trait effects.",
	  6 },
	{ "Geomancy", "View list of geomancy.", 7 },
	{ "Trust", "Display a list of Trust magic.", MAGIC_TRUST },
};

const Entry ABILITY_ROWS[] = {
	{ "Job Traits", "View bonuses and other traits of current jobs.", 1 },
	{ "Job Abil.", "Activate special abilities of current jobs.", 2 },
	{ "Weapon Skl.",
	  "Use TP to perform special attacks associated with equipped weapon type.",
	  3 },
	{ "Ranged Atk.", "Attack current target with ranged weapon.", 4 },
	{ "Mount", "Call forth your mount.", 6 },
	{ "Pet Command", "Issue command to pet monster.", 5 },
};

/* The rows have no help lines; the story titles (table 55652) stand in. */
const Entry MISSION_ROWS[] = {
	{ "Nations", "", 1 },
	{ "Zilart", "Rise of the Zilart", 2 },
	{ "Promathia", "Chains of Promathia", 3 },
	{ "Aht Urhgan", "Treasures of Aht Urhgan", 4 },
	{ "Altana", "Wings of the Goddess", 5 },
	{ "Adoulin", "Seekers of Adoulin", 7 },
	{ "Add-ons", "", 6 },
};

enum { MACRO_EDIT = 1, MACRO_EQSET = 2 };

const Entry MACRO_ROWS[] = {
	{ "Edit Macro", "Edit the user-defined macros in your macro palettes.",
	  MACRO_EDIT },
	{ "Edit Equip. Set", "Edit equipment sets.", MACRO_EQSET },
};

enum { COMM_FRIENDS = 1, COMM_EMOTES = 2 };

const Entry COMM_ROWS[] = {
	{ "Friend List", "Use the PlayOnline viewer's Friend List functions.",
	  COMM_FRIENDS },
	{ "Emote List", "Display the Emote List.", COMM_EMOTES },
};

enum { ROW_ADVANCED = 14 };

const Entry CONFIG_ROWS[] = {
	{ "Gameplay", "Adjust in-game settings exclusive to FINAL FANTASY XI.",
	  1 },
	{ "Chat Filters",
	  "Adjust the filter settings for text in the log window.", 2 },
	{ "Font Colors",
	  "Adjust the color of different types of text in the log window.", 3 },
	{ "Windows", "Adjust log window settings.", 4 },
	{ "Log",
	  "Designate which messages appear in which window. Only active when multiple log windows are displayed.",
	  10 },
	{ "Misc.", "Adjust miscellaneous settings for FINAL FANTASY XI.", 5 },
	{ "Misc. 2",
	  "Adjust other miscellaneous settings for FINAL FANTASY XI.", 6 },
	{ "Misc. 3",
	  "Adjust further miscellaneous settings for FINAL FANTASY XI.", 11 },
	{ "Misc. 4",
	  "Adjust yet more miscellaneous settings for FINAL FANTASY XI.", 12 },
	{ "Effects", "Remove onscreen battle effects to improve frame rate.",
	  7 },
	{ "Mouse/Cam.", "Adjust the mouse and camera settings.", 8 },
	{ "Global", "Adjust global options that affect all of PlayOnline.", 9 },
	{ "Gamepad", "Boots up the FINAL FANTASY XI GAMEPAD Config program.",
	  13 },
	/* host/modern.c's, after the game's last: only when it is there */
	{ "Advanced",
	  "Display, graphics, shadows, lighting, atmosphere, water, the interface and addons.",
	  ROW_ADVANCED },
};

enum {
	MOG_STORAGE = 1,
	MOG_POST = 2,
	MOG_JOBS = 3,
	MOG_GARDEN = 4,
	MOG_LAYOUT = 5,
	MOG_OPEN = 6,
	MOG_REMODEL = 7,
};

/* The rows' titles (table 55652) and help lines of the "myroom" layout. */
const Entry MOG_ROWS[] = {
	{ "Storage",
	  "Check all items in your Mog Safe and other storage systems.",
	  MOG_STORAGE },
	{ "Delivery Box", "Use the delivery system.", MOG_POST },
	{ "Change Jobs", "Change jobs.", MOG_JOBS },
	{ "Gardening", "Grow plants in flowerpots.", MOG_GARDEN },
	{ "Layout", "Rearrange the furniture in your Mog House.", MOG_LAYOUT },
	{ "Open Mog House",
	  "Open your Mog House to party and alliance members.", MOG_OPEN },
	{ "Remodel", "Change house style.", MOG_REMODEL },
};

struct SubDef {
	int tile;
	const Entry *rows;
	int nrows;
};

/* By enum ModSubMenu. */
const SubDef SUBS[MOD_SUB_COUNT] = {
	{ T_STATUS, STATUS_ROWS, (int)SDL_arraysize(STATUS_ROWS) },
	{ T_MAGIC, MAGIC_ROWS, (int)SDL_arraysize(MAGIC_ROWS) },
	{ T_ABILITIES, ABILITY_ROWS, (int)SDL_arraysize(ABILITY_ROWS) },
	{ T_MISSIONS, MISSION_ROWS, (int)SDL_arraysize(MISSION_ROWS) },
	{ T_MACROS, MACRO_ROWS, (int)SDL_arraysize(MACRO_ROWS) },
	{ T_COMM, COMM_ROWS, (int)SDL_arraysize(COMM_ROWS) },
	{ T_CONFIG, CONFIG_ROWS, (int)SDL_arraysize(CONFIG_ROWS) },
	{ T_MAP, MOG_ROWS, (int)SDL_arraysize(MOG_ROWS) },
};

/* The lists in the side column: not the Mog House, a Map tile's list. */
enum { NSIDE = MOD_SUB_MOGHOUSE };

enum {
	RECENT = 6,
	MAX_SPOTS = 48,
	MAX_ROWS = 16,
	/* Recent's arg for a sub-menu row: RECENT_ROW + sub * 32 + i */
	RECENT_ROW = 100,
	/* the levels past the lists: social.cpp's screens, then Config */
	LEVEL_SOCIAL = MOD_SUB_COUNT,
	LEVEL_CONFIG = LEVEL_SOCIAL + 8,
	LEVEL_ITEMS,
	LEVEL_ACT, /* Magic or Abilities, actlist.cpp */
	LEVEL_STAT, /* Status, statpage.cpp */
	LEVEL_PARTY, /* Party, partypage.cpp */
	LEVEL_TRADE, /* a trade, tradepage.cpp */
	LEVEL_LS, /* Linkshell, lspage.cpp */
	LEVEL_REGION, /* the game's map, regionpage.cpp */
	LEVEL_JOURNAL, /* Missions, Quests or Key Items, journal.cpp */
	LEVEL_SYNTH, /* Synthesis, synthpage.cpp */
	LEVEL_MAP, /* the game's area map, mappage.cpp */
	LEVEL_BAZAAR, /* Bazaar, bazaarpage.cpp */
	LEVEL_MACRO, /* Macros > Edit Macro, macropage.cpp */
	LEVEL_EMOTE, /* Communication > Emote List, emotepage.cpp */
	LEVEL_HOUSE, /* View House, housepage.cpp */
	LEVEL_TIME, /* Current Time, timepage.cpp */
	LEVEL_HELP, /* Help Desk, helppage.cpp */
	LEVEL_JOB, /* Mog House > Change Jobs, jobpage.cpp */
	LEVEL_POST, /* Mog House > Delivery Box, postpage.cpp */
	LEVEL_REMODEL, /* Mog House > Remodel, remodelpage.cpp */
	LEVEL_LAYOUT, /* Mog House > Layout or Gardening, layoutpage.cpp */
	LEVEL_SHOP, /* an NPC or guild shop, shoppage.cpp */
	LEVEL_CHAR, /* merits, job points, a checked player: charpage.cpp */
	LEVEL_AUCTION, /* the auction house, auctionpage.cpp */
};

/* points */
const float SIDE = 58, TOP = 14, KEY = 44, HEAD_H = 44, GAP = 6, TILE_H = 58,
	    RECENT_W = 150;

const ImU32 BADGE = IM_COL32(220, 70, 60, 255), SCRIM = IM_COL32(0, 0, 0, 184),
	    TILE_BG = IM_COL32(16, 16, 16, 235),
	    TILE_EDGE = IM_COL32(42, 42, 42, 255),
	    DIM = IM_COL32(154, 154, 154, 255);

enum Kind {
	K_NONE,
	K_BACK, /* outside the sheet */
	K_SHEET,
	K_KEY,
	K_CLOSE,
	K_GAME_MENU,
	K_TIME,
	K_TILE,
	K_RECENT,
};

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct TileNow {
	char sub[48];
	int badge;
	bool hot, grey;
};

struct RecentNow {
	int kind, arg;
	char text[48];
};

struct St {
	bool open = false;
	/* the list shown (enum ModSubMenu), a screen, or -1 the grid */
	int level = -1;
	int parent = -1; /* where a screen's Back goes */
	int tells = 0, tells_seen = 0, linkshell = 0; /* since last looked */
	/* read in frame() */
	TileNow tiles[NTILES] = {};
	bool mog = false, trust_mod = false, advanced = false;
	bool monster = false; /* Monstrosity's menu, monio.c */
	bool mog_list = false; /* Map opens the Mog House list */
	bool mog_open = false; /* your Mog House is open to the party */
	RecentNow recent[RECENT] = {};
	int nrecent = 0;
	/* the held pointer; list: it went to the list */
	int held = -1;
	bool list = false;
	Spot press = {};
	/* this frame's layout */
	Spot spots[MAX_SPOTS];
	int nspots = 0;
	float pt = 1;
	MenuList menu;
	/* frames the game's own map waits before it opens the screen again */
	int region_hold = 0;
} S;

/* The social.cpp screen shown, or -1. */
int social(void)
{
	return S.level >= LEVEL_SOCIAL && S.level < LEVEL_CONFIG ?
		       S.level - LEVEL_SOCIAL :
		       -1;
}

/* The rows a list shows: Config's Advanced only where it exists. */
int sub_rows(int sub)
{
	int n = SUBS[sub].nrows;

	return sub == MOD_SUB_CONFIG && !S.advanced ? n - 1 : n;
}

/* The sub-menu of the actlist.cpp screen shown. */
int act_sub(void)
{
	return act_screen() == ACT_MAGIC ? MOD_SUB_MAGIC : MOD_SUB_ABILITIES;
}

/* Monstrosity's lists: its menu is the game's, so they close to it. */
bool act_monster(void)
{
	return S.level == LEVEL_ACT && act_screen() == ACT_MONSTER;
}

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

/*
 * XI_MODS_FAKE_MOGHOUSE=1: Map opens the Mog House list anywhere, and its
 * rows without a screen of ours only log, for the replay, which has no
 * Mog House.
 */
bool mog_fake(void)
{
	static int v = -1;

	if (v < 0) {
		const char *e = getenv("XI_MODS_FAKE_MOGHOUSE");

		v = e && e[0] && strcmp(e, "0") != 0;
	}
	return v != 0;
}

const char *tile_name(int t)
{
	/* Monstrosity's Equipment row: its picture and title (0xd, 165) */
	if (t == T_EQUIP && S.monster)
		return "Customization";
	return t == T_MAP && (S.mog || S.mog_list) ? "Mog House" :
						     TILES[t].name;
}

/* --- what the tiles show ------------------------------------------------- */

const char *job_abbr(int id)
{
	const ResJob *j = id ? res_job((uint32_t)id) : NULL;

	return j && j->abbr[lang()] ? j->abbr[lang()] : "";
}

void read_jobs(void)
{
	uint32_t p = xi_game_player();
	TileNow *t = &S.tiles[T_STATUS];
	int mj, sj;

	t->sub[0] = 0;
	S.tiles[T_ABILITIES].sub[0] = 0;
	if (!p)
		return;
	mj = xi_game_rd8(p + PL_MAIN_JOB);
	sj = xi_game_rd8(p + PL_SUB_JOB);
	if (sj)
		snprintf(t->sub, sizeof(t->sub), "%s%d / %s%d", job_abbr(mj),
			 xi_game_rd8(p + PL_MAIN_LEVEL), job_abbr(sj),
			 xi_game_rd8(p + PL_SUB_LEVEL));
	else if (mj)
		snprintf(t->sub, sizeof(t->sub), "%s%d", job_abbr(mj),
			 xi_game_rd8(p + PL_MAIN_LEVEL));
	if (mj)
		snprintf(S.tiles[T_ABILITIES].sub,
			 sizeof(S.tiles[T_ABILITIES].sub), "%s", job_abbr(mj));
}

/* Party size, and how many of them are trusts you called. */
void read_party(void)
{
	int members = 0, trusts = 0;
	uint32_t pm0 = xi_game_party_member(0);
	const ResZone *z;

	for (uint32_t i = 0; i < 6; ++i) {
		uint32_t p = xi_game_party_member(i);

		if (!p || !xi_game_rd8(p + PM_ACTIVE))
			continue;
		++members;
		if (i && xi_game_own_trust(xi_game_entity(
				 xi_game_rd32(p + PM_TARGET_INDEX))))
			++trusts;
	}
	snprintf(S.tiles[T_PARTY].sub, sizeof(S.tiles[T_PARTY].sub), "%d/6",
		 members ? members : 1);
	S.tiles[T_TRUSTS].sub[0] = 0;
	if (trusts)
		snprintf(S.tiles[T_TRUSTS].sub, sizeof(S.tiles[T_TRUSTS].sub),
			 "%d called", trusts);
	else if (S.trust_mod)
		snprintf(S.tiles[T_TRUSTS].sub, sizeof(S.tiles[T_TRUSTS].sub),
			 "Opens mod");
	S.tiles[T_PARTY].grey = mods_party_trusts_only() != 0;

	z = pm0 ? res_zone(xi_game_rd16(pm0 + PM_ZONE)) : NULL;
	snprintf(S.tiles[T_MAP].sub, sizeof(S.tiles[T_MAP].sub), "%s",
		 z && z->name[lang()] ? z->name[lang()] : "");
}

void read_recent(void)
{
	const char *text;

	S.nrecent = 0;
	while (S.nrecent < RECENT) {
		RecentNow *r = &S.recent[S.nrecent];

		if (!mods_recent_get(S.nrecent, &r->kind, &r->arg, &text))
			break;
		snprintf(r->text, sizeof(r->text), "%s", text);
		++S.nrecent;
	}
}

void set_sub(int t, const char *fmt, int n)
{
	S.tiles[t].sub[0] = 0;
	if (n > 0)
		snprintf(S.tiles[t].sub, sizeof(S.tiles[t].sub), fmt, n);
}

void refresh(void)
{
	int c = xi_game_container_count(0), m = xi_game_container_max(0);
	int book, set, own;

	S.trust_mod = mods_blocks(MOD_BLOCK_TRUST_LIST) != 0;
	S.advanced = mods_config_advanced() != 0;
	read_jobs();
	read_party();
	read_recent();
	/* slots run 1..max-1 */
	S.tiles[T_ITEMS].sub[0] = 0;
	if (c >= 0 && m > 1)
		snprintf(S.tiles[T_ITEMS].sub, sizeof(S.tiles[T_ITEMS].sub),
			 "%d/%d", c, m - 1);
	S.tiles[T_MACROS].sub[0] = 0;
	if (mods_macro_now(&book, &set))
		snprintf(S.tiles[T_MACROS].sub, sizeof(S.tiles[T_MACROS].sub),
			 "Book %d, Set %d", book + 1, set + 1);
	snprintf(S.tiles[T_EQUIP].sub, sizeof(S.tiles[T_EQUIP].sub), "%s",
		 mods_blocks(MOD_BLOCK_EQUIP_WINDOW) ? "Opens mod" : "");
	set_sub(T_MAGIC, "%d lists", (int)SDL_arraysize(MAGIC_ROWS));
	set_sub(T_CONFIG, "%d pages", sub_rows(MOD_SUB_CONFIG));
	S.mog = mods_mog_house(&own) != 0;
	S.tiles[T_MAP].grey = S.mog && !own;
	/* the rows Monstrosity's menu greys */
	S.monster = mon_active() != 0;
	S.tiles[T_SYNTHESIS].grey = S.monster;
	if (S.monster) {
		S.tiles[T_PARTY].grey = true;
		S.tiles[T_EQUIP].sub[0] = 0;
	}
	S.mog_list = mog_fake() ||
		     (S.mog && own && mods_sub_menu_driven(MOD_SUB_MOGHOUSE));
	S.mog_open = mods_mog_house_open() != 0;
	set_sub(T_LINKSHELL, "%d new", S.linkshell);
	S.tiles[T_LINKSHELL].badge = S.linkshell;
	S.tiles[T_LINKSHELL].hot = S.linkshell > 0;
	set_sub(T_COMM, S.tells_seen == 1 ? "%d tell" : "%d tells",
		S.tells_seen);
	S.tiles[T_COMM].hot = S.tells_seen > 0;
}

/* --- opening and running ------------------------------------------------- */

void open_sheet(void)
{
	S.open = true;
	S.level = -1;
	S.tells_seen = S.tells;
	S.tells = 0;
	mods_sheet_claim(&MOD_HUB);
	refresh();
}

/* Recent keeps the Config page the player was last on. */
void config_recent(int page)
{
	char text[48];

	snprintf(text, sizeof(text), "%s / %s", TILES[T_CONFIG].name,
		 CONFIG_ROWS[page].label);
	mods_recent_add(MOD_RECENT_TILE,
			RECENT_ROW + MOD_SUB_CONFIG * 32 + page, text);
}

/* Recent keeps the Magic or Abilities list the player was last on. */
void act_recent(void)
{
	int sub = act_sub(), i = act_list();
	char text[48];

	if (act_screen() == ACT_MONSTER || i < 0 || i >= sub_rows(sub))
		return;
	snprintf(text, sizeof(text), "%s / %s", TILES[SUBS[sub].tile].name,
		 SUBS[sub].rows[i].label);
	mods_recent_add(MOD_RECENT_TILE, RECENT_ROW + sub * 32 + i, text);
}

/* Recent keeps the Status page the player was last on. */
void stat_recent(void)
{
	int p = stat_page();
	char text[48];

	if (p <= 0 || p > sub_rows(MOD_SUB_STATUS)) {
		mods_recent_add(MOD_RECENT_TILE, T_STATUS,
				TILES[T_STATUS].name);
		return;
	}
	snprintf(text, sizeof(text), "%s / %s", TILES[T_STATUS].name,
		 STATUS_ROWS[p - 1].label);
	mods_recent_add(MOD_RECENT_TILE,
			RECENT_ROW + MOD_SUB_STATUS * 32 + p - 1, text);
}

void leave_screen(void)
{
	if (social() >= 0) {
		social_close();
	} else if (S.level == LEVEL_CONFIG) {
		config_recent(config_page());
		config_close();
	} else if (S.level == LEVEL_ITEMS) {
		items_close();
	} else if (S.level == LEVEL_ACT) {
		act_recent();
		act_close();
	} else if (S.level == LEVEL_STAT) {
		stat_recent();
		stat_close();
	} else if (S.level == LEVEL_PARTY) {
		party_close();
	} else if (S.level == LEVEL_TRADE) {
		trade_close();
	} else if (S.level == LEVEL_SHOP) {
		shoppage_close();
	} else if (S.level == LEVEL_CHAR) {
		charpage_close();
	} else if (S.level == LEVEL_AUCTION) {
		auctionpage_close();
	} else if (S.level == LEVEL_LS) {
		ls_close();
	} else if (S.level == LEVEL_REGION) {
		region_close();
		/* the map takes a few frames to close */
		S.region_hold = 60;
	} else if (S.level == LEVEL_JOURNAL) {
		journal_close();
	} else if (S.level == LEVEL_SYNTH) {
		synth_close();
	} else if (S.level == LEVEL_MAP) {
		map_close();
		S.region_hold = 60;
	} else if (S.level == LEVEL_BAZAAR) {
		bazaar_close();
	} else if (S.level == LEVEL_MACRO) {
		macro_close();
	} else if (S.level == LEVEL_EMOTE) {
		emote_close();
	} else if (S.level == LEVEL_HOUSE) {
		house_close();
	} else if (S.level == LEVEL_TIME) {
		time_close();
	} else if (S.level == LEVEL_HELP) {
		helpdesk_close();
	} else if (S.level == LEVEL_JOB) {
		job_close();
	} else if (S.level == LEVEL_POST) {
		post_close();
	} else if (S.level == LEVEL_REMODEL) {
		remodel_close();
	} else if (S.level == LEVEL_LAYOUT) {
		layout_close();
	}
}

void close_sheet(void)
{
	leave_screen();
	S.open = false;
	S.level = -1;
	S.list = false;
	menu_list_reset(&S.menu);
	mods_sheet_release(&MOD_HUB);
}

void open_list(int sub)
{
	leave_screen();
	if (S.level < 0 || S.level >= LEVEL_SOCIAL)
		menu_list_reset(&S.menu);
	else
		menu_list_rows_top(&S.menu);
	S.level = sub;
}

void open_party(void);

/* Back one level: a screen goes where it came from, a list to the grid. */
void go_back(void)
{
	if (act_monster()) {
		close_sheet();
		return;
	}
	int to = social() >= 0 || S.level == LEVEL_MACRO ||
				 S.level == LEVEL_EMOTE ||
				 S.level == LEVEL_HOUSE ||
				 S.level == LEVEL_JOB ||
				 S.level == LEVEL_POST ||
				 S.level == LEVEL_REMODEL ||
				 S.level == LEVEL_LAYOUT ?
			 S.parent :
			 -1;

	leave_screen();
	if (to == LEVEL_PARTY) {
		open_party();
	} else if (to >= 0) {
		open_list(to);
	} else {
		S.level = -1;
		menu_list_reset(&S.menu);
	}
}

void open_social(int screen, int parent)
{
	leave_screen();
	S.level = LEVEL_SOCIAL + screen;
	S.parent = parent;
	social_open(screen);
}

/* Config's pages drawn by settings.cpp, by CONFIG_ROWS index. */
void open_config(int page)
{
	leave_screen();
	S.level = LEVEL_CONFIG;
	S.parent = -1;
	config_open(page);
}

/* Items drawn by items.cpp, in place of the game's window. */
void open_items(void)
{
	mods_recent_add(MOD_RECENT_TILE, T_ITEMS, TILES[T_ITEMS].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_ITEMS;
	S.parent = -1;
	items_open();
}

/*
 * Magic and Abilities drawn by actlist.cpp, on list i of the sub-menu's
 * rows (-1: the last one shown).
 */
void open_act(int sub, int i)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_ACT;
	S.parent = -1;
	if (sub == MOD_SUB_ABILITIES && (S.monster || mon_abilities_fake()))
		act_open(ACT_MONSTER, -1);
	else
		act_open(sub == MOD_SUB_MAGIC ? ACT_MAGIC : ACT_ABILITIES, i);
}

/* Monstrosity's Abilities row, which the game asked for (monio.c). */
void open_monster(void)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_ACT;
	S.parent = -1;
	act_open(ACT_MONSTER, -1);
}

/* Status drawn by statpage.cpp, on a page (-1: the last one shown). */
void open_stat(int page)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_STAT;
	S.parent = -1;
	stat_open(page);
}

/* Party drawn by partypage.cpp, in place of the game's Party menu. */
void open_party(void)
{
	mods_recent_add(MOD_RECENT_TILE, T_PARTY, TILES[T_PARTY].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_PARTY;
	S.parent = -1;
	party_open();
}

/* Linkshell drawn by lspage.cpp, in place of the game's Linkshell menu. */
void open_ls(void)
{
	mods_recent_add(MOD_RECENT_TILE, T_LINKSHELL, TILES[T_LINKSHELL].name);
	S.linkshell = 0;
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_LS;
	S.parent = -1;
	ls_open();
}

/* Region Info: the game's map, with regionpage.cpp's keys over it. */
void open_region(void)
{
	mods_recent_add(MOD_RECENT_TILE, T_REGION, TILES[T_REGION].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_REGION;
	S.parent = -1;
	region_open();
}

/* The map the game opened itself, under Region Info's screen. */
void open_region_screen(void)
{
	open_sheet();
	leave_screen();
	S.level = LEVEL_REGION;
	S.parent = -1;
	region_open();
}

/* XI_MODS_GAME_REGION=1 leaves a map the game opened as it is. */
bool game_region(void)
{
	const char *v = getenv("XI_MODS_GAME_REGION");

	return v && v[0] && strcmp(v, "0") != 0;
}

/* XI_MODS_GAME_MAP=1 leaves an area map the game opened as it is. */
bool game_map(void)
{
	const char *v = getenv("XI_MODS_GAME_MAP");

	return v && v[0] && strcmp(v, "0") != 0;
}

/* The journal page a tile opens, or -1. */
int journal_page(int t)
{
	return t == T_MISSIONS	? JOURNAL_MISSIONS :
	       t == T_QUESTS	? JOURNAL_QUESTS :
	       t == T_KEY_ITEMS ? JOURNAL_KEY_ITEMS :
				  -1;
}

/* Missions, Quests and Key Items drawn by journal.cpp, by tile. */
bool open_journal(int t)
{
	int page = journal_page(t);

	if (page < 0 || !journal_ready(page))
		return false;
	mods_recent_add(MOD_RECENT_TILE, t, TILES[t].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_JOURNAL;
	S.parent = -1;
	journal_open(page);
	return true;
}

/* Synthesis drawn by synthpage.cpp. */
bool open_synth(void)
{
	if (!synth_ready())
		return false;
	mods_recent_add(MOD_RECENT_TILE, T_SYNTHESIS, TILES[T_SYNTHESIS].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_SYNTH;
	S.parent = -1;
	synth_open();
	return true;
}

/* Map: the game's area map, with mappage.cpp's keys over it. */
bool open_map(void)
{
	if (S.mog_list) {
		mods_recent_add(MOD_RECENT_TILE, T_MAP, tile_name(T_MAP));
		if (!S.open)
			open_sheet();
		open_list(MOD_SUB_MOGHOUSE);
		return true;
	}
	if (!map_ready())
		return false;
	mods_recent_add(MOD_RECENT_TILE, T_MAP, tile_name(T_MAP));
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_MAP;
	S.parent = -1;
	map_open();
	return true;
}

/* Bazaar drawn by bazaarpage.cpp. */
bool open_bazaar(void)
{
	if (!bazaar_ready())
		return false;
	mods_recent_add(MOD_RECENT_TILE, T_BAZAAR, TILES[T_BAZAAR].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_BAZAAR;
	S.parent = -1;
	bazaar_open();
	return true;
}

/* View House drawn by housepage.cpp. */
bool open_house(void)
{
	if (!house_ready())
		return false;
	mods_recent_add(MOD_RECENT_TILE, T_VIEW_HOUSE,
			TILES[T_VIEW_HOUSE].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_HOUSE;
	S.parent = -1;
	house_open();
	return true;
}

/* Help Desk drawn by helppage.cpp. */
bool open_helpdesk(void)
{
	if (!helpdesk_ready())
		return false;
	mods_recent_add(MOD_RECENT_TILE, T_HELP_DESK, TILES[T_HELP_DESK].name);
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_HELP;
	S.parent = -1;
	helpdesk_open();
	return true;
}

/* Current Time drawn by timepage.cpp, from the Time key. */
bool open_time(void)
{
	if (!time_ready())
		return false;
	leave_screen();
	S.level = LEVEL_TIME;
	S.parent = -1;
	time_open();
	return true;
}

void add_row_recent(int sub, int i);

/* Row i of a list that opens our screen: Back returns to the list. */
bool open_row_screen(int sub, int i)
{
	int row = SUBS[sub].rows[i].row;

	if (sub == MOD_SUB_MACROS && row == MACRO_EDIT && macro_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_MACRO;
		S.parent = sub;
		macro_open();
		return true;
	}
	if (sub == MOD_SUB_MACROS && row == MACRO_EQSET && macro_sets_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_MACRO;
		S.parent = sub;
		macro_open();
		macro_show_sets();
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_STORAGE && open_house()) {
		S.parent = sub;
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_JOBS && job_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_JOB;
		S.parent = sub;
		job_open();
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_LAYOUT && layout_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_LAYOUT;
		S.parent = sub;
		layout_open();
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_GARDEN && garden_ready()) {
		/* Gardening shares Layout's screen, with no pad */
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_LAYOUT;
		S.parent = sub;
		garden_open();
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_REMODEL && remodel_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_REMODEL;
		S.parent = sub;
		remodel_open();
		return true;
	}
	if (sub == MOD_SUB_MOGHOUSE && row == MOG_POST && post_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_POST;
		S.parent = sub;
		post_open();
		return true;
	}
	if (sub == MOD_SUB_COMM && row == COMM_EMOTES && emote_ready()) {
		add_row_recent(sub, i);
		leave_screen();
		S.level = LEVEL_EMOTE;
		S.parent = sub;
		emote_open();
		return true;
	}
	return false;
}

/* A trade drawn by tradepage.cpp, in place of the game's trade window. */
void open_trade(void)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_TRADE;
	S.parent = -1;
	trade_open();
}

/* A shop drawn by shoppage.cpp, in place of the game's shop windows. */
void open_shop(void)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_SHOP;
	S.parent = -1;
	shoppage_open();
}

/* Merits, job points or a checked player, in place of the game's windows */
void open_char(void)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_CHAR;
	S.parent = -1;
	charpage_open();
}

/* The auction house, in place of the game's auction windows */
void open_auction(void)
{
	if (!S.open)
		open_sheet();
	leave_screen();
	S.level = LEVEL_AUCTION;
	S.parent = -1;
	auctionpage_open();
}

/* A row our screen shows: not Trust, not Ranged Atk. (the game's rows). */
bool act_row(int sub, int i)
{
	int row;

	if (sub != MOD_SUB_MAGIC && sub != MOD_SUB_ABILITIES)
		return false;
	if (i < 0)
		return act_ready();
	if (i >= sub_rows(sub))
		return false;
	row = SUBS[sub].rows[i].row;
	if (sub == MOD_SUB_MAGIC && row == MAGIC_TRUST)
		return false;
	if (sub == MOD_SUB_ABILITIES && row == ABILITY_RANGED)
		return false;
	return act_ready();
}

/* A Config row that is the game's or the host's page. */
void run_config_game(int page)
{
	close_sheet();
	if (!mods_sub_menu_row(MOD_SUB_CONFIG, CONFIG_ROWS[page].row))
		mods_game_main_menu();
}

/* Search and Friend List: our screens, in the sheet. */
bool run_social(int screen, int parent)
{
	if (!social_ready(screen))
		return false;
	if (screen == SOCIAL_SEARCH)
		mods_recent_add(MOD_RECENT_TILE, T_SEARCH,
				TILES[T_SEARCH].name);
	else if (screen == SOCIAL_FRIENDS)
		mods_recent_add(MOD_RECENT_TILE, RECENT_ROW + MOD_SUB_COMM * 32,
				"Communication / Friend List");
	if (!S.open)
		open_sheet();
	open_social(screen, parent);
	return true;
}

/* The comm list goes back from Friend List where the build runs it. */
int friends_parent(void)
{
	return mods_sub_menu_driven(MOD_SUB_COMM) ? MOD_SUB_COMM : -1;
}

void open_trusts(void)
{
	if (mods_blocks(MOD_BLOCK_TRUST_LIST))
		mods_request_open(MOD_BLOCK_TRUST_LIST);
	else
		mods_game_trust_list();
}

/* The game's own menu stands in for a row this build cannot run. */
void main_row(int page, int row)
{
	if (!mods_main_menu_row(page, row))
		mods_game_main_menu();
}

/* Mods that replace a window open it; otherwise the game's own row. */
void run_tile(int t)
{
	mods_recent_add(MOD_RECENT_TILE, t, tile_name(t));
	switch (t) {
	case T_EQUIP:
		/* Customization, whose lists the Monstrosity mod draws over */
		if (S.monster) {
			if (!mon_customize_fake())
				main_row(0, 2);
		} else if (!mods_blocks(MOD_BLOCK_EQUIP_WINDOW))
			main_row(0, 2);
		else if (!mods_equip_open())
			mods_request_open(MOD_BLOCK_EQUIP_WINDOW);
		break;
	case T_TRUSTS:
		open_trusts();
		break;
	case T_TRADE:
		/* its row uses the menu's own window: only the menu runs it */
		mods_game_main_menu();
		break;
	case T_MAP: {
		int own;

		mods_map_mode(mods_mog_house(&own));
		main_row(0, 12);
		break;
	}
	case T_LINKSHELL:
		S.linkshell = 0;
		main_row(0, 9);
		break;
	default:
		if (TILES[t].sub >= 0) {
			/* the game's sub-menu, when its rows cannot be run */
			if (!mods_sub_menu_row(TILES[t].sub, 0))
				mods_game_main_menu();
		} else {
			main_row(TILES[t].page, TILES[t].row);
		}
		break;
	}
}

void add_row_recent(int sub, int i)
{
	char text[48];

	snprintf(text, sizeof(text), "%s / %s", TILES[SUBS[sub].tile].name,
		 SUBS[sub].rows[i].label);
	mods_recent_add(MOD_RECENT_TILE, RECENT_ROW + sub * 32 + i, text);
}

void run_row(int sub, int i)
{
	const Entry *e = &SUBS[sub].rows[i];

	/*
	 * A Mog House row runs only in your own house. The main menu would
	 * stand in with its own rows, which the sheet's taps then hit.
	 */
	if (sub == MOD_SUB_MOGHOUSE) {
		if (!mog_fake() && mods_sub_menu_row(sub, e->row))
			add_row_recent(sub, i);
		else
			fprintf(stderr, "[moghouse] row %d (%s) not run\n",
				e->row, e->label);
		return;
	}
	add_row_recent(sub, i);
	if (sub == MOD_SUB_MAGIC && e->row == MAGIC_TRUST && S.trust_mod)
		open_trusts();
	else if (!mods_sub_menu_row(sub, e->row))
		mods_game_main_menu();
}

void run_recent(const RecentNow *r)
{
	int sub = (r->arg - RECENT_ROW) / 32, i = (r->arg - RECENT_ROW) % 32;

	if (r->kind == MOD_RECENT_EQSET) {
		if (mods_eqset_apply(r->arg))
			mods_recent_add(MOD_RECENT_EQSET, r->arg, r->text);
	} else if (r->kind != MOD_RECENT_TILE) {
		return;
	} else if (r->arg >= 0 && r->arg < NTILES) {
		if (!S.tiles[r->arg].grey)
			run_tile(r->arg);
	} else if (r->arg >= RECENT_ROW && sub < MOD_SUB_COUNT &&
		   i < sub_rows(sub)) {
		run_row(sub, i);
	}
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < MAX_SPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.list && S.press.kind == k && S.press.i == i;
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, float size = 12)
{
	float pad = P(4);

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(size),
		 ImVec2(a.x + pad, a.y + (b.y - a.y - text_h(size)) / 2),
		 b.x - a.x - 2 * pad, lit ? MOD_TEXT_DARK : MOD_TEXT, t, true);
	spot(k, i, a, b);
}

/* A count in a red pill, its right edge at x. */
void badge(ImDrawList *dl, float x, float y, int n)
{
	char t[8];
	float size = P(11), h = P(16), w;

	snprintf(t, sizeof(t), "%d", n > 99 ? 99 : n);
	w = SDL_max(h,
		    mod_font(1)->CalcTextSizeA(size, FLT_MAX, 0, t).x + P(8));
	dl->AddRectFilled(ImVec2(x - w, y), ImVec2(x, y + h), BADGE, h / 2);
	mod_text(dl, true, size, ImVec2(x - w, y + P(1)), w, MOD_TEXT, t, true);
}

void draw_tile(ImDrawList *dl, int t, ImVec2 a, ImVec2 b)
{
	const TileNow *n = &S.tiles[t];
	float pad = P(9), rx = b.x - pad;

	dl->AddRectFilled(a, b,
			  pressed(K_TILE, t) && !n->grey ? MOD_KEY_BG_DOWN :
							   TILE_BG);
	dl->AddRect(a, b, TILE_EDGE, 0, 0, P(1));
	if (n->badge > 0) {
		badge(dl, rx, a.y + P(7), n->badge);
		rx -= P(24);
	}
	mod_text(dl, false, P(12.5f), ImVec2(a.x + pad, a.y + P(8)),
		 rx - a.x - pad, n->grey ? MOD_TEXT_DIM : MOD_TEXT,
		 tile_name(t));
	if (n->sub[0])
		mod_text(dl, true, P(10.5f),
			 ImVec2(a.x + pad, b.y - P(8) - text_h(10.5f)),
			 b.x - a.x - 2 * pad,
			 n->grey ? MOD_TEXT_DIM :
			 n->hot	 ? MOD_TEXT :
				   DIM,
			 n->sub);
	spot(K_TILE, t, a, b);
}

/* One line of the last rows, under the grid. */
void draw_recent(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *const KINDS[3] = { "Menu", "Equip set", "Tell" };
	float x = a.x + P(70), pad = P(8), w = P(RECENT_W);

	mod_text(dl, true, P(11), ImVec2(a.x, (a.y + b.y - text_h(11)) / 2),
		 P(64), DIM, S.nrecent ? "RECENT" : "RECENT: NONE");
	for (int i = 0; i < S.nrecent && x + w <= b.x; ++i, x += w + P(GAP)) {
		const RecentNow *r = &S.recent[i];
		ImVec2 ra(x, a.y), rb(x + w, b.y);

		dl->AddRectFilled(ra, rb,
				  pressed(K_RECENT, i) ? MOD_KEY_BG_DOWN :
							 TILE_BG);
		dl->AddRect(ra, rb, TILE_EDGE, 0, 0, P(1));
		mod_text(dl, false, P(10), ImVec2(ra.x + pad, ra.y + P(5)),
			 w - 2 * pad, DIM,
			 r->kind >= 0 && r->kind < 3 ? KINDS[r->kind] : "");
		mod_text(dl, true, P(12),
			 ImVec2(ra.x + pad, rb.y - P(5) - text_h(12)),
			 w - 2 * pad, MOD_TEXT, r->text);
		spot(K_RECENT, i, ra, rb);
	}
}

void draw_grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = a.y + P(HEAD_H) + P(10), x = b.x, gap = P(GAP);
	float tw = (b.x - a.x - 5 * gap) / 6, th, room;

	dl->AddText(mod_font(1), P(13),
		    ImVec2(a.x, a.y + (P(HEAD_H) - text_h(13)) / 2), MOD_TEXT,
		    "MENU");
	key(dl, K_CLOSE, 0, ImVec2(x - P(80), a.y), ImVec2(x, a.y + P(KEY)),
	    "Close");
	x -= P(80) + gap;
	key(dl, K_GAME_MENU, 0, ImVec2(x - P(110), a.y),
	    ImVec2(x, a.y + P(KEY)), "Game menu");
	x -= P(110) + gap;
	/* Current Time: the 24th row, which only prints to the log */
	key(dl, K_TIME, 0, ImVec2(x - P(70), a.y), ImVec2(x, a.y + P(KEY)),
	    "Time");

	/* Recent takes a line under the grid when there is room for it */
	room = b.y - y - 3 * gap;
	th = SDL_min(P(TILE_H), (room - P(KEY) - P(10)) / 4);
	if (th < P(KEY))
		th = SDL_min(P(TILE_H), room / 4);
	for (int t = 0; t < NTILES; ++t) {
		float tx = a.x + (float)(t % 6) * (tw + gap);
		float ty = y + (float)(t / 6) * (th + gap);

		draw_tile(dl, t, ImVec2(tx, ty), ImVec2(tx + tw, ty + th));
	}
	y += 4 * th + 3 * gap + P(10);
	if (b.y - y >= P(KEY))
		draw_recent(dl, ImVec2(a.x, y), ImVec2(b.x, y + P(KEY)));
}

void draw_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static MenuRow rows[MAX_ROWS];
	static const char *side[NSIDE];
	const SubDef *d = &SUBS[S.level];
	char crumb[48];
	MenuListView v;

	for (int s = 0; s < NSIDE; ++s)
		side[s] = TILES[SUBS[s].tile].name;
	for (int i = 0; i < sub_rows(S.level) && i < MAX_ROWS; ++i) {
		const Entry *e = &d->rows[i];
		bool mod = S.level == MOD_SUB_MAGIC && e->row == MAGIC_TRUST &&
			   S.trust_mod;

		rows[i] = MenuRow{
			e->label, e->help, mod ? MENU_END_MOD : MENU_END_NAV,
			false,	  0,	   NULL,
			0
		};
		if (S.level == MOD_SUB_MOGHOUSE && e->row == MOG_OPEN) {
			rows[i].end = MENU_END_SWITCH;
			rows[i].value = S.mog_open;
		}
	}
	snprintf(crumb, sizeof(crumb), "Menu / %s", tile_name(d->tile));
	v.crumb = crumb;
	v.title = tile_name(d->tile);
	v.side_title = "Menu";
	v.side = side;
	v.nside = NSIDE;
	v.side_lit = S.level < NSIDE ? S.level : -1;
	v.rows = rows;
	v.nrows = SDL_min(sub_rows(S.level), (int)MAX_ROWS);
	menu_list_draw(&S.menu, dl, a, b, S.pt, &v);
}

void draw_config(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *names[CONFIG_PAGES], *helps[CONFIG_PAGES];
	int n = SDL_min(sub_rows(MOD_SUB_CONFIG), (int)CONFIG_PAGES);

	for (int i = 0; i < n; ++i) {
		names[i] = CONFIG_ROWS[i].label;
		helps[i] = CONFIG_ROWS[i].help;
	}
	config_draw(dl, a, b, S.pt, names, helps, n);
}

void draw_stat(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const char *names[MAX_ROWS], *helps[MAX_ROWS];
	int n = SDL_min(sub_rows(MOD_SUB_STATUS), (int)MAX_ROWS);

	for (int i = 0; i < n; ++i) {
		names[i] = STATUS_ROWS[i].label;
		helps[i] = STATUS_ROWS[i].help;
	}
	stat_draw(dl, a, b, S.pt, names, helps, n);
}

void draw_sheet(ImDrawList *dl, float w, float h)
{
	float cw = SDL_min(w - 2 * P(SIDE), P(900));
	float ch = SDL_min(h - 2 * P(TOP), P(560));
	ImVec2 a((w - cw) / 2, (h - ch) / 2), b(a.x + cw, a.y + ch);

	/* a tap outside the sheet closes it */
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h), SCRIM);
	spot(K_BACK, 0, ImVec2(0, 0), ImVec2(w, h));
	spot(K_SHEET, 0, a, b);
	if (social() >= 0)
		social_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_CONFIG)
		draw_config(dl, a, b);
	else if (S.level == LEVEL_ITEMS)
		items_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_ACT)
		act_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_STAT)
		draw_stat(dl, a, b);
	else if (S.level == LEVEL_PARTY)
		party_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_TRADE)
		trade_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_SHOP)
		shoppage_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_CHAR)
		charpage_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_AUCTION)
		auctionpage_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_LS)
		ls_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_JOURNAL)
		journal_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_SYNTH)
		synth_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_BAZAAR)
		bazaar_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_MACRO)
		macro_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_EMOTE)
		emote_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_HOUSE)
		house_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_TIME)
		time_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_HELP)
		helpdesk_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_JOB)
		job_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_POST)
		post_draw(dl, a, b, S.pt);
	else if (S.level == LEVEL_REMODEL)
		remodel_draw(dl, a, b, S.pt);
	else if (S.level >= 0)
		draw_list(dl, a, b);
	else
		draw_grid(dl, a, b);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[2];
	float kx, ky;
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	/* the map's boxes sit where other mods draw */
	mods_solo(&MOD_HUB,
		  S.open && (S.level == LEVEL_REGION || S.level == LEVEL_MAP ||
			     S.level == LEVEL_LAYOUT));
	if (!xi_game_char()) {
		mods_set_hits(&MOD_HUB, NULL, 0);
		return;
	}
	if (S.open && S.level == LEVEL_LAYOUT) {
		/* the game's windows stay tappable: only the pad is ours */
		layout_draw(dl, w, h, S.pt, &hits[0]);
		mods_set_hits(&MOD_HUB, hits, 1);
		return;
	}
	if (S.open && S.level == LEVEL_REGION) {
		/* the map is the game's: only its keys, and no Menu key */
		region_draw(dl, w, h, S.pt);
		hits[0] = mod_rect{ 0, 0, w, h };
		mods_set_hits(&MOD_HUB, hits, 1);
		return;
	}
	if (S.open && S.level == LEVEL_MAP) {
		map_draw(dl, w, h, S.pt);
		hits[0] = mod_rect{ 0, 0, w, h };
		mods_set_hits(&MOD_HUB, hits, 1);
		return;
	}
	if (S.open) {
		draw_sheet(dl, w, h);
		hits[n++] = mod_rect{ 0, 0, w, h };
	}
	/* another mod's sheet covers the key */
	if (S.open || !mods_sheet_up()) {
		kx = mod_side_key(w, h, MOD_SIDE_MENU).x;
		ky = mod_side_key(w, h, MOD_SIDE_MENU).y;
		key(dl, K_KEY, 0, ImVec2(kx, ky),
		    ImVec2(kx + P(KEY), ky + P(KEY)), "Menu", S.open, 11);
		if (S.tells > 0 && !S.open)
			badge(dl, kx - P(4), ky - P(4), S.tells);
		hits[n++] = mod_rect{ kx, ky, P(KEY), P(KEY) };
	}
	mods_set_hits(&MOD_HUB, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the backdrop comes first. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

/* Recent's "Tell from Name" (chat() below writes it). */
const char *tell_entry_name(const char *t)
{
	static const char FROM[] = "Tell from ";

	return strncmp(t, FROM, sizeof(FROM) - 1) ? t : t + sizeof(FROM) - 1;
}

void tap(const Spot *s)
{
	switch (s->kind) {
	case K_KEY:
		/* through the game's checks; the wrap asks for the sheet */
		if (S.open)
			close_sheet();
		else if (!mods_main_menu_key() && mods_main_menu_ok())
			open_sheet();
		break;
	case K_BACK:
	case K_CLOSE:
		close_sheet();
		break;
	case K_GAME_MENU:
		close_sheet();
		mods_game_main_menu();
		break;
	case K_TIME:
		if (open_time())
			break;
		close_sheet();
		main_row(1, 10);
		break;
	case K_TILE: {
		int t = s->i, sub;

		if (t < 0 || t >= NTILES || S.tiles[t].grey)
			break;
		if (t == T_SEARCH && run_social(SOCIAL_SEARCH, -1))
			break;
		if (t == T_ITEMS && items_ready()) {
			open_items();
			break;
		}
		if (t == T_PARTY && party_ready()) {
			open_party();
			break;
		}
		if (t == T_LINKSHELL && ls_ready()) {
			open_ls();
			break;
		}
		if (t == T_REGION && region_ready()) {
			open_region();
			break;
		}
		if (open_journal(t))
			break;
		if (t == T_SYNTHESIS && open_synth())
			break;
		if (t == T_MAP && open_map())
			break;
		if (t == T_BAZAAR && open_bazaar())
			break;
		if (t == T_VIEW_HOUSE && open_house())
			break;
		if (t == T_HELP_DESK && open_helpdesk())
			break;
		if (t == T_TRADE && trade_fake_start()) {
			open_trade();
			break;
		}
		sub = TILES[t].sub;
		if (t == T_STATUS && stat_ready()) {
			open_stat(STAT_STATUS);
			break;
		}
		if (act_row(sub, -1)) {
			open_act(sub, -1);
			break;
		}
		if (sub == MOD_SUB_CONFIG && config_ready()) {
			open_config(CONFIG_GAMEPLAY);
			break;
		}
		if (sub >= 0 && mods_sub_menu_driven(sub)) {
			open_list(sub);
			break;
		}
		close_sheet();
		run_tile(t);
		break;
	}
	case K_RECENT: {
		const RecentNow *r;

		if (s->i < 0 || s->i >= S.nrecent)
			break;
		r = &S.recent[s->i];
		if (r->kind == MOD_RECENT_TELL &&
		    run_social(SOCIAL_MESSAGES, -1)) {
			social_open_tells(tell_entry_name(r->text));
			break;
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_SEARCH &&
		    run_social(SOCIAL_SEARCH, -1))
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_ITEMS &&
		    items_ready()) {
			open_items();
			break;
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_PARTY &&
		    !S.tiles[T_PARTY].grey && party_ready()) {
			open_party();
			break;
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_LINKSHELL &&
		    ls_ready()) {
			open_ls();
			break;
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_REGION &&
		    region_ready()) {
			open_region();
			break;
		}
		if (r->kind == MOD_RECENT_TILE && open_journal(r->arg))
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_SYNTHESIS &&
		    open_synth())
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_MAP && open_map())
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_BAZAAR &&
		    open_bazaar())
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_VIEW_HOUSE &&
		    open_house())
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg == T_HELP_DESK &&
		    open_helpdesk())
			break;
		if (r->kind == MOD_RECENT_TILE &&
		    r->arg == RECENT_ROW + MOD_SUB_COMM * 32 &&
		    run_social(SOCIAL_FRIENDS, friends_parent()))
			break;
		if (r->kind == MOD_RECENT_TILE && r->arg >= RECENT_ROW) {
			int sub = (r->arg - RECENT_ROW) / 32;
			int i = (r->arg - RECENT_ROW) % 32;

			if (sub < MOD_SUB_COUNT && act_row(sub, i)) {
				open_act(sub, i);
				break;
			}
			if (sub < MOD_SUB_COUNT && i < sub_rows(sub) &&
			    open_row_screen(sub, i))
				break;
			if (sub == MOD_SUB_STATUS &&
			    i < sub_rows(MOD_SUB_STATUS) && stat_ready() &&
			    !stat_direct(i + 1)) {
				open_stat(i + 1);
				break;
			}
		}
		if (r->kind == MOD_RECENT_TILE && r->arg == T_STATUS &&
		    stat_ready()) {
			open_stat(STAT_STATUS);
			break;
		}
		if (r->kind == MOD_RECENT_TILE && config_ready() &&
		    r->arg >= RECENT_ROW + MOD_SUB_CONFIG * 32 &&
		    r->arg < RECENT_ROW + MOD_SUB_CONFIG * 32 +
				     sub_rows(MOD_SUB_CONFIG)) {
			open_config(r->arg - RECENT_ROW - MOD_SUB_CONFIG * 32);
			break;
		}
		close_sheet();
		run_recent(r);
		break;
	}
	default:
		break;
	}
}

bool mog_row(int i);

void list_tap(int kind, int i)
{
	switch (kind) {
	case MENU_TAP_BACK:
		go_back();
		break;
	case MENU_TAP_CLOSE:
		close_sheet();
		break;
	case MENU_TAP_SIDE:
		if (i < 0 || i >= NSIDE || i == S.level)
			break;
		if (i == MOD_SUB_CONFIG && config_ready()) {
			open_config(CONFIG_GAMEPLAY);
			break;
		}
		if (act_row(i, -1)) {
			open_act(i, -1);
			break;
		}
		if (i == MOD_SUB_STATUS && stat_ready()) {
			open_stat(STAT_STATUS);
			break;
		}
		if (mods_sub_menu_driven(i)) {
			open_list(i);
			break;
		}
		close_sheet();
		run_tile(SUBS[i].tile);
		break;
	case MENU_TAP_ROW: {
		int sub = S.level;

		if (sub < 0 || sub >= MOD_SUB_COUNT || i < 0 ||
		    i >= sub_rows(sub))
			break;
		if (sub == MOD_SUB_MOGHOUSE && mog_row(i))
			break;
		if (sub == MOD_SUB_COMM &&
		    SUBS[sub].rows[i].row == COMM_FRIENDS &&
		    run_social(SOCIAL_FRIENDS, MOD_SUB_COMM))
			break;
		if (open_row_screen(sub, i))
			break;
		if (sub == MOD_SUB_CONFIG && config_ready()) {
			open_config(i);
			break;
		}
		if (act_row(sub, i)) {
			open_act(sub, i);
			break;
		}
		if (sub == MOD_SUB_STATUS && stat_ready() &&
		    !stat_direct(i + 1)) {
			open_stat(i + 1);
			break;
		}
		close_sheet();
		run_row(sub, i);
		break;
	}
	default:
		break;
	}
}

/* A Mog House row that stays in the list: true when it was taken. */
bool mog_row(int i)
{
	int row = SUBS[MOD_SUB_MOGHOUSE].rows[i].row;

	/* rows with a screen of ours open it, in fake mode too */
	if ((row == MOG_STORAGE && house_ready()) ||
	    (row == MOG_JOBS && job_ready()) ||
	    (row == MOG_POST && post_ready()) ||
	    (row == MOG_REMODEL && remodel_ready()) ||
	    (row == MOG_LAYOUT && layout_ready()) ||
	    (row == MOG_GARDEN && garden_ready()))
		return false;
	if (mog_fake()) {
		fprintf(stderr, "[moghouse] row %d (%s)\n", row,
			MOG_ROWS[i].label);
		return true;
	}
	if (row != MOG_OPEN)
		return false;
	/* the row toggles in place; its menu is not wanted over the sheet */
	add_row_recent(MOD_SUB_MOGHOUSE, i);
	if (mods_sub_menu_row(MOD_SUB_MOGHOUSE, row) == 2)
		mods_sub_menu_close(MOD_SUB_MOGHOUSE);
	return true;
}

void items_tap(int t)
{
	switch (t) {
	case ITEMS_BACK:
		go_back();
		break;
	case ITEMS_CLOSE:
		close_sheet();
		break;
	case ITEMS_EQUIP:
		close_sheet();
		run_tile(T_EQUIP);
		break;
	case ITEMS_GAME:
		close_sheet();
		main_row(TILES[T_ITEMS].page, TILES[T_ITEMS].row);
		break;
	default:
		break;
	}
}

void act_tap(int t)
{
	int sub = act_sub(), i = act_list();

	switch (t) {
	case ACT_BACK:
		go_back();
		break;
	case ACT_CLOSE:
		close_sheet();
		break;
	case ACT_TRUSTS:
		close_sheet();
		open_trusts();
		break;
	case ACT_GAME:
		close_sheet();
		run_row(sub, i);
		break;
	default:
		break;
	}
}

void stat_tap(int t)
{
	int p = stat_go();

	switch (t) {
	case STAT_BACK:
		go_back();
		break;
	case STAT_CLOSE:
		close_sheet();
		break;
	case STAT_GAME:
		close_sheet();
		if (p > 0 && p <= sub_rows(MOD_SUB_STATUS))
			run_row(MOD_SUB_STATUS, p - 1);
		break;
	default:
		break;
	}
}

void party_tap(int t)
{
	switch (t) {
	case PARTY_BACK:
		go_back();
		break;
	case PARTY_CLOSE:
		close_sheet();
		break;
	case PARTY_GAME:
		close_sheet();
		mods_party_window(party_game());
		break;
	case PARTY_SEARCH:
		if (!social_ready(SOCIAL_SEARCH))
			break;
		leave_screen();
		S.level = LEVEL_SOCIAL + SOCIAL_SEARCH;
		S.parent = LEVEL_PARTY;
		social_open(SOCIAL_SEARCH);
		social_search_seeking();
		break;
	default:
		break;
	}
}

void pointer(int id, int phase, float x, float y)
{
	int i = -1, t;

	if (S.open && S.level == LEVEL_LAYOUT) {
		t = layout_pointer(id, phase, x, y);
		if (t == LAYOUT_BACK)
			go_back();
		else if (t == LAYOUT_CLOSE)
			close_sheet();
		return;
	}
	if (S.open && S.level == LEVEL_REGION) {
		t = region_pointer(id, phase, x, y);
		if (t == REGION_BACK)
			go_back();
		else if (t == REGION_CLOSE)
			close_sheet();
		return;
	}
	if (S.open && S.level == LEVEL_MAP) {
		t = map_pointer(id, phase, x, y);
		if (t == MAP_BACK)
			go_back();
		else if (t == MAP_CLOSE)
			close_sheet();
		return;
	}
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id;
		/* the sheet's inside belongs to the list when one is shown */
		S.list = S.level >= 0 && s && s->kind == K_SHEET;
		S.press = s && !S.list ? *s : Spot{};
		if (S.list && social() >= 0)
			social_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_CONFIG)
			config_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_ITEMS)
			items_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_ACT)
			act_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_STAT)
			stat_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_PARTY)
			party_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_TRADE)
			trade_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_SHOP)
			shoppage_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_CHAR)
			charpage_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_AUCTION)
			auctionpage_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_LS)
			ls_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_JOURNAL)
			journal_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_SYNTH)
			synth_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_BAZAAR)
			bazaar_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_MACRO)
			macro_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_EMOTE)
			emote_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_HOUSE)
			house_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_TIME)
			time_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_HELP)
			helpdesk_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_JOB)
			job_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_POST)
			post_pointer(id, phase, x, y);
		else if (S.list && S.level == LEVEL_REMODEL)
			remodel_pointer(id, phase, x, y);
		else if (S.list)
			menu_list_pointer(&S.menu, id, phase, x, y, &i);
		return;
	}
	if (id != S.held)
		return;
	if (S.list && social() >= 0) {
		t = social_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == SOCIAL_BACK)
			go_back();
		else if (t == SOCIAL_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_ITEMS) {
		t = items_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		items_tap(t);
		return;
	}
	if (S.list && S.level == LEVEL_ACT) {
		t = act_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		act_tap(t);
		return;
	}
	if (S.list && S.level == LEVEL_STAT) {
		t = stat_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		stat_tap(t);
		return;
	}
	if (S.list && S.level == LEVEL_PARTY) {
		t = party_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		party_tap(t);
		return;
	}
	if (S.list && S.level == LEVEL_LS) {
		t = ls_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == LS_BACK)
			go_back();
		else if (t == LS_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_JOURNAL) {
		t = journal_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == JOURNAL_BACK)
			go_back();
		else if (t == JOURNAL_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_SYNTH) {
		t = synth_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == SYNTH_BACK)
			go_back();
		else if (t == SYNTH_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_JOB) {
		t = job_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == JOB_BACK)
			go_back();
		else if (t == JOB_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_REMODEL) {
		t = remodel_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == REMODEL_BACK)
			go_back();
		else if (t == REMODEL_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_POST) {
		t = post_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == POST_BACK) {
			go_back();
		} else if (t == POST_CLOSE) {
			close_sheet();
		} else if (t == POST_GAME) {
			close_sheet();
		}
		return;
	}
	if (S.list && S.level == LEVEL_HOUSE) {
		t = house_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == HOUSE_BACK)
			go_back();
		else if (t == HOUSE_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_TIME) {
		t = time_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == TIME_BACK)
			go_back();
		else if (t == TIME_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_HELP) {
		t = helpdesk_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == HELPDESK_BACK)
			go_back();
		else if (t == HELPDESK_CLOSE)
			close_sheet();
		else if (t == HELPDESK_CONFIG)
			open_list(MOD_SUB_CONFIG);
		return;
	}
	if (S.list && S.level == LEVEL_BAZAAR) {
		t = bazaar_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == BAZAAR_BACK)
			go_back();
		else if (t == BAZAAR_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_MACRO) {
		t = macro_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == MACRO_BACK)
			go_back();
		else if (t == MACRO_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_EMOTE) {
		t = emote_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == EMOTE_BACK)
			go_back();
		else if (t == EMOTE_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_TRADE) {
		t = trade_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == TRADE_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_SHOP) {
		t = shoppage_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == SHOP_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_CHAR) {
		t = charpage_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == CHARPAGE_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_AUCTION) {
		t = auctionpage_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == AUCTION_CLOSE)
			close_sheet();
		return;
	}
	if (S.list && S.level == LEVEL_CONFIG) {
		t = config_pointer(id, phase, x, y);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		if (t == CONFIG_BACK)
			go_back();
		else if (t == CONFIG_CLOSE)
			close_sheet();
		else if (t == CONFIG_GAME)
			run_config_game(config_page());
		return;
	}
	if (S.list) {
		t = menu_list_pointer(&S.menu, id, phase, x, y, &i);
		if (phase == MOD_MOVE)
			return;
		S.held = -1;
		S.list = false;
		list_tap(t, i);
		return;
	}
	if (phase == MOD_MOVE)
		return;
	Spot p = S.press;

	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (!on) {
		leave_screen();
		S.open = false;
		S.level = -1;
		S.held = -1;
		S.list = false;
		menu_list_reset(&S.menu);
	}
}

void frame(void)
{
	char name[17], line[32];
	bool char_up, auction_up;

	macro_watch();
	sendio_frame();
	aucbid_frame();
	winlog_frame();
	if (mods_take_open(MOD_BLOCK_MAIN_MENU)) {
		/* the menu key again closes it, as it closes the game's menu */
		if (S.open)
			close_sheet();
		else if (mods_main_menu_ok())
			open_sheet();
	}
	if (mon_take_abilities() && act_ready())
		open_monster();
	if (mods_take_friends() && mods_main_menu_ok())
		run_social(SOCIAL_FRIENDS, friends_parent());
	if (mods_take_search(name, sizeof(name))) {
		if (mods_main_menu_ok() && run_social(SOCIAL_SEARCH, -1)) {
			social_search_name(name);
		} else {
			snprintf(line, sizeof(line), "/search %s", name);
			xi_chat_queue(1, line);
		}
	}
	/*
	 * Escape lets go of the sheet with no one else holding it. In a list
	 * or a screen it goes back one level instead of closing.
	 */
	if (S.open && !mods_sheet_held(&MOD_HUB)) {
		if (S.level >= 0 && mods_sheet_held(NULL)) {
			if (S.level == LEVEL_ITEMS) {
				if (!items_escape())
					go_back();
			} else if (S.level == LEVEL_ACT) {
				if (!act_escape())
					go_back();
			} else if (S.level == LEVEL_PARTY) {
				if (!party_escape())
					go_back();
			} else if (S.level == LEVEL_LS) {
				if (!ls_escape())
					go_back();
			} else if (S.level == LEVEL_MAP) {
				if (map_back() != MAP_STAY)
					go_back();
			} else if (S.level == LEVEL_REGION ||
				   S.level == LEVEL_LAYOUT) {
				go_back();
			} else if (S.level == LEVEL_POST) {
				if (!post_escape())
					go_back();
			} else if (S.level == LEVEL_HELP) {
				if (!helpdesk_escape())
					go_back();
			} else if (S.level == LEVEL_TRADE) {
				/* Escape on the game's window cancels the trade */
				if (!trade_escape()) {
					trade_cancel();
					close_sheet();
					return;
				}
			} else if (S.level == LEVEL_SHOP ||
				   S.level == LEVEL_CHAR ||
				   S.level == LEVEL_AUCTION) {
				/* their frames read it from the keyboard ring */
			} else if (social() < 0 || !social_escape()) {
				go_back();
			}
			S.held = -1;
			S.list = false;
			mods_sheet_claim(&MOD_HUB);
		} else {
			leave_screen();
			S.open = false;
			S.level = -1;
		}
	}
	if (!S.open)
		mods_sheet_release(&MOD_HUB);
	if (!xi_game_char()) {
		close_sheet();
		return;
	}
	/* a trade opens its screen, over whatever the sheet shows */
	if (S.level != LEVEL_TRADE && trade_ready() && trade_active())
		open_trade();
	if (S.open && S.level == LEVEL_TRADE && !trade_active())
		close_sheet();
	/* a shop opens its screen, as a trade does */
	if (S.level != LEVEL_TRADE && S.level != LEVEL_SHOP &&
	    shoppage_ready() && shoppage_active())
		open_shop();
	if (S.open && S.level == LEVEL_SHOP && !shoppage_active())
		close_sheet();
	/* the merit, job point and check windows open their screen too */
	char_up = charpage_ready() && charpage_active();
	if (S.level != LEVEL_TRADE && S.level != LEVEL_SHOP &&
	    S.level != LEVEL_CHAR && char_up)
		open_char();
	if (S.open && S.level == LEVEL_CHAR && !char_up)
		close_sheet();
	/*
	 * Region Info's map opened by a command or a macro: its screen
	 * gives it the touch keys, a close among them.
	 */
	if (S.region_hold > 0)
		--S.region_hold;
	else if (!S.open && region_ready() && mods_region_row() >= 0 &&
		 !game_region())
		open_region_screen();
	/* the area map /map or a macro opened: the map screen */
	else if (!S.open && map_ready() && map_shown() && !game_map())
		open_map();
	/* and the auction house's */
	auction_up = auctionpage_ready() && auctionpage_active();
	if (S.level != LEVEL_TRADE && S.level != LEVEL_AUCTION && auction_up)
		open_auction();
	if (S.open && S.level == LEVEL_AUCTION && !auction_up)
		close_sheet();
	if (S.open && S.level != LEVEL_TRADE && S.level != LEVEL_SHOP &&
	    S.level != LEVEL_CHAR && S.level != LEVEL_AUCTION &&
	    !mods_main_menu_ok())
		close_sheet();
	if (S.open)
		refresh();
	if (S.open && social() >= 0)
		social_frame();
	if (S.open && S.level == LEVEL_ITEMS) {
		if (items_ready())
			items_frame();
		else
			go_back();
	}
	if (S.open && S.level == LEVEL_ACT) {
		if (act_ready())
			act_frame();
		else
			go_back();
	}
	if (S.open && S.level == LEVEL_STAT) {
		if (stat_ready())
			stat_frame();
		else
			go_back();
	}
	if (S.open && S.level == LEVEL_PARTY) {
		if (party_ready())
			party_frame();
		else
			go_back();
	}
	if (S.open && S.level == LEVEL_TRADE)
		trade_frame();
	if (S.open && S.level == LEVEL_SHOP && shoppage_frame() == SHOP_CLOSE)
		close_sheet();
	if (S.open && S.level == LEVEL_CHAR &&
	    charpage_frame() == CHARPAGE_CLOSE)
		close_sheet();
	if (S.open && S.level == LEVEL_AUCTION &&
	    auctionpage_frame() == AUCTION_CLOSE)
		close_sheet();
	if (S.open && S.level == LEVEL_LS) {
		if (ls_ready())
			ls_frame();
		else
			go_back();
	}
	if (S.open && S.level == LEVEL_REGION && region_frame() != REGION_STAY)
		go_back();
	if (S.open && S.level == LEVEL_LAYOUT && layout_frame() != LAYOUT_STAY)
		go_back();
	if (S.open && S.level == LEVEL_JOURNAL)
		journal_frame();
	if (S.open && S.level == LEVEL_MAP && map_frame() != MAP_STAY)
		go_back();
	if (S.open && S.level == LEVEL_SYNTH)
		synth_frame();
	if (S.open && S.level == LEVEL_BAZAAR)
		bazaar_frame();
	if (S.open && S.level == LEVEL_HOUSE)
		house_frame();
	if (S.open && S.level == LEVEL_JOB)
		job_frame();
	if (S.open && S.level == LEVEL_POST)
		post_frame();
	if (S.open && S.level == LEVEL_HELP &&
	    helpdesk_frame() == HELPDESK_BACK)
		go_back();
	if (S.open && S.level == LEVEL_REMODEL)
		remodel_frame();
	if (S.open && S.level == LEVEL_TIME)
		time_frame();
	if (S.open && S.level == LEVEL_MACRO)
		macro_frame();
	if (S.open && S.level == LEVEL_EMOTE && emote_frame() != EMOTE_STAY)
		go_back();
	if (S.open && S.level == LEVEL_CONFIG) {
		if (config_ready())
			config_frame();
		else
			go_back();
	}
}

/* "Name>> text" for a tell to you. */
void tell_name(const char *t, char *out, size_t cap)
{
	const char *gt = strstr(t, ">>");
	size_t n;

	out[0] = 0;
	if (!gt || gt == t)
		return;
	n = SDL_min((size_t)(gt - t), cap - 1);
	memcpy(out, t, n);
	out[n] = 0;
	while (n && out[n - 1] == ' ')
		out[--n] = 0;
}

/* Tells and linkshell lines, counted until you look. */
void chat(int mode, const char *text)
{
	char line[160], name[40], entry[48];

	social_chat(mode, text);
	stat_chat(mode, text);
	if (mode == 14 || mode == 214) {
		++S.linkshell;
		return;
	}
	if (mode != 12)
		return;
	if (!S.open)
		++S.tells;
	res_utf8(text, (size_t)-1, line, sizeof(line), 0);
	tell_name(line, name, sizeof(name));
	if (!name[0])
		return;
	snprintf(entry, sizeof(entry), "Tell from %s", name);
	mods_recent_add(MOD_RECENT_TELL, 0, entry);
}

} // namespace

extern "C" const struct mod MOD_HUB = {
	"hub",
	"Main menu",
	"The game's main menu as one touch sheet, with its sub-menus as lists. Opens in place of the game's main menu.",
	1u << MOD_BLOCK_MAIN_MENU,
	on,
	frame,
	draw,
	pointer,
	chat,
};
