/*
 * Two translations of the same game run side by side on made-up memory
 * (tools/wii_xlat_diff.py). Each is a shared object with its own 4 GB guest
 * window over the same noise, the game's image at its address. Every function
 * is entered with the same registers, some of them pointers. What it leaves
 * must be the same: the registers its callers may read, the x87, and every
 * byte of memory but the stack under it, where the Wii's cuts leave out what
 * nobody reads.
 *
 * An indirect call returns made-up values. Both must make the same ones, with
 * the same arguments. A function stops at a call whose stack is not known, a
 * fatal error or too many loop turns. The two must stop for the same reason
 * at the same place.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include "runtime.h"
#include "wii_xlat_diff.h"

#define PAGE 4096u
#define NOISE (16u << 20)
#define STACK 0x0e000000u
#define IMAGE 0x10000000u
#define TURNS 4000u
#define MAX_DIRTY 65536u
#define MAX_CALLS 64u
#define NO_SITE 0xffffffffu

enum { END_RET, END_CALL, END_FATAL, END_TURNS, END_TIME, END_FAULT };
static const char *const ENDS[] = { "return", "indirect call", "fatal",
				    "loop",   "time",	       "fault" };

struct Side {
	unsigned char *base;
	const RtEntry *table;
	unsigned int count;
	uint32_t dirty[MAX_DIRTY];
	unsigned int ndirty;
	Guest g;
	int end;
	uint32_t at;
	uint32_t called[MAX_CALLS]; /* a hash of each indirect call */
	unsigned int ncalled;
};

struct Site {
	uint32_t back, bytes;
};
static struct Site *g_site;
static unsigned int g_sites;

static struct Side g_side[2];
static struct Side *g_now;
static sigjmp_buf g_out;
static unsigned int g_turns;
static int g_noise, g_image;
static uint32_t g_image_bytes;

static void stop(int end, uint32_t at)
{
	g_now->end = end;
	g_now->at = at;
	siglongjmp(g_out, 1);
}

static uint32_t site_bytes(uint32_t back)
{
	unsigned int lo = 0, hi = g_sites;

	while (lo < hi) {
		const unsigned int m = (lo + hi) / 2;

		if (g_site[m].back < back)
			lo = m + 1;
		else
			hi = m;
	}
	return lo < g_sites && g_site[lo].back == back ? g_site[lo].bytes :
							 NO_SITE;
}

/* What the shared objects call (tests/wii/wii_xlat_diff_glue.c). */
void xd_indirect(Guest *g, uint32_t target)
{
	struct Side *s = g_now;
	uint32_t back, bytes, h = target * 2654435761u ^ g->esp, v;

	memcpy(&back, s->base + g->esp, 4);
	bytes = site_bytes(back);
	if (bytes == NO_SITE || s->ncalled == MAX_CALLS)
		stop(END_CALL, target);
	for (uint32_t i = 4; i < 4 + bytes; i += 4) {
		memcpy(&v, s->base + g->esp + i, 4);
		h = (h ^ v) * 16777619u;
	}
	s->called[s->ncalled++] = h;
	h = target * 16777619u ^ s->ncalled * 2654435761u;
	/* a small number, a pointer or anything */
	g->eax = h & 28u;
	if (h & 1u)
		g->eax = 0x20000000u + (h & 0x0ffffffcu);
	else if (h & 2u)
		g->eax = h;
	g->ecx = h ^ 0x5bd1e995u;
	g->edx = h ^ 0x1b873593u;
	g->esp += 4 + bytes;
}

void xd_fatal(uint32_t at)
{
	stop(END_FATAL, at);
}

void xd_turn(void)
{
	if (++g_turns > TURNS)
		stop(END_TURNS, 0);
}

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
	struct Side *s = g_now;
	const uintptr_t a = (uintptr_t)si->si_addr;

	(void)sig;
	(void)ctx;
	if (s && s->base && a >= (uintptr_t)s->base &&
	    a < (uintptr_t)s->base + (1ull << 32) && s->ndirty < MAX_DIRTY) {
		const uint32_t page =
			(uint32_t)((a - (uintptr_t)s->base) / PAGE);

		/* Noted first: the timer may stop the run right here. */
		s->dirty[s->ndirty++] = page;
		if (!mprotect(s->base + (size_t)page * PAGE, PAGE,
			      PROT_READ | PROT_WRITE))
			return;
	}
	stop(END_FAULT, 0);
}

static void on_time(int sig)
{
	(void)sig;
	if (g_now)
		stop(END_TIME, 0);
}

static void alarm_mask(int how)
{
	sigset_t s;

	sigemptyset(&s);
	sigaddset(&s, SIGALRM);
	pthread_sigmask(how, &s, NULL);
}

static uint32_t rnd(uint64_t *s)
{
	*s = *s * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t)(*s >> 33);
}

/* A word the game might hold: nothing, a count, a pointer, a float. */
static uint32_t word(uint64_t *s)
{
	const uint32_t r = rnd(s), v = rnd(s);
	union {
		float f;
		uint32_t u;
	} c;

	switch (r & 7u) {
	case 0:
	case 1:
		return 0;
	case 2:
	case 3:
		return v & 15u;
	case 4:
	case 5:
		return 0x20000000u + (v & 0x0ffffffcu);
	case 6:
		c.f = (float)((int)(v & 0xffffu) - 0x8000) / 64.0f;
		return c.u;
	default:
		return v;
	}
}

static int temp_file(const void *data, size_t bytes)
{
	const int fd = memfd_create("xd", 0);

	if (fd < 0 || write(fd, data, bytes) != (ssize_t)bytes) {
		perror("memfd");
		exit(1);
	}
	return fd;
}

static void window(struct Side *s)
{
	/* A word at the last address runs over the end: into a page of ours. */
	s->base = mmap(NULL, (1ull << 32) + NOISE, PROT_NONE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	for (uint64_t a = 0; a < 1ull << 32; a += NOISE)
		if (mmap(s->base + a, NOISE, PROT_READ, MAP_PRIVATE | MAP_FIXED,
			 g_noise, 0) == MAP_FAILED)
			goto bad;
	if (mmap(s->base + IMAGE, g_image_bytes, PROT_READ,
		 MAP_PRIVATE | MAP_FIXED, g_image, 0) == MAP_FAILED)
		goto bad;
	return;
bad:
	perror("mmap");
	exit(1);
}

static void clean(struct Side *s)
{
	for (unsigned int i = 0; i < s->ndirty; ++i) {
		unsigned char *p = s->base + (size_t)s->dirty[i] * PAGE;

		madvise(p, PAGE, MADV_DONTNEED);
		mprotect(p, PAGE, PROT_READ);
	}
	s->ndirty = 0;
}

static void run(struct Side *s, unsigned int fn, const Guest *in)
{
	struct itimerval t = { { 0, 0 }, { 0, 100000 } }, off = { 0 };

	s->g = *in;
	g_turns = 0;
	g_now = s;
	s->end = END_RET;
	s->at = 0;
	s->ncalled = 0;
	if (!sigsetjmp(g_out, 1)) {
		setitimer(ITIMER_REAL, &t, NULL);
		s->table[fn].fn(&s->g);
	}
	setitimer(ITIMER_REAL, &off, NULL);
	g_now = NULL;
}

static int page_differs(uint32_t page, uint32_t esp, uint32_t *where)
{
	const unsigned char *a = g_side[0].base + (size_t)page * PAGE,
			    *b = g_side[1].base + (size_t)page * PAGE;

	if (!memcmp(a, b, PAGE))
		return 0;
	for (uint32_t i = 0; i < PAGE; i += 4) {
		const uint32_t at = page * PAGE + i;

		/* the stack under the function, and its return address */
		if (at >= STACK - 0x200000u && at < esp + 4u)
			continue;
		if (memcmp(a + i, b + i, 4)) {
			*where = at;
			return 1;
		}
	}
	return 0;
}

/* keep: the registers that must match, by bit */
static const char *differs(uint32_t keep, const Guest *in, char *text, size_t n)
{
	const uint32_t esp = in->esp;
	const Guest *a = &g_side[0].g, *b = &g_side[1].g;
	static const char *const REG[] = { "eax", "ecx", "edx", "ebx",
					   "esp", "ebp", "esi", "edi" };
	uint32_t where = 0;

	if (g_side[0].end != g_side[1].end || g_side[0].at != g_side[1].at) {
		snprintf(text, n, "ends: %s %08x, %s %08x", ENDS[g_side[0].end],
			 g_side[0].at, ENDS[g_side[1].end], g_side[1].at);
		return text;
	}
	for (unsigned int i = 0; i < g_side[0].ncalled; ++i) {
		if (i < g_side[1].ncalled &&
		    g_side[0].called[i] == g_side[1].called[i])
			continue;
		snprintf(text, n, "indirect call %u of %u, %u", i,
			 g_side[0].ncalled, g_side[1].ncalled);
		return text;
	}
	if (g_side[0].end == END_CALL)
		keep = 0x10u;
	else if (g_side[0].end != END_RET)
		keep = 0;
	for (unsigned int r = 0; r < 8; ++r) {
		if (!(keep >> r & 1u) || (&a->eax)[r] == (&b->eax)[r])
			continue;
		/*
		 * A function that ran over its own stack gives back a saved
		 * register changed. Without the save it cannot.
		 */
		snprintf(text, n, "%s %08x, %08x%s", REG[r], (&a->eax)[r],
			 (&b->eax)[r],
			 (&b->eax)[r] == (&in->eax)[r] && r > 2 ?
				 " (as it came: the old one lost it)" :
				 "");
		return text;
	}
	if (g_side[0].end == END_RET &&
	    (a->top != b->top || a->fcw != b->fcw ||
	     memcmp(&a->st[a->top & 7u], &b->st[a->top & 7u], 8))) {
		snprintf(text, n, "x87 top %u, %u st0 %a, %a", a->top, b->top,
			 a->st[a->top & 7u], b->st[b->top & 7u]);
		return text;
	}
	for (int s = 0; s < 2; ++s)
		for (unsigned int i = 0; i < g_side[s].ndirty; ++i)
			if (page_differs(g_side[s].dirty[i], esp, &where)) {
				uint32_t va, vb;

				memcpy(&va, g_side[0].base + where, 4);
				memcpy(&vb, g_side[1].base + where, 4);
				snprintf(text, n,
					 "memory at %08x: %08x, %08x (%s)",
					 where, va, vb, ENDS[g_side[0].end]);
				return text;
			}
	return NULL;
}

struct Args {
	int runs;
	unsigned int from, to;
	const char *masks;
};

/* tools/wii_xlat_diff.py's facts.txt */
static uint32_t *read_facts(const char *path, unsigned int n)
{
	uint32_t *m = malloc(n * sizeof(*m));
	unsigned int k = 0, a, v;
	FILE *f = fopen(path, "r");

	if (!f || fscanf(f, "%u", &k) != 1 || k != n)
		goto bad;
	for (unsigned int i = 0; i < n; ++i) {
		if (fscanf(f, "%x %x", &a, &v) != 2 ||
		    a != g_side[0].table[i].addr)
			goto bad;
		m[i] = v;
	}
	if (fscanf(f, "%u", &g_sites) != 1)
		goto bad;
	g_site = malloc(g_sites * sizeof(*g_site));
	for (unsigned int i = 0; i < g_sites; ++i)
		if (fscanf(f, "%x %u", &g_site[i].back, &g_site[i].bytes) != 2)
			goto bad;
	fclose(f);
	return m;
bad:
	fprintf(stderr, "%s: not this translation's\n", path);
	exit(2);
}

static void *work(void *arg)
{
	const struct Args *a = arg;
	unsigned long total = 0, ends[6] = { 0 }, bad = 0, whole = 0;
	const unsigned int n = g_side[0].count;
	uint32_t *masks = read_facts(a->masks, n);
	stack_t alt = { .ss_sp = malloc(1 << 20), .ss_size = 1 << 20 };
	struct sigaction sa = { .sa_sigaction = on_fault,
				.sa_flags = SA_SIGINFO | SA_ONSTACK |
					    SA_NODEFER };

	sigaltstack(&alt, NULL);
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sa = (struct sigaction){ .sa_handler = on_time,
				 .sa_flags = SA_ONSTACK | SA_NODEFER };
	sigaction(SIGALRM, &sa, NULL);
	alarm_mask(SIG_UNBLOCK);
	for (unsigned int f = a->from; f < a->to && f < n; ++f) {
		int said = 0, returned = 0;

		for (int k = 0; k < a->runs; ++k) {
			uint64_t s = ((uint64_t)f << 20) + (unsigned int)k;
			char text[128];
			Guest g = { 0 };

			for (int i = 0; i < 8; ++i)
				rnd(&s), (&g.eax)[i] = word(&s);
			if (k % 4)
				g.ecx = 0x20000000u + (rnd(&s) & 0x0ffffffcu);
			g.esp = STACK - (rnd(&s) & 0xfffcu);
			g.fcw = 0x27f;
			g.fs_base = 0x0f000000u;
			for (int i = 0; i < 8; ++i)
				g.st[i] = (double)(int)(rnd(&s) & 0xfff) / 16;
			run(&g_side[0], f, &g);
			run(&g_side[1], f, &g);
			total++;
			ends[g_side[0].end]++;
			returned |= g_side[0].end == END_RET;
			if (g_side[0].end != END_TIME &&
			    g_side[1].end != END_TIME &&
			    differs(masks[f], &g, text, sizeof(text))) {
				bad++;
				if (!said++)
					printf("%08x run %d: %s\n",
					       g_side[0].table[f].addr, k,
					       text);
			}
			clean(&g_side[0]);
			clean(&g_side[1]);
		}
		whole += (unsigned int)returned;
	}
	printf("total functions=%u runs=%lu", (a->to < n ? a->to : n) - a->from,
	       total);
	printf(" returned=%lu stopped_at_a_call=%lu fatal=%lu", ends[0],
	       ends[1], ends[2]);
	printf(" long_loops=%lu out_of_time=%lu faults=%lu", ends[3], ends[4],
	       ends[5]);
	printf(" functions_run_whole=%lu runs_that_differ=%lu\n", whole, bad);
	fflush(stdout);
	_exit(bad != 0);
}

int main(int argc, char **argv)
{
	uint32_t *noise = malloc(NOISE);
	uint64_t s = 0x2545f4914f6cdd1dull;
	pthread_attr_t at;
	pthread_t th;
	struct Args a;
	void *img;
	FILE *f;

	if (argc != 8) {
		fprintf(stderr, "old.so new.so image facts runs from to\n");
		return 2;
	}
	for (uint32_t i = 0; i < NOISE / 4; ++i)
		noise[i] = word(&s);
	g_noise = temp_file(noise, NOISE);
	f = fopen(argv[3], "rb");
	if (!f)
		return 2;
	fseek(f, 0, SEEK_END);
	g_image_bytes = ((uint32_t)ftell(f) + PAGE - 1) & ~(PAGE - 1);
	rewind(f);
	img = calloc(1, g_image_bytes);
	if (!fread(img, 1, g_image_bytes, f))
		return 2;
	fclose(f);
	g_image = temp_file(img, g_image_bytes);
	for (int i = 0; i < 2; ++i) {
		void *so = dlopen(argv[1 + i], RTLD_NOW | RTLD_LOCAL);
		void (*init)(unsigned char *base, const RtEntry **table,
			     unsigned int *count);

		if (!so) {
			fprintf(stderr, "%s\n", dlerror());
			return 2;
		}
		window(&g_side[i]);
		*(void **)&init = dlsym(so, "xd_init");
		init(g_side[i].base, &g_side[i].table, &g_side[i].count);
	}
	a.masks = argv[4];
	a.runs = atoi(argv[5]);
	a.from = (unsigned int)atoi(argv[6]);
	a.to = (unsigned int)atoi(argv[7]);
	/* The timer's signal must reach the thread that runs the game. */
	alarm_mask(SIG_BLOCK);
	pthread_attr_init(&at);
	pthread_attr_setstacksize(&at, (size_t)512 << 20);
	if (pthread_create(&th, &at, work, &a))
		return 2;
	pthread_join(th, NULL);
	return 0;
}
