/*
 * Party: the game's Party menu as a screen. See partypage.hpp.
 *
 * The game opens one of four windows by your place in the party (prty1
 * solo, prty2 member, prty3 leader, prty7 leader in another's alliance).
 * This shows that window's rows in its order, with its help lines. Each
 * row does what the game's row does, through the same calls: the player
 * flags, packet 0x77 for leader and quartermaster, 0x71 to remove, 0x6f
 * to leave, 0x70 to disband. Languages and Alarm Type set the same Config
 * values the game's small windows set.
 *
 * Member List, View Request and Level Sync open the game's own windows:
 * they wait on the server's list. Find Member invites your target when it
 * is another player, else opens Search for those seeking a party, as the
 * game's row does. The game does not ask before Disband, Rmv. Member or
 * Dissolve; this screen does, in its own words.
 *
 * XI_MODS_FAKE_PARTY=solo, member, leader or allied shows that state with
 * six sample members, for testing alone. Its rows change only the sample;
 * nothing is sent.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "partypage.hpp"
#include "../svc/chat.h"
#include "../svc/game.h"
#include "menulist.hpp"
#include "mods.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

/* partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PM_NAME = 0x06,
	PM_SERVER_ID = 0x18,
	PM_TARGET_INDEX = 0x1c,
	PM_HPP = 0x30,
	PM_MPP = 0x31,
	PM_ZONE = 0x32,
	PM_MAIN_JOB = 0x6d,
	PM_MAIN_LEVEL = 0x6e,
	PM_SUB_JOB = 0x6f,
	PM_SUB_LEVEL = 0x70,
	PM_ACTIVE = 0x7a,
};

const char *const JOBS[] = { "",    "WAR", "MNK", "WHM", "BLM", "RDM",
			     "THF", "PLD", "DRK", "BST", "BRD", "RNG",
			     "SAM", "NIN", "DRG", "SMN", "BLU", "COR",
			     "PUP", "DNC", "SCH", "GEO", "RUN" };

enum Cmd {
	C_SEEK,
	C_FIND,
	C_REQ,
	C_VIEW,
	C_AUTO,
	C_LANG,
	C_ALARM,
	C_LIST,
	C_REAR,
	C_FOCUS,
	C_DIST, /* the leader's: sets it */
	C_DISTC, /* checks it */
	C_LEAVE,
	C_LEAD,
	C_RMV,
	C_DISB,
	C_ALLY,
	C_DISS,
	C_SYNC,
};

/* A row: its label, what it does, and its help line (table 0xe). */
struct Row {
	const char *label;
	int cmd, help;
};

/* The windows' rows, top to bottom (ROM/119/51.DAT). */
const Row SOLO[] = {
	{ "Seek Party", C_SEEK, 384 },	{ "Find Member", C_FIND, 385 },
	{ "Request", C_REQ, 951 },	{ "View Request", C_VIEW, 953 },
	{ "Autogroup", C_AUTO, 386 },	{ "Languages", C_LANG, 387 },
	{ "Alarm Type", C_ALARM, 958 },
};
const Row MEMBER[] = {
	{ "Member List", C_LIST, 388 },	 { "Request", C_REQ, 951 },
	{ "View Request", C_VIEW, 953 }, { "Rearrange", C_REAR, 838 },
	{ "Focus", C_FOCUS, 950 },	 { "Distribution", C_DISTC, 389 },
	{ "Disband", C_LEAVE, 390 },
};
const Row LEADER[] = {
	{ "Find Member", C_FIND, 391 },	 { "Member List", C_LIST, 388 },
	{ "Request", C_REQ, 951 },	 { "View Request", C_VIEW, 953 },
	{ "Distribution", C_DIST, 392 }, { "Chg. Leader", C_LEAD, 393 },
	{ "Rearrange", C_REAR, 838 },	 { "Focus", C_FOCUS, 950 },
	{ "Rmv. Member", C_RMV, 394 },	 { "Disband", C_DISB, 395 },
	{ "Alliance", C_ALLY, 97 },	 { "Level Sync", C_SYNC, 673 },
};
const Row ALLIED[] = {
	{ "Find Member", C_FIND, 391 },	  { "Member List", C_LIST, 388 },
	{ "Request", C_REQ, 951 },	  { "View Request", C_VIEW, 953 },
	{ "Distribution", C_DISTC, 401 }, { "Chg. Leader", C_LEAD, 393 },
	{ "Rearrange", C_REAR, 838 },	  { "Focus", C_FOCUS, 950 },
	{ "Rmv. Member", C_RMV, 394 },	  { "Disband", C_DISB, 395 },
	{ "Dissolve", C_DISS, 396 },	  { "Level Sync", C_SYNC, 673 },
};

struct Menu {
	const Row *rows;
	int n;
};
const Menu MENUS[] = {
	{ SOLO, (int)SDL_arraysize(SOLO) },
	{ MEMBER, (int)SDL_arraysize(MEMBER) },
	{ LEADER, (int)SDL_arraysize(LEADER) },
	{ ALLIED, (int)SDL_arraysize(ALLIED) },
};

/* The small windows' rows: prty5us, alarm, prty8 and prty4. */
const char *const LANGS[] = { "English", "French", "German", "Japanese",
			      "Other" };
const int LANG_HELP[] = { 398, 399, 653, 397, 654 };
const char *const ALARMS[] = { "Off", "1", "2", "3", "4", "5", "6", "7" };
const char *const DISTS[] = { "Lottery", "Quartermaster" };
const int DIST_HELP[] = { 403, 404 };

/* The game's other help lines for a row's second state. */
enum {
	HELP_PLAY_SOLO = 400,
	HELP_REQUEST_OFF = 952,
	HELP_SYNC_OFF = 675,
	HELP_ALARM = 959,
};

/* Language and Alarm Type in Config */
enum { CFG_LANGS = 0x98, CFG_ALARM = 0xc7 };

enum { NMEM = 6, NHELP = 48 };

/* points */
const float PAD = 10, MEM_H = 44, KEY_H = 44, GAP = 6, FOOT_H = 56, OPT_H = 44,
	    BAR_H = 4;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    LIT = IM_COL32(38, 38, 38, 255), GOLD = IM_COL32(224, 192, 96, 255),
	    HP_INK = IM_COL32(129, 178, 154, 255),
	    MP_INK = IM_COL32(143, 180, 255, 255),
	    BAR_BG = IM_COL32(42, 42, 42, 255);

/* Body spot ids: kind * 1000 + a number. */
enum { B_MEM = 1, B_OPT, B_KEY };

enum Act {
	A_NONE,
	A_FLAG,
	A_FIND,
	A_GAME,
	A_FOCUS,
	A_UP,
	A_DOWN,
	A_LEAD,
	A_RMV,
	A_DISB,
	A_LEAVE,
	A_DISS,
	A_FORM,
	A_BREAK,
	A_NO,
	A_YES,
};

struct Key {
	const char *label;
	int act;
	bool lit, off;
};

struct Mem {
	char name[18];
	uint32_t id;
	int hpp, mpp, mj, ml, sj, sl, zone, flags;
};

/* A question before a row runs. */
struct Ask {
	int act = A_NONE; /* what yes does */
	char q[200];
};

struct Fake {
	bool on;
	int menu, leader, qm, langs, alarm;
	bool flag[12];
	Mem m[NMEM];
	int n;
};

struct St {
	struct mod_party party;
	int menu = MOD_PARTY_SOLO;
	int row = 0, pick = 0;
	Mem m[NMEM];
	int n = 0, zone = 0;
	bool seek, autogroup, request, synced;
	int langs = 0, alarm = 0, qm = -1;
	bool locked; /* Distribution can only be checked */
	Ask ask;
	int game = MOD_PW_MEMBERS;
	Fake fake;
	MenuList list;
	const char *side[16];
	const char *side_tags[16];
	char crumb[96];
	struct {
		int id;
		char text[200];
	} help[NHELP];
	int nhelp = 0;
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

/* A help line from table 0xe, read once. */
const char *help(int id)
{
	char raw[200];

	for (int i = 0; i < S.nhelp; ++i)
		if (S.help[i].id == id)
			return S.help[i].text;
	if (S.nhelp >= NHELP)
		return "";
	S.help[S.nhelp].id = id;
	S.help[S.nhelp].text[0] = 0;
	if (mods_game_string(0xe, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, S.help[S.nhelp].text,
			 sizeof(S.help[0].text), 0);
	return S.help[S.nhelp++].text;
}

void game_text(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw[0])
		res_utf8(raw, (size_t)-1, out, n, 0);
}

const Menu *menu(void)
{
	return &MENUS[S.menu];
}

int cmd(void)
{
	return menu()->rows[S.row].cmd;
}

/* --- XI_MODS_FAKE_PARTY ---------------------------------------------------- */

void fake_init(void)
{
	static const char *const NAMES[NMEM] = { "Aldwyn", "Corvina", "Hjalmar",
						 "Ysolde", "Tamsin",  "Oskar" };
	static const int JOB[NMEM][4] = {
		{ 4, 99, 5, 49 },   { 3, 99, 20, 49 }, { 7, 99, 1, 49 },
		{ 17, 99, 13, 49 }, { 10, 99, 3, 49 }, { 12, 99, 1, 49 }
	};
	static const int HP[NMEM][2] = { { 100, 93 }, { 100, 71 }, { 88, 40 },
					 { 64, 55 },  { 100, 82 }, { 92, 0 } };
	const char *v = getenv("XI_MODS_FAKE_PARTY");
	Fake *f = &S.fake;

	f->on = v && v[0] && strcmp(v, "0") != 0;
	if (!f->on)
		return;
	f->menu = !strcmp(v, "solo")   ? MOD_PARTY_SOLO :
		  !strcmp(v, "member") ? MOD_PARTY_MEMBER :
		  !strcmp(v, "allied") ? MOD_PARTY_ALLIED :
					 MOD_PARTY_LEADER;
	f->n = f->menu == MOD_PARTY_SOLO ? 1 : NMEM;
	f->leader = f->menu == MOD_PARTY_MEMBER ? 1 : 0;
	f->qm = -1;
	f->langs = 1 << 1;
	for (int i = 0; i < NMEM; ++i) {
		Mem *m = &f->m[i];

		snprintf(m->name, sizeof(m->name), "%s", NAMES[i]);
		m->id = 0x1000 + (uint32_t)i;
		m->mj = JOB[i][0];
		m->ml = JOB[i][1];
		m->sj = JOB[i][2];
		m->sl = JOB[i][3];
		m->hpp = HP[i][0];
		m->mpp = HP[i][1];
		/* one member away, for the zone column */
		m->zone = i == 4 ? 243 : 0;
	}
}

bool fake(void)
{
	return S.fake.on;
}

void fake_note(const char *what, const char *name)
{
	fprintf(stderr, "[party] fake: %s%s%s\n", what, name ? " " : "",
		name ? name : "");
}

/* --- reading ------------------------------------------------------------- */

void read_members(void)
{
	S.n = 0;
	for (uint32_t i = 0; i < NMEM; ++i) {
		uint32_t p = xi_game_party_member(i);
		Mem *m = &S.m[S.n];

		if (!p || !xi_game_rd8(p + PM_ACTIVE))
			continue;
		memset(m, 0, sizeof(*m));
		xi_game_rd(p + PM_NAME, m->name, 17);
		m->name[17] = 0;
		if (!m->name[0])
			continue;
		m->id = xi_game_rd32(p + PM_SERVER_ID);
		m->hpp = xi_game_rd8(p + PM_HPP);
		m->mpp = xi_game_rd8(p + PM_MPP);
		m->zone = xi_game_rd16(p + PM_ZONE);
		m->mj = xi_game_rd8(p + PM_MAIN_JOB);
		m->ml = xi_game_rd8(p + PM_MAIN_LEVEL);
		m->sj = xi_game_rd8(p + PM_SUB_JOB);
		m->sl = xi_game_rd8(p + PM_SUB_LEVEL);
		m->flags = S.menu == MOD_PARTY_SOLO ?
				   0 :
				   mods_party_member_flags(m->name);
		++S.n;
	}
	S.zone = S.n ? S.m[0].zone : 0;
}

void read_now(void)
{
	int menu_was = S.menu;

	if (fake()) {
		Fake *f = &S.fake;

		S.menu = f->menu;
		S.n = f->n;
		memcpy(S.m, f->m, sizeof(S.m));
		for (int i = 0; i < S.n; ++i)
			S.m[i].flags = i == f->qm ? MOD_PM_QUARTERMASTER : 0;
		S.zone = 0;
		S.party.leader = S.n > 1 ? S.m[f->leader].id : 0;
		S.seek = f->flag[MOD_FLAG_SEEK];
		S.autogroup = f->flag[MOD_FLAG_AUTO];
		S.request = f->flag[MOD_FLAG_REQUEST];
		S.langs = f->langs;
		S.alarm = f->alarm;
		S.locked = false;
	} else {
		mods_party_menu(&S.party);
		S.menu = S.party.menu;
		read_members();
		S.seek = mods_party_flag(MOD_FLAG_SEEK) > 0;
		S.autogroup = mods_party_flag(MOD_FLAG_AUTO) > 0;
		S.request = mods_party_flag(MOD_FLAG_REQUEST) > 0;
		S.langs = SDL_max(mods_config_get(CFG_LANGS), 0);
		S.alarm = SDL_clamp(mods_config_get(CFG_ALARM), 0, 7);
		S.locked = mods_party_dist_locked() != 0;
	}
	if (S.menu < 0 || S.menu >= (int)SDL_arraysize(MENUS))
		S.menu = MOD_PARTY_SOLO;
	/* a new window: its first row, as the game's opens */
	if (S.menu != menu_was) {
		S.row = 0;
		S.ask.act = A_NONE;
	}
	S.row = SDL_clamp(S.row, 0, menu()->n - 1);
	S.qm = -1;
	S.synced = false;
	for (int i = 0; i < S.n; ++i) {
		if (S.m[i].flags > 0 && S.m[i].flags & MOD_PM_QUARTERMASTER)
			S.qm = i;
		if (S.m[i].flags > 0 && S.m[i].flags & MOD_PM_SYNCED)
			S.synced = true;
	}
	if (S.pick >= S.n)
		S.pick = S.n > 1 ? 1 : 0;
}

bool is_leader(int i)
{
	return S.party.leader && S.m[i].id == S.party.leader;
}

/* The row's help line: some rows have a second one for their other state. */
int row_help(void)
{
	const Row *r = &menu()->rows[S.row];

	if (r->cmd == C_SEEK && S.seek)
		return HELP_PLAY_SOLO;
	if (r->cmd == C_REQ && S.request)
		return HELP_REQUEST_OFF;
	if (r->cmd == C_SYNC && S.synced)
		return HELP_SYNC_OFF;
	return r->help;
}

/* --- what the rows do ---------------------------------------------------- */

bool shows_members(int c)
{
	return c != C_LANG && c != C_ALARM;
}

/* The keys under the row: the row's own, or a question's No and Yes. */
int keys(Key *out)
{
	int c = cmd(), n = 0;
	bool self = S.pick == 0, one = S.n < 2;

	if (S.ask.act != A_NONE) {
		out[n++] = Key{ "No", A_NO, false, false };
		out[n++] = Key{ "Yes", A_YES, true, false };
		return n;
	}
	switch (c) {
	case C_SEEK:
		out[n++] = Key{ S.seek ? "On" : "Off", A_FLAG, S.seek, false };
		break;
	case C_AUTO:
		out[n++] = Key{ S.autogroup ? "On" : "Off", A_FLAG, S.autogroup,
				false };
		break;
	case C_REQ:
		out[n++] = Key{ S.request ? "On" : "Off", A_FLAG, S.request,
				false };
		break;
	case C_FIND:
		out[n++] =
			Key{ menu()->rows[S.row].label, A_FIND, true, false };
		break;
	case C_VIEW:
	case C_LIST:
	case C_SYNC:
		out[n++] =
			Key{ menu()->rows[S.row].label, A_GAME, true, false };
		break;
	case C_FOCUS:
		out[n++] = Key{ "Focus", A_FOCUS, true, one };
		break;
	case C_REAR:
		out[n++] = Key{ "Up", A_UP, false, S.pick < 2 };
		out[n++] =
			Key{ "Down", A_DOWN, false, self || S.pick >= S.n - 1 };
		break;
	case C_LEAD:
		out[n++] = Key{ "Chg. Leader", A_LEAD, true,
				self || one || is_leader(S.pick) };
		break;
	case C_RMV:
		out[n++] = Key{ "Rmv. Member", A_RMV, true, self || one };
		break;
	case C_DISB:
		out[n++] = Key{ "Disband", A_DISB, true, false };
		break;
	case C_LEAVE:
		out[n++] = Key{ "Disband", A_LEAVE, true, false };
		break;
	case C_DISS:
		out[n++] = Key{ "Dissolve", A_DISS, true, false };
		break;
	case C_ALLY:
		out[n++] = Key{ "Form", A_FORM, true, false };
		out[n++] = Key{ "Dissolve", A_BREAK, false,
				!fake() && !S.party.alliance };
		break;
	default:
		break;
	}
	return n;
}

/* The small window a row opens, in place: its choices. */
int opts(const char *const **labels, bool *lit, bool *tappable)
{
	int c = cmd();

	*tappable = true;
	if (c == C_LANG) {
		*labels = LANGS;
		for (int i = 0; i < 5; ++i) {
			int bit = fake() ? i : mods_party_language_bit(i);

			lit[i] = bit >= 0 && (S.langs >> bit & 1);
		}
		return 5;
	}
	if (c == C_ALARM) {
		*labels = ALARMS;
		for (int i = 0; i < 8; ++i)
			lit[i] = S.alarm == i;
		return 8;
	}
	if (c == C_DIST || c == C_DISTC) {
		*labels = DISTS;
		lit[0] = S.qm < 0;
		lit[1] = S.qm >= 0;
		*tappable = c == C_DIST && !S.locked;
		return 2;
	}
	return 0;
}

void ask(int act, const char *q)
{
	S.ask.act = act;
	snprintf(S.ask.q, sizeof(S.ask.q), "%s", q);
}

void set_flag(int k, bool on)
{
	if (fake()) {
		S.fake.flag[k] = on;
		return;
	}
	mods_party_set_flag(k, on);
}

void toggle(void)
{
	char raw[200];

	switch (cmd()) {
	case C_SEEK:
		set_flag(MOD_FLAG_SEEK, !S.seek);
		break;
	case C_AUTO:
		set_flag(MOD_FLAG_AUTO, !S.autogroup);
		break;
	case C_REQ:
		/* the game asks to clear the request history first */
		if (!S.request && !fake() && mods_party_requests() > 0 &&
		    mods_game_string(9, 0x140, raw, sizeof(raw))) {
			game_text(raw, S.ask.q, sizeof(S.ask.q));
			S.ask.act = A_FLAG;
			break;
		}
		set_flag(MOD_FLAG_REQUEST, !S.request);
		break;
	default:
		break;
	}
}

void move(int to)
{
	Mem t;

	if (to < 1 || to >= S.n || S.pick < 1)
		return;
	if (fake()) {
		t = S.fake.m[S.pick];
		S.fake.m[S.pick] = S.fake.m[to];
		S.fake.m[to] = t;
		if (S.fake.leader == S.pick || S.fake.leader == to)
			S.fake.leader = S.fake.leader == to ? S.pick : to;
	} else if (!mods_party_move(S.m[S.pick].id, S.m[to].id)) {
		return;
	}
	S.pick = to;
}

/* What Yes does, or a row's key that needs no question. */
int run(int act)
{
	const char *name = S.m[S.pick].name;
	char line[48];

	switch (act) {
	case A_FLAG:
		if (S.ask.act == A_FLAG) {
			mods_party_requests_clear();
			set_flag(MOD_FLAG_REQUEST, true);
		} else {
			toggle();
		}
		return PARTY_STAY;
	case A_LEAD:
		if (fake())
			S.fake.leader = S.pick;
		else
			mods_party_cmd(name, MOD_PC_LEADER);
		return PARTY_STAY;
	case A_RMV:
		if (fake())
			fake_note("remove", name);
		else
			mods_party_kick(name);
		return PARTY_STAY;
	case A_DISB:
		if (fake())
			fake_note("disband", NULL);
		else
			mods_party_breakup(0);
		return PARTY_STAY;
	case A_LEAVE:
		if (fake())
			fake_note("leave", NULL);
		else
			mods_party_leave(0);
		return PARTY_STAY;
	case A_DISS:
		if (fake())
			fake_note("leave the alliance", NULL);
		else
			mods_party_leave(1);
		return PARTY_STAY;
	case A_BREAK:
		if (fake())
			fake_note("dissolve the alliance", NULL);
		else
			mods_party_breakup(1);
		return PARTY_STAY;
	case A_FOCUS:
		/* the row's own line, by the member's place in the list */
		snprintf(line, sizeof(line), "/focustarget <p%d>", S.pick);
		if (fake())
			fake_note(line, NULL);
		else
			xi_chat_queue_game(0, line);
		return PARTY_STAY;
	default:
		return PARTY_STAY;
	}
}

/* A target that is another player is invited; anything else searches. */
bool target_player(void)
{
	uint32_t t = xi_game_target();
	uint32_t i = t ? xi_game_rd32(t) : 0;
	int32_t me = xi_game_player_index();

	/* players' target indexes start at 0x400 */
	return i >= 0x400 && i < 0x700 && (int32_t)i != me && xi_game_entity(i);
}

int tap_key(int k)
{
	Key ks[4];
	int n = keys(ks), a;
	char q[200];

	if (k < 0 || k >= n || ks[k].off)
		return PARTY_STAY;
	a = ks[k].act;
	switch (a) {
	case A_NO:
		S.ask.act = A_NONE;
		return PARTY_STAY;
	case A_YES:
		a = run(S.ask.act);
		S.ask.act = A_NONE;
		return a;
	case A_FLAG:
		toggle();
		return PARTY_STAY;
	case A_FIND:
		if (!fake() && target_player()) {
			mods_party_invite_target();
			return PARTY_STAY;
		}
		return PARTY_SEARCH;
	case A_GAME:
		if (fake()) {
			fake_note(menu()->rows[S.row].label, NULL);
			return PARTY_STAY;
		}
		S.game = cmd() == C_LIST ? MOD_PW_MEMBERS :
			 cmd() == C_VIEW ? MOD_PW_REQUESTS :
					   MOD_PW_LEVEL_SYNC;
		return PARTY_GAME;
	case A_UP:
		move(S.pick - 1);
		return PARTY_STAY;
	case A_DOWN:
		move(S.pick + 1);
		return PARTY_STAY;
	case A_FORM:
		if (fake())
			fake_note("form an alliance", NULL);
		else
			mods_alliance_form();
		return PARTY_STAY;
	case A_RMV:
		snprintf(q, sizeof(q), "Remove %s from the party?",
			 S.m[S.pick].name);
		ask(a, q);
		return PARTY_STAY;
	case A_DISB:
		ask(a, "Disband the party?");
		return PARTY_STAY;
	case A_LEAVE:
		ask(a, "Leave the party?");
		return PARTY_STAY;
	case A_DISS:
	case A_BREAK:
		ask(a, "Dissolve the alliance?");
		return PARTY_STAY;
	default:
		return run(a);
	}
}

void tap_opt(int i)
{
	const char *const *labels;
	bool lit[8], tappable;
	int n = opts(&labels, lit, &tappable), bit;

	if (i < 0 || i >= n || !tappable)
		return;
	switch (cmd()) {
	case C_LANG:
		bit = fake() ? i : mods_party_language_bit(i);
		if (bit < 0)
			return;
		if (fake())
			S.fake.langs ^= 1 << bit;
		else
			mods_party_set_languages(S.langs ^ 1 << bit);
		break;
	case C_ALARM:
		if (fake())
			S.fake.alarm = i;
		else
			mods_party_set_alarm(i);
		break;
	case C_DIST:
		/* Quartermaster goes to the member picked in the list */
		if (fake())
			S.fake.qm = i ? S.pick : -1;
		else if (i)
			mods_party_cmd(S.m[S.pick].name, MOD_PC_QUARTERMASTER);
		else
			mods_party_lottery();
		break;
	default:
		break;
	}
}

/* --- drawing ------------------------------------------------------------- */

float top_bar(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y = a.y + P(8), w = b.x - a.x - 2 * P(PAD), h;
	const char *t = help(row_help());

	mod_text(dl, true, P(15), ImVec2(a.x + P(PAD), y), w, WHITE,
		 menu()->rows[S.row].label);
	y += text_h(15) + P(4);
	dl->AddText(mod_font(0), P(12), ImVec2(a.x + P(PAD), y), DIM, t, NULL,
		    w);
	h = mod_font(0)->CalcTextSizeA(P(12), FLT_MAX, w, t).y;
	y += h + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

float opt_row(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const char *const *labels;
	bool lit[8], tappable;
	int n = opts(&labels, lit, &tappable);
	float x = a.x + P(PAD), y = a.y + P(PAD), w;

	if (!n)
		return a.y;
	w = cmd() == C_ALARM ? P(52) : P(120);
	for (int i = 0; i < n; ++i) {
		if (x + w > b.x - P(PAD)) {
			x = a.x + P(PAD);
			y += P(OPT_H) + P(GAP);
		}
		menu_list_body_key(&S.list, dl, B_OPT * 1000 + i, -1,
				   ImVec2(x, y), ImVec2(x + w, y + P(OPT_H)),
				   labels[i], lit[i], !tappable && !lit[i]);
		x += w + P(GAP);
	}
	y += P(OPT_H) + P(PAD);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), ROW_LINE, P(1));
	return y;
}

void bar(ImDrawList *dl, ImVec2 a, float w, int pct, ImU32 col)
{
	dl->AddRectFilled(a, ImVec2(a.x + w, a.y + P(BAR_H)), BAR_BG);
	dl->AddRectFilled(a,
			  ImVec2(a.x + w * (float)SDL_clamp(pct, 0, 100) / 100,
				 a.y + P(BAR_H)),
			  col);
}

void member(ImDrawList *dl, int i, ImVec2 a, ImVec2 b)
{
	const Mem *m = &S.m[i];
	bool lit = i == S.pick;
	float x = a.x + P(PAD), cy = (a.y + b.y) / 2, mw = P(70);
	float zw = P(96), nw = b.x - x - 2 * mw - zw - P(36) - 3 * P(8);
	char job[24], v[16];
	const ResZone *z;

	if (lit || menu_list_body_pressed(&S.list, B_MEM * 1000 + i, -1))
		dl->AddRectFilled(a, b, lit ? LIT : MOD_KEY_BG_DOWN);
	if (lit)
		dl->AddLine(ImVec2(a.x + P(1), a.y), ImVec2(a.x + P(1), b.y),
			    WHITE, P(2));
	dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y), ROW_LINE, P(1));
	if (is_leader(i)) {
		float r = P(4);

		dl->AddQuadFilled(ImVec2(x + r, cy - r), ImVec2(x + 2 * r, cy),
				  ImVec2(x + r, cy + r), ImVec2(x, cy), GOLD);
	}
	x += P(16);
	job[0] = 0;
	if (m->mj > 0 && m->mj < (int)SDL_arraysize(JOBS))
		snprintf(job, sizeof(job), "%s%d", JOBS[m->mj], m->ml);
	if (m->sj > 0 && m->sj < (int)SDL_arraysize(JOBS))
		snprintf(job + strlen(job), sizeof(job) - strlen(job),
			 " / %s%d", JOBS[m->sj], m->sl);
	mod_text(dl, true, P(13), ImVec2(x, a.y + P(5)), nw, WHITE, m->name);
	mod_text(dl, false, P(11), ImVec2(x, a.y + P(5) + text_h(13) + P(2)),
		 nw, DIM, job);
	x += nw + P(8);
	snprintf(v, sizeof(v), "HP %d%%", m->hpp);
	mod_text(dl, false, P(11), ImVec2(x, cy - text_h(11) - P(2)), mw, INK,
		 v);
	bar(dl, ImVec2(x, cy + P(3)), mw, m->hpp, HP_INK);
	x += mw + P(8);
	snprintf(v, sizeof(v), "MP %d%%", m->mpp);
	mod_text(dl, false, P(11), ImVec2(x, cy - text_h(11) - P(2)), mw, INK,
		 v);
	bar(dl, ImVec2(x, cy + P(3)), mw, m->mpp, MP_INK);
	x += mw + P(8);
	/* the zone, for a member somewhere else */
	z = m->zone && m->zone != S.zone ? res_zone((uint32_t)m->zone) : NULL;
	if (z && z->name[lang()])
		mod_text(dl, false, P(11), ImVec2(x, cy - text_h(11) / 2), zw,
			 DIM, z->name[lang()]);
}

void members(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
					   (float)S.n * P(MEM_H), false);

	dl->PushClipRect(a, b, true);
	for (int i = 0; i < S.n; ++i) {
		ImVec2 ra(a.x, a.y + (float)i * P(MEM_H) - scroll);
		ImVec2 rb(b.x, ra.y + P(MEM_H));

		if (rb.y < a.y || ra.y > b.y)
			continue;
		member(dl, i, ra, rb);
		menu_list_body_spot(&S.list, B_MEM * 1000 + i, -1, ra, rb,
				    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* The picked member's name or the question, then the keys. */
void footer(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	Key ks[4];
	int n = keys(ks), c = cmd();
	float x = b.x - P(PAD), y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	const char *t = "";

	dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, a.y), LINE, P(1));
	for (int i = n - 1; i >= 0; --i) {
		float w = SDL_max(P(88),
				  mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0,
							     ks[i].label)
						  .x +
					  P(28));

		menu_list_body_key(&S.list, dl, B_KEY * 1000 + i, -1,
				   ImVec2(x - w, y), ImVec2(x, y + P(KEY_H)),
				   ks[i].label, ks[i].lit, ks[i].off);
		x -= w + P(GAP);
	}
	if (S.ask.act != A_NONE)
		t = S.ask.q;
	else if (c == C_DIST && S.qm < 0 && !S.locked)
		t = S.n ? S.m[S.pick].name : "";
	else if (c == C_LEAD || c == C_RMV || c == C_FOCUS || c == C_REAR)
		t = S.n ? S.m[S.pick].name : "";
	else if ((c == C_DIST || c == C_DISTC) && S.qm >= 0)
		t = S.m[S.qm].name;
	dl->AddText(mod_font(0), P(12),
		    ImVec2(a.x + P(PAD), a.y + (P(FOOT_H) - text_h(12)) / 2),
		    INK, t, NULL, x - a.x - 2 * P(PAD));
}

} // namespace

bool party_ready(void)
{
	struct mod_party p;

	return fake() || (xi_game_char() && mods_party_menu(&p));
}

void party_open(void)
{
	static bool first = true;

	if (first) {
		fake_init();
		first = false;
	}
	S.row = 0;
	S.pick = 0;
	S.ask.act = A_NONE;
	menu_list_reset(&S.list);
	party_frame();
	S.pick = S.n > 1 ? 1 : 0;
}

void party_close(void)
{
	S.ask.act = A_NONE;
	menu_list_reset(&S.list);
}

void party_frame(void)
{
	read_now();
}

void party_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	const Menu *mn = menu();
	MenuListView v;
	float y;

	for (int i = 0; i < mn->n; ++i) {
		int c = mn->rows[i].cmd;
		bool on = (c == C_SEEK && S.seek) ||
			  (c == C_AUTO && S.autogroup) ||
			  (c == C_REQ && S.request);

		S.side[i] = mn->rows[i].label;
		S.side_tags[i] = on ? "On" : "";
	}
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Party / %s",
		 mn->rows[S.row].label);
	v.crumb = S.crumb;
	v.title = "Party";
	v.side_title = "Party";
	v.side = S.side;
	v.nside = mn->n;
	v.side_lit = S.row;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	y = top_bar(dl, a, b);
	y = opt_row(dl, ImVec2(a.x, y), b);
	if (shows_members(cmd()))
		members(dl, ImVec2(a.x, y), ImVec2(b.x, b.y - P(FOOT_H)));
	footer(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

int party_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i), r;

	switch (t) {
	case MENU_TAP_BACK:
		return party_escape() ? PARTY_STAY : PARTY_BACK;
	case MENU_TAP_CLOSE:
		return PARTY_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < menu()->n && i != S.row) {
			S.row = i;
			S.ask.act = A_NONE;
			menu_list_rows_top(&S.list);
		}
		return PARTY_STAY;
	case MENU_TAP_BODY:
		r = PARTY_STAY;
		if (i / 1000 == B_MEM && i % 1000 < S.n) {
			S.pick = i % 1000;
			S.ask.act = A_NONE;
		} else if (i / 1000 == B_OPT) {
			tap_opt(i % 1000);
		} else if (i / 1000 == B_KEY) {
			r = tap_key(i % 1000);
		}
		party_frame();
		return r;
	default:
		return PARTY_STAY;
	}
}

bool party_escape(void)
{
	if (S.ask.act == A_NONE)
		return false;
	S.ask.act = A_NONE;
	return true;
}

int party_game(void)
{
	return S.game;
}
