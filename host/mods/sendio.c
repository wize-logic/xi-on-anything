/*
 * The Delivery Box's send side. See sendio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments).
 *
 * The send window [0x10579350] keeps its step in word +0x1b4 and runs it
 * every frame. 6 waits for the name window, 9 for a slot, Send, Cancel or
 * gil, 0xa for the gil window, and 0x10 is the cancel delivery mode.
 * Every other step talks to the server or shows a message, and moves on
 * by itself.
 *
 * Its input (0x101301d0, event, row) reads the row from its menu's
 * cursor, word [[+8]+0x4c], so a tap writes the cursor first. In step 9
 * an empty slot hands the focus to the item list, whose source is
 * [0x10579354]. A pick there opens the count window for a stack, and the
 * count lands in the slot at +0x14 (8 of 0x34 bytes: a used byte, the
 * item word at +8, the count at +0xc). A full slot is taken back out.
 *
 * The name window [0x1057962c] keeps the typed name at +0x58 and its
 * answer at word +0x15c, which the send window reads and clears: 1 the
 * name is right, 2 cancel, 5 the cancel delivery mode (the game's key
 * for it sets 5 too). In the cancel delivery mode it asks about a
 * slot: 3 yes, 4 no.
 *
 * The send box is the character's [0x104e0f48], 8 records of 0x48 bytes
 * at +0x2c7d8: +0 a state, +4 the recipient, +0x20 the item, +0x28 the
 * count.
 *
 * Menus stamp byte +0x71 from a counter each time they take the focus,
 * so the newest stamp has it.
 *
 * Without the window, the steps are the window's own (its step table is
 * at 0x1012ffbc). Each server step is packet 0x4d, box 2, sent by one of
 * the game's functions; the answers land in the character as postio.c
 * reads them, and the window keeps nothing they need.
 *  - Open: the checks, cmd 1 (the box) and 5 (how many came back). Bit
 *    0x1000000 answers the 5. Then cmd 7 once for each item the server
 *    holds back for us (+0x2ca18).
 *  - Name: the game's own check (0x10077d20), then cmd 0xc asks the
 *    server. Only a yes goes on to the slots.
 *  - A slot: cmd 2 (slot, inventory index, count, name). Gil is index 0,
 *    item 0xffff. A full slot is taken back with cmd 0xa.
 *  - Send: cmd 3 for each slot the server holds (state 1), then the name
 *    again.
 *  - Cancel delivery: cmd 4 for a sent slot (state 3); cmd 0xa for one
 *    not yet sent (1, 5, 9 or 0x10).
 *  - Leave: cmd 0xa for each unsent slot (1 or 0x10), then cmd 0xf. The
 *    Cancel row stops at the name instead.
 * A step with no answer in 300 game ticks shows message 0x85 and leaves.
 * The item list keeps the game's send list's test for each item: its
 * source's +0x30, as the list calls it.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <stdlib.h>

#include "build.h"
#include "gamewin.h"
#include "gthread.h"
#include "gwin.h"
#include "postio.h"
#include "sendio.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_SEND_WIN) && defined(FFXI_MODS_SEND_WIN_INPUT) &&       \
	defined(FFXI_MODS_SEND_SOURCE) && defined(FFXI_MODS_SEND_NAME_WIN) && \
	defined(FFXI_MODS_HOUSE_CHAR)
#define SEND 1
#endif
#if defined(SEND) && defined(FFXI_MODS_POST_OPEN) &&                           \
	defined(FFXI_MODS_POST_CHECK) && defined(FFXI_MODS_POST_TAKE) &&       \
	defined(FFXI_MODS_POST_COLLECT) && defined(FFXI_MODS_POST_NAME_OK) &&  \
	defined(FFXI_MODS_POST_NAME_CHECK) && defined(FFXI_MODS_POST_STAGE) && \
	defined(FFXI_MODS_POST_SEND) && defined(FFXI_MODS_POST_RECALL) &&      \
	defined(FFXI_MODS_POST_END) && defined(FFXI_MODS_UI_MSG) &&            \
	defined(FFXI_MODS_UI_MSG_HOLDER) &&                                    \
	defined(FFXI_MODS_ITEM_RES_HOLDER) &&                                  \
	defined(FFXI_MODS_BAZAAR_ITEM_RES)
#define NATIVE 1
#endif

enum {
	EV_CONFIRM = 5,
	WIN_MENU = 0x8,
	MENU_CURSOR = 0x4c,
	MENU_STAMP = 0x71,
	WIN_STAGED = 0x14,
	STAGE_SIZE = 0x34,
	STAGE_ITEM = 0x8,
	STAGE_COUNT = 0xc,
	WIN_STEP = 0x1b4,
	WIN_TO = 0x1c6,
	NAME_TEXT = 0x58,
	NAME_TEXT_MAX = 0x7f,
	NAME_ANSWER = 0x15c,
	BOX = 0x2c7d8,
	BOX_SIZE = 0x48,
	BOX_STATE = 0x0,
	BOX_TO = 0x4,
	BOX_TO_LEN = 0x1c,
	BOX_ITEM = 0x20,
	BOX_COUNT = 0x28,
	STEP_NAME = 6,
	STEP_SLOTS = 9,
	STEP_GIL = 0xa,
	STEP_CANCEL_MODE = 0x10,
	ANSWER_NAME = 1,
	ANSWER_CANCEL = 2,
	ANSWER_YES = 3,
	ANSWER_NO = 4,
	ANSWER_CANCEL_MODE = 5,
	FAKE_GIL = 50000,
	/* the game's labels, category 9 */
	L_PREPARING = 47,
	L_SENT = 48,
	L_CANCELED = 49,
	SAMPLE_MAX = 4,
	/* the server's answers, in the character */
	ANS_CMD = 0x2c7c8,
	ANS_RESULT = 0x2c7cc,
	ANS_FLAGS = 0x2c7d0,
	ANS_READY = 0x4000000,
	ANS_COUNTED = 0x1000000,
	HELD_BACK = 0x2ca18,
	RESULT_DONE = 1,
	RESULT_WAIT = 2,
	BOX_SEND = 2,
	CMD_BOX = 1,
	CMD_STAGE = 2,
	CMD_SEND = 3,
	CMD_RECALL = 4,
	CMD_COLLECT = 7,
	CMD_TAKE = 0xa,
	CMD_NAME = 0xc,
	CMD_END = 0xf,
	/* send box states */
	ST_HELD = 1, /* on the server, not sent */
	ST_SENT = 3,
	ST_BACK = 5,
	ST_BACK2 = 9,
	ST_BACK3 = 0x10,
	TIMEOUT = 600, /* frames: the game waits 300 of its ticks */
	MSG_TIMEOUT = 0x85,
	INV = 0, /* containers */
	REC_ID = 0,
	REC_INDEX = 2,
	REC_COUNT = 4,
	SRC_KEEP = 0x30, /* the send list source's item test */
	REFUSED = 0x80404040,
	LIST_MAX = 81,
};

/* Our own steps, the window's. */
enum nstep {
	N_OFF,
	N_COUNTED, /* waits for the 5 */
	N_COLLECT,
	N_COLLECT_WAIT,
	N_NAME,
	N_NAME_WAIT,
	N_SLOTS,
	N_ITEMS,
	N_COUNT,
	N_GIL,
	N_STAGE_WAIT,
	N_SEND,
	N_SEND_WAIT,
	N_TAKE_WAIT,
	N_ASK,
	N_RECALL_WAIT,
	N_LEAVE,
	N_LEAVE_WAIT,
};

static struct {
	int read, window; /* XI_MODS_GAME_SEND */
	int step, wait, cancel_mode, slot, held_back, to_name;
	char to[POSTIO_NAME];
	/* the item picked for the slot */
	uint16_t item;
	int index, most;
	struct {
		int index;
		uint16_t id;
		int dim;
	} list[LIST_MAX];
	int n;
} nat;

static int native(void);
#if defined(NATIVE)
static int native_open(void);
#endif

/* The fake window's steps follow the real one's. */
static struct {
	int step, slot, cancel_mode;
	char to[POSTIO_NAME];
	struct sendio_slot slot_of[POSTIO_SLOTS];
} f;

static const struct {
	uint16_t item;
	int count;
} SAMPLE[SAMPLE_MAX] = {
	{ 4096, 12 },
	{ 4112, 3 },
	{ 4509, 1 },
	{ 13014, 1 },
};

int sendio_ready(void)
{
#if defined(SEND)
	return 1;
#else
	return postio_fake();
#endif
}

static void fake_stage(int count)
{
	struct sendio_slot *s = &f.slot_of[f.slot];

	s->used = 1;
	s->count = (uint32_t)count;
	fprintf(stderr, "[send] fake slot %d gets item %u x%d\n", f.slot + 1,
		s->item, count);
	f.step = SENDIO_SLOTS;
}

int sendio_open(void)
{
	if (postio_fake()) {
		memset(&f, 0, sizeof(f));
		f.step = SENDIO_NAME;
		fprintf(stderr, "[send] fake open\n");
		return 1;
	}
#if defined(NATIVE)
	if (native())
		return native_open();
#endif
	return postio_send_window();
}

#if defined(SEND)
static uint32_t win(void)
{
	uint32_t w = rd32(FFXI_MODS_SEND_WIN);

	return w && rd32(w + WIN_MENU) ? w : 0;
}

static int step_of(uint32_t w)
{
	return w ? (int16_t)rd16(w + WIN_STEP) : 0;
}

/* Menu a took the focus after menu b. */
static int newer(uint32_t a, uint32_t b)
{
	return a && b &&
	       (int8_t)(rd8(a + MENU_STAMP) - rd8(b + MENU_STAMP)) > 0;
}

static uint32_t name_win(void)
{
	uint32_t k = rd32(FFXI_MODS_SEND_NAME_WIN);

	return k && rd32(k + WIN_MENU) ? k : 0;
}

static void copy_text(uint32_t at, int len, char *out, size_t n)
{
	size_t k;

	for (k = 0; k < (size_t)len && k + 1 < n; ++k) {
		out[k] = (char)rd8(at + (uint32_t)k);
		if (!out[k])
			break;
	}
	out[k] = 0;
}

static int label_of(uint32_t state)
{
	switch (state) {
	case 1:
		return L_PREPARING;
	case 3:
		return L_SENT;
	case 5:
	case 0x10:
		return L_CANCELED;
	default:
		return 0;
	}
}

static void read_slots(uint32_t w, struct sendio *out)
{
	uint32_t c = rd32(FFXI_MODS_HOUSE_CHAR);

	for (int i = 0; c && i < POSTIO_SLOTS; ++i) {
		uint32_t b = c + BOX + (uint32_t)i * BOX_SIZE;
		uint32_t st = rd32(b + BOX_STATE);
		uint32_t g = w + WIN_STAGED + (uint32_t)i * STAGE_SIZE;
		struct sendio_slot *s = &out->slot[i];

		if (st) {
			s->used = 1;
			s->item = rd16(b + BOX_ITEM);
			s->count = rd32(b + BOX_COUNT);
			s->label = label_of(st);
			copy_text(b + BOX_TO, BOX_TO_LEN, s->to, sizeof(s->to));
		} else if (rd8(g)) {
			s->used = 1;
			s->item = rd16(g + STAGE_ITEM);
			s->count = rd32(g + STAGE_COUNT);
		}
	}
}

static int cursor(uint32_t w)
{
	return (int16_t)rd16(rd32(w + WIN_MENU) + MENU_CURSOR);
}
#endif

static int native(void)
{
#if defined(NATIVE)
	const char *v;

	if (postio_fake())
		return 0;
	if (!nat.read) {
		nat.read = 1;
		v = getenv("XI_MODS_GAME_SEND");
		nat.window = v && v[0] && strcmp(v, "0") != 0;
	}
	return !nat.window;
#else
	return 0;
#endif
}

int sendio_on(void)
{
	return nat.step != N_OFF;
}

#if defined(NATIVE)
static uint32_t chr(void)
{
	return rd32(FFXI_MODS_HOUSE_CHAR);
}

static int box_state(int slot)
{
	uint32_t c = chr();

	return c ? (int)rd32(c + BOX + (uint32_t)slot * BOX_SIZE + BOX_STATE) :
		   0;
}

static int call(uint32_t fn, int n, uint32_t a, uint32_t b, uint32_t c)
{
	uint32_t args[3] = { a, b, c };

	return (guest_call(fn, (unsigned int)n, args) & 0xff) != 0;
}

static void say(uint32_t id)
{
	uint32_t h = rd32(FFXI_MODS_UI_MSG_HOLDER);

	if (h)
		guest_thiscall(FFXI_MODS_UI_MSG, h, 1, &id);
}

static void go(int step)
{
	uint32_t c = chr();

	/* a wait looks only at the answer to its own command */
	if (c)
		wr32(c + ANS_FLAGS, rd32(c + ANS_FLAGS) & ~(uint32_t)ANS_READY);
	nat.step = step;
	nat.wait = TIMEOUT;
}

/* The server's answer to cmd (or to also): -1 none yet, else its result. */
static int answer(int cmd, int also)
{
	uint32_t c = chr(), f, got;
	int r;

	if (!c)
		return -1;
	f = rd32(c + ANS_FLAGS);
	got = rd32(c + ANS_CMD);
	if (!(f & ANS_READY) || (got != (uint32_t)cmd && got != (uint32_t)also))
		return -1;
	wr32(c + ANS_FLAGS, f & ~(uint32_t)ANS_READY);
	r = (int)rd32(c + ANS_RESULT);
	wr32(c + ANS_RESULT, 0);
	if (r != RESULT_DONE && r != RESULT_WAIT)
		fprintf(stderr, "[send] cmd %#x refused (%d)\n", cmd, r);
	return r == RESULT_WAIT ? -1 : r;
}

static void refresh(int slot)
{
	call(FFXI_MODS_POST_OPEN, 2, BOX_SEND, (uint32_t)slot, 0);
}

static void ask_name(void)
{
	nat.cancel_mode = 0;
	call(FFXI_MODS_POST_OPEN, 2, BOX_SEND, (uint32_t)-1, 0);
	go(N_NAME);
}

static void leave(int to_name)
{
	nat.to_name = to_name;
	nat.cancel_mode = 0;
	go(N_LEAVE);
}

static void end(void)
{
	call(FFXI_MODS_POST_END, 1, CMD_END, 0, 0);
	fprintf(stderr, "[send] box closed\n");
	nat.step = N_OFF;
}

/* A guest copy of the recipient, for the game's functions. */
static uint32_t guest_name(void)
{
	return gheap_strdup(nat.to);
}

static void stage(int count)
{
	uint32_t name = guest_name();
	uint32_t args[5] = { BOX_SEND, (uint32_t)nat.slot, (uint32_t)nat.index,
			     (uint32_t)count, name };
	int ok;

	if (!name) {
		go(N_SLOTS);
		return;
	}
	ok = guest_call(FFXI_MODS_POST_STAGE, 5, args) & 0xff;
	gheap_free(name);
	fprintf(stderr, "[send] slot %d: item %u x%d (index %d)%s\n",
		nat.slot + 1, nat.item, count, nat.index,
		ok ? "" : " not sent");
	go(ok ? N_STAGE_WAIT : N_SLOTS);
}

static int take_back(int slot)
{
	int ok = call(FFXI_MODS_POST_TAKE, 3, BOX_SEND, (uint32_t)slot,
		      (uint32_t)-1);

	fprintf(stderr, "[send] slot %d taken back%s\n", slot + 1,
		ok ? "" : " not sent");
	nat.slot = slot;
	return ok;
}

static int unsent(int st)
{
	return st == ST_HELD || st == ST_BACK3;
}

static void tick(void)
{
	uint32_t c = chr(), f;
	int r;

	if (!c) {
		nat.step = N_OFF;
		return;
	}
	if (nat.step != N_NAME && nat.step != N_SLOTS && nat.step != N_ITEMS &&
	    nat.step != N_COUNT && nat.step != N_GIL && nat.step != N_ASK &&
	    --nat.wait <= 0) {
		fprintf(stderr, "[send] no answer (step %d)\n", nat.step);
		say(MSG_TIMEOUT);
		if (nat.step == N_LEAVE_WAIT || nat.step == N_LEAVE)
			end();
		else
			leave(0);
		return;
	}
	switch (nat.step) {
	case N_COUNTED:
		f = rd32(c + ANS_FLAGS);
		if (!(f & ANS_COUNTED))
			return;
		wr32(c + ANS_FLAGS, f & ~(uint32_t)ANS_COUNTED);
		nat.held_back = (int)rd32(c + HELD_BACK);
		if (nat.held_back > 0)
			go(N_COLLECT);
		else
			ask_name();
		return;
	case N_COLLECT:
		if (call(FFXI_MODS_POST_COLLECT, 0, 0, 0, 0))
			go(N_COLLECT_WAIT);
		else
			leave(0);
		return;
	case N_COLLECT_WAIT:
		if (answer(CMD_COLLECT, CMD_BOX) < 0)
			return;
		if (--nat.held_back > 0)
			go(N_COLLECT);
		else
			ask_name();
		return;
	case N_NAME_WAIT:
		r = answer(CMD_NAME, CMD_NAME);
		if (r < 0)
			return;
		fprintf(stderr, "[send] name %s\n",
			r == RESULT_DONE ? "known" : "refused");
		if (r == RESULT_DONE)
			go(N_SLOTS);
		else
			ask_name();
		return;
	case N_STAGE_WAIT:
		r = answer(CMD_STAGE, CMD_STAGE);
		if (r < 0)
			return;
		if (r != RESULT_DONE)
			refresh(nat.slot);
		go(N_SLOTS);
		return;
	case N_SEND:
		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			if (box_state(i) != ST_HELD)
				continue;
			nat.slot = i;
			if (call(FFXI_MODS_POST_SEND, 2, BOX_SEND, (uint32_t)i,
				 0)) {
				fprintf(stderr, "[send] slot %d sent to %s\n",
					i + 1, nat.to);
				go(N_SEND_WAIT);
			} else {
				leave(0);
			}
			return;
		}
		ask_name();
		return;
	case N_SEND_WAIT:
		r = answer(CMD_SEND, CMD_SEND);
		if (r < 0)
			return;
		if (r == RESULT_DONE) {
			go(N_SEND);
		} else {
			refresh(nat.slot);
			ask_name();
		}
		return;
	case N_TAKE_WAIT:
	case N_RECALL_WAIT:
		r = answer(nat.step == N_TAKE_WAIT ? CMD_TAKE : CMD_RECALL,
			   nat.step == N_TAKE_WAIT ? CMD_TAKE : CMD_RECALL);
		if (r < 0)
			return;
		if (r != RESULT_DONE)
			refresh(nat.slot);
		go(N_SLOTS);
		return;
	case N_LEAVE:
		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			if (!unsent(box_state(i)))
				continue;
			if (take_back(i))
				go(N_LEAVE_WAIT);
			else
				end();
			return;
		}
		if (nat.to_name)
			ask_name();
		else
			end();
		return;
	case N_LEAVE_WAIT:
		r = answer(CMD_TAKE, CMD_TAKE);
		if (r < 0)
			return;
		if (r != RESULT_DONE) {
			/* refused: the server keeps it; do not ask again */
			if (nat.to_name)
				ask_name();
			else
				end();
			return;
		}
		go(N_LEAVE);
		return;
	default:
		return;
	}
}

static int native_open(void)
{
	uint32_t c;

	if (nat.step != N_OFF || !postio_idle() || !postio_gate())
		return 0;
	c = chr();
	if (!c)
		return 0;
	memset(nat.to, 0, sizeof(nat.to));
	/* the game clears the last answer before it asks */
	wr32(c + ANS_CMD, 0);
	wr32(c + ANS_RESULT, 0);
	wr32(c + ANS_FLAGS, 0);
	if (!call(FFXI_MODS_POST_OPEN, 2, BOX_SEND, (uint32_t)-1, 0) ||
	    !call(FFXI_MODS_POST_CHECK, 1, BOX_SEND, 0, 0))
		return 0;
	fprintf(stderr, "[send] box opened\n");
	go(N_COUNTED);
	nat.wait = TIMEOUT;
	return 1;
}

static void native_read(struct sendio *out)
{
	uint32_t c = chr();

	switch (nat.step) {
	case N_OFF:
		out->step = SENDIO_NONE;
		return;
	case N_NAME:
		out->step = SENDIO_NAME;
		break;
	case N_SLOTS:
		out->step = SENDIO_SLOTS;
		break;
	case N_ITEMS:
		out->step = SENDIO_ITEMS;
		break;
	case N_COUNT:
		out->step = SENDIO_COUNT;
		out->count = 1;
		out->most = nat.most;
		break;
	case N_GIL:
		out->step = SENDIO_GIL;
		out->count = 0;
		out->most = nat.most;
		break;
	case N_ASK:
		out->step = SENDIO_ASK;
		out->ask = nat.slot;
		break;
	default:
		out->step = SENDIO_BUSY;
		break;
	}
	out->cancel_mode = nat.cancel_mode;
	snprintf(out->to, sizeof(out->to), "%s", nat.to);
	for (int i = 0; c && i < POSTIO_SLOTS; ++i) {
		uint32_t b = c + BOX + (uint32_t)i * BOX_SIZE;
		uint32_t st = rd32(b + BOX_STATE);
		struct sendio_slot *s = &out->slot[i];

		if (!st)
			continue;
		s->used = 1;
		s->item = rd16(b + BOX_ITEM);
		s->count = rd32(b + BOX_COUNT);
		s->label = label_of(st);
		copy_text(b + BOX_TO, BOX_TO_LEN, s->to, sizeof(s->to));
	}
}

/* The game's send list test: 0 hides, REFUSED greys. */
static uint32_t keep(uint32_t rec, uint16_t id)
{
	uint32_t src = rd32(FFXI_MODS_SEND_SOURCE), h, a = id, res, vt;

	h = rd32(FFXI_MODS_ITEM_RES_HOLDER);
	if (!src || !h || !rd32(FFXI_MODS_SEND_WIN))
		return 0;
	vt = rd32(src);
	res = guest_thiscall(FFXI_MODS_BAZAAR_ITEM_RES, h, 1, &a);
	if (!vt || !res)
		return 0;
	return guest_thiscall(rd32(vt + SRC_KEEP), src, 2,
			      (uint32_t[]){ rec, res });
}

static int native_items(struct gamewin_item *out, int max)
{
	int size = xi_game_container_max(INV), k = 0;

	nat.n = 0;
	for (int i = 1; i < size && nat.n < LIST_MAX; ++i) {
		uint32_t rec = xi_game_container_item(INV, (uint32_t)i), v;
		uint16_t id = rec ? rd16(rec + REC_ID) : 0;

		if (!id || id == POSTIO_GIL)
			continue;
		v = keep(rec, id);
		if (!v)
			continue;
		nat.list[nat.n].index = rd8(rec + REC_INDEX);
		nat.list[nat.n].id = id;
		nat.list[nat.n].dim = v == REFUSED;
		++nat.n;
	}
	for (; k < nat.n && k < max; ++k)
		out[k] = (struct gamewin_item){ k, nat.list[k].id,
						nat.list[k].dim };
	return k;
}

static void native_tap(int row)
{
	int st;

	if (nat.step != N_SLOTS)
		return;
	fprintf(stderr, "[send] row %d%s\n", row,
		nat.cancel_mode ? " (cancel delivery)" : "");
	if (row == SENDIO_ROW_CANCEL) {
		leave(1);
		return;
	}
	if (row == SENDIO_ROW_SEND && !nat.cancel_mode) {
		go(N_SEND);
		return;
	}
	if (row == SENDIO_ROW_GIL && !nat.cancel_mode) {
		uint32_t gil = xi_game_container_item(INV, 0);

		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			if (box_state(i))
				continue;
			nat.slot = i;
			nat.item = POSTIO_GIL;
			nat.index = 0;
			nat.most = gil ? (int)rd32(gil + REC_COUNT) : 0;
			nat.step = N_GIL;
			return;
		}
		return;
	}
	if (row < 1 || row > POSTIO_SLOTS)
		return;
	st = box_state(row - 1);
	nat.slot = row - 1;
	if (nat.cancel_mode) {
		if (st)
			nat.step = N_ASK;
		return;
	}
	if (!st) {
		nat.step = N_ITEMS;
		return;
	}
	if (take_back(row - 1))
		go(N_TAKE_WAIT);
}

static void native_name(const char *name)
{
	uint32_t g;
	int ok;

	if (nat.step != N_NAME)
		return;
	if (!name) {
		fprintf(stderr, "[send] name canceled\n");
		leave(0);
		return;
	}
	snprintf(nat.to, sizeof(nat.to), "%s", name);
	g = guest_name();
	if (!g)
		return;
	ok = guest_call(FFXI_MODS_POST_NAME_OK, 1, &g) & 0xff;
	if (ok)
		ok = guest_call(FFXI_MODS_POST_NAME_CHECK, 1, &g) & 0xff;
	gheap_free(g);
	fprintf(stderr, "[send] name given (%u bytes)%s\n",
		(unsigned int)strlen(nat.to), ok ? "" : ", refused");
	if (ok)
		go(N_NAME_WAIT);
}

static void native_pick(int index)
{
	uint32_t rec;
	int count;

	if (nat.step != N_ITEMS)
		return;
	if (index < 0 || index >= nat.n || nat.list[index].dim) {
		nat.step = N_SLOTS;
		return;
	}
	rec = xi_game_container_item(INV, (uint32_t)nat.list[index].index);
	if (!rec || rd16(rec + REC_ID) != nat.list[index].id) {
		nat.step = N_SLOTS;
		return;
	}
	nat.item = nat.list[index].id;
	nat.index = nat.list[index].index;
	count = (int)rd32(rec + REC_COUNT);
	fprintf(stderr, "[send] item %u picked (x%d)\n", nat.item, count);
	if (count > 1) {
		nat.most = count;
		nat.step = N_COUNT;
		return;
	}
	stage(1);
}

static void native_count(int n)
{
	if (nat.step != N_COUNT && nat.step != N_GIL)
		return;
	if (n <= 0) {
		nat.step = N_SLOTS;
		return;
	}
	stage(n < nat.most ? n : nat.most);
}

static void native_answer(int yes)
{
	int st;

	if (nat.step != N_ASK)
		return;
	fprintf(stderr, "[send] answer %s for slot %d\n", yes ? "yes" : "no",
		nat.slot + 1);
	nat.step = N_SLOTS;
	if (!yes)
		return;
	st = box_state(nat.slot);
	if (st == ST_SENT) {
		if (call(FFXI_MODS_POST_RECALL, 2, BOX_SEND, (uint32_t)nat.slot,
			 0))
			go(N_RECALL_WAIT);
	} else if (unsent(st) || st == ST_BACK || st == ST_BACK2) {
		if (take_back(nat.slot))
			go(N_TAKE_WAIT);
	}
}
#endif

void sendio_frame(void)
{
#if defined(NATIVE)
	if (nat.step != N_OFF)
		tick();
#endif
}

void sendio_read(struct sendio *out)
{
	memset(out, 0, sizeof(*out));
	if (postio_fake()) {
		out->step = f.step;
		memcpy(out->slot, f.slot_of, sizeof(f.slot_of));
		snprintf(out->to, sizeof(out->to), "%s", f.to);
		out->cancel_mode = f.cancel_mode;
		out->ask = f.slot;
		if (f.step == SENDIO_COUNT) {
			out->count = 1;
			out->most = (int)f.slot_of[f.slot].count;
		} else if (f.step == SENDIO_GIL) {
			out->count = 0;
			out->most = FAKE_GIL;
		}
		return;
	}
#if defined(NATIVE)
	if (native()) {
		native_read(out);
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t w = win(), list, k;
		int st = step_of(w), n, most;

		if (!w || !st)
			return;
		copy_text(w + WIN_TO, POSTIO_NAME - 1, out->to,
			  sizeof(out->to));
		read_slots(w, out);
		list = gamewin_list(FFXI_MODS_SEND_SOURCE);
		k = name_win();
		out->step = SENDIO_BUSY;
		if (st == STEP_NAME && k && !rd16(k + NAME_ANSWER)) {
			out->step = SENDIO_NAME;
		} else if (st == STEP_SLOTS) {
			if (gamewin_count(&n, &most)) {
				out->step = SENDIO_COUNT;
				out->count = n;
				out->most = most;
			} else if (list && newer(rd32(list + WIN_MENU),
						 rd32(w + WIN_MENU))) {
				out->step = SENDIO_ITEMS;
			} else {
				out->step = SENDIO_SLOTS;
			}
		} else if (st == STEP_GIL && gamewin_gil(&n, &most)) {
			out->step = SENDIO_GIL;
			out->count = n;
			out->most = most;
		} else if (st == STEP_CANCEL_MODE) {
			out->cancel_mode = 1;
			out->step = SENDIO_SLOTS;
			if (k && !rd16(k + NAME_ANSWER) &&
			    newer(rd32(k + WIN_MENU), rd32(w + WIN_MENU))) {
				out->step = SENDIO_ASK;
				out->ask = cursor(w) - 1;
			}
		}
	}
#endif
}

int sendio_items(struct gamewin_item *out, int max)
{
	if (postio_fake()) {
		int n = 0;

		for (int i = 0; i < SAMPLE_MAX && n < max; ++i)
			out[n++] =
				(struct gamewin_item){ i, SAMPLE[i].item, 0 };
		return n;
	}
#if defined(NATIVE)
	if (native())
		return native_items(out, max);
#endif
#if defined(SEND)
	return gamewin_list_rows(gamewin_list(FFXI_MODS_SEND_SOURCE), out, max);
#else
	(void)out;
	(void)max;
	return 0;
#endif
}

static void fake_tap(int row)
{
	struct sendio_slot *s;

	if (f.step != SENDIO_SLOTS)
		return;
	if (row == SENDIO_ROW_CANCEL) {
		fprintf(stderr, "[send] fake cancel\n");
		f.step = SENDIO_NONE;
		return;
	}
	if (f.cancel_mode) {
		/* as the game: only a slot in the box asks */
		if (row < 1 || row > POSTIO_SLOTS || !f.slot_of[row - 1].used)
			return;
		f.slot = row - 1;
		f.step = SENDIO_ASK;
		fprintf(stderr, "[send] fake slot %d asks\n", row);
		return;
	}
	if (row == SENDIO_ROW_GIL) {
		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			if (f.slot_of[i].used)
				continue;
			f.slot = i;
			f.step = SENDIO_GIL;
			fprintf(stderr, "[send] fake gil for slot %d\n", i + 1);
			return;
		}
		return;
	}
	if (row == SENDIO_ROW_SEND) {
		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			s = &f.slot_of[i];
			if (!s->used || s->label)
				continue;
			fprintf(stderr,
				"[send] fake send slot %d: item %u x%u to %s\n",
				i + 1, s->item, s->count, f.to);
			s->label = L_SENT;
			snprintf(s->to, sizeof(s->to), "%s", f.to);
		}
		return;
	}
	if (row < 1 || row > POSTIO_SLOTS)
		return;
	s = &f.slot_of[row - 1];
	if (s->used) {
		fprintf(stderr, "[send] fake slot %d taken back\n", row);
		memset(s, 0, sizeof(*s));
		return;
	}
	f.slot = row - 1;
	f.step = SENDIO_ITEMS;
	fprintf(stderr, "[send] fake slot %d opens the item list\n", row);
}

void sendio_tap(int row)
{
	if (postio_fake()) {
		fake_tap(row);
		return;
	}
#if defined(NATIVE)
	if (native()) {
		native_tap(row);
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t w = win(), args[2] = { EV_CONFIRM, (uint32_t)row };
		int st = step_of(w);

		if (st != STEP_SLOTS && st != STEP_CANCEL_MODE)
			return;
		fprintf(stderr, "[send] row %d (step %d)\n", row, st);
		wr16(rd32(w + WIN_MENU) + MENU_CURSOR, (uint16_t)row);
		guest_thiscall(FFXI_MODS_SEND_WIN_INPUT, w, 2, args);
	}
#endif
}

void sendio_name(const char *name)
{
	if (postio_fake()) {
		if (f.step != SENDIO_NAME)
			return;
		if (!name) {
			fprintf(stderr, "[send] fake name canceled\n");
			f.step = SENDIO_NONE;
			return;
		}
		snprintf(f.to, sizeof(f.to), "%s", name);
		fprintf(stderr, "[send] fake name %s\n", f.to);
		f.step = SENDIO_SLOTS;
		return;
	}
#if defined(NATIVE)
	if (native()) {
		native_name(name);
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t k = name_win();
		size_t i, n;

		if (step_of(win()) != STEP_NAME || !k)
			return;
		if (!name) {
			fprintf(stderr, "[send] name canceled\n");
			wr16(k + NAME_ANSWER, ANSWER_CANCEL);
			return;
		}
		n = strlen(name);
		if (n > POSTIO_NAME - 1)
			n = POSTIO_NAME - 1;
		for (i = 0; i < n && i < NAME_TEXT_MAX; ++i)
			wr8(k + NAME_TEXT + (uint32_t)i, (uint8_t)name[i]);
		wr8(k + NAME_TEXT + (uint32_t)i, 0);
		fprintf(stderr, "[send] name given (%u bytes)\n",
			(unsigned int)i);
		wr16(k + NAME_ANSWER, ANSWER_NAME);
	}
#endif
}

void sendio_pick(int index)
{
	if (postio_fake()) {
		struct sendio_slot *s = &f.slot_of[f.slot];

		if (f.step != SENDIO_ITEMS)
			return;
		if (index < 0 || index >= SAMPLE_MAX) {
			fprintf(stderr, "[send] fake item list canceled\n");
			f.step = SENDIO_SLOTS;
			return;
		}
		s->item = SAMPLE[index].item;
		s->count = (uint32_t)SAMPLE[index].count;
		fprintf(stderr, "[send] fake item %u picked\n", s->item);
		if (SAMPLE[index].count > 1)
			f.step = SENDIO_COUNT;
		else
			fake_stage(1);
		return;
	}
#if defined(NATIVE)
	if (native()) {
		native_pick(index);
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t list = gamewin_list(FFXI_MODS_SEND_SOURCE);

		if (!list)
			return;
		fprintf(stderr, "[send] item list %s %d\n",
			index < 0 ? "cancel" : "pick", index);
		if (index < 0)
			gamewin_list_cancel(list);
		else
			gamewin_list_pick(list, index);
	}
#endif
}

void sendio_count(int n)
{
	if (postio_fake()) {
		if (f.step != SENDIO_COUNT)
			return;
		if (n <= 0) {
			fprintf(stderr, "[send] fake count canceled\n");
			memset(&f.slot_of[f.slot], 0, sizeof(f.slot_of[0]));
			f.step = SENDIO_SLOTS;
			return;
		}
		fake_stage(n);
		return;
	}
	fprintf(stderr, "[send] count %d\n", n);
#if defined(NATIVE)
	if (native()) {
		native_count(n);
		return;
	}
#endif
	gamewin_count_pick(n);
}

void sendio_gil(int n)
{
	if (postio_fake()) {
		struct sendio_slot *s = &f.slot_of[f.slot];

		if (f.step != SENDIO_GIL)
			return;
		f.step = SENDIO_SLOTS;
		if (n <= 0) {
			fprintf(stderr, "[send] fake gil canceled\n");
			return;
		}
		s->item = POSTIO_GIL;
		fake_stage(n < FAKE_GIL ? n : FAKE_GIL);
		return;
	}
	fprintf(stderr, "[send] gil %d\n", n);
#if defined(NATIVE)
	if (native()) {
		native_count(n);
		return;
	}
#endif
	gamewin_gil_pick(n);
}

void sendio_cancel_mode(void)
{
	if (postio_fake()) {
		if (f.step != SENDIO_NAME)
			return;
		/* two sent samples to call back */
		for (int i = 0; i < 2; ++i) {
			struct sendio_slot *s = &f.slot_of[i];

			s->used = 1;
			s->item = SAMPLE[i].item;
			s->count = (uint32_t)SAMPLE[i].count;
			s->label = L_SENT;
			snprintf(s->to, sizeof(s->to), "Testname");
		}
		f.cancel_mode = 1;
		f.step = SENDIO_SLOTS;
		fprintf(stderr, "[send] fake cancel delivery mode\n");
		return;
	}
#if defined(NATIVE)
	if (native()) {
		if (nat.step != N_NAME)
			return;
		fprintf(stderr, "[send] cancel delivery mode\n");
		nat.cancel_mode = 1;
		nat.step = N_SLOTS;
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t k = name_win();

		if (step_of(win()) != STEP_NAME || !k)
			return;
		fprintf(stderr, "[send] cancel delivery mode\n");
		wr16(k + NAME_ANSWER, ANSWER_CANCEL_MODE);
	}
#endif
}

void sendio_answer(int yes)
{
	if (postio_fake()) {
		struct sendio_slot *s = &f.slot_of[f.slot];

		if (f.step != SENDIO_ASK)
			return;
		fprintf(stderr, "[send] fake answer %s for slot %d\n",
			yes ? "yes" : "no", f.slot + 1);
		if (yes)
			s->label = L_CANCELED;
		f.step = SENDIO_SLOTS;
		return;
	}
#if defined(NATIVE)
	if (native()) {
		native_answer(yes);
		return;
	}
#endif
#if defined(SEND)
	{
		uint32_t k = name_win();

		if (step_of(win()) != STEP_CANCEL_MODE || !k)
			return;
		fprintf(stderr, "[send] answer %s\n", yes ? "yes" : "no");
		wr16(k + NAME_ANSWER, yes ? ANSWER_YES : ANSWER_NO);
	}
#else
	(void)yes;
#endif
}

void sendio_close(void)
{
	struct sendio s;

#if defined(NATIVE)
	/* sendio_frame finishes leaving after the screen is gone */
	if (native()) {
		if (nat.step != N_OFF && nat.step != N_LEAVE &&
		    nat.step != N_LEAVE_WAIT)
			leave(0);
		return;
	}
#endif
	sendio_read(&s);
	if (s.step == SENDIO_NAME)
		sendio_name(NULL);
	else if (s.step == SENDIO_GIL)
		sendio_gil(0);
	/* a canceled gil window is back at the slots at once */
	if (s.step == SENDIO_SLOTS || s.step == SENDIO_GIL)
		sendio_tap(SENDIO_ROW_CANCEL);
}
