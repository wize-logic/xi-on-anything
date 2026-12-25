/*
 * The game's synthesis for the Synthesis screen. See synthio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The game's own Synthesize (0x101e1fa0) runs, in order:
 *  - the busy check 0x101cd790(0x77, 0), with a buzzer when it fails;
 *  - 0x101e3610, which checks every slot still holds that item, free and
 *    in that number;
 *  - 0x101e1e30(T, 0x101e2000), which builds and sends 0x96 and leaves
 *    the result to callback 0x101e2000.
 * Its last two steps only tidy its own window, so they are left out here.
 * The callback works from the result packet and the game's globals, not
 * from the window, so the result, its message and its history entry are
 * the game's as always.
 */
#include <stdint.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "synthio.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_SYNTH_BUSY) && defined(FFXI_MODS_SYNTH_CHECK) &&    \
	defined(FFXI_MODS_SYNTH_SEND) && defined(FFXI_MODS_SYNTH_DONE) && \
	defined(FFXI_MODS_SYNTH_ITEMS)
#define SYNTH 1
#endif
#if defined(FFXI_MODS_SYNTH_HISTORY)
#define HISTORY 1
#endif

/* The trade struct the game's synthesis window fills (handler +0x14). */
enum {
	T_SIZE = 0x2c,
	T_CRYSTAL_SLOT = 0x00, /* byte */
	T_SLOTS = 0x01, /* 10 bytes */
	T_CRYSTAL_ID = 0x0c, /* word */
	T_IDS = 0x0e, /* 10 words */
	T_COUNTS = 0x22, /* 10 bytes */
	BUSY_KIND = 0x77,
};

/*
 * The history ([0x10664670]): +0 the first entry of a chain. An entry
 * (0x101e3d80) has the product at +6, the crystal in the low 15 bits of
 * +8 with the favorite mark in its top bit, eight ingredient ids at +0xa
 * (0 for none) and the next entry at +0x20.
 */
enum {
	H_FIRST = 0x00,
	E_SIZE = 0x24,
	E_PRODUCT = 0x06,
	E_CRYSTAL = 0x08,
	E_FAVORITE = 0x09, /* byte, bit 0x80 */
	E_ITEMS = 0x0a,
	E_NEXT = 0x20,
	FAVORITE = 0x80,
};

int sio_ready(void)
{
#if defined(SYNTH) && defined(HISTORY)
	return 1;
#else
	return 0;
#endif
}

int sio_synthesize(int crystal_slot, int crystal_id,
		   const struct sio_pick *picks, int n)
{
#if defined(SYNTH)
	static uint32_t t;
	uint32_t args[2];
	int total = 0;

	if (!xi_game_char() || crystal_slot <= 0 || crystal_slot > 0xff ||
	    crystal_id <= 0 || n <= 0 || n > SIO_SLOTS)
		return 0;
	for (int i = 0; i < n; ++i) {
		if (picks[i].slot <= 0 || picks[i].slot > 0xff ||
		    picks[i].count <= 0)
			return 0;
		total += picks[i].count;
	}
	if (total > SIO_ITEMS)
		return 0;
	if (!t)
		t = gheap_alloc(T_SIZE, 1);
	if (!t)
		return 0;
	for (uint32_t k = 0; k < T_SIZE; k += 4)
		wr32(t + k, 0);
	wr8(t + T_CRYSTAL_SLOT, (uint8_t)crystal_slot);
	wr16(t + T_CRYSTAL_ID, (uint16_t)crystal_id);
	for (int i = 0; i < n; ++i) {
		wr8(t + T_SLOTS + (uint32_t)i, (uint8_t)picks[i].slot);
		wr16(t + T_IDS + (uint32_t)i * 2, (uint16_t)picks[i].id);
		wr8(t + T_COUNTS + (uint32_t)i, (uint8_t)picks[i].count);
	}
	args[0] = BUSY_KIND;
	args[1] = 0;
	if (!(guest_call(FFXI_MODS_SYNTH_BUSY, 2, args) & 0xff))
		return 0;
	args[0] = rd32(FFXI_MODS_SYNTH_ITEMS);
	if (!(guest_thiscall(FFXI_MODS_SYNTH_CHECK, t, 1, args) & 0xff))
		return 0;
	args[0] = t;
	args[1] = FFXI_MODS_SYNTH_DONE;
	return guest_call(FFXI_MODS_SYNTH_SEND, 2, args) & 0xff ? 1 : 0;
#else
	(void)crystal_slot;
	(void)crystal_id;
	(void)picks;
	(void)n;
	return 0;
#endif
}

#if defined(HISTORY)
static uint32_t entry(int i)
{
	uint32_t h = rd32(FFXI_MODS_SYNTH_HISTORY), e;

	if (!h || !xi_mapped(h, 4))
		return 0;
	e = rd32(h + H_FIRST);
	for (int k = 0; e && k < SIO_HISTORY; ++k) {
		if (!xi_mapped(e, E_SIZE))
			return 0;
		if (k == i)
			return e;
		e = rd32(e + E_NEXT);
	}
	return 0;
}
#endif

int sio_history(struct sio_recipe *out, int cap)
{
#if defined(HISTORY)
	int n = 0;
	uint32_t e;

	for (int i = 0; n < cap && (e = entry(i)); ++i) {
		struct sio_recipe *r = &out[n];

		r->product = rd16(e + E_PRODUCT);
		if (!r->product)
			continue;
		r->crystal = rd16(e + E_CRYSTAL) & 0x7fff;
		r->favorite = (rd8(e + E_FAVORITE) & FAVORITE) != 0;
		for (int k = 0; k < SIO_ITEMS; ++k)
			r->items[k] = rd16(e + E_ITEMS + (uint32_t)k * 2);
		++n;
	}
	return n;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

/*
 * The game's Favorite and Unfavorite (0x101e48d0, 0x101e4920) only set or
 * clear the mark on the History list's row: this is the same write.
 */
int sio_favorite(int i, int on)
{
#if defined(HISTORY)
	uint32_t e;
	uint8_t b;
	int k = -1;

	/* i counts the entries sio_history returns */
	for (int j = 0; (e = entry(j)); ++j)
		if (rd16(e + E_PRODUCT) && ++k == i)
			break;
	if (!e)
		return 0;
	b = rd8(e + E_FAVORITE);
	wr8(e + E_FAVORITE, (uint8_t)(on ? b | FAVORITE : b & ~FAVORITE));
	return 1;
#else
	(void)i;
	(void)on;
	return 0;
#endif
}
