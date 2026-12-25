/*
 * Auction House bid results without the game's hold. See aucbid.h.
 *
 * 2026-12-03: the answer handler (0x101d90a0) stores the result at
 * 0x10664604 and sets a timer of 180 + (item * price) % 120 ticks. The
 * Auction House window's frame (0x101dbc80) counts it down and shows
 * the result through 0x101d9180, or at once with its argument set. The
 * window's close path shows it at once too. The handler skips the timer
 * only when the window is gone or busy.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "aucbid.h"
#include "blocks.h"
#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "../svc/xi.h"

#if defined(FFXI_WRAP_AUC_BID_RESULT) && defined(FFXI_WRAP_AUC_BID_SEND) && \
	defined(FFXI_MODS_AUC_BID_SHOW) && defined(FFXI_MODS_AUC_BID_HELD)
#define BID 1
#endif

#if defined(BID)

/* Stands in for the server's round trip. */
#define FAKE_MS 1000

enum { HOLD_BASE = 180, HOLD_SPREAD = 120, TICKS_PER_S = 60 };

/*
 * The bid packet's fields, as the answer echoes them. With no Auction
 * House window (XI_MODS_FAKE_AUCTION) the game shows an answer at once,
 * so `window_hold` plays the game's hold here when it is kept.
 */
static struct {
	int read, result, due, window_hold;
	uint64_t at, sent, in;
	uint32_t slot, item, price, stack;
} fake;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

static int game_wait(void)
{
	static int read, on;

	if (!read) {
		read = 1;
		on = env_on("XI_MODS_GAME_AUCTION_WAIT");
	}
	return on;
}

static int fake_on(void)
{
	const char *v;

	if (!fake.read) {
		fake.read = 1;
		v = getenv("XI_MODS_FAKE_AUCTION_BID");
		if (v && v[0] && strcmp(v, "0") != 0)
			fake.result = (int)strtol(v, NULL, 0);
	}
	return fake.result != 0;
}

static void fake_bid(uint32_t slot, uint32_t item, uint32_t price,
		     uint32_t stack, int window_hold)
{
	fake.slot = slot;
	fake.item = item;
	fake.price = price;
	fake.stack = stack;
	fake.sent = SDL_GetTicks();
	fake.at = fake.sent + FAKE_MS;
	fake.due = 1;
	fake.in = 0;
	fake.window_hold = window_hold;
	fprintf(stderr, "[auc] fake bid not sent: item %u%s, %u gil\n",
		fake.item, fake.stack ? " (stack)" : "", fake.price);
}

/* The message 0x101d9180 shows for a result. */
static int result_message(int result, int stack)
{
	if (result != 1 && result != 2)
		return 0x70;
	return (result == 1 ? 0xb1 : 0xb2) + (stack ? 0xb : 0);
}

void aucbid_result(Guest *g)
{
	uint32_t pkt = rt_arg(g, 0), now = 1;

	RT_NEXT(auc_bid_result, aucbid_result, g);
	if (!rd8(FFXI_MODS_AUC_BID_HELD) || game_wait())
		return;
	fprintf(stderr, "[auc] bid result %d: item %u, %u gil\n",
		(int8_t)rd8(pkt + 6), rd16(pkt + 0xc), rd32(pkt + 8));
	guest_call(FFXI_MODS_AUC_BID_SHOW, 1, &now);
}

void aucbid_send(Guest *g)
{
	if (!fake_on()) {
		RT_NEXT(auc_bid_send, aucbid_send, g);
		return;
	}
	fake_bid(rt_arg(g, 0), rt_arg(g, 1) & 0xffff, rt_arg(g, 2),
		 rt_arg(g, 3), 0);
	rt_return(g, 1, 0);
}
#endif

void aucbid_fake_bid(unsigned int item, int stack, unsigned int price)
{
#if defined(BID)
	if (!fake_on()) {
		fprintf(stderr, "[auc] XI_MODS_FAKE_AUCTION_BID is not set\n");
		return;
	}
	fake_bid(0, item, price, stack ? 1 : 0, 1);
#else
	(void)item;
	(void)stack;
	(void)price;
#endif
}

void aucbid_frame(void)
{
#if defined(BID)
	uint64_t now = SDL_GetTicks();
	uint32_t pkt, ticks;

	if (!fake.due || now < fake.at)
		return;
	if (!fake.in) {
		fake.in = now;
		fprintf(stderr, "[auc] fake answer in %llu ms after the bid\n",
			(unsigned long long)(now - fake.sent));
		if (fake.window_hold && game_wait()) {
			ticks = HOLD_BASE +
				fake.item * fake.price % HOLD_SPREAD;
			fake.at = now + (uint64_t)ticks * 1000 / TICKS_PER_S;
			fprintf(stderr, "[auc] game hold: %u ticks\n", ticks);
			return;
		}
	}
	fake.due = 0;
	pkt = gheap_alloc(0x14, 1);
	if (!pkt)
		return;
	wr8(pkt + 4, 0x0e);
	wr8(pkt + 5, (uint8_t)fake.slot);
	wr8(pkt + 6, (uint8_t)fake.result);
	wr32(pkt + 8, fake.price);
	wr16(pkt + 0xc, (uint16_t)fake.item);
	wr32(pkt + 0x10, fake.stack);
	fprintf(stderr, "[auc] fake bid result %d\n", (int8_t)fake.result);
	guest_call(FFXI_WRAP_AUC_BID_RESULT, 1, &pkt);
	gheap_free(pkt);
	fprintf(stderr, "[auc] shown %llu ms after answer, %llu after bid\n",
		(unsigned long long)(now - fake.in),
		(unsigned long long)(now - fake.sent));
	fprintf(stderr, "[auc] message 0x%x\n",
		result_message((int8_t)fake.result, (int)fake.stack));
#endif
}
