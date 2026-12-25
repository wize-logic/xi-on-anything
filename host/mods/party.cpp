/*
 * Party: a touch replacement for the game's party and alliance lists.
 *
 *  - Your party is a rail of rows in the top right corner, you first:
 *    name, TP, HP and MP bars, and every buff and debuff as an
 *    icon. Your own icons show the time left when it is short.
 *  - The other twelve of an alliance are a grid of small cells, name and
 *    HP only: the game has no more for them.
 *  - Tap a row or cell to target that member, as F1-F6 do. While the game
 *    waits for a party pick (<stpt>, <stal>, the party menus) the rows
 *    grow, the game's cursor row is lit, a tap picks, and Cancel cancels.
 *
 * The rail sits left of the Actions mod's launchers and above its action
 * row; the macro grid may cover it while open.
 *
 * A party invite is a card in the middle of the screen, with the game's
 * line for it and Yes / No, in place of the game's window. The title
 * says only Party: the game's line says what is asked. Over an open sheet
 * it is a prompt that takes every tap. Escape leaves it up: the game's
 * window answers only Yes or No (2026-12-03 0x10207ae0).
 * XI_MODS_FAKE_INVITE=1 shows a sample card; its keys only close it.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PM_SIZE = 0x7c,
	PM_NAME = 0x06,
	PM_SERVER_ID = 0x18,
	PM_TARGET_INDEX = 0x1c,
	PM_HP = 0x24,
	PM_MP = 0x28,
	PM_TP = 0x2c,
	PM_HPP = 0x30,
	PM_MPP = 0x31,
	PM_MAIN_JOB = 0x6d,
	PM_MAIN_LEVEL = 0x6e,
	PM_ACTIVE = 0x7a,
};

const char *const JOBS[] = { "",    "WAR", "MNK", "WHM", "BLM", "RDM",
			     "THF", "PLD", "DRK", "BST", "BRD", "RNG",
			     "SAM", "NIN", "DRG", "SMN", "BLU", "COR",
			     "PUP", "DNC", "SCH", "GEO", "RUN" };

enum { NMEMBERS = 18, NBUFFS = 32 };

struct Member {
	bool active;
	bool near; /* has an entity: in the zone and in range */
	char name[19];
	uint32_t index;
	int hp, mp, tp, hpp, mpp;
	int job, level;
	int16_t buffs[NBUFFS];
	int secs[NBUFFS]; /* time left, -1 unknown */
	int nbuffs;
};

/* in points */
const float RAIL_W = 216, ROW_H = 49, ROW_H_PICK = 58, GAP = 3, ICON = 14,
	    CELL_W = 42, CELL_H = 20, MARGIN = 12, CARD_W = 340, KEY_H = 44;

enum Kind { K_NONE, K_ROW, K_CANCEL, K_YES, K_NO };

struct Spot {
	Kind kind;
	int row; /* party row 0-17 */
	ImVec2 a, b;
};

struct St {
	Member m[NMEMBERS];
	uint32_t target = 0xffffffffu; /* the current target's index */
	bool pick = false;
	int pick_row = 0, pick_lo = 0, pick_hi = 0;
	/* a party invite the game waits on */
	bool invite = false, fake_invite = false, modal = false;
	char inviter[17] = "", invite_line[160] = "";
	Spot spots[NMEMBERS + 4];
	int nspots = 0;
	Spot press = {};
	int held = -1;
	float pt = 1;
} S;

/* --- reading the game ---------------------------------------------------- */

void read_party(void)
{
	uint32_t t = xi_game_target();

	S.target = t ? xi_game_rd32(t) : 0xffffffffu;
	for (int i = 0; i < NMEMBERS; ++i) {
		uint32_t p = xi_game_party_member((uint32_t)i);
		Member *m = &S.m[i];

		memset(m, 0, sizeof(*m));
		if (!p || !xi_game_rd8(p + PM_ACTIVE))
			continue;
		xi_game_rd(p + PM_NAME, m->name, 18);
		m->name[18] = 0;
		if (!m->name[0])
			continue;
		m->active = true;
		m->index = xi_game_rd32(p + PM_TARGET_INDEX);
		m->near = m->index && xi_game_entity(m->index) != 0;
		m->hp = (int)xi_game_rd32(p + PM_HP);
		m->mp = (int)xi_game_rd32(p + PM_MP);
		m->tp = (int)xi_game_rd32(p + PM_TP);
		m->hpp = xi_game_rd8(p + PM_HPP);
		m->mpp = xi_game_rd8(p + PM_MPP);
		m->job = xi_game_rd8(p + PM_MAIN_JOB);
		m->level = xi_game_rd8(p + PM_MAIN_LEVEL);
		if (i < 6)
			m->nbuffs = mod_buffs(i == 0,
					      xi_game_rd32(p + PM_SERVER_ID),
					      m->buffs, m->secs);
	}
	S.pick = mods_party_pick(&S.pick_row, &S.pick_lo, &S.pick_hi) != 0;
}

/* The game's line has a %s for the inviter. */
void invite_line(const char *fmt)
{
	char raw[160], line[160];
	const char *at = strstr(fmt, "%s");

	if (!at) {
		snprintf(raw, sizeof(raw), "%s", fmt);
	} else {
		snprintf(raw, sizeof(raw), "%.*s%s%s", (int)(at - fmt), fmt,
			 S.inviter, at + 2);
	}
	res_utf8(raw, (size_t)-1, line, sizeof(line), 0);
	snprintf(S.invite_line, sizeof(S.invite_line), "%s", line);
}

void read_invite(void)
{
	char fmt[160];

	if (S.fake_invite) {
		S.invite = true;
		snprintf(S.inviter, sizeof(S.inviter), "Aerith");
		snprintf(S.invite_line, sizeof(S.invite_line),
			 "Aerith invites you to join a party.");
		return;
	}
	S.invite = mods_party_invite(S.inviter, sizeof(S.inviter), fmt,
				     sizeof(fmt)) != 0;
	if (!S.invite)
		return;
	invite_line(fmt);
	/* no line from this build: the name alone */
	if (!S.invite_line[0])
		snprintf(S.invite_line, sizeof(S.invite_line), "%s", S.inviter);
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

void spot(Kind k, int row, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ k, row, a, b };
}

bool can_pick(int row)
{
	return !S.pick || (row >= S.pick_lo && row < S.pick_hi);
}

void bar(ImDrawList *dl, ImVec2 a, float w, float h, int pct, ImU32 col)
{
	dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h),
			  IM_COL32(255, 255, 255, 30));
	dl->AddRectFilled(
		a, ImVec2(a.x + w * SDL_clamp(pct, 0, 100) / 100.0f, a.y + h),
		col);
}

void draw_row(ImDrawList *dl, int row, ImVec2 a, ImVec2 b)
{
	const Member *m = &S.m[row];
	ImFont *bold = mod_font(1), *reg = mod_font(0);
	bool ko = m->near && m->hpp == 0, dim = !m->near || !can_pick(row);
	bool lit = S.pick && S.pick_row == row;
	bool pressed = S.held >= 0 && S.press.kind == K_ROW &&
		       S.press.row == row;
	ImU32 text = dim ? MOD_TEXT_DIM : MOD_TEXT;
	char buf[32];
	float pad = P(6), x = a.x + pad, w = b.x - a.x - 2 * pad;

	dl->AddRectFilled(a, b,
			  pressed ? MOD_KEY_BG_DOWN :
			  ko	  ? IM_COL32(40, 10, 10, 210) :
				    MOD_KEY_BG);
	if (lit)
		dl->AddRect(a, b, MOD_KEY_LIT, 0, 0, P(2));
	else if (m->index && m->index == S.target)
		dl->AddRect(a, b, MOD_KEY_MAIN, 0, 0, P(1));
	else
		dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));

	/* name, job, TP */
	dl->AddText(bold, P(13), ImVec2(x, a.y + P(4)), text, m->name);
	if (m->job > 0 && m->job < (int)(sizeof(JOBS) / sizeof(JOBS[0]))) {
		snprintf(buf, sizeof(buf), "%s%d", JOBS[m->job], m->level);
		float nx = bold->CalcTextSizeA(P(13), FLT_MAX, 0, m->name).x;
		dl->AddText(reg, P(11), ImVec2(x + nx + P(6), a.y + P(5)),
			    MOD_TEXT_DIM, buf);
	}
	snprintf(buf, sizeof(buf), "%d", m->tp);
	float tw = bold->CalcTextSizeA(P(12), FLT_MAX, 0, buf).x;
	dl->AddText(bold, P(12), ImVec2(x + w - tw, a.y + P(5)),
		    m->tp >= 1000 ? IM_COL32(255, 210, 90, 255) : MOD_TEXT_DIM,
		    buf);

	/* HP and MP */
	float by = a.y + P(20);
	if (m->near || row == 0) {
		bar(dl, ImVec2(x, by), w, P(5), m->hpp, hp_color(m->hpp));
		bar(dl, ImVec2(x, by + P(7)), w, P(3), m->mpp,
		    IM_COL32(120, 170, 255, 255));
		/* HP left of TP, on the name line */
		snprintf(buf, sizeof(buf), "%d", m->hp);
		float hw = reg->CalcTextSizeA(P(11), FLT_MAX, 0, buf).x;
		dl->AddText(reg, P(11),
			    ImVec2(x + w - tw - P(8) - hw, a.y + P(6)),
			    hp_color(m->hpp), buf);
	}

	/* buffs and debuffs */
	float ix = x, iy = by + P(12), is = P(ICON);
	int fit = (int)((w + P(2)) / (is + P(2)));
	for (int i = 0; i < m->nbuffs; ++i) {
		ImTextureID tex;

		if (i == fit - 1 && m->nbuffs > fit) {
			snprintf(buf, sizeof(buf), "+%d", m->nbuffs - i);
			dl->AddText(reg, P(10), ImVec2(ix, iy + P(1)),
				    MOD_TEXT_DIM, buf);
			break;
		}
		tex = mod_status_icon(m->buffs[i]);
		if (tex)
			dl->AddImage(ImTextureRef(tex), ImVec2(ix, iy),
				     ImVec2(ix + is, iy + is));
		if (m->secs[i] >= 0 && m->secs[i] < 60) {
			snprintf(buf, sizeof(buf), "%d", m->secs[i]);
			dl->AddText(reg, P(8),
				    ImVec2(ix + P(1), iy + is - P(8)),
				    IM_COL32(255, 255, 255, 230), buf);
		}
		ix += is + P(2);
	}
	spot(K_ROW, row, a, b);
}

void draw_cell(ImDrawList *dl, int row, ImVec2 a, ImVec2 b)
{
	const Member *m = &S.m[row];
	char abbr[4];
	bool lit = S.pick && S.pick_row == row;
	ImU32 fill = !m->near	 ? IM_COL32(255, 255, 255, 25) :
		     m->hpp == 0 ? IM_COL32(0, 0, 0, 0) :
				   hp_color(m->hpp);

	dl->AddRectFilled(a, b, MOD_KEY_BG);
	if (m->near && m->hpp > 0)
		dl->AddRectFilled(
			a, ImVec2(a.x + (b.x - a.x) * m->hpp / 100.0f, b.y),
			(fill & ~IM_COL32_A_MASK) | (90u << IM_COL32_A_SHIFT));
	dl->AddRect(a, b,
		    lit					  ? MOD_KEY_LIT :
		    m->index && m->index == S.target	  ? MOD_KEY_MAIN :
		    m->near && m->hpp > 0 && m->hpp <= 25 ? MOD_KEY_MAIN :
							    MOD_KEY_EDGE,
		    0, 0, P(lit ? 2 : 1));
	snprintf(abbr, sizeof(abbr), "%.3s", m->name);
	dl->AddText(mod_font(1), P(11), ImVec2(a.x + P(4), a.y + P(4)),
		    can_pick(row) && m->near ? MOD_TEXT : MOD_TEXT_DIM, abbr);
	spot(K_ROW, row, a, b);
}

void card_key(ImDrawList *dl, Kind k, ImVec2 a, ImVec2 b, const char *t,
	      bool main)
{
	ImFont *f = mod_font(1);
	ImVec2 ts = f->CalcTextSizeA(P(14), FLT_MAX, 0, t);
	bool down = S.held >= 0 && S.press.kind == k;

	dl->AddRectFilled(a, b,
			  down ? MOD_KEY_BG_DOWN :
			  main ? MOD_KEY_LIT :
				 MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddText(f, P(14),
		    ImVec2(a.x + (b.x - a.x - ts.x) / 2,
			   a.y + (b.y - a.y - ts.y) / 2),
		    main && !down ? MOD_TEXT_DARK : MOD_TEXT, t);
	spot(k, 0, a, b);
}

/*
 * In the middle, above the action row and clear of the rail. Over an open
 * sheet it is a prompt: the screen dims and only its keys answer.
 */
void draw_invite(ImDrawList *dl, float w, float h)
{
	ImFont *f = mod_font(0);
	float cw = P(CARD_W), pad = P(16), tw = cw - 2 * pad, y;
	ImVec2 ts = f->CalcTextSizeA(P(15), FLT_MAX, tw, S.invite_line);
	float ch = pad + P(16) + P(10) + ts.y + P(16) + P(KEY_H) + pad;
	ImVec2 a((w - cw) / 2, (S.modal ? h * 0.5f : h * 0.32f) - ch / 2);
	ImVec2 b(a.x + cw, a.y + ch);
	float kw = (tw - P(GAP) * 2) / 2;

	if (S.modal) {
		dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, h),
				  IM_COL32(0, 0, 0, 150));
		S.nspots = 0;
	}
	dl->AddRectFilled(a, b, IM_COL32(10, 12, 16, 245));
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	y = a.y + pad;
	mod_text(dl, true, P(12), ImVec2(a.x + pad, y), tw, MOD_TEXT_DIM,
		 "PARTY");
	y += P(16) + P(10);
	dl->AddText(f, P(15), ImVec2(a.x + pad, y), MOD_TEXT, S.invite_line,
		    NULL, tw);
	y += ts.y + P(16);
	card_key(dl, K_YES, ImVec2(a.x + pad, y),
		 ImVec2(a.x + pad + kw, y + P(KEY_H)), "Yes", true);
	card_key(dl, K_NO, ImVec2(b.x - pad - kw, y),
		 ImVec2(b.x - pad, y + P(KEY_H)), "No", false);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[NMEMBERS + 4];
	float right, rh, y;
	int rows[6], n = 0, nhits = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_PARTY, NULL, 0);
		return;
	}
	right = w - P(MARGIN);
	rh = P(S.pick ? ROW_H_PICK : ROW_H);

	/* party 1, you first */
	for (int i = 0; i < 6; ++i)
		if (S.m[i].active)
			rows[n++] = i;
	y = P(MARGIN);
	for (int k = 0; k < n; ++k) {
		ImVec2 a(right - P(RAIL_W), y), b(right, y + rh);

		draw_row(dl, rows[k], a, b);
		y += rh + P(GAP);
	}

	/* the alliance: one line of six cells per party */
	for (int party = 1; party < 3; ++party) {
		bool any = false;

		for (int i = party * 6; i < party * 6 + 6; ++i)
			any = any || S.m[i].active;
		if (!any)
			continue;
		for (int c = 0, i = party * 6; c < 6; ++c, ++i) {
			float x = right - P(RAIL_W) + c * P(RAIL_W / 6);

			if (S.m[i].active)
				draw_cell(dl, i, ImVec2(x, y),
					  ImVec2(x + P(RAIL_W / 6) - P(2),
						 y + P(CELL_H)));
		}
		y += P(CELL_H) + P(GAP);
	}

	if (S.pick) {
		ImVec2 a(right - P(RAIL_W), y + P(4)), b(right, y + P(36));
		ImFont *f = mod_font(1);
		const char *t = "Cancel";
		ImVec2 ts = f->CalcTextSizeA(P(13), FLT_MAX, 0, t);
		bool down = S.held >= 0 && S.press.kind == K_CANCEL;

		dl->AddRectFilled(a, b, down ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
		dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
		dl->AddText(f, P(13),
			    ImVec2(a.x + (b.x - a.x - ts.x) / 2,
				   a.y + (b.y - a.y - ts.y) / 2),
			    MOD_TEXT, t);
		spot(K_CANCEL, 0, a, b);
	}
	if (S.invite)
		draw_invite(dl, w, h);
	for (int i = 0; i < S.nspots; ++i)
		hits[nhits++] = mod_rect{ S.spots[i].a.x, S.spots[i].a.y,
					  S.spots[i].b.x - S.spots[i].a.x,
					  S.spots[i].b.y - S.spots[i].a.y };
	mods_set_hits(&MOD_PARTY, hits, nhits);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the invite card comes last. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

void tap(const Spot *s)
{
	if (s->kind == K_YES || s->kind == K_NO) {
		if (S.fake_invite)
			S.fake_invite = false;
		else
			mods_party_invite_answer(s->kind == K_YES);
		S.invite = false;
		return;
	}
	if (s->kind == K_CANCEL) {
		mods_party_pick_cancel();
		return;
	}
	if (S.pick) {
		mods_party_pick_row(s->row);
		return;
	}
	if (S.m[s->row].near)
		mods_target_member(S.m[s->row].index, s->row);
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id;
		S.press = s ? *s : Spot{};
		return;
	}
	if (id != S.held || phase == MOD_MOVE)
		return;
	Spot p = S.press;
	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->row == p.row)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	const char *v = getenv("XI_MODS_FAKE_INVITE");

	if (!on)
		S.held = -1;
	S.fake_invite = on && v && v[0] && strcmp(v, "0") != 0;
}

void frame(void)
{
	if (!xi_game_char()) {
		S.invite = false;
	} else {
		read_party();
		read_invite();
	}
	S.modal = S.invite && !mods_sheet_held(NULL);
	mods_modal(&MOD_PARTY, S.modal);
}

} // namespace

extern "C" const struct mod MOD_PARTY = {
	"party",
	"Party",
	"A touch party list with buffs and debuffs. Turns off the game's party and alliance lists.",
	1u << MOD_BLOCK_PARTY_LIST,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
