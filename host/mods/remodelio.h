/*
 * Remodel in your Mog House, as the game's style list does (remodelio.c).
 * Game thread.
 *
 * remodelio_change makes the list's client checks, then sends what its
 * question's yes sends.
 *
 * XI_MODS_FAKE_REMODEL=1 logs the change instead. With
 * XI_MODS_FAKE_MOGHOUSE=1 the Mog House checks pass anywhere.
 */
#ifndef MOD_REMODELIO_H
#define MOD_REMODELIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { REMODELIO_STYLES = 4 };

int remodelio_ready(void);
int remodelio_fake(void);
/* Style i's name, in the game's text (not UTF-8). */
void remodelio_name(int i, char *out, size_t n);
/* Style i may be picked: the last needs a key item. */
int remodelio_open(int i);
/* In your Mog House and the game takes the change now. */
int remodelio_ok(void);
int remodelio_change(int i);
/* The game's question, in its text. "" if it has none. */
void remodelio_question(char *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif
