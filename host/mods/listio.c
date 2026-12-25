/*
 * The game's lists with no menu of their own. See listio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * "ranking" [0x106655fc] and "bank" [0x10664620] are the item list's
 * class (shopio.c): rows at [+0x38], 0x54 apart, how many at word +0x20,
 * the first row shown at word +0x1e, the menu's cursor at word
 * [[+8]+0x4c], each row's entry at +0x48.
 *
 *  - A ranking entry has its name at +0, the score at +0x18 and the
 *    rank at byte +0x20. An event opens and closes it (0x1020b9b0,
 *    0x1020ba40); its own input takes no pick.
 *  - A bank entry starts with the item id. A confirm or a cancel goes to
 *    the list's source, which knows the storage.
 *
 * The countdowns are bits of the flags 0x100fc3a0 returns: 0x8000 for a
 * log out, 0x80000 for a shut down. The Log Out row (0x101620b0) then
 * asks "Cancel current logout process?" or "Cancel shut down process?"
 * on the game's yes or no, and Yes runs /logout again, which cancels.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "listio.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_RANKING)
#define RANKING 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_BANK)
#define BANK 1
#endif
#if defined(FFXI_MODS_LOGOUT_FLAGS) && defined(FFXI_MODS_LOGOUT_ROW)
#define COUNTDOWN 1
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
	ROW_COLOUR = 0x8,
	ROW_ENTRY = 0x48,
	COL_NAME = 1,
	RANK_SCORE = 0x18,
	RANK_RANK = 0x20,
	FLAG_LOGOUT = 0x8000,
	FLAG_SHUTDOWN = 0x80000,
};

static const uint32_t GREY = 0x80404040u;

static struct {
	int read, ranking, bank, countdown;
} fake;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

static void fake_init(void)
{
	if (fake.read)
		return;
	fake.read = 1;
	fake.ranking = env_on("XI_MODS_FAKE_RANKING");
	fake.bank = env_on("XI_MODS_FAKE_BANK");
	fake.countdown = env_on("XI_MODS_FAKE_LOGOUT") ? COUNTDOWN_LOGOUT :
							 COUNTDOWN_NONE;
}

static void fake_rows(struct list_view *v)
{
	static const unsigned int BAG[] = {
		4112, 4128, 4509, 17318, 13014, 4148
	};

	if (fake.ranking) {
		v->kind = LIST_RANKING;
		for (int i = 0; i < 12; ++i) {
			struct list_row *r = &v->row[v->n++];

			r->index = i;
			r->rank = i + 1;
			r->score = 5000 - 300 * i;
			snprintf(r->name, sizeof(r->name), "Sample%d", i + 1);
		}
	} else if (fake.bank) {
		v->kind = LIST_BANK;
		for (unsigned int i = 0; i < ARRAY_SIZE(BAG); ++i) {
			struct list_row *r = &v->row[v->n++];

			r->index = (int)i;
			r->id = BAG[i];
			r->dim = i == 2;
		}
	}
}

#if defined(RANKING) || defined(BANK)
static uint32_t list_up(uint32_t at, const char *name, uint32_t *held)
{
	uint32_t w = rd32(at);

	if (!w || !rd32(w + WIN_MENU) || !gamewin_menu_open(name, held))
		return 0;
	return w;
}

static void text(uint32_t p, char *out, size_t n)
{
	size_t k = 0;

	for (; p && k + 1 < n; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}

static void read_rows(uint32_t w, int kind, struct list_view *v)
{
	uint32_t rows = rd32(w + WIN_ROWS);
	int n = (int16_t)rd16(w + WIN_COUNT);

	v->kind = kind;
	for (int i = 0; rows && i < n && v->n < LIST_ROWS; ++i) {
		uint32_t row = rows + (uint32_t)i * ROW_SIZE;
		uint32_t e = rd32(row + ROW_ENTRY);
		struct list_row *r = &v->row[v->n];

		if (!e)
			continue;
		r->index = i;
		if (kind == LIST_RANKING) {
			text(e, r->name, sizeof(r->name));
			r->score = (int)rd32(e + RANK_SCORE);
			r->rank = rd8(e + RANK_RANK);
		} else {
			r->id = rd16(e);
			r->dim = rd32(row + ROW_COLOUR + 4 * COL_NAME) == GREY;
			if (!r->id)
				continue;
		}
		++v->n;
	}
}
#endif

#if defined(RANKING)
static uint32_t held_ranking;
#endif
#if defined(BANK)
static uint32_t held_bank;

static uint32_t bank_win(void)
{
	return list_up(FFXI_MODS_BANK, "menu    bank    ", &held_bank);
}
#endif

int list_read(struct list_view *v)
{
	v->kind = LIST_NONE;
	v->n = 0;
	v->countdown = COUNTDOWN_NONE;
	fake_init();
	if (fake.ranking || fake.bank)
		fake_rows(v);
	v->countdown = fake.countdown;
#if defined(COUNTDOWN)
	if (!fake.countdown) {
		uint32_t f = guest_call(FFXI_MODS_LOGOUT_FLAGS, 0, NULL);

		v->countdown = f & FLAG_SHUTDOWN ? COUNTDOWN_SHUTDOWN :
			       f & FLAG_LOGOUT	 ? COUNTDOWN_LOGOUT :
						   COUNTDOWN_NONE;
	}
#endif
	if (v->kind)
		return v->kind;
#if defined(RANKING)
	{
		uint32_t w = list_up(FFXI_MODS_RANKING, "menu    ranking ",
				     &held_ranking);

		if (w) {
			read_rows(w, LIST_RANKING, v);
			return v->kind;
		}
	}
#endif
#if defined(BANK)
	{
		uint32_t w = bank_win();

		if (w)
			read_rows(w, LIST_BANK, v);
	}
#endif
	return v->kind;
}

void list_pick(int index)
{
	fprintf(stderr, "[lists] bank row %d\n", index);
	if (fake.bank)
		return;
#if defined(BANK)
	{
		uint32_t w = bank_win(), args[2] = { EV_CONFIRM, 0 };
		int top = index, most;

		if (!w)
			return;
		most = (int16_t)rd16(w + WIN_TOP_MAX);
		if (top > most)
			top = most;
		if (top < 0)
			top = 0;
		wr16(w + WIN_TOP, (uint16_t)top);
		wr16(rd32(w + WIN_MENU) + MENU_CURSOR,
		     (uint16_t)(index - top + 1));
		guest_thiscall(rd32(rd32(w) + VT_INPUT), w, 2, args);
	}
#else
	(void)index;
#endif
}

void list_cancel(void)
{
	fprintf(stderr, "[lists] bank cancel\n");
	if (fake.bank) {
		fake.bank = 0;
		return;
	}
#if defined(BANK)
	gamewin_menu_cancel(FFXI_MODS_BANK);
#endif
}

int list_countdown_asks(void)
{
	return !env_on("XI_MODS_GAME_LOGOUT");
}

void list_countdown_cancel(void)
{
	if (fake.countdown) {
		fprintf(stderr, "[lists] fake countdown canceled\n");
		fake.countdown = COUNTDOWN_NONE;
		return;
	}
#if defined(COUNTDOWN)
	if (!list_countdown_asks()) {
		fprintf(stderr, "[lists] countdown: Log Out row\n");
		guest_call(FFXI_MODS_LOGOUT_ROW, 0, NULL);
		return;
	}
#if defined(FFXI_WRAP_PARSE_INPUT)
	{
		uint32_t f = guest_call(FFXI_MODS_LOGOUT_FLAGS, 0, NULL);
		/* run again only while it counts down, or it starts one */
		const char *cmd = f & FLAG_SHUTDOWN ? "/shutdown" :
				  f & FLAG_LOGOUT   ? "/logout" :
						      NULL;
		uint32_t args[2] = { 0, 0 };

		if (!cmd)
			return;
		args[0] = gheap_strdup(cmd);
		if (!args[0])
			return;
		fprintf(stderr, "[lists] countdown: %s\n", cmd);
		guest_call(FFXI_WRAP_PARSE_INPUT, 2, args);
		gheap_free(args[0]);
	}
#endif
#endif
}
