/*
 * The commands service (cmd.c): every line from the command line (typed,
 * macro, menu), and every line the host or a mod runs. Aliases, scripts and
 * the host's own commands live here. Then the "command" event (events.h),
 * then text_out, then the game.
 */
#ifndef XI_SVC_CMD_H
#define XI_SVC_CMD_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Routes a line from the command line, or an injected one. Returns 1 if
 * the host or a mod handled it, so the game doesn't see it.
 */
int xi_command(const char *line, int mode, int injected);
/*
 * Runs a script file (a kind's scripts/<name>.txt, or a path). Each line
 * runs as if typed. kind -1 tries xi, then ashita, then windower.
 */
int xi_exec_script(const char *name, int kind);
/* Scripts' waits, and the boot scripts on the first frame. */
void xi_cmd_frame(void);
/* Aliases: /alias add /foo /bar. NULL or "" removes one. */
void xi_alias_set(const char *name, const char *expansion);
/*
 * While on, a line the player typed skips aliases and the host's own
 * commands and goes to the command event first, so a mod taking typed
 * text (a macro line) gets "/addon ..." as text and nothing runs it.
 */
void xi_cmd_typed_text(int on);

/*
 * A command of a mod's own, by its first word without slashes. fn gets the
 * whole line; console is 1 for "//word" (Windower's console), 0 for
 * "/word". It returns 1 when it handled the line. Words are tried after
 * the host's own. Returns 0, or -1 if the table is full.
 */
int xi_cmd_add(const char *word, int (*fn)(const char *line, int console));

/*
 * Splits a line into words. Quotes group words, and "" is a literal
 * quote. Returns the count.
 */
int xi_cmd_words(const char *s, char words[][256], int max);
/* The rest of the line after skip words. */
const char *xi_cmd_rest(const char *s, int skip);

#ifdef __cplusplus
}
#endif

#endif
