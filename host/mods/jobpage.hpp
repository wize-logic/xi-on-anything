/*
 * Change Jobs (jobpage.cpp): the Mog House's Change Jobs as a screen of
 * the main menu mod (hub.cpp), drawn in its sheet. Game thread.
 */
#ifndef MOD_JOBPAGE_H
#define MOD_JOBPAGE_H

#include "imgui.h"

/* What a tap asks of the hub. */
enum JobTap {
	JOB_STAY,
	JOB_BACK,
	JOB_CLOSE,
};

bool job_ready(void);
void job_open(void);
void job_close(void);
void job_frame(void);
void job_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt);
/* A pointer that went down on the sheet. Returns enum JobTap. */
int job_pointer(int id, int phase, float x, float y);

#endif
