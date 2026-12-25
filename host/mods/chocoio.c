/*
 * The chocobo race panels. See chocoio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). Both holders are made once and kept; their window is at
 * +8 while it is up.
 *
 * Toteboard [0x106655f4], drawn by 0x1020ad70:
 *  - +0x1e word: frames to the next odds. At 0 it asks for the record
 *    again (0x1020acc0).
 *  - +0x20: the race number, the record's dword +4 & 0x3ffff.
 *  - +0x24: frames left to bet. At 0 or below the game shows "Bet
 *    placement closed", under 60 "Bet placement ending momentarily".
 *  - +0x2c: 28 words of odds, copied from the record's +0xc
 *    (0x1020ac40), drawn with "%d".
 *  - +0x64: 28 bytes, each odds' colour: 0 under 200, 1 under 1000,
 *    2 under 3000, else 3.
 *  - +0x80: the race's name, looked up from the record's dword +4 >> 18.
 *  - Closer 0x1020abe0, run by the event (0x100b101b).
 *
 * Race card [0x106655f8], drawn by 0x1020b250:
 *  - +0x24: 8 entries 0x14 apart, each with its name at +4. The rest of
 *    each row is icons.
 *  - Closer 0x1020afc0, run by the event (0x100b1088).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "chocoio.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"

#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_CHOCO_BOARD) && \
	defined(FFXI_MODS_CHOCO_BOARD_CLOSE)
#define BOARD 1
#endif
#if defined(FFXI_MODS_MENU_IS_OPEN) && defined(FFXI_MODS_CHOCO_CARD) && \
	defined(FFXI_MODS_CHOCO_CARD_CLOSE)
#define CARD 1
#endif

enum {
	WIN = 0x8,
	B_UPDATE = 0x1e,
	B_NUMBER = 0x20,
	B_BET = 0x24,
	B_ODDS = 0x2c,
	B_GRADE = 0x64,
	B_NAME = 0x80,
	C_RUNNERS = 0x24,
	C_SIZE = 0x14,
	C_NAME = 0x4,
	C_NAME_MAX = C_SIZE - C_NAME,
};

static struct {
	int read, kind;
} fake;

static void fake_init(void)
{
	const char *v;

	if (fake.read)
		return;
	fake.read = 1;
	v = getenv("XI_MODS_FAKE_CHOCOBO");
	if (!v || !v[0] || strcmp(v, "0") == 0)
		return;
	fake.kind = strcmp(v, "card") == 0 ? CHOCO_CARD : CHOCO_BOARD;
}

static void fake_view(struct choco_view *v)
{
	static int frames = 150 * 60;

	v->kind = fake.kind;
	if (v->kind == CHOCO_CARD) {
		for (int i = 0; i < CHOCO_RUNNERS; ++i)
			snprintf(v->runner[i], sizeof(v->runner[i]), "Sample%d",
				 i + 1);
		return;
	}
	snprintf(v->race, sizeof(v->race), "Sample Cup");
	v->number = 12;
	frames = frames > 0 ? frames - 6 : 150 * 60;
	v->bet_frames = frames;
	v->update_frames = frames % (30 * 60);
	for (int i = 0; i < CHOCO_PAIRS; ++i) {
		v->odds[i] = 120 + i * i * 9;
		v->grade[i] = v->odds[i] < 200	? 0 :
			      v->odds[i] < 1000 ? 1 :
			      v->odds[i] < 3000 ? 2 :
						  3;
	}
}

#if defined(BOARD) || defined(CARD)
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

static uint32_t up(uint32_t at, const char *name, uint32_t *held)
{
	uint32_t h = rd32(at);

	if (!h || !rd32(h + WIN) || !gamewin_menu_open(name, held))
		return 0;
	return h;
}
#endif

#if defined(BOARD)
static uint32_t held_board;

static uint32_t board(void)
{
	return up(FFXI_MODS_CHOCO_BOARD, "menu    chocobor", &held_board);
}

static void read_board(uint32_t h, struct choco_view *v)
{
	v->kind = CHOCO_BOARD;
	text(rd32(h + B_NAME), v->race, sizeof(v->race));
	v->number = (int)rd32(h + B_NUMBER);
	v->bet_frames = (int)rd32(h + B_BET);
	v->update_frames = (int16_t)rd16(h + B_UPDATE);
	for (int i = 0; i < CHOCO_PAIRS; ++i) {
		v->odds[i] = rd16(h + B_ODDS + 2 * (uint32_t)i);
		v->grade[i] = (int8_t)rd8(h + B_GRADE + (uint32_t)i) & 3;
	}
}
#endif

#if defined(CARD)
static uint32_t held_card;

static uint32_t card(void)
{
	return up(FFXI_MODS_CHOCO_CARD, "menu    racecard", &held_card);
}

static void read_card(uint32_t h, struct choco_view *v)
{
	uint32_t e = rd32(h + C_RUNNERS);

	v->kind = CHOCO_CARD;
	for (int i = 0; i < CHOCO_RUNNERS; ++i) {
		char raw[C_NAME_MAX + 1];

		raw[0] = 0;
		if (e)
			text(e + (uint32_t)i * C_SIZE + C_NAME, raw,
			     sizeof(raw));
		snprintf(v->runner[i], sizeof(v->runner[i]), "%s", raw);
	}
}
#endif

int choco_read(struct choco_view *v)
{
	memset(v, 0, sizeof(*v));
	fake_init();
	if (fake.kind) {
		fake_view(v);
		return v->kind;
	}
#if defined(BOARD)
	{
		uint32_t h = board();

		if (h) {
			read_board(h, v);
			return v->kind;
		}
	}
#endif
#if defined(CARD)
	{
		uint32_t h = card();

		if (h)
			read_card(h, v);
	}
#endif
	return v->kind;
}

void choco_close(void)
{
	fake_init();
	fprintf(stderr, "[races] close %d\n", fake.kind);
	if (fake.kind) {
		fake.kind = CHOCO_NONE;
		return;
	}
#if defined(BOARD)
	{
		uint32_t h = board();

		if (h) {
			guest_thiscall(FFXI_MODS_CHOCO_BOARD_CLOSE, h, 0, NULL);
			return;
		}
	}
#endif
#if defined(CARD)
	{
		uint32_t h = card();

		if (h)
			guest_thiscall(FFXI_MODS_CHOCO_CARD_CLOSE, h, 0, NULL);
	}
#endif
}
