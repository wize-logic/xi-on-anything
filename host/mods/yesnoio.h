/*
 * The game's small prompts, read and answered for yesno.cpp (yesnoio.c):
 * its yes/no windows, its one-key notice and the K.O. window. Game
 * thread.
 *
 * XI_MODS_FAKE_YESNO=1 shows a sample yes/no and logs the answer. "ok"
 * or "dead" in place of 1 shows that kind.
 */
#ifndef MOD_YESNOIO_H
#define MOD_YESNOIO_H

#ifdef __cplusplus
extern "C" {
#endif

enum yn_kind {
	YN_NONE,
	YN_ASK, /* rows: 1 Yes, 2 No */
	YN_OK, /* row 1 */
	YN_DEAD, /* row 1: give up and return to the home point */
};

enum { YN_ROW_YES = 1, YN_ROW_NO = 2, YN_TEXT = 512 };

struct yn {
	int kind; /* enum yn_kind */
	unsigned int menu; /* the game's window, to tell prompts apart */
	char name[17]; /* its layout name, as "yesno" */
	char text[YN_TEXT]; /* its question in game text, or "" */
	int cursor; /* the row under the game's cursor, from 1; 0 if none */
};

/* The newest prompt open. Returns its kind. */
int yn_read(struct yn *out);
/* 1 if a layout name (16 bytes, as "menu    yesno   ") is a prompt's. */
int yn_prompt_name(const char *name);
/* Answers it as a confirm on that row does. */
void yn_answer(const struct yn *y, int row);
/* Cancels it, as the game's cancel key does. */
void yn_cancel(const struct yn *y);
/*
 * For the other mods' fakes: shows one yes/no with the game's text cat/id
 * in place of the game's own window, and calls done with the answer.
 */
void yn_fake_ask(int cat, int id, void (*done)(int yes));
/*
 * 1 once for each Escape press since the last call, read from the
 * keyboard as the game reads it, so keys sent below SDL count too.
 */
int yn_escape_key(void);

#ifdef __cplusplus
}
#endif

#endif
