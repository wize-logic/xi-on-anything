/* The mods' list, their on/off state and their input. See mods.h. */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "mods.h"
#include "../svc/config.h"
#include "../svc/life.h"

/* The main menu is last: its sheet takes taps over every other mod's keys. */
static const struct mod *const MODS[] = {
	&MOD_ACTIONS, &MOD_CHAT, &MOD_PARTY, &MOD_TARGET,  &MOD_TRUSTS,
	&MOD_EQUIP,   &MOD_BLU,	 &MOD_PUP,   &MOD_MONSTER, &MOD_ASCEND,
	&MOD_YESNO,   &MOD_ROWS, &MOD_LISTS, &MOD_RACES,   &MOD_HUB,
};
enum {
	NMODS = SDL_arraysize(MODS),
	MAX_HITS = 64,
	QUEUE = 64,
	HELD = 10,
	RECENT = 6,
};

struct queued {
	int mod, id, phase;
	float x, y;
};

/* Their section of mods.cfg, which the host's settings service keeps. */
#define SECTION "touch"

static int g_on[NMODS];

/* Under g_lock: the hit rects, the pointers held, and the queue. */
static SDL_Mutex *g_lock;
static struct mod_rect g_hits[NMODS][MAX_HITS];
static int g_nhits[NMODS];
static struct {
	int id, mod; /* mod is -1 when the slot is free */
} g_held[HELD];
static struct queued g_queue[QUEUE];
static int g_nqueue;

int mods_count(void)
{
	return NMODS;
}

const struct mod *mods_at(int i)
{
	return i >= 0 && i < NMODS ? MODS[i] : NULL;
}

int mods_on(int i)
{
	return i >= 0 && i < NMODS && g_on[i];
}

void mods_set_on(int i, int on)
{
	if (i < 0 || i >= NMODS || g_on[i] == !!on)
		return;
	g_on[i] = !!on;
	if (MODS[i]->on)
		MODS[i]->on(g_on[i]);
	if (!on) {
		mods_sheet_release(MODS[i]);
		mods_modal(MODS[i], 0);
		mods_solo(MODS[i], 0);
	}
	if (!on && g_lock) {
		SDL_LockMutex(g_lock);
		g_nhits[i] = 0;
		for (int k = 0; k < HELD; ++k)
			if (g_held[k].mod == i)
				g_held[k].mod = -1;
		SDL_UnlockMutex(g_lock);
	}
	fprintf(stderr, "[mods] %s %s\n", MODS[i]->key, on ? "on" : "off");
	config_set_int(SECTION, MODS[i]->key, g_on[i]);
}

int mods_blocks(int block)
{
	for (int i = 0; i < NMODS; ++i)
		if (g_on[i] && MODS[i]->blocks >> block & 1)
			return 1;
	return 0;
}

/* mods.cfg is read after the addon host starts, so this waits for setup. */
static void load(void)
{
	for (int i = 0; i < NMODS; ++i) {
		g_on[i] = config_get_int(SECTION, MODS[i]->key, 0) != 0;
		if (g_on[i] && MODS[i]->on)
			MODS[i]->on(1);
	}
}

void mods_init(void)
{
	if (!g_lock)
		g_lock = SDL_CreateMutex();
	mods_hooks_init();
	for (int k = 0; k < HELD; ++k)
		g_held[k].mod = -1;
	life_add(LIFE_SETUP, LIFE_ORDER_NORMAL, "touch mods", load);
}

static int g_key, g_key_frames; /* the key mods_press_key holds */

static void key_event(int scancode, int down)
{
	SDL_Window *w = SDL_GetKeyboardFocus();
	SDL_Event k;

	SDL_zero(k);
	k.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	k.key.windowID = w ? SDL_GetWindowID(w) : 0;
	k.key.scancode = (SDL_Scancode)scancode;
	k.key.key = SDL_GetKeyFromScancode((SDL_Scancode)scancode,
					   SDL_KMOD_NONE, false);
	k.key.down = down != 0;
	SDL_PushEvent(&k);
}

static int index_of(const struct mod *m);
static const struct mod *g_sheet;
/* g_sheet_up mirrors g_sheet for the event thread: Escape, the stick */
static SDL_AtomicInt g_sheet_up, g_escape;
/* 1 + the index of the mod whose prompt is up, 0 when none */
static SDL_AtomicInt g_modal;
/* 1 + the index of the mod that alone is shown, 0 when none */
static SDL_AtomicInt g_solo;

void mods_frame(void)
{
	struct queued q[QUEUE];
	int n = 0;

	/* each mod closes its own sheet when it no longer holds it */
	if (SDL_SetAtomicInt(&g_escape, 0))
		mods_sheet_release(g_sheet);

	if (g_lock) {
		SDL_LockMutex(g_lock);
		n = g_nqueue;
		memcpy(q, g_queue, sizeof(q[0]) * (size_t)n);
		g_nqueue = 0;
		SDL_UnlockMutex(g_lock);
	}
	for (int k = 0; k < n; ++k)
		if (g_on[q[k].mod] && MODS[q[k].mod]->pointer)
			MODS[q[k].mod]->pointer(q[k].id, q[k].phase, q[k].x,
						q[k].y);
	for (int i = 0; i < NMODS; ++i)
		if (g_on[i] && MODS[i]->frame)
			MODS[i]->frame();
	if (g_key && --g_key_frames <= 0)
		key_event(g_key, 0), g_key = 0;
}

void mods_chat_line(int mode, const char *text)
{
	for (int i = 0; i < NMODS; ++i)
		if (g_on[i] && MODS[i]->chat)
			MODS[i]->chat(mode, text);
}

static unsigned int g_open; /* bits of enum ModBlock asked for */

void mods_request_open(int block)
{
	g_open |= 1u << block;
}

int mods_take_open(int block)
{
	int r = g_open >> block & 1;

	g_open &= ~(1u << block);
	return r;
}

static char g_search[17];

int mods_ask_search(const char *name)
{
	int i = index_of(&MOD_HUB);

	if (i < 0 || !g_on[i])
		return 0;
	snprintf(g_search, sizeof(g_search), "%s", name);
	return 1;
}

int mods_take_search(char *name, int cap)
{
	if (!g_search[0])
		return 0;
	snprintf(name, (size_t)cap, "%s", g_search);
	g_search[0] = 0;
	return 1;
}

void mods_sheet_claim(const struct mod *m)
{
	g_sheet = m;
	SDL_SetAtomicInt(&g_sheet_up, m != NULL);
}

int mods_sheet_held(const struct mod *m)
{
	return g_sheet == m;
}

void mods_sheet_release(const struct mod *m)
{
	if (m && g_sheet == m)
		mods_sheet_claim(NULL);
}

static SDL_AtomicInt g_modal_escape;

int mods_sheet_up(void)
{
	return SDL_GetAtomicInt(&g_sheet_up);
}

int mods_escape(void)
{
	/* a prompt waits for its own keys: Escape goes to it alone */
	if (SDL_GetAtomicInt(&g_modal)) {
		SDL_SetAtomicInt(&g_modal_escape, 1);
		return 1;
	}
	if (!SDL_GetAtomicInt(&g_sheet_up))
		return 0;
	SDL_SetAtomicInt(&g_escape, 1);
	return 1;
}

static struct {
	int kind, arg;
	char text[48];
} g_recent[RECENT];
static int g_nrecent;

void mods_recent_add(int kind, int arg, const char *text)
{
	int i = 0;

	if (!text)
		text = "";
	/* the same entry moves to the top */
	while (i < g_nrecent &&
	       (g_recent[i].kind != kind || g_recent[i].arg != arg ||
		(kind == MOD_RECENT_TELL && strcmp(g_recent[i].text, text))))
		++i;
	if (i == g_nrecent && g_nrecent < RECENT)
		++g_nrecent;
	if (i == RECENT)
		i = RECENT - 1;
	memmove(&g_recent[1], &g_recent[0], sizeof(g_recent[0]) * (size_t)i);
	g_recent[0].kind = kind;
	g_recent[0].arg = arg;
	snprintf(g_recent[0].text, sizeof(g_recent[0].text), "%s", text);
}

int mods_recent_get(int i, int *kind, int *arg, const char **text)
{
	if (i < 0 || i >= g_nrecent)
		return 0;
	*kind = g_recent[i].kind;
	*arg = g_recent[i].arg;
	*text = g_recent[i].text;
	return 1;
}

void mods_press_key(int scancode)
{
	if (g_key)
		key_event(g_key, 0);
	g_key = scancode;
	g_key_frames = 4;
	key_event(scancode, 1);
}

int mods_wants_draw(void)
{
	for (int i = 0; i < NMODS; ++i)
		if (g_on[i] && MODS[i]->draw)
			return 1;
	return 0;
}

void mods_draw(float w, float h)
{
	int top = SDL_GetAtomicInt(&g_modal) - 1;
	int solo = SDL_GetAtomicInt(&g_solo) - 1;

	if (solo >= 0 && !g_on[solo])
		solo = -1;
	for (int i = 0; i < NMODS; ++i)
		if (i != top && (solo < 0 || i == solo) && g_on[i] &&
		    MODS[i]->draw)
			MODS[i]->draw(w, h);
	if (top >= 0 && g_on[top] && MODS[top]->draw)
		MODS[top]->draw(w, h);
}

static int index_of(const struct mod *m)
{
	for (int i = 0; i < NMODS; ++i)
		if (MODS[i] == m)
			return i;
	return -1;
}

int mods_take_escape(const struct mod *m)
{
	int i = index_of(m);

	if (i < 0 || SDL_GetAtomicInt(&g_modal) != i + 1)
		return 0;
	return SDL_SetAtomicInt(&g_modal_escape, 0);
}

void mods_modal(const struct mod *m, int up)
{
	int i = index_of(m);

	if (i < 0)
		return;
	if (up)
		SDL_SetAtomicInt(&g_modal, i + 1);
	else
		SDL_CompareAndSwapAtomicInt(&g_modal, i + 1, 0);
}

void mods_solo(const struct mod *m, int up)
{
	int i = index_of(m);

	if (i < 0)
		return;
	if (up)
		SDL_SetAtomicInt(&g_solo, i + 1);
	else
		SDL_CompareAndSwapAtomicInt(&g_solo, i + 1, 0);
}

void mods_set_hits(const struct mod *m, const struct mod_rect *r, int n)
{
	int i = index_of(m);

	if (i < 0 || !g_lock)
		return;
	if (n > MAX_HITS)
		n = MAX_HITS;
	SDL_LockMutex(g_lock);
	memcpy(g_hits[i], r, sizeof(*r) * (size_t)n);
	g_nhits[i] = n;
	SDL_UnlockMutex(g_lock);
}

static int inside(const struct mod_rect *r, float x, float y)
{
	return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

/* Later mods draw on top, so they take the tap first. */
static int hit(float x, float y)
{
	const int top = SDL_GetAtomicInt(&g_modal) - 1;
	const int solo = SDL_GetAtomicInt(&g_solo) - 1;

	if (top >= 0 && g_on[top])
		return top;
	if (solo >= 0 && g_on[solo])
		return solo;
	for (int i = NMODS - 1; i >= 0; --i) {
		if (!g_on[i])
			continue;
		for (int k = 0; k < g_nhits[i]; ++k)
			if (inside(&g_hits[i][k], x, y))
				return i;
	}
	return -1;
}

/* g_lock held. The slot of pointer id, or of a new one for mod; -1 if full. */
static int slot_of(int id, int mod)
{
	for (int k = 0; k < HELD; ++k)
		if (g_held[k].mod >= 0 && g_held[k].id == id)
			return k;
	if (mod < 0)
		return -1;
	for (int k = 0; k < HELD; ++k)
		if (g_held[k].mod < 0) {
			g_held[k].mod = mod;
			g_held[k].id = id;
			return k;
		}
	return -1;
}

int mods_pointer_held(int id)
{
	int held;

	if (!g_lock)
		return 0;
	SDL_LockMutex(g_lock);
	held = slot_of(id, -1) >= 0;
	SDL_UnlockMutex(g_lock);
	return held;
}

int mods_pointer(int id, int phase, float x, float y)
{
	int mod, slot;

	if (!g_lock)
		return 0;
	SDL_LockMutex(g_lock);
	slot = slot_of(id, -1);
	if (slot < 0 && phase == MOD_DOWN)
		slot = slot_of(id, hit(x, y));
	mod = slot >= 0 ? g_held[slot].mod : -1;
	if (mod >= 0 && g_nqueue < QUEUE)
		g_queue[g_nqueue++] = (struct queued){ mod, id, phase, x, y };
	if (slot >= 0 && (phase == MOD_UP || phase == MOD_CANCEL))
		g_held[slot].mod = -1;
	SDL_UnlockMutex(g_lock);
	return mod >= 0;
}
