/* A light profile of normal play, in the card's log (play_profile.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* At each beat. game: the game's thread, or NULL while it has none. */
void xi_play_profile_beat(const void *game);

/*
 * One sample as text: the thread's letter, then where it was and who called
 * it, six hexadecimal digits each. An address is counted in instructions: from
 * 0 in MEM1, from 0x800000 in the code that is read back from the swap file.
 */
static inline uint32_t xi_pp_code(uint32_t addr)
{
	if (addr >= 0x80000000u && addr < 0x81800000u)
		return (addr - 0x80000000u) >> 2;
	if (addr >= 0x7F000000u && addr < 0x80000000u)
		return 0x800000u + ((addr - 0x7F000000u) >> 2);
	return 0xffffffu;
}

static inline size_t xi_pp_put(char *out, char thread, uint32_t pc, uint32_t lr)
{
	static const char hex[] = "0123456789abcdef";
	const uint32_t v[2] = { xi_pp_code(pc), xi_pp_code(lr) };
	size_t n = 0;

	out[n++] = ' ';
	out[n++] = thread;
	for (int k = 0; k < 2; k++)
		for (int s = 20; s >= 0; s -= 4)
			out[n++] = hex[v[k] >> s & 15u];
	return n;
}
