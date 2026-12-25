/*
 * The game's equip sets, as it saves them in the character's USER folder:
 * es<page>.dat for sets page * 20 to page * 20 + 19, only for pages the
 * game has saved. A file is a 24-byte header, then 20 records of 0x50: a
 * name of 16 bytes, then 4 bytes per slot (kind | bag << 2, index, item
 * id).
 */
#include <stdio.h>
#include <string.h>

#include "eqsets.h"
#include "macros.h"
#include "plat.h"

enum {
	HEADER = 24,
	RECORD = 0x50,
	FILE_SIZE = HEADER + EQSET_PER_PAGE * RECORD,
};

int eqsets_load(int page, struct eqset out[EQSET_PER_PAGE])
{
	static uint8_t buf[FILE_SIZE];
	const char *user = macros_user_dir();
	char path[1200];
	PlatFile *f;
	int64_t got;

	memset(out, 0, sizeof(*out) * EQSET_PER_PAGE);
	if (page < 0 || page >= EQSET_PAGES || !user[0])
		return 0;
	snprintf(path, sizeof(path), "%ses%d.dat", user, page);
	f = plat_file_open(path, PLAT_READ);
	if (!f)
		return 0;
	got = plat_file_read(f, buf, sizeof(buf));
	plat_file_close(f);
	if (got != FILE_SIZE)
		return 0;
	for (int i = 0; i < EQSET_PER_PAGE; ++i) {
		const uint8_t *r = buf + HEADER + i * RECORD;
		struct eqset *s = &out[i];

		memcpy(s->name, r, sizeof(s->name));
		s->name[sizeof(s->name) - 1] = 0;
		for (int k = 0; k < 16; ++k) {
			const uint8_t *e = r + 0x10 + 4 * k;

			s->slot[k].kind = e[0] & 3;
			s->slot[k].bag = e[0] >> 2;
			s->slot[k].index = e[1];
			s->slot[k].id = (uint16_t)(e[2] | e[3] << 8);
		}
	}
	return 1;
}
