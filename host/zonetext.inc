/*
 * A zone's dialogue, read a message at a time. Included by ps2limits.inc.
 *
 * At each zone-in the game reads the zone's whole dialogue file into one
 * block, 1 to 1.9 MB, and turns over a bit in every byte. The PS2's files were
 * 20 to 220 KB. On the Wii that is about a second of reading, and pages that
 * can only leave memory through the swap file.
 *
 * Every message is asked for by number through one function (zone_text_get),
 * and its callers copy it. So the game gets a small block here, with the
 * file's index and room for the last messages, and each message is read when
 * it is first asked for. A file that is not laid out as expected is read whole
 * by the game.
 *
 * FFXI_ZONE_TEXT=0 turns it off. It is on by default on the Wii. 2 also has
 * the game read each file whole, and compares 400 messages.
 */
#include "zonetext.h"

#if defined(FFXI_WRAP_ZONE_TEXT_LOAD) && defined(FFXI_WRAP_ZONE_TEXT_GET) && \
	defined(FFXI_ZONE_TEXT_AT) && defined(FFXI_ZONE_TEXT_FILE) &&        \
	defined(FFXI_ZONE_TEXT_BASE) && defined(FFXI_FILE_MANAGER) &&        \
	defined(FFXI_FILE_SIZE) && defined(FFXI_FILE_READ_NOW) &&            \
	defined(FFXI_GAME_NEW) && defined(FFXI_GAME_FREE)
extern GuestFn rt_wrap_zone_text_load, rt_wrap_zone_text_get;
extern const GuestFn rt_orig_zone_text_load, rt_orig_zone_text_get;

static int g_zt_check;
static struct {
	uint32_t block, file, size, count;
	uint32_t reads, again, failed;
	uint32_t slowest_ms, all_ms;
	struct ZtKept kept;
} g_zt;

/* bytes of the file at offset into guest memory at to. Returns 1 if all. */
static int zone_text_read(uint32_t file, uint32_t to, uint32_t bytes,
			  uint32_t offset)
{
	uint32_t a[4] = { file, to, bytes, offset };

	return guest_thiscall(FFXI_FILE_READ_NOW + RD,
			      rd32(FFXI_FILE_MANAGER + RD), 4, a) == bytes;
}

/* The file of a zone, as the game works it out: (zone, its other number). */
static uint32_t zone_text_file(uint32_t zone, uint32_t other)
{
	uint32_t kind = 0x69, less = 0;

	if (other >= 1000 && other <= 0x513) {
		kind = 0x6b;
		zone = other;
		less = 1000;
	} else if (zone >= 0x100) {
		kind = 0x6c;
		less = 0x100;
	}
	return guest_call(FFXI_ZONE_TEXT_BASE + RD, 1, &kind) + zone - less;
}

static uint32_t zone_text_open(uint32_t file)
{
	uint32_t size, block, have, index, want = ZT_BLOCK;

	size = guest_thiscall(FFXI_FILE_SIZE + RD, rd32(FFXI_FILE_MANAGER + RD),
			      1, &file);
	if (size == UINT32_MAX || size <= 2 * ZT_BLOCK)
		return 0;
	block = guest_call(FFXI_GAME_NEW + RD, 1, &want);
	if (!block)
		return 0;
	have = ZT_INDEX_MAX;
	index = zone_text_read(file, block, have, 0) ?
			zt_index(GUEST_PTR(block), have, size) :
			0;
	if (!index) {
		guest_call(FFXI_GAME_FREE + RD, 1, &block);
		return 0;
	}
	g_zt.block = block;
	g_zt.file = file;
	g_zt.size = size;
	g_zt.count = index / 4;
	zt_kept_init(&g_zt.kept, (4 + index + 15) & ~15u, ZT_BLOCK);
	return block;
}

static uint32_t zone_text_message(uint32_t n);

/* whole is the file as the game reads it. */
static void zone_text_compare(uint32_t whole)
{
	uint32_t different = 0, n, x = 1;

	for (int i = 0; whole && i < 400; i++) {
		uint32_t from, to, at;

		x = x * 1103515245u + 12345u;
		n = i < 50   ? (uint32_t)i % g_zt.count :
		    i == 399 ? g_zt.count - 1 :
			       (x >> 8) % g_zt.count;
		from = rd32(whole + 4 + 4 * n);
		to = n + 1 < g_zt.count ? rd32(whole + 8 + 4 * n) :
					  g_zt.size - 4;
		at = zone_text_message(n);
		different += from != rd32(g_zt.block + 4 + 4 * n) ||
			     memcmp(GUEST_PTR(at), GUEST_PTR(whole + 4 + from),
				    to - from) != 0;
	}
	fprintf(stderr,
		"[text] check: 400 messages, %u different, %u ms to read (%u at most)\n",
		whole ? different : 400u, g_zt.all_ms, g_zt.slowest_ms);
}

/* zone_text_load: (zone, its other number), the block or 0 */
static void zone_text_load_part(Guest *g)
{
	uint32_t file =
		zone_text_file(rt_arg(g, 0) & 0xffffu, rt_arg(g, 1) & 0xffffu);
	uint32_t block;

	if (g_zt.block && g_zt.reads)
		fprintf(stderr,
			"[text] the last zone: %u messages read in %u ms (%u at most), %u asked for again, %u not read\n",
			g_zt.reads, g_zt.all_ms, g_zt.slowest_ms, g_zt.again,
			g_zt.failed);
	memset(&g_zt, 0, sizeof(g_zt));
	block = zone_text_open(file);
	if (!block) {
		RT_NEXT(zone_text_load, zone_text_load_part, g);
		return;
	}
	fprintf(stderr,
		"[text] file %u: %u messages, %u KB, read as they are asked for; %u KB kept\n",
		file, g_zt.count, g_zt.size >> 10, ZT_BLOCK >> 10);
	if (g_zt_check) {
		uint32_t esp = g->esp, whole;

		rt_orig_zone_text_load(g);
		whole = g->eax;
		g->esp = esp;
		zone_text_compare(whole);
		guest_call(FFXI_GAME_FREE + RD, 1, &whole);
	}
	wr32(FFXI_ZONE_TEXT_FILE + RD, file);
	rt_return(g, block, 0);
}

/* Reads message n into the block. Returns where it is. */
static uint32_t zone_text_message(uint32_t n)
{
	uint32_t at = zt_kept_find(&g_zt.kept, n), from, to, bytes, ms;
	uint64_t t;
	uint8_t *p;

	if (at) {
		g_zt.again++;
		return g_zt.block + at;
	}
	from = rd32(g_zt.block + 4 + 4 * n);
	to = n + 1 < g_zt.count ? rd32(g_zt.block + 8 + 4 * n) : g_zt.size - 4;
	bytes = to - from;
	at = zt_kept_make(&g_zt.kept, n, bytes);
	p = GUEST_PTR(g_zt.block + at);
	t = rt_monotonic_ns();
	if (!zone_text_read(g_zt.file, g_zt.block + at, bytes, 4 + from)) {
		/* An empty message, and the next one to ask reads it again. */
		g_zt.failed++;
		zt_kept_drop(&g_zt.kept, n);
		bytes = 0;
	}
	for (uint32_t i = 0; i < bytes; i++)
		p[i] ^= 0x80;
	memset(p + bytes, 0, ZT_AFTER);
	ms = (uint32_t)((rt_monotonic_ns() - t) / 1000000ull);
	g_zt.reads++;
	g_zt.all_ms += ms;
	if (ms > g_zt.slowest_ms)
		g_zt.slowest_ms = ms;
	return g_zt.block + at;
}

/* zone_text_get: (block, message), its text or 0 */
static void zone_text_get_part(Guest *g)
{
	uint32_t block = rt_arg(g, 0), n = rt_arg(g, 1);

	if (!block || block != g_zt.block ||
	    rd32(FFXI_ZONE_TEXT_AT + RD) != block) {
		RT_NEXT(zone_text_get, zone_text_get_part, g);
		return;
	}
	rt_return(g, n < g_zt.count ? zone_text_message(n) : 0, 0);
}

static void zone_text_setup(void)
{
	const char *e = getenv("FFXI_ZONE_TEXT");
#if defined(FFXI_WII)
	int on = !e || !*e ? 1 : atoi(e);
#else
	int on = e ? atoi(e) : 0;
#endif

	if (on <= 0)
		return;
	g_zt_check = on == 2;
	RT_WRAP(zone_text_load, RT_ORDER_NORMAL, zone_text_load_part);
	RT_WRAP(zone_text_get, RT_ORDER_NORMAL, zone_text_get_part);
	fprintf(stderr,
		"[text] a zone's dialogue is read a message at a time (FFXI_ZONE_TEXT=0 off)\n");
}
#else
static void zone_text_setup(void)
{
	if (getenv("FFXI_ZONE_TEXT"))
		fprintf(stderr,
			"[text] build %s has no hooks for it: FFXI_ZONE_TEXT does nothing\n",
			FFXI_BUILD);
}
#endif
