/*
 * Synthesis (synthpage.cpp): the game's synthesis as a screen of the main
 * menu mod (hub.cpp), drawn in its sheet with the menu list. Its two rows,
 * Crystal Synthesis and History, are a switch at the top. Game thread.
 */
#ifndef MOD_SYNTHPAGE_H
#define MOD_SYNTHPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum SynthTap {
	SYNTH_STAY,
	SYNTH_BACK,
	SYNTH_CLOSE, /* close the sheet */
};

/* The build can synthesize. */
bool synth_ready(void);
void synth_open(void);
void synth_close(void);
void synth_frame(void);
void synth_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum SynthTap. */
int synth_pointer(int id, int phase, float x, float y);

#endif
