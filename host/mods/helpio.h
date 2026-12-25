/*
 * The game's Help Desk window, read and driven for helppage.cpp
 * (helpio.c). Game thread.
 *
 * The window ("faqsub") draws its own rows from text it holds: its first
 * list, the Q&A results the server finds for the keywords, and the
 * answer to one of them. helpio reads that text and hands the window
 * the keys it takes: a row, OK, or back.
 *
 * XI_MODS_FAKE_HELPDESK=1 walks the same steps with sample results and
 * logs each key.
 */
#ifndef MOD_HELPIO_H
#define MOD_HELPIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum helpio_step {
	HELPIO_NONE, /* no Help Desk window */
	HELPIO_BUSY, /* the game is loading or asking the server */
	HELPIO_MENU, /* its first list */
	HELPIO_TYPING, /* its keyword line is open */
	HELPIO_FOUND, /* the Q&A results */
	HELPIO_ANSWER, /* one answer */
	HELPIO_OTHER, /* a step of the window with no rows of ours */
};

enum {
	HELPIO_ROWS = 31,
	HELPIO_ROW = 160,
	HELPIO_TEXT = 4000,
	HELPIO_KEYWORDS = 32, /* the game's buffer, with its end */
};

int helpio_ready(void);
int helpio_fake(void);
/* Opens the game's Help Desk, as its main menu row does. */
int helpio_open(void);
int helpio_step(void);
/* The rows of HELPIO_MENU or HELPIO_FOUND, in game text. */
int helpio_rows(char rows[][HELPIO_ROW], int max);
/* HELPIO_ANSWER: its title and text, in game text. */
void helpio_answer(char *title, size_t tn, char *text, size_t n);
/* A row of HELPIO_FOUND, from 0. */
void helpio_pick(int row);
/*
 * HELPIO_MENU: picks the first list's row whose label is string table 9's
 * id, wherever the game put it.
 */
void helpio_pick_label(int id);
/* HELPIO_MENU: searches for keywords, in game text, as its line does. */
int helpio_search(const char *keywords);
/* 1 once for each Escape press since the last call. */
int helpio_escape_key(void);
/* HELPIO_TYPING: the keywords are done. */
void helpio_ok(void);
/* One step back, as the game's cancel key; at its first list, Back. */
void helpio_back(void);
/* Steps back until the window is closed. */
void helpio_close(void);
/* Notes the game's windows open now, before the Help Desk opens any. */
void helpio_mark(void);
/*
 * Closes the windows opened since helpio_mark, such as the primer
 * (guide00), with their own cancel key, else by name.
 */
void helpio_close_opened(void);
/*
 * 0 when the window could not load its Q&A files (kb_faq.pib and the
 * rest, 0x10217960): the game refuses Q&A then, with its error sound.
 */
int helpio_qa_ready(void);

#ifdef __cplusplus
}
#endif

#endif
