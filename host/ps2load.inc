/*
 * The PS2 client's way of loading files, to need less memory. Included by
 * ps2limits.inc after heap_spill.inc and resfree.inc.
 *
 * A file is loaded by a task of its own. The task asks for the file's size,
 * takes a buffer and reads into it, then makes the file's resources and drops
 * the buffer. Who wants the file leaves a waiter, a task that calls back once
 * the file is there. Each part has its own variable and is off by default:
 *
 *   FFXI_PS2_READS=n       few read buffers at once, the oldest load first. 1
 *                          is the PS2's rule. n lets n + 1 through at least
 *   FFXI_PS2_READCANCEL=1  no read for characters that are gone
 *   FFXI_PS2_ELEMTYPES=1   small resources in the Elem heap
 *   FFXI_WEATHER_EXTEND=1  a zone's weathers in the Extend heap. On by
 *                          default on the Wii (weather_chunk below)
 *   FFXI_PS2_EVICTALL=1    a resource with no room frees every unused file
 *   FFXI_PS2_UNUSED=1      a file nobody took is freed once nobody waits
 *
 * The guest lock is held in every function here.
 */
#if defined(FFXI_WRAP_LOAD_NEW) && defined(FFXI_WRAP_LOAD_END) &&        \
	defined(FFXI_LOAD_INFLIGHT) && defined(HAVE_RES_WALK) &&         \
	defined(FFXI_HOOK_LOAD_START) && defined(FFXI_HOOK_LOAD_READ) && \
	defined(FFXI_WRAP_RES_ASK) && defined(FFXI_WRAP_RES_WAIT) &&     \
	defined(FFXI_WRAP_RES_SYNC) && defined(FFXI_WRAP_RES_SYNC2) &&   \
	defined(FFXI_WRAP_RES_HOLD) && defined(FFXI_TASKS) &&            \
	defined(FFXI_RES_WAITER_VT) && defined(FFXI_RES_WAITER_CB1) &&   \
	defined(FFXI_RES_WAITER_CB2) && defined(FFXI_RES_WAITER_CB3) &&  \
	defined(FFXI_RES_WAITER_CB4) && defined(FFXI_ACTOR_TABLE)
#define HAVE_LOAD_READS 1
extern GuestFn rt_wrap_load_new, rt_wrap_load_end;
extern const GuestFn rt_orig_load_new, rt_orig_load_end;

/* A task's fields. Those of a load are not aligned. */
enum {
	TASK_NEXT = 0x0c,
	TASK_PAUSED = 0x22, /* 16 bits */
	LOAD_ID = 0x34,
	LOAD_CANCELLED = 0x3c, /* a byte */
	LOAD_FILE = 0x3d, /* the file's handle, which holds 0 until then */
	LOAD_STEP = 0x41, /* 0 not started, 1 asks the size, 2 has a buffer */
	LOAD_SIZE = 0x45, /* the size's record: the bytes are at its +4 */
};

#define LOADS_MAX 1024u
/* What the game lets past the first step at once. */
#define LOADS_STARTED 17u
/* A read this old no longer counts, so a lost one cannot stop the rest. */
#define READ_LOST_MS 10000u

/*
 * Every load task, oldest first. A task past the end of the list counts as
 * the youngest.
 */
static uint32_t *g_load;
static uint32_t g_loads, g_loads_live;

/* The tasks past their first step, oldest first. */
static struct load_flight {
	uint32_t task, ms, bytes;
	uint8_t ready, held; /* waits for a buffer, has one */
	uint8_t unwanted; /* waits, and was for nobody when the frame began */
} g_flight[LOADS_STARTED];
static uint32_t g_flights;
static int g_reads_on, g_cancel_on, g_unused_on;
/* since the last line */
static struct {
	uint32_t held, bytes, waits, cancelled, freed, freed_bytes;
} g_load_n;

static void ask_ended(uint32_t h, uint32_t id);

static uint32_t load_now(void)
{
	return (uint32_t)(rt_monotonic_ns() / 1000000ull);
}

static uint32_t flight_of(uint32_t task)
{
	uint32_t i = 0;

	while (i < g_flights && g_flight[i].task != task)
		++i;
	return i;
}

/* load_new starts the task in ecx: (where its file's handle goes, file). */
static void load_new_ps2(Guest *g)
{
	uint32_t task = g->ecx;

	RT_NEXT(load_new, load_new_ps2, g);
	++g_loads_live;
	if (g_loads < LOADS_MAX)
		g_load[g_loads++] = task;
}

/* load_end is the task's destructor, whatever became of the load. */
static void load_end_ps2(Guest *g)
{
	uint32_t task = g->ecx, i = 0, f = flight_of(task);
	int started = f < g_flights || rd32(task + LOAD_STEP);

	ask_ended(rd32(task + LOAD_FILE), rd32(task + LOAD_ID));
	while (i < g_loads && g_load[i] != task)
		++i;
	if (i < g_loads) {
		--g_loads;
		memmove(g_load + i, g_load + i + 1,
			(g_loads - i) * sizeof(*g_load));
	}
	if (f < g_flights) {
		--g_flights;
		memmove(g_flight + f, g_flight + f + 1,
			(g_flights - f) * sizeof(*g_flight));
	}
	g_loads_live -= g_loads_live != 0;
	RT_NEXT(load_end, load_end_ps2, g);
	/*
	 * The game takes a load off its count even when it never started, as
	 * after a zone change. Its own limit then lets that many more in.
	 */
	if (!started && g_reads_on)
		wr32(FFXI_LOAD_INFLIGHT, rd32(FFXI_LOAD_INFLIGHT) + 1u);
}

extern GuestFn rt_hook_load_start, rt_hook_load_read;
extern GuestFn rt_wrap_res_ask, rt_wrap_res_wait, rt_wrap_res_hold;
extern GuestFn rt_wrap_res_sync, rt_wrap_res_sync2;
extern const GuestFn rt_orig_res_ask, rt_orig_res_wait, rt_orig_res_hold;
extern const GuestFn rt_orig_res_sync, rt_orig_res_sync2;

/*
 * The files asked for and not yet used. Every asker gets the file's handle,
 * even before the file is there. One that leaves a waiter takes its reference
 * when the waiter runs. Any other may keep the bare handle, and so may one
 * that sets it as its model (res_hold). Such a file is marked bare and left to
 * the game.
 */
#define ASKS_MAX 512u
struct load_ask {
	uint32_t h, id;
	uint32_t res; /* the file, 0 while it loads */
	uint32_t frame; /* not looked at before this one */
	uint32_t bare;
};
static struct load_ask *g_ask;
static uint32_t g_asks, g_load_frame;
static uint32_t g_ask_open; /* a handle just given out, no waiter yet */

/* Every waiter has run by then: tasks run once a frame. */
#define UNUSED_FRAMES 3u
#define UNUSED_AGAIN 60u

static uint32_t ask_of(uint32_t h)
{
	uint32_t i = 0;

	while (i < g_asks && g_ask[i].h != h)
		++i;
	return i;
}

static void ask_drop(uint32_t i)
{
	g_ask[i] = g_ask[--g_asks];
}

static void ask_bare(uint32_t h)
{
	uint32_t i = h ? ask_of(h) : g_asks;

	if (i < g_asks)
		g_ask[i].bare = 1;
}

/* The last asker left no waiter. */
static void ask_settle(void)
{
	ask_bare(g_ask_open);
	g_ask_open = 0;
}

/* res_ask: (where the handle goes, file) */
static void res_ask_ps2(Guest *g)
{
	uint32_t out = rt_arg(g, 0), id = rt_arg(g, 1), h, i;

	ask_settle();
	RT_NEXT(res_ask, res_ask_ps2, g);
	h = rd32(out);
	if (!h)
		return;
	i = ask_of(h);
	if (i < g_asks && g_ask[i].id != id) {
		ask_drop(i);
		i = g_asks;
	}
	if (i == g_asks) {
		/* a file already there may have holders from before */
		if (rd32(h) || g_asks == ASKS_MAX)
			return;
		g_ask[g_asks++] = (struct load_ask){ .h = h, .id = id };
	}
	g_ask_open = h;
}

/* res_wait: ecx is where the handle is. */
static void res_wait_ps2(Guest *g)
{
	if (g_ask_open && rd32(g->ecx) == g_ask_open)
		g_ask_open = 0;
	RT_NEXT(res_wait, res_wait_ps2, g);
}

/* res_sync, res_sync2: (where the handle goes, file), loaded at once */
static void res_sync_ps2(Guest *g)
{
	uint32_t out = rt_arg(g, 0);

	RT_NEXT(res_sync, res_sync_ps2, g);
	ask_bare(rd32(out));
}

static void res_sync2_ps2(Guest *g)
{
	uint32_t out = rt_arg(g, 0);

	RT_NEXT(res_sync2, res_sync2_ps2, g);
	ask_bare(rd32(out));
}

/* res_hold: (handle), kept by the character in ecx with no reference */
static void res_hold_ps2(Guest *g)
{
	ask_bare(rt_arg(g, 0));
	RT_NEXT(res_hold, res_hold_ps2, g);
}

/* The load of file id ended. Its handle names the file, or nothing. */
static void ask_ended(uint32_t h, uint32_t id)
{
	uint32_t i = h && g_ask ? ask_of(h) : g_asks, res;

	if (i == g_asks)
		return;
	res = rd32(h);
	if (g_ask[i].id != id || !res_ok(res) || rd32(res + 0x14u) != h ||
	    rd32(res + 0x28u) != h || rd32(res + 0x34u) != id) {
		ask_drop(i);
		return;
	}
	g_ask[i].res = res;
	g_ask[i].frame = g_load_frame + UNUSED_FRAMES;
}

/*
 * Whether a waiter's character is gone. Its record has a weak reference at
 * +4: +4 the character's place in the table, +8 a serial number. The four
 * callbacks known here do nothing for one that is gone. Any other waiter
 * counts as alive.
 */
static int waiter_gone(uint32_t waiter)
{
	uint32_t cb = rd32(waiter + 0x38u), ref = rd32(waiter + 0x3cu) + 4u;
	uint32_t at, e;

	if (ref == 4u ||
	    (cb != FFXI_RES_WAITER_CB1 && cb != FFXI_RES_WAITER_CB2 &&
	     cb != FFXI_RES_WAITER_CB3 && cb != FFXI_RES_WAITER_CB4))
		return 0;
	at = rd32(ref + 4u);
	if (at >= 0x900u)
		return 0;
	e = rd32(FFXI_ACTOR_TABLE + 4u * at);
	return !e || !(rd32(e + 0x120u) & 0x200u) ||
	       rd32(e + 0x78u) != rd32(ref + 8u) || !rd32(e + 0xa0u);
}

/* The first waiter from task t on, 0 when there is none. */
static uint32_t waiter_from(uint32_t t)
{
	while (t && rd32(t) != FFXI_RES_WAITER_VT)
		t = rd32(t + TASK_NEXT);
	return t;
}

static uint32_t waiter_first(void)
{
	uint32_t all = rd32(FFXI_TASKS);

	return all ? waiter_from(rd32(all + 0xd50u)) : 0;
}

/* The waiters for handle h, and in *gone those whose character is gone. */
static uint32_t waiters_of(uint32_t h, uint32_t *gone)
{
	uint32_t n = 0;

	*gone = 0;
	for (uint32_t t = waiter_first(); t;
	     t = waiter_from(rd32(t + TASK_NEXT))) {
		if (rd32(t + 0x34u) != h)
			continue;
		++n;
		*gone += (uint32_t)waiter_gone(t);
	}
	return n;
}

/* Whether all who want task's file left waiters, so they can be counted. */
static int load_counted(uint32_t task)
{
	uint32_t h = rd32(task + LOAD_FILE), i = h ? ask_of(h) : g_asks;

	return i < g_asks && !g_ask[i].bare && g_ask_open != h &&
	       g_ask[i].id == rd32(task + LOAD_ID);
}

/*
 * The PS2 drops a read when only the load itself still refers to the file.
 * Here every waiter's character must be gone. A load that something else
 * started has no entry and is always read.
 */
static int load_unwanted(uint32_t task)
{
	uint32_t n, gone;

	if (!load_counted(task))
		return 0;
	n = waiters_of(rd32(task + LOAD_FILE), &gone);
	return n && n == gone;
}

/*
 * Marks the loads that wait for a buffer and are for nobody. They end at their
 * next turn, and until then they take no place from the others. One walk does
 * for all of them.
 */
static void loads_unwanted(void)
{
	uint32_t want[LOADS_STARTED] = { 0 }, any = 0, i;

	for (i = 0; i < g_flights; ++i) {
		g_flight[i].unwanted = 0;
		any |= g_flight[i].ready && !g_flight[i].held;
	}
	if (!g_cancel_on || !any)
		return;
	for (uint32_t t = waiter_first(); t;
	     t = waiter_from(rd32(t + TASK_NEXT))) {
		uint32_t h = rd32(t + 0x34u), gone = 0;

		for (i = 0; i < g_flights; ++i) {
			if (rd32(g_flight[i].task + LOAD_FILE) != h)
				continue;
			gone = gone ? gone : 1u + (uint32_t)waiter_gone(t);
			want[i] |= gone;
		}
	}
	for (i = 0; i < g_flights; ++i)
		g_flight[i].unwanted = g_flight[i].ready && want[i] == 2u &&
				       load_counted(g_flight[i].task);
}

static int load_live_step(uint32_t task, uint32_t step)
{
	return rd32(task + LOAD_STEP) == step && !rd16(task + TASK_PAUSED) &&
	       !rd8(task + LOAD_CANCELLED);
}

/*
 * load_start: a task (esi) is about to ask for its size. eax is the game's
 * count, over 16 to wait. The game runs the youngest task first, so in a
 * long queue old loads would starve. The free places go to the oldest.
 */
static void load_start_ps2(Guest *g)
{
	uint32_t task = g->esi, before = g_flights, at = 0;

	if ((int32_t)g->eax >= (int32_t)LOADS_STARTED)
		return;
	for (uint32_t i = 0; before < LOADS_STARTED && i < g_loads; ++i) {
		if (g_load[i] == task)
			break;
		before += (uint32_t)load_live_step(g_load[i], 0);
		at += flight_of(g_load[i]) < g_flights;
	}
	if (before >= LOADS_STARTED) {
		g->eax = LOADS_STARTED;
		return;
	}
	memmove(g_flight + at + 1, g_flight + at,
		(g_flights - at) * sizeof(*g_flight));
	g_flight[at] = (struct load_flight){ .task = task };
	++g_flights;
}

/*
 * How many buffers there may be already for one more: 1 for every 16 loads
 * and 1, up to 16. Only 1 while the Data heap has no big free block, the PS2's
 * mem_alert. Never less than FFXI_PS2_READS.
 */
static uint32_t read_limit(void)
{
	uint32_t n = g_loads_live / 16u + 1u;

	if (!data_big_free(load_now()))
		n = 1;
	if (n < (uint32_t)g_reads_on)
		n = (uint32_t)g_reads_on;
	return n < 16u ? n : 16u;
}

/*
 * Whether task i may have a buffer, now that it knows its size. Older tasks
 * that wait too go first. They all run every frame, so the oldest always has
 * its turn, and with one buffer or none there is no limit to ask. Loads that
 * are paused, cancelled or lost do not count.
 */
static int read_turn(uint32_t i, uint32_t now)
{
	uint32_t before = 0;

	for (uint32_t k = 0; k < g_flights; ++k) {
		const struct load_flight *f = &g_flight[k];

		if (f->held)
			before += now - f->ms < READ_LOST_MS &&
				  load_live_step(f->task, 2);
		else if (k < i && f->ready && !f->unwanted)
			before += (uint32_t)load_live_step(f->task, 1);
	}
	return before <= 1 || before <= read_limit();
}

/* load_read: al is 0 once a task (esi) knows its size. 1 makes it wait. */
static void load_read_ps2(Guest *g)
{
	uint32_t task = g->esi, i = flight_of(task), held = 0, bytes = 0;
	uint32_t now = load_now();
	int turn;

	if (g->eax & 0xffu || rd8(task + LOAD_CANCELLED))
		return;
	turn = i == g_flights || read_turn(i, now);
	/*
	 * The game tests the cancelled byte next, so the task ends at once.
	 * Nobody can ask for the file in between.
	 */
	if (g_cancel_on &&
	    (turn || !g_flight[i].ready || g_flight[i].unwanted) &&
	    load_unwanted(task)) {
		wr8(task + LOAD_CANCELLED, 1);
		g_load_n.cancelled++;
		return;
	}
	if (!turn) {
		g_flight[i].ready = 1;
		g_load_n.waits++;
		g->eax |= 1u;
	}
	if (!turn || i == g_flights)
		return;
	g_flight[i].held = 1;
	g_flight[i].ms = now;
	g_flight[i].bytes = rd32(rd32(task + LOAD_SIZE) + 4u);
	for (i = 0; i < g_flights; ++i) {
		held += g_flight[i].held;
		bytes += g_flight[i].held ? g_flight[i].bytes : 0;
	}
	if (held > g_load_n.held)
		g_load_n.held = held;
	if (bytes > g_load_n.bytes)
		g_load_n.bytes = bytes;
}

/* All of a file's resources: each names the next by its handle. */
static uint32_t file_bytes(uint32_t res)
{
	uint32_t bytes = 0, link;

	for (uint32_t n = 0; res_ok(res) && n < 65536u; ++n) {
		bytes += res_block_size(res);
		link = rd32(res + 8u);
		res = link ? rd32(link) : 0;
	}
	return bytes;
}

/*
 * FFXI_PS2_UNUSED. A file's count starts at 0x8000: bit 15 says nobody has
 * used it yet, and goes with the last reference. The game never frees such a
 * file until the zone changes. When the character that asked is gone, or
 * wants another file by now, that is a leak. The PS2's load gives up its own
 * reference when it ends, so there the file goes at once.
 *
 * Here it goes when its askers all left waiters, no waiter is left and no
 * reference was ever taken. The game's own destroy looks at the count again.
 */
static int ask_unused(struct load_ask *a)
{
	uint32_t gone, size;

	if (rd32(a->h) != a->res || rd32(a->res + 0x28u) != a->h ||
	    rd32(a->res + 0x34u) != a->id || rd16(a->res + 0x18u) != 0x8000u ||
	    rd8(a->res + 0x1au) & 4u)
		return 1; /* gone already, or used */
	a->frame = g_load_frame + UNUSED_AGAIN;
	if (a->bare || waiters_of(a->h, &gone))
		return 0;
	size = file_bytes(a->res);
	guest_thiscall(FFXI_RES_DESTROY, rd32(FFXI_RES_POOL), 1,
		       (uint32_t[]){ a->h });
	g_load_n.freed++;
	g_load_n.freed_bytes += size;
	return 1;
}

static void load_reads_frame(void)
{
	if (!g_ask)
		return;
	++g_load_frame;
	ask_settle();
	loads_unwanted();
	for (uint32_t i = 0; i < g_asks;) {
		struct load_ask *a = &g_ask[i];

		if (!a->res || (int32_t)(g_load_frame - a->frame) < 0) {
			++i;
			continue;
		}
		/* without the variable the entry has done its work */
		if (!g_unused_on || ask_unused(a))
			ask_drop(i);
		else
			++i;
	}
}

static void load_reads_setup(int reads, int cancel, int unused)
{
	if (!reads && !cancel && !unused)
		return;
	g_load = calloc(LOADS_MAX, sizeof(*g_load));
	g_ask = calloc(ASKS_MAX, sizeof(*g_ask));
	if (!g_load || !g_ask) {
		fprintf(stderr, "[ps2load] no memory for the loads: off\n");
		free(g_load);
		free(g_ask);
		g_ask = NULL;
		return;
	}
	g_reads_on = reads;
	g_cancel_on = cancel;
	g_unused_on = unused;
	RT_WRAP(load_new, RT_ORDER_NORMAL, load_new_ps2);
	RT_WRAP(load_end, RT_ORDER_NORMAL, load_end_ps2);
	RT_WRAP(res_ask, RT_ORDER_NORMAL, res_ask_ps2);
	RT_WRAP(res_wait, RT_ORDER_NORMAL, res_wait_ps2);
	RT_WRAP(res_sync, RT_ORDER_NORMAL, res_sync_ps2);
	RT_WRAP(res_sync2, RT_ORDER_NORMAL, res_sync2_ps2);
	RT_WRAP(res_hold, RT_ORDER_NORMAL, res_hold_ps2);
	if (reads)
		RT_HOOK(load_start, RT_ORDER_NORMAL, load_start_ps2);
	if (reads || cancel)
		RT_HOOK(load_read, RT_ORDER_NORMAL, load_read_ps2);
}
#else
static void load_reads_frame(void)
{
}

static void load_reads_setup(int reads, int cancel, int unused)
{
	if (reads || cancel || unused)
		fprintf(stderr,
			"[ps2load] build %s has no hooks for it: FFXI_PS2_READS, _READCANCEL and _UNUSED do nothing\n",
			FFXI_BUILD);
}
#endif

#if defined(HAVE_HEAP_LIVE) && defined(FFXI_HOOK_RES_ROOM) &&          \
	defined(FFXI_WRAP_MCB_MAKE) && defined(FFXI_WRAP_RES_EVICT) && \
	defined(FFXI_RES_MAKE) && defined(FFXI_RES_TEXINFO_RET) &&     \
	defined(FFXI_RES_CLONE_RET)
#define HAVE_LOAD_HEAPS 1
extern GuestFn rt_hook_res_room, rt_wrap_mcb_make, rt_wrap_res_evict;
extern const GuestFn rt_orig_mcb_make, rt_orig_res_evict;
static int g_elem_on, g_evict_on;
static uint32_t g_elem_keep;
static uint32_t g_elem_n, g_elem_bytes, g_evicts; /* since the last line */

/* Past a chunk's own bytes: its class's fields and the block's header. */
#define CHUNK_MORE 0x150u
#define ELEM_CHUNK_MAX (128u << 10)
/* The part of FFXI_RES_MAKE that calls the allocator. */
#define RES_MAKE_BYTES 0x5f0u

/* What the chunk being made needs: the Elem heap, room in the Data heap. */
static RT_TLS int t_chunk_elem, t_chunk_full;

/*
 * A zone's file has every weather the zone can have, 0.7 to 1.5 MB, in a
 * folder named weat. The PS2 loads the one that is wanted from a file of its
 * own. Here they come with the zone and one or two are used. So they go to the
 * Extend heap, most of whose 16 MB is idle, and leave the Data heap's room to
 * what comes and goes.
 *
 * A file's chunks are made one after another. next is where the following one
 * starts, so another file's chunk ends the folder.
 */
#include "weatfolder.h"
static int g_weather_on;
static RT_TLS struct WeatFolder t_weather;
static RT_TLS int t_chunk_extend;
static uint32_t g_weather_n, g_weather_bytes; /* since the last line */

/*
 * The PS2 keeps five types in the Data heap: textures, map meshes, skeletons,
 * models and motions. These are this client's: Bmp2, Mzb, D3s, Sk2, Os2, Mo2,
 * Mmb and Bp. The map's Mzb is up to 7 MB here.
 */
static int res_type_bulk(uint32_t type)
{
	return type == 0x1bu || type == 0x1cu || type == 0x20u ||
	       type == 0x29u || type == 0x2au || type == 0x2bu ||
	       type == 0x2eu || type == 0x5du;
}

/*
 * The effects live in the Elem heap too, and FFXI_PS2_FXBUDGET holds them
 * back once it is full. So part of it stays theirs.
 */
static int elem_has_room(uint32_t bytes)
{
	uint32_t size = rd32(FFXI_HEAP_RANGES + 8u * HEAP_ELEM + 4u) -
			rd32(FFXI_HEAP_RANGES + 8u * HEAP_ELEM);

	return bytes <= ELEM_CHUNK_MAX + CHUNK_MORE &&
	       (uint64_t)g_live[HEAP_ELEM].bytes + bytes + g_elem_keep <= size;
}

/*
 * res_room: in the loop that makes a chunk (ebp) a resource, before each try.
 * eax is the largest free Data block and edi the chunk's bytes.
 */
static void res_room_ps2(Guest *g)
{
	uint32_t bytes = g->edi + CHUNK_MORE;

	t_chunk_extend = g_weather_on &&
			 weat_folder(&t_weather, g->ebp, rd32(g->ebp),
				     rd32(g->ebp + 4u));
	t_chunk_elem = g_elem_on && !t_chunk_extend && elem_has_room(bytes) &&
		       !res_type_bulk(rd32(g->ebp + 4u) & 0x7fu);
	t_chunk_full = g_evict_on && !t_chunk_elem && !t_chunk_extend &&
		       (int32_t)g->eax < (int32_t)bytes;
}

/*
 * mcb_make: (bytes, heap kind). Kind 2 is the Elem heap. The game falls back
 * to the Data heap by itself when that has no block. A generator's clones and
 * the stubs that name a texture are small, and in the PS2's Elem heap too.
 */
static void mcb_make_ps2(Guest *g)
{
	uint32_t from = rd32(g->esp) - RD, bytes = rt_arg(g, 0);
	int elem = 0;

	t_extend_first = 0;
	if (from - FFXI_RES_MAKE < RES_MAKE_BYTES) {
		elem = t_chunk_elem;
		t_chunk_elem = 0;
		if (t_chunk_extend && rt_arg(g, 1) == 1u) {
			t_chunk_extend = 0;
			t_extend_first = 1;
			g_weather_n++;
			g_weather_bytes += bytes;
		}
	} else if (from == FFXI_RES_TEXINFO_RET || from == FFXI_RES_CLONE_RET) {
		elem = g_elem_on && elem_has_room(bytes);
	}
	if (elem && rt_arg(g, 1) == 1u) {
		wr32(g->esp + 8u, 2u);
		g_elem_n++;
		g_elem_bytes += bytes;
	}
	RT_NEXT(mcb_make, mcb_make_ps2, g);
	t_extend_first = 0;
}

/*
 * res_evict frees one file nothing refers to, and returns 0 when there is
 * none. The game asks four times a try. When there is no room at all, the
 * PS2 frees every such file (CleanUp).
 */
static void res_evict_ps2(Guest *g)
{
	uint32_t pool = g->ecx, esp = g->esp, from = rd32(esp), n = 0;
	int all = t_chunk_full;

	t_chunk_full = 0;
	RT_NEXT(res_evict, res_evict_ps2, g);
	while (all && g->eax & 0xffu && ++n < 4096u) {
		g->ecx = pool;
		g->esp = esp;
		wr32(esp, from);
		RT_NEXT(res_evict, res_evict_ps2, g);
	}
	g_evicts += n;
}

static void load_heaps_setup(int elem, int evict, int weather)
{
	const char *keep = getenv("FFXI_PS2_ELEM_KEEP_KB");

	if ((elem || weather) && !rt_wrap_mcb_lower) {
		fprintf(stderr,
			"[ps2load] FFXI_PS2_ELEMTYPES and FFXI_WEATHER_EXTEND need the heaps' counts: off with FFXI_HEAP_SPILL=0\n");
		elem = 0;
		weather = 0;
	}
	if (!elem && !evict && !weather)
		return;
	g_elem_on = elem;
	g_weather_on = weather;
	g_evict_on = evict;
	g_elem_keep = (keep && *keep ? (uint32_t)atoi(keep) : 3072u) << 10;
	RT_HOOK(res_room, RT_ORDER_NORMAL, res_room_ps2);
	if (elem || weather)
		RT_WRAP(mcb_make, RT_ORDER_NORMAL, mcb_make_ps2);
	if (evict)
		RT_WRAP(res_evict, RT_ORDER_NORMAL, res_evict_ps2);
}
#else
static void load_heaps_setup(int elem, int evict, int weather)
{
	if (elem || evict || weather)
		fprintf(stderr,
			"[ps2load] build %s has no hooks for it: FFXI_PS2_ELEMTYPES, _EVICTALL and FFXI_WEATHER_EXTEND do nothing\n",
			FFXI_BUILD);
}
#endif

static int ps2load_env(const char *name)
{
	const char *e = getenv(name);

	return e && atoi(e) > 0 ? atoi(e) : 0;
}

static int g_ps2load_any;

/* Whether the ps2_frame hook has to call ps2load_frame. */
static int ps2load_wanted(void)
{
	return g_ps2load_any;
}

static void ps2load_setup(void)
{
	int reads = ps2load_env("FFXI_PS2_READS");
	int cancel = ps2load_env("FFXI_PS2_READCANCEL");
	int elem = ps2load_env("FFXI_PS2_ELEMTYPES");
	int evict = ps2load_env("FFXI_PS2_EVICTALL");
	int unused = ps2load_env("FFXI_PS2_UNUSED");
#if defined(FFXI_WII)
	int weather = !getenv("FFXI_WEATHER_EXTEND") ||
		      ps2load_env("FFXI_WEATHER_EXTEND");
#else
	int weather = ps2load_env("FFXI_WEATHER_EXTEND");
#endif

	load_reads_setup(reads, cancel, unused);
	load_heaps_setup(elem, evict, weather);
	g_ps2load_any = reads || cancel || elem || evict || unused || weather;
	if (g_ps2load_any)
		fprintf(stderr,
			"[ps2load] as on the PS2: few read buffers %s (%d), reads nobody wants dropped %s, small types in Elem %s, every unused file freed for room %s, files nobody took freed %s; the zone's weathers in Extend %s\n",
			reads ? "on" : "off", reads, cancel ? "on" : "off",
			elem ? "on" : "off", evict ? "on" : "off",
			unused ? "on" : "off", weather ? "on" : "off");
}

static void ps2load_log(void)
{
	static uint32_t last;
	uint32_t now = (uint32_t)(rt_monotonic_ns() / 1000000ull);

	if (!g_ps2load_any || now - last < 30000u)
		return;
	last = now;
#ifdef HAVE_LOAD_READS
	if (g_ask) {
		fprintf(stderr,
			"[ps2load] loads %u; buffers at most %u, %u KB, waits %u; reads dropped %u; files nobody took %u freed, %u KB, %u watched\n",
			g_loads_live, g_load_n.held, g_load_n.bytes >> 10,
			g_load_n.waits, g_load_n.cancelled, g_load_n.freed,
			g_load_n.freed_bytes >> 10, g_asks);
		memset(&g_load_n, 0, sizeof(g_load_n));
	}
#endif
#ifdef HAVE_LOAD_HEAPS
	if (g_weather_n) {
		fprintf(stderr, "[ps2load] weather made in Extend %u, %u KB\n",
			g_weather_n, g_weather_bytes >> 10);
		g_weather_n = 0;
		g_weather_bytes = 0;
	}
	if (g_elem_on || g_evict_on) {
		fprintf(stderr,
			"[ps2load] made in Elem %u, %u KB; files freed for room past the game's %u\n",
			g_elem_n, g_elem_bytes >> 10, g_evicts);
		g_elem_n = 0;
		g_elem_bytes = 0;
		g_evicts = 0;
	}
#endif
}

/* Each frame, from the ps2_frame hook. */
static void ps2load_frame(void)
{
	load_reads_frame();
	ps2load_log();
}
