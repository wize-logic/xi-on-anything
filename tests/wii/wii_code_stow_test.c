/*
 * The rarely used code's way out of MEM1 (platforms/wii/code_stow.h) against
 * a card in memory: what is written, what a bad card does, and what a fault
 * reads.
 */
#include <stdio.h>
#include <stdlib.h>

#include "code_stow.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define GROUPS 64u
#define SLOTS (GROUPS * SWAP_GROUP)
#define STAGE (2u * SWAP_GROUP * CODE_PAGE)

static int g_failed, g_checks;
#define CHECK(x)                                                            \
	do {                                                                \
		++g_checks;                                                 \
		if (!(x)) {                                                 \
			++g_failed;                                         \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
		}                                                           \
	} while (0)

static uint8_t g_card[SLOTS * CODE_PAGE];
/* the call that fails or lies, counted down; -1 never */
static int g_fail_at, g_lie_at, g_lies, g_calls;
static uint32_t g_low, g_unaligned;

static int card(int out, uint32_t offset, uint8_t *buf, uint32_t bytes)
{
	++g_calls;
	if (offset + bytes > sizeof(g_card))
		return 0;
	g_unaligned += offset % CODE_PAGE || bytes % CODE_PAGE;
	if (g_fail_at >= 0 && g_fail_at-- == 0)
		return 0;
	if (out) {
		g_low = offset < g_low ? offset : g_low;
		memcpy(g_card + offset, buf, bytes);
		return 1;
	}
	memcpy(buf, g_card + offset, bytes);
	if (g_lie_at >= 0 && g_lie_at-- == 0) {
		/* in the first page: the last ones may be padding */
		buf[CODE_PAGE / 2u] ^= 4u;
		if (--g_lies > 0)
			g_lie_at = 0;
	}
	return 1;
}

static uint8_t g_blob[40u * CODE_PAGE], g_stage[STAGE];
static uint32_t g_hash[40], g_bits[SLOTS / 32u];
static uint8_t g_live[GROUPS];

static void fresh(struct CodeStow *s, struct SwapSlots *slots)
{
	memset(g_card, 0xEE, sizeof(g_card));
	for (uint32_t i = 0; i < sizeof(g_blob); ++i)
		g_blob[i] = (uint8_t)(rand() >> 7);
	swap_slots_init(slots, GROUPS, g_live, g_bits);
	memset(s, 0, sizeof(*s));
	s->hash = g_hash;
	s->io = card;
	g_fail_at = g_lie_at = -1;
	g_lies = 1;
	g_calls = 0;
	g_low = UINT32_MAX;
}

static void test_sizes(void)
{
	static const uint32_t SIZES[] = { 1u,
					  CODE_PAGE,
					  CODE_PAGE + 4u,
					  8u * CODE_PAGE,
					  17u * CODE_PAGE - 32u,
					  40u * CODE_PAGE };

	for (unsigned int k = 0; k < ARRAY_SIZE(SIZES); ++k) {
		struct CodeStow s;
		struct SwapSlots slots;
		uint32_t pages = code_pages(SIZES[k]);
		uint32_t runs, start, count;

		fresh(&s, &slots);
		CHECK(!code_stow(&s, &slots, g_blob, SIZES[k], g_stage, STAGE));
		CHECK(s.pages == pages && slots.used == pages);
		CHECK((s.slot + pages + SWAP_GROUP - 1u) / SWAP_GROUP ==
		      GROUPS);
		CHECK(g_low == s.slot * CODE_PAGE);
		CHECK(!memcmp(g_card + s.slot * CODE_PAGE, g_blob,
			      pages * CODE_PAGE));
		/* the swap file never hands the code's slots out */
		while (swap_slots_take_groups(&slots, 1, &start, &count, 1,
					      &runs))
			for (uint32_t i = 0; i < SWAP_GROUP; ++i) {
				CHECK(start * SWAP_GROUP + i < s.slot);
				swap_slot_use(&slots, start * SWAP_GROUP + i);
			}
		for (;;) {
			uint32_t one = swap_slots_take_one(&slots);

			if (one == ~0u)
				break;
			CHECK(one >= s.slot + pages);
			swap_slot_use(&slots, one);
		}
		for (uint32_t p = 0; p < pages; ++p) {
			uint32_t n = pages - p < CODE_AHEAD ? pages - p :
							      CODE_AHEAD;

			CHECK(code_load(&s, p, n, g_stage));
			CHECK(!memcmp(g_stage, g_blob + p * CODE_PAGE,
				      n * CODE_PAGE));
		}
	}
	CHECK(!g_unaligned);
}

/* Every call of the move failing or lying in turn: the memory stays. */
static void test_bad_card(void)
{
	const uint32_t bytes = 33u * CODE_PAGE;

	for (int lie = 0; lie < 2; ++lie)
		for (int at = 0; at < 100; ++at) {
			struct CodeStow s;
			struct SwapSlots slots;
			const char *why;

			fresh(&s, &slots);
			*(lie ? &g_lie_at : &g_fail_at) = at;
			why = code_stow(&s, &slots, g_blob, bytes, g_stage,
					STAGE);
			if (!why) {
				/* past its last call */
				CHECK(at >= (lie ? g_calls / 2 : g_calls));
				break;
			}
			CHECK(slots.used == 0);
			CHECK(slots.free_groups == GROUPS);
		}
}

static void test_bad_read(void)
{
	struct CodeStow s;
	struct SwapSlots slots;

	fresh(&s, &slots);
	CHECK(!code_stow(&s, &slots, g_blob, sizeof(g_blob), g_stage, STAGE));
	/* one or two bad reads are tried again, three are not */
	for (int bad = 1; bad <= 3; ++bad) {
		g_lie_at = 0;
		g_lies = bad;
		CHECK(code_load(&s, 5, 8, g_stage) == (bad < 3));
		if (bad < 3)
			CHECK(!memcmp(g_stage, g_blob + 5u * CODE_PAGE,
				      8u * CODE_PAGE));
	}
	g_lie_at = -1;
	g_fail_at = 0;
	CHECK(code_load(&s, 0, 1, g_stage));
	/* one bit of the card gone for good, in any page */
	for (uint32_t p = 0; p < 40u; ++p) {
		uint32_t bit = (uint32_t)rand() % (CODE_PAGE * 8u);
		uint8_t *b = &g_card[(s.slot + p) * CODE_PAGE + bit / 8u];

		*b ^= (uint8_t)(1u << bit % 8u);
		CHECK(!code_load(&s, p, 1, g_stage));
		*b ^= (uint8_t)(1u << bit % 8u);
		CHECK(code_load(&s, p, 1, g_stage));
	}
}

static void test_refused(void)
{
	struct CodeStow s;
	struct SwapSlots slots;

	fresh(&s, &slots);
	CHECK(code_stow(&s, &slots, g_blob, 0, g_stage, STAGE) != NULL);
	CHECK(code_stow(&s, &slots, g_blob, CODE_PAGE, g_stage, 4096) != NULL);
	swap_slot_use(&slots, 3);
	CHECK(code_stow(&s, &slots, g_blob, CODE_PAGE, g_stage, STAGE) != NULL);
	swap_slots_init(&slots, 8, g_live, g_bits);
	CHECK(code_stow(&s, &slots, g_blob, sizeof(g_blob), g_stage, STAGE) !=
	      NULL);
	CHECK(!g_calls);
}

static void test_run(void)
{
	uint16_t f[12] = { 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0 };

	CHECK(code_run(f, 0, 12, 8) == 3);
	CHECK(code_run(f, 2, 12, 8) == 1);
	CHECK(code_run(f, 4, 12, 8) == 8);
	CHECK(code_run(f, 4, 12, 4) == 4);
	CHECK(code_run(f, 9, 12, 8) == 3);
	CHECK(code_run(f, 11, 12, 8) == 1);
}

int main(void)
{
	srand(7);
	test_sizes();
	test_bad_card();
	test_bad_read();
	test_refused();
	test_run();
	printf("code-stow-test: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed != 0;
}
