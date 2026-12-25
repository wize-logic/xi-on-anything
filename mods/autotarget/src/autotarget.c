/*
 * Auto-target: which enemy the game picks when it chooses a target for
 * you, as when the target cursor opens or Tab finds nothing to cycle to.
 *
 * The game picks the nearest thing in front of the camera. This mod picks
 * from the enemies that are after you: engaged, and unclaimed or claimed
 * by your party or alliance. Ones in front of you or in the camera's view
 * come first. One behind is picked only when none is in front. Among
 * those, the nearest wins, after two choices in Config:
 *
 *   Health   lowest first or highest first
 *   Claim    unclaimed (yellow) first or claimed (red) first
 *
 * With no such enemy the game picks as it always does.
 *
 * On a touch screen a quick sideways swipe moves the target to the
 * nearest thing beside it on screen, left or right. Only what is in the
 * camera's view counts. With nothing that way the target stays. The game's
 * own cycling is not used: it also takes things behind the camera.
 *
 *	autotarget on|off
 *	autotarget health any|lowest|highest
 *	autotarget claim any|unclaimed|claimed
 *	autotarget left|right     the swipes, for a key bind
 *
 * GetTargetAuto and its helpers are the PC client's (XiActor in the PS2
 * client's names). An actor's +0x70 is its entity.
 */
#include <math.h>
#include <string.h>

#include "xi_mod.h"

/* entity_t */
#define E_POS 0x04 /* x, height, y */
#define E_INDEX 0x74
#define E_ACTOR 0xa0
#define E_HEADING 0xe4
#define E_HP 0xec /* percent */
#define E_STATUS 0x170
#define E_CLAIM 0x188 /* the claimer's server id, or 0 */
#define E_SPAWN 0x1d0

#define ACTOR_ENTITY 0x70
#define MEMBER_ID 0x18 /* partymember_t's server id */
#define SPAWN_MONSTER 0x10
#define STATUS_ENGAGED 1
#define PARTY_SLOTS 18
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define HINT_MODE 207 /* the chat mode of the host's own lines */
#define VIEW_COS 0.6f /* the camera's view: 53 degrees each side */
#define REACH2 2500.0f /* the game's own reach for a target: 50, squared */

/* the target cursor's filter masks: types it takes, types it skips */
#define MASK_DEFAULT SPAWN_MONSTER

enum { HEALTH_OFF, HEALTH_LOWEST, HEALTH_HIGHEST };
enum { CLAIM_OFF, CLAIM_YELLOW, CLAIM_RED };

static struct {
	int on, health, claim, swipe;
	uint32_t take, skip; /* the masks the game last asked with */
} g_at = { .on = 1, .swipe = 1, .take = MASK_DEFAULT };

struct pick {
	uint32_t actor;
	int behind, claim_rank, hp;
	float dist2;
};

static float rdf(uint32_t a)
{
	float f = 0;

	xi_game_rd(a, &f, 4);
	return f;
}

/* Whether server id `id` is in your party or alliance. */
static int ours(uint32_t id)
{
	for (uint32_t i = 0; i < PARTY_SLOTS; ++i) {
		uint32_t m = xi_game_party_member(i);

		if (m && xi_game_rd32(m + MEMBER_ID) == id)
			return 1;
	}
	return 0;
}

/* Where an entity stands, on the ground: x and y. */
static void ground(uint32_t ent, float *x, float *y)
{
	*x = rdf(ent + E_POS);
	*y = rdf(ent + E_POS + 8);
}

/* The camera's eye and its aim on the ground. 0 when there is none. */
struct view {
	float x, y, cx, cy;
};

static int view(struct view *v)
{
	float pos[3], cam[6], len;

	frame_motion(pos, cam);
	v->x = cam[0];
	v->y = cam[2];
	v->cx = cam[3] - cam[0];
	v->cy = cam[5] - cam[2];
	len = sqrtf(v->cx * v->cx + v->cy * v->cy);
	if (len <= 0)
		return 0;
	v->cx /= len;
	v->cy /= len;
	return 1;
}

/*
 * Where (x, y) is from the camera's eye: its angle off the aim in radians,
 * positive to the left on screen, and the angle's cosine.
 */
static float bearing(const struct view *v, float x, float y, float *cosine)
{
	float dx = x - v->x, dy = y - v->y, d = sqrtf(dx * dx + dy * dy);
	float along = v->cx * dx + v->cy * dy;
	float across = v->cx * dy - v->cy * dx;

	*cosine = d > 0 ? along / d : 1;
	return atan2f(across, along);
}

/*
 * Whether (x, y) is in front of you, at (mx, my), or in the camera's view.
 * Heading h faces (cos h, -sin h).
 */
static int in_front(uint32_t me, float mx, float my, float x, float y)
{
	float h = rdf(me + E_HEADING), cosine;
	struct view v;

	if (cosf(h) * (x - mx) - sinf(h) * (y - my) > 0)
		return 1;
	if (!view(&v))
		return 0;
	bearing(&v, x, y, &cosine);
	return cosine >= VIEW_COS;
}

/* Whether the game's target cursor takes an actor. */
static int takes(uint32_t actor, uint32_t subject, uint32_t take, uint32_t skip)
{
	uint32_t args[5] = { actor, subject, take, skip, 1 };

	return guest_call(FFXI_TARGET_CHECK, 5, args) & 0xff;
}

/* Whether a ranks before b. */
static int better(const struct pick *a, const struct pick *b)
{
	if (a->behind != b->behind)
		return a->behind < b->behind;
	if (a->claim_rank != b->claim_rank)
		return a->claim_rank < b->claim_rank;
	if (g_at.health == HEALTH_LOWEST && a->hp != b->hp)
		return a->hp < b->hp;
	if (g_at.health == HEALTH_HIGHEST && a->hp != b->hp)
		return a->hp > b->hp;
	return a->dist2 < b->dist2;
}

static int claim_rank(uint32_t claim)
{
	if (g_at.claim == CLAIM_YELLOW)
		return claim != 0;
	if (g_at.claim == CLAIM_RED)
		return claim == 0;
	return 0;
}

/* The enemy to target, as an actor, or 0 for none. */
static uint32_t pick(uint32_t take, uint32_t skip)
{
	int32_t pi = xi_game_player_index();
	uint32_t me = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0, subject;
	uint32_t n = xi_game_entity_count();
	struct pick best = { 0 };
	float mx, my;

	if (!me)
		return 0;
	ground(me, &mx, &my);
	subject = guest_call(FFXI_TARGET_SUBJECT, 0, NULL);
	for (uint32_t i = 0; i < n; ++i) {
		uint32_t ent = xi_game_entity(i), actor, claim;
		struct pick p;
		float x, y;

		if (!ent || ent == me ||
		    !(xi_game_rd32(ent + E_SPAWN) & SPAWN_MONSTER) ||
		    !xi_game_rd8(ent + E_HP) ||
		    xi_game_rd32(ent + E_STATUS) != STATUS_ENGAGED)
			continue;
		claim = xi_game_rd32(ent + E_CLAIM);
		if (claim && !ours(claim))
			continue;
		actor = xi_game_rd32(ent + E_ACTOR);
		if (!actor || xi_game_rd32(actor + ACTOR_ENTITY) != ent)
			continue;
		/* the game's own test: in range, shown, targetable */
		if (!takes(actor, subject, take, skip))
			continue;
		ground(ent, &x, &y);
		p.actor = actor;
		p.dist2 = (x - mx) * (x - mx) + (y - my) * (y - my);
		p.behind = !in_front(me, mx, my, x, y);
		p.claim_rank = claim_rank(claim);
		p.hp = xi_game_rd8(ent + E_HP);
		if (!best.actor || better(&p, &best))
			best = p;
	}
	return best.actor;
}

/*
 * GetTargetAuto(take, skip), a cdecl: the actor the game targets for you,
 * or 0.
 */
static void wrap_auto(Guest *g)
{
	uint32_t take = rt_arg(g, 0), skip = rt_arg(g, 1), actor;

	g_at.take = take;
	g_at.skip = skip;
	actor = g_at.on ? pick(take, skip) : 0;
	if (!actor) {
		RT_NEXT(target_auto, wrap_auto, g);
		return;
	}
	rt_return(g, actor, 0);
}

/* The actor you have targeted, or 0. */
static uint32_t current(void)
{
	uint32_t t = xi_game_target();

	if (!t || !xi_game_rd8(t + 0x20)) /* Targets[0].IsActive */
		return 0;
	return xi_game_rd32(t + 0x0c); /* Targets[0].ActorPointer */
}

static void target_actor(uint32_t actor)
{
	uint32_t ent = xi_game_rd32(actor + ACTOR_ENTITY);

	if (ent)
		xi_game_set_target(xi_game_rd32(ent + E_INDEX));
}

/*
 * The actor nearest `from` on screen in direction dir (1 right, -1 left),
 * in the camera's view and the target cursor's reach, or 0. With no
 * target the screen's middle is the start.
 */
static uint32_t beside(const struct view *v, uint32_t from, int dir)
{
	int32_t pi = xi_game_player_index();
	uint32_t me = pi >= 0 ? xi_game_entity((uint32_t)pi) : 0;
	uint32_t n = xi_game_entity_count(), subject, best = 0;
	float start = 0, gap = 0, cosine, mx, my;

	if (!me)
		return 0;
	ground(me, &mx, &my);
	if (from) {
		float x, y;

		ground(xi_game_rd32(from + ACTOR_ENTITY), &x, &y);
		start = bearing(v, x, y, &cosine);
	}
	subject = guest_call(FFXI_TARGET_SUBJECT, 0, NULL);
	for (uint32_t i = 0; i < n; ++i) {
		uint32_t ent = xi_game_entity(i), actor;
		float x, y, off;

		if (!ent || ent == me)
			continue;
		actor = xi_game_rd32(ent + E_ACTOR);
		if (!actor || actor == from ||
		    xi_game_rd32(actor + ACTOR_ENTITY) != ent)
			continue;
		ground(ent, &x, &y);
		if ((x - mx) * (x - mx) + (y - my) * (y - my) > REACH2)
			continue;
		off = (start - bearing(v, x, y, &cosine)) * (float)dir;
		if (cosine < VIEW_COS || off <= 0 || (best && off >= gap))
			continue;
		if (!takes(actor, subject, g_at.take, g_at.skip))
			continue;
		best = actor;
		gap = off;
	}
	return best;
}

/* dir: 1 right, -1 left. */
static void swipe(int dir)
{
	uint32_t from = current(), to;
	uint32_t args[3] = { from, g_at.take, g_at.skip };
	struct view v;

	if (view(&v))
		to = beside(&v, from, dir);
	else if (from)
		to = guest_call(dir > 0 ? FFXI_TARGET_RIGHT : FFXI_TARGET_LEFT,
				3, args);
	else
		to = guest_call(FFXI_WRAP_TARGET_AUTO, 2, args + 1);
	if (to && to != from)
		target_actor(to);
}

static int listens(const char *name)
{
	return g_at.swipe && !strcmp(name, "swipe");
}

static void on_event(struct xi_event *e, int kind)
{
	(void)kind;
	if (g_at.swipe && !strcmp(e->name, "swipe") && e->x)
		swipe(e->x);
}

static const struct xi_events_client SWIPES = { on_event, listens, NULL };

static void set_on(float v)
{
	g_at.on = v != 0;
}

static void set_health(float v)
{
	g_at.health = (int)v;
}

static void set_claim(float v)
{
	g_at.claim = (int)v;
}

static void set_swipe(float v)
{
	g_at.swipe = v != 0;
}

static const struct config_row ROWS[] = {
	{ "Interface",
	  "Auto-target",
	  "Auto-target",
	  "autotarget",
	  "on",
	  2,
	  { "Game's", "Enemies After You" },
	  { 0, 1 },
	  1,
	  "Enemies after you: the nearest one in front of you, then behind.",
	  set_on },
	{ "Interface",
	  "Auto-target",
	  "Health",
	  "autotarget",
	  "health",
	  3,
	  { "Any", "Lowest First", "Highest First" },
	  { 0, 1, 2 },
	  0,
	  "Which enemy's health comes first. Distance decides the rest.",
	  set_health },
	{ "Interface",
	  "Auto-target",
	  "Claim",
	  "autotarget",
	  "claim",
	  3,
	  { "Any", "Unclaimed First", "Claimed First" },
	  { 0, 1, 2 },
	  0,
	  "Unclaimed: a yellow name. Claimed: red, by you or your party.",
	  set_claim },
	{ "Interface",
	  "Auto-target",
	  "Swipe",
	  "autotarget",
	  "swipe",
	  2,
	  { "Off", "On" },
	  { 0, 1 },
	  1,
	  "Touch screens: swipe left or right for the next target that way.",
	  set_swipe },
};

/* Index of word w in list[0..n), or -1. */
static int word(const char *w, const char *const *list, int n)
{
	for (int i = 0; i < n; ++i)
		if (!strcmp(w, list[i]))
			return i;
	return -1;
}

static void save(const char *key, int v, void (*set)(float))
{
	config_set_int("autotarget", key, v);
	set((float)v);
}

static int command(const char *line, int console)
{
	static const char *const ONOFF[] = { "off", "on" };
	static const char *const HEALTH[] = { "any", "lowest", "highest" };
	static const char *const CLAIM[] = { "any", "unclaimed", "claimed" };
	char w[3][256];
	int n = xi_cmd_words(line, w, 3);
	const char *last = n == 3 ? w[2] : "";

	(void)console;
	if (n == 2 && word(w[1], ONOFF, 2) >= 0) {
		save("on", word(w[1], ONOFF, 2), set_on);
	} else if (n == 2 && !strcmp(w[1], "left")) {
		swipe(-1);
	} else if (n == 2 && !strcmp(w[1], "right")) {
		swipe(1);
	} else if (n == 3 && !strcmp(w[1], "health") &&
		   word(last, HEALTH, 3) >= 0) {
		save("health", word(last, HEALTH, 3), set_health);
	} else if (n == 3 && !strcmp(w[1], "claim") &&
		   word(last, CLAIM, 3) >= 0) {
		save("claim", word(last, CLAIM, 3), set_claim);
	} else {
		xi_chat_write(HINT_MODE, "autotarget on|off");
		xi_chat_write(HINT_MODE,
			      "autotarget health any|lowest|highest");
		xi_chat_write(HINT_MODE,
			      "autotarget claim any|unclaimed|claimed");
		xi_chat_write(HINT_MODE, "autotarget left|right");
	}
	return 1;
}

int mod_autotarget(void)
{
	set_on(config_get_float("autotarget", "on", 1));
	set_health(config_get_float("autotarget", "health", 0));
	set_claim(config_get_float("autotarget", "claim", 0));
	set_swipe(config_get_float("autotarget", "swipe", 1));
	RT_WRAP(target_auto, RT_ORDER_NORMAL, wrap_auto);
	if (xi_events_add(&SWIPES))
		xi_log("autotarget: no room for the swipe events");
	for (size_t i = 0; i < ARRAY_SIZE(ROWS); ++i)
		config_row_add(&ROWS[i]);
	return xi_cmd_add("autotarget", command);
}
