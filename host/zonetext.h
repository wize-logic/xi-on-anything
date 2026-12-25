/*
 * The arithmetic of zonetext.inc, apart from guest memory
 * (tests/wii/zonetext_test.c): the index of a zone's dialogue file and the
 * room its messages take turns in.
 *
 * The file: a word of 0x10000000 + the bytes after it, an offset for each
 * message from the end of that word, then the text. Every byte after the first
 * word has its top bit turned over. The first offset is where the text starts,
 * so it is also the index's size.
 */
#ifndef ZONETEXT_H
#define ZONETEXT_H

#include <stdint.h>
#include <string.h>

enum {
	ZT_BLOCK = 128 << 10, /* what the game gets in place of the file */
	ZT_INDEX_MAX = 96 << 10, /* read at first, of it */
	ZT_LONGEST = 4096, /* the longest in the game's files has 1462 bytes */
	ZT_KEPT = 256,
	ZT_AFTER = 8, /* zeros after each message */
};

static inline uint32_t zt_le32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	       (uint32_t)p[3] << 24;
}

/*
 * Turns the index in p (have bytes of a file of size bytes) into the form the
 * game reads, or leaves it alone. Returns the index's bytes, 0 when the file is
 * not as described above.
 */
static inline uint32_t zt_index(uint8_t *p, uint32_t have, uint32_t size)
{
	uint32_t first, last = 0;

	if (have < 8 || zt_le32(p) != (0x10000000u | (size - 4)))
		return 0;
	first = zt_le32(p + 4) ^ 0x80808080u;
	if (first % 4 || first < 4 || first > have - 4 || first >= size - 4)
		return 0;
	for (uint32_t i = 0; i < first; i += 4) {
		uint32_t at = zt_le32(p + 4 + i) ^ 0x80808080u;

		if (at >= size - 4 || (i && at <= last) ||
		    (i && at - last > ZT_LONGEST))
			return 0;
		last = at;
	}
	if (size - 4 - last > ZT_LONGEST)
		return 0;
	for (uint32_t i = 0; i < first; i++)
		p[4 + i] ^= 0x80;
	p[3] = 0;
	return first;
}

/* The messages held, in a room of lo..hi bytes used round and round. */
struct ZtKept {
	uint32_t lo, hi, next;
	uint32_t turn;
	struct {
		uint32_t message, at, end; /* end 0: empty */
	} m[ZT_KEPT];
};

static inline void zt_kept_init(struct ZtKept *k, uint32_t lo, uint32_t hi)
{
	memset(k, 0, sizeof(*k));
	k->lo = lo;
	k->hi = hi;
	k->next = lo;
}

/* Where a message is, or 0. */
static inline uint32_t zt_kept_find(const struct ZtKept *k, uint32_t message)
{
	for (int i = 0; i < ZT_KEPT; i++)
		if (k->m[i].end && k->m[i].message == message)
			return k->m[i].at;
	return 0;
}

static inline void zt_kept_drop(struct ZtKept *k, uint32_t message)
{
	for (int i = 0; i < ZT_KEPT; i++)
		if (k->m[i].end && k->m[i].message == message)
			k->m[i].end = 0;
}

/* Room for a message, over the oldest ones. Returns where, 0 if too long. */
static inline uint32_t zt_kept_make(struct ZtKept *k, uint32_t message,
				    uint32_t bytes)
{
	uint32_t at, end;

	bytes = (bytes + ZT_AFTER + 3) & ~3u;
	if (bytes > k->hi - k->lo)
		return 0;
	at = k->next + bytes > k->hi ? k->lo : k->next;
	end = at + bytes;
	for (int i = 0; i < ZT_KEPT; i++)
		if (k->m[i].at < end && at < k->m[i].end)
			k->m[i].end = 0;
	k->m[k->turn].message = message;
	k->m[k->turn].at = at;
	k->m[k->turn].end = end;
	k->turn = (k->turn + 1) % ZT_KEPT;
	k->next = end;
	return at;
}
#endif
