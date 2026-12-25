/*
 * The Delivery Box's receive side. See postio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). This follows the game's receive window (its steps at
 * 0x1014e230).
 *
 * The box lives in the character, [0x104e0f48]. Its 8 slots are records
 * of 0x48 bytes at +0x2ca24 (the send box's at +0x2c7d8): +0 a state,
 * +4 the sender, +0x20 the item id, +0x28 the count. +0x2ca1c counts
 * the items still waiting on the server. The server's answers (packet
 * 0x4b) set bit 0x4000000 of +0x2c7d0, with the command at +0x2c7c8 and
 * a result at +0x2c7cc: 1 done, 2 not yet, anything else refused.
 *
 * Opening asks for the box (command 1) and how many wait (5), then pulls
 * each into a free slot (6). An item that just came in (state 7) is
 * taken or returned in two steps, 8 then 0xa or 0xb. One already looked
 * at (0xb) skips the 8. Dispose is 9.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "mods.h"
#include "postio.h"
#include "sendio.h"
#include "../svc/gameui.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_HOUSE_CHAR) && defined(FFXI_MODS_POST_OPEN) &&          \
	defined(FFXI_MODS_POST_CHECK) && defined(FFXI_MODS_POST_PULL) &&      \
	defined(FFXI_MODS_POST_PREPARE) && defined(FFXI_MODS_POST_DISPOSE) && \
	defined(FFXI_MODS_POST_TAKE) && defined(FFXI_MODS_POST_RETURN) &&     \
	defined(FFXI_MODS_POST_MENU_FLAG) && defined(FFXI_MODS_MENU_MGR) &&   \
	defined(FFXI_MODS_UI_MSG_HOLDER) && defined(FFXI_MODS_UI_MSG) &&      \
	defined(FFXI_MODS_UI_MSG_SHORT) && defined(FFXI_MODS_POST_BUSY) &&    \
	defined(FFXI_MODS_POST_RECV_OBJ) && defined(FFXI_MODS_ACTOR_LIST) &&  \
	defined(FFXI_MODS_PLAYER_ACTOR)
#define POST 1
#endif

enum {
	RECV_SLOTS = 0x2ca24,
	SEND_SLOTS = 0x2c7d8,
	WAITING = 0x2ca1c,
	ANS_CMD = 0x2c7c8,
	ANS_RESULT = 0x2c7cc,
	ANS_FLAGS = 0x2c7d0,
	ANS_READY = 0x4000000,
	ANS_CHECKED = 0x2000000,
	SLOT = 0x48,
	S_STATE = 0,
	S_FROM = 4,
	FROM_LEN = 0x1c,
	S_ITEM = 0x20,
	S_COUNT = 0x28,
	ST_NEW = 7, /* came in, not looked at */
	ST_SEEN = 0xb,
	CMD_PREPARE = 8,
	CMD_DISPOSE = 9,
	CMD_TAKE = 0xa,
	CMD_RETURN = 0xb,
	CMD_PULL = 6,
	TIMEOUT = 600, /* frames: the game waits 300 of its ticks */
	MENU_NO_POST = 0x20000, /* a window up that the box may not open over */
	BUSY_FLAG = 0x59,
	BUSY_WORD = 0xc4,
	RECV_STEP = 0x14,
	ACTOR_STATUS = 0x170,
	STATUS_A = 0x21,
	STATUS_B = 7,
	MSG_BUSY = 3, /* a short message */
	MSG_STATUS = 0x51,
	RESULT_DONE = 1,
	RESULT_WAIT = 2,
};

/* The windows of the game's Mog House delivery menus. */
static const char *const WINDOWS[] = { "mogpost", "post",  "post1",
				       "post2",	  "money", "delivery" };

enum step {
	IDLE,
	CHECK,
	WAIT_CHECK,
	PULL,
	WAIT_PULL,
	WAIT_PREPARE,
	WAIT_TAKE,
	WAIT_DISPOSE,
	WAIT_RETURN,
};

static struct {
	int fake, fake_mog;
	enum step step;
	int slot, then, wait;
	struct postio_slot sample[POSTIO_SLOTS], sent[POSTIO_SLOTS];
} g;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

static void fake_fill(void)
{
	static const struct {
		uint16_t item;
		uint32_t count;
		const char *from;
	} S[] = {
		{ 4096, 12, "Moogle" },
		{ POSTIO_GIL, 5000, "Moogle" },
		{ 4112, 3, "Cid" },
		{ 13014, 1, "Cid" },
	};

	memset(g.sample, 0, sizeof(g.sample));
	for (size_t i = 0; i < sizeof(S) / sizeof(*S); ++i) {
		struct postio_slot *s = &g.sample[i];

		s->used = s->can = 1;
		s->item = S[i].item;
		s->count = S[i].count;
		snprintf(s->from, sizeof(s->from), "%s", S[i].from);
	}
	/* the send box: what was sent and waits to be taken */
	memset(g.sent, 0, sizeof(g.sent));
	for (size_t i = 2; i < sizeof(S) / sizeof(*S); ++i) {
		struct postio_slot *s = &g.sent[i - 2];

		s->used = s->can = 1;
		s->item = S[i].item;
		s->count = S[i].count;
		snprintf(s->from, sizeof(s->from), "%s", "Testname");
	}
}

int postio_fake(void)
{
	static int read;

	if (!read) {
		read = 1;
		g.fake = env_on("XI_MODS_FAKE_POST");
		g.fake_mog = env_on("XI_MODS_FAKE_MOGHOUSE");
		if (g.fake)
			fake_fill();
	}
	return g.fake;
}

int postio_ready(void)
{
#if defined(POST)
	return 1;
#else
	return postio_fake();
#endif
}

int postio_game_window(void)
{
	static int watched;
	size_t n = sizeof(WINDOWS) / sizeof(*WINDOWS);

	if (!watched) {
		for (size_t i = 0; i < n; ++i)
			gameui_watch(WINDOWS[i]);
		watched = 1;
	}
	for (size_t i = 0; i < n; ++i)
		if (gameui_window_up(WINDOWS[i]))
			return 1;
	return 0;
}

static int in_house(void)
{
	int own;

	postio_fake();
	if (g.fake || g.fake_mog)
		return 1;
	return mods_mog_house(&own) && own;
}

int postio_idle(void)
{
	return g.step == IDLE && !sendio_on() && !postio_game_window() &&
	       in_house();
}

#if defined(POST)
static uint32_t chr(void)
{
	return rd32(FFXI_MODS_HOUSE_CHAR);
}

static int send(uint32_t fn, int n, int a, int b, int c)
{
	uint32_t args[3] = { (uint32_t)a, (uint32_t)b, (uint32_t)c };

	return (guest_call(fn, n, args) & 0xff) != 0;
}

/* Shows one of the game's messages and refuses. */
static int game_says(uint32_t fn, uint32_t id)
{
	uint32_t h = rd32(FFXI_MODS_UI_MSG_HOLDER);

	if (h)
		guest_thiscall(fn, h, 1, &id);
	return 0;
}

/*
 * The game's checks before its receive window opens (0x1014e540), with
 * its messages. The game's own window still open (its step not 0) is
 * refused without one.
 */
static int open_gate(void)
{
	uint32_t flag = MENU_NO_POST, b, o, a, st;
	int me;

	if (guest_thiscall(FFXI_MODS_POST_MENU_FLAG, FFXI_MODS_MENU_MGR, 1,
			   &flag) &
	    0xff)
		return game_says(FFXI_MODS_UI_MSG_SHORT, MSG_BUSY);
	b = rd32(FFXI_MODS_POST_BUSY);
	if (!b)
		return 0;
	if (rd8(b + BUSY_FLAG) || rd32(b + BUSY_WORD))
		return game_says(FFXI_MODS_UI_MSG_SHORT, MSG_BUSY);
	o = rd32(FFXI_MODS_POST_RECV_OBJ);
	if (o && rd32(o + RECV_STEP))
		return 0;
	if (!chr())
		return 0;
	me = (int16_t)rd16(FFXI_MODS_PLAYER_ACTOR);
	if (me < 0)
		return 0;
	a = rd32(FFXI_MODS_ACTOR_LIST + (uint32_t)me * 4);
	if (!a)
		return 0;
	st = rd32(a + ACTOR_STATUS);
	if (st == STATUS_A || st == STATUS_B)
		return game_says(FFXI_MODS_UI_MSG, MSG_STATUS);
	return 1;
}

/* The server's answer to cmd: -1 none yet, else its result. */
static int answer(int cmd)
{
	uint32_t c = chr(), f;
	int r;

	if (!c)
		return -1;
	f = rd32(c + ANS_FLAGS);
	if (!(f & ANS_READY) || rd32(c + ANS_CMD) != (uint32_t)cmd)
		return -1;
	wr32(c + ANS_FLAGS, f & ~(uint32_t)ANS_READY);
	r = (int)rd32(c + ANS_RESULT);
	return r == RESULT_WAIT ? -1 : r;
}

static void go(enum step s)
{
	g.step = s;
	g.wait = TIMEOUT;
}

/* As the game does after a refusal: ask for the slot again. */
static void give_up(void)
{
	if (g.slot >= 0)
		send(FFXI_MODS_POST_OPEN, 2, POSTIO_RECV, g.slot, 0);
	fprintf(stderr, "[post] refused or no answer (slot %d)\n", g.slot);
	g.step = IDLE;
}

static int free_slot(void)
{
	uint32_t c = chr();

	for (int i = 0; c && i < POSTIO_SLOTS; ++i)
		if (!rd32(c + RECV_SLOTS + (uint32_t)i * SLOT + S_STATE))
			return i;
	return -1;
}

static void pull(void)
{
	int s = free_slot();

	if (postio_waiting() <= 0 || s < 0 ||
	    !send(FFXI_MODS_POST_PULL, 3, POSTIO_RECV, s, -1)) {
		g.step = IDLE;
		return;
	}
	g.slot = s;
	go(WAIT_PULL);
}

/* After the 8: the step that takes or returns the item. */
static void second_step(void)
{
	int take = g.then == POSTIO_TAKE;

	if (take ? send(FFXI_MODS_POST_TAKE, 3, POSTIO_RECV, g.slot, -1) :
		   send(FFXI_MODS_POST_RETURN, 2, POSTIO_RECV, g.slot, 0))
		go(take ? WAIT_TAKE : WAIT_RETURN);
	else
		give_up();
}
#endif

void postio_frame(void)
{
#if defined(POST)
	uint32_t c;
	int r = -1;

	if (g.fake || g.step == IDLE)
		return;
	c = chr();
	if (!c || --g.wait <= 0) {
		give_up();
		return;
	}
	switch (g.step) {
	case CHECK:
		wr32(c + ANS_FLAGS,
		     rd32(c + ANS_FLAGS) & ~(uint32_t)ANS_CHECKED);
		if (send(FFXI_MODS_POST_CHECK, 1, POSTIO_RECV, 0, 0))
			go(WAIT_CHECK);
		else
			g.step = IDLE;
		return;
	case WAIT_CHECK:
		if (!(rd32(c + ANS_FLAGS) & ANS_CHECKED))
			return;
		wr32(c + ANS_FLAGS,
		     rd32(c + ANS_FLAGS) & ~(uint32_t)ANS_CHECKED);
		pull();
		return;
	case PULL:
		pull();
		return;
	case WAIT_PULL:
		r = answer(CMD_PULL);
		if (r < 0)
			return;
		if (r != RESULT_DONE) {
			g.step = IDLE;
			return;
		}
		/* the game counts the item off itself */
		wr32(c + WAITING, rd32(c + WAITING) - 1);
		g.step = PULL;
		return;
	case WAIT_PREPARE:
		r = answer(CMD_PREPARE);
		if (r < 0)
			return;
		if (r == RESULT_DONE)
			second_step();
		else
			give_up();
		return;
	case WAIT_TAKE:
	case WAIT_RETURN:
		r = answer(g.step == WAIT_TAKE ? CMD_TAKE : CMD_RETURN);
		if (r < 0)
			return;
		if (r == RESULT_DONE)
			g.step = IDLE;
		else
			give_up();
		return;
	case WAIT_DISPOSE:
		if (answer(CMD_DISPOSE) >= 0)
			g.step = IDLE;
		return;
	default:
		g.step = IDLE;
		return;
	}
#endif
}

int postio_gate(void)
{
#if defined(POST)
	return open_gate();
#else
	return 0;
#endif
}

int postio_open(void)
{
	if (!postio_ready() || !postio_idle())
		return 0;
	if (g.fake) {
		fprintf(stderr, "[post] fake open\n");
		return 1;
	}
#if defined(POST)
	{
		uint32_t c;

		if (!open_gate())
			return 0;
		c = chr();
		if (!c)
			return 0;
		/* the game clears the last answer before it asks */
		wr32(c + ANS_CMD, 0);
		wr32(c + ANS_RESULT, 0);
		wr32(c + ANS_FLAGS, 0);
		if (!send(FFXI_MODS_POST_OPEN, 2, POSTIO_RECV, -1, 0))
			return 0;
		g.slot = -1;
		go(CHECK);
		return 1;
	}
#else
	return 0;
#endif
}

/* The game's receive window sends nothing when it closes. */
void postio_close(void)
{
	if (g.step != IDLE)
		fprintf(stderr, "[post] closed while waiting (step %d)\n",
			(int)g.step);
	g.step = IDLE;
}

int postio_waiting(void)
{
	if (g.fake)
		return 0;
#if defined(POST)
	return chr() ? (int)rd32(chr() + WAITING) : 0;
#else
	return 0;
#endif
}

int postio_read(int box, struct postio_slot out[POSTIO_SLOTS])
{
	memset(out, 0, sizeof(*out) * POSTIO_SLOTS);
	if (!postio_ready())
		return 0;
	if (postio_fake()) {
		memcpy(out, box == POSTIO_RECV ? g.sample : g.sent,
		       sizeof(g.sample));
		return 1;
	}
#if defined(POST)
	{
		uint32_t c = chr();
		uint32_t base = box == POSTIO_RECV ? RECV_SLOTS : SEND_SLOTS;

		if (!c)
			return 0;
		for (int i = 0; i < POSTIO_SLOTS; ++i) {
			uint32_t r = c + base + (uint32_t)i * SLOT;
			uint32_t st = rd32(r + S_STATE);
			struct postio_slot *s = &out[i];
			int k;

			s->item = rd16(r + S_ITEM);
			s->count = rd32(r + S_COUNT);
			/* the game's window skips 8 and 9: mid-way states */
			if (box == POSTIO_RECV)
				s->used = st >= 6 && st <= 0xe && st != 8 &&
					  st != 9;
			else
				s->used = st != 0 && s->item != 0;
			s->can = box == POSTIO_RECV &&
				 (st == ST_NEW || st == ST_SEEN);
			for (k = 0; k < FROM_LEN && k < POSTIO_NAME - 1; ++k) {
				s->from[k] =
					(char)rd8(r + S_FROM + (uint32_t)k);
				if (!s->from[k])
					break;
			}
			s->from[k] = 0;
		}
		return 1;
	}
#else
	return 0;
#endif
}

int postio_send_window(void)
{
	if (postio_fake()) {
		fprintf(stderr, "[post] fake /sendpost\n");
		return 1;
	}
#if defined(FFXI_WRAP_PARSE_INPUT)
	{
		/* the Mog House menu runs its rows' commands the same way */
		uint32_t args[2] = { gheap_strdup("/sendpost"), 0 };

		if (!args[0])
			return 0;
		guest_call(FFXI_WRAP_PARSE_INPUT, 2, args);
		gheap_free(args[0]);
		return 1;
	}
#else
	return 0;
#endif
}

int postio_act(int what, int slot)
{
	static const char *const NAMES[] = { "take", "dispose", "return" };

	if (what < POSTIO_TAKE || what > POSTIO_RETURN || slot < 0 ||
	    slot >= POSTIO_SLOTS || !postio_idle())
		return 0;
	if (g.fake) {
		struct postio_slot *s = &g.sample[slot];

		if (!s->can)
			return 0;
		fprintf(stderr, "[post] fake %s slot %d (item %u x%u)\n",
			NAMES[what], slot, s->item, s->count);
		memset(s, 0, sizeof(*s));
		return 1;
	}
#if defined(POST)
	{
		uint32_t c = chr(), st;

		if (!c)
			return 0;
		st = rd32(c + RECV_SLOTS + (uint32_t)slot * SLOT + S_STATE);
		if (st != ST_NEW && st != ST_SEEN)
			return 0;
		g.slot = slot;
		g.then = what;
		fprintf(stderr, "[post] %s slot %d\n", NAMES[what], slot);
		if (what == POSTIO_DISPOSE) {
			if (!send(FFXI_MODS_POST_DISPOSE, 2, POSTIO_RECV, slot,
				  0))
				return 0;
			go(WAIT_DISPOSE);
			return 1;
		}
		if (st == ST_NEW) {
			if (!send(FFXI_MODS_POST_PREPARE, 2, POSTIO_RECV, slot,
				  0))
				return 0;
			go(WAIT_PREPARE);
			return 1;
		}
		second_step();
		return g.step != IDLE;
	}
#else
	return 0;
#endif
}
