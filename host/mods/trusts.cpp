/*
 * Trusts: sets of up to five trusts, called with one tap.
 *
 *  - A Trust key above the macro launchers opens a sheet over the right of
 *    the screen. Close, or a swipe right, closes it. The sets are on its left, the selected set's five slots at
 *    the top, and below them the trusts you know, filtered by role.
 *  - Tap a trust to add it to the set, or a slot to take it out. Call set
 *    casts them one after another with /ma, as the game's own Trust list
 *    does, and shows each slot's state as it goes. Release frees one
 *    trust (/refa <pN>) or all (/refa all).
 *  - Sets are kept by spell id in <data>/mod_trusts.cfg.
 *
 * Opening the game's Trust list (Magic > Trust, or Trust in the command
 * menu) opens the sheet instead (blocks.c). Arranging the list stays the
 * game's. Roles are the rows of the game's trust icons (icon_hq 1000-1062,
 * nine colours to a row).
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
#include "../svc/xi.h"

namespace
{

/* partymember_t (host/addons/game_fields.inc) */
enum : uint32_t {
	PM_NAME = 0x06,
	PM_SERVER_ID = 0x18,
	PM_TARGET_INDEX = 0x1c,
	PM_ACTIVE = 0x7a,
};

enum {
	FIRST_TRUST = 896,
	LAST_TRUST = 1023,
	MAX_TRUSTS = LAST_TRUST - FIRST_TRUST + 1,
	SPELL_TRUST = 8,
	ICON_FIRST = 1000,
	ICONS_PER_ROLE = 9,
	NROLES = 7,
	SET_MAX = 5,
	MAX_SETS = 24,
	MAX_SPOTS = 128,
};

const char *const ROLES[NROLES] = { "Tank",   "Melee",	 "Ranged", "Caster",
				    "Healer", "Support", "Special" };
const ImU32 ROLE_COL[NROLES] = {
	IM_COL32(120, 170, 255, 255), IM_COL32(240, 120, 100, 255),
	IM_COL32(240, 200, 90, 255),  IM_COL32(190, 130, 255, 255),
	IM_COL32(120, 220, 130, 255), IM_COL32(110, 210, 220, 255),
	IM_COL32(240, 150, 210, 255),
};

/* seconds; Mio tunes these in game */
const double START_WAIT = 3, LAND_WAIT = 8, SETTLE = 3;

/* points */
const float MARGIN = 8, KEY = 44, HEAD_H = 32, SETS_W = 132, SET_H = 40,
	    CARD_H = 78, BAR_H = 36, CHIP_H = 28, TILE_H = 34, TILE_W = 150,
	    GAP = 4, DRAG = 8, SWIPE = 60;

struct Trust {
	uint16_t spell, order;
	int role; /* -1 none */
	const char *raw[2]; /* res's names: English, Japanese */
	char name[48]; /* UTF-8, for the screen */
	bool known;
	int recast; /* seconds */
	uint32_t sid; /* its server id when we saw it join, 0 unknown */
};

struct Set {
	char name[24];
	uint16_t ids[SET_MAX];
	int n;
};

/* A trust of ours in the party. */
struct Ours {
	int row;
	uint32_t sid;
	char name[19];
};

enum Slot {
	SL_IDLE,
	SL_QUEUED,
	SL_SENT,
	SL_CASTING,
	SL_LANDING,
	SL_CALLED,
	SL_FAILED
};

struct Run {
	bool on;
	int set, cur;
	Slot st[SET_MAX];
	char why[SET_MAX][96];
	float done;
	double t0, t1, settle;
	bool retried;
	uint32_t seen[6]; /* our trusts' server ids at the last send */
	int nseen;
	char last[96]; /* the last game message since the send */
};

enum Kind {
	K_NONE,
	K_SHEET,
	K_KEY,
	K_CLOSE,
	K_ARRANGE,
	K_SET,
	K_NEW_SET,
	K_SLOT,
	K_RELEASE,
	K_CALL,
	K_STOP,
	K_RELEASE_ALL,
	K_DELETE,
	K_FILTER,
	K_TRUST,
};

enum Area { A_NONE, A_SETS, A_ROSTER };

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct St {
	Trust t[MAX_TRUSTS];
	int nt = 0;
	bool loaded = false;
	double next_load = 0;
	Set sets[MAX_SETS];
	int nsets = 0, sel = 0;
	Ours ours[6];
	int nours = 0, members = 0;
	Run run = {};
	bool open = false, confirm = false;
	int filter = -1;
	float set_scroll = 0, roster_scroll = 0;
	/* the held pointer */
	int held = -1;
	Spot press = {};
	Area area = A_NONE;
	bool dragging = false;
	bool sideways = false; /* the drag is a swipe across, not a scroll */
	float x0 = 0, y0 = 0, scroll0 = 0;
	/* this frame's layout */
	Spot spots[MAX_SPOTS];
	int nspots = 0;
	ImVec2 sets_a, sets_b, roster_a, roster_b;
	float pt = 1;
	char cfg[1100] = "";
} S;

double now_s(void)
{
	return (double)SDL_GetTicksNS() / 1e9;
}

/* --- the trusts ---------------------------------------------------------- */

int by_order(const void *a, const void *b)
{
	return (int)((const Trust *)a)->order - (int)((const Trust *)b)->order;
}

void load_roster(void)
{
	S.nt = 0;
	for (uint32_t id = FIRST_TRUST; id <= LAST_TRUST; ++id) {
		const ResSpell *s = res_spell(id);
		Trust *t = &S.t[S.nt];

		if (!s || s->type != SPELL_TRUST || res_unnamed(s->name))
			continue;
		memset(t, 0, sizeof(*t));
		t->spell = (uint16_t)id;
		t->order = s->id;
		t->role =
			s->icon_hq >= ICON_FIRST &&
					s->icon_hq <
						ICON_FIRST +
							NROLES *
								ICONS_PER_ROLE ?
				(s->icon_hq - ICON_FIRST) / ICONS_PER_ROLE :
				-1;
		t->raw[0] = s->name[0];
		t->raw[1] = s->name[1];
		res_utf8(s->name[0][0] ? s->name[0] : s->name[1], (size_t)-1,
			 t->name, sizeof(t->name), 0);
		++S.nt;
	}
	qsort(S.t, (size_t)S.nt, sizeof(S.t[0]), by_order);
	S.loaded = S.nt > 0;
}

Trust *trust_of(uint16_t spell)
{
	for (int i = 0; i < S.nt; ++i)
		if (S.t[i].spell == spell)
			return &S.t[i];
	return NULL;
}

void read_party(void)
{
	S.nours = S.members = 0;
	for (uint32_t i = 0; i < 6; ++i) {
		uint32_t p = xi_game_party_member(i), ent;
		Ours *o = &S.ours[S.nours];

		if (!p || !xi_game_rd8(p + PM_ACTIVE))
			continue;
		++S.members;
		ent = xi_game_entity(xi_game_rd32(p + PM_TARGET_INDEX));
		if (!xi_game_own_trust(ent))
			continue;
		o->row = (int)i;
		o->sid = xi_game_rd32(p + PM_SERVER_ID);
		xi_game_rd(p + PM_NAME, o->name, sizeof(o->name) - 1);
		o->name[sizeof(o->name) - 1] = 0;
		++S.nours;
	}
}

/* The party row of a trust of ours, -1 if it is not in the party. */
int row_of(const Trust *t)
{
	for (int i = 0; i < S.nours; ++i)
		if (t->sid && S.ours[i].sid == t->sid)
			return S.ours[i].row;
	for (int i = 0; i < S.nours; ++i)
		for (int l = 0; l < 2; ++l)
			if (t->raw[l][0] &&
			    !SDL_strcasecmp(S.ours[i].name, t->raw[l]))
				return S.ours[i].row;
	return -1;
}

/* --- sets ---------------------------------------------------------------- */

void save_cfg(void)
{
	FILE *f = S.cfg[0] ? fopen(S.cfg, "w") : NULL;

	if (!f)
		return;
	fprintf(f, "sel=%d\n", S.sel);
	for (int i = 0; i < S.nsets; ++i) {
		const Set *s = &S.sets[i];

		fputs("set=", f);
		for (int k = 0; k < s->n; ++k)
			fprintf(f, "%s%u", k ? "," : "", s->ids[k]);
		fprintf(f, "%s %s\n", s->n ? "" : "-", s->name);
	}
	fclose(f);
}

/* "set=896,912 Name" or "set=- Name" */
void parse_set(char *v)
{
	Set *s = &S.sets[S.nsets];
	char *sp = strchr(v, ' '), *p = v;

	if (!sp || S.nsets >= MAX_SETS)
		return;
	*sp = 0;
	memset(s, 0, sizeof(*s));
	snprintf(s->name, sizeof(s->name), "%s", sp + 1);
	s->name[strcspn(s->name, "\r\n")] = 0;
	while (*p && *p != '-' && s->n < SET_MAX) {
		long id = strtol(p, &p, 10);

		if (id >= FIRST_TRUST && id <= LAST_TRUST)
			s->ids[s->n++] = (uint16_t)id;
		if (*p != ',')
			break;
		++p;
	}
	++S.nsets;
}

void load_cfg(void)
{
	char line[256];
	FILE *f;

	snprintf(S.cfg, sizeof(S.cfg), "%smod_trusts.cfg", xi_data_dir());
	S.nsets = 0;
	S.sel = 0;
	f = fopen(S.cfg, "r");
	if (f) {
		while (fgets(line, sizeof(line), f)) {
			if (!strncmp(line, "sel=", 4))
				S.sel = atoi(line + 4);
			else if (!strncmp(line, "set=", 4))
				parse_set(line + 4);
		}
		fclose(f);
	}
	if (!S.nsets) {
		memset(&S.sets[0], 0, sizeof(S.sets[0]));
		snprintf(S.sets[0].name, sizeof(S.sets[0].name), "Set 1");
		S.nsets = 1;
	}
	S.sel = SDL_clamp(S.sel, 0, S.nsets - 1);
}

void new_set(void)
{
	Set *s;
	int n = S.nsets + 1;
	bool used = true;

	if (S.nsets >= MAX_SETS)
		return;
	while (used) {
		char name[24];

		snprintf(name, sizeof(name), "Set %d", n);
		used = false;
		for (int i = 0; i < S.nsets; ++i)
			used = used || !strcmp(S.sets[i].name, name);
		if (used)
			++n;
	}
	s = &S.sets[S.nsets];
	memset(s, 0, sizeof(*s));
	snprintf(s->name, sizeof(s->name), "Set %d", n);
	S.sel = S.nsets++;
	save_cfg();
}

void delete_set(void)
{
	if (S.run.on && S.run.set == S.sel)
		return;
	if (S.run.set > S.sel)
		--S.run.set;
	else if (S.run.set == S.sel)
		S.run = Run{};
	memmove(&S.sets[S.sel], &S.sets[S.sel + 1],
		sizeof(Set) * (size_t)(S.nsets - S.sel - 1));
	if (--S.nsets == 0) {
		memset(&S.sets[0], 0, sizeof(S.sets[0]));
		snprintf(S.sets[0].name, sizeof(S.sets[0].name), "Set 1");
		S.nsets = 1;
	}
	S.sel = SDL_clamp(S.sel, 0, S.nsets - 1);
	save_cfg();
}

bool editable(void)
{
	return !(S.run.on && S.run.set == S.sel);
}

void toggle_trust(uint16_t spell)
{
	Set *s = &S.sets[S.sel];

	if (!editable())
		return;
	for (int k = 0; k < s->n; ++k)
		if (s->ids[k] == spell) {
			memmove(&s->ids[k], &s->ids[k + 1],
				sizeof(s->ids[0]) * (size_t)(s->n - k - 1));
			--s->n;
			save_cfg();
			return;
		}
	if (s->n < SET_MAX) {
		s->ids[s->n++] = spell;
		save_cfg();
	}
}

void remove_slot(int k)
{
	Set *s = &S.sets[S.sel];

	if (k >= 0 && k < s->n)
		toggle_trust(s->ids[k]);
}

/* --- calling ------------------------------------------------------------- */

void send(const Trust *t)
{
	int lang = xi_game_language() == 0 ? 1 : 0;
	const char *name = t->raw[lang][0] ? t->raw[lang] : t->raw[!lang];
	char line[128];

	/*
	 * The game matches spell names in the client's language only,
	 * ignoring case on English clients and exact on Japanese ones
	 * (2026-12-03 0x1022cb40). Quotes keep spaces, brackets and
	 * apostrophes in the name.
	 */
	snprintf(line, sizeof(line), "/ma \"%s\" <me>", name);
	xi_chat_queue(1, line);
}

void fail(int k, const char *why)
{
	Run *r = &S.run;

	r->st[k] = SL_FAILED;
	snprintf(r->why[k], sizeof(r->why[k]), "%s",
		 r->last[0] ? r->last : why);
	r->on = false;
	for (int i = 0; i < SET_MAX; ++i)
		if (r->st[i] == SL_QUEUED)
			r->st[i] = SL_IDLE;
}

void start_run(void)
{
	Run *r = &S.run;

	if (r->on)
		return;
	*r = Run{};
	r->on = true;
	r->set = S.sel;
	for (int k = 0; k < S.sets[S.sel].n; ++k)
		r->st[k] = SL_QUEUED;
}

void stop_run(void)
{
	for (int k = 0; k < SET_MAX; ++k)
		if (S.run.st[k] == SL_QUEUED)
			S.run.st[k] = SL_IDLE;
	S.run.on = false;
}

bool in_flight(Slot s)
{
	return s == SL_SENT || s == SL_CASTING || s == SL_LANDING;
}

/* A trust of ours that was not in the party at the last send. */
uint32_t new_join(void)
{
	for (int i = 0; i < S.nours; ++i) {
		bool seen = false;

		for (int k = 0; k < S.run.nseen; ++k)
			seen = seen || S.run.seen[k] == S.ours[i].sid;
		if (!seen)
			return S.ours[i].sid;
	}
	return 0;
}

void run_frame(void)
{
	Run *r = &S.run;
	const Set *set = &S.sets[r->set];
	double now = now_s();
	float done = 0;
	bool casting;
	Trust *t;
	uint32_t sid;
	int k = r->cur;

	if (!r->on)
		return;
	if (xi_game_player_index() < 0) {
		if (k < SET_MAX && in_flight(r->st[k]))
			fail(k, "Zoned");
		stop_run();
		return;
	}
	if (k >= set->n) {
		r->on = false;
		return;
	}
	t = trust_of(set->ids[k]);
	casting = xi_game_casting(&done) != 0;

	/*
	 * Under Chainspell no cast bar shows, so a trust can join while we
	 * wait for the bar.
	 */
	sid = in_flight(r->st[k]) ? new_join() : 0;
	if (sid) {
		if (t)
			t->sid = sid;
		r->st[k] = SL_CALLED;
		r->cur = k + 1;
		r->settle = now + SETTLE;
		return;
	}
	switch (r->st[k]) {
	case SL_QUEUED:
		if (now < r->settle || casting)
			return;
		if (!t || row_of(t) >= 0) {
			r->st[k] = t ? SL_CALLED : SL_IDLE;
			r->cur = k + 1;
			return;
		}
		if (!t->known || t->recast > 0) {
			r->st[k] = SL_IDLE; /* the slot shows why */
			r->cur = k + 1;
			return;
		}
		if (S.members >= 6) {
			fail(k, "Party full");
			return;
		}
		r->nseen = 0;
		for (int i = 0; i < S.nours; ++i)
			r->seen[r->nseen++] = S.ours[i].sid;
		r->last[0] = 0;
		r->retried = false;
		r->t0 = now;
		r->st[k] = SL_SENT;
		send(t);
		return;
	case SL_SENT:
		if (casting) {
			r->st[k] = SL_CASTING;
			r->done = done;
		} else if (now - r->t0 > START_WAIT) {
			if (r->retried) {
				fail(k, "Did not start");
				return;
			}
			/*
			 * The game drops an action packet sent too soon after
			 * the last one, with no message (2026-12-03
			 * 0x100fc600).
			 */
			r->retried = true;
			r->t0 = now;
			send(t);
		}
		return;
	case SL_CASTING:
		r->done = done;
		if (!casting) {
			r->st[k] = SL_LANDING;
			r->t1 = now;
		}
		return;
	case SL_LANDING:
		if (now - r->t1 > LAND_WAIT)
			fail(k, "Interrupted");
		return;
	default:
		r->cur = k + 1;
		return;
	}
}

void release(const Trust *t)
{
	int row = t ? row_of(t) : -1;
	char line[32];

	if (row < 0)
		return;
	snprintf(line, sizeof(line), "/refa <p%d>", row);
	xi_chat_queue(1, line);
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < MAX_SPOTS)
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

/* A spot inside a scrolled area: only its visible part takes taps. */
void spot_in(Kind k, int i, ImVec2 a, ImVec2 b, ImVec2 ca, ImVec2 cb)
{
	a = ImVec2(SDL_max(a.x, ca.x), SDL_max(a.y, ca.y));
	b = ImVec2(SDL_min(b.x, cb.x), SDL_min(b.y, cb.y));
	if (a.x < b.x && a.y < b.y)
		spot(k, i, a, b);
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && !S.dragging && S.press.kind == k &&
	       S.press.i == i;
}

/* Text shrunk to fit w, then clipped to it. */
void text_fit(ImDrawList *dl, bool bold, float size, ImVec2 at, float w,
	      ImU32 col, const char *t, bool centre = false)
{
	ImFont *f = mod_font(bold);
	ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);

	if (sz.x > w && sz.x > 0) {
		size = SDL_max(size * w / sz.x, size * 0.75f);
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	}
	if (centre && sz.x < w)
		at.x += (w - sz.x) / 2;
	ImVec4 clip(at.x, at.y, at.x + w, at.y + sz.y + 2);
	dl->AddText(f, size, at, col, t, NULL, 0, &clip);
}

void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, bool dim = false, float size = 13)
{
	float pad = P(4),
	      th = mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	text_fit(dl, true, P(size),
		 ImVec2(a.x + pad, a.y + (b.y - a.y - th) / 2),
		 b.x - a.x - 2 * pad,
		 lit ? MOD_TEXT_DARK :
		 dim ? MOD_TEXT_DIM :
		       MOD_TEXT,
		 t, true);
	spot(k, i, a, b);
}

void mmss(char *out, size_t n, int secs)
{
	snprintf(out, n, "%d:%02d", secs / 60, secs % 60);
}

/* What a slot shows under the name: its run state, else the live one. */
const char *slot_state(int k, const Trust *t, char *buf, size_t n, ImU32 *col)
{
	const Run *r = &S.run;
	Slot st = r->set == S.sel ? r->st[k] : SL_IDLE;

	*col = MOD_TEXT_DIM;
	switch (st) {
	case SL_QUEUED:
		return "Queued";
	case SL_SENT:
		*col = MOD_TEXT;
		return "Sent";
	case SL_CASTING:
		*col = MOD_TEXT;
		snprintf(buf, n, "Casting %d%%", (int)(r->done * 100));
		return buf;
	case SL_LANDING:
		*col = MOD_TEXT;
		return "Arriving";
	case SL_FAILED:
		*col = IM_COL32(240, 110, 100, 255);
		return "Failed";
	default:
		break;
	}
	if (!t)
		return "Not known";
	if (row_of(t) >= 0) {
		*col = IM_COL32(120, 220, 130, 255);
		return "Called";
	}
	if (!t->known)
		return "Not known";
	if (t->recast > 0) {
		mmss(buf, n, t->recast);
		return buf;
	}
	return "Ready";
}

void draw_slots(ImDrawList *dl, ImVec2 a, float w)
{
	const Set *s = &S.sets[S.sel];
	float cw = (w - (SET_MAX - 1) * P(GAP)) / SET_MAX, pad = P(5);

	for (int k = 0; k < SET_MAX; ++k) {
		ImVec2 ca(a.x + k * (cw + P(GAP)), a.y),
			cb(ca.x + cw, a.y + P(CARD_H));
		const Trust *t = k < s->n ? trust_of(s->ids[k]) : NULL;
		float iw = cw - 2 * pad, y = ca.y + P(5);
		char buf[32];
		ImU32 col;
		const char *st;

		dl->AddRectFilled(ca, cb,
				  pressed(K_SLOT, k) ? MOD_KEY_BG_DOWN :
						       MOD_KEY_BG);
		dl->AddRect(ca, cb, MOD_KEY_EDGE, 0, 0, P(1));
		if (k >= s->n) {
			text_fit(dl, false, P(11),
				 ImVec2(ca.x + pad,
					ca.y + P(CARD_H) / 2 - P(7)),
				 iw, MOD_TEXT_DIM, "Empty", true);
			continue;
		}
		spot(K_SLOT, k, ca, cb);
		if (!t) {
			text_fit(dl, true, P(12), ImVec2(ca.x + pad, y), iw,
				 MOD_TEXT_DIM, "Unknown");
			continue;
		}
		text_fit(dl, true, P(12), ImVec2(ca.x + pad, y), iw, MOD_TEXT,
			 t->name);
		y += P(16);
		if (t->role >= 0)
			text_fit(dl, false, P(10), ImVec2(ca.x + pad, y), iw,
				 ROLE_COL[t->role], ROLES[t->role]);
		y += P(14);
		st = slot_state(k, t, buf, sizeof(buf), &col);
		text_fit(dl, true, P(11), ImVec2(ca.x + pad, y), iw, col, st);
		y += P(14);
		if (S.run.set == S.sel && S.run.st[k] == SL_FAILED)
			text_fit(dl, false, P(9), ImVec2(ca.x + pad, y), iw,
				 MOD_TEXT_DIM, S.run.why[k]);
		else if (row_of(t) >= 0)
			key(dl, K_RELEASE, k, ImVec2(ca.x + pad, cb.y - P(22)),
			    ImVec2(cb.x - pad, cb.y - P(4)), "Release", false,
			    false, 10);
	}
}

void draw_sets(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float y, content = (S.nsets + 1) * (P(SET_H) + P(GAP));
	char buf[40];

	S.sets_a = a, S.sets_b = b;
	S.set_scroll = SDL_clamp(S.set_scroll, 0.0f,
				 SDL_max(0.0f, content - (b.y - a.y)));
	dl->PushClipRect(a, b, true);
	y = a.y - S.set_scroll;
	for (int i = 0; i <= S.nsets; ++i, y += P(SET_H) + P(GAP)) {
		ImVec2 ra(a.x, y), rb(b.x, y + P(SET_H));
		bool sel = i == S.sel, isnew = i == S.nsets;
		Kind kind = isnew ? K_NEW_SET : K_SET;
		float pad = P(6);

		if (isnew && S.nsets >= MAX_SETS)
			break;
		dl->AddRectFilled(ra, rb,
				  sel		   ? MOD_KEY_LIT :
				  pressed(kind, i) ? MOD_KEY_BG_DOWN :
						     MOD_KEY_BG);
		dl->AddRect(ra, rb, MOD_KEY_EDGE, 0, 0, P(1));
		if (isnew) {
			text_fit(dl, true, P(12),
				 ImVec2(ra.x + pad, ra.y + P(SET_H) / 2 - P(7)),
				 rb.x - ra.x - 2 * pad, MOD_TEXT, "+ New set");
		} else {
			text_fit(dl, true, P(12),
				 ImVec2(ra.x + pad, ra.y + P(5)),
				 rb.x - ra.x - 2 * pad,
				 sel ? MOD_TEXT_DARK : MOD_TEXT,
				 S.sets[i].name);
			snprintf(buf, sizeof(buf), "%d of %d%s", S.sets[i].n,
				 SET_MAX,
				 S.run.on && S.run.set == i ?
					 "  \xc2\xb7  calling" :
					 "");
			text_fit(dl, false, P(10),
				 ImVec2(ra.x + pad, ra.y + P(22)),
				 rb.x - ra.x - 2 * pad,
				 sel ? IM_COL32(16, 18, 22, 160) : MOD_TEXT_DIM,
				 buf);
		}
		spot_in(kind, i, ra, rb, a, b);
	}
	dl->PopClipRect();
}

bool shown(const Trust *t)
{
	return t->known && (S.filter < 0 || t->role == S.filter);
}

bool in_set(uint16_t spell)
{
	const Set *s = &S.sets[S.sel];

	for (int k = 0; k < s->n; ++k)
		if (s->ids[k] == spell)
			return true;
	return false;
}

void draw_roster(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float w = b.x - a.x;
	int cols = SDL_max(1, (int)(w / P(TILE_W))), n = 0, row;
	float tw = (w - (cols - 1) * P(GAP)) / cols, th = P(TILE_H);
	float content, pad = P(6);
	const char *empty = NULL;

	S.roster_a = a, S.roster_b = b;
	for (int i = 0; i < S.nt; ++i)
		n += shown(&S.t[i]);
	content = (float)((n + cols - 1) / cols) * (th + P(GAP));
	S.roster_scroll = SDL_clamp(S.roster_scroll, 0.0f,
				    SDL_max(0.0f, content - (b.y - a.y)));
	if (!S.loaded)
		empty = "The trust list is not loaded.";
	else if (!n)
		empty = S.filter < 0 ? "No trusts known." :
				       "No trusts known in this role.";
	if (empty) {
		text_fit(dl, false, P(12), ImVec2(a.x, a.y + P(8)), w,
			 MOD_TEXT_DIM, empty);
		return;
	}
	dl->PushClipRect(a, b, true);
	row = 0;
	for (int i = 0, c = 0; i < S.nt; ++i) {
		const Trust *t = &S.t[i];
		ImVec2 ta, tb;
		bool mine;
		char buf[16];
		float rw = 0;

		if (!shown(t))
			continue;
		ta = ImVec2(a.x + c * (tw + P(GAP)),
			    a.y - S.roster_scroll + row * (th + P(GAP)));
		tb = ImVec2(ta.x + tw, ta.y + th);
		if (++c == cols)
			c = 0, ++row;
		if (tb.y < a.y || ta.y > b.y)
			continue;
		mine = in_set(t->spell);
		dl->AddRectFilled(ta, tb,
				  pressed(K_TRUST, i) ? MOD_KEY_BG_DOWN :
							MOD_KEY_BG);
		dl->AddRect(ta, tb, mine ? MOD_KEY_LIT : MOD_KEY_EDGE, 0, 0,
			    P(mine ? 2 : 1));
		if (t->role >= 0)
			dl->AddRectFilled(ta, ImVec2(ta.x + P(3), tb.y),
					  ROLE_COL[t->role]);
		if (t->recast > 0) {
			mmss(buf, sizeof(buf), t->recast);
			rw = mod_font(0)
				     ->CalcTextSizeA(P(10), FLT_MAX, 0, buf)
				     .x;
			dl->AddText(mod_font(0), P(10),
				    ImVec2(tb.x - pad - rw, ta.y + P(11)),
				    MOD_TEXT_DIM, buf);
			rw += P(4);
		}
		text_fit(dl, true, P(12),
			 ImVec2(ta.x + pad + P(2), ta.y + P(9)),
			 tw - 2 * pad - P(2) - rw, MOD_TEXT, t->name);
		spot_in(K_TRUST, i, ta, tb, a, b);
	}
	dl->PopClipRect();
}

float sheet_w(float w)
{
	return SDL_min(SDL_max(w * 0.7f, P(420)), w);
}

/* The sheet hangs from the right edge, over the side keys it replaces. */
void draw_sheet(ImDrawList *dl, float w, float h)
{
	float sw = sheet_w(w), sx = w - sw, m = P(MARGIN), y, mx, mw, cw;
	const char *bar[4] = { "Call set", "Stop", "Release all",
			       S.confirm ? "Sure?" : "Delete set" };
	const Kind bar_kind[4] = { K_CALL, K_STOP, K_RELEASE_ALL, K_DELETE };
	bool idle[4] = { S.run.on, !S.run.on, S.nours == 0, !editable() };

	dl->AddRectFilled(ImVec2(sx, 0), ImVec2(w, h),
			  IM_COL32(10, 12, 16, 225));
	dl->AddLine(ImVec2(sx, 0), ImVec2(sx, h), MOD_KEY_EDGE, P(1));
	spot(K_SHEET, 0, ImVec2(sx, 0), ImVec2(w, h));

	/* the header */
	dl->AddText(mod_font(1), P(16), ImVec2(sx + m, m + P(7)), MOD_TEXT,
		    "Trusts");
	key(dl, K_CLOSE, 0, ImVec2(w - m - P(72), m),
	    ImVec2(w - m, m + P(HEAD_H)), "Close");
	/* the game's own list: the only place to set the trust order */
	key(dl, K_ARRANGE, 0, ImVec2(w - m - P(72) - P(6) - P(88), m),
	    ImVec2(w - m - P(72) - P(6), m + P(HEAD_H)), "Arrange");
	y = m + P(HEAD_H) + P(6);

	draw_sets(dl, ImVec2(sx + m, y), ImVec2(sx + m + P(SETS_W), h - m));

	mx = sx + m + P(SETS_W) + P(8);
	mw = w - mx - m;
	draw_slots(dl, ImVec2(mx, y), mw);
	y += P(CARD_H) + P(6);

	cw = (mw - 3 * P(GAP)) / 4;
	for (int i = 0; i < 4; ++i)
		key(dl, bar_kind[i], 0, ImVec2(mx + i * (cw + P(GAP)), y),
		    ImVec2(mx + i * (cw + P(GAP)) + cw, y + P(BAR_H)), bar[i],
		    false, idle[i]);
	y += P(BAR_H) + P(6);

	cw = (mw - NROLES * P(GAP)) / (NROLES + 1);
	for (int i = -1; i < NROLES; ++i) {
		float x = mx + (i + 1) * (cw + P(GAP));

		key(dl, K_FILTER, i, ImVec2(x, y),
		    ImVec2(x + cw, y + P(CHIP_H)), i < 0 ? "All" : ROLES[i],
		    S.filter == i, false, 11);
	}
	y += P(CHIP_H) + P(6);

	draw_roster(dl, ImVec2(mx, y), ImVec2(mx + mw, h - m));
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	struct mod_rect hits[2];
	float kx, ky, sw;
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_TRUSTS, NULL, 0);
		return;
	}
	sw = sheet_w(w);
	if (S.open) {
		draw_sheet(dl, w, h);
		hits[n++] = mod_rect{ w - sw, 0, sw, h };
	}
	/* the sheet covers the key and has its own Close; so does another's */
	if (!mods_sheet_up()) {
		kx = mod_side_key(w, h, MOD_SIDE_TRUST).x;
		ky = mod_side_key(w, h, MOD_SIDE_TRUST).y;
		key(dl, K_KEY, 0, ImVec2(kx, ky),
		    ImVec2(kx + P(KEY), ky + P(KEY)), "Trust", false, false,
		    11);
		hits[n++] = mod_rect{ kx, ky, P(KEY), P(KEY) };
	}
	mods_set_hits(&MOD_TRUSTS, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/* The last spot drawn is on top: the sheet's background comes first. */
const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

bool inside(ImVec2 a, ImVec2 b, float x, float y)
{
	return x >= a.x && x < b.x && y >= a.y && y < b.y;
}

void tap(const Spot *s)
{
	const Set *set = &S.sets[S.sel];
	bool confirm = false;

	switch (s->kind) {
	case K_KEY:
		S.open = !S.open;
		if (S.open)
			mods_sheet_claim(&MOD_TRUSTS);
		break;
	case K_CLOSE:
		S.open = false;
		break;
	case K_ARRANGE:
		S.open = false;
		mods_game_trust_list();
		break;
	case K_SET:
		S.sel = s->i;
		save_cfg();
		break;
	case K_NEW_SET:
		new_set();
		break;
	case K_SLOT:
		remove_slot(s->i);
		break;
	case K_RELEASE:
		if (s->i < set->n)
			release(trust_of(set->ids[s->i]));
		break;
	case K_CALL:
		start_run();
		break;
	case K_STOP:
		stop_run();
		break;
	case K_RELEASE_ALL:
		xi_chat_queue(1, "/refa all");
		break;
	case K_DELETE:
		if (S.confirm)
			delete_set();
		else
			confirm = editable();
		break;
	case K_FILTER:
		S.filter = s->i;
		S.roster_scroll = 0;
		break;
	case K_TRUST:
		toggle_trust(S.t[s->i].spell);
		break;
	default:
		break;
	}
	S.confirm = confirm;
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id;
		S.press = s ? *s : Spot{};
		S.dragging = false;
		S.sideways = false;
		S.x0 = x;
		S.y0 = y;
		S.area = inside(S.sets_a, S.sets_b, x, y)     ? A_SETS :
			 inside(S.roster_a, S.roster_b, x, y) ? A_ROSTER :
								A_NONE;
		S.scroll0 = S.area == A_SETS ? S.set_scroll : S.roster_scroll;
		return;
	}
	if (id != S.held)
		return;
	if (phase == MOD_MOVE) {
		float dx = fabsf(x - S.x0), dy = fabsf(y - S.y0);

		if (!S.open)
			return;
		if (!S.dragging && SDL_max(dx, dy) >= P(DRAG)) {
			S.dragging = true;
			S.sideways = dx > dy;
		}
		if (S.dragging && !S.sideways && S.area != A_NONE) {
			float v = S.scroll0 - (y - S.y0);

			if (S.area == A_SETS)
				S.set_scroll = v;
			else
				S.roster_scroll = v;
		}
		return;
	}
	Spot p = S.press;
	bool dragged = S.dragging;

	S.held = -1;
	S.press = Spot{};
	S.dragging = false;
	/* a swipe right closes the sheet */
	if (phase == MOD_UP && dragged && S.sideways && S.open &&
	    x - S.x0 > P(SWIPE)) {
		S.open = false;
		return;
	}
	if (phase == MOD_CANCEL || dragged || p.kind == K_NONE)
		return;
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (on) {
		load_cfg();
	} else {
		S.open = false, S.held = -1;
		S.run = Run{};
	}
}

void frame(void)
{
	double now = now_s();

	if (mods_take_open(MOD_BLOCK_TRUST_LIST)) {
		S.open = true;
		mods_sheet_claim(&MOD_TRUSTS);
	}
	if (S.open && !mods_sheet_held(&MOD_TRUSTS))
		S.open = false;
	if (!S.open)
		mods_sheet_release(&MOD_TRUSTS);
	if (!xi_game_char()) {
		S.run.on = false;
		return;
	}
	if (!S.loaded && now >= S.next_load) {
		load_roster();
		S.next_load = now + 2;
	}
	for (int i = 0; i < S.nt; ++i) {
		Trust *t = &S.t[i];
		int32_t r = xi_game_spell_recast(t->spell);

		t->known = xi_game_spell_known(t->spell) == 1;
		t->recast = r > 0 ? (r + 59) / 60 : 0;
	}
	read_party();
	run_frame();
}

/* A game message while a trust is on its way: the reason if it fails. */
void chat(int mode, const char *text)
{
	const Run *r = &S.run;
	bool player = (mode >= 1 && mode <= 15) || mode == 150 || mode == 151 ||
		      (mode >= 211 && mode <= 214);

	if (player || !r->on || r->cur >= SET_MAX || !in_flight(r->st[r->cur]))
		return;
	res_utf8(text, (size_t)-1, S.run.last, sizeof(S.run.last), 0);
}

} // namespace

extern "C" const struct mod MOD_TRUSTS = {
	"trusts",
	"Trusts",
	"Trust sets you call with one tap. Opens in place of the game's Trust list.",
	1u << MOD_BLOCK_TRUST_LIST,
	on,
	frame,
	draw,
	pointer,
	chat,
};
