/*
 * The bottom screen's controls (platforms/anbernic/touch_ui.c) without a
 * device: what each touch sends to the game. Given a FINAL FANTASY XI folder
 * and an output folder, it also draws each page as a PPM picture.
 */
#include <SDL3/SDL_scancode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panel_draw.h"
#include "touch_ui.h"

enum { W = 1024, H = 768 };

static char g_log[1024];
static int g_fails;

static void on_key(int code, int down)
{
	size_t n = strlen(g_log);

	snprintf(g_log + n, sizeof(g_log) - n, "%c%d ", down ? '+' : '-', code);
}

static void on_text(const char *s)
{
	size_t n = strlen(g_log);

	snprintf(g_log + n, sizeof(g_log) - n, "'%s' ", s);
}

static void on_look(int x, int y)
{
	size_t n = strlen(g_log);

	snprintf(g_log + n, sizeof(g_log) - n, "look(%d,%d) ", x, y);
}

static void on_command(const char *line)
{
	size_t n = strlen(g_log);

	snprintf(g_log + n, sizeof(g_log) - n, "%s ", line);
}

static void expect(const char *what, const char *log)
{
	if (strcmp(g_log, log)) {
		printf("FAIL %s: \"%s\", want \"%s\"\n", what, g_log, log);
		g_fails++;
	}
	g_log[0] = 0;
}

static const struct tui_key *find(const struct tui *t, const char *label)
{
	for (int i = 0; i < t->nkeys; ++i)
		if (!strcmp(t->keys[i].label, label))
			return &t->keys[i];
	printf("FAIL no key %s\n", label);
	exit(1);
}

static void tap_key(struct tui *t, const struct tui_key *k)
{
	const struct tui_rect r = k->r;

	tui_touch(t, 0, TUI_DOWN, r.x + r.w / 2, r.y + r.h / 2);
	tui_touch(t, 0, TUI_UP, r.x + r.w / 2, r.y + r.h / 2);
}

/* The nth key of a kind */
static const struct tui_key *nth(const struct tui *t, enum tui_kind kind, int n)
{
	for (int i = 0; i < t->nkeys; ++i)
		if (t->keys[i].kind == kind && t->keys[i].n == n)
			return &t->keys[i];
	printf("FAIL no key of kind %d number %d\n", kind, n);
	exit(1);
}

static void touch(struct tui *t, int id, enum tui_phase phase,
		  const char *label)
{
	const struct tui_rect r = find(t, label)->r;

	tui_touch(t, id, phase, r.x + r.w / 2, r.y + r.h / 2);
}

static void tap(struct tui *t, const char *label)
{
	tap_key(t, find(t, label));
}

static const struct tui_game GAME = {
	.in_game = 1,
	.party = { { "Tarutaru", 1204, 868, 1450, 92, 100, 1, 0 },
		   { "Mithra", 611, 90, 300, 44, 21, 1, 1 },
		   { "Galka", 212, 0, 3000, 12, 0, 1, 0 },
		   { "Elvaan", 0, 0, 0, 0, 0, 0, 0 } },
	.target = "Goblin Smithy",
	.target_hp = 68,
	.target_yalms10 = 74,
	.locked = 1,
	.casting = 45,
	.zone = "Southern San d'Oria",
	.job = "WHM75/BLM37",
	.macro_book = 1,
	.macro_page = 2,
	.macro = { "Cure IV", "Haste",	"Raise II", "",	      "Regen",
		   "",	      "",	"",	    "",	      "Warp",
		   "Sleep",   "Dia II", "Paralyze", "",	      "",
		   "",	      "",	"Rest",	    "Follow", "Invisibl" },
};

static void picture(struct tui *t, const char *folder, const char *name)
{
	static uint32_t px[W * H];
	char path[512];
	FILE *f;

	panel_draw(t, &GAME, px);
	snprintf(path, sizeof(path), "%s/%s.ppm", folder, name);
	f = fopen(path, "wb");
	if (!f)
		return;
	fprintf(f, "P6 %d %d 255\n", W, H);
	for (int i = 0; i < W * H; ++i)
		fwrite(&px[i], 1, 3, f);
	fclose(f);
}

static void test_layout(struct tui *t, const char *page)
{
	for (int i = 0; i < t->nkeys; ++i) {
		const struct tui_rect *a = &t->keys[i].r;

		if (a->x < 0 || a->y < 0 || a->x + a->w > W ||
		    a->y + a->h > H || a->w < 58 || a->h < 72) {
			printf("FAIL %s: key %d is off the screen or small\n",
			       page, i);
			g_fails++;
		}
		for (int j = 0; j < i; ++j) {
			const struct tui_rect *b = &t->keys[j].r;

			if (a->x < b->x + b->w && b->x < a->x + a->w &&
			    a->y < b->y + b->h && b->y < a->y + a->h) {
				printf("FAIL %s: key %d covers %d\n", page, i,
				       j);
				g_fails++;
			}
		}
	}
}

int main(int argc, char **argv)
{
	static const struct tui_ops OPS = { on_key, on_text, on_look,
					    on_command };
	static struct tui t;
	char s[128];

	tui_init(&t, W, H, &OPS);
	if (argc > 2 && !panel_art_load(argv[1], 1)) {
		printf("FAIL no art in %s\n", argv[1]);
		return 1;
	}
	test_layout(&t, "main");
	touch(&t, 5, TUI_DOWN, "Menu");
	if (argc > 2)
		picture(&t, argv[2], "main");
	tui_release(&t);
	g_log[0] = 0;

	/* the tabs change the page and send nothing */
	tap(&t, "Commands");
	test_layout(&t, "commands");
	if (argc > 2)
		picture(&t, argv[2], "commands");
	tap(&t, "Heal");
	expect("a command", "/heal ");
	tap(&t, "Macros");
	test_layout(&t, "macros");
	if (argc > 2)
		picture(&t, argv[2], "macros");
	expect("to the macros", "");

	/* a macro holds its Ctrl or Alt around the digit, and types nothing */
	tap_key(&t, nth(&t, TUI_MACRO, 12));
	snprintf(s, sizeof(s), "+%d +%d -%d -%d ", SDL_SCANCODE_LALT,
		 SDL_SCANCODE_3, SDL_SCANCODE_3, SDL_SCANCODE_LALT);
	expect("alt macro", s);

	/* the macro sets go round, 1 to 10 */
	t.macro_set = 10;
	tap_key(&t, nth(&t, TUI_ARROW, 1));
	t.macro_set = 1;
	tap_key(&t, nth(&t, TUI_ARROW, -1));
	tap_key(&t, nth(&t, TUI_ARROW, 1));
	expect("macro sets", "/macro set 1 /macro set 10 /macro set 2 ");

	/* the game's own commands, once each */
	tap(&t, "Main");
	tap(&t, "Map");
	tap_key(&t, nth(&t, TUI_MEMBER, 2));
	expect("commands", "/map /target <p2> ");

	/* the camera: rest near the landing point, full far away, then off */
	tui_touch(&t, 4, TUI_DOWN, 700, 300);
	tui_touch(&t, 4, TUI_MOVE, 705, 296);
	expect("camera at rest", "look(0,0) ");
	tui_touch(&t, 4, TUI_MOVE, 1000, 300);
	expect("camera right", "look(32767,0) ");
	/* a second finger presses a key while the first turns the camera */
	touch(&t, 5, TUI_DOWN, "OK");
	touch(&t, 5, TUI_UP, "OK");
	snprintf(s, sizeof(s), "+%d -%d ", SDL_SCANCODE_RETURN,
		 SDL_SCANCODE_RETURN);
	expect("a key while turning", s);
	tui_touch(&t, 4, TUI_UP, 1000, 300);
	expect("camera let go", "look(0,0) ");
	touch(&t, 5, TUI_DOWN, "Menu");
	tui_release(&t);
	snprintf(s, sizeof(s), "+%d -%d ", SDL_SCANCODE_KP_MINUS,
		 SDL_SCANCODE_KP_MINUS);
	expect("fingers lost", s);

	tap(&t, "Macros");
	tap(&t, "Keyboard");
	expect("to the keyboard", "");
	test_layout(&t, "keyboard");
	tap(&t, "a");
	snprintf(s, sizeof(s), "+%d 'a' -%d ", SDL_SCANCODE_A, SDL_SCANCODE_A);
	expect("a letter", s);

	/* Shift once: one capital, then small letters again */
	tap(&t, "Shift");
	tap(&t, "a");
	tap(&t, "2");
	snprintf(s, sizeof(s), "+%d +%d 'A' -%d -%d +%d '2' -%d ",
		 SDL_SCANCODE_LSHIFT, SDL_SCANCODE_A, SDL_SCANCODE_A,
		 SDL_SCANCODE_LSHIFT, SDL_SCANCODE_2, SDL_SCANCODE_2);
	expect("shift once", s);

	/* Shift twice: locked until pressed again */
	tap(&t, "Shift");
	tap(&t, "Shift");
	tap(&t, "2");
	tap(&t, "/");
	if (argc > 2)
		picture(&t, argv[2], "keys");
	tap(&t, "Shift");
	snprintf(s, sizeof(s), "+%d +%d '@' -%d +%d '?' -%d -%d ",
		 SDL_SCANCODE_LSHIFT, SDL_SCANCODE_2, SDL_SCANCODE_2,
		 SDL_SCANCODE_SLASH, SDL_SCANCODE_SLASH, SDL_SCANCODE_LSHIFT);
	expect("shift locked", s);

	/* Ctrl goes with the next key only, which types nothing */
	tap(&t, "Ctrl");
	tap(&t, "m");
	snprintf(s, sizeof(s), "+%d +%d -%d -%d ", SDL_SCANCODE_LCTRL,
		 SDL_SCANCODE_M, SDL_SCANCODE_M, SDL_SCANCODE_LCTRL);
	expect("ctrl and a letter", s);

	/* leaving the page lets go of what was on */
	tap(&t, "Alt");
	tap(&t, "Game");
	if (t.page != TUI_PAGE_MACROS) {
		printf("FAIL the keyboard goes back to page %d\n", t.page);
		g_fails++;
	}
	snprintf(s, sizeof(s), "+%d -%d ", SDL_SCANCODE_LALT,
		 SDL_SCANCODE_LALT);
	expect("leaving with alt on", s);

	printf(g_fails ? "touch_ui_test: %d failed\n" : "touch_ui_test: ok\n",
	       g_fails);
	return g_fails != 0;
}
