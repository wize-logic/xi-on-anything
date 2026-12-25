/*
 * The rarely used code on its way out of MEM1 (mmu_wii.c, xi_mmu_code_stow).
 *
 * The loader puts the code region's bytes (section xicode) after the
 * program's .bss. Here they go to the end of the swap file, are read back and
 * compared, and get a hash a page, so that every later read can be checked.
 * The memory is free only after that.
 *
 * Pure code: the caller holds the slow path's lock, or no thread uses the
 * swap file yet. tests/wii/wii_code_stow_test.c checks it on this computer.
 */
#pragma once

#include <stdint.h>
#include <string.h>

#include "swap_slots.h"

#define CODE_PAGE 4096u
/* pages one fault reads: the one it needs and what follows it */
#define CODE_AHEAD 8u

struct CodeStow {
	uint32_t pages; /* the region's */
	uint32_t slot; /* its first swap slot */
	uint32_t *hash; /* [pages] */
	/* Reads (out 0) or writes (out 1) the swap file: 1 when done. */
	int (*io)(int out, uint32_t offset, uint8_t *buf, uint32_t bytes);
};

static inline uint32_t code_pages(uint32_t bytes)
{
	return (bytes + CODE_PAGE - 1u) / CODE_PAGE;
}

static inline uint32_t code_hash(const uint8_t *p)
{
	uint32_t h = 2166136261u;

	for (uint32_t i = 0; i < CODE_PAGE; i += 4u) {
		uint32_t w;

		memcpy(&w, p + i, 4);
		h = (h ^ w) * 16777619u;
		h ^= h >> 15;
	}
	return h;
}

/*
 * Writes the region at blob (whole pages) to the file's last groups, through
 * stage (stage_bytes, whole groups), and checks it. s->hash and s->io are
 * the caller's. Returns NULL when the memory at blob may go, or why not. The
 * slots are in use only when it may.
 */
static inline const char *code_stow(struct CodeStow *s, struct SwapSlots *slots,
				    const uint8_t *blob, uint32_t bytes,
				    uint8_t *stage, uint32_t stage_bytes)
{
	const uint32_t group = SWAP_GROUP * CODE_PAGE;
	const uint32_t pages = code_pages(bytes);
	const uint32_t groups = (pages + SWAP_GROUP - 1u) / SWAP_GROUP;

	if (!pages || stage_bytes < group || stage_bytes % group)
		return "nothing to move";
	if (slots->used || slots->groups < 2u * groups)
		return "no room in the swap file";
	s->pages = pages;
	s->slot = (slots->groups - groups) * SWAP_GROUP;
	for (int out = 1; out >= 0; --out) {
		for (uint32_t at = 0; at < pages * CODE_PAGE;) {
			uint32_t n = pages * CODE_PAGE - at;
			uint32_t io;

			n = n < stage_bytes ? n : stage_bytes;
			io = (n + group - 1u) / group * group;
			if (out) {
				memcpy(stage, blob + at, n);
				memset(stage + n, 0, io - n);
			} else {
				memset(stage, 0xA5, n);
			}
			if (!s->io(out, s->slot * CODE_PAGE + at, stage, io))
				return out ? "a write failed" : "a read failed";
			if (!out && memcmp(stage, blob + at, n) != 0)
				return "the card gave back other bytes";
			at += n;
		}
	}
	for (uint32_t i = 0; i < pages; ++i)
		s->hash[i] = code_hash(blob + i * CODE_PAGE);
	for (uint32_t i = 0; i < pages; ++i)
		swap_slot_use(slots, s->slot + i);
	return NULL;
}

/*
 * Reads n pages from page on into stage. 1 when every page is as it was
 * stowed; a bad read is tried again twice.
 */
static inline int code_load(const struct CodeStow *s, uint32_t page, uint32_t n,
			    uint8_t *stage)
{
	for (int tries = 0; tries < 3; ++tries) {
		uint32_t i = 0;

		if (!s->io(0, (s->slot + page) * CODE_PAGE, stage,
			   n * CODE_PAGE))
			continue;
		while (i < n &&
		       code_hash(stage + i * CODE_PAGE) == s->hash[page + i])
			++i;
		if (i == n)
			return 1;
	}
	return 0;
}

/* How many pages a fault on page reads: up to one that has a frame. */
static inline uint32_t code_run(const uint16_t *frame_of, uint32_t page,
				uint32_t pages, uint32_t most)
{
	uint32_t n = 1;

	while (n < most && page + n < pages && !frame_of[page + n])
		++n;
	return n;
}
