/*
 * The game's bazaar prices for the Bazaar screen. See bazaario.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The Set Bazaar list is [0x10664644], vtable 0x1033a01c:
 *  - vt+4 (0x101dfe00) sends 0x10B (0x100e0380 (0)) and clears the count
 *    of items on sale at +0x13;
 *  - vt+8 (0x101dfdb0) sends 0x109 (0x100e0300) when that count is set;
 *  - vt+0x20 (item, its resource) gives the row's colour: 0 or 0x80404040
 *    for an item the game will not let you price (0x101e01b0).
 * A price goes out as 0x10A (0x100e0340 (slot, price)), from 0x101e02d0.
 * The inventory item keeps it: flags +8 are 0x19 on sale, price at +0xc
 * (0x101dff20).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "bazaario.h"
#include "gthread.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_BAZAAR_LIST) && defined(FFXI_MODS_BAZAAR_OPEN) &&       \
	defined(FFXI_MODS_BAZAAR_PRICE) && defined(FFXI_MODS_BAZAAR_CLOSE) && \
	defined(FFXI_MODS_BAZAAR_ITEM_RES) &&                                 \
	defined(FFXI_MODS_ITEM_RES_HOLDER)
#define BAZAAR 1
#endif

enum {
	IT_ID = 0x0,
	IT_COUNT = 0x4,
	IT_FLAGS = 0x8,
	IT_PRICE = 0xc,
	ON_SALE = 0x19,
	VT_COLOUR = 0x20,
	NITEMS = 80,
};

/* the colour vt+0x20 gives an item the game will not let you price */
#define REFUSED 0x80404040u

#if defined(BAZAAR)
static int begun;

/* XI_MODS_FAKE_BAZAAR: the prices "sent", by slot; -1 for none */
static struct {
	int read, on;
	int64_t price[NITEMS + 1];
} fake;

static int faking(void)
{
	const char *v;

	if (!fake.read) {
		fake.read = 1;
		v = getenv("XI_MODS_FAKE_BAZAAR");
		fake.on = v && v[0] && strcmp(v, "0") != 0;
		for (int i = 0; i <= NITEMS; ++i)
			fake.price[i] = -1;
	}
	return fake.on;
}

static uint32_t list(void)
{
	uint32_t o = rd32(FFXI_MODS_BAZAAR_LIST);

	return o && xi_mapped(o, 0x14) && rd32(o) ? o : 0;
}

/* The game's own test for an item it lets you price. */
static int priceable(uint32_t o, uint32_t it, uint16_t id)
{
	uint32_t h = rd32(FFXI_MODS_ITEM_RES_HOLDER), a = id, res, c;
	uint32_t vt = rd32(o);

	if (!h || !xi_mapped(vt + VT_COLOUR, 4))
		return 0;
	res = guest_thiscall(FFXI_MODS_BAZAAR_ITEM_RES, h, 1, &a);
	if (!res)
		return 0;
	c = guest_thiscall(rd32(vt + VT_COLOUR), o, 2, (uint32_t[]){ it, res });
	return c && c != REFUSED;
}
#endif

int bio_ready(void)
{
#if defined(BAZAAR)
	return list() != 0;
#else
	return 0;
#endif
}

int bio_items(struct bio_item *out, int cap)
{
#if defined(BAZAAR)
	uint32_t o = list();
	int max = xi_game_container_max(0), n = 0;

	for (int i = 1; o && i < max && n < cap; ++i) {
		uint32_t it = xi_game_container_item(0, (uint32_t)i);
		uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;
		int sale;

		if (!id || id == 0xffff)
			continue;
		sale = xi_game_rd8(it + IT_FLAGS) == ON_SALE;
		if (!sale && !priceable(o, it, id))
			continue;
		out[n].slot = i;
		out[n].id = id;
		out[n].count = (int)xi_game_rd32(it + IT_COUNT);
		out[n].price = sale ? xi_game_rd32(it + IT_PRICE) : 0;
		if (faking() && i <= NITEMS && fake.price[i] >= 0)
			out[n].price = (uint32_t)fake.price[i];
		++n;
	}
	return n;
#else
	(void)out;
	(void)cap;
	return 0;
#endif
}

int bio_begin(void)
{
#if defined(BAZAAR)
	if (!list())
		return 0;
	if (!begun && faking())
		fprintf(stderr, "[bazaar] fake: 0x10B (0) not sent\n");
	else if (!begun)
		guest_call(FFXI_MODS_BAZAAR_OPEN, 1, (uint32_t[]){ 0 });
	begun = 1;
	return 1;
#else
	return 0;
#endif
}

int bio_price(int slot, uint32_t price)
{
#if defined(BAZAAR)
	if (slot <= 0 || price > BIO_MAX_PRICE || !bio_begin())
		return 0;
	if (faking()) {
		fprintf(stderr,
			"[bazaar] fake: 0x10A slot %d price %u not sent\n",
			slot, price);
		if (slot <= NITEMS)
			fake.price[slot] = price;
		return 1;
	}
	return (int)(guest_call(FFXI_MODS_BAZAAR_PRICE, 2,
				(uint32_t[]){ (uint32_t)slot, price }) &
		     0xff);
#else
	(void)slot;
	(void)price;
	return 0;
#endif
}

void bio_end(void)
{
#if defined(BAZAAR)
	struct bio_item items[NITEMS];
	int n, sale = 0;

	if (!begun)
		return;
	begun = 0;
	n = bio_items(items, NITEMS);
	for (int i = 0; i < n; ++i)
		sale |= items[i].price != 0;
	if (sale && faking())
		fprintf(stderr, "[bazaar] fake: 0x109 not sent\n");
	else if (sale)
		guest_call(FFXI_MODS_BAZAAR_CLOSE, 0, NULL);
#endif
}
