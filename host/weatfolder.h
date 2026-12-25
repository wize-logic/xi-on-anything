/*
 * Which of a file's chunks lie in its weat folder (ps2load.inc,
 * tests/wii/zonetext_test.c). A chunk's second word holds its type in 7 bits
 * and, from bit 7 on, its size in 16-byte units. Type 1 opens a folder and
 * type 0 closes it.
 */
#ifndef WEATFOLDER_H
#define WEATFOLDER_H

#include <stdint.h>

struct WeatFolder {
	uint32_t at, next; /* the last chunk and the one after it */
	uint32_t depth; /* 0 outside, 1 in weat itself */
	int in;
};

/*
 * For the chunk at at: 1 when it is in the folder. The same chunk may be asked
 * about again.
 */
static inline int weat_folder(struct WeatFolder *f, uint32_t at, uint32_t name,
			      uint32_t word)
{
	uint32_t type = word & 0x7fu;

	if (at == f->at && at + (word >> 7 & 0x7ffffu) * 16u == f->next)
		return f->in;
	if (at != f->next)
		f->depth = 0;
	if (type == 1 && (f->depth || name == 0x74616577u))
		f->depth++;
	f->in = f->depth != 0;
	if (type == 0 && f->depth)
		f->depth--;
	f->at = at;
	f->next = at + (word >> 7 & 0x7ffffu) * 16u;
	return f->in;
}
#endif
