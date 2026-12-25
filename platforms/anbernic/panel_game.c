/*
 * Reads the party, target, cast bar, zone and macros out of the running
 * game (host/svc/game.h has where they are). See panel_game.h.
 */
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_timer.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "panel_game.h"
#include "svc/chat.h"
#include "svc/game.h"
#include "svc/life.h"
#include "svc/res.h"
#include "svc/xi.h"

enum {
	EVERY_MS = 100,
	MAX_COMMANDS = 16,
	/* FsMacroContainer: 20 macros, then the page and the book */
	MACRO_FIRST = 0x4,
	MACRO_SIZE = 0x17C,
	MACRO_NAME = 0x172,
	MACRO_PAGE = 0x1DB8,
	MACRO_BOOK = 0x1DC0,
	SAY = 1,
};

static struct {
	SDL_Mutex *lock;
	struct tui_game game;
	const char *commands[MAX_COMMANDS];
	int ncommands;
} g;

/* --- fields --- */

static int field(int sid, const char *path, uint32_t base, xi_value *v)
{
	uint32_t extra = 0;
	const xi_field *f = base ? xi_game_lookup(sid, path, &extra) : NULL;

	return f ? xi_game_read(f, base, extra, -1, v) : XI_V_NIL;
}

static double num(const char *type, const char *path, uint32_t base)
{
	xi_value v;

	return field(xi_game_struct_id(type), path, base, &v) == XI_V_NUM ?
		       v.num :
		       0;
}

static void str(const char *type, const char *path, uint32_t base, char *out,
		size_t n)
{
	xi_value v;

	out[0] = 0;
	if (field(xi_game_struct_id(type), path, base, &v) == XI_V_STR)
		res_utf8(v.str, v.len, out, n, 0);
}

/* --- the parts --- */

static void read_party(struct tui_game *o, uint32_t target)
{
	static const char T[] = "partymember_t";
	const int zone = (int)num(T, "Zone", xi_game_party_member(0));

	for (uint32_t i = 0; i < TUI_PARTY; ++i) {
		const uint32_t m = xi_game_party_member(i);
		struct tui_member *p = &o->party[i];

		if (!num(T, "IsActive", m))
			continue;
		str(T, "Name", m, p->name, sizeof(p->name));
		p->here = (int)num(T, "Zone", m) == zone;
		p->hp = (int)num(T, "HP", m);
		p->mp = (int)num(T, "MP", m);
		p->tp = (int)num(T, "TP", m);
		p->hp_percent = (int)num(T, "HPPercent", m);
		p->mp_percent = (int)num(T, "MPPercent", m);
		p->targeted = target &&
			      (uint32_t)num(T, "TargetIndex", m) == target;
	}
}

/* The target's index: the one being picked, else the one held. 0 none. */
static uint32_t target_index(uint32_t t)
{
	const int picking = num("target_t", "IsSubTargetActive", t) != 0;
	const char *on = picking ? "Targets[1].IsActive" :
				   "Targets[0].IsActive",
		   *index = picking ? "Targets[1].Index" : "Targets[0].Index";

	return num("target_t", on, t) ? (uint32_t)num("target_t", index, t) : 0;
}

static void read_target(struct tui_game *o, uint32_t t, uint32_t index)
{
	const uint32_t e = index ? xi_game_entity(index) : 0;

	if (!e)
		return;
	str("entity_t", "Name", e, o->target, sizeof(o->target));
	o->target_hp = (int)num("entity_t", "HPPercent", e);
	/* the game keeps it squared */
	o->target_yalms10 = (int)(sqrt(num("entity_t", "Distance", e)) * 10);
	o->locked = ((int)num("target_t", "LockedOnFlags", t) & 1) != 0;
}

static void read_job(struct tui_game *o)
{
	static const char T[] = "partymember_t";
	const uint32_t m = xi_game_party_member(0);
	const char *job = res_string("jobs.names_abbr",
				     (uint32_t)num(T, "MainJob", m), 0);
	const char *sub =
		res_string("jobs.names_abbr", (uint32_t)num(T, "SubJob", m), 0);
	const int level = (int)num(T, "MainJobLevel", m),
		  second = (int)num(T, "SubJobLevel", m);

	if (job && level && sub && second)
		snprintf(o->job, sizeof(o->job), "%.4s%d/%.4s%d", job, level,
			 sub, second);
	else if (job && level)
		snprintf(o->job, sizeof(o->job), "%.4s%d", job, level);
}

/*
 * The macro container, 0 before it exists. FsMacroContainer::Create keeps it
 * in a global and allocates 0x2360 bytes, which finds the function.
 */
static uint32_t macros(void)
{
	static uint32_t at;
	static int looked;

	if (!looked) {
		uint32_t base, size, code, code_size;

		looked = 1;
		xi_image(&base, &size, &code, &code_size);
		at = xi_find_pattern(
			code, code_size,
			"A1 ?? ?? ?? ?? 85 C0 75 ?? 68 60 23 00 00", 1, 0);
		if (!at)
			fprintf(stderr,
				"[touch] no macro names: this client keeps them elsewhere\n");
	}
	return at ? xi_game_rd32(xi_game_rd32(at)) : 0;
}

static void read_macros(struct tui_game *o)
{
	const uint32_t c = macros();

	if (!c)
		return;
	o->macro_page = (int)xi_game_rd32(c + MACRO_PAGE) / 2 + 1;
	o->macro_book = (int)xi_game_rd32(c + MACRO_BOOK) + 1;
	for (uint32_t i = 0; i < TUI_MACROS; ++i) {
		char name[10] = "";

		if (!xi_game_rd(c + MACRO_FIRST + i * MACRO_SIZE + MACRO_NAME,
				name, sizeof(name) - 1))
			continue;
		res_utf8(name, (size_t)-1, o->macro[i], sizeof(o->macro[i]), 0);
	}
}

static void read_game(struct tui_game *o)
{
	const uint32_t t = xi_game_target(), index = target_index(t),
		       bar = xi_game_castbar();
	const char *zone;

	o->casting = -1;
	if (xi_game_login_status() != 2)
		return;
	o->in_game = 1;
	read_party(o, index);
	read_target(o, t, index);
	read_job(o);
	read_macros(o);
	/* the bar stays there between spells, empty or full */
	const double cast = num("castbar_t", "Percent", bar);

	if (cast > 0 && cast < 1)
		o->casting = (int)(cast * 100);
	zone = res_string("zones.names",
			  (uint32_t)num("partymember_t", "Zone",
					xi_game_party_member(0)),
			  0);
	if (zone)
		res_utf8(zone, (size_t)-1, o->zone, sizeof(o->zone), 0);
}

/* --- between the threads --- */

static void frame(void)
{
	static Uint64 last;
	const char *run[MAX_COMMANDS];
	const Uint64 now = SDL_GetTicks();
	int n;

	SDL_LockMutex(g.lock);
	n = g.ncommands;
	memcpy(run, g.commands, sizeof(run));
	g.ncommands = 0;
	SDL_UnlockMutex(g.lock);
	for (int i = 0; i < n; ++i)
		xi_chat_queue_game(SAY, run[i]);
	if (now - last < EVERY_MS)
		return;
	last = now;

	struct tui_game fresh;

	/* cleared whole, so that two copies can be compared as bytes */
	memset(&fresh, 0, sizeof(fresh));
	read_game(&fresh);
	SDL_LockMutex(g.lock);
	g.game = fresh;
	SDL_UnlockMutex(g.lock);
}

void panel_game_start(void)
{
	if (g.lock)
		return;
	g.lock = SDL_CreateMutex();
	life_add(LIFE_FRAME, LIFE_ORDER_LATE, "second screen", frame);
}

int panel_game_read(struct tui_game *out)
{
	int changed;

	SDL_LockMutex(g.lock);
	changed = memcmp(out, &g.game, sizeof(*out)) != 0;
	if (changed)
		*out = g.game;
	SDL_UnlockMutex(g.lock);
	return changed;
}

void panel_game_command(const char *line)
{
	SDL_LockMutex(g.lock);
	if (g.ncommands < MAX_COMMANDS)
		g.commands[g.ncommands++] = line;
	SDL_UnlockMutex(g.lock);
}
