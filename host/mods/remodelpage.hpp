/*
 * Remodel (remodelpage.cpp): the Mog House's Remodel as a screen of
 * the main menu mod (hub.cpp), drawn in its sheet. Game thread.
 */
#ifndef MOD_REMODELPAGE_H
#define MOD_REMODELPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum RemodelTap {
	REMODEL_STAY,
	REMODEL_BACK,
	REMODEL_CLOSE,
};

bool remodel_ready(void);
void remodel_open(void);
void remodel_close(void);
void remodel_frame(void);
void remodel_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum RemodelTap. */
int remodel_pointer(int id, int phase, float x, float y);

#endif
