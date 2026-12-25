/*
 * The game's small row menus. See rowsio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). Every window's input is at vtable +0x18 and takes (event,
 * row): 5 confirms, 6 cancels.
 *
 * The treasure pool "loot" [0x105793cc] keeps 10 rows of 0x20 at +0x1c,
 * and how many at word +0x15c: the item word at +0, the stack byte at +2,
 * your lot word at +4 (0 none, 0xffff passed), the holder's name at +0xc
 * and the highest lot word at +0x1c. A confirm takes its row from the
 * event, from 1, and opens "lootope" [0x105793d4] for it, with the row at
 * word +0x15e. lootope's row 1 lots and row 2 passes; it ignores a cancel,
 * so its window is closed by name. A cancel on loot closes both.
 *
 * The mount list [0x10668328] and the event item picker [0x1066838c]
 * share a list base: the rows at [+0x20], 8 apart, how many at +0x40 and
 * the cursor at +0x30, from 0, set by 0x102232a0. A confirm takes the
 * cursor's row.
 *
 * Mount rows hold a mount id. 0x10227cb0 and 0x10227cf0 give its name and
 * help line, and 0x10228490 is nonzero for one the game refuses. The list
 * runs while +0x64 is 0.
 *
 * The item picker's step is at +0x90: 1 lists the kinds, 2 the items of
 * one. A kind row holds an index into the table 0x101556b0 returns, an
 * item row a record with the index at word +4. 0x10155c10 names an index;
 * a kind's name starts with '-'. A cancel on the items goes back to the
 * kinds.
 *
 * An event's choice of options is "query" [0x10579618]. Its options are
 * a list at +0x14 (links: +0 next, +0x10 the option), how many at +0x24:
 * the text at +4. The question is at +0x38, the first option shown at
 * word +0x32, 3 shown. A confirm takes row from 1 counted from the first
 * shown. A cancel works only while byte [0x10486c20] is 1; otherwise the
 * game plays its error sound. While word [[+8]+0x56] is above 0 the
 * window still moves and takes no input.
 *
 * The Mog House door "mogdoor" [0x10664394] (2026-12-03 input 0x101d7c00,
 * draw 0x101d7970) has the title 9/0x45 and four rows: 9/0xb8, 9/0x46
 * (9/0xf1 when 0x101cd760 is 0), 9/0x125, dim while byte +0x1a is 0, and
 * 9/0xb9. Row 3 turns it into a list of areas while byte +0x18 is set:
 * text 0x14 ids at [+0x1c], words up to a 0. Area 0x118 is dim while
 * byte +0x19 is 0. Its input takes a confirm with the row, from 1; a
 * cancel goes back from the areas, else closes.
 *
 * The Mog House style list "roomlist" [0x10664398] (input 0x101d81e0 at
 * vtable +0x58, on the cursor's row: cursor word +0x4c of [+8] plus
 * scroll word +0x1e, less 1) has five rows: 0xc/0x1c2, then 0xc/0x1be
 * to 0xc/0x1c1. The last is dim while byte +0x51 is 0. A confirm on rows
 * 1 to 4 asks 0xc/0x1c3, which the yes/no card answers.
 *
 * The count window answers to its callback, so the one a trade to an NPC
 * opens (0x1013aca0) is told from the shop's and the Delivery Box's.
 *
 * The Friend List's online status "olstat" [0x10664848] (input
 * 0x101ed3e0) has the title 0xd/81 and rows 0xe/362, 363 and 365. The
 * current one, from 0, is at +0x14. Its input sets the status on a
 * confirm but closes on neither event, so it is closed by name.
 *
 * The equipment's storage picker "mnstorag" [0x10579358] (input
 * 0x101361f0) has the title 0xd/169 and nine rows: the inventory and the
 * eight wardrobes, bags 0, 8 and 10 to 16. A wardrobe's row is dim while
 * its byte at [0x104e0f48] + 0x19891 + bag is 0. Both events close it.
 *
 * Level Sync "levelsyn" [0x1066556c] (title 0xd/149) is the item list's
 * class: rows at [+0x38], 0x54 apart, how many at word +0x20, the first
 * shown at word +0x1e, the cursor at word [[+8]+0x4c]. A row's +0x48 is
 * a person of the search results (name +8, job byte +0x21, level byte
 * +0x26, flags +0x34). A row is dim below level 10 or with flag 0x4000.
 * A confirm on the cursor's row asks 0xa/0x71 (sync) or 0xa/0x72 (end
 * it) on the game's yes or no. vtable +0x74 closes it.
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
#include "mods.h"
#include "rowsio.h"
#include "yesnoio.h"
#include "../svc/res.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_MENU_MGR) && \
	defined(FFXI_MODS_LOOT) && defined(FFXI_MODS_LOOT_CHOICE) &&  \
	defined(FFXI_MODS_MENU_CLOSE)
#define LOOT 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_LIST_SELECT)
#if defined(FFXI_MODS_MOUNT) && defined(FFXI_MODS_MOUNT_NAME) && \
	defined(FFXI_MODS_MOUNT_HELP) && defined(FFXI_MODS_MOUNT_REFUSED)
#define MOUNT 1
#endif
#if defined(FFXI_MODS_EVITEM) && defined(FFXI_MODS_EVITEM_TABLE) && \
	defined(FFXI_MODS_EVITEM_NAME)
#define EVITEM 1
#endif
#endif

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_DOOR) && \
	defined(FFXI_MODS_DOOR_TOWN)
#define DOOR 1
#endif

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_REMODEL_LIST)
#define ROOM 1
#endif

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_ONLINE_STATUS) && \
	defined(FFXI_MODS_MENU_MGR) && defined(FFXI_MODS_MENU_CLOSE)
#define ONLINE 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_BAG_MENU) && \
	defined(FFXI_MODS_ZONE_INFO)
#define BAG 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_LEVEL_SYNC)
#define SYNC 1
#endif

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_QUERY) && \
	defined(FFXI_MODS_QUERY_CANCEL_OK)
#define EVENT 1
#endif

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum {
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	VT_INPUT = 0x18,
	DIK_ESCAPE = 0x01,
	LOOT_ROWS = 0x1c,
	LOOT_ROW_SIZE = 0x20,
	LOOT_COUNT = 0x15c,
	LOOT_CHOSEN = 0x15e,
	LR_ITEM = 0x0,
	LR_STACK = 0x2,
	LR_LOT = 0x4,
	LR_WHO = 0xc,
	LR_BEST = 0x1c,
	LOT_PASSED = 0xffff,
	LIST_ROWS = 0x20,
	LIST_CURSOR = 0x30,
	LIST_COUNT = 0x40,
	LIST_ROW_SIZE = 8,
	MOUNT_MODE = 0x64,
	EV_STEP = 0x90,
	EV_KINDS = 1,
	EV_ITEMS = 2,
	EV_RECORD_INDEX = 4,
	LOOT_MAX = 10,
	ROW_LOT = 1,
	ROW_PASS = 2,
	Q_OPTIONS = 0x14,
	Q_COUNT = 0x24,
	Q_CURSOR = 0x30,
	Q_TOP = 0x32,
	Q_PROMPT = 0x38,
	Q_MOVING = 0x56,
	LINK_ITEM = 0x10,
	WIN_MENU = 0x8,
	CAT_LABEL = 9,
	CAT_HELP = 0xe,
	CAT_TITLE = 0xd,
	CAT_QUESTION = 0xa,
	CAT_AREA = 0x14,
	D_TITLE = 0x45,
	D_ROW1 = 0xb8,
	D_ROW2 = 0x46,
	D_ROW2_ELSE = 0xf1,
	D_ROW3 = 0x125,
	D_ROW4 = 0xb9,
	D_AREAS = 0x18,
	D_LOCKED_OK = 0x19,
	D_ROW3_OK = 0x1a,
	D_LIST = 0x1c,
	D_LOCKED = 0x118,
	D_TOP = 1,
	D_LIST_STEP = 2,
	D_LIST_ROW = 3, /* "Select an area to exit to." */
	CAT_ASK = 0xc,
	R_FIRST = 0x1c2,
	R_ASK = 0x1c3, /* "Make changes?" */
	R_STYLE = 0x1be,
	R_ROWS = 5,
	R_LAST_OK = 0x51,
	R_HANDLER = 0x58,
	R_SCROLL = 0x1e,
	WIN_CURSOR = 0x4c,
	OPT_TEXT = 0x4,
	OPT_TEXT_MAX = 0x80,
	ON_TITLE = 81,
	ON_NOW = 0x14,
	BAG_TITLE = 169,
	BAG_OWNED = 0x19891,
	BAG_ROWS = 9,
	SYNC_TITLE = 149,
	SYNC_CLOSE = 0x74,
	SL_ROWS = 0x38,
	SL_COUNT = 0x20,
	SL_TOP = 0x1e,
	SL_ROW_SIZE = 0x54,
	SL_ENTRY = 0x48,
	SP_NAME = 0x8,
	SP_JOB = 0x21,
	SP_LEVEL = 0x26,
	SP_FLAGS = 0x34,
	SP_NO_SYNC = 0x4000,
	SYNC_LOWEST = 10,
	SYNC_ASK = 0x71,
	/* ms before a closed fake shows again */
	FAKE_AGAIN = 5000,
};

/* olstat's rows (help 0xe) */
static const int ONLINE_ROWS[] = { 362, 363, 365 };
/* mnstorag's rows (help 0xe) and their bags */
static const int BAG_TEXT[BAG_ROWS] = { 803,  804,  993,  994, 995,
					1062, 1063, 1064, 1065 };
static const int BAG_OF[BAG_ROWS] = { 0, 8, 10, 11, 12, 13, 14, 15, 16 };

static struct {
	int read, kind, choose, sub, count, most;
	uint64_t back;
} fake;

static unsigned int serial;
static int last_kind;

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_ROWS");

		fake.read = 1;
		fake.choose = -1;
		fake.sub = EV_KINDS;
		fake.count = 1;
		fake.most = 12;
		if (!v)
			return 0;
		fake.kind = !strcmp(v, "loot")	 ? ROWS_LOOT :
			    !strcmp(v, "mount")	 ? ROWS_MOUNT :
			    !strcmp(v, "evitem") ? ROWS_EVITEM :
			    !strcmp(v, "count")	 ? ROWS_COUNT :
			    !strcmp(v, "event")	 ? ROWS_EVENT :
			    !strcmp(v, "door")	 ? ROWS_DOOR :
			    !strcmp(v, "room")	 ? ROWS_ROOM :
			    !strcmp(v, "online") ? ROWS_ONLINE :
			    !strcmp(v, "bag")	 ? ROWS_BAG :
			    !strcmp(v, "sync")	 ? ROWS_SYNC :
						   ROWS_NONE;
	}
	return fake.kind != ROWS_NONE;
}

/* The fake closes, as the game's menu does, and shows again later. */
static void fake_close(void)
{
	fake.back = SDL_GetTicks() + FAKE_AGAIN;
	fake.choose = -1;
	fake.sub = EV_KINDS;
	fprintf(stderr, "[rows] fake closed\n");
}

static void online_rows(struct rows *out, int now)
{
	mods_game_string(CAT_TITLE, ON_TITLE, out->prompt, sizeof(out->prompt));
	for (int i = 0; i < (int)ARRAY_SIZE(ONLINE_ROWS); ++i)
		mods_game_string(CAT_HELP, ONLINE_ROWS[i],
				 out->row[out->n++].text, ROWS_TEXT);
	out->cursor = now;
}

/*
 * owned: the zone object's bag bytes. NULL is the fake, whose last three
 * wardrobes are locked.
 */
static void bag_rows(struct rows *out, const uint32_t *owned)
{
	mods_game_string(CAT_TITLE, BAG_TITLE, out->prompt,
			 sizeof(out->prompt));
	for (int i = 0; i < BAG_ROWS; ++i) {
		struct rows_row *r = &out->row[out->n++];

		mods_game_string(CAT_HELP, BAG_TEXT[i], r->text, ROWS_TEXT);
		r->id = (unsigned int)BAG_OF[i];
		r->dim = 0;
		if (!owned)
			r->dim = i >= BAG_ROWS - 3;
		else if (i >= 2)
			r->dim = !rd8(*owned + BAG_OWNED + (uint32_t)BAG_OF[i]);
	}
}

/* A person's job, as the game abbreviates it, and level. */
static void sync_help(struct rows_row *r, int job, int level)
{
	const ResJob *j = res_job((uint32_t)job);

	snprintf(r->help, sizeof(r->help), "%s %d",
		 j && j->abbr[0] ? j->abbr[0] : "", level);
	r->dim = level < SYNC_LOWEST;
}

static void fake_rows(struct rows *out)
{
	static const unsigned int items[] = { 4112, 4128, 13014, 17318 };

	if (fake.back && SDL_GetTicks() < fake.back)
		return;
	if (fake.back) {
		fake.back = 0;
		fprintf(stderr, "[rows] fake shown again\n");
	}
	out->kind = fake.kind;
	out->choose = -1;
	switch (fake.kind) {
	case ROWS_LOOT:
		for (int i = 0; i < (int)ARRAY_SIZE(items); ++i) {
			struct rows_row *r = &out->row[out->n++];

			r->id = items[i];
			r->count = i == 3 ? 12 : 0;
			r->lot = i == 1 ? 512 : i == 2 ? -1 : 0;
			r->dim = r->lot < 0;
			r->best = i == 1 ? 731 : 0;
			if (r->best)
				snprintf(r->who, sizeof(r->who), "Fakename");
		}
		out->choose = fake.choose;
		break;
	case ROWS_MOUNT:
		for (int i = 0; i < 5; ++i) {
			struct rows_row *r = &out->row[out->n++];

			r->id = (unsigned int)i;
			r->dim = i == 4;
			snprintf(r->text, sizeof(r->text), "Fake mount %d",
				 i + 1);
			snprintf(r->help, sizeof(r->help),
				 "Fake help line for mount %d.", i + 1);
		}
		break;
	case ROWS_EVITEM:
		out->sub = fake.sub;
		for (int i = 0; i < 4; ++i)
			snprintf(out->row[out->n++].text, ROWS_TEXT,
				 fake.sub == EV_KINDS ? "Fake kind %d" :
							"Fake key item %d",
				 i + 1);
		break;
	case ROWS_DOOR: {
		static const int top[] = { D_ROW1, D_ROW2, D_ROW3, D_ROW4 };

		out->sub = fake.sub;
		mods_game_string(CAT_LABEL, D_TITLE, out->prompt,
				 sizeof(out->prompt));
		for (int i = 0; i < 4; ++i)
			if (fake.sub == D_TOP)
				mods_game_string(CAT_LABEL, top[i],
						 out->row[out->n++].text,
						 ROWS_TEXT);
			else
				snprintf(out->row[out->n++].text, ROWS_TEXT,
					 "Fake area %d", i + 1);
		break;
	}
	case ROWS_ROOM:
		for (int i = 0; i < R_ROWS; ++i) {
			struct rows_row *r = &out->row[out->n++];

			mods_game_string(CAT_ASK, i ? R_STYLE + i - 1 : R_FIRST,
					 r->text, ROWS_TEXT);
			r->dim = i == R_ROWS - 1;
		}
		break;
	case ROWS_COUNT:
		out->count = fake.count;
		out->most = fake.most;
		break;
	case ROWS_ONLINE:
		online_rows(out, 0);
		break;
	case ROWS_BAG:
		bag_rows(out, NULL);
		break;
	case ROWS_SYNC:
		mods_game_string(CAT_TITLE, SYNC_TITLE, out->prompt,
				 sizeof(out->prompt));
		for (int i = 0; i < 4; ++i) {
			struct rows_row *r = &out->row[out->n++];

			snprintf(r->text, sizeof(r->text), "Fakename%d", i + 1);
			sync_help(r, i + 1, 75 - 30 * i);
		}
		break;
	case ROWS_EVENT:
		snprintf(out->prompt, sizeof(out->prompt),
			 "Fake question: where to?");
		for (int i = 0; i < 5; ++i)
			snprintf(out->row[out->n++].text, ROWS_TEXT,
				 "Fake option %d", i + 1);
		break;
	default:
		break;
	}
}

static void guest_text(uint32_t p, char *out, size_t n)
{
	size_t k = 0;

	for (; p && k + 1 < n; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}

static void input(uint32_t h, int event, int row)
{
	uint32_t args[2] = { (uint32_t)event, (uint32_t)row };

	if (h)
		guest_thiscall(rd32(rd32(h) + VT_INPUT), h, 2, args);
}

#if defined(LOOT)
static uint32_t held_loot, held_ope;

static int read_loot(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_LOOT);
	int n;

	if (!h || !gamewin_menu_open("menu    loot    ", &held_loot))
		return 0;
	n = (int16_t)rd16(h + LOOT_COUNT);
	out->kind = ROWS_LOOT;
	for (int i = 0; i < n && i < LOOT_MAX; ++i) {
		uint32_t e = h + LOOT_ROWS + (uint32_t)i * LOOT_ROW_SIZE;
		struct rows_row *r = &out->row[out->n];
		int lot = rd16(e + LR_LOT);

		r->id = rd16(e + LR_ITEM);
		if (!r->id)
			continue;
		r->count = rd8(e + LR_STACK);
		r->lot = lot == LOT_PASSED ? -1 : lot;
		r->dim = r->lot < 0;
		r->best = rd16(e + LR_BEST);
		guest_text(e + LR_WHO, r->who, sizeof(r->who));
		++out->n;
	}
	out->choose = gamewin_menu_open("menu    lootope ", &held_ope) ?
			      (int16_t)rd16(h + LOOT_CHOSEN) :
			      -1;
	return 1;
}
#endif

#if defined(MOUNT) || defined(EVITEM)
static void list_rows(uint32_t h, struct rows *out)
{
	uint32_t rows = rd32(h + LIST_ROWS);
	int n = (int)rd32(h + LIST_COUNT);

	out->cursor = (int)rd32(h + LIST_CURSOR);
	for (int i = 0; rows && i < n && i < ROWS_MAX; ++i)
		out->row[out->n++].id =
			rd32(rows + (uint32_t)i * LIST_ROW_SIZE);
}
#endif

#if defined(MOUNT)
static uint32_t held_mount;

static int read_mount(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_MOUNT);

	if (!h || rd32(h + MOUNT_MODE) ||
	    !gamewin_menu_open("menu    mount   ", &held_mount))
		return 0;
	out->kind = ROWS_MOUNT;
	list_rows(h, out);
	for (int i = 0; i < out->n; ++i) {
		struct rows_row *r = &out->row[i];
		uint32_t id = r->id;

		guest_text(guest_thiscall(FFXI_MODS_MOUNT_NAME, h, 1, &id),
			   r->text, sizeof(r->text));
		guest_text(guest_thiscall(FFXI_MODS_MOUNT_HELP, h, 1, &id),
			   r->help, sizeof(r->help));
		r->dim = guest_call(FFXI_MODS_MOUNT_REFUSED, 1, &id) != 0;
	}
	return 1;
}
#endif

#if defined(EVITEM)
static uint32_t held_evitem;

static int read_evitem(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_EVITEM), tbl, step;

	if (!h || !gamewin_menu_open("menu    evitem  ", &held_evitem))
		return 0;
	step = rd32(h + EV_STEP);
	if (step != EV_KINDS && step != EV_ITEMS)
		return 0;
	out->kind = ROWS_EVITEM;
	out->sub = (int)step;
	list_rows(h, out);
	tbl = guest_call(FFXI_MODS_EVITEM_TABLE, 0, NULL);
	for (int i = 0; tbl && i < out->n; ++i) {
		struct rows_row *r = &out->row[i];
		uint32_t idx = step == EV_KINDS ? r->id :
						  rd16(r->id + EV_RECORD_INDEX);
		char *t = r->text;

		guest_text(guest_thiscall(FFXI_MODS_EVITEM_NAME, tbl, 1, &idx),
			   t, sizeof(r->text));
		/* a kind's name starts with '-' */
		if (t[0] == '-')
			memmove(t, t + 1, strlen(t));
	}
	return 1;
}
#endif

#if defined(EVENT)
static uint32_t held_query;

static int read_event(struct rows *out)
{
	uint32_t q = rd32(FFXI_MODS_QUERY), link, menu;
	int n;

	if (!q || !gamewin_menu_open("menu    query   ", &held_query))
		return 0;
	out->kind = ROWS_EVENT;
	n = (int)rd32(q + Q_COUNT);
	link = rd32(q + Q_OPTIONS);
	for (int i = 0; link && i < n && out->n < ROWS_MAX; ++i) {
		uint32_t opt = rd32(link + LINK_ITEM);

		if (opt)
			guest_text(opt + OPT_TEXT, out->row[out->n++].text,
				   OPT_TEXT_MAX);
		link = rd32(link);
	}
	guest_text(q + Q_PROMPT, out->prompt, sizeof(out->prompt));
	out->cursor = (int16_t)rd16(q + Q_CURSOR);
	out->no_cancel = rd8(FFXI_MODS_QUERY_CANCEL_OK) != 1;
	menu = rd32(q + WIN_MENU);
	out->busy = menu && (int16_t)rd16(menu + Q_MOVING) > 0;
	return 1;
}

/* Option k as a confirm from the first row shown takes it. */
static void pick_event(int k)
{
	uint32_t q = rd32(FFXI_MODS_QUERY);
	int top;

	if (!q)
		return;
	top = (int16_t)rd16(q + Q_TOP);
	if (k < top) {
		wr16(q + Q_TOP, (uint16_t)k);
		top = k;
	}
	input(q, EV_CONFIRM, k - top + 1);
}
#endif

#if defined(DOOR)
static uint32_t held_door;

static int read_door(struct rows *out)
{
	static const int top[] = { D_ROW1, D_ROW2, D_ROW3, D_ROW4 };
	uint32_t h = rd32(FFXI_MODS_DOOR), list;

	if (!h || !gamewin_menu_open("menu    mogdoor ", &held_door))
		return 0;
	out->kind = ROWS_DOOR;
	mods_game_string(CAT_LABEL, D_TITLE, out->prompt, sizeof(out->prompt));
	if (!rd8(h + D_AREAS)) {
		out->sub = D_TOP;
		for (int i = 0; i < 4; ++i) {
			struct rows_row *r = &out->row[out->n++];
			int id = top[i];

			if (id == D_ROW2 &&
			    !(guest_call(FFXI_MODS_DOOR_TOWN, 0, NULL) & 0xff))
				id = D_ROW2_ELSE;
			mods_game_string(CAT_LABEL, id, r->text, ROWS_TEXT);
			r->dim = id == D_ROW3 && !rd8(h + D_ROW3_OK);
		}
		return 1;
	}
	out->sub = D_LIST_STEP;
	list = rd32(h + D_LIST);
	for (int i = 0; list && out->n < ROWS_MAX; ++i) {
		int id = rd16(list + 2 * (uint32_t)i);
		struct rows_row *r;

		if (!id)
			break;
		r = &out->row[out->n++];
		r->id = (unsigned int)id;
		mods_game_string(CAT_AREA, id, r->text, ROWS_TEXT);
		r->dim = id == D_LOCKED && !rd8(h + D_LOCKED_OK);
	}
	return 1;
}
#endif

#if defined(ROOM)
static uint32_t held_room;

static int read_room(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_REMODEL_LIST);

	if (!h || !gamewin_menu_open("menu    roomlist", &held_room))
		return 0;
	out->kind = ROWS_ROOM;
	for (int i = 0; i < R_ROWS; ++i) {
		struct rows_row *r = &out->row[out->n++];

		mods_game_string(CAT_ASK, i ? R_STYLE + i - 1 : R_FIRST,
				 r->text, ROWS_TEXT);
		r->dim = i == R_ROWS - 1 && !rd8(h + R_LAST_OK);
	}
	return 1;
}

/* Its handler works on the cursor's row: put the cursor on row i. */
static void room_event(int event, int row)
{
	uint32_t h = rd32(FFXI_MODS_REMODEL_LIST), w;
	uint32_t a[2] = { (uint32_t)event, 0 };

	if (!h)
		return;
	w = rd32(h + WIN_MENU);
	if (event == EV_CONFIRM && w) {
		wr16(h + R_SCROLL, (uint16_t)row);
		wr16(w + WIN_CURSOR, 1);
	}
	guest_thiscall(rd32(rd32(h) + R_HANDLER), h, 2, a);
}
#endif

#if defined(ONLINE)
static uint32_t held_online;

static int read_online(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_ONLINE_STATUS);

	if (!h || !gamewin_menu_open("menu    olstat  ", &held_online))
		return 0;
	out->kind = ROWS_ONLINE;
	online_rows(out, rd8(h + ON_NOW));
	return 1;
}
#endif

#if defined(BAG)
static uint32_t held_bag;

static int read_bag(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_BAG_MENU), z = rd32(FFXI_MODS_ZONE_INFO);

	if (!h || !z || !gamewin_menu_open("menu    mnstorag", &held_bag))
		return 0;
	out->kind = ROWS_BAG;
	bag_rows(out, &z);
	return 1;
}
#endif

#if defined(SYNC)
static uint32_t held_sync;

static int read_sync(struct rows *out)
{
	uint32_t h = rd32(FFXI_MODS_LEVEL_SYNC), rows;
	int n;

	if (!h || !rd32(h + WIN_MENU) ||
	    !gamewin_menu_open("menu    levelsyn", &held_sync))
		return 0;
	out->kind = ROWS_SYNC;
	mods_game_string(CAT_TITLE, SYNC_TITLE, out->prompt,
			 sizeof(out->prompt));
	rows = rd32(h + SL_ROWS);
	n = (int16_t)rd16(h + SL_COUNT);
	for (int i = 0; rows && i < n && out->n < ROWS_MAX; ++i) {
		uint32_t e = rd32(rows + (uint32_t)i * SL_ROW_SIZE + SL_ENTRY);
		struct rows_row *r;

		if (!e || !xi_mapped(e, SP_FLAGS + 4))
			continue;
		r = &out->row[out->n++];
		r->id = (unsigned int)i;
		guest_text(e + SP_NAME, r->text, 17);
		sync_help(r, rd8(e + SP_JOB), rd8(e + SP_LEVEL));
		if (rd32(e + SP_FLAGS) & SP_NO_SYNC)
			r->dim = 1;
	}
	return 1;
}

/* The list's confirm takes the cursor's row: put it on row i. */
static void sync_pick(int i)
{
	uint32_t h = rd32(FFXI_MODS_LEVEL_SYNC), w;
	int top;

	if (!h)
		return;
	w = rd32(h + WIN_MENU);
	if (!w)
		return;
	top = (int16_t)rd16(h + SL_TOP);
	if (i < top) {
		wr16(h + SL_TOP, (uint16_t)i);
		top = i;
	}
	wr16(w + WIN_CURSOR, (uint16_t)(i - top + 1));
	input(h, EV_CONFIRM, 0);
}
#endif

#if defined(FFXI_MODS_HANDOVER_COUNT)
static int read_count(struct rows *out)
{
	if (gamewin_count_owner() != FFXI_MODS_HANDOVER_COUNT ||
	    !gamewin_count(&out->count, &out->most))
		return 0;
	out->kind = ROWS_COUNT;
	return 1;
}
#endif

int rows_read(struct rows *out)
{
	out->kind = ROWS_NONE;
	out->n = 0;
	out->cursor = 0;
	out->choose = -1;
	out->sub = 0;
	out->count = out->most = 0;
	out->prompt[0] = 0;
	out->no_cancel = out->busy = 0;
	if (fake_on()) {
		fake_rows(out);
	} else {
#if defined(LOOT)
		if (!out->kind)
			read_loot(out);
#endif
#if defined(MOUNT)
		if (!out->kind)
			read_mount(out);
#endif
#if defined(EVITEM)
		if (!out->kind)
			read_evitem(out);
#endif
#if defined(EVENT)
		if (!out->kind)
			read_event(out);
#endif
#if defined(DOOR)
		if (!out->kind)
			read_door(out);
#endif
#if defined(ROOM)
		if (!out->kind)
			read_room(out);
#endif
#if defined(FFXI_MODS_HANDOVER_COUNT)
		if (!out->kind)
			read_count(out);
#endif
#if defined(ONLINE)
		if (!out->kind)
			read_online(out);
#endif
#if defined(BAG)
		if (!out->kind)
			read_bag(out);
#endif
#if defined(SYNC)
		if (!out->kind)
			read_sync(out);
#endif
	}
	if (out->kind != last_kind) {
		last_kind = out->kind;
		if (out->kind)
			++serial;
	}
	out->menu = serial;
	return out->kind;
}

static uint32_t handler_of(int kind)
{
	switch (kind) {
#if defined(LOOT)
	case ROWS_LOOT:
		return rd32(FFXI_MODS_LOOT);
#endif
#if defined(MOUNT)
	case ROWS_MOUNT:
		return rd32(FFXI_MODS_MOUNT);
#endif
#if defined(EVITEM)
	case ROWS_EVITEM:
		return rd32(FFXI_MODS_EVITEM);
#endif
#if defined(EVENT)
	case ROWS_EVENT:
		return rd32(FFXI_MODS_QUERY);
#endif
#if defined(DOOR)
	case ROWS_DOOR:
		return rd32(FFXI_MODS_DOOR);
#endif
#if defined(ONLINE)
	case ROWS_ONLINE:
		return rd32(FFXI_MODS_ONLINE_STATUS);
#endif
#if defined(BAG)
	case ROWS_BAG:
		return rd32(FFXI_MODS_BAG_MENU);
#endif
#if defined(SYNC)
	case ROWS_SYNC:
		return rd32(FFXI_MODS_LEVEL_SYNC);
#endif
	default:
		return 0;
	}
}

void rows_pick(const struct rows *r, int i)
{
	uint32_t h, at = (uint32_t)i;

	if (i < 0 || i >= r->n)
		return;
	fprintf(stderr, "[rows] pick row %d\n", i);
	if (fake_on()) {
		fprintf(stderr, "[rows] fake pick: %s\n", r->row[i].text);
		if (fake.kind == ROWS_LOOT)
			fake.choose = i;
		else if (fake.kind == ROWS_DOOR && fake.sub == D_TOP &&
			 i == D_LIST_ROW)
			fake.sub = D_LIST_STEP;
		else if (fake.kind == ROWS_EVITEM && fake.sub == EV_KINDS)
			fake.sub = EV_ITEMS;
		else
			fake_close();
		/* the room's pick asks before it changes anything */
		if (fake.kind == ROWS_ROOM) {
			fprintf(stderr, "[rows] fake room: %s\n",
				r->row[i].text);
			yn_fake_ask(CAT_ASK, R_ASK, NULL);
		}
		/* Level Sync asks before it syncs */
		if (fake.kind == ROWS_SYNC)
			yn_fake_ask(CAT_QUESTION, SYNC_ASK, NULL);
		return;
	}
	h = handler_of(r->kind);
	if (r->kind == ROWS_LOOT || r->kind == ROWS_DOOR ||
	    r->kind == ROWS_BAG) {
		input(h, EV_CONFIRM, i + 1);
		return;
	}
#if defined(ONLINE)
	if (r->kind == ROWS_ONLINE) {
		input(h, EV_CONFIRM, i + 1);
		guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1,
			       &held_online);
		return;
	}
#endif
#if defined(SYNC)
	if (r->kind == ROWS_SYNC) {
		sync_pick((int)r->row[i].id);
		return;
	}
#endif
#if defined(ROOM)
	if (r->kind == ROWS_ROOM) {
		room_event(EV_CONFIRM, i);
		return;
	}
#endif
#if defined(EVENT)
	if (r->kind == ROWS_EVENT) {
		if (!r->busy)
			pick_event(i);
		return;
	}
#endif
#if defined(FFXI_MODS_LIST_SELECT)
	if (h) {
		guest_thiscall(FFXI_MODS_LIST_SELECT, h, 1, &at);
		input(h, EV_CONFIRM, 0);
	}
#else
	(void)h;
	(void)at;
#endif
}

void rows_lot(int lot)
{
	fprintf(stderr, "[rows] %s\n", lot ? "Lot" : "Pass");
	if (fake_on()) {
		fake.choose = -1;
		return;
	}
#if defined(LOOT)
	input(rd32(FFXI_MODS_LOOT_CHOICE), EV_CONFIRM,
	      lot ? ROW_LOT : ROW_PASS);
#endif
}

/*
 * lnowin, beside the treasure pool [0x105793d0]: its one row passes on
 * every item not yet lotted or passed (0x100ebfa0, packet 0x042 each).
 */
int rows_pass_all_ready(void)
{
	if (fake_on())
		return fake.kind == ROWS_LOOT;
#if defined(LOOT) && defined(FFXI_MODS_LOOT_PASS_ALL)
	{
		uint32_t h = rd32(FFXI_MODS_LOOT_PASS_ALL);

		return h && rd32(h + WIN_MENU) != 0;
	}
#else
	return 0;
#endif
}

void rows_pass_all(void)
{
	fprintf(stderr, "[rows] pass all\n");
	if (fake_on()) {
		fprintf(stderr, "[rows] fake pass all: nothing sent\n");
		return;
	}
#if defined(LOOT) && defined(FFXI_MODS_LOOT_PASS_ALL)
	input(rd32(FFXI_MODS_LOOT_PASS_ALL), EV_CONFIRM, 1);
#endif
}

void rows_count(int n)
{
	fprintf(stderr, "[rows] count %d\n", n);
	if (fake_on()) {
		if (n > 0)
			fake.count = n;
		fake_close();
		return;
	}
	gamewin_count_pick(n);
}

void rows_back(const struct rows *r)
{
	fprintf(stderr, "[rows] back\n");
	if (fake_on()) {
		if (fake.kind == ROWS_LOOT && fake.choose >= 0)
			fake.choose = -1;
		else if (fake.kind == ROWS_EVITEM && fake.sub == EV_ITEMS)
			fake.sub = EV_KINDS;
		else if (fake.kind == ROWS_DOOR && fake.sub == D_LIST_STEP)
			fake.sub = D_TOP;
		else
			fake_close();
		return;
	}
	switch (r->kind) {
	case ROWS_COUNT:
		gamewin_count_pick(0);
		return;
#if defined(ONLINE)
	case ROWS_ONLINE:
		guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR, 1,
			       &held_online);
		return;
#endif
#if defined(SYNC)
	case ROWS_SYNC: {
		uint32_t h = handler_of(r->kind);

		if (h)
			guest_thiscall(rd32(rd32(h) + SYNC_CLOSE), h, 0, NULL);
		return;
	}
#endif
	case ROWS_LOOT:
#if defined(LOOT)
		/* lootope ignores a cancel: close it alone, by name */
		if (r->choose >= 0) {
			guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR,
				       1, &held_ope);
			return;
		}
#endif
		input(handler_of(r->kind), EV_CANCEL, 0);
		return;
#if defined(ROOM)
	case ROWS_ROOM:
		room_event(EV_CANCEL, 0);
		return;
#endif
	default:
		input(handler_of(r->kind), EV_CANCEL, 0);
		return;
	}
}

int rows_escape_key(void)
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
