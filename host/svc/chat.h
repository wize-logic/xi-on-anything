/*
 * The chat service: the command line, the chat log and the chat input line
 * (chat.c). Commands and chat lines are raised on the event bus.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Queues a line for the game alone, next frame. It has already been
 * through the host's commands and the addons: a line text_out changed,
 * or an alias nobody handled.
 */
void xi_chat_queue_game(int mode, const char *line);
/* How much of a line the game's command parser gets (chat.c has why). */
size_t xi_game_line_len(const char *line);
/*
 * Whether text_in sees the game's own lines (chat, battle and system
 * messages), not only the host's.
 */
int xi_chat_game_lines(void);

/* Installs the chat hooks. Call once, before the game starts. */
void xi_chat_init(void);
/* Runs the chat lines and commands queued for the game. Each frame. */
void xi_chat_frame(void);
/* The chat input line's text and whether it is open. */
int xi_chat_input(char *out, size_t n);
int xi_chat_input_open(void);
/*
 * Whether the player is typing in the chat line (state 4 or 5; 3 is
 * idle). iOS shows its keyboard then.
 */
int xi_chat_typing(void);
/* Replaces the chat line's text and puts the cursor at its end. */
void xi_chat_set_input(const char *text);

#ifdef __cplusplus
}
#endif
