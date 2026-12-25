/*
 * The guest heap's size-class free path (gwin.c's gheap) on a flat guest
 * window, with the real allocator and guest lock. Only the pager is replaced:
 * it poisons the pages it is given, so an over-discard or a recycled block
 * that skips clearing shows. With "offpage" it runs FFXI_WII_GHEAP_OFFPAGE,
 * and the pager can say pages are swapped out.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gthread.h"
#include "gwin.h"
#include "mmu_wii.h"
#include "page_discard.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const uint32_t strides[] = { 16,	  32,	48,    64,    80,    96,
				    112,  128,	144,   160,   176,   192,
				    208,  224,	240,   256,   384,   512,
				    768,  1024, 1536,  2048,  3072,  4096,
				    6144, 8192, 12288, 16384, 24576, 32768 };
static uint32_t pages, block, capacity;
static int enabled, offpage;

#ifndef TEST_NO_PAGER
/* Pages the fake pager calls swapped out, or all of them. */
static uint8_t out_page[XI_MMU_WINDOW / XI_MMU_PAGE];
static int all_out;
/* Where xi_mmu_zero may zero, and the pages it zeroed. */
static uint32_t zero_lo, zero_hi, zeroed;

int xi_mmu_resident(uint32_t ea)
{
	return !all_out && !out_page[ea / XI_MMU_PAGE];
}

int xi_mmu_zero(uint32_t ea, uint32_t size)
{
	assert(offpage && size && ea % XI_MMU_PAGE == 0 &&
	       size % XI_MMU_PAGE == 0);
	assert(ea >= zero_lo && ea + size <= zero_hi);
	memset(GUEST_PTR(ea), 0, size);
	memset(&out_page[ea / XI_MMU_PAGE], 0, size / XI_MMU_PAGE);
	zeroed += size / XI_MMU_PAGE;
	return (int)(size / XI_MMU_PAGE);
}

static void set_out(uint32_t a, uint32_t n, uint8_t v)
{
	for (uint32_t p = a / XI_MMU_PAGE; p <= (a + n - 1) / XI_MMU_PAGE; ++p)
		out_page[p] = v;
}
#endif

#ifndef TEST_NO_PAGER
static int probe_publication;
void xi_mmu_freed(uint32_t start, uint32_t end, uint32_t gave,
		  uint32_t gave_end)
{
	/* OFFPAGE discards before the block is free, so nothing takes it */
	assert(enabled && gt_holds() && (offpage || gheap_size(block) == ~0u));
	uint32_t first, n = freed_new_pages(start, end, gave, gave_end,
					    XI_MMU_WINDOW, &first);
	if (!n)
		return;
	if (probe_publication) {
		/*
		 * If already published, this takes the block we are about to
		 * discard.
		 */
		uint32_t other = gheap_alloc(capacity, 0);

		assert(other && other != block);
		probe_publication = 0;
	}
	for (uint32_t i = first; i < first + n; ++i) {
		uint32_t a = i * XI_MMU_PAGE;

		assert(a >= block + 4 && a + XI_MMU_PAGE <= block + capacity &&
		       gwin_is_committed(a));
		memset(GUEST_PTR(a), 0xDD, XI_MMU_PAGE);
	}
	pages += n;
}
#endif

static void free_block(uint32_t p, uint32_t size, uint32_t smallest,
		       uint32_t next, uint8_t fill)
{
	block = p;
	capacity = size;
	uint32_t requested = gheap_size(p), before = pages;

	gheap_free(p);
	assert(rd32(p - 8) == requested && rd32(p - 4) == 0 && rd32(p) == next);
	/* Independent oracle on each byte, including both partial pages. */
	uint32_t poisoned = 0;

	for (uint32_t i = 4; i < size; ++i) {
		uint32_t a = p + i, base = a - a % XI_MMU_PAGE;
		int dead = enabled && gt_holds() && base >= p + 4 &&
			   base + XI_MMU_PAGE <= p + smallest;
		assert(gwin_is_committed(a) && rd8(a) == (dead ? 0xDD : fill));
		poisoned += dead;
	}
	assert((pages - before) * XI_MMU_PAGE == poisoned);
	before = pages;
	gheap_free(p);
	assert(pages == before && gheap_size(p) == ~0u && rd32(p) == next);
}

static void same_bytes(uint32_t p, uint32_t n, uint8_t value)
{
	for (uint32_t i = 0; i < n; ++i)
		assert(rd8(p + i) == value);
}

/*
 * Emit every byte exposed by the grow. The driver compares two fresh processes
 * running this sequence with discard off and on, including the old owner's
 * uncleared tail.
 */
static void realloc_bytes(void)
{
	for (unsigned int i = 1; i < ARRAY_SIZE(strides); ++i) {
		if (strides[i] <= XI_MMU_PAGE)
			continue;
		uint32_t smallest = strides[i - 1] - 8 + 1, prev = 0;

		capacity = strides[i] - 8;
		/*
		 * Two adjacent blocks cover every page alignment for these
		 * strides. Repeat with a moving realloc as the next owner (it
		 * copies its old payload over the clear).
		 */
		for (unsigned int j = 0; j < 4; ++j) {
			block = gheap_alloc(capacity, 0);
			assert(block && (!prev || block == prev + strides[i]));
			prev = block;
			memset(GUEST_PTR(block), 0x40 + j, capacity);
			gheap_free(block);
			uint32_t p;

			if (j < 2)
				p = gheap_alloc(smallest, 0);
			else {
				uint32_t old = gheap_alloc(4, 0);

				assert(old);
				wr32(old, 0x12345678u);
				p = gheap_realloc(old, smallest, 1, 0);
			}
			assert(p == block && gheap_size(p) == smallest);
			assert(gheap_realloc(p, capacity, 0, 1) == p &&
			       gheap_size(p) == capacity);
			assert(fwrite(GUEST_PTR(p), 1, capacity, stdout) ==
			       capacity);
		}
	}
}

static void size_class(unsigned int c)
{
	uint32_t p[6], stride = strides[c], size = stride - 8;
	uint32_t smallest = c ? strides[c - 1] - 8 + 1 : 0;

	for (unsigned int i = 0; i < 6; ++i) {
		p[i] = gheap_alloc(size, 1);
		assert(p[i] && (!i || p[i] == p[i - 1] + stride));
		memset(GUEST_PTR(p[i]), 0x40 + i, size);
	}
	/* Realloc can shrink a block without releasing its class capacity. */
	assert(gheap_realloc(p[1], 1, 0, 1) == p[1]);
	free_block(p[1], size, smallest, 0, 0x41);
	free_block(p[4], size, smallest, p[1] - 8, 0x44);
	for (unsigned int i = 0; i < 6; ++i)
		if (i != 1 && i != 4) {
			assert(gheap_size(p[i]) == size);
			same_bytes(p[i], size, 0x40 + i);
		}
	uint8_t tail = rd8(p[4] + size - 1);

	assert(gheap_alloc(size - 1, 0) == p[4] &&
	       gheap_size(p[4]) == size - 1);
	same_bytes(p[4], size - 1, 0);
	assert(rd8(p[4] + size - 1) ==
	       tail); /* only the requested bytes were cleared */
	assert(gheap_alloc(size, 1) == p[1]);
	same_bytes(p[1], size, 0);

	/*
	 * Free a live block again after reuse, including startup's lockless
	 * case.
	 */
	gt_unlock();
	free_block(p[1], size, smallest, 0, 0);
	gt_lock();
	assert(gheap_alloc(size, 0) == p[1]);
}

/* The whole pages of slot [h, h + n): what xi_mmu_zero may take. */
static uint32_t whole_pages(uint32_t h, uint32_t n)
{
	uint32_t k = 0;

	for (uint32_t a = h - h % XI_MMU_PAGE; a < h + n; a += XI_MMU_PAGE)
		k += a >= h && a + XI_MMU_PAGE <= h + n;
	return k;
}

/*
 * FFXI_WII_GHEAP_OFFPAGE: a free leaves the block's bytes, a double free is
 * ignored, and reuse takes a resident block, then bump space, then one that is
 * out, whose whole pages the pager zeroes.
 */
static void offpage_class(unsigned int c)
{
	uint32_t stride = strides[c], size = stride - 8;
	/* the second freed block, far: pages apart from the first, p[1] */
	uint32_t n = 6 + 2 * XI_MMU_PAGE / stride, far = n - 2;
	uint32_t *p = calloc(n, sizeof(*p));

	assert(p);
	for (unsigned int i = 0; i < n; ++i) {
		p[i] = gheap_alloc(size, 1);
		assert(p[i] && (!i || p[i] == p[i - 1] + stride));
		same_bytes(p[i], size, 0);
		memset(GUEST_PTR(p[i]), 0x40 + i % 64, size);
	}
	uint32_t tag = rd32(p[1] - 4);

	block = p[1];
	capacity = size;
	gheap_free(p[1]);
	assert(gheap_size(p[1]) == ~0u && rd32(p[1] - 8) == size &&
	       rd32(p[1] - 4) == tag);
	if (!enabled)
		same_bytes(p[1], size, 0x41);
	gheap_free(p[1]);
	gheap_free(p[2] + 8);
	assert(gheap_size(p[1]) == ~0u && gheap_size(p[2]) == size);
	block = p[far];
	gheap_free(p[far]);
	for (unsigned int i = 0; i < n; ++i)
		if (i != 1 && i != far)
			same_bytes(p[i], size, 0x40 + i % 64);
#ifndef TEST_NO_PAGER
	set_out(p[1] - 8, stride, 1);
	if (stride % XI_MMU_PAGE == 0) {
		/* p[1] has only whole pages: it costs no read, so goes first */
		uint32_t before = zeroed;

		zero_lo = p[1] - 8;
		zero_hi = p[1] - 8 + stride;
		assert(gheap_alloc(size - 1, 0) == p[1]);
		zero_lo = zero_hi = 0;
		assert(zeroed - before == stride / XI_MMU_PAGE);
		same_bytes(p[1], size - 1, 0);
		assert(rd32(p[1] - 4) == tag);
		set_out(p[1] - 8, stride, 0);
		assert(gheap_alloc(size, 0) == p[far]);
		same_bytes(p[far], size, 0);
		goto moved;
	}
	/* p[1] is out: the resident block goes first, then bump space */
	assert(gheap_alloc(size - 1, 0) == p[far] &&
	       gheap_size(p[far]) == size - 1);
	same_bytes(p[far], size - 1, 0);
	uint32_t bump = 0x40000u / stride - n;

	for (uint32_t i = 0; i < bump; ++i)
		assert(gheap_alloc(size, 0) == p[n - 1] + (i + 1) * stride);
	/* the run is full: the block that is out, zeroed by the pager */
	uint32_t before = zeroed;

	zero_lo = p[1] - 8;
	zero_hi = p[1] - 8 + stride;
	assert(gheap_alloc(size, 1) == p[1] && gheap_size(p[1]) == size);
	zero_lo = zero_hi = 0;
	same_bytes(p[1], size, 0);
	assert(rd32(p[1] - 4) == tag);
	assert(zeroed - before == whole_pages(p[1] - 8, stride));
	set_out(p[1] - 8, stride, 0);
moved:
#else
	assert(gheap_alloc(size, 0) == p[1]);
	same_bytes(p[1], size, 0);
#endif
	/* realloc: in place, then a move that frees the old block */
	wr8(p[1], 0x5A);
	assert(gheap_realloc(p[1], 1, 0, 1) == p[1] && gheap_size(p[1]) == 1);
	block = p[1];
	uint32_t moved = gheap_realloc(p[1], stride * 2, 1, 0);

	assert(moved && moved != p[1] && gheap_size(p[1]) == ~0u &&
	       gheap_size(moved) == stride * 2 && rd8(moved) == 0x5A);
	same_bytes(moved + 1, stride * 2 - 1, 0);
	block = moved;
	capacity = stride * 2;
	gheap_free(moved);
	assert(gheap_size(moved) == ~0u);
	free(p);
}

static void offpage_main(void)
{
	for (unsigned int i = 0; i < ARRAY_SIZE(strides); ++i)
		offpage_class(i);
#ifndef TEST_NO_PAGER
	/* a large block that is not fresh: every page goes to the pager */
	uint32_t before = zeroed, large;

	all_out = 1;
	zero_lo = 0;
	zero_hi = XI_MMU_WINDOW;
	large = gheap_alloc(9 * XI_MMU_PAGE + 100, 1);
	all_out = 0;
	zero_lo = zero_hi = 0;
	assert(large && zeroed - before == 10);
	same_bytes(large, 9 * XI_MMU_PAGE + 100, 0);
	gheap_free(large);
	assert(gheap_size(large) == ~0u);
#endif
	gt_unlock();
	assert(!enabled || pages);
	printf("gheap: off-page bookkeeping, 30 classes, switch %s, %u interior pages, %u pages zeroed unread: pass\n",
	       enabled ? "1" : "0", pages,
#ifndef TEST_NO_PAGER
	       zeroed
#else
	       0u
#endif
	);
}

int main(int argc, char **argv)
{
	const char *mode = argc == 3 ? argv[2] : "";

	assert(argc == 2 || !strcmp(mode, "realloc-bytes") ||
	       !strcmp(mode, "offpage"));
	unsetenv("FFXI_GUEST_CAP_MB");
	unsetenv("FFXI_WII_GHEAP_DISCARD");
	unsetenv("FFXI_WII_GHEAP_OFFPAGE");
	unsetenv("FFXI_WII_HEAPZEROOLD");
	if (strcmp(argv[1], "unset"))
		setenv("FFXI_WII_GHEAP_DISCARD", argv[1], 1);
	offpage = !strcmp(mode, "offpage");
	if (offpage) {
		setenv("FFXI_WII_GHEAP_OFFPAGE", "1", 1);
		/* no zeroed block is fresh, so large ones meet the pager */
		setenv("FFXI_WII_HEAPZEROOLD", "1", 1);
	}
#ifndef TEST_NO_PAGER
	enabled = !strcmp(argv[1], "1");
	probe_publication = enabled && argc == 2;
#endif
	assert(gwin_init());
	gt_lock();
	if (offpage) {
		offpage_main();
		return 0;
	}
	if (argc == 3) {
		realloc_bytes();
		gt_unlock();
		return 0;
	}
	for (unsigned int i = 0; i < ARRAY_SIZE(strides); ++i)
		size_class(i);
	uint32_t before = pages, large = gheap_alloc(32768, 0);

	assert(large && gwin_is_committed(large));
	gheap_free(large);
	assert(!gwin_is_committed(large) && pages == before);
	gt_unlock();
	/*
	 * Two blocks in each of the 12288, 16384, 24576 and 32768 classes: 1,
	 * 2, 3, 5 pages each.
	 */
	assert(pages == (enabled ? 22u : 0u));
	printf("gheap: 30 classes, large free, switch %s, %u interior pages: pass\n",
	       argv[1], pages);
	return 0;
}
