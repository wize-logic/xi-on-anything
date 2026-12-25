/*
 * The PS2 client's engine behaviours, brought to this one. These are the
 * decisions host/ps2eng.inc makes in the game's hooks, kept apart from
 * guest memory so tests/wii/ps2eng_test.c can run them on the host. The
 * .inc gathers the facts. Names are the PS2 client's.
 */
#pragma once

#include <stdint.h>

/*
 * Pose only drawn actors.
 *
 * XiSkeletonActor::OnDraw poses an actor even when it does not draw it
 * (faded out, or failed the probe). The PS2 draws no hidden actor, so it
 * never poses one. It does pose a faded one, which is left out here too.
 * Posing makes the bone matrices; the motion's time moves in OnMove, not
 * here. Between draws the pose is read for the name's place, the target
 * arrow, effects attached to the actor and footsteps (within 30 of the
 * camera). Those fail only on an actor never posed.
 *
 * So these stay posed: the player, the player's target, an actor with
 * effects attached, one never posed, one within the near distance, and
 * everyone while an event holds full effects.
 */
enum {
	PS2_POSE_SKIP, /* not posed this frame */
	PS2_POSE_EVENT, /* an event (the game's full-effects byte) */
	PS2_POSE_PLAYER, /* the control actor */
	PS2_POSE_TARGET, /* the player's target: the arrow, the lock-on */
	PS2_POSE_EFFECTS, /* effects attached, as caster or target */
	PS2_POSE_UNPOSED, /* never posed: the EID points would fail */
	PS2_POSE_NEAR, /* within the near distance: footsteps, names */
	PS2_POSE_UNKNOWN, /* the player could not be found: nothing skipped */
	PS2_POSE_REASONS
};

struct Ps2PoseIn {
	/* The actor posed; the control actor and its target (0: none). */
	uint32_t actor, player, target;
	int player_known; /* the control actor was found this frame */
	int event; /* the game's full-effects byte */
	int attached; /* caster or target attachments */
	int posed; /* KzObject +0x30 bit 0x10: posed at least once */
	float dist2; /* squared distance to the camera */
	float near2; /* squared near distance, 0 for no near rule */
};

/* Returns PS2_POSE_SKIP, or the reason the actor is posed. */
static inline int ps2_pose_keep(const struct Ps2PoseIn *in)
{
	if (in->event)
		return PS2_POSE_EVENT;
	if (!in->player_known)
		return PS2_POSE_UNKNOWN;
	if (in->actor == in->player)
		return PS2_POSE_PLAYER;
	if (in->target && in->actor == in->target)
		return PS2_POSE_TARGET;
	if (in->attached)
		return PS2_POSE_EFFECTS;
	if (!in->posed)
		return PS2_POSE_UNPOSED;
	/* A NaN distance keeps it. */
	if (in->near2 > 0.0f && !(in->dist2 > in->near2))
		return PS2_POSE_NEAR;
	return PS2_POSE_SKIP;
}

static inline const char *ps2_pose_reason(int r)
{
	static const char *const N[PS2_POSE_REASONS] = { "skipped", "event",
							 "player",  "target",
							 "effects", "unposed",
							 "near",    "unknown" };
	return r >= 0 && r < PS2_POSE_REASONS ? N[r] : "?";
}

/*
 * The pressure, two measures.
 *
 * alert is the PS2's own test, which its UseMagic reads: no free block over
 * 1 MB in the Data heap (mem_alert), or average_neck at 9 or more. The neck is
 * a frame's length in 256 scanlines (16.3 ms), and its average is halved into
 * every frame.
 *
 * level is this port's, for the effect density: the frame time, averaged over
 * about 8 frames, and on the Wii the pager's busy time on data faults per
 * second, in windows of a second. Each maps to 0 at or under its room and 1 at
 * or over its slow, and the level is the larger. A frame over 2 s (a loading
 * screen) counts as 2 s.
 */
struct Ps2Pressure {
	/* Settings: frame ms (default 50 and 150). */
	float frame_room_ms, frame_slow_ms;
	/* Settings: data-fault ms a second (default 100 and 400). */
	float fault_room_ms, fault_slow_ms;
	uint64_t last_ms; /* the previous frame's start, 0 for none */
	float frame_ms; /* the frame time, averaged */
	/* The pager's window: its start (0 for none) and the fault ms then. */
	uint64_t win_at;
	uint32_t win_ms;
	int have_rate;
	float fault_rate; /* data-fault ms a second, last whole window */
	float level; /* 0..1 */
	uint32_t neck; /* average_neck */
	int alert;
};

static inline void ps2_pressure_init(struct Ps2Pressure *p, float frame_room,
				     float frame_slow, float fault_room,
				     float fault_slow)
{
	*p = (struct Ps2Pressure){ 0 };
	p->frame_room_ms = frame_room;
	p->frame_slow_ms = frame_slow;
	p->fault_room_ms = fault_room;
	p->fault_slow_ms = fault_slow;
}

/* 0 at or under room, 1 at or over slow, linear between. */
static inline float ps2_ramp(float v, float room, float slow)
{
	if (!(v > room))
		return 0.0f;
	if (v >= slow || slow <= room)
		return 1.0f;
	return (v - room) / (slow - room);
}

/*
 * A frame starts at now_ms. have_faults says the pager is there, and
 * fault_ms is its data-fault time so far. mem_alert is the Data heap's.
 */
static inline void ps2_pressure_frame(struct Ps2Pressure *p, uint64_t now_ms,
				      int have_faults, uint32_t fault_ms,
				      int mem_alert)
{
	if (p->last_ms && now_ms >= p->last_ms) {
		uint64_t neck = (now_ms - p->last_ms) * 1000u / 16270u;
		float dt = (float)(now_ms - p->last_ms);

		/* The PS2's counter is 16 bits of scanlines. */
		p->neck = (p->neck + (uint32_t)(neck > 255u ? 255u : neck)) / 2;
		dt = dt > 2000.0f ? 2000.0f : dt;
		p->frame_ms =
			p->frame_ms > 0.0f ?
				p->frame_ms + (dt - p->frame_ms) * 0.125f :
				dt;
	}
	p->last_ms = now_ms;
	if (have_faults) {
		if (!p->win_at || now_ms < p->win_at) {
			p->win_at = now_ms ? now_ms : 1;
			p->win_ms = fault_ms;
		} else if (now_ms - p->win_at >= 1000) {
			p->fault_rate =
				(float)(uint32_t)(fault_ms - p->win_ms) *
				1000.0f / (float)(now_ms - p->win_at);
			p->have_rate = 1;
			p->win_at = now_ms;
			p->win_ms = fault_ms;
		}
	}
	float a = ps2_ramp(p->frame_ms, p->frame_room_ms, p->frame_slow_ms);
	float b = p->have_rate ? ps2_ramp(p->fault_rate, p->fault_room_ms,
					  p->fault_slow_ms) :
				 0.0f;
	p->level = a > b ? a : b;
	p->alert = mem_alert || p->neck >= 9;
}

/*
 * Effect density by load. This port's, not the PS2's.
 *
 * The PC has its own density control: Config 59's factor, which scales the
 * generators' spawn counts and intervals and some particle counts. The PS2
 * has none; it sheds whole effects under load. Here the factor follows the
 * pressure: the game's own with none, down to fxmin at full.
 *
 * fxmin's floor: at 0 three draw paths draw nothing and the generators'
 * interval countdown stops, which is effects off, beyond the PS2.
 */
#define PS2_FX_MIN_FLOOR 0.05f

static inline float ps2_fx_factor(float level, float fxmin)
{
	fxmin = fxmin < PS2_FX_MIN_FLOOR ? PS2_FX_MIN_FLOOR :
		fxmin > 1.0f		 ? 1.0f :
					   fxmin;
	level = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
	return 1.0f - level * (1.0f - fxmin);
}

/*
 * The PS2's "magic skip".
 *
 * The PS2's XiControlActor::UseMagic, under mem_alert or average_neck >= 9,
 * refuses an action as its own refusal does: no effect loaded or run, the
 * status deleted, its battle messages still put. It spares weapon skills,
 * the player's own actions, and actions the caster is a target of. The PC's
 * UseMagic has the same refusal but no skip; the hook makes its test fail
 * under the same conditions. The PC's tech path (kinds 3, 0xe, 0xf) runs.
 * Every other kind that reaches UseMagic is skipped alike, as on the PS2:
 * others' abilities, item uses, ranged attacks and mob TP moves.
 */
enum {
	PS2_MAGIC_SKIP, /* no effect loaded or run; messages still put */
	PS2_MAGIC_CALM, /* no alert */
	PS2_MAGIC_UNKNOWN, /* no player id, or the status has no result */
	PS2_MAGIC_CASTER, /* the player casts */
	PS2_MAGIC_TARGET, /* the caster is a target */
	PS2_MAGIC_TECH, /* kinds 3, 0xe, 0xf: the tech path, as the PS2 */
	PS2_MAGIC_REASONS
};

#define PS2_MAGIC_TARGETS 64

struct Ps2MagicIn {
	int alert; /* the pressure's */
	uint32_t player_id; /* the player's server id (0: not known) */
	int caster_is_player; /* `this` is the control actor */
	int have_result; /* the status has its result block (+0xc) */
	uint32_t caster_id; /* the result block's caster id (+8) */
	uint32_t kind; /* the result block's kind (+0xc) */
	int targets; /* the target ids read (at most PS2_MAGIC_TARGETS) */
	/* Each target entry's id (+4 of the 0x34-byte entries). */
	uint32_t target_id[PS2_MAGIC_TARGETS];
};

static inline int ps2_magic_decide(const struct Ps2MagicIn *in)
{
	if (!in->alert)
		return PS2_MAGIC_CALM;
	if (!in->player_id || !in->have_result)
		return PS2_MAGIC_UNKNOWN;
	if (in->caster_is_player || in->caster_id == in->player_id)
		return PS2_MAGIC_CASTER;
	for (int i = 0; i < in->targets && i < PS2_MAGIC_TARGETS; ++i)
		if (in->target_id[i] == in->caster_id)
			return PS2_MAGIC_TARGET;
	if (in->kind == 3 || in->kind == 0xe || in->kind == 0xf)
		return PS2_MAGIC_TECH;
	return PS2_MAGIC_SKIP;
}

static inline const char *ps2_magic_reason(int r)
{
	static const char *const N[PS2_MAGIC_REASONS] = { "skipped", "calm",
							  "unknown", "caster",
							  "target",  "tech" };
	return r >= 0 && r < PS2_MAGIC_REASONS ? N[r] : "?";
}

/*
 * Effects in a fixed budget. This port's, not the PS2's.
 *
 * Both clients make the effects' elements in their own heap and fall back to
 * the Data heap when it is full. This one ends the game when that fails too.
 * ElemGenerate cannot take a NULL element, so the fallback stays and the
 * spawn is what is refused. Once an element lands outside the effects'
 * heap the budget is full. Spawns of repeating generators (the generators'
 * idle loops, footsteps) are then refused, as Config 59 already thins
 * them, until a probe spawn lands in the effects' heap again. One-shot
 * generators are never refused.
 */
struct Ps2FxBudget {
	uint32_t probe_ms; /* setting: probe spawn interval when full (500) */
	int full; /* an element fell back, and no probe has landed since */
	uint64_t probe_at; /* when full: the next probe's time */
};

/* An element was allocated, in the effects' heap or not. */
static inline void ps2_fxbudget_alloc(struct Ps2FxBudget *b, int in_heap,
				      uint64_t now_ms)
{
	if (in_heap) {
		b->full = 0;
	} else {
		if (!b->full)
			b->probe_at = now_ms + b->probe_ms;
		b->full = 1;
	}
}

/* A repeating generator's spawn: 1 lets it run, 0 refuses it. */
static inline int ps2_fxbudget_spawn(struct Ps2FxBudget *b, uint64_t now_ms)
{
	if (!b->full)
		return 1;
	if (now_ms >= b->probe_at) {
		b->probe_at = now_ms + b->probe_ms;
		return 1;
	}
	return 0;
}

/*
 * Opens within the frame's time.
 *
 * The PS2's load task opens (parses) every file whose read is done until the
 * scanline counter, which each swap resets, is within 8 lines of a multiple of
 * 256: the last half millisecond of each 16.3. The first of a frame is not
 * tested, and with 32 or more loads queued none is. Once stopped, the rest
 * wait for the next frame.
 */
#define PS2_LINE_NS 63556u

struct Ps2Opens {
	int on;
	int opened; /* this frame */
	int stopped; /* this frame's time is up */
	uint32_t waits; /* for the log: opens put off */
};

static inline void ps2_opens_frame(struct Ps2Opens *o)
{
	o->opened = 0;
	o->stopped = 0;
}

/* A read is done, ns after the frame began. Returns 0 to open it later. */
static inline int ps2_opens_allow(struct Ps2Opens *o, int queued, uint64_t ns)
{
	if (o->on && o->opened && queued < 32 &&
	    (o->stopped || ns / PS2_LINE_NS % 256u > 248u)) {
		o->stopped = 1;
		o->waits++;
		return 0;
	}
	o->opened++;
	return 1;
}

/*
 * The filter for battle effects both clients got after 2003 (the game's own is
 * Config 146). A bit for each pair of caster and target:
 *   bits 1-4 I cast, 5-8 a monster, 9-12 my party or alliance, 13-16 others
 * and in each four the target is me, a monster, my party, others. Bit 0 keeps
 * the filter to when I am fighting (status 1 or 3).
 */
enum {
	/* others on monsters and on others, monsters on others */
	PS2_FILTER_OTHERS = 1 << 14 | 1 << 16 | 1 << 8,
};

/*
 * Whether a script may start an effect. shown is the filter's answer. While
 * memory is short the 2012 PS2 client starts none, with a filter that counts
 * at the time.
 */
static inline int ps2_effect_starts(int shown, uint32_t filter, int alert,
				    uint32_t status)
{
	if (!shown || !filter)
		return shown;
	if ((filter & 1) && status != 1 && status != 3)
		return shown;
	return !alert;
}

/*
 * The zones the 2012 PS2 client lights with two suns (0x1b4aa0 there). It
 * lights every other zone with one.
 */
static inline int ps2_two_suns(uint32_t zone)
{
	static const unsigned char more[] = { 129, 136, 137, 138, 155, 156, 164,
					      171, 175, 182, 189, 199, 219 };

	if (zone < 100 || zone >= 540)
		return 1;
	for (unsigned int i = 0; i < sizeof(more); i++)
		if (zone == more[i])
			return 1;
	return 0;
}
