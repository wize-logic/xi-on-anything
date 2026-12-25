/*
 * Edit Equip. Set (eqsetpage.cpp): the Macros screen's second mode
 * (macropage.cpp), drawn in its body under the mode keys. Game thread.
 */
#ifndef MOD_EQSETPAGE_H
#define MOD_EQSETPAGE_H

#include "imgui.h"

#include "menulist.hpp"

/* Body spot ids from EQSET_SPOT * 10000 up are this screen's. */
enum { EQSET_SPOT = 20 };

bool eqset_ready(void);
void eqset_open(MenuList *l);
void eqset_close(void);
void eqset_frame(void);
/* The body below the mode keys: a to b. */
void eqset_draw(ImDrawList *dl, ImVec2 a, ImVec2 b);
void eqset_tap(int spot);
/* Back closes the slot's options first. False when there were none. */
bool eqset_back(void);

#endif
