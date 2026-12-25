/*
 * Remodel in your Mog House. See remodelio.h.
 *
 * Addresses are recomp/meta/builds.json "names" (2026-12-03 in the
 * comments). The Mog House row opens the style list [0x10664398]
 * (0x101d7f50). Its rows are strings 0x1be-0x1c1 of table 0xc, with the
 * styles 0x267-0x26a. The last is dim, and refused, without key item
 * 0xbeb. A pick asks string 0x1c3, and its yes (0x101d8190) sends
 * 0x100f0c70(5, [list + 0x50], style): packet 0xcb.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "build.h"
#include "gthread.h"
#include "jobio.h"
#include "mods.h"
#include "remodelio.h"
#include "../svc/xi.h"

#if defined(FFXI_MODS_REMODEL_LIST) && defined(FFXI_MODS_REMODEL_SEND) && \
	defined(FFXI_MODS_KEY_ITEM_HAS)
#define REMODEL 1
#endif

enum {
	CAT = 0xc,
	NAME0 = 0x1be,
	QUESTION = 0x1c3,
	STYLE0 = 0x267,
	KEY_ITEM = 0xbeb, /* the last style needs it */
	KIND = 5,
	LIST_ARG = 0x50,
};

static int env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

int remodelio_fake(void)
{
	static int read, fake;

	if (!read) {
		read = 1;
		fake = env_on("XI_MODS_FAKE_REMODEL");
	}
	return fake;
}

int remodelio_ready(void)
{
#if defined(REMODEL)
	return jobio_ready();
#else
	return remodelio_fake();
#endif
}

void remodelio_name(int i, char *out, size_t n)
{
	if (!n)
		return;
	out[0] = 0;
	if (i >= 0 && i < REMODELIO_STYLES)
		mods_game_string(CAT, NAME0 + i, out, (int)n);
}

int remodelio_open(int i)
{
	if (i < 0 || i >= REMODELIO_STYLES)
		return 0;
	if (i < REMODELIO_STYLES - 1 || remodelio_fake())
		return 1;
#if defined(REMODEL)
	{
		uint32_t k = KEY_ITEM;

		return (guest_call(FFXI_MODS_KEY_ITEM_HAS, 1, &k) & 0xff) != 0;
	}
#else
	return 0;
#endif
}

int remodelio_ok(void)
{
	if (!jobio_gate(1))
		return 0;
#if defined(REMODEL)
	return remodelio_fake() || rd32(FFXI_MODS_REMODEL_LIST) != 0;
#else
	return remodelio_fake();
#endif
}

int remodelio_change(int i)
{
	if (!remodelio_open(i) || !remodelio_ok() || !jobio_gate(0))
		return 0;
	if (remodelio_fake()) {
		fprintf(stderr, "[remodel] fake change to style %#x\n",
			STYLE0 + i);
		return 1;
	}
#if defined(REMODEL)
	{
		uint32_t list = rd32(FFXI_MODS_REMODEL_LIST);
		uint32_t args[3] = { KIND, 0, (uint32_t)(STYLE0 + i) };

		if (!list)
			return 0;
		args[1] = rd8(list + LIST_ARG);
		if (!(guest_call(FFXI_MODS_REMODEL_SEND, 3, args) & 0xff))
			return 0;
		fprintf(stderr, "[remodel] change to style %#x\n", STYLE0 + i);
		return 1;
	}
#else
	return 0;
#endif
}

void remodelio_question(char *out, size_t n)
{
	if (!n)
		return;
	out[0] = 0;
	mods_game_string(CAT, QUESTION, out, (int)n);
}
