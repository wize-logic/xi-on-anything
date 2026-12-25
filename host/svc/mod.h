/*
 * The API a native mod builds on: every host service. A mod includes it as
 * "xi_mod.h" (generated/, which forwards here) and defines its entry point:
 *
 *	int mod_<name>(void);
 *
 * It runs once at setup and returns 0, or -1 if the mod cannot run.
 */
#ifndef XI_SVC_MOD_H
#define XI_SVC_MOD_H

#include "../../runtime/portable/gthread.h"
#include "../../runtime/runtime.h"
#include "../frame.h"
#include "chat.h"
#include "claims.h"
#include "cmd.h"
#include "config.h"
#include "draw.h"
#include "events.h"
#include "game.h"
#include "gameui.h"
#include "keys.h"
#include "life.h"
#include "mods.h"
#include "overlay.h"
#include "packets.h"
#include "panel.h"
#include "res.h"
#include "xi.h"

#endif
