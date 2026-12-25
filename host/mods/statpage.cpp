/*
 * Status: the game's status window and Status list as screens. See
 * statpage.hpp.
 *
 * The pages read what the game's own windows read. The status window,
 * Profile, the skills, Merit Points and Job Points come from the game's
 * player data (player_t). Job and master levels come from the game's
 * tables. Currencies ask the server as the game's window does and decode
 * the answer with the game's decoder (mods_currency_read). Play Time runs
 * /playtime and shows the line the log gets. Unity, Job Points, Trust
 * Ascension and the merit windows are the game's: their rows run the
 * Status list's row.
 *
 * The game draws most of its labels as pictures. Labels here are the
 * client's where it has them as text: the Status list's rows and help
 * lines, Title, EXP, the currencies, titles, nations, races and home points.
 * HP to CHR read as the status window's pictures do. The rest are ours.
 *
 * XI_MODS_FAKE_STATUS=1 fakes what a test server lacks, in this screen
 * only: the currencies when no answer comes, merit, limit and job points.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/chat.h"
#include "../svc/game.h"
#include "journalio.h"
#include "menulist.hpp"
#include "mods.h"
#include "monio.h"
#include "../svc/packets.h"
#include "../svc/res.h"
#include "statpage.hpp"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* player_t, partymember_t, entity_t (host/svc/game_fields.inc) */
enum : uint32_t {
	PL_HP_MAX = 0x0,
	PL_MP_MAX = 0x4,
	PL_MAIN_JOB = 0x8,
	PL_MAIN_LEVEL = 0x9,
	PL_SUB_JOB = 0xa,
	PL_SUB_LEVEL = 0xb,
	PL_EXP = 0xc,
	PL_EXP_NEXT = 0xe,
	PL_STATS = 0x10,
	PL_BONUS = 0x1e,
	PL_ATTACK = 0x2c,
	PL_DEFENSE = 0x2e,
	PL_RESISTS = 0x30,
	PL_TITLE = 0x40,
	PL_RANK = 0x42,
	PL_RANK_POINTS = 0x44,
	PL_HOME = 0x46,
	PL_NATION = 0x4c,
	PL_COMBAT = 0x6c,
	PL_CRAFT = 0xcc,
	PL_LIMIT = 0x1ee,
	PL_MERITS = 0x1f0,
	PL_MERITS_MAX = 0x1f2,
	PL_JOB_POINTS = 0x1fc,
	PM_HP = 0x24,
	PM_MP = 0x28,
	PM_TP = 0x2c,
	EN_RACE = 0xef,
};

enum Page {
	P_STATUS,
	P_PROFILE,
	P_JOBS,
	P_MASTER,
	P_COMBAT,
	P_MAGIC,
	P_CRAFT,
	P_CUR,
	P_CUR2,
	P_UNITY,
	P_PLAY,
	P_MERIT,
	P_JP,
	P_TRUST,
};

enum {
	JOBS = 22,
	CURRENCY_ROWS = 128,
	/* a new ask after this long on the page, as the window's timer */
	ASK_MS = 30000,
	/* how long a page waits for the server before XI_MODS_FAKE_STATUS */
	FAKE_MS = 1500,
	/* how long after /playtime a line counts as its answer */
	PLAY_MS = 4000,
	/* a quick tap still shows the key's press for this long */
	TAP_MS = 250,
	SKILL_CAPPED = 0x8000,
	CRAFT_NONE = 0xffff,
};

/*
 * The game's skill ids (combat 1-31, magic 32-45), as the windows list
 * them. The windows draw the names as pictures: the names are ours.
 */
struct Skill {
	int id;
	const char *name;
};

const Skill COMBAT[] = {
	{ 1, "Hand-to-Hand" },
	{ 2, "Dagger" },
	{ 3, "Sword" },
	{ 4, "Great Sword" },
	{ 5, "Axe" },
	{ 6, "Great Axe" },
	{ 7, "Scythe" },
	{ 8, "Polearm" },
	{ 9, "Katana" },
	{ 10, "Great Katana" },
	{ 11, "Club" },
	{ 12, "Staff" },
	{ 22, "Automaton Melee" },
	{ 23, "Automaton Archery" },
	{ 24, "Automaton Magic" },
	{ 25, "Archery" },
	{ 26, "Marksmanship" },
	{ 27, "Throwing" },
	{ 28, "Guard" },
	{ 29, "Evasion" },
	{ 30, "Shield" },
	{ 31, "Parrying" },
};

const Skill MAGIC[] = {
	{ 32, "Divine Magic" },	   { 33, "Healing Magic" },
	{ 34, "Enhancing Magic" }, { 35, "Enfeebling Magic" },
	{ 36, "Elemental Magic" }, { 37, "Dark Magic" },
	{ 38, "Summoning Magic" }, { 39, "Ninjutsu" },
	{ 40, "Singing" },	   { 41, "String Instrument" },
	{ 42, "Wind Instrument" }, { 43, "Blue Magic" },
	{ 44, "Geomancy" },	   { 45, "Handbell" },
};

/* craftskills_t's order */
const char *const CRAFT[] = { "Fishing",      "Woodworking", "Smithing",
			      "Goldsmithing", "Clothcraft",  "Leathercraft",
			      "Bonecraft",    "Alchemy",     "Cooking",
			      "Synergy",      "Riding",	     "Digging" };

/* The craft rank in a skill's low bits, 0-10. */
const char *const RANK[] = { "Amateur",	   "Recruit",	 "Initiate",  "Novice",
			     "Apprentice", "Journeyman", "Craftsman", "Artisan",
			     "Adept",	   "Veteran",	 "Expert" };

/* The status window's own pictures read so. */
const char *const STATS[7] = { "STR", "DEX", "VIT", "AGI", "INT", "MND", "CHR" };

/* fire, ice, wind, earth, lightning, water, light, dark: playerresists_t */
const ImU32 ELEMENT_INK[8] = {
	IM_COL32(224, 122, 95, 255),  IM_COL32(143, 211, 255, 255),
	IM_COL32(129, 178, 154, 255), IM_COL32(184, 160, 122, 255),
	IM_COL32(201, 160, 255, 255), IM_COL32(95, 143, 224, 255),
	IM_COL32(242, 238, 203, 255), IM_COL32(107, 95, 143, 255),
};

/* points */
const float PAD = 10, LINE_H = 36, CELL_H = 52, GAP = 6, BAR = 4, KEY_H = 44;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    ROW_LINE = IM_COL32(30, 30, 30, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    FAINT = IM_COL32(85, 85, 85, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    GOLD = IM_COL32(224, 192, 96, 255),
	    UP = IM_COL32(129, 178, 154, 255),
	    DOWN = IM_COL32(224, 122, 95, 255),
	    BAR_BG = IM_COL32(42, 42, 42, 255),
	    HP_INK = IM_COL32(129, 178, 154, 255),
	    MP_INK = IM_COL32(143, 180, 255, 255),
	    TP_INK = IM_COL32(242, 238, 203, 255),
	    EXP_INK = IM_COL32(224, 192, 96, 255),
	    /* the windows' colour for a capped skill (0x802060a0, doubled) */
	CAPPED = IM_COL32(64, 192, 255, 255);

/* Body spot ids: kind * 1000 + a number. */
enum { B_GAME = 1, B_PLAY };

struct JobPoints {
	int cp, jp, spent;
};

/* What the pages show, read in stat_frame(). */
struct Now {
	bool ok;
	int hp, hp_max, mp, mp_max, tp, exp, exp_next;
	int stat[7], bonus[7], attack, defense, resist[8];
	int mj, ml, sj, sl;
	int level[JOBS + 1], master[JOBS + 1];
	uint16_t combat[48], craft[16];
	char title[64], nation[48], race[48], home[64];
	int rank, rank_points, home_id;
	/* the profile's lower part, shown once Monstrosity is open */
	bool monster;
	struct mod_monstrosity mon;
	/* in Monstrosity: the monster's rank and points, as mp_stat shows */
	char tier[8];
	int tier_points;
	int merits, merits_max, limit, limit_mode;
	JobPoints jp[JOBS + 1];
	bool unity; /* accolades are in */
	uint32_t accolades;
};

struct Currencies {
	struct mod_currency rows[CURRENCY_ROWS];
	char label[CURRENCY_ROWS][48];
	int n;
	uint64_t when; /* the answer decoded, by its arrival */
	Uint64 asked; /* 0: not yet */
	bool fake;
};

struct St {
	int page = P_STATUS;
	int go = P_STATUS; /* the page whose game window a tap asks for */
	Now now;
	Currencies cur[2];
	char play[3][160]; /* /playtime's answer */
	int nplay = 0;
	Uint64 play_at = 0; /* when /playtime ran, 0 none */
	float content = 0; /* last frame's height of the page */
	MenuList list_ui;
	const char *side[STAT_PAGES];
	const char *side_tags[STAT_PAGES];
	char crumb[96];
	/* the client's words, read once: EXP and the profile's Title */
	char exp_word[16], title_word[32], prestige_word[32];
	char accolades_word[32];
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

float P(float points)
{
	return menu_list_pt(&S.list_ui, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

/* --- XI_MODS_FAKE_STATUS ------------------------------------------------ */

bool fake(void)
{
	static int on = -1;
	const char *v;

	if (on < 0) {
		v = getenv("XI_MODS_FAKE_STATUS");
		on = v && v[0] && strcmp(v, "0") != 0;
	}
	return on != 0;
}

void fake_now(Now *n)
{
	n->merits = 7;
	n->merits_max = 10;
	n->limit = 4200;
	n->limit_mode = 1;
	if (n->mj > 0 && n->mj <= JOBS)
		n->jp[n->mj] = JobPoints{ 21000, 412, 1840 };
	if (n->sj > 0 && n->sj <= JOBS)
		n->jp[n->sj] = JobPoints{ 300, 12, 0 };
}

/* An answer with a value in every field, for the game's decoder. */
void fake_currencies(int two)
{
	uint8_t pkt[0x1fc] = { 0 };
	Currencies *c = &S.cur[two];

	pkt[0] = two ? 0x18 : 0x13;
	pkt[1] = (uint8_t)((sizeof(pkt) / 4) << 1 | 1);
	for (size_t i = 4; i + 4 <= sizeof(pkt); i += 4) {
		uint32_t v = (uint32_t)(i * 37 % 5000);

		memcpy(pkt + i, &v, 4);
	}
	c->n = mods_currency_read(two, pkt, sizeof(pkt), c->rows,
				  CURRENCY_ROWS);
	c->fake = true;
}

/* --- reading ------------------------------------------------------------- */

void game_text(const char *raw, char *out, size_t n)
{
	out[0] = 0;
	if (raw)
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void table_text(const char *table, uint32_t i, char *out, size_t n)
{
	game_text(res_string(table, i, RES_LANG_DEFAULT), out, n);
}

void read_profile(Now *n, uint32_t p)
{
	uint32_t e = xi_game_player_index() >= 0 ?
			     xi_game_entity((uint32_t)xi_game_player_index()) :
			     0;
	int race = e ? xi_game_rd8(e + EN_RACE) : 0;
	char raw[96];
	int home = xi_game_rd16(p + PL_HOME);

	table_text("titles", xi_game_rd16(p + PL_TITLE), n->title,
		   sizeof(n->title));
	table_text("regions", xi_game_rd8(p + PL_NATION), n->nation,
		   sizeof(n->nation));
	n->race[0] = 0;
	if (race > 0)
		table_text("races", (uint32_t)race - 1, n->race,
			   sizeof(n->race));
	n->rank = xi_game_rd16(p + PL_RANK);
	n->rank_points = xi_game_rd16(p + PL_RANK_POINTS);
	/* the profile window's own call (0x101491ba) */
	if (home != S.now.home_id || !S.now.home[0]) {
		n->home[0] = 0;
		if (mods_game_string(4, home, raw, (int)sizeof(raw)))
			game_text(raw, n->home, sizeof(n->home));
	} else {
		memcpy(n->home, S.now.home, sizeof(n->home));
	}
	n->home_id = home;
	n->monster = mods_monstrosity(&n->mon) != 0;
	n->tier[0] = 0;
	if (mon_active())
		mods_monster_tier(mon_menu_fake() ? 0 : -1, n->tier,
				  (int)sizeof(n->tier), &n->tier_points);
}

/*
 * EXP is string table 0xc's 87 and Prestige its 176. "Title:" is 0xe's 78,
 * the profile's.
 */
void read_words(void)
{
	char raw[32];
	size_t k;

	if (!S.exp_word[0] && mods_game_string(0xc, 87, raw, (int)sizeof(raw)))
		game_text(raw, S.exp_word, sizeof(S.exp_word));
	if (!S.prestige_word[0] &&
	    mods_game_string(0xc, 176, raw, (int)sizeof(raw)))
		game_text(raw, S.prestige_word, sizeof(S.prestige_word));
	if (!S.title_word[0] &&
	    mods_game_string(0xe, 78, raw, (int)sizeof(raw))) {
		game_text(raw, S.title_word, sizeof(S.title_word));
		k = strlen(S.title_word);
		if (k && S.title_word[k - 1] == ':')
			S.title_word[k - 1] = 0;
	}
	/* 0xc's 121, "Unity Accolades" */
	if (!S.accolades_word[0] &&
	    mods_game_string(0xc, 121, raw, (int)sizeof(raw)))
		game_text(raw, S.accolades_word, sizeof(S.accolades_word));
}

void read_now(void)
{
	uint32_t p = xi_game_player(), pm = xi_game_party_member(0);
	Now n = {};
	uint16_t bits;

	if (!p) {
		S.now.ok = false;
		return;
	}
	read_words();
	n.ok = true;
	n.hp_max = (int)xi_game_rd32(p + PL_HP_MAX);
	n.mp_max = (int)xi_game_rd32(p + PL_MP_MAX);
	if (pm) {
		n.hp = (int)xi_game_rd32(pm + PM_HP);
		n.mp = (int)xi_game_rd32(pm + PM_MP);
		n.tp = (int)xi_game_rd32(pm + PM_TP);
	}
	n.mj = xi_game_rd8(p + PL_MAIN_JOB);
	n.ml = xi_game_rd8(p + PL_MAIN_LEVEL);
	n.sj = xi_game_rd8(p + PL_SUB_JOB);
	n.sl = xi_game_rd8(p + PL_SUB_LEVEL);
	n.exp = xi_game_rd16(p + PL_EXP);
	n.exp_next = xi_game_rd16(p + PL_EXP_NEXT);
	for (int i = 0; i < 7; ++i) {
		n.stat[i] = (int16_t)xi_game_rd16(p + PL_STATS + 2 * i);
		n.bonus[i] = (int16_t)xi_game_rd16(p + PL_BONUS + 2 * i);
	}
	n.attack = (int16_t)xi_game_rd16(p + PL_ATTACK);
	n.defense = (int16_t)xi_game_rd16(p + PL_DEFENSE);
	for (int i = 0; i < 8; ++i)
		n.resist[i] = (int16_t)xi_game_rd16(p + PL_RESISTS + 2 * i);
	for (int j = 1; j <= JOBS; ++j) {
		n.level[j] = SDL_max(xi_game_job_level((uint32_t)j), 0);
		n.master[j] = SDL_max(xi_game_master_level((uint32_t)j), 0);
	}
	for (int i = 0; i < 48; ++i)
		n.combat[i] = xi_game_rd16(p + PL_COMBAT + 2 * i);
	for (int i = 0; i < 16; ++i)
		n.craft[i] = xi_game_rd16(p + PL_CRAFT + 2 * i);
	read_profile(&n, p);
	n.unity = jio_accolades(&n.accolades) != 0;
	bits = xi_game_rd16(p + PL_MERITS);
	n.merits = bits & 0x7f;
	n.limit_mode = bits >> 15 & 1;
	n.merits_max = xi_game_rd8(p + PL_MERITS_MAX);
	n.limit = xi_game_rd16(p + PL_LIMIT);
	for (int j = 1; j <= JOBS; ++j) {
		uint32_t q = p + PL_JOB_POINTS + 6 * (uint32_t)j;

		n.jp[j] = JobPoints{ xi_game_rd16(q), xi_game_rd16(q + 2),
				     xi_game_rd16(q + 4) };
	}
	if (fake())
		fake_now(&n);
	S.now = n;
}

/* A currencies page: ask once on opening, then read each new answer. */
void read_currencies(int two)
{
	Currencies *c = &S.cur[two];
	uint8_t pkt[0x200];
	uint64_t when = 0;
	size_t len;
	Uint64 now = SDL_GetTicks();
	char raw[96];

	if (!c->asked || now - c->asked >= ASK_MS) {
		if (!mods_currency_ask(two))
			return;
		c->asked = now;
	}
	len = xi_packet_last(0, two ? 0x118 : 0x113, pkt, sizeof(pkt), &when);
	if (len && when != c->when) {
		c->n = mods_currency_read(two, pkt, len, c->rows,
					  CURRENCY_ROWS);
		c->when = when;
		c->fake = false;
	} else if (!len && !c->fake && fake() && now - c->asked >= FAKE_MS) {
		fake_currencies(two);
	} else {
		return;
	}
	for (int i = 0; i < c->n; ++i) {
		c->label[i][0] = 0;
		if (mods_game_string(0xc, c->rows[i].label, raw,
				     (int)sizeof(raw)))
			game_text(raw, c->label[i], sizeof(c->label[i]));
	}
}

/* --- drawing ------------------------------------------------------------- */

const char *job_abbr(int id)
{
	const ResJob *j = id ? res_job((uint32_t)id) : NULL;

	return j && j->abbr[lang()] ? j->abbr[lang()] : "";
}

/* The page's area: x from a to b, y the cursor, scrolled. */
struct Flow {
	ImVec2 a, b;
	float y;
};

/*
 * A line: the label on the left, the value on the right, and an id to tap
 * it by (-1 none). A tapped line opens the game's window.
 */
void line(ImDrawList *dl, Flow *f, const char *label, const char *value,
	  ImU32 ink, int id, const char *tag = NULL)
{
	ImVec2 ra(f->a.x, f->y), rb(f->b.x, f->y + P(LINE_H));
	float ty = f->y + (P(LINE_H) - text_h(13)) / 2;
	float vw = (f->b.x - f->a.x) * 0.45f, right = f->b.x - P(PAD);

	if (id >= 0 && menu_list_body_pressed(&S.list_ui, id, -1))
		dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
	if (tag) {
		float tw = P(110);

		menu_list_caps(&S.list_ui, dl,
			       ImVec2(right - tw,
				      f->y + (P(LINE_H) - text_h(11)) / 2),
			       tw, DIM, tag);
		right -= tw + P(8);
	}
	mod_text(dl, false, P(13), ImVec2(f->a.x + P(PAD), ty),
		 right - vw - f->a.x - P(PAD), INK, label);
	if (value) {
		float w =
			mod_font(0)->CalcTextSizeA(P(13), FLT_MAX, 0, value).x;

		w = SDL_min(w, vw);
		mod_text(dl, false, P(13), ImVec2(right - w, ty), w, ink,
			 value);
	}
	dl->AddLine(ImVec2(f->a.x, rb.y - P(1)), ImVec2(f->b.x, rb.y - P(1)),
		    ROW_LINE, P(1));
	if (id >= 0)
		menu_list_body_spot(&S.list_ui, id, -1, ra, rb, MENU_AREA_ROWS);
	f->y += P(LINE_H);
}

/* A cell of a grid: a label in small capitals over a value. */
void cell(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *label,
	  const char *value, ImU32 ink, ImU32 edge, const char *sub = NULL,
	  ImU32 sub_ink = 0)
{
	float x = a.x + P(8), w = b.x - a.x - P(16);

	dl->AddRect(a, b, edge, 0, 0, P(1));
	menu_list_caps(&S.list_ui, dl, ImVec2(x, a.y + P(7)), w, DIM, label);
	mod_text(dl, false, P(15), ImVec2(x, b.y - P(7) - text_h(15)),
		 sub ? w * 0.6f : w, ink, value);
	if (sub && sub[0]) {
		float sw = mod_font(0)->CalcTextSizeA(P(11), FLT_MAX, 0, sub).x;

		mod_text(dl, false, P(11),
			 ImVec2(b.x - P(8) - sw, b.y - P(8) - text_h(11)), sw,
			 sub_ink, sub);
	}
}

/* n cells across the width, a row of them per call. */
float cell_w(const Flow *f, int n)
{
	return (f->b.x - f->a.x - 2 * P(PAD) - (float)(n - 1) * P(GAP)) /
	       (float)n;
}

void meter(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *label, int v,
	   int max, ImU32 ink)
{
	char t[32];
	float x = a.x + P(8), w = b.x - a.x - P(16);
	float k = max > 0 ? SDL_clamp((float)v / (float)max, 0.0f, 1.0f) : 0;

	snprintf(t, sizeof(t), "%d / %d", v, max);
	dl->AddRect(a, b, LINE, 0, 0, P(1));
	menu_list_caps(&S.list_ui, dl, ImVec2(x, a.y + P(7)), P(40), DIM,
		       label);
	mod_text(dl, false, P(13), ImVec2(x + P(40), a.y + P(7) - P(1)),
		 w - P(40), WHITE, t);
	dl->AddRectFilled(ImVec2(x, b.y - P(10) - P(BAR)),
			  ImVec2(x + w, b.y - P(10)), BAR_BG);
	dl->AddRectFilled(ImVec2(x, b.y - P(10) - P(BAR)),
			  ImVec2(x + w * k, b.y - P(10)), ink);
}

void page_status(ImDrawList *dl, Flow *f)
{
	const Now *n = &S.now;
	char v[16], s[16];
	float w;
	const char *exp = S.exp_word[0] ? S.exp_word : "EXP";

	f->y += P(PAD);
	w = cell_w(f, 4);
	{
		struct {
			const char *k;
			int v, max;
			ImU32 ink;
		} m[4] = { { "HP", n->hp, n->hp_max, HP_INK },
			   { "MP", n->mp, n->mp_max, MP_INK },
			   { "TP", n->tp, 3000, TP_INK },
			   { exp, n->exp, n->exp_next, EXP_INK } };

		for (int i = 0; i < 4; ++i) {
			float x = f->a.x + P(PAD) + (float)i * (w + P(GAP));

			meter(dl, ImVec2(x, f->y),
			      ImVec2(x + w, f->y + P(CELL_H)), m[i].k, m[i].v,
			      m[i].max, m[i].ink);
		}
	}
	f->y += P(CELL_H) + P(GAP);
	w = cell_w(f, 7);
	for (int i = 0; i < 7; ++i) {
		float x = f->a.x + P(PAD) + (float)i * (w + P(GAP));

		snprintf(v, sizeof(v), "%d", n->stat[i]);
		s[0] = 0;
		if (n->bonus[i])
			snprintf(s, sizeof(s), "%+d", n->bonus[i]);
		cell(dl, ImVec2(x, f->y), ImVec2(x + w, f->y + P(CELL_H)),
		     STATS[i], v, WHITE, LINE, s, n->bonus[i] > 0 ? UP : DOWN);
	}
	f->y += P(CELL_H) + P(GAP);
	w = cell_w(f, 2);
	snprintf(v, sizeof(v), "%d", n->attack);
	cell(dl, ImVec2(f->a.x + P(PAD), f->y),
	     ImVec2(f->a.x + P(PAD) + w, f->y + P(CELL_H)), "Attack", v, WHITE,
	     LINE);
	snprintf(v, sizeof(v), "%d", n->defense);
	cell(dl, ImVec2(f->a.x + P(PAD) + w + P(GAP), f->y),
	     ImVec2(f->a.x + P(PAD) + 2 * w + P(GAP), f->y + P(CELL_H)),
	     "Defense", v, WHITE, LINE);
	f->y += P(CELL_H) + P(GAP);
	w = cell_w(f, 8);
	for (int i = 0; i < 8; ++i) {
		float x = f->a.x + P(PAD) + (float)i * (w + P(GAP));
		ImVec2 a(x, f->y), b(x + w, f->y + P(LINE_H));

		dl->AddRect(a, b, LINE, 0, 0, P(1));
		dl->AddCircleFilled(ImVec2(x + P(12), (a.y + b.y) / 2), P(5),
				    ELEMENT_INK[i]);
		snprintf(v, sizeof(v), "%d", n->resist[i]);
		mod_text(dl, false, P(13),
			 ImVec2(x + P(24), (a.y + b.y - text_h(13)) / 2),
			 w - P(30), WHITE, v);
	}
	f->y += P(LINE_H) + P(PAD);
}

void page_profile(ImDrawList *dl, Flow *f)
{
	const Now *n = &S.now;
	char v[16];

	line(dl, f, S.title_word[0] ? S.title_word : "Title", n->title, WHITE,
	     -1);
	line(dl, f, "Nation", n->nation, WHITE, -1);
	line(dl, f, "Race", n->race, WHITE, -1);
	line(dl, f, "Home Point", n->home, WHITE, -1);
	snprintf(v, sizeof(v), "%d", n->rank);
	line(dl, f, "Rank", v, WHITE, -1);
	snprintf(v, sizeof(v), "%d", n->rank_points);
	line(dl, f, "Rank Points", v, WHITE, -1);
	if (n->tier[0]) {
		snprintf(v, sizeof(v), "%d", n->tier_points);
		line(dl, f, n->tier, v, WHITE, -1);
	}
	if (!n->monster)
		return;
	snprintf(v, sizeof(v), "%d", n->mon.mastery);
	line(dl, f, "Mastery Rank", v, WHITE, -1);
	line(dl, f, "Gladiator Rank", n->mon.rank[0] ? n->mon.rank : "-", WHITE,
	     -1);
	snprintf(v, sizeof(v), "%d", n->mon.prestige);
	line(dl, f, S.prestige_word[0] ? S.prestige_word : "Prestige", v, WHITE,
	     -1);
}

void page_levels(ImDrawList *dl, Flow *f, bool master)
{
	const Now *n = &S.now;
	float w = cell_w(f, 6);
	char v[8];

	f->y += P(PAD);
	for (int j = 1; j <= JOBS; ++j) {
		int i = j - 1, lv = master ? n->master[j] : n->level[j];
		float x = f->a.x + P(PAD) + (float)(i % 6) * (w + P(GAP));
		float y = f->y + (float)(i / 6) * (P(CELL_H) + P(GAP));
		bool main = j == n->mj, sub = j == n->sj;
		const char *tag = main ? "Main" : sub ? "Sub" : NULL;

		if (lv > 0)
			snprintf(v, sizeof(v), "%d", lv);
		else
			snprintf(v, sizeof(v), "-");
		cell(dl, ImVec2(x, y), ImVec2(x + w, y + P(CELL_H)),
		     job_abbr(j), v,
		     main || sub ? WHITE :
		     lv > 0	 ? INK :
				   FAINT,
		     main ? WHITE : LINE, master ? NULL : tag, DIM);
	}
	f->y += 4 * (P(CELL_H) + P(GAP)) + P(PAD);
}

void page_skills(ImDrawList *dl, Flow *f, const Skill *list, int count)
{
	char v[16];

	for (int i = 0; i < count; ++i) {
		uint16_t raw = S.now.combat[list[i].id];

		/* the windows leave out a skill the job cannot have */
		if ((raw & SKILL_CAPPED) && !(raw & 0x7fff))
			continue;
		snprintf(v, sizeof(v), "%d", raw & 0x7fff);
		line(dl, f, list[i].name, v,
		     raw & SKILL_CAPPED ? CAPPED :
		     raw & 0x7fff	? WHITE :
					  FAINT,
		     -1);
	}
}

void page_craft(ImDrawList *dl, Flow *f)
{
	char v[48];

	for (int i = 0; i < (int)SDL_arraysize(CRAFT); ++i) {
		uint16_t raw = S.now.craft[i];
		int rank = raw & 0x1f, level = raw >> 5 & 0x3ff;

		if (raw == CRAFT_NONE)
			continue;
		/* trdskill's "(%d)" after the rank */
		snprintf(v, sizeof(v), "%s (%d)",
			 rank < (int)SDL_arraysize(RANK) ? RANK[rank] : "",
			 level);
		line(dl, f, CRAFT[i], v,
		     raw & SKILL_CAPPED ? CAPPED :
		     level		? WHITE :
					  FAINT,
		     -1);
	}
}

void page_currencies(ImDrawList *dl, Flow *f, int two)
{
	const Currencies *c = &S.cur[two];
	char v[16];

	if (!c->n) {
		line(dl, f, "-", NULL, DIM, -1);
		return;
	}
	for (int i = 0; i < c->n; ++i) {
		if (!c->label[i][0] || !strcmp(c->label[i], " "))
			continue;
		snprintf(v, sizeof(v), "%u", (unsigned)c->rows[i].value);
		line(dl, f, c->label[i], v, WHITE, -1);
	}
}

void page_play(ImDrawList *dl, Flow *f, const char *name)
{
	float k = P(KEY_H), x = f->a.x + P(PAD);
	bool tapped = S.play_at && SDL_GetTicks() - S.play_at < TAP_MS;

	f->y += P(PAD);
	menu_list_body_key(&S.list_ui, dl, B_PLAY * 1000, -1, ImVec2(x, f->y),
			   ImVec2(x + P(160), f->y + k), name, !tapped, false,
			   MENU_AREA_ROWS);
	f->y += k + P(PAD);
	for (int i = 0; i < S.nplay; ++i) {
		mod_text(dl, false, P(13), ImVec2(x, f->y), f->b.x - x - P(PAD),
			 WHITE, S.play[i]);
		f->y += text_h(13) + P(6);
	}
}

/* Rows that open the game's window: the Status list's row for the page. */
void page_game(ImDrawList *dl, Flow *f, const char *const *rows, int n)
{
	for (int i = 0; i < n; ++i)
		line(dl, f, rows[i], NULL, WHITE, B_GAME * 1000 + i,
		     "Game window");
}

void page_merit(ImDrawList *dl, Flow *f, const char *name)
{
	const Now *n = &S.now;
	char v[32];
	/* merit1's rows */
	static const char *const ROWS[] = { "Categories", "Mode Switch" };

	snprintf(v, sizeof(v), "%d / %d", n->merits, n->merits_max);
	line(dl, f, name, v, WHITE, -1);
	snprintf(v, sizeof(v), "%d", n->limit);
	line(dl, f, "Limit Points", v, WHITE, -1);
	line(dl, f, "Mode", n->limit_mode ? "Limit Points" : "EXP", GOLD, -1);
	f->y += P(PAD);
	page_game(dl, f, ROWS, (int)SDL_arraysize(ROWS));
}

void page_jp(ImDrawList *dl, Flow *f)
{
	const Now *n = &S.now;
	char v[48];
	int shown = 0;

	for (int j = 1; j <= JOBS; ++j) {
		const JobPoints *p = &n->jp[j];

		if (!p->cp && !p->jp && !p->spent && j != n->mj)
			continue;
		snprintf(v, sizeof(v), "JP %d  Spent %d", p->jp, p->spent);
		line(dl, f, job_abbr(j), v, j == n->mj ? WHITE : INK,
		     B_GAME * 1000 + shown++, "Game window");
	}
}

void page(ImDrawList *dl, Flow *f, const char *const *names, int nn)
{
	const char *name = S.page > 0 && S.page - 1 < nn ? names[S.page - 1] :
							   "";

	switch (S.page) {
	case P_STATUS:
		page_status(dl, f);
		break;
	case P_PROFILE:
		page_profile(dl, f);
		break;
	case P_JOBS:
	case P_MASTER:
		page_levels(dl, f, S.page == P_MASTER);
		break;
	case P_COMBAT:
		page_skills(dl, f, COMBAT, (int)SDL_arraysize(COMBAT));
		break;
	case P_MAGIC:
		page_skills(dl, f, MAGIC, (int)SDL_arraysize(MAGIC));
		break;
	case P_CRAFT:
		page_craft(dl, f);
		break;
	case P_CUR:
	case P_CUR2:
		page_currencies(dl, f, S.page == P_CUR2);
		break;
	case P_UNITY: {
		/* ut_menu's rows */
		static const char *const ROWS[] = { "Unity Info",
						    "Ranking Info",
						    "Unity Lists" };
		char v[32];

		/* ut_point's figure, its most a constant of the game's */
		if (S.now.unity && S.accolades_word[0]) {
			snprintf(v, sizeof(v), "%u/99999", S.now.accolades);
			line(dl, f, S.accolades_word, v, WHITE, -1);
			f->y += P(PAD);
		}

		page_game(dl, f, ROWS, (int)SDL_arraysize(ROWS));
		break;
	}
	case P_PLAY:
		page_play(dl, f, name);
		break;
	case P_MERIT:
		page_merit(dl, f, name);
		break;
	case P_JP:
		page_jp(dl, f);
		break;
	default:
		page_game(dl, f, &name, 1);
		break;
	}
}

/* The page's name and the game's help line for it. */
float top_bar(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *name,
	      const char *help)
{
	float y = a.y + P(8), w = b.x - a.x - 2 * P(PAD), h;

	mod_text(dl, true, P(15), ImVec2(a.x + P(PAD), y), w, WHITE, name);
	y += text_h(15) + P(4);
	dl->AddText(mod_font(0), P(12), ImVec2(a.x + P(PAD), y), DIM, help,
		    NULL, w);
	h = mod_font(0)->CalcTextSizeA(P(12), FLT_MAX, w, help).y;
	y += h + P(8);
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), LINE, P(1));
	return y;
}

bool game_page(int p)
{
	return p == P_UNITY || p == P_JP || p == P_TRUST;
}

/* A page with one row and nothing else: its entry opens the game window. */
bool direct_page(int p)
{
	return p == P_TRUST;
}

void pick(int p)
{
	if (p < 0 || p >= STAT_PAGES)
		p = P_STATUS;
	S.page = p;
	S.content = 0;
	if (p == P_CUR || p == P_CUR2)
		S.cur[p == P_CUR2].asked = 0;
	menu_list_rows_top(&S.list_ui);
}

} // namespace

bool stat_ready(void)
{
	return xi_game_char() && xi_game_player();
}

void stat_open(int page)
{
	static bool opened;

	menu_list_reset(&S.list_ui);
	if (page < 0)
		page = opened ? S.page : P_STATUS;
	opened = true;
	pick(page);
	stat_frame();
}

void stat_close(void)
{
	S.play_at = 0;
	menu_list_reset(&S.list_ui);
}

void stat_frame(void)
{
	read_now();
	if (S.page == P_CUR || S.page == P_CUR2)
		read_currencies(S.page == P_CUR2);
	if (S.play_at && SDL_GetTicks() - S.play_at >= PLAY_MS)
		S.play_at = 0;
}

void stat_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt,
	       const char *const *names, const char *const *helps, int n)
{
	MenuListView v;
	const char *name, *help;
	float y, scroll;
	Flow f;

	S.side[0] = "Status";
	S.side_tags[0] = "";
	for (int i = 1; i < STAT_PAGES; ++i) {
		S.side[i] = i - 1 < n ? names[i - 1] : "";
		S.side_tags[i] = game_page(i) ? "Game" : "";
	}
	name = S.side[S.page];
	/* the main menu's help line for its Status row */
	help = S.page ? (S.page - 1 < n ? helps[S.page - 1] : "") :
			"View status.";
	if (S.page)
		snprintf(S.crumb, sizeof(S.crumb), "Menu / Status / %s", name);
	else
		snprintf(S.crumb, sizeof(S.crumb), "Menu / Status");
	v.crumb = S.crumb;
	v.title = "Status";
	v.side_title = "Status";
	v.side = S.side;
	v.nside = STAT_PAGES;
	v.side_lit = S.page;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = S.side_tags;
	v.side_warn = 0;
	v.body = true;
	menu_list_draw(&S.list_ui, dl, a, b, pt, &v);
	a = S.list_ui.body_a;
	b = S.list_ui.body_b;
	y = top_bar(dl, a, b, name, help);
	if (!S.now.ok) {
		mod_text(dl, false, P(13), ImVec2(a.x + P(PAD), y + P(PAD)),
			 b.x - a.x, DIM, "-");
		return;
	}
	scroll = menu_list_body_area(&S.list_ui, MENU_AREA_ROWS, ImVec2(a.x, y),
				     b, S.content, false);
	f.a = ImVec2(a.x, y);
	f.b = b;
	f.y = y - scroll;
	dl->PushClipRect(ImVec2(a.x, y), b, true);
	page(dl, &f, names, n);
	dl->PopClipRect();
	S.content = f.y + scroll - y;
	menu_list_body_scrollbar(&S.list_ui, dl, MENU_AREA_ROWS);
}

int stat_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list_ui, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return STAT_BACK;
	case MENU_TAP_CLOSE:
		return STAT_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < STAT_PAGES && direct_page(i)) {
			S.go = i;
			return STAT_GAME;
		}
		if (i >= 0 && i < STAT_PAGES && i != S.page) {
			pick(i);
			stat_frame();
		}
		return STAT_STAY;
	case MENU_TAP_BODY:
		if (i / 1000 == B_GAME) {
			S.go = S.page;
			return STAT_GAME;
		}
		if (i / 1000 == B_PLAY) {
			/*
			 * statcom2's row passes the same line and mode straight
			 * to the game's parser (0x1014a37d).
			 */
			S.nplay = 0;
			S.play_at = SDL_GetTicks();
			xi_chat_queue_game(0, "/playtime");
		}
		return STAT_STAY;
	default:
		return STAT_STAY;
	}
}

void stat_chat(int mode, const char *text)
{
	char line[160];

	if (!S.play_at || S.nplay >= (int)SDL_arraysize(S.play))
		return;
	/* what players say is not the answer */
	if ((mode >= 1 && mode <= 15) || mode == 26 || mode == 27 ||
	    (mode >= 212 && mode <= 220))
		return;
	game_text(text, line, sizeof(line));
	if (!line[0])
		return;
	snprintf(S.play[S.nplay++], sizeof(S.play[0]), "%s", line);
}

int stat_page(void)
{
	return S.page;
}

int stat_go(void)
{
	return S.go;
}

bool stat_direct(int page)
{
	return page >= 0 && page < STAT_PAGES && direct_page(page);
}
