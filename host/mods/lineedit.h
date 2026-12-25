/*
 * Typing a short text for a mod screen (lineedit.c), such as a macro line
 * or name. It uses the game's own input line, as the messaging screens do,
 * so the phone keyboard and auto-translate work as they do for chat.
 *
 * The text goes in the input line. While le_poll says LE_TYPING, the
 * screen shows what is typed. Enter gives LE_DONE: the line is taken
 * before the game runs it, so it is never said or run. Escape gives
 * LE_CANCEL.
 *
 * The host's own commands and aliases are off for the typed line, so
 * "/addon ..." is taken as text too.
 *
 * Game thread.
 */
#ifndef MOD_LINEEDIT_H
#define MOD_LINEEDIT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LE_IDLE, LE_TYPING, LE_DONE, LE_CANCEL };

/*
 * Opens the input line with text, for at most max bytes of game text.
 * Returns 0 if the input line is in use or could not be opened.
 */
int le_begin(const char *text, int max);
/*
 * Once a frame. out gets what is typed so far (LE_TYPING) or what Enter
 * took (LE_DONE), cut to max bytes without splitting a letter or an
 * auto-translate phrase. LE_DONE and LE_CANCEL are given once, then
 * LE_IDLE.
 */
int le_poll(char *out, size_t n);
/*
 * Stops taking the line and shuts the input line with Escape. Call
 * le_frame every frame, which lets the key go.
 */
void le_end(void);
void le_frame(void);
int le_active(void);

#ifdef __cplusplus
}
#endif

#endif
