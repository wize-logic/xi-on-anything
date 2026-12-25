/*
 * The game's Help Desk window. See helpio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The window's handler [0x106656e8] keeps its working object at +0x14
 * while open. Its input (0x10217eb0, event, row) passes the event on and
 * the row is not read: the object keeps its own cursors.
 *
 * The object's step is dword +0x110: 3 its first list, 8 the Q&A
 * results, 0xc an answer, and the others load or wait for the server.
 * Its rows are 31 records at +0x10, each with its text at [+8] and a used
 * bit at byte +0x28. The first list has dword +0x124 rows and its cursor
 * at +0x128; the results have +0x130 and +0x138. In the first list,
 * dword +0x10c is set while the keyword line is open, and then event 5
 * ends it and 6 cancels it. An answer's title is at [[+0xc]+8], and its
 * text in the 31 records at +0x8c, made the same way.
 *
 * Event 5 confirms the row at the cursor, and 6 goes back one step.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/portable/winapi/input.h"
#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "helpio.h"
#include "mods.h"
#include "yesnoio.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#if defined(FFXI_MODS_HELPDESK) && defined(FFXI_MODS_HELPDESK_INPUT)
#define DESK 1
#endif
#if defined(DESK) && defined(FFXI_MODS_HELPDESK_LINE) && \
	defined(FFXI_MODS_LINE_CLOSE) && defined(FFXI_MODS_LINE_TARGET)
#define SEARCH 1
#endif

enum {
	EV_CONFIRM = 5,
	EV_BACK = 6,
	H_OBJ = 0x14,
	O_TITLE = 0xc,
	O_ROWS = 0x10,
	O_TEXT = 0x8c,
	O_TYPING = 0x10c,
	O_STEP = 0x110,
	O_MENU_N = 0x124,
	O_MENU_AT = 0x128,
	O_FOUND_N = 0x130,
	O_FOUND_AT = 0x138,
	R_TEXT = 0x8,
	R_SIZE = 0xc,
	R_USED = 0x28,
	O_SEEN = 0x13c,
	O_KEYWORDS = 0x140,
	O_READY = 0x1c2, /* its Q&A files loaded */
	O_SUB = 0x114,
	O_SUB2 = 0x120,
	STEP_SEARCH = 4,
	DIK_ESCAPE = 0x01,
	STEP_MENU = 3,
	STEP_FOUND = 8,
	STEP_ANSWER = 0xc,
	SOCIAL_PAGE = 1,
	SOCIAL_HELP_DESK = 8,
	/* the game's first rows, string table 9 */
	CAT_LABELS = 9,
	NFAKE_MENU = 5,
	NFAKE_FOUND = 3,
};

static const int FAKE_MENU[NFAKE_MENU] = { 0xc3, 0x12b, 0xcf, 0xc5, 0xc6 };

static struct {
	int read, on, step, found;
} f;

static uint32_t keys; /* the keyboard events read so far */
static int keys_set;

int helpio_fake(void)
{
	if (!f.read) {
		const char *v = getenv("XI_MODS_FAKE_HELPDESK");

		f.read = 1;
		f.on = v && v[0] && strcmp(v, "0") != 0;
	}
	return f.on;
}

int helpio_ready(void)
{
#if defined(DESK)
	return 1;
#else
	return helpio_fake();
#endif
}

int helpio_open(void)
{
	if (helpio_fake()) {
		f.step = HELPIO_MENU;
		fprintf(stderr, "[helpdesk] fake open\n");
		return 1;
	}
#if !defined(DESK)
	fprintf(stderr, "[helpdesk] this build has no Help Desk names\n");
#endif
	if (!mods_main_menu_row(SOCIAL_PAGE, SOCIAL_HELP_DESK)) {
		fprintf(stderr,
			"[helpdesk] the game's Help Desk did not open\n");
		return 0;
	}
	fprintf(stderr, "[helpdesk] opening the game's Help Desk\n");
	return 1;
}

#if defined(DESK)
static uint32_t handler(void)
{
	return rd32(FFXI_MODS_HELPDESK);
}

static uint32_t obj(void)
{
	uint32_t h = handler();

	return h ? rd32(h + H_OBJ) : 0;
}

static void send_event(int event)
{
	uint32_t h = handler(), args[2] = { (uint32_t)event, 0 };

	if (h && obj())
		guest_thiscall(FFXI_MODS_HELPDESK_INPUT, h, 2, args);
}

/* A record's text, cut to n. */
static void text_of(uint32_t rec, char *out, size_t n)
{
	uint32_t p = rec ? rd32(rec + R_TEXT) : 0;
	size_t k = 0, max = rec ? rd32(rec + R_SIZE) : 0;

	for (; p && k + 1 < n && k < max; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}
#endif

int helpio_step(void)
{
	if (helpio_fake())
		return f.step;
#if defined(DESK)
	{
		uint32_t o = obj();

		if (!o)
			return HELPIO_NONE;
		switch (rd32(o + O_STEP)) {
		case STEP_MENU:
			return rd32(o + O_TYPING) ? HELPIO_TYPING : HELPIO_MENU;
		case STEP_FOUND:
			return HELPIO_FOUND;
		case STEP_ANSWER:
			return HELPIO_ANSWER;
		case 0xd:
		case 0xe:
			return HELPIO_OTHER;
		default:
			return HELPIO_BUSY;
		}
	}
#else
	return HELPIO_NONE;
#endif
}

static int fake_rows(char rows[][HELPIO_ROW], int max)
{
	int n = 0;

	if (f.step == HELPIO_MENU) {
		for (int i = 0; i < NFAKE_MENU && n < max; ++i)
			if (mods_game_string(CAT_LABELS, FAKE_MENU[i], rows[n],
					     HELPIO_ROW))
				++n;
		return n;
	}
	for (int i = 0; i < NFAKE_FOUND && n < max; ++i, ++n)
		snprintf(rows[n], HELPIO_ROW, "(Q%05d)Sample question %d",
			 10 + i, i + 1);
	return n;
}

int helpio_rows(char rows[][HELPIO_ROW], int max)
{
	if (helpio_fake())
		return f.step == HELPIO_MENU || f.step == HELPIO_FOUND ?
			       fake_rows(rows, max) :
			       0;
#if defined(DESK)
	{
		uint32_t o = obj();
		int step = helpio_step(), n, k = 0;

		if (step != HELPIO_MENU && step != HELPIO_FOUND)
			return 0;
		n = (int)rd32(o + (step == HELPIO_MENU ? O_MENU_N : O_FOUND_N));
		for (int i = 0; i < n && i < HELPIO_ROWS && k < max; ++i)
			text_of(rd32(o + O_ROWS + (uint32_t)i * 4), rows[k++],
				HELPIO_ROW);
		return k;
	}
#else
	(void)rows;
	(void)max;
	return 0;
#endif
}

void helpio_answer(char *title, size_t tn, char *text, size_t n)
{
	title[0] = text[0] = 0;
	if (helpio_fake()) {
		if (f.step != HELPIO_ANSWER)
			return;
		snprintf(title, tn, "(Q%05d)Sample question %d", 10 + f.found,
			 f.found + 1);
		snprintf(text, n, "Sample answer %d. %s", f.found + 1,
			 "The game's answer text shows here, wrapped.");
		return;
	}
#if defined(DESK)
	{
		uint32_t o = obj();
		size_t used = 0;
		char part[HELPIO_TEXT];

		if (helpio_step() != HELPIO_ANSWER)
			return;
		text_of(rd32(o + O_TITLE), title, tn);
		for (int i = 0; i < HELPIO_ROWS; ++i) {
			uint32_t r = rd32(o + O_TEXT + (uint32_t)i * 4);

			if (!r || !(rd8(r + R_USED) & 1))
				continue;
			text_of(r, part, sizeof(part));
			used += (size_t)snprintf(text + used, n - used, "%s%s",
						 used ? "\n" : "", part);
			if (used >= n)
				break;
		}
	}
#endif
}

void helpio_pick(int row)
{
	if (helpio_fake()) {
		fprintf(stderr, "[helpdesk] fake row %d (step %d)\n", row,
			f.step);
		if (f.step == HELPIO_MENU && row == 0) {
			f.step = HELPIO_TYPING;
		} else if (f.step == HELPIO_FOUND && row >= 0 &&
			   row < NFAKE_FOUND) {
			f.found = row;
			f.step = HELPIO_ANSWER;
		}
		return;
	}
#if defined(DESK)
	{
		uint32_t o = obj();
		int step = helpio_step();

		if (step != HELPIO_MENU && step != HELPIO_FOUND)
			return;
		fprintf(stderr, "[helpdesk] row %d (step %d)\n", row, step);
		wr32(o + (step == HELPIO_MENU ? O_MENU_AT : O_FOUND_AT),
		     (uint32_t)row);
		send_event(EV_CONFIRM);
	}
#endif
}

void helpio_ok(void)
{
	if (helpio_fake()) {
		fprintf(stderr, "[helpdesk] fake keywords done\n");
		if (f.step == HELPIO_TYPING)
			f.step = HELPIO_FOUND;
		return;
	}
#if defined(DESK)
	if (helpio_step() == HELPIO_TYPING) {
		fprintf(stderr, "[helpdesk] keywords done\n");
		send_event(EV_CONFIRM);
	}
#endif
}

void helpio_back(void)
{
	static const int BACK[] = {
		[HELPIO_MENU] = HELPIO_NONE,
		[HELPIO_TYPING] = HELPIO_MENU,
		[HELPIO_FOUND] = HELPIO_MENU,
		[HELPIO_ANSWER] = HELPIO_FOUND,
	};

	if (helpio_fake()) {
		fprintf(stderr, "[helpdesk] fake back (step %d)\n", f.step);
		if (f.step >= HELPIO_MENU && f.step <= HELPIO_ANSWER)
			f.step = BACK[f.step];
		return;
	}
#if defined(DESK)
	{
		uint32_t o = obj();
		uint32_t n = o ? rd32(o + O_MENU_N) : 0;

		fprintf(stderr, "[helpdesk] back (step %d)\n", helpio_step());
		/*
		 * At its first list the cancel key needs a row (0x10214266),
		 * so leave by its last row, Back, as a confirm there does.
		 */
		if (helpio_step() == HELPIO_MENU && n) {
			wr32(o + O_MENU_AT, n - 1);
			send_event(EV_CONFIRM);
		} else {
			send_event(EV_BACK);
		}
	}
#endif
}

void helpio_close(void)
{
	if (helpio_fake()) {
		f.step = HELPIO_NONE;
		return;
	}
	/* each step back is done at once; the first list's Back closes it */
	for (int i = 0; i < 4 && helpio_step() != HELPIO_NONE; ++i)
		helpio_back();
	if (helpio_step() != HELPIO_NONE)
		fprintf(stderr,
			"[helpdesk] its window did not close (step %d)\n",
			helpio_step());
}

int helpio_qa_ready(void)
{
	if (helpio_fake())
		return 1;
#if defined(DESK)
	{
		uint32_t o = obj();

		return !o || rd8(o + O_READY);
	}
#else
	return 1;
#endif
}

int helpio_escape_key(void)
{
	InputEvent ev[16];
	unsigned int got;
	int lost, hit = 0;

	if (!keys_set) {
		keys = input_cursor_now(INPUT_KEYBOARD);
		keys_set = 1;
	}
	while ((got = input_events(INPUT_KEYBOARD, &keys, ev, 16, &lost)))
		for (unsigned int i = 0; i < got; ++i)
			if (ev[i].ofs == DIK_ESCAPE && ev[i].data & 0x80)
				hit = 1;
	return hit;
}

void helpio_pick_label(int id)
{
	char want[HELPIO_ROW];

	if (helpio_fake()) {
		fprintf(stderr, "[helpdesk] fake label 9/%d\n", id);
		return;
	}
	if (!mods_game_string(CAT_LABELS, id, want, sizeof(want)))
		return;
#if defined(DESK)
	{
		char rows[HELPIO_ROWS][HELPIO_ROW];
		int n;

		if (helpio_step() != HELPIO_MENU)
			return;
		n = helpio_rows(rows, HELPIO_ROWS);
		for (int i = 0; i < n; ++i) {
			if (strcmp(rows[i], want))
				continue;
			fprintf(stderr, "[helpdesk] label 9/%d is row %d\n", id,
				i);
			wr32(obj() + O_MENU_AT, (uint32_t)i);
			send_event(EV_CONFIRM);
			return;
		}
		fprintf(stderr, "[helpdesk] label 9/%d not in its list\n", id);
	}
#endif
}

/*
 * The keyword line's end (0x102149e0) shuts the game's input line, copies
 * the text into the 32 byte buffer [+0x140] and sets step 4, which
 * searches. This does the same with the text typed on the sheet.
 */
int helpio_search(const char *keywords)
{
	if (helpio_fake()) {
		fprintf(stderr, "[helpdesk] fake search \"%s\"\n", keywords);
		if (f.step == HELPIO_MENU || f.step == HELPIO_TYPING)
			f.step = HELPIO_FOUND;
		return 1;
	}
#if defined(SEARCH)
	{
		uint32_t o = obj(), line = rd32(FFXI_MODS_HELPDESK_LINE);
		uint32_t buf = o ? rd32(o + O_KEYWORDS) : 0, none = 0;
		size_t n = strlen(keywords);

		if (!buf || rd32(o + O_STEP) != STEP_MENU ||
		    !rd8(o + O_READY) || !n) {
			fprintf(stderr, "[helpdesk] no search: %s %#x %s %#x\n",
				"window", o, "buffer", buf);
			fprintf(stderr,
				"[helpdesk] step %u ready %u bytes %u\n",
				o ? rd32(o + O_STEP) : 0,
				o ? rd8(o + O_READY) : 0, (unsigned int)n);
			return 0;
		}
		if (rd32(o + O_TYPING) && line) {
			guest_thiscall(FFXI_MODS_LINE_CLOSE, line, 0, NULL);
			guest_thiscall(FFXI_MODS_LINE_TARGET, line, 1, &none);
			wr32(o + O_TYPING, 0);
		}
		if (n > HELPIO_KEYWORDS - 1)
			n = HELPIO_KEYWORDS - 1;
		for (size_t i = 0; i < n; ++i)
			wr8(buf + (uint32_t)i, (uint8_t)keywords[i]);
		wr8(buf + (uint32_t)n, 0);
		wr8(o + O_SEEN, 1);
		wr8(o + O_SUB, 0);
		wr8(o + O_SUB2, 0);
		wr32(o + O_STEP, STEP_SEARCH);
		fprintf(stderr, "[helpdesk] search (%u bytes)\n",
			(unsigned int)n);
		return 1;
	}
#else
	(void)keywords;
	fprintf(stderr, "[helpdesk] no search: the build lacks its names\n");
	return 0;
#endif
}

/*
 * The window manager's list, as yesnoio.c reads it: nodes with the next
 * at +0, a skip byte at +0x14 and the window at +0x10. A window has its
 * layout at [+4] (name at +0x46), its handler at [+0xc], state +0x10
 * (0xe once closed) and a closed byte at +0x70.
 */
enum {
	MARKS = 64,
	NODE_SKIP = 0x14,
	NODE_WIN = 0x10,
	WIN_LAYOUT = 0x4,
	WIN_HANDLER = 0xc,
	WIN_STATE = 0x10,
	WIN_CLOSED = 0x70,
	LAYOUT_NAME = 0x46,
	STATE_CLOSED = 0xe,
	VT_INPUT = 0x18,
	CLOSE_TRIES = 4,
};

static uint32_t marks[MARKS];
static int nmarks, marked;

#if defined(FFXI_MODS_MENU_MGR)
/* Windows the player still has to answer, besides yesnoio's prompts. */
static const char *const KEEP[] = {
	"menu    prtyjoin", /* a party invite */
	"menu    trade   ",
	"menu    handover", /* a trade to an NPC */
	"menu    query   ", /* an event's choice of options */
};

static int is_open(uint32_t w)
{
	return w && !rd8(w + WIN_CLOSED) && rd32(w + WIN_STATE) != STATE_CLOSED;
}

static int was_marked(uint32_t w)
{
	for (int i = 0; i < nmarks; ++i)
		if (marks[i] == w)
			return 1;
	return 0;
}

/* A prompt, an invite or a trade: never ours to close. */
static int kept(uint32_t w, int log)
{
	uint32_t layout = rd32(w + WIN_LAYOUT);
	char name[17];
	int keep;

	if (!layout)
		return 0;
	for (int i = 0; i < 16; ++i)
		name[i] = (char)rd8(layout + LAYOUT_NAME + (uint32_t)i);
	name[16] = 0;
	keep = yn_prompt_name(name);
	for (size_t k = 0; k < ARRAY_SIZE(KEEP); ++k)
		keep |= !memcmp(name, KEEP[k], 16);
	if (!keep)
		return 0;
	if (log)
		fprintf(stderr, "[helpdesk] left open: %s\n", name + 8);
	return 1;
}

/* The newest window that opened since the mark, or 0. */
static uint32_t opened(int log)
{
	uint32_t last = 0;

	for (uint32_t node = rd32(FFXI_MODS_MENU_MGR); node;
	     node = rd32(node)) {
		uint32_t w = rd32(node + NODE_WIN);

		if (!rd8(node + NODE_SKIP) && is_open(w) && !was_marked(w) &&
		    !kept(w, log))
			last = w;
	}
	return last;
}
#endif

void helpio_mark(void)
{
	nmarks = 0;
	marked = 1;
#if defined(FFXI_MODS_MENU_MGR)
	for (uint32_t node = rd32(FFXI_MODS_MENU_MGR); node && nmarks < MARKS;
	     node = rd32(node)) {
		uint32_t w = rd32(node + NODE_WIN);

		if (!rd8(node + NODE_SKIP) && is_open(w))
			marks[nmarks++] = w;
	}
#endif
}

void helpio_close_opened(void)
{
	if (!marked || helpio_fake())
		return;
	marked = 0;
#if defined(FFXI_MODS_MENU_MGR)
	for (int i = 0; i < MARKS; ++i) {
		uint32_t w = opened(i == 0), h, name, args[2] = { EV_BACK, 1 };
		int tries = 0;

		if (!w)
			return;
		h = rd32(w + WIN_HANDLER);
		name = rd32(w + WIN_LAYOUT) + LAYOUT_NAME;
		fprintf(stderr, "[helpdesk] closing a window it opened\n");
		while (h && is_open(w) && opened(0) == w &&
		       tries++ < CLOSE_TRIES)
			guest_thiscall(rd32(rd32(h) + VT_INPUT), h, 2, args);
#if defined(FFXI_MODS_MENU_CLOSE)
		if (opened(0) == w)
			guest_thiscall(FFXI_MODS_MENU_CLOSE, FFXI_MODS_MENU_MGR,
				       1, &name);
#endif
		if (opened(0) == w) {
			fprintf(stderr, "[helpdesk] a window stays open\n");
			return;
		}
	}
#endif
}
