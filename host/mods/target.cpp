/*
 * Target: a touch replacement for the game's target window, at the top
 * centre of the screen, away from the party rail and the keys.
 *
 *  - The target's name, what it is, its HP as a bar and a number, the
 *    distance, and a lock mark when locked on.
 *  - A party member's buffs and debuffs, as the party rail shows them.
 *  - While the game asks for a sub-target (<st>, <stpc> and the like) a
 *    second line shows who the line will go to.
 *  - Swipe the card left or right for the next target, as Tab does.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "ui.hpp"

namespace
{

/* entity_t and target_t (host/addons/game_fields.inc) */
enum : uint32_t {
	ENT_SERVER_ID = 0x78,
	ENT_NAME = 0x7c,
	ENT_DISTANCE = 0xd8, /* squared, in yalms */
	ENT_HPP = 0xec,
	ENT_SPAWN_FLAGS = 0x1d0,
	ENT_TRUST_OWNER = 0x2a4,
	/*
	 * Targets[2]. During a sub-target pick slot 0 is the pick and slot
	 * 1 the target saved when it began; otherwise slot 0 is the target.
	 */
	TGT_ENTRY = 40,
	TGT_INDEX = 0x0,
	TGT_SAVED = 0x52, /* slot 1 holds a saved target */
	TGT_LOCKED = 0x5c, /* bits 0-1 live; 2-3 the lock saved by a pick */
	TGT_PICKING = 0xc4,
};

enum { NBUFFS = 32 };

/* in points */
const float CARD_W = 300, MARGIN = 10, SWIPE = 32;

struct Seen {
	bool on;
	uint32_t index;
	char name[25];
	const char *kind;
	int hpp;
	float yalms;
	int16_t buffs[NBUFFS];
	int secs[NBUFFS];
	int nbuffs;
};

struct St {
	Seen main, sub;
	bool locked = false;
	ImVec2 a, b; /* the card */
	int held = -1;
	float x0 = 0, y0 = 0;
	float pt = 1;
} S;

/* --- reading the game ---------------------------------------------------- */

const char *kind_of(uint32_t ent, uint32_t index)
{
	uint32_t flags = xi_game_rd32(ent + ENT_SPAWN_FLAGS);
	int32_t me = xi_game_player_index();

	if ((int32_t)index == me)
		return "You";
	if (me >= 0 && xi_game_rd16(ent + ENT_TRUST_OWNER) == (uint32_t)me)
		return "Trust";
	if (flags & 0x10)
		return "Monster";
	if (flags & 0x01)
		return "Player";
	return "NPC";
}

/* Whether entity `index` is in party 1, and as which row (0 is you). */
int party_row(uint32_t index)
{
	for (uint32_t i = 0; i < 6; ++i) {
		uint32_t p = xi_game_party_member(i);

		if (p && xi_game_rd8(p + 0x7a) &&
		    xi_game_rd32(p + 0x1c) == index)
			return (int)i;
	}
	return -1;
}

void read_entry(Seen *s, uint32_t t, int slot)
{
	uint32_t index =
		xi_game_rd32(t + (uint32_t)slot * TGT_ENTRY + TGT_INDEX);
	uint32_t ent = index ? xi_game_entity(index) : 0;
	int row;

	memset(s, 0, sizeof(*s));
	if (!ent)
		return;
	s->on = true;
	s->index = index;
	xi_game_rd(ent + ENT_NAME, s->name, 24);
	s->name[24] = 0;
	s->kind = kind_of(ent, index);
	s->hpp = xi_game_rd8(ent + ENT_HPP);
	uint32_t d = xi_game_rd32(ent + ENT_DISTANCE);
	float d2;

	memcpy(&d2, &d, 4);
	s->yalms = sqrtf(SDL_max(0.0f, d2));
	row = party_row(index);
	if (row >= 0)
		s->nbuffs = mod_buffs(row == 0,
				      xi_game_rd32(ent + ENT_SERVER_ID),
				      s->buffs, s->secs);
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

ImU32 hp_color(int hpp)
{
	if (hpp <= 25)
		return IM_COL32(240, 90, 80, 255);
	if (hpp <= 50)
		return IM_COL32(240, 200, 90, 255);
	return IM_COL32(120, 220, 130, 255);
}

/* The target's card: name, kind, distance, lock, HP and buffs. */
float draw_main(ImDrawList *dl, float x, float y, float cw)
{
	ImFont *bold = mod_font(1), *reg = mod_font(0);
	char buf[64];
	float tw;

	/* name and what it is; the distance and lock on the right */
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + P(48)), MOD_KEY_BG);
	dl->AddText(bold, P(15), ImVec2(x + P(8), y + P(5)), MOD_TEXT,
		    S.main.name);
	snprintf(buf, sizeof(buf), "%s%.1f'", S.locked ? "LOCK  " : "",
		 S.main.yalms);
	tw = reg->CalcTextSizeA(P(11), FLT_MAX, 0, buf).x;
	dl->AddText(reg, P(11), ImVec2(x + cw - P(8) - tw, y + P(8)),
		    S.locked ? MOD_KEY_LIT : MOD_TEXT_DIM, buf);
	dl->AddText(reg, P(11),
		    ImVec2(x + P(8) +
				   bold->CalcTextSizeA(P(15), FLT_MAX, 0,
						       S.main.name)
					   .x +
				   P(8),
			   y + P(8)),
		    MOD_TEXT_DIM, S.main.kind);

	/* HP */
	float by = y + P(28), bw = cw - P(16) - P(44);
	dl->AddRectFilled(ImVec2(x + P(8), by),
			  ImVec2(x + P(8) + bw, by + P(8)),
			  IM_COL32(255, 255, 255, 30));
	dl->AddRectFilled(ImVec2(x + P(8), by),
			  ImVec2(x + P(8) + bw * S.main.hpp / 100.0f,
				 by + P(8)),
			  hp_color(S.main.hpp));
	snprintf(buf, sizeof(buf), "%d%%", S.main.hpp);
	tw = bold->CalcTextSizeA(P(13), FLT_MAX, 0, buf).x;
	dl->AddText(bold, P(13), ImVec2(x + cw - P(8) - tw, by - P(4)),
		    MOD_TEXT, buf);
	y += P(48);

	/* a party member's buffs and debuffs */
	if (S.main.nbuffs) {
		float is = P(16), ix = x + P(8);

		dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + P(22)),
				  MOD_KEY_BG);
		for (int i = 0; i < S.main.nbuffs; ++i) {
			ImTextureID t = mod_status_icon(S.main.buffs[i]);

			if (ix + is > x + cw - P(8))
				break;
			if (t)
				dl->AddImage(ImTextureRef(t),
					     ImVec2(ix, y + P(3)),
					     ImVec2(ix + is, y + P(3) + is));
			ix += is + P(2);
		}
		y += P(22);
	}
	return y;
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	ImFont *bold = mod_font(1);
	char buf[64];
	float x, y, cw;

	(void)h;
	S.pt = mod_points(w);
	if (!xi_game_char() || (!S.main.on && !S.sub.on)) {
		mods_set_hits(&MOD_TARGET, NULL, 0);
		return;
	}
	cw = P(CARD_W);
	x = (w - cw) / 2;
	y = P(MARGIN);
	S.a = ImVec2(x, y);

	if (S.main.on)
		y = draw_main(dl, x, y, cw);

	/* the sub-target the game is asking for */
	if (S.sub.on) {
		snprintf(buf, sizeof(buf), "\xe2\x86\x92 %s  %d%%", S.sub.name,
			 S.sub.hpp);
		dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cw, y + P(24)),
				  MOD_KEY_BG_DOWN);
		dl->AddText(bold, P(13), ImVec2(x + P(8), y + P(5)),
			    MOD_KEY_LIT, buf);
		y += P(24);
	}
	S.b = ImVec2(x + cw, y);
	dl->AddRect(S.a, S.b, MOD_KEY_EDGE, 0, 0, P(1));

	struct mod_rect hit = { S.a.x, S.a.y, S.b.x - S.a.x, S.b.y - S.a.y };
	mods_set_hits(&MOD_TARGET, &hit, 1);
}

/* --- touch --------------------------------------------------------------- */

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		if (S.held < 0)
			S.held = id, S.x0 = x, S.y0 = y;
		return;
	}
	if (id != S.held || phase == MOD_MOVE)
		return;
	S.held = -1;
	if (phase == MOD_CANCEL)
		return;
	float dx = x - S.x0;
	if (fabsf(dx) >= P(SWIPE) && fabsf(dx) > fabsf(y - S.y0))
		mods_press_key(SDL_SCANCODE_TAB); /* the game's next target */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (!on)
		S.held = -1;
}

/*
 * <stpt>, <stal> and the party menus pick from the party list, not the
 * target manager: show the party list's cursor row as the pick.
 */
void party_pick(Seen *s)
{
	int row, lo, hi;
	uint32_t p;

	if (!mods_party_pick(&row, &lo, &hi) || row < 0 || row >= 18)
		return;
	p = xi_game_party_member((uint32_t)row);
	if (!p)
		return;
	memset(s, 0, sizeof(*s));
	s->on = true;
	s->index = xi_game_rd32(p + 0x1c);
	xi_game_rd(p + 0x06, s->name, 18);
	s->name[18] = 0;
	s->hpp = xi_game_rd8(p + 0x30);
}

void frame(void)
{
	uint32_t t = xi_game_char() ? xi_game_target() : 0;

	if (!t) {
		S.main.on = S.sub.on = false;
		return;
	}
	if (xi_game_rd32(t + TGT_PICKING)) {
		if (xi_game_rd8(t + TGT_SAVED))
			read_entry(&S.main, t, 1);
		else
			S.main.on = false;
		read_entry(&S.sub, t, 0);
	} else {
		read_entry(&S.main, t, 0);
		S.sub.on = false;
	}
	party_pick(&S.sub);
	S.locked = (xi_game_rd32(t + TGT_LOCKED) & 3) != 0;
}

} // namespace

extern "C" const struct mod MOD_TARGET = {
	"target",
	"Target",
	"A touch target card at the top of the screen. Turns off the game's target window.",
	1u << MOD_BLOCK_TARGET,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
