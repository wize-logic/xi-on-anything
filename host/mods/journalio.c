/*
 * The game's logs for the journal screens. See journalio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The mission and quest lists are the game's own objects,
 * loaded at UI start from the language's list files (0x1022eeb0,
 * 0x10230ae0): +4 count, +8 word ids, +0xc the titles' string table.
 *
 * Which entries go under Current and Completed is the game's code: its
 * list windows call these with only their list number at +0x6c, so a
 * scratch object with that number asks the same question.
 *  - missions: current entry 0x1022f6b0, completed 0x1022fab0(entry)
 *  - quests: current 0x102335d0(entry), completed 0x10233660(entry)
 * Descriptions are loaded by the windows on demand; these read the same
 * entry of the same file.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "gwin.h"
#include "journalio.h"
#include "../svc/res.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_LOG_READY) && defined(FFXI_MODS_LOG_NATION)
#define LOG 1
#endif
#if defined(LOG) && defined(FFXI_MODS_MISSION_LISTS) &&                      \
	defined(FFXI_MODS_MISSION_NOW) && defined(FFXI_MODS_MISSION_DONE) && \
	defined(FFXI_MODS_EXPANSION) && defined(FFXI_MODS_EXPANSION_BITS) && \
	defined(FFXI_MODS_ROV_NOW)
#define MISSIONS 1
#endif
#if defined(LOG) && defined(FFXI_MODS_QUEST_LISTS) && \
	defined(FFXI_MODS_QUEST_NOW) && defined(FFXI_MODS_QUEST_DONE)
#define QUESTS 1
#endif
#if defined(FFXI_MODS_ROE) && defined(FFXI_MODS_UNITY_FLAGS) && \
	defined(FFXI_MODS_UNITY_POINTS)
#define TOTALS 1
#endif
#if defined(FFXI_MODS_KI_LIST) && defined(FFXI_MODS_KI_OWNED) && \
	defined(FFXI_MODS_KI_SEEN) && defined(FFXI_MODS_KI_EXAMINE)
#define KEY_ITEMS 1
#endif

enum {
	LIST_SIZE = 0x94, /* one list object */
	L_COUNT = 0x04,
	L_IDS = 0x08,
	L_TITLES = 0x0c, /* string table: +0 count, +0xc offsets, +0x10 base */
	THIS_LIST = 0x6c, /* a list window's list number */
	MAX_ENTRIES = 4096,
};

/* The language's list file of each list (0x1025cc90's index). */
static const uint8_t MISSION_FILES[JIO_MISSION_LISTS] = {
	0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x50,
	0x51, 0x55, 0x56, 0x57, 0x52, 0x53, 0x54,
};
/* 0x10230b86 */
static const uint8_t QUEST_FILES[JIO_QUEST_AREAS] = {
	0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x58, 0x59,
};

#if defined(MISSIONS) || defined(QUESTS) || defined(KEY_ITEMS)
/* A game string at a into out. */
static int copy_text(uint32_t a, char *out, int cap)
{
	int k = 0;

	if (cap <= 0)
		return 0;
	while (a && k < cap - 1 && xi_mapped(a + (uint32_t)k, 1) &&
	       rd8(a + (uint32_t)k)) {
		out[k] = (char)rd8(a + (uint32_t)k);
		++k;
	}
	out[k] = 0;
	return a != 0;
}

/* Entry i's title in a string table (0x10230500). */
static int table_text(uint32_t t, int i, char *out, int cap)
{
	uint32_t offs, base;

	if (cap > 0)
		out[0] = 0;
	if (!xi_mapped(t, 0x14) || i < 0 || i >= (int)rd32(t))
		return 0;
	offs = rd32(t + 0xc);
	base = rd32(t + 0x10);
	if (!offs || !xi_mapped(offs + (uint32_t)i * 4, 4))
		return 0;
	return copy_text(base + rd32(offs + (uint32_t)i * 4), out, cap);
}
#endif

#if defined(MISSIONS) || defined(QUESTS)
static int list_count(uint32_t l)
{
	int n;

	if (!xi_mapped(l, LIST_SIZE))
		return 0;
	n = (int)rd32(l + L_COUNT);
	return n > 0 && n < MAX_ENTRIES ? n : 0;
}

/* The scratch list window the game's list code reads its number from. */
static uint32_t asker(int list)
{
	static uint32_t self;

	if (!self)
		self = gheap_alloc(0x80, 1);
	if (self)
		wr32(self + THIS_LIST, (uint32_t)list);
	return self;
}

static int ask(uint32_t fn, int list, int nargs, uint32_t arg)
{
	uint32_t self = asker(list);

	if (!self)
		return 0;
	return (int)guest_thiscall(fn, self, (unsigned int)nargs, &arg);
}
#endif

/* --- the list files, for the descriptions ------------------------------- */

#if defined(FFXI_MODS_FILE_ID)
struct msg_file {
	uint32_t fid;
	uint8_t *data;
	size_t size;
	uint32_t count, idx, stride;
};

enum { NFILES = 32 };
static struct msg_file g_files[NFILES];
static int g_nfiles;

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	       (uint32_t)p[3] << 24;
}

/* A d_msg file, read once and kept. */
static struct msg_file *msg_file(uint32_t fid)
{
	struct msg_file *m;
	size_t n = 0;
	uint8_t *d;

	for (int i = 0; i < g_nfiles; ++i)
		if (g_files[i].fid == fid)
			return g_files[i].data ? &g_files[i] : NULL;
	if (g_nfiles == NFILES)
		return NULL;
	m = &g_files[g_nfiles++];
	memset(m, 0, sizeof(*m));
	m->fid = fid;
	d = res_file_read(fid, &n);
	if (!d)
		return NULL;
	if (n < 0x40 || memcmp(d, "d_msg", 5)) {
		free(d);
		return NULL;
	}
	if ((d[0x0a] | d[0x0b] << 8) == 1)
		for (size_t i = 0x40; i < n; ++i)
			d[i] ^= 0xff;
	m->idx = le32(d + 0x1c);
	m->stride = le32(d + 0x20);
	m->count = le32(d + 0x28);
	if (m->count > n / 4)
		m->count = 0;
	m->data = d;
	m->size = n;
	return m;
}

/* Text sub-string sub of entry i, or NULL. */
static const char *msg_text(struct msg_file *m, uint32_t i, int sub)
{
	size_t o, s, k, at, kind;
	const uint8_t *e;

	if (!m || i >= m->count)
		return NULL;
	if (m->idx) {
		if (0x40 + (size_t)i * 8 + 8 > m->size)
			return NULL;
		o = le32(m->data + 0x40 + i * 8) + 0x40 + (size_t)m->idx;
		s = le32(m->data + 0x44 + i * 8);
	} else {
		o = 0x40 + (size_t)i * m->stride;
		s = m->stride;
	}
	if (o >= m->size)
		return NULL;
	if (o + s > m->size)
		s = m->size - o;
	e = m->data + o;
	if (s < 12)
		return NULL;
	k = le32(e);
	if (k <= (size_t)sub || 4 + k * 8 > s)
		return NULL;
	at = le32(e + 4 + (size_t)sub * 8);
	kind = le32(e + 8 + (size_t)sub * 8);
	if (kind != 0 || at + 0x1c >= s ||
	    !memchr(e + at + 0x1c, 0, s - at - 0x1c))
		return NULL;
	return (const char *)e + at + 0x1c;
}

#endif

#if defined(FFXI_MODS_FILE_ID)
/*
 * A description, with each full-width space (81 40) as two spaces: the
 * game draws it as a blank two letters wide, and the lines of some
 * descriptions start with one. Other two-byte letters, the game's 7F
 * codes and its FD .. FD phrases pass through whole.
 */
static void copy_desc(const char *in, char *out, int cap)
{
	const uint8_t *s = (const uint8_t *)in;
	int k = 0;

	while (*s && k < cap - 2) {
		if (s[0] == 0x81 && s[1] == 0x40) {
			out[k++] = ' ';
			out[k++] = ' ';
			s += 2;
		} else if (s[0] == 0xfd) {
			do
				out[k++] = (char)*s++;
			while (*s && *s != 0xfd && k < cap - 2);
			if (*s == 0xfd && k < cap - 2)
				out[k++] = (char)*s++;
		} else if (((s[0] >= 0x81 && s[0] <= 0x9f) ||
			    (s[0] >= 0xe0 && s[0] <= 0xfc)) &&
			   s[1]) {
			out[k++] = (char)*s++;
			out[k++] = (char)*s++;
		} else {
			out[k++] = (char)*s++;
		}
	}
	out[k] = 0;
}
#endif

/* Field 2 of entry i of the language's list file `file`. */
static int entry_text(int file, int i, char *out, int cap)
{
#if defined(FFXI_MODS_FILE_ID)
	uint32_t arg = (uint32_t)file,
		 fid = guest_call(FFXI_MODS_FILE_ID, 1, &arg);
	const char *t = i >= 0 ? msg_text(msg_file(fid), (uint32_t)i, 2) : NULL;

	if (cap > 0)
		out[0] = 0;
	if (!t)
		return 0;
	copy_desc(t, out, cap);
	return 1;
#else
	(void)file;
	(void)i;
	if (cap > 0)
		out[0] = 0;
	return 0;
#endif
}

/* --- the logs ------------------------------------------------------------ */

int jio_ready(void)
{
#if defined(LOG)
	return 1;
#else
	return 0;
#endif
}

int jio_log_ready(void)
{
#if defined(LOG)
	return rd8(FFXI_MODS_LOG_READY) != 0;
#else
	return 0;
#endif
}

int jio_nation(void)
{
#if defined(LOG)
	return (int)rd8(FFXI_MODS_LOG_NATION);
#else
	return 0;
#endif
}

/* --- missions ------------------------------------------------------------ */

#if defined(MISSIONS)
static uint32_t mission_list(int list)
{
	return list >= 0 && list < JIO_MISSION_LISTS ?
		       FFXI_MODS_MISSION_LISTS + (uint32_t)list * LIST_SIZE :
		       0;
}
#endif

int jio_mission_shown(int list)
{
#if defined(MISSIONS)
	enum { TVR = 11, TVR_OPENS = 0x154 }; /* 0x1022ff6c */
	uint32_t bit;

	if (list < 0 || list >= JIO_MISSION_LISTS)
		return 0;
	if (list < 3)
		return 1;
	bit = rd8(FFXI_MODS_EXPANSION_BITS + (uint32_t)list);
	if (!(guest_call(FFXI_MODS_EXPANSION, 1, &bit) & 0xff))
		return 0;
	return list != TVR || rd32(FFXI_MODS_ROV_NOW) >= TVR_OPENS;
#else
	(void)list;
	return 0;
#endif
}

int jio_mission_count(int list)
{
#if defined(MISSIONS)
	return list_count(mission_list(list));
#else
	(void)list;
	return 0;
#endif
}

int jio_mission_current(int list)
{
#if defined(MISSIONS)
	if (!jio_mission_count(list))
		return JIO_NONE;
	return ask(FFXI_MODS_MISSION_NOW, list, 0, 0);
#else
	(void)list;
	return JIO_NONE;
#endif
}

int jio_mission_done(int list, int entry)
{
#if defined(MISSIONS)
	if (entry < 0 || entry >= jio_mission_count(list))
		return 0;
	return ask(FFXI_MODS_MISSION_DONE, list, 1, (uint32_t)entry) & 0xff;
#else
	(void)list;
	(void)entry;
	return 0;
#endif
}

int jio_mission_title(int list, int entry, char *out, int cap)
{
#if defined(MISSIONS)
	uint32_t l = mission_list(list);

	return l && table_text(l + L_TITLES, entry, out, cap);
#else
	(void)list;
	(void)entry;
	if (cap > 0)
		out[0] = 0;
	return 0;
#endif
}

int jio_mission_text(int list, int entry, char *out, int cap)
{
	if (list < 0 || list >= JIO_MISSION_LISTS) {
		if (cap > 0)
			out[0] = 0;
		return 0;
	}
	return entry_text(MISSION_FILES[list], entry, out, cap);
}

/* --- quests -------------------------------------------------------------- */

#if defined(QUESTS)
static uint32_t quest_list(int area)
{
	return area >= 0 && area < JIO_QUEST_AREAS ?
		       FFXI_MODS_QUEST_LISTS + (uint32_t)area * LIST_SIZE :
		       0;
}
#endif

int jio_quest_count(int area)
{
#if defined(QUESTS)
	return list_count(quest_list(area));
#else
	(void)area;
	return 0;
#endif
}

int jio_quest_current(int area, int entry)
{
#if defined(QUESTS)
	if (entry < 0 || entry >= jio_quest_count(area))
		return 0;
	return ask(FFXI_MODS_QUEST_NOW, area, 1, (uint32_t)entry) & 0xff;
#else
	(void)area;
	(void)entry;
	return 0;
#endif
}

int jio_quest_done(int area, int entry)
{
#if defined(QUESTS)
	if (entry < 0 || entry >= jio_quest_count(area))
		return 0;
	return ask(FFXI_MODS_QUEST_DONE, area, 1, (uint32_t)entry) & 0xff;
#else
	(void)area;
	(void)entry;
	return 0;
#endif
}

int jio_quest_title(int area, int entry, char *out, int cap)
{
#if defined(QUESTS)
	uint32_t l = quest_list(area);

	return l && table_text(l + L_TITLES, entry, out, cap);
#else
	(void)area;
	(void)entry;
	if (cap > 0)
		out[0] = 0;
	return 0;
#endif
}

int jio_quest_text(int area, int entry, char *out, int cap)
{
	if (area < 0 || area >= JIO_QUEST_AREAS) {
		if (cap > 0)
			out[0] = 0;
		return 0;
	}
	return entry_text(QUEST_FILES[area], entry, out, cap);
}

/* --- the Quests window's figures ---------------------------------------- */

/*
 * The block the Records of Eminence packets fill (2026-12-03 0x10481680),
 * as the Quests window reads it (0x10234c70, 0x102350a0).
 */
enum {
	R_SPARKS = 0x000, /* & 0xffffff, with F_SPARKS */
	R_DEEDS = 0x004, /* the whole dword, with F_SPARKS (0x10232280) */
	R_PLAUDITS = 0x006, /* word */
	R_OBJECTIVES = 0x010, /* 30 dwords, id & 0xfff */
	R_EXTRA1 = 0x0b8, /* two more objectives count when set */
	R_VANABOUT = 0x0bc, /* 20 dwords, id & 0xfff */
	R_EXTRA2 = 0x10c,
	R_COMPLETED = 0x110, /* 0x173 bytes of bits, with F_COMPLETED */
	R_FLAGS = 0x31c,
	F_SPARKS = 1,
	F_OBJECTIVES = 2,
	F_COMPLETED = 4,
	OBJECTIVES = 30,
	VANABOUT = 20,
	COMPLETED_BYTES = 0x173,
	ID_MASK = 0xfff,
	ACCOLADES_SHIFT = 10,
	ACCOLADES_MASK = 0x1ffff,
};

int jio_totals(struct jio_totals *t)
{
#if defined(TOTALS)
	uint32_t r = FFXI_MODS_ROE, f = rd32(r + R_FLAGS);

	memset(t, 0, sizeof(*t));
	if (f & F_SPARKS) {
		t->sparks = rd32(r + R_SPARKS) & 0xffffff;
		t->deeds = rd32(r + R_DEEDS);
	}
	t->plaudits = rd16(r + R_PLAUDITS);
	if (f & F_OBJECTIVES)
		for (int i = 0; i < OBJECTIVES; ++i)
			t->roe_now +=
				(rd32(r + R_OBJECTIVES + (uint32_t)i * 4) &
				 ID_MASK) != 0;
	t->roe_now += (rd32(r + R_EXTRA1) & ID_MASK) != 0;
	t->roe_now += (rd32(r + R_EXTRA2) & ID_MASK) != 0;
	t->roe_max = OBJECTIVES;
	if (f & F_OBJECTIVES)
		for (int i = 0; i < VANABOUT && !t->vanabout; ++i)
			t->vanabout = (rd32(r + R_VANABOUT + (uint32_t)i * 4) &
				       ID_MASK) != 0;
	if (f & F_COMPLETED)
		for (uint32_t i = 0; i < COMPLETED_BYTES; ++i)
			for (uint8_t b = rd8(r + R_COMPLETED + i); b;
			     b &= (uint8_t)(b - 1))
				++t->completed;
	if (rd8(FFXI_MODS_UNITY_FLAGS) & 1)
		t->accolades = rd32(FFXI_MODS_UNITY_POINTS) >> ACCOLADES_SHIFT &
			       ACCOLADES_MASK;
	return 1;
#else
	memset(t, 0, sizeof(*t));
	return 0;
#endif
}

int jio_accolades(uint32_t *n)
{
#if defined(FFXI_MODS_UNITY_FLAGS) && defined(FFXI_MODS_UNITY_POINTS)
	*n = 0;
	if (!(rd8(FFXI_MODS_UNITY_FLAGS) & 1))
		return 0;
	*n = rd32(FFXI_MODS_UNITY_POINTS) >> 10 & 0x1ffff;
	return 1;
#else
	*n = 0;
	return 0;
#endif
}

/* --- key items ----------------------------------------------------------- */

/*
 * The game's key item list, made on first use from the language's key
 * item file (2026-12-03 0x101556b0): +0 count, +4 word ids, +8 the names'
 * string table.
 */
enum { KI_COUNT = 0x0, KI_IDS = 0x4, KI_NAMES = 0x8, KI_WORDS = 0x80 };

#if defined(KEY_ITEMS)
static uint32_t ki_list(void)
{
	return guest_call(FFXI_MODS_KI_LIST, 0, NULL);
}

/*
 * The key item window draws each name with its first letter in capitals
 * (0x1025d8a0, 0x1011f180): a-z, and the game's accented letters
 * 0x85bf-0x85d5 and 0x85d7-0x85dd, move down by 0x20. Four other accented
 * letters have their own capitals.
 */
static void upper_first(char *s)
{
	enum { NPAIRS = 4 };
	static const uint16_t PAIRS[NPAIRS][2] = {
		{ 0x855c, 0x854c },
		{ 0x855a, 0x854a },
		{ 0x855e, 0x854e },
		{ 0x85de, 0x855f },
	};
	uint8_t *u = (uint8_t *)s;
	uint16_t c;

	if (u[0] >= 'a' && u[0] <= 'z') {
		u[0] = (uint8_t)(u[0] - 0x20);
		return;
	}
	if (u[0] != 0x85 || !u[1])
		return;
	c = (uint16_t)(u[0] << 8 | u[1]);
	if ((c >= 0x85bf && c <= 0x85d5) || (c >= 0x85d7 && c <= 0x85dd)) {
		u[1] = (uint8_t)(u[1] - 0x20);
		return;
	}
	for (int i = 0; i < NPAIRS; ++i)
		if (c == PAIRS[i][0])
			u[1] = (uint8_t)PAIRS[i][1];
}
#endif

int jio_ki_count(void)
{
#if defined(KEY_ITEMS)
	uint32_t l = ki_list();
	int n = l && xi_mapped(l, 0x1c) ? (int)rd32(l + KI_COUNT) : 0;

	return n > 0 && n < 0x10000 ? n : 0;
#else
	return 0;
#endif
}

int jio_ki_entry(int i, int *id, char *name, int cap)
{
#if defined(KEY_ITEMS)
	uint32_t l = ki_list(), ids;

	*id = -1;
	if (cap > 0)
		name[0] = 0;
	if (i < 0 || i >= jio_ki_count())
		return 0;
	ids = rd32(l + KI_IDS);
	if (ids && xi_mapped(ids + (uint32_t)i * 2, 2))
		*id = rd16(ids + (uint32_t)i * 2);
	table_text(l + KI_NAMES, i, name, cap);
	if (name[0] == '-')
		return 1;
	upper_first(name);
	return 0;
#else
	(void)i;
	*id = -1;
	if (cap > 0)
		name[0] = 0;
	return 0;
#endif
}

#if defined(KEY_ITEMS)
static int ki_bit(uint32_t table, int id)
{
	if (id < 0 || id >= KI_WORDS * 32)
		return 0;
	return rd32(table + (uint32_t)(id >> 5) * 4) >> (id & 31) & 1;
}
#endif

int jio_ki_owned(int id)
{
#if defined(KEY_ITEMS)
	return ki_bit(FFXI_MODS_KI_OWNED, id);
#else
	(void)id;
	return 0;
#endif
}

int jio_ki_seen(int id)
{
#if defined(KEY_ITEMS)
	return ki_bit(FFXI_MODS_KI_SEEN, id);
#else
	(void)id;
	return 0;
#endif
}

/*
 * 0x10098000(word, mask) is all the game's Examine Yes does (0x1022c750):
 * it sets the seen bit, then sends 0x64 with that table's 64 seen bytes.
 */
int jio_ki_examine(int id)
{
#if defined(KEY_ITEMS)
	uint32_t args[2];

	if (id < 0 || id >= KI_WORDS * 32 || !jio_ki_owned(id))
		return 0;
	args[0] = (uint32_t)id >> 5;
	args[1] = 1u << (id & 31);
	return guest_call(FFXI_MODS_KI_EXAMINE, 2, args) & 0xff;
#else
	(void)id;
	return 0;
#endif
}
