/*
 * Command routing for every line from the command line (typed, macro,
 * menu) and every line the host or an addon runs. In order:
 *
 * 1. Aliases expand (Ashita's /alias, Windower's alias), then the line
 *    routes again.
 * 2. The host's own commands:
 *    - "//exec" and "/exec", "//bind" and "/bind", "//unbind" and
 *      "/unbind", "//alias" and "/alias".
 *    - "//input" sends a line to the game. "//echo" writes to the chat
 *      log.
 *    - "/fx set" changes one scene-effect setting.
 *    - "/fx prof" shows the GPU's time per scene-effects pass (gfx.h,
 *      gfx_pass_report).
 *    - "/menu set" sets a Config row as the menu does; "/menu dump" logs
 *      every row (modern.h).
 *    - Then the words mods added with xi_cmd_add. The addon host adds
 *      "/addon", Windower's "//lua", "/load" and "//config".
 * 3. The command event (events.h). Every client sees the line; one may
 *    block it.
 * 4. A line nobody handled that starts with "//" is an error. It never
 *    goes to the server as chat.
 * 5. Otherwise text_out, where addons may change the line, then the game.
 *
 * Scripts run a line at a time. xi/scripts/boot.txt,
 * ashita/scripts/default.txt and windower/scripts/init.txt run on the
 * first frame; "//exec <name>" runs others. "/wait n" and "//wait n" delay
 * the lines after them. A Windower script's lines are console commands,
 * so those without a leading "/" get "//".
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "../frame.h"
#include "../frametrace.h"
#include "../modern.h"
/* gfx.h, through the render queue where the build has one (OpenGL). */
#include "../../runtime/portable/gfx/gfx_queue.h"
#include "chat.h"
#include "cmd.h"
#include "events.h"
#include "keys.h"
#include "plat.h"
#include "xi.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#define CHAT_MODE 207

static void chatf(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	xi_chat_write(CHAT_MODE, line);
}

/*
 * /frametrace [seconds] [gpu]: a frame-by-frame trace for stutter reports
 * (host/frametrace.h), 60 seconds unless given; gpu times the GPU's passes
 * too. /frametrace stop ends it.
 */
static void frametrace_cmd(const char *arg)
{
	if (!strcasecmp(arg, "stop")) {
		if (!frametrace_active())
			chatf("frametrace: not running");
		else {
			frametrace_stop();
			chatf("frametrace: saved %s", frametrace_path());
		}
		return;
	}
	if (frametrace_active()) {
		chatf("frametrace: already recording to %s", frametrace_path());
		return;
	}
	char *end;
	unsigned long s = strtoul(arg, &end, 10);
	int gpu = 0;

	if (end == arg)
		s = 60;
	while (*end == ' ')
		++end;
	if (!strcasecmp(end, "gpu"))
		gpu = 1, end += 3;
	if (!s || s > 3600 || *end) {
		chatf("usage: /frametrace [seconds, 1 to 3600] [gpu] or /frametrace stop");
		return;
	}
	if (!frametrace_start((unsigned int)s, gpu))
		chatf("frametrace: cannot write %s", frametrace_path());
	else
		chatf("frametrace: recording %lu s to %s", s,
		      frametrace_path());
}

/* --- words ---------------------------------------------------------------- */

int xi_cmd_words(const char *s, char words[][256], int max)
{
	int n = 0;
	while (*s && n < max) {
		while (*s == ' ' || *s == '\t')
			++s;
		if (!*s)
			break;
		size_t o = 0;
		if (*s == '"') {
			++s;
			while (*s && !(*s == '"' && s[1] != '"')) {
				if (*s == '"')
					++s;
				if (o + 1 < 256)
					words[n][o++] = *s;
				++s;
			}
			if (*s == '"')
				++s;
		} else
			while (*s && *s != ' ' && *s != '\t') {
				if (o + 1 < 256)
					words[n][o++] = *s;
				++s;
			}
		words[n++][o] = 0;
	}
	return n;
}

const char *xi_cmd_rest(const char *s, int skip)
{
	for (int i = 0; i < skip; ++i) {
		while (*s == ' ' || *s == '\t')
			++s;
		if (*s == '"') {
			++s;
			while (*s && !(*s == '"' && s[1] != '"'))
				s += *s == '"' ? 2 : 1;
			if (*s)
				++s;
		} else
			while (*s && *s != ' ' && *s != '\t')
				++s;
	}
	while (*s == ' ' || *s == '\t')
		++s;
	return s;
}

/* --- aliases -------------------------------------------------------------- */

typedef struct Alias {
	char name[64];
	char *expansion;
	struct Alias *next;
} Alias;
static Alias *g_aliases;

void xi_alias_set(const char *name, const char *expansion)
{
	Alias **pp = &g_aliases;
	for (; *pp; pp = &(*pp)->next)
		if (!strcasecmp((*pp)->name, name))
			break;
	if (!expansion || !*expansion) {
		if (*pp) {
			Alias *a = *pp;
			*pp = a->next;
			free(a->expansion);
			free(a);
		}
		return;
	}
	if (!*pp) {
		*pp = (Alias *)calloc(1, sizeof **pp);
		snprintf((*pp)->name, sizeof(*pp)->name, "%s", name);
	}
	free((*pp)->expansion);
	(*pp)->expansion = strdup(expansion);
}

static const Alias *alias_of(const char *word)
{
	for (const Alias *a = g_aliases; a; a = a->next)
		if (!strcasecmp(a->name, word))
			return a;
	return NULL;
}

/* --- scripts -------------------------------------------------------------- */

typedef struct Line {
	char *text;
	int kind;
	struct Line *next;
} Line;
typedef struct Script {
	Line *lines;
	uint64_t resume_ms;
	struct Script *next;
} Script;
static Script *g_scripts;

static uint64_t now_ms(void)
{
	return rt_monotonic_ns() / 1000000ull;
}

int xi_exec_script(const char *name, int kind)
{
	char raw[1200], path[1200];
	const char *ext = strchr(name, '.') ? "" : ".txt";
	FILE *f = NULL;
	int kinds[3] = { kind, -1, -1 };
	if (kind < 0)
		kinds[0] = XI_KIND_XI, kinds[1] = XI_KIND_ASHITA,
		kinds[2] = XI_KIND_WINDOWER;
	for (int i = 0; i < 3 && !f && kinds[i] >= 0; ++i) {
		snprintf(raw, sizeof raw, "%sscripts/%s%s",
			 xi_kind_root(kinds[i]), name, ext);
		f = fopen(xi_host_path(raw, path, sizeof path), "rb");
		if (f)
			kind = kinds[i];
	}
	if (!f)
		return 0;
	Script *s = (Script *)calloc(1, sizeof *s);
	Line **tail = &s->lines;
	char buf[1024];
	while (fgets(buf, sizeof buf, f)) {
		char *p = buf;
		if ((unsigned char)p[0] == 0xEF &&
		    (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
			p += 3; /* a UTF-8 BOM */
		while (*p == ' ' || *p == '\t')
			++p;
		size_t l = strlen(p);
		while (l && (p[l - 1] == '\n' || p[l - 1] == '\r' ||
			     p[l - 1] == ' ' || p[l - 1] == '\t'))
			p[--l] = 0;
		if (!l || p[0] == '#' || (p[0] == '-' && p[1] == '-'))
			continue;
		Line *ln = (Line *)calloc(1, sizeof *ln);
		char line[1100];
		if (kind == XI_KIND_WINDOWER && p[0] != '/')
			snprintf(line, sizeof line, "//%s", p);
		else
			snprintf(line, sizeof line, "%s", p);
		ln->text = strdup(line);
		ln->kind = kind;
		*tail = ln;
		tail = &ln->next;
	}
	fclose(f);
	Script **sp = &g_scripts;
	while (*sp)
		sp = &(*sp)->next;
	*sp = s;
	xi_log("script %s (%s)", path, xi_kind_name[kind]);
	return 1;
}

/* A wait line: its seconds, or -1. */
static double wait_of(const char *line)
{
	const char *p = line;
	while (*p == '/')
		++p;
	if (strncasecmp(p, "wait", 4) || (p[4] && p[4] != ' '))
		return -1;
	return atof(p + 4);
}

void xi_cmd_frame(void)
{
	static int booted;
	if (!booted && !FFXI_FEATURE_ADDONS)
		booted =
			1; /* older builds: no addons, so not their startup scripts either (recomp/meta/features.json) */
	if (!booted) {
		booted = 1;
		xi_exec_script("boot", XI_KIND_XI);
		xi_exec_script("default", XI_KIND_ASHITA);
		xi_exec_script("init", XI_KIND_WINDOWER);
	}
	uint64_t t = now_ms();
	for (Script **sp = &g_scripts; *sp;) {
		Script *s = *sp;
		while (s->lines && t >= s->resume_ms) {
			Line *ln = s->lines;
			s->lines = ln->next;
			double w = wait_of(ln->text);
			if (w >= 0)
				s->resume_ms = t + (uint64_t)(w * 1000.0);
			else
				xi_chat_queue(1, ln->text);
			free(ln->text);
			free(ln);
		}
		if (!s->lines) {
			*sp = s->next;
			free(s);
			continue;
		}
		sp = &s->next;
	}
}

/* --- the host's commands -------------------------------------------------- */

/*
 * /fx prof turns on timing of the GPU's effects passes. It stays on, and
 * each /fx prof shows the last two seconds' averages. /fx prof off turns
 * it off. FFXI_PROFILE=1 keeps it on for the log.
 */
static void fx_prof(const char *op)
{
	static int on;
	if (!strcasecmp(op, "off")) {
		gfx_pass_timing(0), on = 0;
		chatf("fx prof: off");
		return;
	}
	char lines[6][96];
	int n = gfx_pass_report(lines, 6);
	if (!on) {
		gfx_pass_timing(1), on = 1;
		if (!n) {
			chatf("fx prof: timing the effects' passes on the GPU; /fx prof again in two seconds for the numbers");
			return;
		}
	}
	if (!n)
		chatf("fx prof: nothing timed yet (this back end may have no GPU timestamps per pass)");
	for (int i = 0; i < n;
	     ++i) /* to chat and to the log, as /addon prof's */
		chatf("%s%s", i ? "" : "fx prof: ", lines[i]),
			xi_log("fx prof: %s", lines[i]);
}

/* --- mods' commands ------------------------------------------------------- */

struct cmd_word {
	char word[32];
	int (*fn)(const char *line, int console);
};

static struct cmd_word g_words[32];
static int g_nwords;

int xi_cmd_add(const char *word, int (*fn)(const char *line, int console))
{
	if (g_nwords == (int)ARRAY_SIZE(g_words))
		return -1;
	snprintf(g_words[g_nwords].word, sizeof(g_words[0].word), "%s",
		 word);
	g_words[g_nwords++].fn = fn;
	return 0;
}

static int host_command(const char *line)
{
	int dbl = line[0] == '/' && line[1] == '/';
	const char *body = line + (dbl ? 2 : line[0] == '/' ? 1 : 0);
	char w[8][256];
	int n = xi_cmd_words(body, w, 8);
	if (!n)
		return 0;
	const char *c = w[0];
	if (!strcasecmp(c, "exec")) {
		if (n < 2 || !xi_exec_script(w[1], dbl ? -1 : XI_KIND_ASHITA))
			if (n < 2 || !xi_exec_script(w[1], -1))
				chatf("exec: no script %s", n > 1 ? w[1] : "");
		return 1;
	}
	if (!strcasecmp(c, "bind")) {
		if (n < 2 || !strcasecmp(w[1], "list"))
			return xi_bind_list(), 1;
		/*
		 * Ashita: /bind [down|up] key command
		 * Windower: bind key [up] command
		 */
		int arg = 1, up = 0;
		if (!strcasecmp(w[arg], "down"))
			++arg;
		else if (!strcasecmp(w[arg], "up"))
			up = 1, ++arg;
		if (arg >= n)
			return chatf("usage: bind <key> <command>"), 1;
		const char *key = w[arg];
		int cmd_at = arg + 1;
		if (cmd_at < n && !strcasecmp(w[cmd_at], "up"))
			up = 1, ++cmd_at;
		const char *command = xi_cmd_rest(body, cmd_at);
		if (!*command)
			return chatf("usage: bind <key> <command>"), 1;
		char cmdline[1100];
		/*
		 * A Windower console bind runs a console command: input /ma
		 * ... or another console line.
		 */
		if (dbl && command[0] != '/')
			snprintf(cmdline, sizeof cmdline, "//%s", command);
		else
			snprintf(cmdline, sizeof cmdline, "%s", command);
		if (!xi_bind(key, cmdline, up ? 2 : 1))
			chatf("bind: unknown key %s", key);
		return 1;
	}
	if (!strcasecmp(c, "unbind")) {
		if (n < 2)
			return chatf("usage: unbind <key>"), 1;
		if (!strcasecmp(w[1], "all"))
			return xi_unbind(NULL), 1;
		if (!xi_unbind(w[1]))
			chatf("unbind: %s is not bound", w[1]);
		return 1;
	}
	if (!strcasecmp(c, "alias")) {
		/*
		 * Ashita: /alias add|remove|list /name command
		 * Windower: alias name command
		 */
		int arg = 1;
		if (n > 1 &&
		    (!strcasecmp(w[1], "add") || !strcasecmp(w[1], "remove") ||
		     !strcasecmp(w[1], "list"))) {
			if (!strcasecmp(w[1], "list")) {
				for (const Alias *a = g_aliases; a; a = a->next)
					chatf("  %s -> %s", a->name,
					      a->expansion);
				return 1;
			}
			if (!strcasecmp(w[1], "remove"))
				return n > 2 ? (xi_alias_set(w[2], NULL), 1) :
					       1;
			arg = 2;
		}
		if (n <= arg + 1)
			return chatf("usage: alias <name> <command>"), 1;
		char name[256];
		snprintf(name, sizeof name, "%s", w[arg]);
		/*
		 * Windower's names are console words ("//name"). Ashita's
		 * include their slash.
		 */
		if (dbl && name[0] != '/')
			snprintf(name, sizeof name, "//%s", w[arg]);
		const char *expansion = xi_cmd_rest(body, arg + 1);
		char exp[1100];
		snprintf(exp, sizeof exp, "%s%s",
			 dbl && expansion[0] != '/' ? "//" : "", expansion);
		xi_alias_set(name, exp);
		return 1;
	}
	if (!strcasecmp(c, "frametrace")) {
		char arg[600];

		snprintf(arg, sizeof(arg), "%s%s%s", n > 1 ? w[1] : "",
			 n > 2 ? " " : "", n > 2 ? w[2] : "");
		return frametrace_cmd(arg), 1;
	}
	if (!strcasecmp(c, "framepace")) {
		/* /framepace [on|off]: display pacing (host/frame.h) */
		char status[160];

		if (n > 1)
			frame_display_pace(strcasecmp(w[1], "off") != 0);
		frame_display_status(status, sizeof(status));
		chatf("framepace: %s", status);
		return 1;
	}
	if (!strcasecmp(c, "fx") && n > 1 && !strcasecmp(w[1], "prof"))
		return fx_prof(n > 2 ? w[2] : ""), 1;
	/*
	 * /fx set <key> <value> changes one scene-effect setting until the
	 * settings file next changes. Tests use it to turn the scene renderer
	 * on and off between frame captures.
	 */
	if (!strcasecmp(c, "fx") && n > 3 && !strcasecmp(w[1], "set")) {
		gfx_fx_set(w[2], (float)atof(w[3]));
		chatf("fx: %s = %g", w[2], gfx_fx_get(w[2]));
		return 1;
	}
	if (!strcasecmp(c, "menu") && n > 3 && !strcasecmp(w[1], "set")) {
		if (!modern_menu_set(w[2], (float)atof(w[3])))
			chatf("menu: no row sets %s", w[2]);
		return 1;
	}
	if (!strcasecmp(c, "menu") && n > 1 && !strcasecmp(w[1], "dump"))
		return modern_menu_dump(), 1;
	if (dbl && !strcasecmp(c, "input")) {
		xi_chat_queue(1, xi_cmd_rest(body, 1));
		return 1;
	}
	if (dbl && !strcasecmp(c, "echo")) {
		chatf("%s", xi_cmd_rest(body, 1));
		return 1;
	}
	if (dbl && !strcasecmp(c, "wait"))
		return 1; /* only for scripts and send_command chains */
	for (int i = 0; i < g_nwords; ++i)
		if (!strcasecmp(c, g_words[i].word) &&
		    g_words[i].fn(line, dbl))
			return 1;
	return 0;
}

/* --- routing -------------------------------------------------------------- */

static int g_typed_text;

void xi_cmd_typed_text(int on)
{
	g_typed_text = on;
}

int xi_command(const char *in, int mode, int injected)
{
	static int depth;
	const char *line = in;
	while (*line == ' ' || *line == '\t')
		++line;
	if (!*line)
		return 0;
	if (depth > 8) {
		chatf("command: aliases nested too deeply: %s", line);
		return 1;
	}
	/* Aliases match the first word. */
	if (!g_typed_text || injected) {
		char first[256];
		size_t k = 0;
		while (line[k] && line[k] != ' ' && k + 1 < sizeof first)
			first[k] = line[k], ++k;
		first[k] = 0;
		const Alias *a = alias_of(first);
		if (a) {
			char again[2048];
			snprintf(again, sizeof again, "%s%s", a->expansion,
				 line + k);
			depth++;
			int r = xi_command(again, mode, 1);
			depth--;
			if (!r)
				xi_chat_queue_game(
					mode,
					again); /* a line for the game: it runs through the game's own parser */
			return 1;
		}
	}
	if ((!g_typed_text || injected) && line[0] == '/' && host_command(line))
		return 1;

	struct xi_event e;
	memset(&e, 0, sizeof e);
	e.name = "command";
	e.mode = mode;
	e.injected = injected;
	e.data = (const uint8_t *)line, e.size = strlen(line);
	xi_raise(&e);
	if (e.blocked || e.handled)
		return 1;
	if (line[0] == '/' && line[1] == '/') {
		chatf("unknown command: %.200s", line);
		return 1;
	}
	/*
	 * Text leaving for the game (chat, or its own commands). Addons may
	 * change or block it.
	 */
	static uint8_t mod[1024];
	struct xi_event t;
	memset(&t, 0, sizeof t);
	t.name = "text_out";
	t.mode = mode;
	t.mode_mod = mode;
	t.injected = injected;
	t.data = (const uint8_t *)line, t.size = strlen(line);
	if (t.size > sizeof mod - 1)
		t.size = sizeof mod - 1; /* an alias expands to up to 2 KB */
	memcpy(mod, line, t.size);
	t.mod = mod, t.mod_size = t.size, t.mod_cap = sizeof mod - 1;
	xi_raise(&t);
	if (t.blocked)
		return 1;
	if (t.mod_size != t.size || memcmp(t.mod, line, t.size)) {
		mod[t.mod_size] = 0;
		/*
		 * The changed line runs in the original's place, straight to
		 * the game. It is not routed again.
		 */
		xi_chat_queue_game(t.mode_mod, (const char *)mod);
		return 1;
	}
	return 0;
}
