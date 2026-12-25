/*
 * Items: the game's Items window as a grid. See items.hpp.
 *
 * The bags are read from the game's containers every frame. Actions send
 * the packets the game's own item windows send: Drop (0x028), a move to
 * or from Inventory (0x029) and Auto-sort (0x03A). The server answers
 * with the bags' new contents, so nothing here changes them itself. Use
 * runs /item with <st>: like the game's Use (2026-12-03 0x101f4970) it
 * opens the sub-target cursor, then makes the same call (0x101f1930).
 * Manual Sort is the game's own window.
 *
 * The checks are the windows' own: equipped and bazaar items stay put,
 * a full bag takes nothing, and the Mog House bags move items only at
 * home. Labels and help lines are the client's (ROM/119/51.DAT).
 *
 * XI_MODS_FAKE_ITEMS=1 fills empty bags with copies of your inventory,
 * with stacks, one worn and one bazaar item, for testing on a server
 * that has none. Add "full" for a full Inventory and "home" to be at
 * home (XI_MODS_FAKE_ITEMS=full,home). Moves, drops and sorts then
 * change the copies at once; the packets still go out.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "items.hpp"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* item_t */
enum { IT_ID = 0x0, IT_COUNT = 0x4, IT_FLAGS = 0x8 };

enum {
	MAX_SLOTS = 80,
	INVENTORY = 0,
	RECYCLE = 17,
	/* item_t flags the game sets on worn and bazaar items */
	FLAG_WORN = 5,
	FLAG_LINKSHELL = 19,
	FLAG_BAZAAR = 25,
	/* ResItem flags */
	RARE = 0x8000,
	EX = 0x6040,
	/* how long a sent action holds its item, for the server to answer */
	HOLD_MS = 1500,
};

/*
 * The bags in the game's order (itmstora, then itmsort2's Recycling Bin),
 * by container. home: moves only inside the Mog House. note: the help
 * line the game shows for it (help table 55651).
 */
struct BagDef {
	int bag;
	const char *name;
	bool home;
	const char *note;
};

const BagDef BAGS[] = {
	{ INVENTORY, "Inventory", false, NULL },
	{ 1, "Mog Safe", true,
	  "View content of Mog Safe. Items can only be removed or stored when "
	  "inside your Mog House or Rent-a-Room." },
	{ 9, "Safe 2", true,
	  "View content of Mog Safe. Items can only be removed or stored when "
	  "inside your Mog House." },
	{ 2, "Storage", true,
	  "View content of Storage. Items can only be removed or stored when "
	  "inside your Mog House." },
	{ 4, "Mog Locker", true,
	  "View content of Mog Locker. Items can only be removed or stored "
	  "when inside your Mog House." },
	{ 5, "Satchel", false, NULL },
	{ 6, "Mog Sack", false, NULL },
	{ 7, "Mog Case", false, NULL },
	{ 8, "M.Ward.", false, NULL },
	{ 10, "M.Ward. 2", false, NULL },
	{ 11, "M.Ward. 3", false, NULL },
	{ 12, "M.Ward. 4", false, NULL },
	{ 13, "M.Ward. 5", false, NULL },
	{ 14, "M.Ward. 6", false, NULL },
	{ 15, "M.Ward. 7", false, NULL },
	{ 16, "M.Ward. 8", false, NULL },
	{ RECYCLE, "Recycling Bin", false,
	  "Display thrown-away items. They will disappear for good when you "
	  "change areas, log out, or disconnect." },
};

enum { NBAGS = (int)SDL_arraysize(BAGS) };

const char *const DROP_HELP =
	"Dispose of item. Most items will be placed in the recycle bin. If "
	"the recycle bin is full, the oldest item in the recycle bin will be "
	"deleted.";

const char *const JOBS[] = { "",    "WAR", "MNK", "WHM", "BLM", "RDM",
			     "THF", "PLD", "DRK", "BST", "BRD", "RNG",
			     "SAM", "NIN", "DRG", "SMN", "BLU", "COR",
			     "PUP", "DNC", "SCH", "GEO", "RUN" };

/* points */
const float TOP_H = 44, NOTE_H = 30, TILE = 56, ICON = 32, CARD_W = 220,
	    PAD = 8, KEY_H = 44, ROW_H = 46, CHIP_W = 96, PICK_H = 52;

const ImU32 LINE = IM_COL32(42, 42, 42, 255), LIT = IM_COL32(38, 38, 38, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    FAINT = IM_COL32(107, 107, 107, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    BLACK = IM_COL32(0, 0, 0, 255), AMBER = IM_COL32(224, 192, 96, 255),
	    NOTE_BG = IM_COL32(20, 20, 20, 255);

/* Body spot ids: kind * 1000 + a number. */
enum { K_TILE = 1, K_ACT, K_SORT, K_CHIP, K_ROW, K_PICK };
enum Act { A_USE, A_EQUIP, A_SWITCH, A_INVENTORY, A_DROP, NACTS };
enum Pick { P_LESS, P_MORE, P_CANCEL, P_OK };
enum Screen { SC_ITEMS, SC_BAGS };

struct Slot {
	int index;
	uint16_t id;
	uint32_t count;
	uint8_t flags;
	const ResItem *r;
};

struct BagNow {
	int max; /* slots, the gil slot left out; 0 for a bag not unlocked */
	int n;
	bool shown, locked;
	char tag[16];
};

/* A count being picked for a drop or a move. */
struct Picking {
	int act; /* A_DROP or A_INVENTORY (a move); -1 none */
	int bag, index, to;
	uint32_t n, max;
};

struct St {
	int screen = SC_ITEMS;
	int bag = 0; /* BAGS index shown, and the Bags screen's other bag */
	int other = -1;
	int sel = -1; /* the picked item's game index in the bag */
	int sel_of[NBAGS]; /* sel by bag, for the session */
	bool home = false;
	BagNow bags[NBAGS];
	Slot slots[2][MAX_SLOTS]; /* the bag shown; the Bags screen's other */
	int nslots[2] = {};
	Picking pick = { -1, 0, 0, 0, 0, 0 };
	/* the last item an action was sent for */
	int sent_bag = -1, sent_index = -1;
	Uint64 sent_at = 0;
	MenuList list;
	/* the left column */
	const char *side[NBAGS];
	const char *side_tags[NBAGS];
	int side_bag[NBAGS];
	int nside = 0;
	char crumb[64];
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void name_of(const ResItem *r, char *out, size_t n)
{
	int l = lang();

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void desc_of(const ResItem *r, char *out, size_t n)
{
	int l = lang();

	out[0] = 0;
	if (r)
		res_utf8(r->description[l][0] ? r->description[l] :
						r->description[!l],
			 (size_t)-1, out, n, 0);
}

/* --- XI_MODS_FAKE_ITEMS ---------------------------------------------------- */

enum { NCONTAINERS = 18 };

/* A bag's copy: raw is its size with the gil slot, as the game keeps it. */
struct FakeBag {
	Slot s[MAX_SLOTS];
	int n, raw;
};

struct Fake {
	bool on, full, home, built;
	FakeBag bag[NCONTAINERS];
} F;

void fake_env(void)
{
	static bool read;
	const char *v;

	if (read)
		return;
	read = true;
	v = getenv("XI_MODS_FAKE_ITEMS");
	F.on = v && v[0] && strcmp(v, "0") != 0;
	F.full = F.on && strstr(v, "full");
	F.home = F.on && strstr(v, "home");
}

int real_bag(int bag, Slot *out);
bool gear(const ResItem *r);

void fake_add(FakeBag *b, uint16_t id, uint32_t count, uint8_t flags)
{
	const ResItem *r = res_item(id);
	bool used[MAX_SLOTS + 1] = {};
	int i = 1;

	if (b->n >= MAX_SLOTS || b->n >= b->raw - 1 || !r)
		return;
	for (int k = 0; k < b->n; ++k)
		used[b->s[k].index] = true;
	while (i < b->raw && i <= MAX_SLOTS && used[i])
		++i;
	b->s[b->n++] = Slot{ i, id, count, flags, r };
}

const int WORN_BAGS[] = { 8, INVENTORY };

/* Copies of your inventory into the bags a test needs. */
void fake_build(void)
{
	static const struct {
		int bag, n, raw;
		bool gear;
	} FILL[] = { { 1, 8, 81, false }, { 5, 6, 81, false },
		     { 6, 5, 81, false }, { 7, 4, 81, false },
		     { 8, 6, 81, true },  { RECYCLE, 3, 11, false } };
	Slot src[MAX_SLOTS];
	int nsrc, at = 0;

	for (int b = 0; b < NCONTAINERS; ++b) {
		F.bag[b].raw = xi_game_container_max((uint32_t)b);
		F.bag[b].n = real_bag(b, F.bag[b].s);
	}
	nsrc = F.bag[INVENTORY].n;
	memcpy(src, F.bag[INVENTORY].s, sizeof(src));
	if (!nsrc)
		return;
	F.built = true;
	for (const auto &f : FILL) {
		FakeBag *b = &F.bag[f.bag];

		if (b->n)
			continue;
		b->raw = SDL_max(b->raw, f.raw);
		for (int k = 0; k < nsrc && b->n < f.n; ++k) {
			const Slot *s = &src[(at + k) % nsrc];
			uint32_t stack = s->r ? SDL_max(s->r->stack, 1) : 1;

			if (f.gear != gear(s->r))
				continue;
			fake_add(b, s->id, SDL_min(stack, 12u), 0);
		}
		at += f.n;
	}
	/* one worn piece and one in the bazaar */
	for (int b : WORN_BAGS) {
		FakeBag *fb = &F.bag[b];
		int k = 0;

		while (k < fb->n && !gear(fb->s[k].r))
			++k;
		if (k < fb->n) {
			fb->s[k].flags = FLAG_WORN;
			break;
		}
	}
	for (int k = 0; k < F.bag[INVENTORY].n; ++k)
		if (!F.bag[INVENTORY].s[k].flags) {
			F.bag[INVENTORY].s[k].flags = FLAG_BAZAAR;
			break;
		}
	for (int k = 0; F.full && F.bag[INVENTORY].n < F.bag[0].raw - 1; ++k)
		fake_add(&F.bag[INVENTORY], src[k % nsrc].id, 1, 0);
}

Slot *fake_slot(int bag, int index)
{
	FakeBag *b = &F.bag[bag];

	for (int k = 0; k < b->n; ++k)
		if (b->s[k].index == index)
			return &b->s[k];
	return NULL;
}

void fake_take(FakeBag *b, Slot *s, uint32_t n)
{
	s->count -= n;
	if (s->count)
		return;
	/* keep the order the items came in: it is the Recycling Bin's age */
	for (int k = (int)(s - b->s); k + 1 < b->n; ++k)
		b->s[k] = b->s[k + 1];
	--b->n;
}

void fake_put(int bag, uint16_t id, uint32_t n)
{
	FakeBag *b = &F.bag[bag];
	const ResItem *r = res_item(id);
	uint32_t stack = r ? SDL_max(r->stack, 1) : 1;

	for (int k = 0; k < b->n; ++k)
		if (b->s[k].id == id && !b->s[k].flags &&
		    b->s[k].count + n <= stack) {
			b->s[k].count += n;
			return;
		}
	/* the Recycling Bin drops its oldest when full */
	if (bag == RECYCLE && b->n >= b->raw - 1 && b->n) {
		for (int k = 1; k < b->n; ++k)
			b->s[k - 1] = b->s[k];
		--b->n;
	}
	fake_add(b, id, n, 0);
}

void fake_move(int from, int index, int to, uint32_t n)
{
	Slot *s = fake_slot(from, index);
	uint16_t id;

	if (!s || !n || n > s->count)
		return;
	id = s->id;
	fake_take(&F.bag[from], s, n);
	fake_put(to, id, n);
}

int by_id(const void *pa, const void *pb)
{
	const Slot *a = (const Slot *)pa, *b = (const Slot *)pb;

	return a->id != b->id ? a->id - b->id : a->index - b->index;
}

void fake_sort(int bag)
{
	FakeBag *b = &F.bag[bag];

	qsort(b->s, (size_t)b->n, sizeof(b->s[0]), by_id);
	for (int k = 0; k < b->n; ++k)
		b->s[k].index = k + 1;
}

bool fake(void)
{
	fake_env();
	if (F.on && !F.built)
		fake_build();
	return F.on && F.built;
}

/* --- reading the bags ---------------------------------------------------- */

int bag_raw(int bag)
{
	return fake() ? F.bag[bag].raw : xi_game_container_max((uint32_t)bag);
}

int bag_count(int bag)
{
	return fake() ? F.bag[bag].n : xi_game_container_count((uint32_t)bag);
}

int read_bag(int bag, Slot *out)
{
	if (fake()) {
		memcpy(out, F.bag[bag].s, sizeof(Slot) * (size_t)F.bag[bag].n);
		return F.bag[bag].n;
	}
	return real_bag(bag, out);
}

int real_bag(int bag, Slot *out)
{
	int max = xi_game_container_max((uint32_t)bag), n = 0;

	for (int i = 1; i < max && i <= MAX_SLOTS; ++i) {
		uint32_t it =
			xi_game_container_item((uint32_t)bag, (uint32_t)i);
		uint16_t id = it ? xi_game_rd16(it + IT_ID) : 0;

		if (!id || id == 0xffff)
			continue;
		out[n].index = i;
		out[n].id = id;
		out[n].count = xi_game_rd32(it + IT_COUNT);
		out[n].flags = xi_game_rd8(it + IT_FLAGS);
		out[n].r = res_item(id);
		++n;
	}
	return n;
}

void read_bags(void)
{
	int own = 0;

	S.home = (mods_mog_house(&own) && own) || (fake() && F.home);
	S.nside = 0;
	for (int k = 0; k < NBAGS; ++k) {
		BagNow *b = &S.bags[k];
		int max = bag_raw(BAGS[k].bag);

		/* slot 0 is the gil slot; a bag of 1 or less is not unlocked */
		b->max = max > 1 ? max - 1 : 0;
		b->shown = b->max > 0;
		b->n = b->shown ? bag_count(BAGS[k].bag) : 0;
		b->locked = (BAGS[k].home && !S.home) ||
			    !mods_wardrobe_open(BAGS[k].bag);
		snprintf(b->tag, sizeof(b->tag), "%d/%d", b->n, b->max);
		if (!b->shown)
			continue;
		S.side[S.nside] = BAGS[k].name;
		S.side_tags[S.nside] = b->tag;
		S.side_bag[S.nside] = k;
		++S.nside;
	}
	if (!S.bags[S.bag].shown)
		S.bag = 0;
	if (S.other >= 0 && !S.bags[S.other].shown)
		S.other = -1;
	if (S.other < 0)
		for (int k = 1; k < NBAGS && S.other < 0; ++k)
			if (S.bags[k].shown)
				S.other = k;
}

const Slot *slot_at(int pane, int index)
{
	for (int i = 0; i < S.nslots[pane]; ++i)
		if (S.slots[pane][i].index == index)
			return &S.slots[pane][i];
	return NULL;
}

/* --- what may be done ---------------------------------------------------- */

bool gear(const ResItem *r)
{
	return r && (r->kind == RES_ITEM_WEAPON || r->kind == RES_ITEM_ARMOR);
}

bool worn(const Slot *s)
{
	return s->flags == FLAG_WORN || s->flags == FLAG_LINKSHELL;
}

/* An action sent for it is still waiting on the server. */
bool held(int bag, int index)
{
	return bag == S.sent_bag && index == S.sent_index &&
	       SDL_GetTicks() - S.sent_at < HOLD_MS;
}

void sent(int bag, int index)
{
	S.sent_bag = bag;
	S.sent_index = index;
	S.sent_at = SDL_GetTicks();
}

bool usable(const Slot *s, int bag)
{
	const ResItem *r = s->r;

	if (!r)
		return false;
	/* enchanted gear is used while worn */
	if (gear(r))
		return r->max_charges > 0 && worn(s);
	return r->kind == RES_ITEM_USABLE && bag == INVENTORY;
}

bool full(int k)
{
	return S.bags[k].n >= S.bags[k].max;
}

/* A move of s from bag k to bag to (BAGS indexes). */
bool can_move(const Slot *s, int k, int to)
{
	return s && !s->flags && !S.bags[k].locked && !S.bags[to].locked &&
	       to != k && BAGS[to].bag != RECYCLE && !full(to) &&
	       !held(BAGS[k].bag, s->index);
}

bool act_on(int a, const Slot *s, int k)
{
	int bag = BAGS[k].bag;

	if (!s || held(bag, s->index))
		return false;
	switch (a) {
	case A_USE:
		return usable(s, bag);
	case A_EQUIP:
		return gear(s->r) && !S.bags[k].locked;
	case A_SWITCH:
		return true;
	case A_INVENTORY:
		return can_move(s, k, 0);
	case A_DROP:
		return bag == INVENTORY && !s->flags;
	default:
		return false;
	}
}

/* The actions the card offers for a bag, in order. */
int card_acts(int k, const Slot *s, int *out)
{
	int n = 0;

	if (BAGS[k].bag == RECYCLE) {
		out[n++] = A_INVENTORY;
		return n;
	}
	out[n++] = s && gear(s->r) ? A_EQUIP : A_USE;
	out[n++] = BAGS[k].bag == INVENTORY ? A_SWITCH : A_INVENTORY;
	if (BAGS[k].bag == INVENTORY)
		out[n++] = A_DROP;
	return n;
}

const char *act_name(int a)
{
	static const char *const N[NACTS] = { "Use", "Equipment", "Switch",
					      "Inventory", "Drop" };

	return N[a];
}

void start_pick(int act, int k, const Slot *s, int to)
{
	S.pick.act = act;
	S.pick.bag = BAGS[k].bag;
	S.pick.index = s->index;
	S.pick.to = to >= 0 ? BAGS[to].bag : -1;
	S.pick.max = s->count;
	/* the game's count picker starts at 1 (2026-12-03 0x101dce2f) */
	S.pick.n = 1;
}

void send_pick(void)
{
	Picking *p = &S.pick;

	if (p->act == A_DROP) {
		if (mods_item_drop(p->bag, p->index, (int)p->n) && !fake())
			sent(p->bag, p->index);
		if (fake())
			fake_move(p->bag, p->index, RECYCLE, p->n);
	} else if (p->act == A_INVENTORY) {
		if (mods_item_move(p->bag, p->index, p->to, (int)p->n) &&
		    !fake())
			sent(p->bag, p->index);
		if (fake())
			fake_move(p->bag, p->index, p->to, p->n);
	}
	p->act = -1;
}

/* A move of the whole of a single item; a stack asks for a count. */
void move(int k, const Slot *s, int to)
{
	if (!can_move(s, k, to))
		return;
	if (s->count > 1) {
		start_pick(A_INVENTORY, k, s, to);
		return;
	}
	if (mods_item_move(BAGS[k].bag, s->index, BAGS[to].bag, 1) && !fake())
		sent(BAGS[k].bag, s->index);
	if (fake())
		fake_move(BAGS[k].bag, s->index, BAGS[to].bag, 1);
}

/* The game's Use always asks for a target, even yours. */
void use(const Slot *s)
{
	char line[96];
	int l = lang();
	const char *name = s->r->name[l][0] ? s->r->name[l] : s->r->name[!l];

	snprintf(line, sizeof(line), "/item \"%s\" <st>", name);
	xi_chat_queue(1, line);
	sent(BAGS[S.bag].bag, s->index);
}

/* --- drawing ------------------------------------------------------------- */

void icon(ImDrawList *dl, uint16_t id, ImVec2 a, float size, bool dim)
{
	ImTextureID t = id ? mod_item_icon(id) : 0;

	if (t)
		dl->AddImage(ImTextureRef(t), a, ImVec2(a.x + size, a.y + size),
			     ImVec2(0, 0), ImVec2(1, 1),
			     dim ? IM_COL32(255, 255, 255, 90) :
				   IM_COL32_WHITE);
	else
		dl->AddRect(a, ImVec2(a.x + size, a.y + size), MOD_KEY_EDGE, 0,
			    0, P(1));
}

/* Wrapped text; returns its height. */
float wrapped(ImDrawList *dl, float size, ImVec2 at, float w, ImU32 col,
	      const char *t)
{
	ImFont *f = mod_font(0);

	dl->AddText(f, size, at, col, t, NULL, w);
	return f->CalcTextSizeA(size, FLT_MAX, w, t).y;
}

void tags_of(const Slot *s, char *out, size_t n)
{
	const ResItem *r = s->r;
	size_t at = 0;
	uint32_t all = 0;

	out[0] = 0;
#define ADD(...)                                                               \
	do {                                                                   \
		if (at < n)                                                    \
			at += (size_t)snprintf(out + at, n - at, "%s",         \
					       at ? " · " : "");               \
		if (at < n)                                                    \
			at += (size_t)snprintf(out + at, n - at, __VA_ARGS__); \
	} while (0)
	if (s->count > 1)
		ADD("x%u", (unsigned)s->count);
	if (r && r->flags & RARE)
		ADD("Rare");
	if (r && (r->flags & EX) == EX)
		ADD("Ex");
	if (gear(r) && r->level)
		ADD("Lv. %d", r->level);
	for (int j = 1; j < (int)SDL_arraysize(JOBS); ++j)
		all |= 1u << j;
	if (gear(r) && (r->jobs & all) == all)
		ADD("All Jobs");
	if (worn(s))
		ADD("Equipped");
	else if (s->flags == FLAG_BAZAAR)
		ADD("Bazaar");
#undef ADD
}

/* The jobs, when not all of them: on their own lines, as they run long. */
void jobs_of(const ResItem *r, char *out, size_t n)
{
	size_t at = 0;
	uint32_t all = 0;

	out[0] = 0;
	for (int j = 1; j < (int)SDL_arraysize(JOBS); ++j)
		all |= 1u << j;
	if (!gear(r) || (r->jobs & all) == all)
		return;
	for (int j = 1; j < (int)SDL_arraysize(JOBS) && at < n; ++j)
		if (r->jobs >> j & 1)
			at += (size_t)snprintf(out + at, n - at, "%s%s",
					       at ? " " : "", JOBS[j]);
}

float top_bar(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const BagNow *bn = &S.bags[S.bag];
	char count[24];
	float y = a.y + (P(TOP_H) - text_h(15)) / 2, kw = P(104);
	bool off = bn->locked || !bn->n;

	snprintf(count, sizeof(count), "%d / %d", bn->n, bn->max);
	mod_text(dl, true, P(15), ImVec2(a.x + P(PAD), y), P(180), WHITE,
		 BAGS[S.bag].name);
	menu_list_caps(&S.list, dl, ImVec2(a.x + P(PAD) + P(184), y + P(3)),
		       P(80), bn->n >= bn->max ? AMBER : DIM, count);
	/* the game's sort menu: itmsortw */
	menu_list_body_key(&S.list, dl, K_SORT * 1000 + 1, -1,
			   ImVec2(b.x - kw - P(4), a.y + P(4)),
			   ImVec2(b.x - P(4), a.y + P(TOP_H) - P(4)),
			   "Manual Sort", false, BAGS[S.bag].bag == RECYCLE);
	menu_list_body_key(&S.list, dl, K_SORT * 1000, -1,
			   ImVec2(b.x - 2 * kw - P(8), a.y + P(4)),
			   ImVec2(b.x - kw - P(8), a.y + P(TOP_H) - P(4)),
			   "Auto-sort", false, off);
	dl->AddLine(ImVec2(a.x, a.y + P(TOP_H)), ImVec2(b.x, a.y + P(TOP_H)),
		    LINE, P(1));
	return a.y + P(TOP_H);
}

float note_bar(ImDrawList *dl, ImVec2 a, float right, const char *t)
{
	float h = P(NOTE_H) + P(14);

	dl->AddRectFilled(a, ImVec2(right, a.y + h), NOTE_BG);
	dl->PushClipRect(a, ImVec2(right, a.y + h), true);
	wrapped(dl, P(11), ImVec2(a.x + P(PAD), a.y + P(5)),
		right - a.x - 2 * P(PAD), INK, t);
	dl->PopClipRect();
	dl->AddLine(ImVec2(a.x, a.y + h), ImVec2(right, a.y + h), LINE, P(1));
	return a.y + h;
}

void grid(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	int cols = SDL_max(1, (int)((b.x - a.x - P(PAD)) / P(TILE)));
	float tw = (b.x - a.x - P(PAD)) / (float)cols, y0;
	int rows = (S.nslots[0] + cols - 1) / cols;
	float scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
					   (float)rows * tw + P(PAD), false);

	dl->PushClipRect(a, b, true);
	y0 = a.y + P(PAD) / 2 - scroll;
	if (!S.nslots[0])
		mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), a.y + P(PAD)),
			 b.x - a.x, DIM, "-");
	for (int i = 0; i < S.nslots[0]; ++i) {
		const Slot *s = &S.slots[0][i];
		ImVec2 ta(a.x + P(PAD) / 2 + tw * (float)(i % cols),
			  y0 + tw * (float)(i / cols));
		ImVec2 tb(ta.x + tw - P(4), ta.y + tw - P(4));
		bool lit = s->index == S.sel;
		float is = SDL_min(P(ICON), tw - P(12));
		char n[12];

		if (tb.y < a.y || ta.y > b.y)
			continue;
		if (lit || menu_list_body_pressed(&S.list,
						  K_TILE * 1000 + s->index, -1))
			dl->AddRectFilled(ta, tb, lit ? LIT : MOD_KEY_BG_DOWN);
		dl->AddRect(ta, tb, lit ? WHITE : LINE, 0, 0, P(1));
		icon(dl, s->id,
		     ImVec2((ta.x + tb.x - is) / 2, (ta.y + tb.y - is) / 2), is,
		     held(BAGS[S.bag].bag, s->index));
		if (s->count > 1) {
			snprintf(n, sizeof(n), "%u", (unsigned)s->count);
			mod_text(dl, true, P(11),
				 ImVec2(tb.x - P(30), tb.y - text_h(11) - P(2)),
				 P(28), WHITE, n);
		}
		menu_list_body_spot(&S.list, K_TILE * 1000 + s->index, -1, ta,
				    tb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* The count row: - n / max +, then Cancel and the action. */
void picker(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *ok)
{
	char t[24];
	float k = P(KEY_H), gap = P(6), y = b.y - 2 * k - gap;

	snprintf(t, sizeof(t), "%u / %u", (unsigned)S.pick.n,
		 (unsigned)S.pick.max);
	menu_list_body_key(&S.list, dl, K_PICK * 1000 + P_LESS, -1,
			   ImVec2(a.x, y), ImVec2(a.x + k, y + k), "-", false,
			   S.pick.n <= 1);
	mod_text(dl, true, P(14), ImVec2(a.x + k, y + (k - text_h(14)) / 2),
		 b.x - a.x - 2 * k, WHITE, t, true);
	menu_list_body_key(&S.list, dl, K_PICK * 1000 + P_MORE, -1,
			   ImVec2(b.x - k, y), ImVec2(b.x, y + k), "+", false,
			   S.pick.n >= S.pick.max);
	y += k + gap;
	menu_list_body_key(&S.list, dl, K_PICK * 1000 + P_CANCEL, -1,
			   ImVec2(a.x, y), ImVec2((a.x + b.x - gap) / 2, y + k),
			   "Cancel", false, false);
	menu_list_body_key(&S.list, dl, K_PICK * 1000 + P_OK, -1,
			   ImVec2((a.x + b.x + gap) / 2, y), ImVec2(b.x, y + k),
			   ok, true, false);
}

void card(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Slot *s = slot_at(0, S.sel);
	char name[64], tags[128], jobs[128], desc[512];
	float x = a.x + P(PAD), w = b.x - a.x - 2 * P(PAD), y = a.y + P(PAD);
	float is = P(36), k = P(KEY_H), gap = P(6);
	int acts[4], n;

	dl->AddLine(ImVec2(a.x, a.y), ImVec2(a.x, b.y), LINE, P(1));
	if (!s) {
		mod_text(dl, false, P(13), ImVec2(x, y), w, DIM, "-");
		return;
	}
	name_of(s->r, name, sizeof(name));
	tags_of(s, tags, sizeof(tags));
	jobs_of(s->r, jobs, sizeof(jobs));
	desc_of(s->r, desc, sizeof(desc));
	icon(dl, s->id, ImVec2(x, y), is, false);
	mod_text(dl, true, P(14), ImVec2(x + is + P(8), y), w - is - P(8),
		 WHITE, name[0] ? name : "?");
	mod_text(dl, false, P(11), ImVec2(x + is + P(8), y + text_h(14) + P(4)),
		 w - is - P(8), DIM, tags);
	y += is + P(8);
	if (jobs[0])
		y += wrapped(dl, P(12), ImVec2(x, y), w, DIM, jobs) + P(6);
	if (S.pick.act >= 0) {
		float top = b.y - P(PAD) - 2 * k - gap;

		dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, top - gap), true);
		if (S.pick.act == A_DROP)
			wrapped(dl, P(11), ImVec2(x, y), w, DIM, DROP_HELP);
		else
			wrapped(dl, P(11), ImVec2(x, y), w, DIM, desc);
		dl->PopClipRect();
		picker(dl, ImVec2(x, y), ImVec2(x + w, b.y - P(PAD)),
		       S.pick.act == A_DROP ? "Drop" : "Inventory");
		return;
	}
	n = card_acts(S.bag, s, acts);
	{
		int rows = (n + 1) / 2;
		float top = b.y - P(PAD) - (float)rows * (k + gap) + gap;

		dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, top - gap), true);
		wrapped(dl, P(12), ImVec2(x, y), w, INK, desc);
		dl->PopClipRect();
		for (int i = 0; i < n; ++i) {
			float cw = (w - gap) / 2;
			ImVec2 ka(x + (float)(i % 2) * (cw + gap),
				  top + (float)(i / 2) * (k + gap));

			menu_list_body_key(&S.list, dl, K_ACT * 1000 + acts[i],
					   -1, ka, ImVec2(ka.x + cw, ka.y + k),
					   act_name(acts[i]), i == 0,
					   !act_on(acts[i], s, S.bag));
		}
	}
}

void draw_items(ImDrawList *dl)
{
	ImVec2 a = S.list.body_a, b = S.list.body_b;
	float y = top_bar(dl, a, b), cx = b.x - P(CARD_W);
	const BagDef *d = &BAGS[S.bag];

	if (d->note && (S.bags[S.bag].locked || d->bag == RECYCLE))
		y = note_bar(dl, ImVec2(a.x, y), b.x, d->note);
	grid(dl, ImVec2(a.x, y), ImVec2(cx, b.y));
	card(dl, ImVec2(cx, y), b);
}

/* An arrow for a row, drawn: the font has none. */
void arrow(ImDrawList *dl, float cx, float cy, bool right, ImU32 col)
{
	float s = P(6), d = right ? 1.0f : -1.0f;
	ImVec2 p[3] = { ImVec2(cx - d * s * 0.6f, cy - s),
			ImVec2(cx + d * s * 0.6f, cy),
			ImVec2(cx - d * s * 0.6f, cy + s) };

	dl->AddLine(ImVec2(cx - d * s * 1.2f, cy),
		    ImVec2(cx + d * s * 0.6f, cy), col, P(1.5f));
	dl->AddPolyline(p, 3, col, 0, P(1.5f));
}

void pane(ImDrawList *dl, ImVec2 a, ImVec2 b, int which, int k, int to,
	  int area)
{
	const BagNow *bn = &S.bags[k];
	char count[24];
	float hh = P(38), y, scroll;

	snprintf(count, sizeof(count), "%d / %d", bn->n, bn->max);
	dl->AddRect(a, b, LINE, 0, 0, P(1));
	mod_text(dl, true, P(15),
		 ImVec2(a.x + P(12), a.y + (hh - text_h(15)) / 2), P(160),
		 WHITE, BAGS[k].name);
	menu_list_caps(&S.list, dl,
		       ImVec2(b.x - P(92), a.y + (hh - text_h(11)) / 2), P(80),
		       full(k) || bn->locked ? AMBER : DIM, count);
	dl->AddLine(ImVec2(a.x, a.y + hh), ImVec2(b.x, a.y + hh), LINE, P(1));
	a.y += hh;
	scroll = menu_list_body_area(&S.list, area, a, b,
				     (float)S.nslots[which] * P(ROW_H), false);
	dl->PushClipRect(a, b, true);
	y = a.y - scroll;
	for (int i = 0; i < S.nslots[which]; ++i, y += P(ROW_H)) {
		const Slot *s = &S.slots[which][i];
		ImVec2 ra(a.x, y), rb(b.x, y + P(ROW_H));
		bool ok = can_move(s, k, to);
		int id = K_ROW * 1000 + which * 100 + s->index;
		char name[64], n[16];
		ImU32 ink = ok ? WHITE : FAINT;

		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (ok && menu_list_body_pressed(&S.list, id, -1))
			dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
		icon(dl, s->id, ImVec2(a.x + P(10), y + P(9)), P(28), !ok);
		name_of(s->r, name, sizeof(name));
		if (worn(s))
			snprintf(n, sizeof(n), "Equipped");
		else if (s->flags == FLAG_BAZAAR)
			snprintf(n, sizeof(n), "Bazaar");
		else if (s->count > 1)
			snprintf(n, sizeof(n), "x%u", (unsigned)s->count);
		else
			n[0] = 0;
		mod_text(dl, false, P(13),
			 ImVec2(a.x + P(46), y + (P(ROW_H) - text_h(13)) / 2),
			 b.x - a.x - P(46) - P(110), ink, name);
		mod_text(dl, false, P(12),
			 ImVec2(b.x - P(110), y + (P(ROW_H) - text_h(12)) / 2),
			 P(70), DIM, n);
		if (ok) {
			arrow(dl, b.x - P(22), y + P(ROW_H) / 2, which == 0,
			      WHITE);
			menu_list_body_spot(&S.list, id, -1, ra, rb, area);
		}
		dl->AddLine(ImVec2(a.x, rb.y - P(1)), ImVec2(b.x, rb.y - P(1)),
			    IM_COL32(34, 34, 34, 255), P(1));
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, area);
}

void draw_bags(ImDrawList *dl)
{
	ImVec2 a = S.list.body_a, b = S.list.body_b;
	float cw = P(CHIP_W), all = 0, x, scroll, y = a.y + P(4);
	ImVec2 ca(a.x + P(4), y), cb(b.x - P(4), y + P(KEY_H));
	const BagDef *d;

	for (int k = 1; k < NBAGS; ++k)
		if (S.bags[k].shown)
			all += cw + P(4);
	scroll = menu_list_body_area(&S.list, MENU_AREA_BODY3, ca, cb, all,
				     true);
	dl->PushClipRect(ca, cb, true);
	x = ca.x - scroll;
	for (int k = 1; k < NBAGS; ++k) {
		if (!S.bags[k].shown)
			continue;
		menu_list_body_key(&S.list, dl, K_CHIP * 1000 + k, -1,
				   ImVec2(x, ca.y), ImVec2(x + cw, cb.y),
				   BAGS[k].name, k == S.other, false,
				   MENU_AREA_BODY3);
		x += cw + P(4);
	}
	dl->PopClipRect();
	y = cb.y + P(6);
	if (S.other < 0)
		return;
	d = &BAGS[S.other];
	if (d->note && (S.bags[S.other].locked || d->bag == RECYCLE))
		y = note_bar(dl, ImVec2(a.x, y), b.x, d->note) + P(4);
	{
		float mid = (a.x + b.x) / 2, bottom = b.y;
		const Slot *s = NULL;

		if (S.pick.act >= 0) {
			int which = S.pick.bag == INVENTORY ? 0 : 1;
			char name[64];

			s = slot_at(which, S.pick.index);
			bottom = b.y - P(PICK_H) - 2 * P(KEY_H);
			if (s) {
				name_of(s->r, name, sizeof(name));
				mod_text(dl, true, P(14),
					 ImVec2(a.x + P(PAD), bottom + P(10)),
					 b.x - a.x, WHITE, name);
			}
			picker(dl, ImVec2(a.x + P(PAD), bottom),
			       ImVec2(b.x - P(PAD), b.y - P(4)),
			       BAGS[S.pick.to == INVENTORY ? 0 : S.other].name);
			bottom -= P(4);
		}
		pane(dl, ImVec2(a.x, y), ImVec2(mid - P(4), bottom), 0, 0,
		     S.other, MENU_AREA_ROWS);
		pane(dl, ImVec2(mid + P(4), y), ImVec2(b.x, bottom), 1, S.other,
		     0, MENU_AREA_BODY2);
	}
}

/* --- taps ---------------------------------------------------------------- */

int tap_act(int a)
{
	const Slot *s = slot_at(0, S.sel);

	if (!act_on(a, s, S.bag))
		return ITEMS_STAY;
	switch (a) {
	case A_USE:
		use(s);
		return ITEMS_CLOSE;
	case A_EQUIP:
		return ITEMS_EQUIP;
	case A_SWITCH:
		S.screen = SC_BAGS;
		S.pick.act = -1;
		menu_list_reset(&S.list);
		return ITEMS_STAY;
	case A_INVENTORY:
		move(S.bag, s, 0);
		return ITEMS_STAY;
	case A_DROP:
		/* the game asks for a count for a stack, then for a yes */
		start_pick(A_DROP, S.bag, s, -1);
		return ITEMS_STAY;
	default:
		return ITEMS_STAY;
	}
}

void tap_pick(int p)
{
	switch (p) {
	case P_LESS:
		if (S.pick.n > 1)
			--S.pick.n;
		break;
	case P_MORE:
		if (S.pick.n < S.pick.max)
			++S.pick.n;
		break;
	case P_CANCEL:
		S.pick.act = -1;
		break;
	default:
		send_pick();
		break;
	}
}

int tap_body(int id)
{
	int kind = id / 1000, v = id % 1000;

	switch (kind) {
	case K_TILE:
		S.sel = S.sel_of[S.bag] = v;
		S.pick.act = -1;
		return ITEMS_STAY;
	case K_ACT:
		return tap_act(v);
	case K_SORT:
		if (v == 1)
			return ITEMS_GAME;
		mods_item_sort(BAGS[S.bag].bag);
		if (fake())
			fake_sort(BAGS[S.bag].bag);
		return ITEMS_STAY;
	case K_CHIP:
		if (v > 0 && v < NBAGS && S.bags[v].shown) {
			S.other = v;
			S.pick.act = -1;
			menu_list_rows_top(&S.list);
		}
		return ITEMS_STAY;
	case K_ROW: {
		int which = v / 100, index = v % 100;
		const Slot *s = slot_at(which, index);

		S.pick.act = -1;
		if (which == 0)
			move(0, s, S.other);
		else
			move(S.other, s, 0);
		return ITEMS_STAY;
	}
	case K_PICK:
		tap_pick(v);
		return ITEMS_STAY;
	default:
		return ITEMS_STAY;
	}
}

} // namespace

bool items_ready(void)
{
	return mods_items_native() && xi_game_inventory() &&
	       xi_game_container_max(INVENTORY) > 1;
}

void items_open(void)
{
	static bool first = true;

	if (first) {
		for (int k = 0; k < NBAGS; ++k)
			S.sel_of[k] = -1;
		first = false;
	}
	S.screen = SC_ITEMS;
	S.bag = 0;
	S.sel = S.sel_of[S.bag];
	S.pick.act = -1;
	menu_list_reset(&S.list);
	items_frame();
}

void items_close(void)
{
	S.pick.act = -1;
	menu_list_reset(&S.list);
}

void items_frame(void)
{
	read_bags();
	if (S.screen == SC_ITEMS) {
		S.nslots[0] = read_bag(BAGS[S.bag].bag, S.slots[0]);
		S.nslots[1] = 0;
		if (!slot_at(0, S.sel))
			S.sel = S.nslots[0] ? S.slots[0][0].index : -1;
	} else {
		S.nslots[0] = read_bag(INVENTORY, S.slots[0]);
		S.nslots[1] = S.other >= 0 ?
				      read_bag(BAGS[S.other].bag, S.slots[1]) :
				      0;
	}
	/* the item left or changed under the count picker */
	if (S.pick.act >= 0) {
		int which = S.screen == SC_BAGS && S.pick.bag != INVENTORY;
		const Slot *s = slot_at(which, S.pick.index);

		if (!s || s->count != S.pick.max)
			S.pick.act = -1;
	}
}

void items_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;
	int lit = 0;

	for (int i = 0; i < S.nside; ++i)
		if (S.side_bag[i] == S.bag)
			lit = i;
	snprintf(S.crumb, sizeof(S.crumb),
		 S.screen == SC_ITEMS ? "Menu / Items / %s" :
					"Menu / Items / %s / Switch",
		 BAGS[S.bag].name);
	v.crumb = S.crumb;
	v.title = "Items";
	v.side_title = "Items";
	v.side = S.screen == SC_ITEMS ? S.side : NULL;
	v.nside = S.screen == SC_ITEMS ? S.nside : 0;
	v.side_lit = lit;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	for (int i = 0; i < S.nside; ++i) {
		const BagNow *bn = &S.bags[S.side_bag[i]];

		if (bn->locked || bn->n >= bn->max)
			v.side_warn |= 1u << i;
	}
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	if (S.screen == SC_ITEMS)
		draw_items(dl);
	else
		draw_bags(dl);
}

int items_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i), r;

	switch (t) {
	case MENU_TAP_BACK:
		return items_escape() ? ITEMS_STAY : ITEMS_BACK;
	case MENU_TAP_CLOSE:
		return ITEMS_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < S.nside && S.side_bag[i] != S.bag) {
			S.bag = S.side_bag[i];
			S.sel = S.sel_of[S.bag];
			S.pick.act = -1;
			menu_list_rows_top(&S.list);
			items_frame();
		}
		return ITEMS_STAY;
	case MENU_TAP_BODY:
		r = tap_body(i);
		items_frame();
		return r;
	default:
		return ITEMS_STAY;
	}
}

bool items_escape(void)
{
	if (S.pick.act >= 0) {
		S.pick.act = -1;
		return true;
	}
	if (S.screen == SC_BAGS) {
		S.screen = SC_ITEMS;
		menu_list_reset(&S.list);
		items_frame();
		return true;
	}
	return false;
}
