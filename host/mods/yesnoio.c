/*
 * The game's small prompts. See yesnoio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The window manager [0x106229f0] keeps a list of its open windows: each
 * node has the next one at +0, a skip byte at +0x14 and the window at
 * +0x10. A window has its layout at [+4] (name at +0x46), its handler at
 * [+0xc], state +0x10 (0xe once closed), a closed byte at +0x70 and a
 * focus stamp at byte +0x71. The manager's counter at byte +0x60 is the
 * next stamp, so the newest window has the stamp just under it.
 *
 * Every handler takes input at vtable +0x18 (event, row): event 5 with
 * row 1 is Yes or the only key, row 2 is No, and event 6 cancels. The
 * window's cursor row is word +0x4c, from 1.
 *
 * Most yes/no prompts are one class (vtable 0x1033cd78, 67 callers of
 * its ask 0x10212540): its question is at [+0x1c] and its answer
 * callback at +0x14, cleared once answered. The sort prompt
 * (0x1033d148) keeps its question at [+0x20].
 *
 * The event item picker asks "evitem01" with its own class (0x1033d4f8).
 * Its question is the text at +0x74. It takes no row: event 5 answers
 * by its cursor at +0x30, 0 for Yes, and event 6 is No.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../../runtime/portable/winapi/input.h"

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "yesnoio.h"

enum {
	DIK_ESCAPE = 0x01,
	EV_CONFIRM = 5,
	EV_CANCEL = 6,
	WIN_CURSOR = 0x4c,
	VT_INPUT = 0x18,
	NODE_SKIP = 0x14,
	NODE_WIN = 0x10,
	WIN_LAYOUT = 0x4,
	WIN_HANDLER = 0xc,
	WIN_STATE = 0x10,
	WIN_CLOSED = 0x70,
	WIN_STAMP = 0x71,
	LAYOUT_NAME = 0x46,
	MGR_STAMP = 0x60,
	STATE_CLOSED = 0xe,
	ASK_CALLBACK = 0x14,
	ASK_TEXT = 0x1c,
	SORT_TEXT = 0x20,
	EVITEM_TEXT = 0x74,
	NAME = 16,
	/* the fake prompt's question: Remodel's "Make changes?" */
	CAT_ASK = 0xc,
	A_MAKE_CHANGES = 0x1c3,
	/* ms before the fake prompt comes back */
	FAKE_AGAIN = 5000,
};

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const struct {
	const char *name;
	int kind;
} WINDOWS[] = {
	{ "menu    yesno   ", YN_ASK }, { "menu    aucyn   ", YN_ASK },
	{ "menu    comyn   ", YN_ASK }, { "menu    confyn  ", YN_ASK },
	{ "menu    merityn ", YN_ASK }, { "menu    sortyn  ", YN_ASK },
	{ "menu    ok      ", YN_OK },	{ "menu    dead    ", YN_DEAD },
	{ "menu    shopbuy ", YN_ASK }, { "menu    shopsell", YN_ASK },
	{ "menu    evitem01", YN_ASK },
};

static struct {
	int read, kind;
	unsigned int menu;
	uint64_t back; /* when a fake prompt that was answered comes back */
} fake;

/* A fake's one question (yn_fake_ask), until it is answered. */
static struct {
	int on, cat, id;
	unsigned int menu;
	void (*done)(int yes);
} once;

void yn_fake_ask(int cat, int id, void (*done)(int yes))
{
	once.on = 1;
	once.cat = cat;
	once.id = id;
	once.done = done;
	once.menu = ++fake.menu;
	fprintf(stderr, "[yesno] fake question 0x%x/0x%x\n", cat, id);
}

static int fake_on(void)
{
	if (!fake.read) {
		const char *v = getenv("XI_MODS_FAKE_YESNO");

		fake.read = 1;
		if (v && v[0] && strcmp(v, "0") != 0)
			fake.kind = !strcmp(v, "ok")   ? YN_OK :
				    !strcmp(v, "dead") ? YN_DEAD :
							 YN_ASK;
	}
	return fake.kind;
}

static int fake_read(struct yn *out)
{
	if (fake.back && SDL_GetTicks() < fake.back)
		return YN_NONE;
	if (!fake.menu || fake.back) {
		fake.back = 0;
		++fake.menu;
		fprintf(stderr, "[yesno] fake shown (%u)\n", fake.menu);
	}
	out->kind = fake.kind;
	out->cursor = YN_ROW_YES;
	out->menu = fake.menu;
	snprintf(out->name, sizeof(out->name), "fake");
	if (fake.kind == YN_ASK)
		mods_game_string(CAT_ASK, A_MAKE_CHANGES, out->text,
				 sizeof(out->text));
	return out->kind;
}

#if defined(FFXI_MODS_MENU_MGR)
static int kind_of(uint32_t win, char *name)
{
	uint32_t layout = rd32(win + WIN_LAYOUT);
	char raw[NAME];

	if (!layout)
		return YN_NONE;
	for (int i = 0; i < NAME; ++i)
		raw[i] = (char)rd8(layout + LAYOUT_NAME + (uint32_t)i);
	for (size_t k = 0; k < ARRAY_SIZE(WINDOWS); ++k) {
		if (memcmp(raw, WINDOWS[k].name, NAME))
			continue;
		/* the layout name without "menu" and its padding */
		memcpy(name, WINDOWS[k].name + 8, 8);
		name[8] = 0;
		for (int i = 7; i >= 0 && name[i] == ' '; --i)
			name[i] = 0;
		return WINDOWS[k].kind;
	}
	return YN_NONE;
}

static void guest_text(uint32_t p, char *out, size_t n)
{
	size_t k = 0;

	for (; p && k + 1 < n; ++k) {
		out[k] = (char)rd8(p + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}

/* The question, for the classes whose place for it is known. */
static void question(uint32_t h, char *out, size_t n)
{
	uint32_t vt = rd32(h);

	out[0] = 0;
	(void)vt;
#if defined(FFXI_MODS_ASK_VTABLE)
	if (vt == FFXI_MODS_ASK_VTABLE)
		guest_text(rd32(h + ASK_TEXT), out, n);
#endif
#if defined(FFXI_MODS_SORT_ASK_VTABLE)
	if (vt == FFXI_MODS_SORT_ASK_VTABLE)
		guest_text(rd32(h + SORT_TEXT), out, n);
#endif
#if defined(FFXI_MODS_EVITEM_ASK_VTABLE)
	if (vt == FFXI_MODS_EVITEM_ASK_VTABLE)
		guest_text(h + EVITEM_TEXT, out, n);
#endif
}

/* An ask that was answered waits for its window to close: not a prompt. */
static int answered(uint32_t h)
{
#if defined(FFXI_MODS_ASK_VTABLE)
	if (rd32(h) == FFXI_MODS_ASK_VTABLE)
		return !rd32(h + ASK_CALLBACK);
#endif
#if defined(FFXI_MODS_SORT_ASK_VTABLE)
	if (rd32(h) == FFXI_MODS_SORT_ASK_VTABLE)
		return !rd32(h + ASK_CALLBACK);
#endif
	(void)h;
	return 0;
}
#endif

int yn_prompt_name(const char *name)
{
	for (size_t k = 0; k < ARRAY_SIZE(WINDOWS); ++k)
		if (!memcmp(name, WINDOWS[k].name, NAME))
			return 1;
	return 0;
}

int yn_read(struct yn *out)
{
	memset(out, 0, sizeof(*out));
	if (once.on) {
		out->kind = YN_ASK;
		out->cursor = YN_ROW_YES;
		out->menu = once.menu;
		snprintf(out->name, sizeof(out->name), "fake");
		mods_game_string(once.cat, once.id, out->text,
				 sizeof(out->text));
		return out->kind;
	}
	if (fake_on())
		return fake_read(out);
#if defined(FFXI_MODS_MENU_MGR)
	{
		uint8_t next = rd8(FFXI_MODS_MENU_MGR + MGR_STAMP);
		int best = -1;
		char name[NAME + 1];

		for (uint32_t node = rd32(FFXI_MODS_MENU_MGR); node;
		     node = rd32(node)) {
			uint32_t w = rd32(node + NODE_WIN), h;
			int kind, age;

			if (rd8(node + NODE_SKIP) || !w ||
			    rd8(w + WIN_CLOSED) ||
			    rd32(w + WIN_STATE) == STATE_CLOSED)
				continue;
			kind = kind_of(w, name);
			h = rd32(w + WIN_HANDLER);
			if (!kind || !h || answered(h))
				continue;
			/* the newest stamp is just under the counter */
			age = (uint8_t)(next - rd8(w + WIN_STAMP));
			if (best >= 0 && age >= best)
				continue;
			best = age;
			out->kind = kind;
			out->menu = w;
			memcpy(out->name, name, sizeof(out->name));
			question(h, out->text, sizeof(out->text));
			out->cursor = rd16(w + WIN_CURSOR);
		}
	}
#endif
	return out->kind;
}

static void send(const struct yn *y, int event, int row)
{
	if (once.on && y->menu == once.menu) {
		int yes = event == EV_CONFIRM && row == YN_ROW_YES;

		fprintf(stderr, "[yesno] fake question answered %s\n",
			yes ? "yes" : "no");
		once.on = 0;
		if (once.done)
			once.done(yes);
		return;
	}
	if (fake_on()) {
		fprintf(stderr, "[yesno] fake %s: %s row %d\n",
			y->kind == YN_OK   ? "ok" :
			y->kind == YN_DEAD ? "dead" :
					     "yes/no",
			event == EV_CANCEL ? "cancel" : "answer", row);
		fake.back = SDL_GetTicks() + FAKE_AGAIN;
		return;
	}
#if defined(FFXI_MODS_MENU_MGR)
	{
		struct yn now;
		uint32_t h, args[2] = { (uint32_t)event, (uint32_t)row };

		/* only the window that was drawn, if it is still the newest */
		if (!yn_read(&now) || now.menu != y->menu)
			return;
		h = rd32(y->menu + WIN_HANDLER);
		fprintf(stderr, "[yesno] %s %s row %d\n", y->name,
			event == EV_CANCEL ? "cancel" : "answer", row);
		/*
		 * A prompt asked with no key order (ask's last argument 0, as
		 * Shut Down's) answers by its cursor, not the row
		 * (0x10212a80), so the cursor goes to the row first.
		 */
		if (event == EV_CONFIRM && row > 0)
			wr16(y->menu + WIN_CURSOR, (uint16_t)row);
#if defined(FFXI_MODS_EVITEM_ASK_VTABLE) && defined(FFXI_MODS_LIST_SELECT)
		if (rd32(h) == FFXI_MODS_EVITEM_ASK_VTABLE) {
			uint32_t yes = 0;

			if (event == EV_CONFIRM && row == YN_ROW_YES)
				guest_thiscall(FFXI_MODS_LIST_SELECT, h, 1,
					       &yes);
			else
				args[0] = EV_CANCEL;
		}
#endif
		guest_thiscall(rd32(rd32(h) + VT_INPUT), h, 2, args);
	}
#else
	(void)y;
	(void)event;
	(void)row;
#endif
}

void yn_answer(const struct yn *y, int row)
{
	send(y, EV_CONFIRM, row);
}

void yn_cancel(const struct yn *y)
{
	send(y, EV_CANCEL, 0);
}

int yn_escape_key(void)
{
	static uint32_t keys;
	static int set;
	InputEvent ev[16];
	unsigned int got;
	int lost, hit = 0;

	if (!set) {
		keys = input_cursor_now(INPUT_KEYBOARD);
		set = 1;
	}
	while ((got = input_events(INPUT_KEYBOARD, &keys, ev, 16, &lost)))
		for (unsigned int i = 0; i < got; ++i)
			if (ev[i].ofs == DIK_ESCAPE && ev[i].data & 0x80)
				hit = 1;
	return hit;
}
