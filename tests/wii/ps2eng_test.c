/* host/ps2eng.h's decisions, run on the host. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ps2eng.h"

static int g_pass, g_fail;

#define CHECK(c)                                                        \
	do {                                                            \
		if (c)                                                  \
			g_pass++;                                       \
		else {                                                  \
			g_fail++;                                       \
			fprintf(stderr, "%s:%d: FAILED %s\n", __FILE__, \
				__LINE__, #c);                          \
		}                                                       \
	} while (0)

/* Pose only drawn actors. */
static struct Ps2PoseIn pose_base(void)
{
	struct Ps2PoseIn in;

	memset(&in, 0, sizeof(in));
	in.actor = 0x2000;
	in.player = 0x1000;
	in.target = 0x3000;
	in.player_known = 1;
	in.posed = 1;
	in.near2 = 30.0f * 30.0f;
	in.dist2 = 100.0f * 100.0f;
	return in;
}

static void test_pose(void)
{
	struct Ps2PoseIn in = pose_base();

	CHECK(ps2_pose_keep(&in) ==
	      PS2_POSE_SKIP); /* far, posed, nobody's: skipped */
	in = pose_base();
	in.event = 1;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_EVENT);
	in = pose_base();
	in.player_known = 0;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_UNKNOWN);
	in = pose_base();
	in.actor = in.player;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_PLAYER);
	in = pose_base();
	in.actor = in.target;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_TARGET);
	/* no target: 0 matches no actor */
	in = pose_base();
	in.target = 0;
	in.actor = 0x2000;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_SKIP);
	in = pose_base();
	in.attached = 1;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_EFFECTS);
	in = pose_base();
	in.posed = 0;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_UNPOSED);
	in = pose_base();
	in.dist2 = 29.0f * 29.0f;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_NEAR);
	/* At the edge: kept. Footsteps test < 900 strictly. */
	in = pose_base();
	in.dist2 = 900.0f;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_NEAR);
	/* no camera: kept */
	in = pose_base();
	in.dist2 = NAN;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_NEAR);
	/* no near rule */
	in = pose_base();
	in.near2 = 0.0f;
	in.dist2 = 1.0f;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_SKIP);
	/* the order: the player before effects, effects before near */
	in = pose_base();
	in.actor = in.player;
	in.attached = 1;
	in.dist2 = 1.0f;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_PLAYER);
	in = pose_base();
	in.attached = 1;
	in.dist2 = 1.0f;
	CHECK(ps2_pose_keep(&in) == PS2_POSE_EFFECTS);
	for (int r = 0; r < PS2_POSE_REASONS; ++r)
		CHECK(strcmp(ps2_pose_reason(r), "?") != 0);
	CHECK(strcmp(ps2_pose_reason(PS2_POSE_REASONS), "?") == 0);
}

/* The pressure, and effect density by load. */
static int near_(float a, float b)
{
	return fabsf(a - b) < 1e-2f;
}

static void test_pressure(void)
{
	struct Ps2Pressure p;

	ps2_pressure_init(&p, 50, 150, 100, 400);
	ps2_pressure_frame(&p, 1000, 0, 0, 0);
	CHECK(p.level == 0.0f && !p.alert); /* the first frame: no time yet */
	for (int i = 1; i <= 100; ++i) /* 30 fps */
		ps2_pressure_frame(&p, 1000 + 33u * i, 0, 0, 0);
	CHECK(near_(p.frame_ms, 33.0f) && p.level == 0.0f && !p.alert);
	for (int i = 1; i <= 100; ++i) /* 10 fps: half way */
		ps2_pressure_frame(&p, 4300 + 100u * i, 0, 0, 0);
	CHECK(near_(p.frame_ms, 100.0f) && near_(p.level, 0.5f) && !p.alert);
	uint64_t t = 14300;

	for (int i = 1; i <= 100; ++i) /* 2 fps, the crowd: full, alert */
		ps2_pressure_frame(&p, t += 500, 0, 0, 0);
	CHECK(near_(p.level, 1.0f) && p.alert);
	/*
	 * a loading screen's 30 s frame counts as 2 s, and the average comes
	 * back down
	 */
	ps2_pressure_frame(&p, t += 30000, 0, 0, 0);
	CHECK(p.frame_ms < 700.0f);
	for (int i = 1; i <= 200; ++i)
		ps2_pressure_frame(&p, t += 20, 0, 0, 0);
	CHECK(p.level == 0.0f && !p.alert);
	/* one long frame among fast ones: an alert for a frame */
	ps2_pressure_frame(&p, t += 400, 0, 0, 0);
	CHECK(p.neck == 12 && p.alert && p.level < 0.5f);
	ps2_pressure_frame(&p, t += 20, 0, 0, 0);
	CHECK(p.neck == 6 && !p.alert);
	/* the halved average: a steady 9 settles at 8, a steady 10 at 9 */
	for (int i = 1; i <= 50; ++i)
		ps2_pressure_frame(&p, t += 150, 0, 0, 0);
	CHECK(p.neck == 8 && !p.alert);
	for (int i = 1; i <= 50; ++i)
		ps2_pressure_frame(&p, t += 165, 0, 0, 0);
	CHECK(p.neck == 9 && p.alert);
	/* the Data heap's alert, whatever the frames */
	for (int i = 1; i <= 50; ++i)
		ps2_pressure_frame(&p, t += 20, 0, 0, 1);
	CHECK(p.neck < 9 && p.alert && p.level == 0.0f);
	for (int i = 1; i <= 50; ++i)
		ps2_pressure_frame(&p, t += 20, 0, 0, 0);

	/*
	 * the pager: 250 ms of faults a second is half way, 400 is full. The
	 * PS2's alert has no part in it.
	 */
	uint32_t ms = 1000;

	ps2_pressure_frame(&p, t += 20, 1, ms, 0);
	CHECK(!p.have_rate);
	/* 5 ms a 20 ms frame: 250 ms a second */
	for (int i = 1; i <= 50; ++i)
		ps2_pressure_frame(&p, t += 20, 1, ms += 5, 0);
	CHECK(p.have_rate && near_(p.fault_rate, 250.0f) &&
	      near_(p.level, 0.5f) && !p.alert);
	for (int i = 1; i <= 100; ++i)
		ps2_pressure_frame(&p, t += 20, 1, ms += 9, 0); /* 450 ms/s */
	CHECK(p.level == 1.0f && !p.alert);
	for (int i = 1; i <= 100; ++i)
		ps2_pressure_frame(&p, t += 20, 1, ms, 0); /* none */
	CHECK(p.fault_rate == 0.0f && p.level == 0.0f && !p.alert);
	/* the counter wraps */
	ms = 0xfffffff0u;
	for (int i = 1; i <= 100; ++i)
		ps2_pressure_frame(&p, t += 20, 1, ms += 2, 0);
	CHECK(near_(p.fault_rate, 100.0f) && p.level == 0.0f);
	/* the clock going back starts a new window, no rate from it */
	ps2_pressure_frame(&p, t - 5000, 1, ms, 0);
	CHECK(near_(p.fault_rate, 100.0f));

	CHECK(ps2_ramp(10, 50, 150) == 0.0f && ps2_ramp(150, 50, 150) == 1.0f &&
	      ps2_ramp(NAN, 50, 150) == 0.0f);
	CHECK(ps2_ramp(60, 50, 50) == 1.0f); /* room = slow: a step */
}

static void test_fx(void)
{
	CHECK(near_(ps2_fx_factor(0.0f, 0.3f), 1.0f));
	CHECK(near_(ps2_fx_factor(1.0f, 0.3f), 0.3f));
	CHECK(near_(ps2_fx_factor(0.5f, 0.3f), 0.65f));
	CHECK(near_(ps2_fx_factor(2.0f, 0.3f), 0.3f) &&
	      near_(ps2_fx_factor(-1.0f, 0.3f), 1.0f));
	CHECK(near_(ps2_fx_factor(1.0f, 1.0f),
		    1.0f)); /* FFXI_PS2_FXMIN=1: never scaled */
	/*
	 * a floor of 0 would be "effects off" (three draw paths skip a factor
	 * of exactly 0.0): held at PS2_FX_MIN_FLOOR
	 */
	CHECK(near_(ps2_fx_factor(1.0f, 0.0f), PS2_FX_MIN_FLOOR) &&
	      ps2_fx_factor(1.0f, 0.0f) > 0.0f);
	CHECK(near_(ps2_fx_factor(1.0f, -3.0f), PS2_FX_MIN_FLOOR) &&
	      near_(ps2_fx_factor(1.0f, 7.0f), 1.0f));
}

/* The magic skip. */
static struct Ps2MagicIn magic_base(void)
{
	struct Ps2MagicIn in;

	memset(&in, 0, sizeof(in));
	in.alert = 1;
	in.player_id = 0x01000123;
	in.have_result = 1;
	in.caster_id = 0x01000456;
	in.kind = 4; /* magic */
	in.targets = 2;
	in.target_id[0] = 0x0100a001;
	in.target_id[1] = 0x0100a002;
	return in;
}

static void test_magic(void)
{
	struct Ps2MagicIn in = magic_base();

	CHECK(ps2_magic_decide(&in) ==
	      PS2_MAGIC_SKIP); /* another's spell on others, under alert */
	in = magic_base();
	in.alert = 0;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_CALM);
	in = magic_base();
	in.player_id = 0;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_UNKNOWN);
	in = magic_base();
	in.have_result = 0;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_UNKNOWN);
	in = magic_base();
	in.caster_is_player = 1;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_CASTER);
	in = magic_base();
	in.caster_id = in.player_id;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_CASTER);
	/* on the caster itself: shown */
	in = magic_base();
	in.target_id[1] = in.caster_id;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_TARGET);
	in = magic_base();
	in.targets = 64;
	in.target_id[63] = in.caster_id;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_TARGET);
	/* on the player: skipped */
	in = magic_base();
	in.target_id[1] = in.player_id;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_SKIP);
	/* past the count: not a target */
	in = magic_base();
	in.targets = 1;
	in.target_id[1] = in.caster_id;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_SKIP);
	/* The count is held to the array. */
	in = magic_base();
	in.targets = 1000;
	in.target_id[63] = 7;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_SKIP);
	/* no targets */
	in = magic_base();
	in.targets = 0;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_SKIP);
	for (uint32_t k = 0; k < 0x20; ++k) {
		in = magic_base();
		in.kind = k;
		int tech = k == 3 || k == 0xe || k == 0xf;

		CHECK(ps2_magic_decide(&in) ==
		      (tech ? PS2_MAGIC_TECH : PS2_MAGIC_SKIP));
	}
	/* the player's own: never skipped, whatever the kind or the alert */
	in = magic_base();
	in.caster_is_player = 1;
	in.kind = 3;
	CHECK(ps2_magic_decide(&in) == PS2_MAGIC_CASTER);
	for (int r = 0; r < PS2_MAGIC_REASONS; ++r)
		CHECK(strcmp(ps2_magic_reason(r), "?") != 0);
}

/* Effects in a fixed budget. */
/*
 * A toy effects' heap with room for cap elements, each living life_ms.
 * spawns_per_frame spawns a frame, one element each. With the budget on a
 * refused spawn makes none. Returns the fallbacks; *made counts elements.
 */
static unsigned int budget_sim(int on, int cap, int spawns_per_frame,
			       uint64_t life_ms, unsigned int frames,
			       unsigned int *made, unsigned int *refused)
{
	enum { MAXLIVE = 100000 };
	static uint64_t dies[MAXLIVE];
	static int in_heap[MAXLIVE];
	int live = 0, used = 0;
	unsigned int fell = 0;
	struct Ps2FxBudget b = { 500, 0, 0 };
	*made = *refused = 0;
	for (unsigned int f = 0; f < frames; ++f) {
		uint64_t now = 1000 + 33ull * f;

		for (int i = 0; i < live;) /* the dead go */
			if (dies[i] <= now) {
				used -= in_heap[i];
				dies[i] = dies[live - 1];
				in_heap[i] = in_heap[live - 1];
				live--;
			} else
				++i;
		for (int k = 0; k < spawns_per_frame; ++k) {
			if (on && !ps2_fxbudget_spawn(&b, now)) {
				(*refused)++;
				continue;
			}
			int in = used < cap;

			used += in;
			fell += !in;
			if (live < MAXLIVE) {
				dies[live] = now + life_ms;
				in_heap[live] = in;
				live++;
			}
			(*made)++;
			if (on)
				ps2_fxbudget_alloc(&b, in, now);
		}
	}
	return fell;
}

static void test_budget(void)
{
	struct Ps2FxBudget b = { 500, 0, 0 };

	CHECK(ps2_fxbudget_spawn(&b, 100)); /* room */
	ps2_fxbudget_alloc(&b, 1, 100);
	CHECK(!b.full && ps2_fxbudget_spawn(&b, 101));
	ps2_fxbudget_alloc(&b, 0, 200); /* a fallback: full */
	CHECK(b.full && !ps2_fxbudget_spawn(&b, 201) &&
	      !ps2_fxbudget_spawn(&b, 699));
	CHECK(ps2_fxbudget_spawn(&b, 700)); /* the probe */
	CHECK(!ps2_fxbudget_spawn(&b, 701)); /* one a probe interval */
	/* The probe fell back too: still full, the next a whole interval on. */
	ps2_fxbudget_alloc(&b, 0, 702);
	CHECK(b.full && !ps2_fxbudget_spawn(&b, 1199) &&
	      ps2_fxbudget_spawn(&b, 1200));
	ps2_fxbudget_alloc(&b, 1, 1201); /* it landed: room again */
	CHECK(!b.full && ps2_fxbudget_spawn(&b, 1202) &&
	      ps2_fxbudget_spawn(&b, 1203));
	/*
	 * a fallback from a call never refused (a one-shot's) while full does
	 * not move the probe
	 */
	ps2_fxbudget_alloc(&b, 0, 2000);
	ps2_fxbudget_alloc(&b, 0, 2400);
	CHECK(ps2_fxbudget_spawn(&b, 2500));

	/*
	 * the toy heap: 1,000 elements of room, 60 spawns a frame living 1 s
	 * (2,000 wanted at once)
	 */
	unsigned int made_off, made_on, ref_off, ref_on;
	unsigned int fell_off =
		budget_sim(0, 1000, 60, 1000, 3000, &made_off, &ref_off);
	unsigned int fell_on =
		budget_sim(1, 1000, 60, 1000, 3000, &made_on, &ref_on);
	printf("  budget toy: off %u made, %u fell back; on %u made, %u fell back, %u refused\n",
	       made_off, fell_off, made_on, fell_on, ref_on);
	CHECK(fell_off > 50000 && ref_off == 0);
	CHECK(fell_on <=
	      1 + 3000u * 33 / 500); /* at most the first and one a probe */
	CHECK(made_on >
	      2900 * 30 / 2); /* the heap stays about full: not starved */
	/* within the room, nothing is refused */
	unsigned int fell_fit =
		budget_sim(1, 1000, 10, 1000, 3000, &made_on, &ref_on);
	CHECK(fell_fit == 0 && ref_on == 0 && made_on == 30000);
}

/* Opens within the frame's time. */
static void test_opens(void)
{
	struct Ps2Opens o = { .on = 1 };
	const uint64_t line = PS2_LINE_NS;

	ps2_opens_frame(&o);
	/* the first of a frame opens at any time, the rest until line 248 */
	CHECK(ps2_opens_allow(&o, 5, 250 * line));
	CHECK(ps2_opens_allow(&o, 5, 256 * line));
	CHECK(ps2_opens_allow(&o, 5, (256 + 248) * line));
	CHECK(!ps2_opens_allow(&o, 5, (256 + 249) * line));
	/* stopped: the rest of the frame waits too */
	CHECK(!ps2_opens_allow(&o, 5, 600 * line));
	CHECK(o.opened == 3 && o.waits == 2);
	/* 32 queued: no limit */
	CHECK(ps2_opens_allow(&o, 32, 255 * line));
	CHECK(!ps2_opens_allow(&o, 31, 0));
	ps2_opens_frame(&o);
	CHECK(ps2_opens_allow(&o, 5, 255 * line));
	/* long after a swap, as on a slow frame */
	CHECK(ps2_opens_allow(&o, 5, 100000ull * 256 * line));
	o.on = 0;
	ps2_opens_frame(&o);
	for (int i = 0; i < 40; ++i)
		CHECK(ps2_opens_allow(&o, 5, 255 * line));
}

static void test_filter(void)
{
	const uint32_t f = PS2_FILTER_OTHERS;

	CHECK(f == 0x14100);
	/* the game's own answer stands while memory is not short */
	CHECK(ps2_effect_starts(1, f, 0, 0) && !ps2_effect_starts(0, f, 0, 0));
	CHECK(!ps2_effect_starts(1, f, 1, 0) && !ps2_effect_starts(0, f, 1, 0));
	/* no filter, no rule */
	CHECK(ps2_effect_starts(1, 0, 1, 1));
	/* bit 0: only while fighting */
	CHECK(ps2_effect_starts(1, f | 1, 1, 0));
	CHECK(!ps2_effect_starts(1, f | 1, 1, 1));
	CHECK(ps2_effect_starts(1, f | 1, 1, 2));
	CHECK(!ps2_effect_starts(1, f | 1, 1, 3));
}

static void test_suns(void)
{
	int two = 0;

	CHECK(ps2_two_suns(0) && ps2_two_suns(50) && ps2_two_suns(99));
	CHECK(!ps2_two_suns(100) && !ps2_two_suns(231) && !ps2_two_suns(235));
	CHECK(ps2_two_suns(219) && !ps2_two_suns(539) && ps2_two_suns(540));
	for (uint32_t z = 100; z < 540; z++)
		two += ps2_two_suns(z);
	CHECK(two == 13);
}

int main(void)
{
	test_filter();
	test_suns();
	test_pose();
	test_pressure();
	test_fx();
	test_magic();
	test_budget();
	test_opens();
	printf("ps2eng-test: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
