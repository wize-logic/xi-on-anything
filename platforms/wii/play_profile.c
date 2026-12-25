/*
 * A light profile of normal play, in the card's log.
 *
 * FFXI_WII_PLAY_PROFILE=<hz> (up to 250) samples where the processor is from
 * the pager's start to the end. At each [beat] the samples since the last go
 * out as "[pc]" lines, and tools/wii_play_profile.py names them from the build's
 * ELF. FFXI_WII_PROFILE takes whole stacks but only for the network log, so it
 * cannot see a session played from the card.
 *
 * At 100 a second it costs 32 KB of MEM2 and about 1.4 KB of log a second.
 */
#include "play_profile.h"

#include <malloc.h>
#include <stdlib.h>

#include "app_wii.h"
#include "mmu_wii.h"
#include "wl/platform/profile.h"

enum {
	SECONDS = 8, /* a beat and what a late one adds */
	WORDS = WL_PROFILE_HEADER_WORDS,
	A_LINE = 60, /* samples */
	THREADS = 26
};

static struct {
	WlProfileRing ring[2];
	uint32_t hz, on;
	uint32_t thread[THREADS];
	int threads;
} g_pp;

static int pp_start(const void *game)
{
	const char *e = getenv("FFXI_WII_PLAY_PROFILE");
	const uint32_t hz = e ? (uint32_t)strtoul(e, NULL, 10) : 0;
	const uint32_t words = (hz * SECONDS + 1) * WORDS;

	if (!hz || hz > 250)
		return 0;
	for (int i = 0; i < 2; i++) {
		uint32_t *mem = (uint32_t *)malloc((size_t)words * 4);

		if (!mem ||
		    wl_profile_ring_init(&g_pp.ring[i], mem, words, 0,
					 WL_PROFILE_STOP_WHEN_FULL) != WL_OK)
			return 0;
	}
	g_pp.thread[g_pp.threads++] = (uint32_t)(uintptr_t)game;
	xi_logf("[pc] play profile: %u samples a second; thread a %08x, the game's",
		(unsigned int)hz, (unsigned int)g_pp.thread[0]);
	g_pp.hz = hz;
	return wl_profile_start(&g_pp.ring[0], hz) == WL_OK;
}

static char pp_letter(uint32_t thread)
{
	int i = 0;

	while (i < g_pp.threads && g_pp.thread[i] != thread)
		i++;
	if (i == THREADS)
		return '?';
	if (i == g_pp.threads) {
		g_pp.thread[g_pp.threads++] = thread;
		xi_logf("[pc] thread %c %08x", 'a' + i, (unsigned int)thread);
	}
	return (char)('a' + i);
}

void xi_play_profile_beat(const void *game)
{
	static int state; /* 0 not started, 1 on, -1 off */
	const WlProfileRing *r;
	char line[A_LINE * 14 + 1];
	size_t n = 0;

	if (!state) {
		if (!xi_mmu_ready() || !game)
			return;
		state = pp_start(game) ? 1 : -1;
		return;
	}
	if (state < 0)
		return;
	r = &g_pp.ring[g_pp.on];
	wl_profile_stop();
	g_pp.on ^= 1;
	wl_profile_ring_reset(&g_pp.ring[g_pp.on]);
	if (wl_profile_start(&g_pp.ring[g_pp.on], g_pp.hz) != WL_OK)
		state = -1;
	for (uint32_t i = 0; i < r->count; i++) {
		const uint32_t *s = wl_profile_ring_get(r, i);

		n += xi_pp_put(line + n, pp_letter(s[1]), s[2], s[3]);
		if (n + 14 >= sizeof(line) || i + 1 == r->count) {
			line[n] = 0;
			xi_logf("[pc]%s", line);
			n = 0;
		}
	}
}
