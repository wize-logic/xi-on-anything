/* The player's macros and their runner (macros.c). */
#ifndef MOD_MACROS_H
#define MOD_MACROS_H

#ifdef __cplusplus
extern "C" {
#endif

enum { MACRO_LINES = 6 };

struct macro {
	char name[11];
	char line[MACRO_LINES][62];
};

/* One set: Ctrl 1-0 are m[0..9], Alt 1-0 are m[10..19]. */
struct macro_set {
	struct macro m[20];
};

/* The character's USER/<id>/ folder, with its slash; "" if not found. */
const char *macros_user_dir(void);
/* Set (0-9) of book (0-39). 0 if the file is missing. */
int macros_load(int book, int set, struct macro_set *out);
void macros_run(const struct macro *m);
int macros_running(void);
/* Game thread, every frame: sends the next line when its wait is over. */
void macros_frame(double dt);

#ifdef __cplusplus
}
#endif
#endif
