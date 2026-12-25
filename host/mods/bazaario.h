/*
 * The game's bazaar prices (bazaario.c), for the Bazaar screen
 * (bazaarpage.cpp). Game thread.
 *
 * Prices go out as the game's Set Bazaar sends them: 0x10B when pricing
 * starts, 0x10A per item, and 0x109 at the end when anything is on sale.
 * The prices themselves are read back from the inventory, where the game
 * keeps them.
 *
 * XI_MODS_FAKE_BAZAAR=1 logs the three sends instead, and the list shows
 * the logged prices.
 *
 * Every call returns 0, or an empty list, when the build lacks the
 * addresses.
 */
#ifndef MOD_BAZAARIO_H
#define MOD_BAZAARIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { BIO_MAX_PRICE = 99999999 };

/* An inventory item the game lets you price. */
struct bio_item {
	int slot, id, count;
	uint32_t price; /* 0 when not on sale */
};

int bio_ready(void);
/* Up to cap items, in inventory order. */
int bio_items(struct bio_item *out, int cap);
/* Starts pricing (0x10B), once until bio_end. */
int bio_begin(void);
/* Sets slot's price; 0 takes it off sale (0x10A). */
int bio_price(int slot, uint32_t price);
/* Ends pricing: 0x109 when anything is on sale, as the game sends it. */
void bio_end(void);

#ifdef __cplusplus
}
#endif

#endif
