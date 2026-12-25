/*
 * A log of the game's windows as they open and close (winlog.c). Game
 * thread.
 *
 * XI_MODS_WINLOG=1 logs "[win] open <name>" and "[win] close <name>" for
 * every window in the window manager's list, hidden ones too. It tells
 * which windows a play session meets, and so what the touch screens
 * still miss.
 */
#ifndef MOD_WINLOG_H
#define MOD_WINLOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Compares the window list with the last frame's. Call once a frame. */
void winlog_frame(void);

#ifdef __cplusplus
}
#endif

#endif
