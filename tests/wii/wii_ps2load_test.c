/*
 * host/ps2load.inc with the game's own load tasks, waiters, chunk maker,
 * evictor and heaps: tools/build_wii.py ps2load-test, on the host and (--be)
 * on big-endian PowerPC. The translated functions are copied from
 * generated/wii-all into the test's folder and never into the repository.
 *
 * A made-up town runs once for each set of variables, each in a process of its
 * own. Characters come and go, some before their files are there, and the zone
 * changes twice. The disc is the test's: one job at a time, in order. The
 * script depends on the frame alone, so every run asks for the same files.
 *
 *   wii_ps2load_test <FFXiMain.unpacked.dll>
 *
 * With files of the game's after it, it times a zone-in that loads them
 * instead, for each read limit.
 *
 * Checked in every run: each file a character still wants arrives, no load is
 * left at the end, bare handles stay good, and after the last zone change the
 * heaps are empty. With the read limit, each buffer is checked against the
 * PS2's rule by the test's own count.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "build.h"
#include "funcs.h"
#include "gthread.h"
#include "guest.h"
#include "plat.h"
#include "runtime.h"
#include "wii_ps2load_test.h"

#define CHECK(c)                                                        \
	do {                                                            \
		if (!(c)) {                                             \
			fprintf(stderr, "%s:%d: FAILED %s\n", __FILE__, \
				__LINE__, #c);                          \
			exit(1);                                        \
		}                                                       \
	} while (0)

/* mcbfast.inc's index of the free blocks, which is off here. */
static uint32_t mcbfast_free_over(uint32_t head, uint32_t bytes, int *known)
{
	(void)head;
	(void)bytes;
	*known = 0;
	return 0;
}

#define HAVE_HEAP_LOG 1
#include "heap_spill.inc"

/* As in ps2limits.inc. */
#define HAVE_RES_WALK 1
static int res_ok(uint32_t a)
{
	return a >= 0x01000000u && a < 0xF0000000u && !(a & 3u);
}

static uint32_t res_block_size(uint32_t res)
{
	return rd32(res - 0x18u) - res;
}

#include "resfree.inc"
#include "ps2load.inc"

#if !defined(HAVE_LOAD_READS) || !defined(HAVE_LOAD_HEAPS) || \
	!defined(HAVE_RESFREE)
#error "the build has none of ps2load.inc's hooks and wraps"
#endif

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;

enum {
	MEM = 0x10c00000u, /* the image ends below; mostly untouched */
	STACK = 0x00100000u,
	SCRATCH = 0x00110000u,
	POOL = 0x01000000u, /* the handle pool */
	TASKS = 0x01050000u, /* the task list */
	ENTITY = 0x01060000u, /* 0x200 bytes a character */
	ACTOR = 0x01080000u, /* 0x1000 bytes a character */
	HEAPS = 0x01400000u,
	RAW = 0x06000000u, /* the game's malloc */
	RAW_END = 0x0e000000u,
	ACTOR_VT = 0x1032ccb0u,
	LOAD_VT = 0x1032a908u,
	DATA_MB = 28,
	ACTORS = 64,
	SLOTS = 9, /* files a character wears */
	FILES = 900,
	OWN_IDS = 64, /* the last ids: nobody shares these */
	FRAMES = 5000,
	QUIET = 1500, /* nothing new is asked for at the end */
	ZONE1 = 1010, /* the frames of the zone changes */
	ZONE2 = 2020,
	SETTLE = 60, /* frames with no new files after one */
	JOBS = 512,
	BARES = 32,
};

static Guest g_guest;
static uint64_t g_ms = 1000;
static uint32_t g_frame_ms; /* 0: 40 to 90, as it comes */
static uint32_t g_frame, g_none, g_errors;

void rt_safepoint(void)
{
}
void rt_log(const char *fmt, ...)
{
	(void)fmt;
}
void rt_fatal(Guest *g, uint32_t a, const char *t)
{
	fprintf(stderr, "%s %08x %s, ecx %08x, called from", __func__, a, t,
		g->ecx);
	for (uint32_t i = 0, sp = g->esp; i < 200; ++i, sp += 4) {
		uint32_t v = rd32(sp);

		if (v == 0xdeadbeefu)
			break;
		if (v - 0x10001000u < 0x320000u)
			fprintf(stderr, " %08x", v);
	}
	fputc('\n', stderr);
	exit(2);
}
uint64_t rt_monotonic_ns(void)
{
	return g_ms * 1000000ull;
}

static uint32_t rn(uint32_t n)
{
	static uint32_t s = 12345;

	s = s * 1664525u + 1013904223u;
	return (uint32_t)(((uint64_t)(s >> 4) * n) >> 28);
}

/* Calls a translated function; the saved registers and esp must come back. */
static uint32_t call(GuestFn fn, uint32_t ecx, uint32_t pops, uint32_t n, ...)
{
	Guest *g = &g_guest;
	uint32_t esp = g->esp, ebx = g->ebx, esi = g->esi, edi = g->edi;
	uint32_t ebp = g->ebp;
	va_list ap;

	g->esp -= 4u * n + 4u;
	wr32(g->esp, 0xdeadbeefu);
	va_start(ap, n);
	for (uint32_t i = 0; i < n; ++i)
		wr32(g->esp + 4u + 4u * i, va_arg(ap, uint32_t));
	va_end(ap);
	g->ecx = ecx;
	fn(g);
	CHECK(g->esp == esp - 4u * n + 4u * pops);
	CHECK(g->ebx == ebx && g->esi == esi && g->edi == edi && g->ebp == ebp);
	g->esp = esp;
	return g->eax;
}

/* heap_spill asks another heap through the makers' wraps. */
uint32_t guest_call(uint32_t fn, unsigned int n, const uint32_t *a)
{
	CHECK(n == 4);
	return call(fn == FFXI_WRAP_MCB_UPPER ? f_10028660 : f_10028740, 0, 0,
		    4, a[0], a[1], a[2], a[3]);
}

uint32_t guest_thiscall(uint32_t fn, uint32_t self, unsigned int n,
			const uint32_t *a)
{
	CHECK(fn == FFXI_RES_DESTROY && n == 1);
	return call(f_10073930, self, 1, 1, a[0]);
}

/* The game's malloc: first fit, blocks in address order. */
static struct raw {
	uint32_t at, size, used, read;
} g_raw[8192];
static uint32_t g_raws, g_raw_live;
/* read buffers: now, and the most at once */
static uint32_t g_reads, g_read_bytes, g_reads_most, g_read_bytes_most;

static uint32_t raw_make(uint32_t size, int read)
{
	uint32_t need = (size + 31u) & ~15u;

	for (uint32_t i = 0; i < g_raws; ++i) {
		struct raw *r = &g_raw[i];

		if (r->used || r->size < need)
			continue;
		if (r->size > need) {
			CHECK(g_raws < sizeof(g_raw) / sizeof(*g_raw));
			memmove(r + 1, r, (g_raws - i) * sizeof(*r));
			++g_raws;
			r[1].at += need;
			r[1].size -= need;
			r->size = need;
		}
		r->used = size ? size : 1u;
		r->read = (uint32_t)read;
		++g_raw_live;
		if (read) {
			g_read_bytes += size;
			if (++g_reads > g_reads_most)
				g_reads_most = g_reads;
			if (g_read_bytes > g_read_bytes_most)
				g_read_bytes_most = g_read_bytes;
		}
		return r->at;
	}
	CHECK(!"room for malloc");
	return 0;
}

static void raw_free(uint32_t at)
{
	uint32_t i = 0;

	if (!at)
		return;
	while (i < g_raws && g_raw[i].at != at)
		++i;
	CHECK(i < g_raws && g_raw[i].used);
	if (g_raw[i].read) {
		--g_reads;
		g_read_bytes -= g_raw[i].used;
	}
	g_raw[i].used = 0;
	--g_raw_live;
	if (i + 1u < g_raws && !g_raw[i + 1u].used) {
		g_raw[i].size += g_raw[i + 1u].size;
		--g_raws;
		memmove(g_raw + i + 1, g_raw + i + 2,
			(g_raws - i - 1u) * sizeof(*g_raw));
	}
	if (i && !g_raw[i - 1u].used) {
		g_raw[i - 1u].size += g_raw[i].size;
		--g_raws;
		memmove(g_raw + i, g_raw + i + 1,
			(g_raws - i) * sizeof(*g_raw));
	}
}

void f_1030f9fb(Guest *g)
{
	/* the load task's own call is the read buffer's */
	g->eax = raw_make(rt_arg(g, 0), rd32(g->esp) == 0x10072978u);
	g->esp += 4;
}

void f_1030f9f0(Guest *g)
{
	raw_free(rt_arg(g, 0));
	g->esp += 4;
}

/* The game's logs and its error report. */
void f_10017b30(Guest *g)
{
	g->esp += 4;
}
void f_10017b40(Guest *g)
{
	g->esp += 4;
}
void f_100180f0(Guest *g)
{
	g_errors += rt_arg(g, 0) == 0x7d2;
	g->esp += 4;
}

/* What a character does with a new model's effects, and its skeleton. */
void f_10084e70(Guest *g)
{
	g->esp += 8;
}
void f_100cf490(Guest *g)
{
	g->esp += 8;
}
/* A generator's look at its own file, once there is a common file. */
void f_10048030(Guest *g)
{
	g->esp += 4;
}

/* The files on the disc: chunks, as the client reads them. */
static struct {
	uint8_t *data;
	uint32_t size, reads;
} g_file[FILES];

static void put32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; ++i)
		p[i] = (uint8_t)(v >> 8 * i);
}

static uint32_t chunk_at(uint8_t *p, uint32_t type, uint32_t bytes)
{
	uint32_t units = (bytes + 31u) / 16u;

	put32(p, 0x30306161u + rn(9) + (rn(6) << 8));
	put32(p + 4, type | units << 7);
	memset(p + 8, 0, 8);
	for (uint32_t i = 16; i < units * 16u; ++i)
		p[i] = (uint8_t)(i * 31u + type);
	return units * 16u;
}

/*
 * A zone's weather folder: weat, and in it a folder for each weather. The name
 * of every chunk in it starts with w here, and of no other.
 */
static uint32_t weather_at(uint8_t *p)
{
	uint32_t at = chunk_at(p, 1, 16), k;

	memcpy(p, "weat", 4);
	for (int w = 0; w < 2; ++w) {
		static const uint32_t C[][2] = {
			{ 1, 16 },	{ 5, 500 }, { 0x19, 120 },
			{ 0x20, 1500 }, { 7, 300 }, { 0, 0 },
		};

		for (k = 0; k < sizeof(C) / sizeof(*C); ++k) {
			uint32_t n = chunk_at(p + at, C[k][0], C[k][1]);

			p[at] = 'w';
			at += n;
		}
	}
	k = chunk_at(p + at, 0, 0);
	p[at] = 'w';
	return at + k;
}

/* The sizes and numbers follow what the game's character files hold. */
static void file_made_up(uint32_t id)
{
	static const struct {
		uint8_t type, n;
		uint32_t bytes;
	} PART[] = {
		{ 0x29, 1, 4000 },  { 0x2a, 2, 15000 }, { 0x2b, 3, 30000 },
		{ 0x20, 1, 40000 }, { 0x1f, 1, 9000 },	{ 0x05, 5, 420 },
		{ 0x07, 5, 300 },   { 0x3d, 3, 250 },	{ 0x19, 6, 100 },
	};
	uint8_t *p = malloc(1000000);
	uint32_t at;

	CHECK(p);
	at = chunk_at(p, 1, 16);
	if (id % 8u == 1u)
		at += weather_at(p + at);
	for (uint32_t i = 0; i < sizeof(PART) / sizeof(*PART); ++i)
		for (uint32_t k = rn(PART[i].n * 2u + 1u); k; --k)
			at += chunk_at(p + at, PART[i].type,
				       16u + rn(PART[i].bytes * 2u));
	at += chunk_at(p + at, 0, 0);
	CHECK(at < 1000000);
	g_file[id].data = realloc(p, at);
	CHECK(g_file[id].data);
	g_file[id].size = at;
}

/* One of the game's files, when it is a single directory of chunks. */
static int file_real(uint32_t id, const char *path)
{
	FILE *f = fopen(path, "rb");
	uint32_t at = 0, depth = 0, n;
	uint8_t *p;

	CHECK(f);
	p = malloc(2u << 20);
	CHECK(p);
	n = (uint32_t)fread(p, 1, 2u << 20, f);
	fclose(f);
	while (at + 16u <= n) {
		uint32_t w = p[at + 4] | (uint32_t)p[at + 5] << 8 |
			     (uint32_t)p[at + 6] << 16 |
			     (uint32_t)p[at + 7] << 24;
		uint32_t bytes = (w >> 7 & 0x7ffffu) * 16u, type = w & 0x7fu;

		if (!bytes || at + bytes > n || (!at && type != 1u))
			break;
		at += bytes;
		if (type == 1u)
			++depth;
		else if (!type && !--depth) {
			g_file[id].data = p;
			g_file[id].size = at;
			return 1;
		}
	}
	free(p);
	return 0;
}

static uint32_t files_make(int n, char **names)
{
	uint32_t id = 0, real;

	for (int i = 0; i < n && id < FILES; ++i)
		id += (uint32_t)file_real(id, names[i]);
	if (n)
		printf("%u of the game's files\n", id);
	real = id;
	for (; id < FILES; ++id)
		file_made_up(id);
	return real;
}

/*
 * The disc: the client's file system, whose functions these stand in for. A
 * job is known by its kind and file, as there.
 */
enum { JOB_SIZE, JOB_READ };
static struct job {
	uint32_t kind, id, to, bytes;
	uint64_t asked;
} g_job[JOBS];
static uint32_t g_jobs;
static int g_lost_on; /* the reads of two files never end */
static uint32_t g_disc_kbs = 6836, g_disc_ms = 6; /* its speed, and a read's */
static uint64_t g_disc_free;
static uint64_t g_disc_bytes;

static int is_lost(uint32_t id)
{
	return g_lost_on && id >= FILES - 2u;
}

static uint32_t job_of(uint32_t kind, uint32_t id)
{
	uint32_t i = 0;

	while (i < g_jobs && (g_job[i].kind != kind || g_job[i].id != id))
		++i;
	return i;
}

static void job_add(uint32_t kind, uint32_t id, uint32_t to, uint32_t bytes)
{
	CHECK(g_jobs < JOBS && id < FILES);
	g_job[g_jobs++] = (struct job){ kind, id, to, bytes, g_ms };
}

static void job_do(const struct job *j)
{
	if (j->kind == JOB_SIZE) {
		wr32(j->to + 4u, g_file[j->id].size);
		return;
	}
	CHECK(j->bytes == g_file[j->id].size);
	memcpy(rt_guest_base + j->to, g_file[j->id].data, j->bytes);
	g_file[j->id].reads++;
	g_disc_bytes += j->bytes;
}

static uint32_t lost_reads(void)
{
	uint32_t n = 0;

	for (uint32_t i = 0; i < g_jobs; ++i)
		n += g_job[i].kind == JOB_READ && is_lost(g_job[i].id);
	return n;
}

/* Does what the disc has had time for by now. */
static void disc_run(void)
{
	uint32_t i = 0;

	while (i < g_jobs) {
		struct job j = g_job[i];
		uint64_t from = j.asked > g_disc_free ? j.asked : g_disc_free;
		uint64_t ms =
			j.kind == JOB_SIZE ?
				g_disc_ms / 2u :
				g_disc_ms + j.bytes * 1000ull /
						    (g_disc_kbs * 1024ull);

		if (j.kind == JOB_READ && is_lost(j.id)) {
			++i; /* never ends */
			continue;
		}
		if (from + ms > g_ms)
			break;
		g_disc_free = from + ms;
		job_do(&j);
		--g_jobs;
		memmove(g_job + i, g_job + i + 1,
			(g_jobs - i) * sizeof(*g_job));
	}
}

/* (file, record): the size, later */
void f_101c2f20(Guest *g)
{
	job_add(JOB_SIZE, rt_arg(g, 0), rt_arg(g, 1), 0);
	rt_return(g, 1, 8);
}
/* (file): whether its size is still to come */
void f_101c2e30(Guest *g)
{
	rt_return(g, job_of(JOB_SIZE, rt_arg(g, 0)) < g_jobs, 4);
}
/* (file, buffer, bytes, from) */
void f_101c2a30(Guest *g)
{
	job_add(JOB_READ, rt_arg(g, 0), rt_arg(g, 1), rt_arg(g, 2));
	rt_return(g, 1, 16);
}
/* (file, bytes, from): whether it is still being read */
void f_101c2d70(Guest *g)
{
	rt_return(g, job_of(JOB_READ, rt_arg(g, 0)) < g_jobs, 12);
}
/* the same at once: (file), and (file, buffer, bytes, from) */
void f_101c2e50(Guest *g)
{
	rt_return(g, g_file[rt_arg(g, 0)].size, 4);
}
void f_101c2aa0(Guest *g)
{
	uint32_t id = rt_arg(g, 0);

	memcpy(rt_guest_base + rt_arg(g, 1), g_file[id].data, rt_arg(g, 2));
	rt_return(g, 1, 16);
}

/*
 * Calls through a pointer. A resource's class may have its own copy, open,
 * close and destructor. The test uses the base class's, and opens nothing.
 */
void rt_call_indirect(Guest *g, uint32_t target)
{
	uint32_t lo = 0, hi = g_ps2load_fn_count, o = g->ecx, vt, h;

	for (; lo < hi; ++lo) {
		if (g_ps2load_fns[lo].a == target) {
			g_ps2load_fns[lo].f(g);
			return;
		}
	}
	vt = rd32(o);
	h = rd32(o + 0x14u);
	/* it has no handle yet for the first, and none any more for the next */
	if (target == rd32(vt + 0x1cu))
		f_10071c10(g);
	else if (target == rd32(vt + 0x18u))
		f_10071bd0(g);
	else if (h < POOL + 8u || h > POOL + 0x40004u || rd32(h) != o)
		rt_fatal(g, target, "for no resource");
	else if (target == rd32(vt + 4u))
		f_10071c40(g);
	else if (target == rd32(vt + 0x20u))
		g->esp += 4;
	else if (target == rd32(vt + 0x24u))
		f_10072000(g);
	else
		rt_fatal(g, target, "not a function of the test");
}

/* The client's image, for its tables and constants. */
static void image_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	uint8_t head[4096];
	uint32_t pe, n, opt;

#define LE32(p) ((p)[0] | (p)[1] << 8 | (p)[2] << 16 | (uint32_t)(p)[3] << 24)
	CHECK(f && fread(head, 1, sizeof(head), f) == sizeof(head));
	pe = LE32(head + 0x3c);
	CHECK(pe < 1024);
	n = head[pe + 6];
	opt = head[pe + 20] | (uint32_t)head[pe + 21] << 8;
	for (uint32_t i = 0; i < n; ++i) {
		const uint8_t *s = head + pe + 24 + opt + 40 * i;
		uint32_t va = LE32(s + 12), size = LE32(s + 16);

		CHECK(0x10000000u + va + size < MEM);
		fseek(f, (long)LE32(s + 20), SEEK_SET);
		CHECK(fread(rt_guest_base + 0x10000000u + va, 1, size, f) ==
		      size);
	}
#undef LE32
	fclose(f);
}

static void game_make(void)
{
	uint32_t at = HEAPS, data = (uint32_t)DATA_MB << 20;

	/* as the game lays its pool out */
	call(f_100285c0, 0, 0, 2, at, data - 0x80u);
	at += data;
	call(f_100285e0, 0, 0, 2, at, 0x9fff80u);
	at += 0xa00000u;
	call(f_10028620, 0, 0, 2, at, 0xf80u);
	at += 0x1000u;
	call(f_10028600, 0, 0, 2, at, 0xffff80u);
	at += 0x1000000u;
	call(f_10028640, 0, 0, 2, at, 0xf80u);
	CHECK(at + 0x1000u <= RAW);
	for (uint32_t i = 0; i < 0xffffu; ++i)
		wr32(POOL + 8u + 4u * i, POOL + 12u + 4u * i);
	wr32(POOL + 4u, POOL + 8u);
	wr32(FFXI_RES_POOL, POOL);
	call(f_100749b0, TASKS, 0, 0);
	wr32(FFXI_TASKS, TASKS);
	wr32(FFXI_LOAD_INFLIGHT, 0);
	g_raw[g_raws++] = (struct raw){ RAW, RAW_END - RAW, 0, 0 };
}

/* The characters. A Data heap with no other to help it takes fewer. */
static uint32_t g_crowd = ACTORS;
static struct {
	uint32_t alive, n;
	uint32_t leaves; /* the frame it goes, 0 when it stays */
	struct {
		uint32_t node, id, asked, came;
		uint64_t ms;
	} f[SLOTS];
} g_actor[ACTORS];
static uint32_t g_serial;
static uint32_t g_wanted, g_wait_most;
static uint64_t g_wait_sum;

static uint32_t actor_at(uint32_t i)
{
	return ACTOR + 0x1000u * i;
}

/* Bare handles: what somebody keeps without a reference. */
static struct {
	uint32_t h, res, id, actor;
} g_bare[BARES];
static uint32_t g_bares, g_bares_left; /* the holder went, not the file */

static void bare_add(uint32_t h, uint32_t id, uint32_t actor)
{
	CHECK(g_bares < BARES);
	g_bare[g_bares].h = h;
	g_bare[g_bares].res = rd32(h);
	g_bare[g_bares].id = id;
	g_bare[g_bares++].actor = actor;
}

static void bares_check(void)
{
	for (uint32_t i = 0; i < g_bares; ++i) {
		uint32_t o = rd32(g_bare[i].h);

		if (!g_bare[i].res && o)
			g_bare[i].res = o;
		CHECK(o == g_bare[i].res);
		CHECK(!o || (rd32(o + 0x14u) == g_bare[i].h &&
			     rd32(o + 0x34u) == g_bare[i].id));
	}
}

static uint32_t res_loaded(uint32_t h)
{
	wr32(SCRATCH + 8u, h);
	return call(f_10070e70, SCRATCH + 8u, 0, 0) & 0xffu;
}

/* A request, as every asker makes it. */
static uint32_t ask_file(uint32_t id)
{
	call(f_10072ef0, POOL, 2, 2, SCRATCH, id);
	CHECK(rd32(SCRATCH));
	return rd32(SCRATCH);
}

/* A waiter that calls cb for character i (100d1200). */
static void wait_file(uint32_t i, uint32_t h, uint32_t cb)
{
	uint32_t a = actor_at(i), user = raw_make(0x18, 0);

	call(f_100812b0, user + 4u, 0, 0);
	wr32(user, rd32(a + 0x9ecu));
	call(f_10081300, user + 4u, 1, 1, a);
	wr32(user + 0x10u, 0);
	wr32(user + 0x14u, 0);
	wr32(SCRATCH + 4u, h);
	call(f_10070f00, SCRATCH + 4u, 4, 4, cb, user, a, 0);
}

/* A part of the model: on the character's list, a reference once there. */
static void wear(uint32_t i, uint32_t id)
{
	uint32_t a = actor_at(i), h, k = g_actor[i].n++;

	h = ask_file(id);
	g_actor[i].f[k].node = call(f_100d4150, a, 4, 4, h, 2, id, 5);
	g_actor[i].f[k].id = id;
	g_actor[i].f[k].came = 0;
	g_actor[i].f[k].asked = g_frame;
	g_actor[i].f[k].ms = g_ms;
	++g_wanted;
	if (res_loaded(h))
		call(f_100d1190, a, 2, 2, h, rd32(a + 0x9ecu));
	else
		wait_file(i, h, FFXI_RES_WAITER_CB1);
}

static void actor_make(uint32_t i)
{
	uint32_t a = actor_at(i), e = ENTITY + 0x200u * i;

	memset(rt_guest_base + a, 0, 0x1000);
	memset(rt_guest_base + e, 0, 0x200);
	wr32(a, ACTOR_VT);
	wr32(a + 0x70u, e);
	wr32(a + 0x9ecu, ++g_serial);
	wr32(e + 0x74u, i);
	wr32(e + 0x78u, 0x01000100u + i);
	wr32(e + 0xa0u, a);
	wr32(e + 0x120u, 0x200u);
	wr32(FFXI_ACTOR_TABLE + 4u * i, e);
	g_actor[i].alive = 1;
	g_actor[i].n = 0;
	g_actor[i].leaves = 0;
}

static void node_drop(uint32_t node)
{
	call(f_1001b5e0, node, 0, 0);
	call(f_100288b0, 0, 0, 1, node);
}

/*
 * The game has a race of its own. A waiter runs up to a frame after the file
 * is there. When the only character that uses the file goes in that frame, the
 * file goes too, and the one that waited is left with a dead handle. The test
 * keeps clear of it: such a part of the model goes a few frames later.
 */
static struct {
	uint32_t node, frame;
} g_late[256];
static uint32_t g_lates;

static int last_user(uint32_t node)
{
	uint32_t h = rd32(node + 0x1cu);

	if (!rd8(node + 0x20u) || (rd16(rd32(h) + 0x18u) & 0x7fffu) != 1u)
		return 0;
	for (uint32_t i = 0; i < ACTORS; ++i)
		for (uint32_t k = 0; g_actor[i].alive && k < g_actor[i].n; ++k)
			if (rd32(g_actor[i].f[k].node + 0x1cu) == h &&
			    !rd8(g_actor[i].f[k].node + 0x20u))
				return 1;
	return 0;
}

static void lates_drop(uint32_t frame)
{
	for (uint32_t i = 0; i < g_lates;) {
		if (frame == UINT32_MAX ||
		    (g_late[i].frame <= frame && !last_user(g_late[i].node))) {
			node_drop(g_late[i].node);
			g_late[i] = g_late[--g_lates];
		} else {
			++i;
		}
	}
}

static void actor_drop(uint32_t i)
{
	uint32_t a = actor_at(i), n = rd32(a + 0x7e4u);

	g_actor[i].alive = 0;
	while (n) {
		uint32_t next = rd32(n + 4u);

		if (last_user(n)) {
			CHECK(g_lates < sizeof(g_late) / sizeof(*g_late));
			g_late[g_lates].node = n;
			g_late[g_lates++].frame = g_frame + 3u;
		} else {
			node_drop(n);
		}
		n = next;
	}
	wr32(a + 0x7e4u, 0);
	call(f_10082920, a, 0, 0);
	wr32(ENTITY + 0x200u * i + 0xa0u, 0);
	wr32(FFXI_ACTOR_TABLE + 4u * i, 0);
	/* its bare handle went with it */
	for (uint32_t k = 0; k < g_bares;) {
		if (g_bare[k].actor == i) {
			g_bare[k] = g_bare[--g_bares];
			++g_bares_left;
		} else {
			++k;
		}
	}
}

/* Notes the files that came, and how long each took. */
static void actors_look(void)
{
	for (uint32_t i = 0; i < ACTORS; ++i) {
		for (uint32_t k = 0; g_actor[i].alive && k < g_actor[i].n;
		     ++k) {
			uint32_t node = g_actor[i].f[k].node, ms, o;

			if (g_actor[i].f[k].came || !rd8(node + 0x20u))
				continue;
			o = rd32(rd32(node + 0x1cu));
			if (rd32(o + 0x34u) != g_actor[i].f[k].id) {
				fprintf(stderr,
					"frame %u: character %u's file %u, asked for in frame %u, is %u by now\n",
					g_frame, i, g_actor[i].f[k].id,
					g_actor[i].f[k].asked, rd32(o + 0x34u));
				exit(1);
			}
			CHECK(rd16(o + 0x18u) & 0x7fffu);
			g_actor[i].f[k].came = 1;
			ms = (uint32_t)(g_ms - g_actor[i].f[k].ms);
			g_wait_sum += ms;
			if (ms > g_wait_most)
				g_wait_most = ms;
		}
	}
}

/*
 * The test's own view of every load, taken from the game's task list. A read
 * may start only as the rule says, and no older load may be waiting for one.
 */
static struct {
	uint32_t task, seq, knows; /* knows its size since this frame */
} g_seen[2048];
static uint32_t g_seens, g_seq, g_young_first, g_loads_most, g_ended;

static void on_load_new(Guest *g)
{
	uint32_t task = g->ecx;

	RT_NEXT(load_new, on_load_new, g);
	CHECK(g_seens < sizeof(g_seen) / sizeof(*g_seen));
	g_seen[g_seens].task = task;
	g_seen[g_seens].knows = 0;
	g_seen[g_seens++].seq = ++g_seq;
	if (g_seens > g_loads_most)
		g_loads_most = g_seens;
}

static void on_load_end(Guest *g)
{
	uint32_t i = 0;

	while (i < g_seens && g_seen[i].task != g->ecx)
		++i;
	CHECK(i < g_seens);
	--g_seens;
	memmove(g_seen + i, g_seen + i + 1, (g_seens - i) * sizeof(*g_seen));
	++g_ended;
	RT_NEXT(load_end, on_load_end, g);
}

static int alert_walk(void)
{
	uint32_t b = rd32(FFXI_HEAP_RANGES), end = rd32(FFXI_HEAP_RANGES + 4u);

	for (; b < end; b = rd32(b + 8u))
		if (!rd32(b + 4u) && rd32(b + 8u) - b - 0x20u > BIG_FREE)
			return 0;
	return 1;
}

/* The buffers that no load is going to give back soon. */
static uint32_t reads_idle(void)
{
	uint32_t n = 0;

	for (uint32_t i = 0; i < g_seens; ++i) {
		uint32_t t = g_seen[i].task;

		n += rd32(t + LOAD_STEP) == 2u &&
		     (rd16(t + TASK_PAUSED) || rd8(t + LOAD_CANCELLED) ||
		      is_lost(rd32(t + LOAD_ID)));
	}
	return n;
}

static uint32_t g_reads_least; /* FFXI_PS2_READS over 1 */

/* After the port's own hook: al 0 and not cancelled means a buffer now. */
static void on_load_read(Guest *g)
{
	uint32_t i = 0, limit = g_seens / 16u + 1u, older = 0, idle;

	while (i < g_seens && g_seen[i].task != g->esi)
		++i;
	CHECK(i < g_seens);
	if (!(g->eax & 0xffu) || g_reads_on)
		if (!g_seen[i].knows &&
		    job_of(JOB_SIZE, rd32(g->esi + LOAD_ID)) == g_jobs)
			g_seen[i].knows = g_frame;
	if (g->eax & 0xffu || rd8(g->esi + LOAD_CANCELLED))
		return;
	for (uint32_t k = 0; k < i; ++k)
		older += g_seen[k].knows && g_seen[k].knows < g_frame &&
			 rd32(g_seen[k].task + LOAD_STEP) == 1u &&
			 !rd16(g_seen[k].task + TASK_PAUSED) &&
			 !rd8(g_seen[k].task + LOAD_CANCELLED) &&
			 !(g_cancel_on && load_unwanted(g_seen[k].task));
	g_young_first += older != 0;
	if (!g_reads_on)
		return;
	limit = limit < 16u ? limit : 16u;
	idle = reads_idle();
	/* the port may know less: then it holds no more than one either */
	if (g_reads > 1u + idle && alert_walk() && !data_big_free(g_ms))
		limit = 1;
	limit = limit > g_reads_least ? limit : g_reads_least;
	CHECK(g_reads <= limit + idle);
	CHECK(!older || g_reads + older <= limit + idle);
}

/* A resource goes to the Elem heap only while 3 MB of that stay free. */
static uint32_t g_elem_res;
static uint32_t g_weather_res;

static void on_mcb_make(Guest *g)
{
	uint32_t from = rd32(g->esp), size;
	/* The chunk is in ebp there. */
	int made = from - FFXI_RES_MAKE < RES_MAKE_BYTES;
	int weather = made && rd8(g->ebp) == 'w' && g_weather_on;
	uint32_t lent = g_spilled[HEAP_EXTEND];

	if (rt_arg(g, 1) == 2u && (from - FFXI_RES_MAKE < RES_MAKE_BYTES ||
				   from == FFXI_RES_TEXINFO_RET)) {
		size = rd32(FFXI_HEAP_RANGES + 12u) -
		       rd32(FFXI_HEAP_RANGES + 8u);
		CHECK(g_elem_on);
		CHECK(g_live[HEAP_ELEM].bytes + rt_arg(g, 0) + (3u << 20) <=
		      size);
		++g_elem_res;
	}
	RT_NEXT(mcb_make, on_mcb_make, g);
	if (made && g->eax) {
		uint32_t b = g->eax - 0x20u;
		int in = heap_live_of(b) == &g_live[HEAP_EXTEND];

		/* A full Data heap may send any block there too. */
		CHECK(in == (weather || g_spilled[HEAP_EXTEND] != lent));
		g_weather_res += (uint32_t)weather;
	}
}

static void on_evict_none(Guest *g)
{
	(void)g;
	if (++g_none > 2000000u) {
		fprintf(stderr, "the heaps are full: the game hangs here\n");
		exit(1);
	}
}

static void on_free(Guest *g)
{
	uint32_t b = rd32(g->esp + 4u);

	if (rd32(b + 4u))
		heap_live_freed(b);
}

static void on_freed(Guest *g)
{
	uint32_t m = g->eax;

	if (m && !rd32(m + 4u))
		big_freed(m, rd32(m + 8u));
}

/* The files that only wait for the zone to change: loaded, never used. */
static uint32_t unused_files(uint32_t *bytes)
{
	uint32_t h = rd32(FFXI_RES_LIST), n = 0;

	*bytes = 0;
	while (h) {
		uint32_t o = rd32(h), c;

		if (rd32(o + 0x28u) == h && rd16(o + 0x18u) == 0x8000u) {
			++n;
			for (c = o; c;
			     c = rd32(c + 8u) ? rd32(rd32(c + 8u)) : 0)
				*bytes += res_block_size(c) + 0x20u;
		}
		h = rd32(o + 0x10u);
	}
	return n;
}

/* Resources in the Elem heap: bytes, and those that should not be there. */
static uint32_t elem_look(uint32_t *wrong)
{
	uint32_t b = rd32(FFXI_HEAP_RANGES + 8u), bytes = 0;
	uint32_t end = rd32(FFXI_HEAP_RANGES + 12u);

	*wrong = 0;
	for (; b < end; b = rd32(b + 8u)) {
		uint32_t h = rd32(b + 0x34u);

		if (!rd32(b + 4u) || mcb_is_data(b) || h < POOL + 8u ||
		    h > POOL + 0x40004u || rd32(h) != b + 0x20u)
			continue;
		bytes += rd32(b + 8u) - b;
		*wrong += (uint32_t)res_type_bulk(rd32(b + 0x44u) & 0x7fu);
	}
	return bytes;
}

/* An effect's element, in the Elem heap unless that is full. */
static uint32_t g_elem[600][2], g_elems, g_elem_out, g_elem_made;

static void effects(void)
{
	uint32_t lo = rd32(FFXI_HEAP_RANGES + 8u);
	uint32_t hi = rd32(FFXI_HEAP_RANGES + 12u);

	for (uint32_t i = 0; i < g_elems;) {
		if (g_elem[i][1] > g_frame) {
			++i;
			continue;
		}
		call(f_100288b0, 0, 0, 1, g_elem[i][0]);
		--g_elems;
		g_elem[i][0] = g_elem[g_elems][0];
		g_elem[i][1] = g_elem[g_elems][1];
	}
	for (uint32_t n = rn(12); n && g_elems < 600; --n) {
		uint32_t p = call(f_100284c0, 0, 0, 2, 0x2edu, 2);

		CHECK(p);
		/* the zone's visitor calls through this */
		wr32(p, 0x1032a8dcu);
		wr32(p + 0x14u, 0);
		g_elem[g_elems][0] = p;
		g_elem[g_elems++][1] = g_frame + 20u + rn(60);
		++g_elem_made;
		g_elem_out += p < lo || p >= hi;
	}
}

/* A file loaded for one asker, and then taken by a caller that never waits. */
static uint32_t g_sync[2], g_sync_id[2], g_synced;

static void visit(uint32_t code)
{
	wr32(SCRATCH + 0x10u, code);
	wr32(SCRATCH + 0x14u, 0);
	call(f_100291a0, 0, 1, 1, SCRATCH + 0x10u);
}

static void zone_change(void)
{
	for (uint32_t i = 0; i < ACTORS; ++i)
		if (g_actor[i].alive)
			actor_drop(i);
	lates_drop(UINT32_MAX);
	while (g_elems)
		call(f_100288b0, 0, 0, 1, g_elem[--g_elems][0]);
	g_bares = 0;
	g_bares_left = 0;
	g_sync[0] = 0;
	g_sync[1] = 0;
	for (uint32_t code = 4; code <= 6; ++code)
		visit(code);
	for (uint32_t code = 1; code <= 3; ++code)
		visit(code);
}

static void sync_look(void)
{
	for (uint32_t k = 0; k < 2; ++k) {
		if (!g_sync[k] || !res_loaded(g_sync[k]))
			continue;
		if (k)
			call(f_10072de0, POOL, 2, 2, SCRATCH, g_sync_id[k]);
		else
			call(f_10072fc0, POOL, 2, 2, SCRATCH, g_sync_id[k]);
		CHECK(rd32(SCRATCH) == g_sync[k]);
		bare_add(g_sync[k], g_sync_id[k], ACTORS);
		g_sync[k] = 0;
		++g_synced;
	}
}

/* The odd ways to hold a file: a kind each time, with ids of their own. */
static void odd_one(uint32_t id, uint32_t kind)
{
	uint32_t i = 0, h;

	while (i < ACTORS && g_actor[i].alive)
		++i;
	if (i == ACTORS || g_bares + 2u > BARES)
		return;
	actor_make(i);
	switch (kind) {
	case 0: /* a model with no skeleton keeps the bare handle */
		h = ask_file(id);
		if (!res_loaded(h)) {
			wait_file(i, h, FFXI_RES_WAITER_CB3);
			bare_add(h, id, i);
			return;
		}
		break;
	case 1: /* one asker leaves, another left no waiter */
		h = ask_file(id);
		wait_file(i, h, FFXI_RES_WAITER_CB1);
		h = ask_file(id);
		bare_add(h, id, ACTORS);
		break;
	case 4: /* the same, with the file there and nobody using it yet */
	case 5:
		h = ask_file(id);
		wait_file(i, h, FFXI_RES_WAITER_CB1);
		g_sync[kind - 4u] = h;
		g_sync_id[kind - 4u] = id;
		return;
	case 2: /* loaded at once by another road, then asked for */
		call(f_10072fc0, POOL, 2, 2, SCRATCH, id);
		h = rd32(SCRATCH);
		CHECK(res_loaded(h));
		bare_add(h, id, ACTORS);
		h = ask_file(id);
		CHECK(h == g_bare[g_bares - 1u].h);
		wait_file(i, h, FFXI_RES_WAITER_CB3);
		break;
	default: /* gone before the file, and nobody else */
		wait_file(i, ask_file(id), FFXI_RES_WAITER_CB4);
		break;
	}
	actor_drop(i);
}

/* A file asked for again and again until it is there (10062ce0). */
static uint32_t g_poll_id;

static void poll(void)
{
	uint32_t h, gone;

	if (!g_poll_id)
		return;
	call(f_10073b90, POOL, 3, 3, SCRATCH, g_poll_id, 1);
	h = rd32(SCRATCH);
	if (!h || !res_loaded(h))
		return;
	/* Used and let go, which leaves a file that nobody refers to. */
	if (!waiters_of(h, &gone)) {
		call(f_10071ca0, rd32(h), 0, 0);
		call(f_10071cd0, rd32(h), 0, 0);
		g_poll_id = 0;
	}
}

/*
 * Loads that wait for others: with no buffer held, or none past its first
 * step, one that is not paused must get on.
 */
static void stalled_check(void)
{
	static uint32_t since[2];
	uint32_t want[2] = { 0, 0 }, started = 0;
	uint32_t most = g_lost_on ? 250u : 4u; /* a lost read counts for 10 s */

	for (uint32_t i = 0; i < g_seens; ++i) {
		uint32_t t = g_seen[i].task, step = rd32(t + LOAD_STEP);

		started += step != 0;
		if (rd16(t + TASK_PAUSED) || rd8(t + LOAD_CANCELLED) ||
		    step > 1u || (step && !g_seen[i].knows))
			continue;
		++want[step];
	}
	since[0] = want[0] && started < 8u ? since[0] + 1u : 0;
	since[1] = want[1] && g_reads <= reads_idle() ? since[1] + 1u : 0;
	CHECK(since[0] < most && since[1] < most);
}

static uint32_t g_data_most, g_elem_most, g_unused_most, g_unused_kb;

static void frame(void)
{
	uint32_t n, bytes;

	++g_frame;
	g_ms += g_frame_ms ? g_frame_ms : 40u + rn(50);
	disc_run();
	lates_drop(g_frame);
	resfree_frame();
	if (ps2load_wanted())
		ps2load_frame();
	call(f_10074a40, TASKS, 0, 0);
	sync_look();
	poll();
	stalled_check();
	effects();
	actors_look();
	bares_check();
	if (g_live[HEAP_DATA].bytes > g_data_most)
		g_data_most = g_live[HEAP_DATA].bytes;
	if (g_live[HEAP_ELEM].bytes > g_elem_most)
		g_elem_most = g_live[HEAP_ELEM].bytes;
	if (g_frame % 50u)
		return;
	n = unused_files(&bytes);
	if (n > g_unused_most) {
		g_unused_most = n;
		g_unused_kb = bytes >> 10;
	}
}

/*
 * The game can pause any task. Here one load or waiter in four stops for a
 * while. The choice leaves rn alone, as the tasks differ from run to run.
 */
static void pause_some(int on)
{
	uint32_t t = rd32(TASKS + 0xd50u);

	for (; t; t = rd32(t + TASK_NEXT)) {
		if (rd32(t) != LOAD_VT && rd32(t) != FFXI_RES_WAITER_VT)
			continue;
		if (on && (t >> 5 ^ g_frame) % 4u)
			continue;
		wr16(t + TASK_PAUSED, (uint16_t)on);
	}
}

/*
 * The new zone asks for nothing until the old one's loads have ended. The game
 * gives an asker a cancelled load's handle, which goes with that load.
 */
static int settling(uint32_t t)
{
	uint32_t since = t >= ZONE2 ? t - ZONE2 : t >= ZONE1 ? t - ZONE1 : t;

	if (since == SETTLE && t >= ZONE1)
		for (uint32_t i = 0; i < g_seens; ++i)
			CHECK(!rd8(g_seen[i].task + LOAD_CANCELLED) ||
			      is_lost(rd32(g_seen[i].task + LOAD_ID)));
	return since < SETTLE;
}

/* After a zone change with nobody left there is nothing in the heaps. */
static void all_gone(void)
{
	zone_change();
	frame();
	zone_change();
	for (int k = 0; k < HEAPS_LIVE; ++k) {
		double mb[4];

		heap_walk(k, mb);
		CHECK(mb[0] == 0 && mb[3] == 1);
	}
	CHECK(!g_raw_live && !g_seens);
}

static void town(void)
{
	uint32_t wrong, bytes, odd = FILES - OWN_IDS;

	for (uint32_t t = 1; t <= FRAMES; ++t) {
		uint32_t i = rn(g_crowd), busy = t % 900u < 250u;
		int ask = t < FRAMES - QUIET && !settling(t);

		/* a crowd at every zone-in, then people come and go */
		if (ask && rn(100) < (busy ? 45u : 10u)) {
			if (g_actor[i].alive) {
				actor_drop(i);
			} else {
				uint32_t n = 3u + rn(SLOTS - 3u);

				actor_make(i);
				while (n--) {
					uint32_t a = rn(FILES - OWN_IDS);
					uint32_t b = rn(FILES - OWN_IDS);

					wear(i, a < b ? a : b);
				}
				/* passes by */
				if (rn(100) < 35u)
					g_actor[i].leaves = t + 1u + rn(12);
			}
		}
		for (i = 0; i < ACTORS; ++i)
			if (g_actor[i].alive && g_actor[i].leaves == t)
				actor_drop(i);
		if (g_lost_on && t == ZONE2 + SETTLE + 10u) {
			for (i = 0; g_actor[i].alive;)
				++i;
			CHECK(i < ACTORS);
			actor_make(i);
			wear(i, FILES - 1u);
			wear(i, FILES - 2u);
		}
		if (ask && t % 60u == 30u && odd < FILES - 2u)
			odd_one(odd++, t / 60u % 6u);
		if (ask && t % 700u == 350u)
			g_poll_id = rn(FILES - OWN_IDS);
		if (t % 97u == 0u && !g_lost_on)
			pause_some(1);
		if (t % 97u == 40u)
			pause_some(0);
		if (t == ZONE1 || t == ZONE2)
			zone_change();
		frame();
	}
	for (uint32_t i = 0; i < ACTORS; ++i)
		for (uint32_t k = 0; g_actor[i].alive && k < g_actor[i].n; ++k)
			CHECK(g_actor[i].f[k].came ||
			      is_lost(g_actor[i].f[k].id));
	CHECK(!g_poll_id && !g_sync[0] && !g_sync[1] && g_synced);
	CHECK(g_seens == lost_reads() && g_seens == (g_lost_on ? 2u : 0u));
	CHECK(g_reads == g_seens && (!g_ask || g_seens == g_loads_live));
	if (g_reads_on)
		CHECK(rd32(FFXI_LOAD_INFLIGHT) == g_seens);
	if (g_unused_on) {
		uint32_t n = unused_files(&bytes), bare = 0;

		for (uint32_t i = 0; i < g_bares; ++i)
			bare += rd16(g_bare[i].res + 0x18u) == 0x8000u;
		printf("  at the end: %u files nobody took, %u with a holder, up to %u whose holder went\n",
		       n, bare, g_bares_left);
		CHECK(n >= bare && n <= bare + g_bares_left);
	}
	bytes = elem_look(&wrong);
	CHECK(!wrong && (g_elem_on || !bytes));
	if (!g_lost_on)
		all_gone();
}
/*
 * A Data heap full of files nobody uses, then one that needs 3 MB in a piece.
 * The game frees four files and asks again, and the next heap gives the room.
 */
static void file_plain(uint32_t id, uint32_t chunks, uint32_t bytes)
{
	uint8_t *p = malloc(64u + chunks * (bytes + 32u));
	uint32_t at;

	CHECK(p);
	at = chunk_at(p, 1, 16);
	while (chunks--)
		at += chunk_at(p + at, 0x20, bytes);
	at += chunk_at(p + at, 0, 0);
	g_file[id].data = p;
	g_file[id].size = at;
}

static uint32_t load_now_file(uint32_t id)
{
	call(f_10072fc0, POOL, 2, 2, SCRATCH, id);
	CHECK(rd32(SCRATCH) && res_loaded(rd32(SCRATCH)));
	return rd32(SCRATCH);
}

static void crowded_heap(void)
{
	uint32_t used, bare, big, o, n;

	for (uint32_t id = 0; id < 300; ++id)
		file_plain(id, 1, 100000);
	file_plain(300, 1, 3000000);
	used = load_now_file(0);
	call(f_10071ca0, rd32(used), 0, 0);
	bare = load_now_file(1);
	bare_add(bare, 1, ACTORS);
	for (uint32_t id = 2; id < 300; ++id) {
		o = rd32(load_now_file(id));
		call(f_10071ca0, o, 0, 0);
		call(f_10071cd0, o, 0, 0);
	}
	CHECK(!g_spilled[HEAP_ELEM]);
	big = load_now_file(300);
	bares_check();
	CHECK(rd32(rd32(used) + 0x34u) == 0);
	n = 0;
	for (uint32_t h = rd32(FFXI_RES_LIST); h; h = rd32(rd32(h) + 0x10u))
		++n;
	o = rd32(big);
	while ((rd32(o + 0x24u) & 0x7fu) != 0x20u)
		o = rd32(rd32(o + 8u));
	printf("  a full heap: %u files left, %u blocks lent by Elem\n", n,
	       g_spilled[HEAP_ELEM]);
	if (!g_evict_on) {
		CHECK(n > 200u && g_spilled[HEAP_ELEM]);
		return;
	}
	CHECK(n == 3 && !g_spilled[HEAP_ELEM]);
	CHECK(o < rd32(FFXI_HEAP_RANGES + 4u));
}

/*
 * A zone-in: characters come for ten frames, and how long until all their files
 * are there. The disc takes 5 ms a file and 2 MB/s.
 */
static uint32_t g_zone_files, g_zone_actors;

/* Leaves the Data heap no free block over 1 MB, the PS2's mem_alert. */
static void heap_alert(void)
{
	uint32_t big[64],
		n = 0,
		size = rd32(FFXI_HEAP_RANGES + 4u) - rd32(FFXI_HEAP_RANGES);

	while (g_live[HEAP_DATA].bytes + 1000u * 1024u < size) {
		big[n++] = call(f_100284c0, 0, 0, 2, 999u * 1024u, 1);
		call(f_100284c0, 0, 0, 2, 64, 1);
	}
	while (n)
		call(f_100288b0, 0, 0, 1, big[--n]);
	CHECK(alert_walk() && !g_spilled[HEAP_ELEM]);
}

static void zone_in(void)
{
	uint32_t came, t = 0, step = g_zone_actors / 10u;

	g_disc_ms = 5;
	g_disc_kbs = 2048;
	do {
		for (uint32_t i = step * t; t < 10 && i < step * (t + 1u);
		     ++i) {
			actor_make(i);
			for (uint32_t k = 0; k < SLOTS; ++k) {
				uint32_t a = rn(g_zone_files);
				uint32_t b = rn(g_zone_files);

				wear(i, a < b ? a : b);
			}
		}
		++t;
		frame();
		came = 0;
		for (uint32_t i = 0; i < ACTORS; ++i)
			for (uint32_t k = 0; k < g_actor[i].n; ++k)
				came += g_actor[i].f[k].came;
		CHECK(t < 100000);
	} while (came < g_zone_actors * SLOTS);
	g_wait_most = g_frame_ms * t;
}

struct result {
	uint32_t done, reads, read_kb, wait_most, ended, young;
	uint32_t data_kb, elem_kb, unused, unused_kb, out;
	double wait, disc_mb;
};

enum { TOWN, CROWDED, ZONE_IN };

/*
 * on: R READS, C READCANCEL, E ELEMTYPES, V EVICTALL, U UNUSED, F RESFREE,
 * W the weather in Extend, and s for no HEAP_SPILL. A fills the Data heap
 * before a zone-in.
 */
struct mode {
	const char *name, *on;
	uint32_t scene, lost, reads, frame_ms;
};

static const struct mode MODE[] = {
	{ .name = "the game's", .on = "" },
	{ .name = "READS", .on = "R" },
	{ .name = "READCANCEL", .on = "C" },
	{ .name = "ELEMTYPES", .on = "E" },
	{ .name = "EVICTALL", .on = "V" },
	{ .name = "UNUSED", .on = "U" },
	{ .name = "WEATHER", .on = "W" },
	{ .name = "READS+CANCEL", .on = "RC" },
	{ .name = "all", .on = "RCEVU" },
	{ .name = "all, READS=4", .on = "RCEVU", .reads = 4 },
	{ .name = "all, two reads lost", .on = "RCEVU", .lost = 1 },
	{ .name = "RESFREE", .on = "F" },
	{ .name = "RESFREE and all", .on = "RCEVUF" },
	{ .name = "all, WEATHER", .on = "RCEVUFW" },
	{ .name = "no spill, the game's", .on = "s" },
	{ .name = "no spill, all", .on = "RCEVUs" },
	{ .name = "no spill, RESFREE, all", .on = "RCEVUFs" },
	{ .name = "full heap, the game's", .on = "", .scene = CROWDED },
	{ .name = "full heap, EVICTALL", .on = "V", .scene = CROWDED },
	{ .name = "full heap, all", .on = "RCEVUF", .scene = CROWDED },
};

static void run(const struct mode *m, const char *dll, struct result *r)
{
	static const char *const VAR[] = {
		"R", "FFXI_PS2_READS",	   "C", "FFXI_PS2_READCANCEL",
		"E", "FFXI_PS2_ELEMTYPES", "V", "FFXI_PS2_EVICTALL",
		"U", "FFXI_PS2_UNUSED",	   "F", "FFXI_PS2_RESFREE",
		"W", "FFXI_WEATHER_EXTEND"
	};
	char line[512];

	rt_guest_base = mmap(NULL, MEM, PROT_READ | PROT_WRITE,
			     MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
			     0);
	CHECK(rt_guest_base != MAP_FAILED);
	image_load(dll);
	g_guest.esp = STACK;
	g_guest.ebx = 0x11111111u;
	g_guest.esi = 0x22222222u;
	g_guest.edi = 0x33333333u;
	g_guest.ebp = 0x44444444u;
	for (uint32_t i = 0; i < sizeof(VAR) / sizeof(*VAR); i += 2)
		setenv(VAR[i + 1u], strstr(m->on, VAR[i]) ? "1" : "0", 1);
	if (m->reads) {
		snprintf(line, sizeof(line), "%u", m->reads);
		setenv("FFXI_PS2_READS", line, 1);
		g_reads_least = m->reads;
	}
	setenv("FFXI_HEAP_SPILL", strchr(m->on, 's') ? "0" : "1", 1);
	g_crowd = strchr(m->on, 's') ? 18 : ACTORS;
	g_lost_on = (int)m->lost;
	g_frame_ms = m->frame_ms;
	game_make();
	setup_heap_spill(1);
	RT_HOOK(heap_free, RT_ORDER_NORMAL, on_free);
	RT_HOOK(heap_freed, RT_ORDER_NORMAL, on_freed);
	RT_HOOK(evict_none, RT_ORDER_NORMAL, on_evict_none);
	resfree_setup();
	CHECK(resfree_wanted() == !!strchr(m->on, 'F'));
	ps2load_setup();
	CHECK(ps2load_wanted() == (strpbrk(m->on, "RCEVUW") != NULL));
	RT_HOOK(load_read, RT_ORDER_LATE, on_load_read);
	RT_WRAP(mcb_make, RT_ORDER_LATE, on_mcb_make);
	RT_WRAP(load_new, RT_ORDER_LATE, on_load_new);
	RT_WRAP(load_end, RT_ORDER_LATE, on_load_end);
	if (m->scene == CROWDED)
		crowded_heap();
	else if (m->scene == ZONE_IN) {
		if (strchr(m->on, 'A'))
			heap_alert();
		zone_in();
	} else
		town();
	resfree_log(line, sizeof(line));
	CHECK(!g_elem_on || g_elem_res);
	CHECK(!g_weather_on == !g_weather_res);
	if (strchr(m->on, 'F'))
		CHECK(m->scene == CROWDED || g_rf.by[RF_FREED]);
	r->reads = g_reads_most;
	r->read_kb = g_read_bytes_most >> 10;
	r->wait_most = g_wait_most;
	r->wait = (double)g_wait_sum / (g_wanted ? g_wanted : 1u);
	r->ended = g_ended;
	r->young = g_young_first;
	r->data_kb = g_data_most >> 10;
	r->elem_kb = g_elem_most >> 10;
	r->unused = g_unused_most;
	r->unused_kb = g_unused_kb;
	r->out = g_elem_out;
	r->disc_mb = (double)g_disc_bytes / 1048576.0;
	r->done = 1;
	exit(0);
}

/* Runs each mode in a process of its own, all at once. */
static uint32_t run_all(const struct mode *m, uint32_t n, const char *dll,
			struct result *r)
{
	pid_t pid[64];
	uint32_t bad = 0;

	CHECK(n <= 64u);
	fflush(stdout);
	for (uint32_t i = 0; i < n; ++i) {
		pid[i] = fork();
		CHECK(pid[i] >= 0);
		if (!pid[i])
			run(&m[i], dll, &r[i]);
	}
	for (uint32_t i = 0; i < n; ++i) {
		int status;

		CHECK(waitpid(pid[i], &status, 0) == pid[i]);
		if (!r[i].done) {
			fprintf(stderr, "%s: stopped, status %x\n", m[i].name,
				(unsigned int)status);
			++bad;
		}
	}
	return bad;
}

static struct result *results(uint32_t n)
{
	struct result *r = mmap(NULL, n * sizeof(*r), PROT_READ | PROT_WRITE,
				MAP_SHARED | MAP_ANONYMOUS, -1, 0);

	CHECK(r != MAP_FAILED);
	return r;
}

/* The zone-in with the game's files, for the read limits side by side. */
static uint32_t zone_ins(const char *dll, uint32_t actors, const char *on)
{
	static const uint32_t LIMIT[] = { 0, 1, 2, 3, 4, 6, 8, 12, 16 };
	static const uint32_t MS[] = { 100, 50 };
	enum { N = sizeof(LIMIT) / sizeof(*LIMIT) };
	struct mode m[2 * N];
	struct result *r = results(2 * N);
	uint32_t bad;

	g_zone_actors = actors;
	for (uint32_t i = 0; i < 2 * N; ++i)
		m[i] = (struct mode){ .name = "zone-in",
				      .on = LIMIT[i % N] ? on : on + 1,
				      .scene = ZONE_IN,
				      .reads = LIMIT[i % N],
				      .frame_ms = MS[i / N] };
	bad = run_all(m, 2 * N, dll, r);
	printf("%u characters%s\n", actors,
	       strchr(on, 'A') ? ", the Data heap with no free 1 MB" : "");
	printf("%7s %5s %7s %8s %7s %8s %8s %9s\n", "READS", "FPS", "buffers",
	       "KB", "loads", "disc MB", "all s", "mean ms");
	for (uint32_t i = 0; i < 2 * N; ++i)
		printf("%7u %5u %7u %8u %7u %8.1f %8.1f %9.0f\n", m[i].reads,
		       1000u / m[i].frame_ms, r[i].reads, r[i].read_kb,
		       r[i].ended, r[i].disc_mb, r[i].wait_most / 1000.0,
		       r[i].wait);
	return bad;
}

int main(int argc, char **argv)
{
	uint32_t n = sizeof(MODE) / sizeof(*MODE), bad, files;
	struct result *r = results(n);

	CHECK(argc > 1);
	setvbuf(stdout, NULL, _IOLBF, 0);
	files = files_make(argc - 2, argv + 2);
	if (files) {
		g_zone_files = files;
		bad = zone_ins(argv[1], 40, "R");
		bad += zone_ins(argv[1], 10, "R");
		bad += zone_ins(argv[1], 20, "RA");
		return bad != 0;
	}
	bad = run_all(MODE, n, argv[1], r);
	printf("%-22s %7s %6s %8s %8s %6s %7s %8s %8s %11s %7s %5s\n", "",
	       "buffers", "KB", "wait ms", "longest", "loads", "disc MB",
	       "Data KB", "Elem KB", "never used", "younger", "out");
	for (uint32_t i = 0; i < n; ++i)
		if (MODE[i].scene == TOWN)
			printf("%-22s %7u %6u %8.0f %8u %6u %7.1f %8u %8u %4u %6u %7u %5u\n",
			       MODE[i].name, r[i].reads, r[i].read_kb,
			       r[i].wait, r[i].wait_most, r[i].ended,
			       r[i].disc_mb, r[i].data_kb, r[i].elem_kb,
			       r[i].unused, r[i].unused_kb, r[i].young,
			       r[i].out);
	if (bad)
		return 1;
	puts("ps2load: passed");
	return 0;
}
