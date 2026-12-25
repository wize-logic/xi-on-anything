/*
 * The game's View House for the View House screen. See houseio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The View House input (0x10150300) takes Enter as event 5
 * and a row, and never reads its window, so a row runs without the
 * game's list open. Rows 1-3 and 8 open the house lists through
 * 0x101dc4d0; the rest open the bag window through 0x101dc630.
 *
 * The game greys rows as 0x101501b0 does, when the character is known:
 *  - Satchel: 0x100ec6a0() is false;
 *  - Sack and Wardrobes 2-8: 0x100ebb70(bag) is false, the bag read
 *    through the pointers at 0x10667ffc and 0x10668008 + 4 * k;
 *  - Safe 2: 0x100f99d0(character) is 0.
 */
#include <stdint.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "houseio.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_HOUSE_ROW) && defined(FFXI_MODS_HOUSE_CHAR) &&        \
	defined(FFXI_MODS_HOUSE_SATCHEL) && defined(FFXI_MODS_HOUSE_BAG) && \
	defined(FFXI_MODS_HOUSE_SAFE2) && defined(FFXI_MODS_HOUSE_SACK) &&  \
	defined(FFXI_MODS_HOUSE_WARDS)
#define HOUSE 1
#endif

enum { EV_ENTER = 5, ROW_SATCHEL = 4, ROW_SACK = 5, ROW_SAFE2 = 8 };

/*
 * Screen order. The game's View House rows are pictures; their full names
 * are in the help lines for moving an item there (1070-1084), and titles
 * are the storage list's short names (itmstora).
 */
static const struct hio_row ROWS[HIO_ROWS] = {
	{ 1, 1, 3, 1070, 640, 1 },	{ 8, 9, 181, 1071, 935, 1 },
	{ 2, 2, 37, 1072, 641, 1 },	{ 3, 4, 138, 1073, 642, 1 },
	{ 4, 5, 151, 1074, 680, 0 },	{ 5, 6, 158, 1075, 682, 0 },
	{ 6, 7, 166, 1076, 714, 0 },	{ 7, 8, 168, 1077, 801, 0 },
	{ 9, 10, 185, 1078, 990, 0 },	{ 10, 11, 186, 1079, 991, 0 },
	{ 11, 12, 187, 1080, 992, 0 },	{ 12, 13, 191, 1081, 1058, 0 },
	{ 13, 14, 192, 1082, 1059, 0 }, { 14, 15, 193, 1083, 1060, 0 },
	{ 15, 16, 194, 1084, 1061, 0 },
};

int hio_ready(void)
{
#if defined(HOUSE)
	return 1;
#else
	return 0;
#endif
}

const struct hio_row *hio_row(int i)
{
	return i >= 0 && i < HIO_ROWS ? &ROWS[i] : 0;
}

#if defined(HOUSE)
/* The bag a game pointer names, through two loads. -1 if unset. */
static int bag_at(uint32_t at)
{
	uint32_t p = rd32(at);

	return p && xi_mapped(p, 4) ? (int)rd32(p) : -1;
}

static int bag_ok(uint32_t at)
{
	uint32_t bag;
	int b = bag_at(at);

	if (b < 0)
		return 0;
	bag = (uint32_t)b;
	return guest_call(FFXI_MODS_HOUSE_BAG, 1, &bag) & 0xff;
}
#endif

int hio_grey(int i)
{
#if defined(HOUSE)
	uint32_t ch = rd32(FFXI_MODS_HOUSE_CHAR);
	int row;

	if (i < 0 || i >= HIO_ROWS || !ch)
		return 0;
	row = ROWS[i].row;
	if (row == ROW_SATCHEL)
		return !(guest_call(FFXI_MODS_HOUSE_SATCHEL, 0, 0) & 0xff);
	if (row == ROW_SACK)
		return !bag_ok(FFXI_MODS_HOUSE_SACK);
	if (row == ROW_SAFE2)
		return !guest_call(FFXI_MODS_HOUSE_SAFE2, 1, &ch);
	if (row > ROW_SAFE2)
		return !bag_ok(FFXI_MODS_HOUSE_WARDS +
			       4 * (uint32_t)(row - ROW_SAFE2 - 1));
	return 0;
#else
	(void)i;
	return 0;
#endif
}

int hio_open(int i)
{
#if defined(HOUSE)
	uint32_t a[2];

	if (i < 0 || i >= HIO_ROWS || hio_grey(i))
		return 0;
	a[0] = EV_ENTER;
	a[1] = (uint32_t)ROWS[i].row;
	guest_thiscall(FFXI_MODS_HOUSE_ROW, 0, 2, a);
	return 1;
#else
	(void)i;
	return 0;
#endif
}
