/*
 * TParty: numbers the game leaves out of its party list. Each party member's
 * TP goes beside their name, green once a weapon skill is ready, and the
 * target's HP percent goes beside its health bar. The server does not send
 * the TP of the alliance's other parties, so those have none.
 *
 * The places are fixed distances from the interface's bottom right corner,
 * where the game keeps the party list. The party's own list grows upward
 * from there, and the target's bar sits on top of it.
 */
#include <stdio.h>

#include "xi_mod.h"

/* partymember_t */
#define P_TP 0x2c
#define P_ZONE 0x32 /* u16 */
#define P_ACTIVE 0x7a /* u8 */
/* allianceinfo_t */
#define A_COUNT1 0x13 /* u8: the party's members, you included */
/* target_t, whose first field is the target's index */
#define T_ACTIVE 0x20 /* u8 */
/* entity_t */
#define E_HPP 0xec /* u8 */

#define PARTY 6
#define TP_READY 1000

#define WHITE 0xffffffffu
#define GREEN 0xff00ff00u
#define BLUE 0xff73a6d5u
#define SHADOW 0xc0000000u

/* Interface units from the right and bottom edges; sizes too. */
#define PARTY_RIGHT 95
#define PARTY_BOTTOM 34
#define PARTY_ROW 20
#define PARTY_SIZE 13
#define TARGET_RIGHT 102
#define TARGET_BOTTOM 50

static struct {
	int tp, hp;
} g_tp = { 1, 1 };

struct place {
	float w, h; /* the screen */
	float sx, sy; /* its pixels per interface unit */
};

/* n with its right end `right` in from the edge and its top `bottom` up. */
static void number(const struct place *p, float right, float bottom, float size,
		   uint32_t argb, uint32_t n)
{
	char s[16];
	float x, y, px = size * p->sy;

	snprintf(s, sizeof(s), "%u", n);
	x = p->w - right * p->sx - draw_text_bi_width(px, s);
	y = p->h - bottom * p->sy;
	draw_text_bi(x + 1, y + 1, px, SHADOW, s);
	draw_text_bi(x, y, px, argb, s);
}

/* The game hides its lists under some menus. So do the numbers. */
static int up(const char *window)
{
	return !gameui_ready() || gameui_window_up(window);
}

static void members(const struct place *p, uint32_t count)
{
	uint16_t zone = xi_game_rd16(xi_game_party_member(0) + P_ZONE);

	for (uint32_t i = 0; i < PARTY; ++i) {
		uint32_t m = xi_game_party_member(i), tp;

		if (!m || !xi_game_rd8(m + P_ACTIVE) ||
		    xi_game_rd16(m + P_ZONE) != zone)
			continue;
		tp = xi_game_rd32(m + P_TP);
		number(p, PARTY_RIGHT,
		       PARTY_BOTTOM + PARTY_ROW * ((float)count - 1 - (float)i),
		       PARTY_SIZE, tp >= TP_READY ? GREEN : WHITE, tp);
	}
}

/* The entity under the target cursor, a subtarget's too. 0 for none. */
static uint32_t target(void)
{
	uint32_t t = xi_game_target();

	if (!t || !xi_game_rd8(t + T_ACTIVE))
		return 0;
	return xi_game_entity(xi_game_rd32(t));
}

static void draw(uint32_t w, uint32_t h)
{
	struct place p = { (float)w, (float)h, 0, 0 };
	float uw = 0, uh = 0;
	uint32_t count, t;

	if (xi_game_login_status() != 2 || !up("partywin"))
		return;
	panel_ui_size(&uw, &uh);
	if (!(uw > 0) || !(uh > 0))
		return;
	p.sx = p.w / uw;
	p.sy = p.h / uh;
	count = xi_game_rd8(xi_game_alliance() + A_COUNT1);
	if (count < 1 || count > PARTY)
		count = 1;
	if (g_tp.tp)
		members(&p, count);
	t = g_tp.hp ? target() : 0;
	if (t)
		number(&p, TARGET_RIGHT,
		       TARGET_BOTTOM + PARTY_ROW * (float)count, PARTY_SIZE,
		       BLUE, xi_game_rd8(t + E_HPP));
}

static void set_tp(float v)
{
	g_tp.tp = v != 0;
}

static void set_hp(float v)
{
	g_tp.hp = v != 0;
}

static const struct config_row TP_ROW = {
	"HUD",
	"TParty",
	"Party TP",
	"tparty",
	"tp",
	2,
	{ "Off", "On" },
	{ 0, 1 },
	1,
	"Party members' TP beside their names.",
	set_tp
};

static const struct config_row HP_ROW = {
	"HUD",
	"TParty",
	"Target HP %",
	"tparty",
	"hp",
	2,
	{ "Off", "On" },
	{ 0, 1 },
	1,
	"The target's HP percent beside its health bar.",
	set_hp
};

int mod_tparty(void)
{
	set_tp(config_get_float("tparty", "tp", 1));
	set_hp(config_get_float("tparty", "hp", 1));
	gameui_watch("partywin");
	config_row_add(&TP_ROW);
	config_row_add(&HP_ROW);
	return draw_add("tparty", DRAW_UNDER, draw);
}
