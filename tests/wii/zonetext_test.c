/*
 * host/zonetext.h and host/weatfolder.h on the host: the index of a dialogue
 * file, its messages taking turns in a small room, and the chunks of a zone's
 * weather folder. With files as arguments it checks those as well: every
 * message must come out as the game's own way has it.
 */
#include <stdio.h>
#include <stdlib.h>
#include "weatfolder.h"
#include "zonetext.h"

static int fails;
#define CHECK(c)                                                       \
	do {                                                           \
		if (!(c))                                              \
			++fails, fprintf(stderr, "FAIL line %d: %s\n", \
					 __LINE__, #c);                \
	} while (0)

static void put32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> 8 * i);
}

/* A file of n messages, of pseudo-random lengths up to longest. */
static uint8_t *make_file(uint32_t n, uint32_t longest, uint32_t *size)
{
	uint8_t *f = malloc(8 + n * (4 + longest));
	uint32_t at = 4 * n;

	if (!f)
		exit(2);
	for (uint32_t i = 0; i < n; i++) {
		uint32_t len = 1 + (uint32_t)rand() % longest;

		put32(f + 4 + 4 * i, at ^ 0x80808080u);
		for (uint32_t k = 0; k < len; k++)
			f[4 + at + k] = (uint8_t)rand();
		at += len;
	}
	*size = 4 + at;
	put32(f, 0x10000000u | at);
	return f;
}

/*
 * Asks for messages as the game would and compares them with the whole file
 * turned over at once.
 */
static void read_all(const uint8_t *f, uint32_t size)
{
	static uint8_t block[ZT_BLOCK];
	static struct ZtKept k;
	uint32_t have = size < ZT_INDEX_MAX ? size : ZT_INDEX_MAX;
	uint32_t index, n, held[8] = { 0 };

	memcpy(block, f, have);
	index = zt_index(block, have, size);
	CHECK(index);
	if (!index)
		return;
	n = index / 4;
	zt_kept_init(&k, (4 + index + 15) & ~15u, ZT_BLOCK);
	for (uint32_t turn = 0; turn < 3 * n; turn++) {
		uint32_t m = turn < n ? turn : (uint32_t)rand() % n;
		uint32_t from = zt_le32(block + 4 + 4 * m), at, to;

		if (turn % 7 == 6)
			m = held[rand() % 8];
		from = zt_le32(block + 4 + 4 * m);
		to = m + 1 < n ? zt_le32(block + 8 + 4 * m) : size - 4;
		at = zt_kept_find(&k, m);
		if (!at) {
			at = zt_kept_make(&k, m, to - from);
			CHECK(at >= k.lo &&
			      at + (to - from) + ZT_AFTER <= k.hi);
			for (uint32_t i = 0; i < to - from; i++)
				block[at + i] = f[4 + from + i] ^ 0x80;
			memset(block + at + to - from, 0, ZT_AFTER);
		}
		for (uint32_t i = 0; i < to - from; i++)
			if (block[at + i] != (f[4 + from + i] ^ 0x80)) {
				CHECK(!"a message differs");
				return;
			}
		held[turn % 8] = m;
	}
	/* The index is never written over. */
	CHECK(zt_le32(block + 4) == index);
}

static void bad_files(void)
{
	uint8_t p[64];
	uint32_t size;
	uint8_t *f = make_file(10, 20, &size), *g = malloc(size);

	if (!g)
		exit(2);
#define TRY(change)                              \
	do {                                     \
		memcpy(g, f, size);              \
		change;                          \
		CHECK(!zt_index(g, size, size)); \
	} while (0)
	TRY(g[3] = 0);
	TRY(put32(g, 0x10000000u | size));
	TRY(put32(g + 4, 41 ^ 0x80808080u));
	TRY(put32(g + 4, 0x80808080u));
	TRY(put32(g + 12, zt_le32(g + 8)));
	TRY(put32(g + 40, size ^ 0x80808080u));
#undef TRY
	CHECK(!zt_index(f, 20, size));
	memset(p, 0, sizeof(p));
	CHECK(!zt_index(p, 4, 4));
	memcpy(g, f, size);
	CHECK(zt_index(g, size, size) == 40);
	free(f);
	free(g);
}

static void kept(void)
{
	struct ZtKept k;

	zt_kept_init(&k, 100, 200);
	CHECK(!zt_kept_find(&k, 0));
	CHECK(zt_kept_make(&k, 0, 32) == 100 && zt_kept_find(&k, 0) == 100);
	CHECK(zt_kept_make(&k, 1, 32) == 140);
	/* Does not fit in what is left: the start again, over the oldest. */
	CHECK(zt_kept_make(&k, 2, 32) == 100);
	CHECK(!zt_kept_find(&k, 0) && zt_kept_find(&k, 1) == 140);
	zt_kept_drop(&k, 1);
	CHECK(!zt_kept_find(&k, 1) && zt_kept_find(&k, 2) == 100);
	CHECK(!zt_kept_make(&k, 3, 100));
}

static void weather(void)
{
	/* type, size in units, name, whether it is weather */
	static const struct {
		uint32_t type, units, name;
		int in;
	} c[14] = {
		{ 1, 1, 0x31323061u, 0 }, { 0x20, 50, 0, 0 },
		{ 1, 1, 0x74616577u, 1 }, { 1, 1, 0x656e6966u, 1 },
		{ 5, 9, 0, 1 },		  { 0, 1, 0, 1 },
		{ 1, 1, 0x796e7573u, 1 }, { 1, 1, 0x72617473u, 1 },
		{ 0x20, 80, 0, 1 },	  { 0, 1, 0, 1 },
		{ 0, 1, 0, 1 },		  { 0, 1, 0, 1 },
		{ 0x2e, 60, 0, 0 },	  { 0, 1, 0, 0 },
	};
	struct WeatFolder f = { 0 };
	uint32_t at = 0x1000;

	for (int i = 0; i < 14; i++) {
		uint32_t w = c[i].type | c[i].units << 7;

		CHECK(weat_folder(&f, at, c[i].name, w) == c[i].in);
		CHECK(weat_folder(&f, at, c[i].name, w) == c[i].in);
		at += c[i].units * 16;
	}
	/* Another file in the middle of the folder. */
	CHECK(weat_folder(&f, 0x9000, 0x74616577u, 1 | 1 << 7));
	CHECK(weat_folder(&f, 0x9010, 0, 5 | 4 << 7));
	CHECK(!weat_folder(&f, 0x5000, 0, 5 | 4 << 7));
	CHECK(!weat_folder(&f, 0x5040, 0, 5 | 4 << 7));
}

int main(int argc, char **argv)
{
	uint32_t size;

	srand(3);
	for (int i = 0; i < 40; i++) {
		uint8_t *f = make_file(1 + (uint32_t)rand() % 3000,
				       i % 2 ? 1500 : 90, &size);

		read_all(f, size);
		free(f);
	}
	bad_files();
	kept();
	weather();
	for (int i = 1; i < argc; i++) {
		FILE *in = fopen(argv[i], "rb");
		uint8_t *f = malloc(4 << 20);

		if (!in || !f)
			return 2;
		size = (uint32_t)fread(f, 1, 4 << 20, in);
		read_all(f, size);
		fclose(in);
		free(f);
	}
	if (fails)
		return 1;
	printf("zonetext_test: all passed, %d files\n", argc - 1);
	return 0;
}
