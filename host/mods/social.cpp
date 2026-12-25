/*
 * Search and Friend List: the main menu mod's screens for them.
 *
 * Search builds a /search command from chips that stack, runs it, and
 * draws the results in place of the game's window, which stays hidden
 * (blocks.c). The chips are the command's own conditions; the job is one,
 * as the command takes one. The Name field types into the game's input
 * line, after the command, so Enter there runs the search too. A result's
 * card has the game's actions for it: Tell, Request, Cancel Request, Send
 * Message and Invite.
 *
 * Friend List reads the game's list: online friends first, then away,
 * then the rest. Your online status is one tap. Tell, Send Message and
 * View Messages run the game's own; the Messages tab opens Messages.
 *
 * Messages has four tabs:
 *  - Tells: the tells this session, by who they are with. Reply, Search,
 *    Invite and Blacklist act on that person.
 *  - Messages: the friends with PlayOnline messages. The messages
 *    themselves stay in the game's viewer, which only it can fill.
 *  - Linkshell: each linkshell's message, which the game prints to the
 *    log on request.
 *  - Blocked: the blacklist, read from the game, and the Mute List, which
 *    comes back as search results.
 *
 * XI_MODS_FAKE_SEARCH=1, XI_MODS_FAKE_FRIENDS=1 and XI_MODS_FAKE_MESSAGES=1
 * fill the screens with samples for testing the layout. Their actions do
 * nothing.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/chat.h"
#include "../svc/game.h"
#include "host.h"
#include "mods.h"
#include "../svc/res.h"
#include "social.hpp"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* points */
const float HEAD_H = 44, GAP = 6, CHIP_H = 44, KEY_H = 44, ROW_H = 50, PAD = 14,
	    DRAG = 8, BACK_W = 88, CLOSE_W = 80;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    DIVIDER = IM_COL32(34, 34, 34, 255),
	    BOX = IM_COL32(10, 10, 10, 230), LIT = IM_COL32(38, 38, 38, 255),
	    INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    FAINT = IM_COL32(107, 107, 107, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    BLACK = IM_COL32(0, 0, 0, 255),
	    GREEN = IM_COL32(127, 209, 139, 255),
	    AMBER = IM_COL32(224, 192, 96, 255),
	    BLUE = IM_COL32(143, 180, 255, 255),
	    OFF = IM_COL32(68, 68, 68, 255);

/* Result flags: the icons the game's result rows draw (0x1020bf00). */
enum : uint32_t {
	RF_MENTOR = 0x1,
	RF_SEEKING = 0x8020, /* INV */
	RF_AWAY = 0x100,
	RF_KNOCK = 0x400, /* Tell becomes Knock, which we leave out */
	RF_REQUEST = 0x10000000, /* requesting to join */
};

enum Kind {
	SP_NONE,
	SP_BACK,
	SP_CLOSE,
	SP_NAME,
	SP_SEARCH,
	SP_COMMENT,
	SP_CHIP,
	SP_OPT,
	SP_STEP, /* i: bound * 4 + step */
	SP_CLEAR,
	SP_ROW,
	SP_ACT,
	SP_TAB,
	SP_STATUS,
	SP_ADD,
	SP_VIEW, /* Blocked's Blacklist or Mute List */
	SP_YES,
	SP_NO,
};

struct Spot {
	int kind, i;
	ImVec2 a, b;
};

/* --- the chips ----------------------------------------------------------- */

enum ChipType { CT_FLAG, CT_PICK, CT_RANGE };

struct Opt {
	const char *label, *token;
};

/*
 * A condition of the /search command (2026-12-03 0x10105140): a flag word,
 * a keyword and one of its values, or a keyword and a range "lo-hi".
 */
struct ChipDef {
	const char *label;
	int type;
	const char *token; /* the flag, or the keyword before a value */
	const Opt *opts;
	int nopts;
	int min, max; /* a range's bounds */
};

const Opt AREAS[] = {
	{ "Current region", "REGION" },
	{ "All areas", "ALL" },
};

/* The command's job table, in the game's order. */
const Opt JOBS[] = {
	{ "WAR", "WAR" }, { "MNK", "MNK" }, { "WHM", "WHM" }, { "BLM", "BLM" },
	{ "RDM", "RDM" }, { "THF", "THF" }, { "PLD", "PLD" }, { "DRK", "DRK" },
	{ "BST", "BST" }, { "BRD", "BRD" }, { "RNG", "RNG" }, { "SAM", "SAM" },
	{ "NIN", "NIN" }, { "DRG", "DRG" }, { "SMN", "SMN" }, { "BLU", "BLU" },
	{ "COR", "COR" }, { "PUP", "PUP" }, { "DNC", "DNC" }, { "SCH", "SCH" },
	{ "GEO", "GEO" }, { "RUN", "RUN" },
};

const Opt RACES[] = {
	{ "Hume", "HUME" },	    { "Elvaan", "ELVAAN" },
	{ "Tarutaru", "TARUTARU" }, { "Mithra", "MITHRA" },
	{ "Galka", "GALKA" },
};

const Opt NATIONS[] = {
	{ "San d'Oria", "SANDORIA" },
	{ "Bastok", "BASTOK" },
	{ "Windurst", "WINDURST" },
};

#define OPTS(o) o, (int)SDL_arraysize(o), 0, 0

const ChipDef CHIPS[] = {
	{ "Area", CT_PICK, NULL, OPTS(AREAS) },
	{ "Job", CT_PICK, "JOB", OPTS(JOBS) },
	{ "Level", CT_RANGE, "LEVEL", NULL, 0, 1, 99 },
	{ "Race", CT_PICK, "RACE", OPTS(RACES) },
	{ "Country", CT_PICK, "HOME", OPTS(NATIONS) },
	{ "Rank", CT_RANGE, "RANK", NULL, 0, 1, 10 },
	{ "Master Level", CT_RANGE, "MLEVEL", NULL, 0, 1, 50 },
	{ "Seeking Party", CT_FLAG, "INV", NULL, 0, 0, 0 },
	{ "Request", CT_FLAG, "REC", NULL, 0, 0, 0 },
	{ "Away", CT_FLAG, "AWAY", NULL, 0, 0, 0 },
	{ "Friend", CT_FLAG, "FRIEND", NULL, 0, 0, 0 },
	{ "Linkshell", CT_FLAG, "LINKSHELL", NULL, 0, 0, 0 },
	{ "Linkshell 2", CT_FLAG, "LINKSHELL2", NULL, 0, 0, 0 },
	{ "Unity", CT_FLAG, "UNITY", NULL, 0, 0, 0 },
	{ "Ballista", CT_FLAG, "BALLISTA", NULL, 0, 0, 0 },
};

#undef OPTS

enum { NCHIPS = (int)SDL_arraysize(CHIPS), MAX_RESULTS = 256 };

/* The card's actions, in the game's order on screen. */
enum Act {
	A_TELL,
	A_REQUEST,
	A_CANCEL,
	A_SEND,
	A_INVITE,
	A_VIEW, /* the friend's messages */
};

const char *const ACT_NAMES[] = {
	"Tell",		"Request", "Cancel Request",
	"Send Message", "Invite",  "View Messages",
};

/* Messages' tabs and actions. */
enum MsgTab { MT_TELLS, MT_MAIL, MT_LS, MT_BLOCKED, MT_COUNT };

const char *const MT_NAMES[MT_COUNT] = { "Tells", "Messages", "Linkshell",
					 "Blocked" };

enum MsgAct {
	M_REPLY,
	M_SEARCH,
	M_INVITE,
	M_BLACKLIST,
	M_VIEW,
	M_DISPLAY,
	M_DELETE,
	M_ADD,
};

const char *const M_NAMES[] = {
	"Reply",	 "Search",  "Invite", "Blacklist",
	"View Messages", "Display", "Delete", "Add",
};

/* The linkshells, and the commands that show their messages. */
const char *const LS_NAMES[2] = { "Linkshell", "Linkshell 2" };
const char *const LS_CMDS[2] = { "/lsmes", "/ls2mes" };

/* --- state --------------------------------------------------------------- */

struct Search {
	bool on[NCHIPS];
	int pick[NCHIPS], lo[NCHIPS], hi[NCHIPS];
	int open_chip = -1; /* its picker shows */
	char name[17];
	bool typing; /* the input line we opened is still open */
	int type_wait; /* frames left for that line to open */
	int pending; /* frames left to wait for results */
	bool saw_busy, searched;
	mod_search_row rows[MAX_RESULTS];
	int nrows, cut, sel = -1;
};

struct Friends {
	mod_friend list[200];
	int order[200];
	int n, online, sel = -1;
	int status = -1;
};

enum { TELL_LINES = 30, THREADS = 32, BLOCKED = 300, MUTED = 64 };

struct TellLine {
	bool out; /* one you sent */
	char text[200];
};

/* The tells with one person, oldest first in a ring. */
struct Thread {
	char name[17];
	TellLine lines[TELL_LINES];
	int head, count, unread;
	uint64_t last;
};

struct Messages {
	int tab = MT_TELLS;
	Thread th[THREADS];
	int nth, order[THREADS], sel = -1;
	int mail_sel = -1; /* in the friend list */
	int ls_sel = 0;
	int view; /* Blocked: 0 the blacklist, 1 the Mute List */
	mod_name black[BLOCKED];
	int nblack, bsel = -1; /* none until the game has loaded it */
	mod_search_row muted[MUTED];
	int nmuted, msel = -1;
	int mute_wait; /* frames left for the Mute List to come */
	bool mute_busy, mute_hide;
	bool ask; /* Remove from the Mute list? */
};

struct St {
	int screen = -1;
	/* the screens Back goes to inside this file, last on top */
	int back[4], depth = 0;
	bool fake[3];
	Search s;
	Friends f;
	Messages m;
	/* the list's scroll; drags in the list area move it */
	float scroll = 0, scroll_max = 0;
	ImVec2 list_a, list_b;
	/* the held pointer */
	int held = -1;
	bool dragging = false, in_list = false;
	float y0 = 0, scroll0 = 0;
	Spot press = {};
	/* this frame's layout */
	Spot spots[192];
	int nspots = 0;
	float pt = 1;
} S;

int lang(void)
{
	return xi_game_language() == 0 ? 1 : 0;
}

const char *zone_name(int id)
{
	const ResZone *z = id > 0 ? res_zone((uint32_t)id) : NULL;

	return z && z->name[lang()] ? z->name[lang()] : "";
}

bool env_on(const char *name)
{
	const char *v = getenv(name);

	return v && v[0] && strcmp(v, "0") != 0;
}

/* --- samples ------------------------------------------------------------- */

void fake_results(void)
{
	static const struct {
		const char *name;
		int zone;
		uint32_t flags;
	} R[] = {
		{ "Aerith", 246, RF_SEEKING },
		{ "Belgarion", 245, RF_SEEKING },
		{ "Corvina", 126, RF_SEEKING },
		{ "Dhalmel", 246, RF_AWAY },
		{ "Esperanza", 244, RF_SEEKING },
		{ "Faolan", 245, RF_MENTOR },
		{ "Galen", 244, RF_REQUEST },
		{ "Hestia", 126, 0 },
	};
	Search *s = &S.s;

	s->nrows = (int)SDL_arraysize(R);
	for (int i = 0; i < s->nrows; ++i) {
		mod_search_row *r = &s->rows[i];

		memset(r, 0, sizeof(*r));
		snprintf(r->name, sizeof(r->name), "%s", R[i].name);
		r->id = 0x1000 + (uint32_t)i;
		r->zone = R[i].zone;
		r->flags = R[i].flags;
	}
	s->cut = 1;
	s->sel = 0;
	s->searched = true;
}

void fake_friends(void)
{
	static const struct {
		const char *handle, *name;
		int state, zone;
	} F[] = {
		{ "Aerith", "Aerith", MOD_FRIEND_ONLINE, 246 },
		{ "Belgarion", "Belgarion", MOD_FRIEND_ONLINE, 245 },
		{ "Dhalmel", "", MOD_FRIEND_AWAY, -1 },
		{ "Corvina", "Corvina", MOD_FRIEND_ONLINE, 126 },
		{ "Esperanza", "", MOD_FRIEND_OFFLINE, -1 },
		{ "Faolan", "", MOD_FRIEND_OFFLINE, -1 },
	};
	Friends *f = &S.f;

	f->n = (int)SDL_arraysize(F);
	for (int i = 0; i < f->n; ++i) {
		mod_friend *r = &f->list[i];

		memset(r, 0, sizeof(*r));
		snprintf(r->handle, sizeof(r->handle), "%s", F[i].handle);
		snprintf(r->name, sizeof(r->name), "%s", F[i].name);
		r->state = F[i].state;
		r->zone = F[i].zone;
		r->tell = r->name[0] != 0;
		r->mail = i == 1;
	}
	f->status = f->status < 0 ? 0 : f->status;
}

void add_tell(const char *name, bool out, const char *text);

void fake_messages(void)
{
	static const char *const BLACK[] = { "Lagoon", "Spammer" };
	Messages *m = &S.m;

	if (!m->nth) {
		add_tell("Aerith", false, "Are you free for a run tonight?");
		add_tell("Aerith", true, "Sure, after dinner.");
		add_tell("Aerith", false,
			 "Great, meet at the Chocobo stables.");
		add_tell("Corvina", false, "Thanks for the help earlier!");
	}
	m->nblack = (int)SDL_arraysize(BLACK);
	for (int i = 0; i < m->nblack; ++i)
		snprintf(m->black[i].name, sizeof(m->black[i].name), "%s",
			 BLACK[i]);
	m->nmuted = 1;
	memset(&m->muted[0], 0, sizeof(m->muted[0]));
	snprintf(m->muted[0].name, sizeof(m->muted[0].name), "Noisybard");
	if (!S.f.n)
		fake_friends();
}

/* --- search -------------------------------------------------------------- */

void add(char *out, size_t cap, const char *t)
{
	size_t n = strlen(out);

	if (n && n + 1 < cap && out[n - 1] != ' ')
		out[n++] = ' ', out[n] = 0;
	snprintf(out + n, cap - n, "%s", t);
}

/* "/search <conditions> ", ready for a name. */
void command(char *out, size_t cap)
{
	const Search *s = &S.s;
	char t[32];

	snprintf(out, cap, "/search");
	for (int c = 0; c < NCHIPS; ++c) {
		const ChipDef *d = &CHIPS[c];

		if (!s->on[c])
			continue;
		if (d->type == CT_FLAG) {
			add(out, cap, d->token);
		} else if (d->type == CT_PICK) {
			if (d->token)
				add(out, cap, d->token);
			add(out, cap, d->opts[s->pick[c]].token);
		} else {
			snprintf(t, sizeof(t), "%s %d-%d", d->token, s->lo[c],
				 s->hi[c]);
			add(out, cap, t);
		}
	}
	add(out, cap, "");
}

/* What the chip shows after its label. */
void chip_value(int c, char *out, size_t cap)
{
	const Search *s = &S.s;
	const ChipDef *d = &CHIPS[c];

	out[0] = 0;
	if (!s->on[c])
		return;
	if (d->type == CT_PICK)
		snprintf(out, cap, "%s", d->opts[s->pick[c]].label);
	else if (d->type == CT_RANGE)
		snprintf(out, cap, "%d-%d", s->lo[c], s->hi[c]);
}

void start_wait(int frames)
{
	S.s.pending = frames;
	S.s.saw_busy = false;
}

void run_search(void)
{
	char cmd[256];

	S.s.searched = true;
	if (S.fake[SOCIAL_SEARCH]) {
		fake_results();
		return;
	}
	command(cmd, sizeof(cmd));
	add(cmd, sizeof(cmd), S.s.name);
	mods_search_close();
	xi_chat_queue(1, cmd);
	start_wait(600);
}

/* The line we open: the command, then what is typed of the name. */
void typed_line(char *out, size_t cap)
{
	command(out, cap);
	snprintf(out + strlen(out), cap - strlen(out), "%s", S.s.name);
}

void open_name(void)
{
	char line[256];

	if (S.fake[SOCIAL_SEARCH] || xi_chat_typing())
		return;
	mods_search_close();
	typed_line(line, sizeof(line));
	S.s.typing = mods_chat_open(line) != 0;
	S.s.type_wait = 30;
}

/* A chip changed: the line being typed follows it. */
void chips_changed(void)
{
	char line[256];

	if (!S.s.typing || !xi_chat_typing())
		return;
	typed_line(line, sizeof(line));
	xi_chat_set_input(line);
}

/* The name is what follows the command in the input line. */
void follow_typing(void)
{
	Search *s = &S.s;
	char line[256], cmd[256];
	size_t n;

	if (!s->typing)
		return;
	if (!xi_chat_typing() && s->type_wait > 0) {
		--s->type_wait;
		return;
	}
	if (!xi_chat_typing()) {
		/* Enter ran it, or Escape dropped it: wait a little to see */
		s->typing = false;
		start_wait(120);
		return;
	}
	s->type_wait = 0;
	if (!xi_chat_input(line, sizeof(line)))
		return;
	command(cmd, sizeof(cmd));
	n = strlen(cmd);
	if (!strncmp(line, cmd, n))
		snprintf(s->name, sizeof(s->name), "%s", line + n);
}

void take_results(void)
{
	Search *s = &S.s;
	int total;

	s->nrows = mods_search_results(s->rows, MAX_RESULTS, &total, &s->cut);
	s->sel = s->nrows ? 0 : -1;
	S.scroll = 0;
	s->searched = true;
	mods_search_close();
}

void search_frame(void)
{
	Search *s = &S.s;
	bool busy;

	if (S.fake[SOCIAL_SEARCH])
		return;
	follow_typing();
	if (!s->pending)
		return;
	busy = mods_search_busy() != 0;
	if (busy) {
		s->saw_busy = true;
		s->searched = true;
	}
	if (s->saw_busy && !busy) {
		take_results();
		s->pending = 0;
	} else if (--s->pending == 0 && mods_search_window()) {
		take_results();
	}
}

/* --- friends ------------------------------------------------------------- */

void friends_frame(void)
{
	Friends *f = &S.f;
	int k = 0;

	if (!S.fake[SOCIAL_FRIENDS]) {
		f->n = mods_friends(f->list, (int)SDL_arraysize(f->list));
		f->status = mods_online_status();
	}
	/* online, then away, then the rest, each in the list's order */
	f->online = 0;
	for (int st = MOD_FRIEND_ONLINE; st <= MOD_FRIEND_OFFLINE; ++st)
		for (int i = 0; i < f->n; ++i)
			if (f->list[i].state == st)
				f->order[k++] = i;
	for (int i = 0; i < f->n; ++i)
		if (f->list[i].state != MOD_FRIEND_OFFLINE)
			++f->online;
	if (f->sel >= f->n)
		f->sel = f->n ? 0 : -1;
}

/* --- messages ------------------------------------------------------------ */

bool is_name(const char *t)
{
	size_t n = strlen(t);

	for (size_t i = 0; i < n; ++i)
		if (!SDL_isalpha((unsigned char)t[i]))
			return false;
	return n >= 3 && n <= 15;
}

int find_thread(const char *name)
{
	for (int i = 0; i < S.m.nth; ++i)
		if (!SDL_strcasecmp(S.m.th[i].name, name))
			return i;
	return -1;
}

/* The thread for name, made if new; a full list drops the oldest. */
int thread_for(const char *name)
{
	Messages *m = &S.m;
	int i = find_thread(name), old = 0;

	if (i >= 0)
		return i;
	if (m->nth < THREADS) {
		i = m->nth++;
	} else {
		for (int k = 1; k < m->nth; ++k)
			if (m->th[k].last < m->th[old].last)
				old = k;
		i = old;
		if (m->sel == i)
			m->sel = -1;
	}
	memset(&m->th[i], 0, sizeof(m->th[i]));
	snprintf(m->th[i].name, sizeof(m->th[i].name), "%s", name);
	return i;
}

bool reading(int i)
{
	return S.screen == SOCIAL_MESSAGES && S.m.tab == MT_TELLS &&
	       S.m.sel == i;
}

void add_tell(const char *name, bool out, const char *text)
{
	int i = thread_for(name);
	Thread *t = &S.m.th[i];
	TellLine *l = &t->lines[t->head];

	l->out = out;
	snprintf(l->text, sizeof(l->text), "%s", text);
	t->head = (t->head + 1) % TELL_LINES;
	t->count = SDL_min(t->count + 1, (int)TELL_LINES);
	t->last = SDL_GetTicksNS();
	if (!out && !reading(i))
		++t->unread;
}

/* The n-th newest line of a thread, 0 the newest. */
const TellLine *tell_at(const Thread *t, int n)
{
	return &t->lines[((t->head - 1 - n) % TELL_LINES + TELL_LINES) %
			 TELL_LINES];
}

/* Newest first. */
void order_threads(void)
{
	Messages *m = &S.m;

	for (int i = 0; i < m->nth; ++i)
		m->order[i] = i;
	for (int i = 1; i < m->nth; ++i)
		for (int k = i; k > 0 && m->th[m->order[k]].last >
						 m->th[m->order[k - 1]].last;
		     --k) {
			int t = m->order[k];

			m->order[k] = m->order[k - 1];
			m->order[k - 1] = t;
		}
}

/*
 * The Mute List is the /mutelist command's answer, which the game puts in
 * its search results window. That window stays hidden while it shows here.
 */
void load_muted(void)
{
	Messages *m = &S.m;

	m->nmuted = 0;
	m->msel = -1;
	m->ask = false;
	if (S.fake[SOCIAL_MESSAGES]) {
		fake_messages();
		return;
	}
	mods_search_close();
	mods_search_hide(1);
	m->mute_hide = true;
	xi_chat_queue(1, "/mutelist");
	m->mute_wait = 600;
	m->mute_busy = false;
}

/* Only an answer: without permission the game prints a line instead. */
void muted_frame(void)
{
	Messages *m = &S.m;
	int total, cut;
	bool busy;

	if (!m->mute_wait)
		return;
	busy = mods_search_busy() != 0;
	if (busy)
		m->mute_busy = true;
	if (m->mute_busy && !busy && mods_search_window()) {
		m->nmuted = mods_search_results(m->muted, MUTED, &total, &cut);
		m->msel = m->nmuted ? 0 : -1;
		m->mute_wait = 0;
		mods_search_close();
	} else if (--m->mute_wait == 0) {
		mods_search_close();
	}
}

void unhide_results(void)
{
	if (!S.m.mute_hide)
		return;
	mods_search_close();
	mods_search_hide(0);
	S.m.mute_hide = false;
	S.m.mute_wait = 0;
}

void messages_frame(void)
{
	Messages *m = &S.m;
	bool fake = S.fake[SOCIAL_MESSAGES];
	int n;

	order_threads();
	if (m->sel < 0 && m->nth)
		m->sel = m->order[0];
	if (m->tab == MT_TELLS && m->sel >= 0)
		m->th[m->sel].unread = 0;
	if (m->tab == MT_MAIL && !fake)
		friends_frame();
	if (m->tab != MT_BLOCKED || fake)
		return;
	if (m->view == 1) {
		muted_frame();
		return;
	}
	n = mods_blacklist(m->black, BLOCKED);
	m->nblack = SDL_max(n, 0);
	if (m->bsel >= m->nblack)
		m->bsel = m->nblack ? 0 : -1;
	if (m->bsel < 0 && m->nblack)
		m->bsel = 0;
}

/* The friends with messages, in the list's order. */
int mail_rows(int *out, int cap)
{
	const Friends *f = &S.f;
	int n = 0;

	for (int i = 0; i < f->n && n < cap; ++i)
		if (f->list[i].mail)
			out[n++] = i;
	return n;
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(int kind, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)SDL_arraysize(S.spots))
		S.spots[S.nspots++] = Spot{ kind, i, a, b };
}

bool pressed(int kind, int i)
{
	return S.held >= 0 && !S.dragging && S.press.kind == kind &&
	       S.press.i == i;
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

float text_w(bool bold, float size, const char *t)
{
	return mod_font(bold)->CalcTextSizeA(P(size), FLT_MAX, 0, t).x;
}

/* Small capitals, for labels. */
void caps(ImDrawList *dl, ImVec2 at, float w, ImU32 col, const char *t,
	  bool centre = false)
{
	char up[64];
	size_t i = 0;

	for (; t[i] && i + 1 < sizeof(up); ++i)
		up[i] = (char)SDL_toupper((unsigned char)t[i]);
	up[i] = 0;
	mod_text(dl, true, P(11), at, w, col, up, centre);
}

void key(ImDrawList *dl, int kind, int i, ImVec2 a, ImVec2 b, const char *t,
	 bool lit = false, bool grey = false)
{
	float cy = (a.y + b.y) / 2;

	dl->AddRectFilled(a, b,
			  lit			    ? MOD_KEY_LIT :
			  !grey && pressed(kind, i) ? MOD_KEY_BG_DOWN :
						      MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	caps(dl, ImVec2(a.x + P(4), cy - text_h(11) / 2), b.x - a.x - P(8),
	     lit  ? MOD_TEXT_DARK :
	     grey ? FAINT :
		    WHITE,
	     t, true);
	if (!grey)
		spot(kind, i, a, b);
}

/* A back chevron key, as the menu list draws it. */
void back_key(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float cx = a.x + P(12), cy = (a.y + b.y) / 2;
	ImVec2 pts[3] = { ImVec2(cx + P(5), cy - P(5)), ImVec2(cx, cy),
			  ImVec2(cx + P(5), cy + P(5)) };

	dl->AddRectFilled(a, b,
			  pressed(SP_BACK, 0) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddPolyline(pts, 3, WHITE, 0, P(1.5f));
	caps(dl, ImVec2(cx + P(10), cy - text_h(11) / 2), b.x - cx - P(18),
	     WHITE, "Back", true);
	spot(SP_BACK, 0, a, b);
}

/* The list column: sets its area and clamps its scroll. */
void list_area(ImVec2 a, ImVec2 b, float content)
{
	S.list_a = a;
	S.list_b = b;
	S.scroll_max = SDL_max(0.0f, content - (b.y - a.y));
	S.scroll = SDL_clamp(S.scroll, 0.0f, S.scroll_max);
}

void scrollbar(ImDrawList *dl)
{
	ImVec2 a = S.list_a, b = S.list_b;
	float view = b.y - a.y, h, y;

	if (S.scroll_max <= 0 || view <= 0)
		return;
	h = SDL_max(view * view / (view + S.scroll_max), P(24));
	y = a.y + (view - h) * S.scroll / S.scroll_max;
	dl->AddRectFilled(ImVec2(b.x - P(6), y), ImVec2(b.x - P(3), y + h),
			  FAINT, P(1.5f));
}

/* A row's spot, only where the row shows. */
void row_spot(int i, ImVec2 a, ImVec2 b)
{
	a.y = SDL_max(a.y, S.list_a.y);
	b.y = SDL_min(b.y, S.list_b.y);
	if (a.y < b.y)
		spot(SP_ROW, i, a, b);
}

void dot(ImDrawList *dl, ImVec2 c, ImU32 col)
{
	dl->AddCircleFilled(c, P(5), col);
}

/* Header keys from the right: Close, then the ones given. Returns the x
 * left of them. */
float close_key(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	key(dl, SP_CLOSE, 0, ImVec2(b.x - P(CLOSE_W), a.y),
	    ImVec2(b.x, a.y + P(HEAD_H)), "Close");
	return b.x - P(CLOSE_W) - P(GAP);
}

/* The box under the header, split into the list and the card. */
void body(ImDrawList *dl, ImVec2 a, ImVec2 b, float *split)
{
	dl->AddRectFilled(a, b, BOX);
	dl->AddRect(a, b, LINE, 0, 0, P(1));
	*split = a.x + (b.x - a.x) * 0.58f;
	dl->AddLine(ImVec2(*split, a.y), ImVec2(*split, b.y), LINE, P(1));
}

/* The card's keys, stacked from y. */
void card_keys(ImDrawList *dl, float x0, float x1, float y, const int *acts,
	       const bool *grey, int n)
{
	for (int i = 0; i < n; ++i, y += P(KEY_H) + P(GAP))
		key(dl, SP_ACT, acts[i], ImVec2(x0, y),
		    ImVec2(x1, y + P(KEY_H)), ACT_NAMES[acts[i]], false,
		    grey[i]);
}

/* --- search drawing ------------------------------------------------------ */

ImU32 result_colour(uint32_t f)
{
	return f & RF_SEEKING ? GREEN :
	       f & RF_AWAY    ? AMBER :
	       f & RF_MENTOR  ? BLUE :
				INK;
}

/* The result's state, by the icons the game draws for it. */
const char *result_flag(uint32_t f)
{
	return f & RF_SEEKING ? "Seeking party" :
	       f & RF_REQUEST ? "Requesting to join" :
	       f & RF_AWAY    ? "Away" :
	       f & RF_MENTOR  ? "Mentor" :
				"";
}

void draw_name_field(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Search *s = &S.s;
	bool lit = s->typing;
	float cy = (a.y + b.y) / 2, th = text_h(14);
	char t[24];

	dl->AddRectFilled(a, b,
			  pressed(SP_NAME, 0) ? MOD_KEY_BG_DOWN : MOD_KEY_BG);
	dl->AddRect(a, b, lit ? WHITE : MOD_KEY_EDGE, 0, 0, P(1));
	if (s->name[0] || lit) {
		snprintf(t, sizeof(t), "%s%s", s->name, lit ? "_" : "");
		mod_text(dl, false, P(14), ImVec2(a.x + P(12), cy - th / 2),
			 b.x - a.x - P(24), WHITE, t);
	} else {
		mod_text(dl, false, P(14), ImVec2(a.x + P(12), cy - th / 2),
			 b.x - a.x - P(24), FAINT, "Name");
	}
	if (!S.fake[SOCIAL_SEARCH])
		spot(SP_NAME, 0, a, b);
}

/* The chips, wrapped. Returns the y under them. */
float draw_chips(ImDrawList *dl, float x0, float x1, float y)
{
	const Search *s = &S.s;
	float x = x0, h = P(CHIP_H);
	char v[32];

	for (int c = 0; c < NCHIPS; ++c) {
		const char *label = CHIPS[c].label;
		float w, lw = text_w(true, 12, label);
		bool on = s->on[c];

		chip_value(c, v, sizeof(v));
		w = lw + P(24) + (v[0] ? text_w(false, 12, v) + P(6) : 0);
		if (x > x0 && x + w > x1) {
			x = x0;
			y += h + P(GAP);
		}
		ImVec2 a(x, y), b(x + w, y + h);
		float ty = y + (h - text_h(12)) / 2;

		dl->AddRectFilled(a, b,
				  on		      ? WHITE :
				  pressed(SP_CHIP, c) ? MOD_KEY_BG_DOWN :
							MOD_KEY_BG,
				  h / 2);
		dl->AddRect(a, b, on ? WHITE : FAINT, h / 2, 0, P(1));
		if (c == s->open_chip)
			dl->AddRect(ImVec2(a.x - P(2), a.y - P(2)),
				    ImVec2(b.x + P(2), b.y + P(2)), WHITE,
				    h / 2, 0, P(1));
		mod_text(dl, true, P(12), ImVec2(x + P(12), ty), lw + P(1),
			 on ? BLACK : INK, label);
		if (v[0])
			mod_text(dl, false, P(12),
				 ImVec2(x + P(12) + lw + P(6), ty),
				 w - lw - P(30), IM_COL32(85, 85, 85, 255), v);
		spot(SP_CHIP, c, a, b);
		x += w + P(GAP);
	}
	return y + h + P(GAP);
}

/* A range's bound: [-10][-1] value [+1][+10]. Returns its right edge. */
float draw_bound(ImDrawList *dl, int bound, const char *label, int value,
		 float x, float y)
{
	static const char *const STEPS[4] = { "-10", "-1", "+1", "+10" };
	float kw = P(48), h = P(KEY_H);
	char t[8];

	caps(dl, ImVec2(x, y + (h - text_h(11)) / 2), P(36), DIM, label);
	x += P(40);
	for (int k = 0; k < 4; ++k) {
		if (k == 2) {
			snprintf(t, sizeof(t), "%d", value);
			mod_text(dl, true, P(16),
				 ImVec2(x, y + (h - text_h(16)) / 2), P(44),
				 WHITE, t, true);
			x += P(44);
		}
		key(dl, SP_STEP, bound * 4 + k, ImVec2(x, y),
		    ImVec2(x + kw, y + h), STEPS[k]);
		x += kw + P(4);
	}
	return x;
}

/* The open chip's choices. Returns the y under them. */
float draw_picker(ImDrawList *dl, float x0, float x1, float y)
{
	const Search *s = &S.s;
	int c = s->open_chip;
	const ChipDef *d;
	float h = P(KEY_H), x = x0, cw = P(80);

	if (c < 0)
		return y;
	d = &CHIPS[c];
	if (d->type == CT_RANGE) {
		x = draw_bound(dl, 0, "Min", s->lo[c], x, y) + P(18);
		x = draw_bound(dl, 1, "Max", s->hi[c], x, y) + P(18);
		if (x + cw > x1) {
			x = x0;
			y += h + P(GAP);
		}
	} else {
		for (int i = 0; i < d->nopts; ++i) {
			float w = SDL_max(P(52),
					  text_w(true, 11, d->opts[i].label) +
						  P(20));

			if (x > x0 && x + w > x1) {
				x = x0;
				y += h + P(GAP);
			}
			key(dl, SP_OPT, i, ImVec2(x, y), ImVec2(x + w, y + h),
			    d->opts[i].label, s->on[c] && s->pick[c] == i);
			x += w + P(4);
		}
		if (x + cw > x1) {
			x = x0;
			y += h + P(GAP);
		} else {
			x += P(14);
		}
	}
	key(dl, SP_CLEAR, 0, ImVec2(x, y), ImVec2(x + cw, y + h), "Clear");
	return y + h + P(GAP);
}

void draw_results(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Search *s = &S.s;
	float th = P(30), y;
	char count[96];
	ImVec2 la(a.x, a.y + th);

	if (s->pending)
		snprintf(count, sizeof(count), "Searching...");
	else if (s->searched && !s->nrows)
		snprintf(count, sizeof(count), "No applicable entries.");
	else if (s->searched)
		snprintf(
			count, sizeof(count), "%d found%s", s->nrows,
			s->cut ?
				". The list of people found has been truncated." :
				"");
	else
		count[0] = 0;
	mod_text(dl, false, P(11),
		 ImVec2(a.x + P(PAD), a.y + (th - text_h(11)) / 2),
		 b.x - a.x - 2 * P(PAD), DIM, count);
	dl->AddLine(ImVec2(a.x, la.y), ImVec2(b.x, la.y), DIVIDER, P(1));

	list_area(la, b, (float)s->nrows * P(ROW_H));
	dl->PushClipRect(la, b, true);
	y = la.y - S.scroll;
	for (int i = 0; i < s->nrows; ++i, y += P(ROW_H)) {
		const mod_search_row *r = &s->rows[i];
		ImVec2 ra(a.x, y), rb(b.x, y + P(ROW_H));
		float cy = y + P(ROW_H) / 2, zw;
		const char *z = zone_name(r->zone);

		if (rb.y < la.y || ra.y > b.y)
			continue;
		if (i == s->sel || pressed(SP_ROW, i))
			dl->AddRectFilled(ra, rb,
					  i == s->sel ? LIT : MOD_KEY_BG_DOWN);
		dot(dl, ImVec2(a.x + P(PAD) + P(5), cy),
		    result_colour(r->flags));
		zw = SDL_min(text_w(false, 12, z), (b.x - a.x) * 0.45f);
		mod_text(dl, true, P(14),
			 ImVec2(a.x + P(PAD) + P(18), cy - text_h(14) / 2),
			 b.x - a.x - 3 * P(PAD) - P(18) - zw, WHITE, r->name);
		mod_text(dl, false, P(12),
			 ImVec2(b.x - P(PAD) - zw, cy - text_h(12) / 2), zw,
			 DIM, z);
		dl->AddLine(ImVec2(a.x, rb.y - P(1)), ImVec2(b.x, rb.y - P(1)),
			    DIVIDER, P(1));
		row_spot(i, ra, rb);
	}
	dl->PopClipRect();
	scrollbar(dl);
}

void draw_result_card(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ACTS[5] = { A_TELL, A_REQUEST, A_CANCEL, A_SEND,
				     A_INVITE };
	const Search *s = &S.s;
	const mod_search_row *r;
	float x0 = a.x + P(PAD), x1 = b.x - P(PAD), y = a.y + P(PAD);
	bool grey[5], self;
	const char *flag;

	if (s->sel < 0 || s->sel >= s->nrows)
		return;
	r = &s->rows[s->sel];
	self = !S.fake[SOCIAL_SEARCH] && r->id == mods_own_id();
	mod_text(dl, true, P(18), ImVec2(x0, y), x1 - x0, WHITE, r->name);
	y += text_h(18) + P(6);
	mod_text(dl, false, P(12), ImVec2(x0, y), x1 - x0, DIM,
		 zone_name(r->zone));
	y += text_h(12) + P(4);
	flag = result_flag(r->flags);
	if (flag[0]) {
		dot(dl, ImVec2(x0 + P(5), y + text_h(12) / 2),
		    result_colour(r->flags));
		mod_text(dl, false, P(12), ImVec2(x0 + P(16), y),
			 x1 - x0 - P(16), INK, flag);
	}
	y += text_h(12) + P(14);
	grey[0] = self || r->flags & RF_KNOCK;
	grey[1] = grey[2] = self;
	grey[3] = self;
	grey[4] = self;
	card_keys(dl, x0, x1, y, ACTS, grey, 5);
}

void draw_search(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = close_key(dl, a, b), hy = a.y + P(HEAD_H), split, y;

	back_key(dl, a, ImVec2(a.x + P(BACK_W), hy));
	key(dl, SP_COMMENT, 0, ImVec2(x - P(120), a.y), ImVec2(x, hy),
	    "My comment", false, S.fake[SOCIAL_SEARCH]);
	x -= P(120) + P(GAP);
	key(dl, SP_SEARCH, 0, ImVec2(x - P(96), a.y), ImVec2(x, hy), "Search",
	    true);
	x -= P(96) + P(GAP);
	draw_name_field(dl, ImVec2(a.x + P(BACK_W) + P(GAP), a.y),
			ImVec2(x, hy));
	y = draw_chips(dl, a.x, b.x, hy + P(8));
	y = draw_picker(dl, a.x, b.x, y);
	body(dl, ImVec2(a.x, y + P(2)), b, &split);
	draw_results(dl, ImVec2(a.x + P(1), y + P(3)),
		     ImVec2(split, b.y - P(1)));
	draw_result_card(dl, ImVec2(split + P(1), y + P(3)),
			 ImVec2(b.x - P(1), b.y - P(1)));
}

/* --- friends drawing ----------------------------------------------------- */

const char *const STATES[3] = { "Online", "Away", "Offline" };

ImU32 friend_colour(int state)
{
	return state == MOD_FRIEND_ONLINE ? GREEN :
	       state == MOD_FRIEND_AWAY	  ? AMBER :
					    OFF;
}

/* "Character · Zone", what the friend shares. */
void friend_where(const mod_friend *f, char *out, size_t cap)
{
	const char *z = f->zone >= 0 ? zone_name(f->zone) : "";

	if (f->name[0] && z[0])
		snprintf(out, cap, "%s \xc2\xb7 %s", f->name, z);
	else
		snprintf(out, cap, "%s", f->name);
}

void draw_tab(ImDrawList *dl, int i, ImVec2 a, ImVec2 b, const char *t,
	      const char *sub, bool lit)
{
	float cy = (a.y + b.y) / 2, tw = text_w(true, 13, t);
	float sw = sub ? text_w(false, 11, sub) + P(8) : 0;
	float x = a.x + (b.x - a.x - tw - sw) / 2;

	if (pressed(SP_TAB, i))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	mod_text(dl, true, P(13), ImVec2(x, cy - text_h(13) / 2), tw + P(1),
		 lit ? WHITE : DIM, t);
	if (sub)
		mod_text(dl, false, P(11),
			 ImVec2(x + tw + P(8), cy - text_h(11) / 2), sw, DIM,
			 sub);
	if (lit)
		dl->AddLine(ImVec2(a.x + P(8), b.y - P(2)),
			    ImVec2(b.x - P(8), b.y - P(2)), WHITE, P(2));
	spot(SP_TAB, i, a, b);
}

/* Your online status, three keys across. Returns the y under them. */
float draw_status(ImDrawList *dl, float x0, float x1, float y)
{
	static const char *const ST[3] = { "Online", "Away", "Invisible" };
	float sw = (x1 - x0 - 2 * P(GAP)) / 3;

	caps(dl, ImVec2(x0, y), x1 - x0, DIM, "You are");
	y += text_h(11) + P(6);
	for (int i = 0; i < 3; ++i) {
		float x = x0 + (sw + P(GAP)) * (float)i;

		key(dl, SP_STATUS, i, ImVec2(x, y),
		    ImVec2(x + sw, y + P(KEY_H)), ST[i], i == S.f.status);
	}
	return y + P(KEY_H);
}

void draw_friends_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Friends *f = &S.f;
	float th = P(30), y;
	char count[48], where[48];
	ImVec2 la(a.x, a.y + th);

	snprintf(count, sizeof(count), "%d / %d online", f->online, f->n);
	mod_text(dl, false, P(11),
		 ImVec2(a.x + P(PAD), a.y + (th - text_h(11)) / 2),
		 b.x - a.x - 2 * P(PAD), DIM, count);
	dl->AddLine(ImVec2(a.x, la.y), ImVec2(b.x, la.y), DIVIDER, P(1));

	list_area(la, b, (float)f->n * P(ROW_H));
	dl->PushClipRect(la, b, true);
	y = la.y - S.scroll;
	for (int k = 0; k < f->n; ++k, y += P(ROW_H)) {
		int i = f->order[k];
		const mod_friend *r = &f->list[i];
		ImVec2 ra(a.x, y), rb(b.x, y + P(ROW_H));
		float cy = y + P(ROW_H) / 2, sw = P(64);
		float tx = a.x + P(PAD) + P(18);
		bool off = r->state == MOD_FRIEND_OFFLINE;

		if (rb.y < la.y || ra.y > b.y)
			continue;
		if (i == f->sel || pressed(SP_ROW, i))
			dl->AddRectFilled(ra, rb,
					  i == f->sel ? LIT : MOD_KEY_BG_DOWN);
		dot(dl, ImVec2(a.x + P(PAD) + P(5), cy),
		    friend_colour(r->state));
		friend_where(r, where, sizeof(where));
		if (where[0]) {
			mod_text(dl, true, P(14),
				 ImVec2(tx, cy - text_h(14) - P(1)),
				 b.x - tx - sw - P(PAD), off ? DIM : WHITE,
				 r->handle);
			mod_text(dl, false, P(11), ImVec2(tx, cy + P(3)),
				 b.x - tx - sw - P(PAD), DIM, where);
		} else {
			mod_text(dl, true, P(14),
				 ImVec2(tx, cy - text_h(14) / 2),
				 b.x - tx - sw - P(PAD), off ? DIM : WHITE,
				 r->handle);
		}
		caps(dl, ImVec2(b.x - P(PAD) - sw, cy - text_h(11) / 2), sw,
		     off ? FAINT : INK, STATES[r->state]);
		dl->AddLine(ImVec2(a.x, rb.y - P(1)), ImVec2(b.x, rb.y - P(1)),
			    DIVIDER, P(1));
		row_spot(i, ra, rb);
	}
	dl->PopClipRect();
	scrollbar(dl);
}

void draw_friend_card(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ACTS[3] = { A_TELL, A_SEND, A_VIEW };
	const Friends *f = &S.f;
	const mod_friend *r;
	float x0 = a.x + P(PAD), x1 = b.x - P(PAD), y = a.y + P(PAD);
	char where[48];
	bool grey[3];

	if (f->status >= 0) {
		y = draw_status(dl, x0, x1, y) + P(PAD);
		dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), DIVIDER, P(1));
		y += P(PAD);
	}
	if (f->sel < 0 || f->sel >= f->n)
		return;
	r = &f->list[f->sel];
	mod_text(dl, true, P(18), ImVec2(x0, y), x1 - x0, WHITE, r->handle);
	y += text_h(18) + P(6);
	dot(dl, ImVec2(x0 + P(5), y + text_h(12) / 2), friend_colour(r->state));
	mod_text(dl, false, P(12), ImVec2(x0 + P(16), y), x1 - x0 - P(16), INK,
		 STATES[r->state]);
	y += text_h(12) + P(4);
	friend_where(r, where, sizeof(where));
	mod_text(dl, false, P(12), ImVec2(x0, y), x1 - x0, DIM, where);
	y += text_h(12) + P(14);
	grey[0] = !r->tell;
	grey[1] = r->no_send != 0;
	grey[2] = false;
	card_keys(dl, x0, x1, y, ACTS, grey, 3);
}

int unread_tells(void)
{
	int n = 0;

	for (int i = 0; i < S.m.nth; ++i)
		n += S.m.th[i].unread;
	return n;
}

void draw_friends(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float x = close_key(dl, a, b), hy = a.y + P(HEAD_H), split;
	float tx = a.x + P(BACK_W) + P(GAP);
	int unread = unread_tells();
	char on[16], tells[16];

	back_key(dl, a, ImVec2(a.x + P(BACK_W), hy));
	snprintf(on, sizeof(on), "%d on", S.f.online);
	snprintf(tells, sizeof(tells), "%d", unread);
	draw_tab(dl, 0, ImVec2(tx, a.y), ImVec2(tx + P(150), hy), "Friends", on,
		 true);
	draw_tab(dl, 1, ImVec2(tx + P(150), a.y), ImVec2(tx + P(300), hy),
		 "Messages", unread ? tells : NULL, false);
	key(dl, SP_ADD, 0, ImVec2(x - P(80), a.y), ImVec2(x, hy), "Add", false,
	    S.fake[SOCIAL_FRIENDS]);
	body(dl, ImVec2(a.x, hy + P(8)), b, &split);
	draw_friends_list(dl, ImVec2(a.x + P(1), hy + P(9)),
			  ImVec2(split, b.y - P(1)));
	draw_friend_card(dl, ImVec2(split + P(1), hy + P(9)),
			 ImVec2(b.x - P(1), b.y - P(1)));
}

/* --- messages drawing ---------------------------------------------------- */

/* "now", "5m", "2h": how long ago. */
void ago(uint64_t when, char *out, size_t cap)
{
	uint64_t secs = (SDL_GetTicksNS() - when) / 1000000000u;

	if (secs < 60)
		snprintf(out, cap, "now");
	else if (secs < 3600)
		snprintf(out, cap, "%dm", (int)(secs / 60));
	else
		snprintf(out, cap, "%dh", (int)(secs / 3600));
}

/* A list row: a dot, a name, a line under it and a note on the right. */
void name_row(ImDrawList *dl, int i, ImVec2 a, ImVec2 b, bool lit,
	      ImU32 dot_col, const char *name, const char *line,
	      const char *right)
{
	float cy = (a.y + b.y) / 2, tx = a.x + P(PAD) + P(18);
	float rw = right ? text_w(true, 11, right) + P(PAD) : 0;
	float w = b.x - tx - rw - P(PAD);

	if (lit || pressed(SP_ROW, i))
		dl->AddRectFilled(a, b, lit ? LIT : MOD_KEY_BG_DOWN);
	if (dot_col)
		dot(dl, ImVec2(a.x + P(PAD) + P(5), cy), dot_col);
	if (line && line[0]) {
		mod_text(dl, true, P(14), ImVec2(tx, cy - text_h(14) - P(1)), w,
			 WHITE, name);
		mod_text(dl, false, P(11), ImVec2(tx, cy + P(3)), w, DIM, line);
	} else {
		mod_text(dl, true, P(14), ImVec2(tx, cy - text_h(14) / 2), w,
			 WHITE, name);
	}
	if (right)
		caps(dl, ImVec2(b.x - rw, cy - text_h(11) / 2), rw, FAINT,
		     right);
	dl->AddLine(ImVec2(a.x, b.y - P(1)), ImVec2(b.x, b.y - P(1)), DIVIDER,
		    P(1));
	row_spot(i, a, b);
}

/* A scrolled list of n rows; row(i, a, b) draws one. */
template <typename F>
void rows(ImDrawList *dl, ImVec2 a, ImVec2 b, int n, F row)
{
	float y;

	list_area(a, b, (float)n * P(ROW_H));
	dl->PushClipRect(a, b, true);
	y = a.y - S.scroll;
	for (int k = 0; k < n; ++k, y += P(ROW_H))
		if (y + P(ROW_H) >= a.y && y <= b.y)
			row(k, ImVec2(a.x, y), ImVec2(b.x, y + P(ROW_H)));
	dl->PopClipRect();
	scrollbar(dl);
}

/* Keys across the pane's foot. first_main: the first is wider and lit. */
void pane_keys(ImDrawList *dl, ImVec2 a, ImVec2 b, const int *acts, int n,
	       bool first_main)
{
	float x0 = a.x + P(PAD), x1 = b.x - P(PAD), y = b.y - P(PAD) - P(KEY_H);
	float w = x1 - x0 - (float)(n - 1) * P(GAP), first, rest;

	first = first_main && n > 1 ? w * 0.34f : w / (float)n;
	rest = n > 1 ? (w - first) / (float)(n - 1) : 0;
	for (int i = 0; i < n; ++i) {
		float kw = i ? rest : first;

		key(dl, SP_ACT, acts[i], ImVec2(x0, y),
		    ImVec2(x0 + kw, y + P(KEY_H)), M_NAMES[acts[i]],
		    first_main && !i, S.fake[SOCIAL_MESSAGES]);
		x0 += kw + P(GAP);
	}
}

void draw_threads(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	Messages *m = &S.m;

	rows(dl, a, b, m->nth, [&](int k, ImVec2 ra, ImVec2 rb) {
		int i = m->order[k];
		const Thread *t = &m->th[i];
		const TellLine *l = t->count ? tell_at(t, 0) : NULL;
		char when[8];

		ago(t->last, when, sizeof(when));
		name_row(dl, i, ra, rb, i == m->sel, t->unread ? BLUE : OFF,
			 t->name, l ? l->text : "", when);
	});
}

/* The thread's tells as bubbles, newest at the bottom. */
void draw_bubbles(ImDrawList *dl, const Thread *t, ImVec2 a, ImVec2 b)
{
	ImFont *f = mod_font(0);
	float size = P(13), wrap = (b.x - a.x) * 0.78f - P(16), y = b.y;

	dl->PushClipRect(a, b, true);
	for (int n = 0; n < t->count && y > a.y; ++n) {
		const TellLine *l = tell_at(t, n);
		ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, wrap, l->text);
		float bw = ts.x + P(16), bh = ts.y + P(10);
		float x = l->out ? b.x - bw : a.x;

		y -= bh;
		dl->AddRectFilled(ImVec2(x, y), ImVec2(x + bw, y + bh),
				  l->out ? IM_COL32(52, 58, 72, 255) : LIT,
				  P(6));
		dl->AddText(f, size, ImVec2(x + P(8), y + P(5)), INK, l->text,
			    NULL, wrap);
		y -= P(GAP);
	}
	dl->PopClipRect();
}

void draw_thread(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	static const int ACTS[4] = { M_REPLY, M_SEARCH, M_INVITE, M_BLACKLIST };
	const Messages *m = &S.m;
	const Thread *t;
	float x0 = a.x + P(PAD), x1 = b.x - P(PAD), y = a.y + P(PAD);

	if (m->sel < 0 || m->sel >= m->nth)
		return;
	t = &m->th[m->sel];
	mod_text(dl, true, P(18), ImVec2(x0, y), x1 - x0, WHITE, t->name);
	y += text_h(18) + P(10);
	draw_bubbles(dl, t, ImVec2(x0, y),
		     ImVec2(x1, b.y - P(PAD) - P(KEY_H) - P(10)));
	pane_keys(dl, a, b, ACTS, 4, true);
}

void draw_mail(ImDrawList *dl, ImVec2 a, ImVec2 b, ImVec2 pa, ImVec2 pb)
{
	static const int ACTS[1] = { M_VIEW };
	Messages *m = &S.m;
	int idx[200], n = mail_rows(idx, (int)SDL_arraysize(idx));
	float x0 = pa.x + P(PAD), y = pa.y + P(PAD);

	if (m->mail_sel >= n)
		m->mail_sel = -1;
	rows(dl, a, b, n, [&](int k, ImVec2 ra, ImVec2 rb) {
		const mod_friend *r = &S.f.list[idx[k]];
		char where[48];

		friend_where(r, where, sizeof(where));
		name_row(dl, k, ra, rb, k == m->mail_sel,
			 friend_colour(r->state), r->handle, where, NULL);
	});
	/* no friend picked: all of your messages */
	mod_text(dl, true, P(18), ImVec2(x0, y), pb.x - x0 - P(PAD), WHITE,
		 m->mail_sel >= 0 ? S.f.list[idx[m->mail_sel]].handle :
				    "PlayOnline");
	pane_keys(dl, pa, pb, ACTS, 1, false);
}

void draw_ls(ImDrawList *dl, ImVec2 a, ImVec2 b, ImVec2 pa, ImVec2 pb)
{
	static const int ACTS[1] = { M_DISPLAY };
	Messages *m = &S.m;
	float x0 = pa.x + P(PAD), x1 = pb.x - P(PAD), y = pa.y + P(PAD);

	rows(dl, a, b, 2, [&](int k, ImVec2 ra, ImVec2 rb) {
		name_row(dl, k, ra, rb, k == m->ls_sel, 0, LS_NAMES[k], NULL,
			 NULL);
	});
	mod_text(dl, true, P(18), ImVec2(x0, y), x1 - x0, WHITE,
		 LS_NAMES[m->ls_sel]);
	y += text_h(18) + P(8);
	/* the /lsmes command's help, "nothing" */
	mod_text(dl, false, P(12), ImVec2(x0, y), x1 - x0, DIM,
		 "Display current set message.");
	pane_keys(dl, pa, pb, ACTS, 1, false);
}

void draw_ask(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *q)
{
	float x0 = a.x + P(PAD), x1 = b.x - P(PAD);
	float y = b.y - P(PAD) - P(KEY_H), kw = (x1 - x0 - P(GAP)) / 2;

	mod_text(dl, false, P(14), ImVec2(x0, y - text_h(14) - P(10)), x1 - x0,
		 WHITE, q);
	key(dl, SP_YES, 0, ImVec2(x0, y), ImVec2(x0 + kw, y + P(KEY_H)), "Yes",
	    true);
	key(dl, SP_NO, 0, ImVec2(x1 - kw, y), ImVec2(x1, y + P(KEY_H)), "No");
}

void draw_blocked(ImDrawList *dl, ImVec2 a, ImVec2 b, ImVec2 pa, ImVec2 pb)
{
	static const char *const VIEWS[2] = { "Blacklist", "Mute List" };
	static const int BL_ACTS[2] = { M_DELETE, M_ADD },
			 MU_ACTS[1] = { M_DELETE };
	Messages *m = &S.m;
	float x0 = pa.x + P(PAD), x1 = pb.x - P(PAD), y = pa.y + P(PAD);
	float vw = (b.x - a.x - 2 * P(PAD) - P(GAP)) / 2, vy = a.y + P(8);
	const char *name = NULL;
	int n = m->view ? m->nmuted : m->nblack;

	for (int v = 0; v < 2; ++v) {
		float vx = a.x + P(PAD) + (vw + P(GAP)) * (float)v;

		key(dl, SP_VIEW, v, ImVec2(vx, vy),
		    ImVec2(vx + vw, vy + P(KEY_H)), VIEWS[v], v == m->view);
	}
	vy += P(KEY_H) + P(8);
	dl->AddLine(ImVec2(a.x, vy), ImVec2(b.x, vy), DIVIDER, P(1));
	rows(dl, ImVec2(a.x, vy), b, n, [&](int k, ImVec2 ra, ImVec2 rb) {
		const char *t = m->view ? m->muted[k].name : m->black[k].name;

		name_row(dl, k, ra, rb, k == (m->view ? m->msel : m->bsel), 0,
			 t, NULL, NULL);
	});
	if (m->view == 0 && m->bsel >= 0 && m->bsel < m->nblack)
		name = m->black[m->bsel].name;
	if (m->view == 1 && m->msel >= 0 && m->msel < m->nmuted)
		name = m->muted[m->msel].name;
	mod_text(dl, true, P(18), ImVec2(x0, y), x1 - x0, WHITE,
		 name ? name : VIEWS[m->view]);
	y += text_h(18) + P(8);
	if (m->view == 1 && m->ask && name) {
		draw_ask(dl, pa, pb, "Remove from the Mute list?");
		return;
	}
	/* the game's help for its rows and commands */
	if (name)
		mod_text(dl, false, P(12), ImVec2(x0, y), x1 - x0, DIM,
			 m->view ? "Remove from the Mute list." :
				   "Delete from blacklist.");
	else if (m->view == 0)
		mod_text(dl, false, P(12), ImVec2(x0, y), x1 - x0, DIM,
			 "Add a PC to your blacklist.");
	if (m->view == 0)
		pane_keys(dl, pa, pb, name ? BL_ACTS : BL_ACTS + 1,
			  name ? 2 : 1, false);
	else if (name)
		pane_keys(dl, pa, pb, MU_ACTS, 1, false);
}

void draw_messages(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	Messages *m = &S.m;
	float x = close_key(dl, a, b), hy = a.y + P(HEAD_H), split;
	float tx = a.x + P(BACK_W) + P(GAP);
	float tw = SDL_min((x - tx) / MT_COUNT, P(160));
	int unread = unread_tells();
	char tells[16];

	back_key(dl, a, ImVec2(a.x + P(BACK_W), hy));
	snprintf(tells, sizeof(tells), "%d", unread);
	for (int t = 0; t < MT_COUNT; ++t)
		draw_tab(dl, t, ImVec2(tx + tw * (float)t, a.y),
			 ImVec2(tx + tw * (float)(t + 1), hy), MT_NAMES[t],
			 t == MT_TELLS && unread ? tells : NULL, t == m->tab);
	body(dl, ImVec2(a.x, hy + P(8)), b, &split);
	ImVec2 la(a.x + P(1), hy + P(9)), lb(split, b.y - P(1));
	ImVec2 pa(split + P(1), hy + P(9)), pb(b.x - P(1), b.y - P(1));

	switch (m->tab) {
	case MT_TELLS:
		draw_threads(dl, la, lb);
		draw_thread(dl, pa, pb);
		break;
	case MT_MAIL:
		draw_mail(dl, la, lb, pa, pb);
		break;
	case MT_LS:
		draw_ls(dl, la, lb, pa, pb);
		break;
	default:
		draw_blocked(dl, la, lb, pa, pb);
		break;
	}
}

/* --- moving between screens --------------------------------------------- */

void blocked_view(int v)
{
	Messages *m = &S.m;

	if (v == m->view)
		return;
	m->view = v;
	m->ask = false;
	S.scroll = 0;
	if (v == 1)
		load_muted();
	else
		unhide_results();
}

void open_tab(int t)
{
	Messages *m = &S.m;

	if (t == m->tab)
		return;
	if (m->tab == MT_BLOCKED)
		unhide_results();
	m->tab = t;
	m->ask = false;
	S.scroll = 0;
	if (t == MT_BLOCKED && m->view == 1)
		load_muted();
}

/* Sets a screen up; leave() undoes it. */
void enter(int screen)
{
	S.screen = screen;
	S.scroll = 0;
	S.held = -1;
	S.dragging = false;
	S.fake[SOCIAL_SEARCH] = env_on("XI_MODS_FAKE_SEARCH");
	S.fake[SOCIAL_FRIENDS] = env_on("XI_MODS_FAKE_FRIENDS");
	S.fake[SOCIAL_MESSAGES] = env_on("XI_MODS_FAKE_MESSAGES");
	if (screen == SOCIAL_SEARCH) {
		S.s.open_chip = -1;
		mods_search_hide(1);
		if (S.fake[SOCIAL_SEARCH] && !S.s.nrows)
			fake_results();
	} else if (screen == SOCIAL_FRIENDS) {
		S.f.sel = -1;
		if (S.fake[SOCIAL_FRIENDS])
			fake_friends();
		friends_frame();
		if (S.f.n)
			S.f.sel = S.f.order[0];
	} else if (screen == SOCIAL_MESSAGES) {
		S.m.ask = false;
		if (S.fake[SOCIAL_MESSAGES])
			fake_messages();
		else
			friends_frame();
		order_threads();
		if (S.m.tab == MT_BLOCKED && S.m.view == 1)
			load_muted();
	}
}

void leave(void)
{
	if (S.screen == SOCIAL_SEARCH) {
		/* the results window takes keys while hidden */
		mods_search_close();
		mods_search_hide(0);
		S.s.typing = false;
		S.s.pending = 0;
	} else if (S.screen == SOCIAL_MESSAGES) {
		unhide_results();
	}
	S.held = -1;
}

/* Another screen, with its Back coming here. tab: Messages' tab, or -1. */
void go_to(int screen, int tab)
{
	if (S.depth < (int)SDL_arraysize(S.back))
		S.back[S.depth++] = S.screen;
	leave();
	if (screen == SOCIAL_MESSAGES && tab >= 0)
		S.m.tab = tab;
	enter(screen);
}

/* Back inside this file: false when the hub's Back is next. */
bool go_back(void)
{
	if (!S.depth)
		return false;
	leave();
	enter(S.back[--S.depth]);
	return true;
}

/* --- taps ---------------------------------------------------------------- */

void chip_tap(int c)
{
	Search *s = &S.s;
	const ChipDef *d = &CHIPS[c];

	if (d->type == CT_FLAG) {
		s->on[c] = !s->on[c];
		s->open_chip = -1;
		chips_changed();
		return;
	}
	if (s->open_chip == c) {
		s->open_chip = -1;
		return;
	}
	s->open_chip = c;
	if (!s->on[c] && d->type == CT_RANGE) {
		s->on[c] = true;
		s->lo[c] = d->min;
		s->hi[c] = d->max;
		chips_changed();
	}
}

void step(int i)
{
	static const int BY[4] = { -10, -1, 1, 10 };
	Search *s = &S.s;
	int c = s->open_chip, *v;
	const ChipDef *d;

	if (c < 0 || CHIPS[c].type != CT_RANGE)
		return;
	d = &CHIPS[c];
	v = i / 4 ? &s->hi[c] : &s->lo[c];
	*v = SDL_clamp(*v + BY[i % 4], d->min, d->max);
	/* the command wants lo <= hi */
	if (i / 4)
		s->lo[c] = SDL_min(s->lo[c], s->hi[c]);
	else
		s->hi[c] = SDL_max(s->lo[c], s->hi[c]);
	chips_changed();
}

int search_act(int act)
{
	const Search *s = &S.s;
	const mod_search_row *r;
	char line[64];

	if (s->sel < 0 || s->sel >= s->nrows || S.fake[SOCIAL_SEARCH])
		return SOCIAL_STAY;
	r = &s->rows[s->sel];
	switch (act) {
	case A_TELL:
		snprintf(line, sizeof(line), "/tell %s ", r->name);
		return mods_chat_open(line) ? SOCIAL_CLOSE : SOCIAL_STAY;
	case A_REQUEST:
	case A_CANCEL:
		/* the game's own rows run these lines (2026-12-03 0x1020e0b0) */
		snprintf(line, sizeof(line), "/partyrequestcmd %s %s",
			 act == A_REQUEST ? "add" : "remove", r->name);
		xi_chat_queue(1, line);
		return SOCIAL_STAY;
	case A_SEND:
		return mods_search_message(r) ? SOCIAL_CLOSE : SOCIAL_STAY;
	case A_INVITE:
		snprintf(line, sizeof(line), "/pcmd add %s", r->name);
		xi_chat_queue(1, line);
		return SOCIAL_STAY;
	default:
		return SOCIAL_STAY;
	}
}

int search_tap(const Spot *p)
{
	Search *s = &S.s;
	const ChipDef *d;

	switch (p->kind) {
	case SP_NAME:
		open_name();
		break;
	case SP_SEARCH:
		s->open_chip = -1;
		/* Enter on the line we opened runs it as typed */
		if (s->typing && xi_chat_typing())
			mods_press_key(SDL_SCANCODE_RETURN);
		else
			run_search();
		break;
	case SP_COMMENT:
		mods_search_close();
		return mods_search_comment() ? SOCIAL_CLOSE : SOCIAL_STAY;
	case SP_CHIP:
		if (p->i >= 0 && p->i < NCHIPS)
			chip_tap(p->i);
		break;
	case SP_OPT:
		if (s->open_chip < 0)
			break;
		d = &CHIPS[s->open_chip];
		if (d->type == CT_PICK && p->i >= 0 && p->i < d->nopts) {
			s->on[s->open_chip] = true;
			s->pick[s->open_chip] = p->i;
			s->open_chip = -1;
			chips_changed();
		}
		break;
	case SP_STEP:
		step(p->i);
		break;
	case SP_CLEAR:
		if (s->open_chip >= 0)
			s->on[s->open_chip] = false;
		s->open_chip = -1;
		chips_changed();
		break;
	case SP_ROW:
		if (p->i >= 0 && p->i < s->nrows)
			s->sel = p->i;
		break;
	case SP_ACT:
		return search_act(p->i);
	default:
		break;
	}
	return SOCIAL_STAY;
}

int friends_tap(const Spot *p)
{
	Friends *f = &S.f;
	const mod_friend *r = f->sel >= 0 && f->sel < f->n ? &f->list[f->sel] :
							     NULL;
	bool fake = S.fake[SOCIAL_FRIENDS];
	char line[48];

	switch (p->kind) {
	case SP_TAB:
		if (p->i == 1)
			go_to(SOCIAL_MESSAGES, MT_MAIL);
		break;
	case SP_STATUS:
		if (fake)
			f->status = p->i;
		else if (mods_set_online_status(p->i))
			f->status = mods_online_status();
		break;
	case SP_ADD:
		if (!fake && mods_chat_open("/befriend "))
			return SOCIAL_CLOSE;
		break;
	case SP_ROW:
		if (p->i >= 0 && p->i < f->n)
			f->sel = p->i;
		break;
	case SP_ACT:
		if (!r || fake)
			break;
		if (p->i == A_TELL && r->tell) {
			snprintf(line, sizeof(line), "/tell %s ", r->name);
			return mods_chat_open(line) ? SOCIAL_CLOSE :
						      SOCIAL_STAY;
		}
		if (p->i == A_SEND && !r->no_send)
			return mods_friend_send(r) ? SOCIAL_CLOSE : SOCIAL_STAY;
		if (p->i == A_VIEW)
			return mods_friend_messages(r) ? SOCIAL_CLOSE :
							 SOCIAL_STAY;
		break;
	default:
		break;
	}
	return SOCIAL_STAY;
}

int tell_act(int act)
{
	const Messages *m = &S.m;
	const char *name;
	char line[64];

	if (m->sel < 0 || m->sel >= m->nth || S.fake[SOCIAL_MESSAGES])
		return SOCIAL_STAY;
	name = m->th[m->sel].name;
	switch (act) {
	case M_REPLY:
		snprintf(line, sizeof(line), "/tell %s ", name);
		return mods_chat_open(line) ? SOCIAL_CLOSE : SOCIAL_STAY;
	case M_SEARCH:
		snprintf(S.s.name, sizeof(S.s.name), "%s", name);
		go_to(SOCIAL_SEARCH, -1);
		run_search();
		return SOCIAL_STAY;
	case M_INVITE:
		snprintf(line, sizeof(line), "/pcmd add %s", name);
		xi_chat_queue(1, line);
		return SOCIAL_STAY;
	case M_BLACKLIST:
		/* the game may ask first: let its window show */
		snprintf(line, sizeof(line), "/blacklist add %s", name);
		xi_chat_queue(1, line);
		return SOCIAL_CLOSE;
	default:
		return SOCIAL_STAY;
	}
}

int blocked_act(int act)
{
	Messages *m = &S.m;
	char line[64];

	if (S.fake[SOCIAL_MESSAGES])
		return SOCIAL_STAY;
	if (act == M_ADD && m->view == 0)
		return mods_chat_open("/blacklist add ") ? SOCIAL_CLOSE :
							   SOCIAL_STAY;
	if (act != M_DELETE)
		return SOCIAL_STAY;
	if (m->view == 0 && m->bsel >= 0 && m->bsel < m->nblack) {
		snprintf(line, sizeof(line), "/blacklist delete %s",
			 m->black[m->bsel].name);
		xi_chat_queue(1, line);
		return SOCIAL_CLOSE;
	}
	if (m->view == 1 && m->msel >= 0 && m->msel < m->nmuted)
		m->ask = true;
	return SOCIAL_STAY;
}

int messages_tap(const Spot *p)
{
	Messages *m = &S.m;
	int idx[200], n;
	char line[16];

	switch (p->kind) {
	case SP_TAB:
		if (p->i >= 0 && p->i < MT_COUNT)
			open_tab(p->i);
		break;
	case SP_VIEW:
		blocked_view(p->i);
		break;
	case SP_ROW:
		m->ask = false;
		if (m->tab == MT_TELLS && p->i >= 0 && p->i < m->nth)
			m->sel = p->i;
		else if (m->tab == MT_MAIL)
			m->mail_sel = p->i;
		else if (m->tab == MT_LS && p->i >= 0 && p->i < 2)
			m->ls_sel = p->i;
		else if (m->tab == MT_BLOCKED && m->view == 0)
			m->bsel = p->i;
		else if (m->tab == MT_BLOCKED)
			m->msel = p->i;
		break;
	case SP_YES:
		if (m->ask && m->msel >= 0 && m->msel < m->nmuted &&
		    mods_assist(m->muted[m->msel].name, MOD_ASSIST_UNMUTE))
			load_muted();
		m->ask = false;
		break;
	case SP_NO:
		m->ask = false;
		break;
	case SP_ACT:
		if (m->tab == MT_TELLS)
			return tell_act(p->i);
		if (m->tab == MT_BLOCKED)
			return blocked_act(p->i);
		if (S.fake[SOCIAL_MESSAGES])
			break;
		if (m->tab == MT_LS) {
			snprintf(line, sizeof(line), "%s", LS_CMDS[m->ls_sel]);
			xi_chat_queue(1, line);
			return SOCIAL_CLOSE;
		}
		n = mail_rows(idx, (int)SDL_arraysize(idx));
		return mods_friend_messages(
			       m->mail_sel >= 0 && m->mail_sel < n ?
				       &S.f.list[idx[m->mail_sel]] :
				       NULL) ?
			       SOCIAL_CLOSE :
			       SOCIAL_STAY;
	default:
		break;
	}
	return SOCIAL_STAY;
}

const Spot *spot_at(float x, float y)
{
	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x >= s->a.x && x < s->b.x && y >= s->a.y && y < s->b.y)
			return s;
	}
	return NULL;
}

bool in_list(float x, float y)
{
	return x >= S.list_a.x && x < S.list_b.x && y >= S.list_a.y &&
	       y < S.list_b.y;
}

} // namespace

bool social_ready(int screen)
{
	if (screen == SOCIAL_SEARCH)
		return mods_search_ready() || env_on("XI_MODS_FAKE_SEARCH");
	if (screen == SOCIAL_FRIENDS)
		return mods_friends_ready() || env_on("XI_MODS_FAKE_FRIENDS");
	/* tells need nothing of the build */
	return screen == SOCIAL_MESSAGES;
}

void social_open(int screen)
{
	S.depth = 0;
	enter(screen);
}

void social_close(void)
{
	leave();
	S.screen = -1;
	S.depth = 0;
}

void social_frame(void)
{
	if (S.screen == SOCIAL_SEARCH)
		search_frame();
	else if (S.screen == SOCIAL_FRIENDS)
		friends_frame();
	else if (S.screen == SOCIAL_MESSAGES)
		messages_frame();
}

/* "Name>> text" to you, ">>Name : text" from you. */
void social_chat(int mode, const char *text)
{
	char line[320], name[17];
	const char *e, *msg;
	size_t n;

	if (mode != 4 && mode != 12)
		return;
	res_utf8(text, (size_t)-1, line, sizeof(line), 0);
	if (mode == 4) {
		if (strncmp(line, ">>", 2) || !(e = strstr(line, " : ")))
			return;
		n = (size_t)(e - line - 2);
		msg = e + 3;
		e = line + 2;
	} else {
		if (!(msg = strstr(line, ">>")))
			return;
		n = (size_t)(msg - line);
		e = line;
		msg += 2;
	}
	n = SDL_min(n, sizeof(name) - 1);
	memcpy(name, e, n);
	name[n] = 0;
	while (n && name[n - 1] == ' ')
		name[--n] = 0;
	while (*msg == ' ')
		++msg;
	if (is_name(name))
		add_tell(name, mode == 4, msg);
}

void social_search_name(const char *name)
{
	snprintf(S.s.name, sizeof(S.s.name), "%s", name);
	run_search();
}

/* As the Party menu's Find Member: only Seeking Party (flags 0x8020). */
void social_search_seeking(void)
{
	for (int c = 0; c < NCHIPS; ++c)
		S.s.on[c] = CHIPS[c].token && !strcmp(CHIPS[c].token, "INV");
	S.s.open_chip = -1;
	S.s.name[0] = 0;
	run_search();
}

void social_open_tells(const char *name)
{
	int i = find_thread(name);

	S.m.tab = MT_TELLS;
	if (i >= 0)
		S.m.sel = i;
}

void social_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	S.pt = pt;
	S.nspots = 0;
	S.list_a = S.list_b = ImVec2(0, 0);
	if (S.screen == SOCIAL_SEARCH)
		draw_search(dl, a, b);
	else if (S.screen == SOCIAL_FRIENDS)
		draw_friends(dl, a, b);
	else if (S.screen == SOCIAL_MESSAGES)
		draw_messages(dl, a, b);
}

int social_pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return SOCIAL_STAY;
		S.held = id;
		S.press = s ? *s : Spot{};
		S.dragging = false;
		S.in_list = in_list(x, y);
		S.y0 = y;
		S.scroll0 = S.scroll;
		return SOCIAL_STAY;
	}
	if (id != S.held)
		return SOCIAL_STAY;
	if (phase == MOD_MOVE) {
		if (!S.in_list)
			return SOCIAL_STAY;
		if (!S.dragging && fabsf(y - S.y0) >= P(DRAG))
			S.dragging = true;
		if (S.dragging)
			S.scroll = SDL_clamp(S.scroll0 - (y - S.y0), 0.0f,
					     S.scroll_max);
		return SOCIAL_STAY;
	}
	Spot p = S.press;
	bool dragged = S.dragging;

	S.held = -1;
	S.press = Spot{};
	S.dragging = false;
	if (phase == MOD_CANCEL || dragged || p.kind == SP_NONE)
		return SOCIAL_STAY;
	const Spot *over = spot_at(x, y);
	if (!over || over->kind != p.kind || over->i != p.i)
		return SOCIAL_STAY;
	if (p.kind == SP_BACK)
		return go_back() ? SOCIAL_STAY : SOCIAL_BACK;
	if (p.kind == SP_CLOSE)
		return SOCIAL_CLOSE;
	if (S.screen == SOCIAL_SEARCH)
		return search_tap(&p);
	if (S.screen == SOCIAL_FRIENDS)
		return friends_tap(&p);
	return messages_tap(&p);
}

int social_escape(void)
{
	if (S.screen == SOCIAL_SEARCH && S.s.open_chip >= 0) {
		S.s.open_chip = -1;
		return 1;
	}
	if (S.screen == SOCIAL_MESSAGES && S.m.ask) {
		S.m.ask = false;
		return 1;
	}
	return go_back();
}
