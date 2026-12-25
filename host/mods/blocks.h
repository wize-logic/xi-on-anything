/* The game wraps blocks.c installs (recomp/meta/builds.json "wraps"). */
#ifndef MOD_BLOCKS_H
#define MOD_BLOCKS_H

#include "build.h"
#include "runtime.h"

#if defined(FFXI_WRAP_MENU_OPEN)
extern GuestFn rt_wrap_menu_open;
extern const GuestFn rt_orig_menu_open;
#endif
#if defined(FFXI_WRAP_MACRO_UPDATE)
extern GuestFn rt_wrap_macro_update;
extern const GuestFn rt_orig_macro_update;
#endif
#if defined(FFXI_WRAP_MAGIC_OPEN)
extern GuestFn rt_wrap_magic_open;
extern const GuestFn rt_orig_magic_open;
#endif
#if defined(FFXI_WRAP_TGT_ICONS_DRAW)
extern GuestFn rt_wrap_tgt_icons_draw;
extern const GuestFn rt_orig_tgt_icons_draw;
#endif
#if defined(FFXI_WRAP_EQUIP_OPEN)
extern GuestFn rt_wrap_equip_open;
extern const GuestFn rt_orig_equip_open;
#endif
#if defined(FFXI_WRAP_MAIN_MENU_OPEN)
extern GuestFn rt_wrap_main_menu_open;
extern const GuestFn rt_orig_main_menu_open;
#endif
#if defined(FFXI_WRAP_KEY_ACTION)
extern GuestFn rt_wrap_key_action;
extern const GuestFn rt_orig_key_action;
/* Layout's touch keys, as the game's key actions (layoutio.c). */
void layoutio_key_action(Guest *g);
#endif
#if defined(FFXI_WRAP_AUC_BID_RESULT) && defined(FFXI_WRAP_AUC_BID_SEND)
extern GuestFn rt_wrap_auc_bid_result;
extern const GuestFn rt_orig_auc_bid_result;
extern GuestFn rt_wrap_auc_bid_send;
extern const GuestFn rt_orig_auc_bid_send;
/* Auction House bids answer without the game's hold (aucbid.c). */
void aucbid_result(Guest *g);
void aucbid_send(Guest *g);
#endif

#endif
