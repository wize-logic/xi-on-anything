/*
 * The game hooks the addon host relies on (recomp.py --wraps,
 * recomp/meta/builds.json "wraps").
 *
 *   parse_input     int __cdecl (const char *line, int mode)
 * Every typed line, macro line and menu command. Host commands and addon
 * command events run first. Handled lines never reach the game.
 *
 *   write_line      void __cdecl (int mode, const char *text)
 * A wrapper of the chat log's add-line method that the game rarely uses. The
 * host writes its own lines through it, queued until the chat log exists.
 *
 *   chat_add        bool __thiscall (const char *text, uint8_t *mode_block,
 *                                    int, int, int), ret 0x14
 * The chat log's add-line method, which write_line calls at +0x26. Byte
 * mode_block[0] is the mode, so a mode an addon sets is cut to a byte. Every
 * line goes through it, so addons see each one (text_in) and may change or
 * block it. It also needs the write_line wrap. A build without both raises
 * text_in in write_line, for the host's own lines only.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "plat.h"
#include "chat.h"
#include "cmd.h"
#include "events.h"
#include "sites.h"
#include "xi.h"

/* Copy a guest string of at most n bytes into out, terminated. */
static size_t guest_str(uint32_t a, char *out, size_t n)
{
	size_t i = 0;
	if (!a) {
		out[0] = 0;
		return 0;
	}
	while (i + 1 < n && xi_mapped(a + (uint32_t)i, 1)) {
		char c = (char)rd8(a + (uint32_t)i);
		if (!c)
			break;
		out[i++] = c;
	}
	out[i] = 0;
	return i;
}

/* --- the command line ----------------------------------------------------- */

/*
 * The longest prefix of p (n bytes) that fits in max bytes without splitting a
 * unit. Units are a colour code (0x1E/0x1F xx), a Shift-JIS pair, and an
 * auto-translate phrase (0xFD .. 0xFD, 6 bytes).
 */
static size_t unit_cut(const unsigned char *p, size_t n, size_t max)
{
	size_t i = 0;
	while (i < n) {
		size_t unit = 1;
		if ((p[i] == 0x1E || p[i] == 0x1F) && i + 1 < n)
			unit = 2;
		else if (p[i] == 0xFD && i + 5 < n)
			unit = 6;
		else if (((p[i] >= 0x81 && p[i] <= 0x9F) ||
			  (p[i] >= 0xE0 && p[i] <= 0xFC)) &&
			 i + 1 < n)
			unit = 2;
		if (i + unit > max)
			break;
		i += unit;
	}
	return i;
}

/*
 * The game's command parser copies a line into a 248-byte stack buffer with no
 * bound (FFXiMain 11-02: 0x101aea80 calls 0x101ae090). A longer line overwrites
 * the caller's frame. A 300-byte line from the control port crashed the game.
 *
 * The game's input line holds 120 bytes and its chat log shows about 145, so
 * only lines the host runs get this long. The game gets them cut, after the
 * host and the addons saw them whole.
 */
size_t xi_game_line_len(const char *line)
{
	return unit_cut((const unsigned char *)line, strlen(line), 247);
}

static int g_injecting; /* parse_input's line is one the host runs (queued) */
static int g_raw; /* ... and has passed the host and addons: to the game */

#if defined(FFXI_WRAP_PARSE_INPUT)
static void wrap_parse_input(struct Guest *g);

static void game_parse_input(Guest *g, uint32_t text, const char *line)
{
	size_t n = xi_game_line_len(line);
	if (line[n])
		wr8(text + (uint32_t)n, 0);
	RT_NEXT(parse_input, wrap_parse_input, g);
}

static void wrap_parse_input(Guest *g)
{
	char line[1024];
	uint32_t text = rt_arg(g, 0);
	int mode = (int)rt_arg(g, 1);
	guest_str(text, line, sizeof line);
	int injected = g_injecting;
	g_injecting = 0;
	if (g_raw) {
		g_raw = 0;
		game_parse_input(g, text, line);
		return;
	}
	/*
	 * /shutdown does not unload the addons here. A player's shutdown counts
	 * down 30 seconds in game, which moving or healing cancels, and the
	 * addons keep drawing during it. They unload when the game has ended
	 * (host64.c, after GameStart returns), as Ashita's do when the client
	 * exits.
	 */
	if (xi_command(line, mode, injected)) {
		rt_return(g, 0, 0);
		return;
	}
	game_parse_input(g, text, line);
}
#endif

/* --- the chat log --------------------------------------------------------- */

typedef struct Queued {
	int mode;
	int command; /* 0 write it, 1 run it, 2 run in the game only (routed) */
	char *text;
	struct Queued *next;
} Queued;
static Queued *g_q_head, *g_q_tail;

static void enqueue(int mode, const char *text, int command)
{
	Queued *q = (Queued *)calloc(1, sizeof *q);
	q->mode = mode, q->command = command, q->text = strdup(text);
	if (g_q_tail)
		g_q_tail->next = q;
	else
		g_q_head = q;
	g_q_tail = q;
}

void xi_chat_write(int mode, const char *text)
{
	/* Cut long lines at a unit boundary. */
	const unsigned char *p = (const unsigned char *)text;
	size_t n = strlen(text);
	while (n > 240) {
		size_t cut = unit_cut(p, n, 240);
		char piece[256];
		memcpy(piece, p, cut);
		piece[cut] = 0;
		enqueue(mode, piece, 0);
		p += cut, n -= cut;
	}
	enqueue(mode, (const char *)p, 0);
}

void xi_chat_queue(int mode, const char *line)
{
	enqueue(mode, line, 1);
}
void xi_chat_queue_game(int mode, const char *line)
{
	enqueue(mode, line, 2);
}

static uint32_t g_write_line_fn, g_chatlog_global;

static int chat_log_ready(void)
{
#if defined(FFXI_WRAP_WRITE_LINE)
	if (!g_chatlog_global) {
		/*
		 * The function has mov ecx, [global] at +0x17. That global is
		 * the chat log object.
		 */
		if (xi_mapped(FFXI_WRAP_WRITE_LINE + 0x17, 6) &&
		    rd8(FFXI_WRAP_WRITE_LINE + 0x17) == 0x8B &&
		    rd8(FFXI_WRAP_WRITE_LINE + 0x18) == 0x0D)
			g_chatlog_global = rd32(FFXI_WRAP_WRITE_LINE + 0x19);
		else {
			xi_log_once(
				"chatlog",
				"the chat log writer at %08x is not the one known: host lines go to the log only",
				FFXI_WRAP_WRITE_LINE);
			g_chatlog_global = 0xFFFFFFFFu;
		}
	}
	return g_chatlog_global != 0xFFFFFFFFu &&
	       xi_mapped(g_chatlog_global, 4) && rd32(g_chatlog_global) != 0;
#else
	return 0;
#endif
}

static int g_writing; /* the host's own line: text_in sees it injected */

static void game_write(int mode, const char *text)
{
	if (xi_headless) {
		/*
		 * In the harness, print what the chat log would show, after
		 * text_in.
		 */
		struct xi_event e;
		memset(&e, 0, sizeof e);
		static uint8_t mod[2048];
		size_t n = strlen(text);
		if (n >= sizeof mod)
			n = sizeof mod - 1;
		e.name = "text_in", e.mode = mode, e.mode_mod = mode,
		e.injected = 1;
		e.data = (const uint8_t *)text, e.size = n;
		memcpy(mod, text, n);
		e.mod = mod, e.mod_size = n, e.mod_cap = sizeof mod - 1;
		xi_raise(&e);
		if (!e.blocked)
			printf("[chat %d] %.*s\n", e.mode_mod, (int)e.mod_size,
			       (const char *)e.mod);
		fflush(stdout);
		return;
	}
#if defined(FFXI_WRAP_WRITE_LINE)
	uint32_t s = gheap_strdup(text);
	uint32_t args[2] = { (uint32_t)mode, s };
	g_writing = 1;
	guest_call(FFXI_WRAP_WRITE_LINE, 2, args);
	g_writing = 0;
	gheap_free(s);
#else
	xi_log("chat: %s", text);
#endif
}

static void game_run(int mode, const char *line, int raw)
{
	if (xi_headless) {
		if (raw || !xi_command(line, mode, 1))
			printf("[game] %.*s\n", (int)xi_game_line_len(line),
			       line);
		fflush(stdout);
		return;
	}
#if defined(FFXI_WRAP_PARSE_INPUT)
	uint32_t s = gheap_strdup(line);
	uint32_t args[2] = { s, (uint32_t)mode };
	g_injecting = 1;
	g_raw = raw;
	guest_call(FFXI_WRAP_PARSE_INPUT, 2, args);
	g_injecting = 0;
	g_raw = 0;
	gheap_free(s);
#else
	(void)mode;
	if (!raw)
		xi_command(line, 1, 1);
#endif
}

/*
 * Whether text_in is raised for every line (in chat_add, the method write_line
 * calls at +0x26), not only for the host's own lines in write_line.
 */
static int chat_add_hooked(void)
{
#if defined(FFXI_WRAP_CHAT_ADD) && defined(FFXI_WRAP_WRITE_LINE)
	static int hooked = -1;
	if (hooked < 0) {
		uint32_t at = FFXI_WRAP_WRITE_LINE + 0x26;
		hooked = xi_mapped(at, 5) && rd8(at) == 0xE8 &&
			 at + 5 + rd32(at + 1) == FFXI_WRAP_CHAT_ADD;
		if (!hooked)
			xi_log_once(
				"chatadd",
				"write_line at %08x does not call chat_add at %08x: "
				"addons see the host's lines only",
				FFXI_WRAP_WRITE_LINE, FFXI_WRAP_CHAT_ADD);
	}
	return hooked;
#else
	return 0;
#endif
}

int xi_chat_game_lines(void)
{
	return !xi_headless && chat_add_hooked();
}

#if defined(FFXI_WRAP_WRITE_LINE) || defined(FFXI_WRAP_CHAT_ADD)
enum { LINE_AS_IS, LINE_BLOCKED, LINE_CHANGED };

/*
 * text_in for a line on its way to the chat log. On LINE_CHANGED, *out is the
 * new line in guest memory, which the caller frees after the game has it, and
 * *mode_out is its mode.
 */
static int text_in(int mode, uint32_t text, int *mode_out, uint32_t *out)
{
	static char line[2][2048];
	static uint8_t mod[2][2048];
	static int depth;
	if (!xi_events_active() || depth >= 2)
		return LINE_AS_IS;
	int d = depth++;
	size_t n = guest_str(text, line[d], sizeof line[d]);
	struct xi_event e;
	memset(&e, 0, sizeof e);
	e.name = "text_in";
	e.mode = mode;
	e.mode_mod = mode;
	e.injected = g_writing;
	e.data = (const uint8_t *)line[d], e.size = n;
	memcpy(mod[d], line[d], n);
	e.mod = mod[d], e.mod_size = n, e.mod_cap = sizeof mod[d] - 1;
	xi_raise(&e);
	depth--;
	if (e.blocked)
		return LINE_BLOCKED;
	if (e.mode_mod == mode && e.mod_size == n && !memcmp(e.mod, line[d], n))
		return LINE_AS_IS;
	uint32_t buf = gheap_alloc((uint32_t)e.mod_size + 1, 1);
	if (!buf)
		return LINE_AS_IS;
	memcpy(GUEST_PTR(buf), e.mod, e.mod_size);
	wr8(buf + (uint32_t)e.mod_size, 0);
	*mode_out = e.mode_mod, *out = buf;
	return LINE_CHANGED;
}
#endif

#if defined(FFXI_WRAP_WRITE_LINE)
static void wrap_write_line(Guest *g)
{
	if (chat_add_hooked()) {
		rt_orig_write_line(
			g); /* chat_add raises text_in for the line */
		return;
	}
	int mode = (int)rt_arg(g, 0), mode_mod = mode;
	uint32_t text = rt_arg(g, 1), buf = 0;
	switch (text_in(mode, text, &mode_mod, &buf)) {
	case LINE_BLOCKED:
		rt_return(g, 0, 0);
		return;
	case LINE_AS_IS:
		RT_NEXT(write_line, wrap_write_line, g);
		return;
	}
	wr32(g->esp + 4, (uint32_t)mode_mod);
	wr32(g->esp + 8, buf);
	rt_orig_write_line(
		g); /* cdecl: the slots are the caller's, so restore them */
	/*
	 * esp is past the return address here, so the arguments are at esp and
	 * esp + 4.
	 */
	wr32(g->esp, (uint32_t)mode);
	wr32(g->esp + 4, text);
	gheap_free(buf);
}
#endif

#if defined(FFXI_WRAP_CHAT_ADD)
static void wrap_chat_add(Guest *g)
{
	uint32_t text = rt_arg(g, 0), block = rt_arg(g, 1);
	if (!chat_add_hooked() || !block || !xi_mapped(block, 1)) {
		RT_NEXT(chat_add, wrap_chat_add, g);
		return;
	}
	int mode = rd8(block), mode_mod = mode;
	uint32_t buf = 0;
	switch (text_in(mode, text, &mode_mod, &buf)) {
	case LINE_BLOCKED:
		rt_return(
			g, 1,
			0x14); /* as the method's own exits for a line it drops */
		return;
	case LINE_AS_IS:
		RT_NEXT(chat_add, wrap_chat_add, g);
		return;
	}
	/*
	 * The mode block belongs to the caller, which often passes the same
	 * local again, so put its mode back.
	 */
	wr32(g->esp + 4, buf);
	wr8(block, (uint8_t)mode_mod);
	RT_NEXT(chat_add, wrap_chat_add,
		g); /* thiscall: it pops its arguments */
	wr8(block, (uint8_t)mode);
	gheap_free(buf);
}
#endif

/* --- the chat input line -------------------------------------------------- */

/*
 * The chat manager, found by `mov ecx,[input]; push ..; push ebx; push ebx; mov
 * edx,[ecx]; ...` (+2). In the 2025-12-26 build the input line's object is at
 * +0x7E30 in it. The object holds the text at +0x6C4, the length at +0x888 and
 * the cursor at +0xA58. The line draws from a copy at +0x88C, with its length
 * at +0xA50. The line's state is at +0xF108 (1 while closed).
 */
static uint32_t chat_manager(void)
{
	static uint32_t global;
	if (!global) {
		uint32_t text, size;
		xi_image(NULL, NULL, &text, &size);
		uint32_t at = xi_find_pattern(
			text, size, "8B0D????????6A??53538B11536A??6A??536A", 2,
			0);
		global = at ? rd32(at) : 0xFFFFFFFFu;
		xi_log("chat manager global: %08x", global);
	}
	if (global == 0xFFFFFFFFu || !xi_mapped(global, 4))
		return 0;
	uint32_t m = rd32(global);
	return m && xi_mapped(m, 0xF110) ? m : 0;
}

int xi_chat_input(char *out, size_t n)
{
	uint32_t m = chat_manager();
	if (!m || !n)
		return n ? (out[0] = 0, 0) : 0;
	uint32_t len = rd32(m + 0x7E30 + 0x888);
	if (len >= n)
		len = (uint32_t)n - 1;
	if (len > 0x100)
		len = 0x100;
	memcpy(out, GUEST_PTR(m + 0x7E30 + 0x6C4), len);
	out[len] = 0;
	return (int)len;
}

/* The chat line's state is 3 while it is closed, 4 or 5 while typing in it. */
int xi_chat_input_open(void)
{
	return xi_chat_typing();
}

int xi_chat_typing(void)
{
	uint32_t m = chat_manager();
	uint32_t state = m ? rd32(m + 0xF108) : 0;
	return state == 4 || state == 5;
}

void xi_chat_set_input(const char *text)
{
	uint32_t m = chat_manager();
	if (!m)
		return;
	size_t n = strlen(text);
	if (n > 0xFF)
		n = 0xFF;
	memcpy(GUEST_PTR(m + 0x7E30 + 0x6C4), text, n);
	wr8(m + 0x7E30 + 0x6C4 + (uint32_t)n, 0);
	wr32(m + 0x7E30 + 0x888, (uint32_t)n);
	wr32(m + 0x7E30 + 0xA58, (uint32_t)n);
	/* the copy the line draws from */
	memcpy(GUEST_PTR(m + 0x7E30 + 0x88C), text, n);
	wr8(m + 0x7E30 + 0x88C + (uint32_t)n, 0);
	wr32(m + 0x7E30 + 0xA50, (uint32_t)n);
}

/* --- setup and frame ------------------------------------------------------ */

void xi_chat_init(void)
{
#if defined(FFXI_WRAP_PARSE_INPUT)
	RT_WRAP(parse_input, RT_ORDER_NORMAL, wrap_parse_input);
#endif
#if defined(FFXI_WRAP_WRITE_LINE)
	RT_WRAP(write_line, RT_ORDER_NORMAL, wrap_write_line);
#endif
#if defined(FFXI_WRAP_CHAT_ADD)
	RT_WRAP(chat_add, RT_ORDER_NORMAL, wrap_chat_add);
#endif
#if !defined(FFXI_WRAP_PARSE_INPUT) || !defined(FFXI_WRAP_WRITE_LINE) || \
	!defined(FFXI_WRAP_CHAT_ADD)
	xi_log("build %s lacks some chat hooks (recomp/meta/builds.json wraps): commands or chat are not seen",
	       FFXI_BUILD);
#endif
	(void)g_write_line_fn;
}

void xi_chat_frame(void)
{
	/*
	 * Run what is queued now, in order. Anything that queues more runs next
	 * frame. Lines to write wait for the chat log and stay first, in order.
	 */
	Queued *list = g_q_head;
	g_q_head = g_q_tail = NULL;
	Queued *keep = NULL, *keep_tail = NULL;
	int ready = -1;
	while (list) {
		Queued *q = list;
		list = q->next;
		q->next = NULL;
		if (!q->command) {
			if (ready < 0)
				ready = xi_headless || chat_log_ready();
			if (!ready) {
				if (keep_tail)
					keep_tail->next = q;
				else
					keep = q;
				keep_tail = q;
				continue;
			}
		}
		if (q->command)
			game_run(q->mode, q->text, q->command == 2);
		else
			game_write(q->mode, q->text);
		free(q->text);
		free(q);
	}
	if (keep) {
		keep_tail->next = g_q_head;
		if (!g_q_head)
			g_q_tail = keep_tail;
		g_q_head = keep;
	}
}
