/* The game's equip sets, read from its files (eqsets.c). */
#ifndef MOD_EQSETS_H
#define MOD_EQSETS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { EQSET_PAGES = 10, EQSET_PER_PAGE = 20 };

enum {
	EQSET_LEAVE, /* the set leaves the slot as it is */
	EQSET_ITEM,
	EQSET_EMPTY, /* the set empties the slot */
};

struct eqset {
	char name[16]; /* game text, zero-ended */
	struct {
		uint8_t kind, bag, index; /* kind: EQSET_* */
		uint16_t id;
	} slot[16]; /* by slot id */
};

/* Page (0-9): sets page * 20 to page * 20 + 19. 0 if it has no file. */
int eqsets_load(int page, struct eqset out[EQSET_PER_PAGE]);

#ifdef __cplusplus
}
#endif
#endif
