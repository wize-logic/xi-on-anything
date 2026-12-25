/*
 * FFXI_WII_LOADSHARE (gthread.c): a busy game thread lets a file-loading thread
 * in after about 1 ms, and any other thread after its usual 8 ms.
 */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gthread.h"

#define TURNS 20

static int done;

/* Takes the lock TURNS times against the busy game thread. */
static void *worker(void *loader)
{
	if (loader)
		gt_loader();
	for (int i = 0; i < TURNS; ++i) {
		gt_lock();
		gt_unlock();
	}
	__atomic_store_n(&done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

/*
 * The worker's mean wait in ms while this thread never lets go by itself.
 * calls: the thread runs native code, which pauses only where the game calls
 * into it.
 */
static int calls;
static double turns_once(int loader)
{
	pthread_t t;
	uint64_t t0 = rt_monotonic_ns();

	__atomic_store_n(&done, 0, __ATOMIC_SEQ_CST);
	assert(!pthread_create(&t, NULL, worker, loader ? &done : NULL));
	while (!__atomic_load_n(&done, __ATOMIC_SEQ_CST))
		if (!calls)
			rt_safepoint();
		else if (__atomic_load_n(&gt_loader_wants, __ATOMIC_RELAXED))
			gt_call_point();
	double ms = (double)(rt_monotonic_ns() - t0) / 1e6 / TURNS;

	gt_unlock();
	pthread_join(t, NULL);
	gt_lock();
	return ms;
}

/* The middle of three, since the test machine may be busy. */
static double turns(int loader)
{
	double a = turns_once(loader), b = turns_once(loader),
	       c = turns_once(loader);
	double lo = a < b ? a : b, hi = a < b ? b : a;

	return c < lo ? lo : c > hi ? hi : c;
}

int main(int argc, char **argv)
{
	struct GtLoaderStats s;

	assert(argc == 2);
	setvbuf(stdout, NULL, _IOLBF, 0);
	setenv("FFXI_WII_LOADSHARE", argv[1], 1);
	gt_init();
	gt_lock();
	double other = turns(0);

	gt_loader_stats(&s);
	assert(!s.waits && !s.wait_us);
	double load = turns(1);

	gt_loader_stats(&s);
	assert(s.waits >= TURNS && s.wait_us > 0 && s.longest_us > 0);
	if (!strcmp(argv[1], "1")) {
		calls = 1;
		double at_calls = turns(1);

		calls = 0;
		printf("loadshare 1: a loader let in at the game's calls %.1f ms\n",
		       at_calls);
		assert(at_calls < other / 2.0);
	}
	gt_share_visit(2);
	double even = turns(1);

	gt_unlock();
	printf("loadshare %s: a turn for another thread %.1f ms, a loader %.1f ms, on an even visit %.1f ms\n",
	       argv[1], other, load, even);
	/* a busy test machine only makes waits longer */
	assert(other > 6.0);
	if (!strcmp(argv[1], "0"))
		assert(load > 6.0 && even > 6.0);
	else
		assert(load < other / 2.0);
	if (!strcmp(argv[1], "1"))
		assert(even < other / 2.0);
	if (!strcmp(argv[1], "2"))
		assert(even > 6.0);
	return 0;
}
