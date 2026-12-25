/*
 * Changing jobs in your Mog House. See jobio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The job record is 0x100f11d0() = [0x104e0f48] + 0x1a61c:
 * +4 the main job, +7 the support job, +8 the unlocked jobs, a bit each
 * (bit 0 is not a job). The game's job grid (0x10149790) takes only an
 * unlocked job that is neither the main nor the support job. Its window
 * keeps the picks in [0x1066a2f0] and [0x1066a2f4], and its question's
 * yes (0x1024e5f0) sends them (0x100f1160, packet 0x100). The Mog House
 * row first asks the game's gate (0x101cd790(4, ...)) and waits out the
 * menu's timer ([[0x1057946c] + 0x18] against the game clock).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "jobio.h"
#include "mods.h"
#include "../svc/game.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_JOB_RECORD) && defined(FFXI_MODS_JOB_MAIN) &&          \
	defined(FFXI_MODS_JOB_SUB) && defined(FFXI_MODS_JOB_CHANGE_YES) &&   \
	defined(FFXI_MODS_JOB_LEVEL_WIN) && defined(FFXI_MODS_SYNTH_BUSY) && \
	defined(FFXI_MODS_GAME_CLOCK) && defined(FFXI_MODS_MOG_MENU_HOLDER)
#define JOB 1
#endif

enum {
	R_MAIN = 4,
	R_SUB = 7,
	R_UNLOCKED = 8,
	GATE_KIND = 4, /* what the Mog House row asks */
	MENU_TIMER = 0x18,
	CAT_QUESTION = 0xa,
	Q_CHANGE = 0x24,
	CAT_JOB = 0x12,
};

static struct {
	int fake, fake_mog;
	int faked, main, sub;
} g;

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

int jobio_fake(void)
{
	static int read;

	if (!read) {
		read = 1;
		g.fake = env_on("XI_MODS_FAKE_JOB");
		g.fake_mog = env_on("XI_MODS_FAKE_MOGHOUSE");
	}
	return g.fake;
}

int jobio_ready(void)
{
#if defined(JOB)
	return 1;
#else
	return jobio_fake();
#endif
}

#if defined(JOB)
static uint32_t record(void)
{
	uint32_t r = guest_call(FFXI_MODS_JOB_RECORD, 0, NULL);

	return r && xi_mapped(r, R_UNLOCKED + 4) ? r : 0;
}
#endif

/* The Mog House row's own checks. quiet: no game message on a refusal. */
int jobio_gate(int quiet)
{
	int own;

	jobio_fake();
	if (g.fake_mog)
		return 1;
	if (!mods_mog_house(&own) || !own)
		return 0;
#if defined(JOB)
	{
		uint32_t args[2] = { GATE_KIND, quiet ? 1u : 0u };
		uint32_t h = rd32(FFXI_MODS_MOG_MENU_HOLDER);

		if (!(guest_call(FFXI_MODS_SYNTH_BUSY, 2, args) & 0xff))
			return 0;
		return h && rd32(h + MENU_TIMER) <
				    guest_call(FFXI_MODS_GAME_CLOCK, 0, NULL);
	}
#else
	(void)quiet;
	return 0;
#endif
}

int jobio_read(struct jobio *out)
{
	memset(out, 0, sizeof(*out));
	if (!jobio_ready())
		return 0;
#if defined(JOB)
	{
		uint32_t r = record();

		if (r) {
			out->main = rd8(r + R_MAIN);
			out->sub = rd8(r + R_SUB);
			out->unlocked = rd32(r + R_UNLOCKED) & ~1u;
		}
	}
#endif
	for (int j = 1; j <= JOBIO_JOBS; ++j) {
		int lv = xi_game_job_level((uint32_t)j);

		out->level[j] = lv > 0 ? lv : 0;
	}
	if (jobio_fake()) {
		/* the replay's record may be empty: a sample that can change */
		if (!out->unlocked)
			out->unlocked = 0x3ffffe & ~(1u << 15 | 1u << 18);
		if (!out->main)
			out->main = 1, out->sub = 0;
		if (g.faked)
			out->main = g.main, out->sub = g.sub;
	}
	out->ok = jobio_gate(1);
	return 1;
}

int jobio_can(const struct jobio *j, int main, int sub)
{
	if (!j->ok || main < 1 || main > JOBIO_JOBS || sub < 0 ||
	    sub > JOBIO_JOBS || main == sub)
		return 0;
	if (!(j->unlocked >> main & 1))
		return 0;
	/* no support job stays allowed only as it is now */
	if (sub ? !(j->unlocked >> sub & 1) : j->sub != 0)
		return 0;
	return main != j->main || sub != j->sub;
}

int jobio_change(int main, int sub)
{
	struct jobio j;

	if (!jobio_read(&j) || !jobio_can(&j, main, sub) || !jobio_gate(0))
		return 0;
	if (jobio_fake()) {
		g.faked = 1;
		g.main = main;
		g.sub = sub;
		fprintf(stderr, "[job] fake change to main %d, support %d\n",
			main, sub);
		return 1;
	}
#if defined(JOB)
	{
		uint32_t args[2] = { 0, 1 }; /* the question's yes */

		/* the yes marks the game's job level window to redraw */
		if (!rd32(FFXI_MODS_JOB_LEVEL_WIN))
			return 0;
		wr32(FFXI_MODS_JOB_MAIN, (uint32_t)main);
		wr32(FFXI_MODS_JOB_SUB, (uint32_t)sub);
		guest_call(FFXI_MODS_JOB_CHANGE_YES, 2, args);
		fprintf(stderr, "[job] change to main %d, support %d\n", main,
			sub);
		return 1;
	}
#else
	return 0;
#endif
}

/* Logs the first question asked, shown or not, with the raw bytes. */
static void question_log(const char *why, const char *fmt)
{
	static int logged;

	if (logged)
		return;
	logged = 1;
	fprintf(stderr, "[job] question: %s %s,", fmt ? fmt : "", why);
	for (const char *c = fmt; c && *c; ++c)
		fprintf(stderr, " %02x", (unsigned char)*c);
	fprintf(stderr, "\n");
}

/*
 * Some entries of the game's string tables hold a placeholder name, as
 * "FMT_JOBCHGMAIN", with no text behind it in any data file.
 */
static int is_key(const char *s)
{
	return *s && s[strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")] == 0;
}

/*
 * The game fills its question with the main job's name (0x1024e540),
 * with its C library's sprintf: one conversion.
 */
void jobio_question(int main, char *out, size_t n)
{
	char fmt[256], job[64];
	const char *p;

	if (!n)
		return;
	out[0] = 0;
	if (!mods_game_string(CAT_QUESTION, Q_CHANGE, fmt, sizeof(fmt))) {
		question_log("string (0xa, 0x24) missing", NULL);
		return;
	}
	if (!mods_game_string(CAT_JOB, main, job, sizeof(job))) {
		question_log("job name missing", fmt);
		return;
	}
	if (is_key(fmt)) {
		question_log("key, hidden", fmt);
		return;
	}
	p = strchr(fmt, '%');
	if (!p) {
		question_log("no %s, shown as it is", fmt);
		snprintf(out, n, "%s", fmt);
		return;
	}
	/* skip flags and width, as "%-10s" */
	p += strspn(p + 1, "-+ #0123456789.") + 1;
	if (*p != 's' || strchr(p + 1, '%')) {
		question_log("not one %s, not shown", fmt);
		return;
	}
	question_log("shown", fmt);
	snprintf(out, n, "%.*s%s%s", (int)(strchr(fmt, '%') - fmt), fmt, job,
		 p + 1);
}
