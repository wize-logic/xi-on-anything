/*
 * Auction House bid results without the game's hold (aucbid.c). Game
 * thread.
 *
 * The server answers a bid with auction packet 0x4c, sub 0x0e. The game
 * keeps that answer for 180 to 299 ticks (three to five seconds) before
 * it shows the result. The hold is the client's own: its length comes
 * from the item and price. aucbid shows the result as the answer lands.
 * XI_MODS_GAME_AUCTION_WAIT=1 keeps the game's hold.
 *
 * XI_MODS_FAKE_AUCTION_BID=<result> keeps bids from the server. After a
 * second, aucbid_frame answers them with that result byte, as the server
 * would: 1 is a win, 0xc5 a failure.
 */
#ifndef MOD_AUCBID_H
#define MOD_AUCBID_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * A bid from XI_MODS_FAKE_AUCTION's keypad, which has no game window.
 * With XI_MODS_FAKE_AUCTION_BID set it is answered as above; the game's
 * hold, when kept, is played here since no window counts it down.
 */
void aucbid_fake_bid(unsigned int item, int stack, unsigned int price);
/* Delivers a fake answer when one is due. Call once a frame. */
void aucbid_frame(void);

#ifdef __cplusplus
}
#endif

#endif
