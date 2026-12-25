/*
 * Chat: a touch replacement for the game's chat log. The game still takes
 * and sends every line; this mod only shows them, in two states:
 *
 *  - Peek: the newest three lines in the top left, over a fading shade.
 *    They fade after ten seconds. Pull down on it for the full log.
 *  - Full: a sheet over the left two thirds of the screen with tabs (All,
 *    Party, LS 1, LS 2, Tells, Battle), the log with times, phrase chips,
 *    and the input row: channel pill, the typed line and Send. The party
 *    list on the right stays in view. Swipe up on it to close it.
 *
 * The + tab makes a tab from any mix of channels, up to three. Holding a
 * made tab opens it again to change or remove it.
 *
 * The pill shows where the next line goes, in its channel's colour, and
 * opens a list of channels. A channel typed as a command (/p, /l2) moves
 * the pill too. While the game's input line is open the sheet shows,
 * and with the keyboard up it shrinks to the newest four lines above it.
 *
 * The state is kept in <data>/mod_chat.cfg. A tell that comes while the
 * sheet is closed shows a card with reply phrases, so a reply needs no
 * keyboard.
 *
 * Holding a line in Full opens the game's menu for its sender: Tell,
 * Request, Copy to Clipboard, Search and Target, and on Assist channel
 * lines Warn Player, Thumbs Up and Mute Player, which ask first.
 *
 * Lines come from the game's chat_add (host/addons/hooks.c), in game text.
 * XI_MODS_FAKE_CHAT=1 adds a sample line of each kind the menu reads.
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

/* What a line is, by the chat_add mode the game gives it. */
enum Chan {
	CH_SAY,
	CH_SHOUT,
	CH_TELL,
	CH_PARTY,
	CH_LS1,
	CH_LS2,
	CH_UNITY,
	CH_EMOTE,
	CH_YELL,
	CH_BATTLE, /* battle and system lines: everything else */
	CH_COUNT,
};

Chan chan_of(int mode)
{
	switch (mode) {
	case 1: /* our own lines go out with these */
	case 9:
		return CH_SAY;
	case 2:
	case 10:
		return CH_SHOUT;
	case 3:
	case 11:
		return CH_YELL;
	case 4:
	case 12:
		return CH_TELL;
	case 5:
	case 13:
		return CH_PARTY;
	case 6:
	case 14:
		return CH_LS1;
	case 213:
	case 214:
		return CH_LS2;
	case 211:
	case 212:
		return CH_UNITY;
	case 7:
	case 15:
		return CH_EMOTE;
	default:
		return CH_BATTLE;
	}
}

const ImU32 CHAN_COLOR[CH_COUNT] = {
	IM_COL32(235, 238, 242, 255), IM_COL32(255, 170, 110, 255),
	IM_COL32(255, 140, 200, 255), IM_COL32(110, 210, 255, 255),
	IM_COL32(140, 230, 140, 255), IM_COL32(190, 240, 160, 255),
	IM_COL32(240, 220, 120, 255), IM_COL32(180, 185, 195, 255),
	IM_COL32(255, 154, 122, 255), IM_COL32(170, 175, 185, 255),
};

/* The game's Font Colors settings, by channel: the colours the log uses. */
const int CHAN_CONFIG[CH_COUNT] = { 27, 28, 29, 30, 31, 179, 176, 32, 155, 47 };

/*
 * The game's log colours (2026-12-03). A line's chat mode picks a colour
 * id (the table at 0x1036f8c0), and the id a colour (0x1036f720). Most
 * ids are the player's Font Colors, the rest fixed. 0: white.
 */
const uint8_t MODE_COLOR_ID[224] = {
	0,    0x54, 0x55, 0x6c, 0x56, 0x57, 0x58, 0x59, 0x69, 0x54, 0x55, 0x6c,
	0x56, 0x57, 0x58, 0x59, 0x69, 0x5a, 0x5a, 0,	0x63, 0x67, 0x62, 0x62,
	0x62, 0x63, 0x67, 0x62, 0x5d, 0x61, 0x5c, 0x5c, 0x63, 0x67, 0x62, 0x62,
	0x45, 0x4e, 0x44, 0x4c, 0x63, 0x67, 0x62, 0x62, 0x42, 0,    0,	  0,
	0,    0,    0x68, 0x68, 0x68, 0x4e, 0x42, 0x68, 0x5e, 0x5f, 0x68, 0x60,
	0x64, 0x65, 0x68, 0x66, 0x64, 0x65, 0x68, 0x66, 0x66, 0x66, 0x61, 0x67,
	0x67, 0,    0,	  0,	0,    0,    0,	  0,	0x68, 0x5e, 0x5f, 0x68,
	0x61, 0x68, 0x64, 0x65, 0x68, 0x67, 0x68, 0x64, 0x65, 0x68, 0x67, 0,
	0,    0,    0,	  0,	0x68, 0x5e, 0x5f, 0x68, 0x61, 0x68, 0x64, 0x65,
	0x68, 0x67, 0x68, 0x64, 0x65, 0x68, 0x67, 0,	0,    0,    0,	  0,
	0,    0x6a, 0x68, 0x44, 0x44, 0x44, 0x44, 0x6a, 0x6a, 0x6a, 0x6a, 0x6a,
	0x6a, 0x6a, 0x6a, 0x6a, 0x6a, 0x6a, 0x6a, 0x6a, 0x6a, 0x45, 0x5b, 0x5b,
	0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x5b, 0x45, 0x45,
	0x45, 0x42, 0x4f, 0x45, 0x43, 0x43, 0x62, 0x63, 0x67, 0x62, 0x4e, 0x4c,
	0x68, 0x68, 0x66, 0x68, 0x68, 0x67, 0x65, 0x64, 0x65, 0x68, 0x64, 0x68,
	0x68, 0x67, 0x65, 0x64, 0x67, 0x63, 0x67, 0x62, 0x62, 0x66, 0x5b, 0x42,
	0,    0,    0,	  0,	0,    0,    0,	  0,	0x51, 0x51, 0,	  0,
	0x4f, 0x58, 0x6b, 0x46, 0x59, 0x51, 0x57, 0x6d, 0x6d, 0x6e, 0x6e, 0x6f,
	0x6f, 0x6e, 0x6f, 0x70, 0x70, 0x71, 0x71, 0,
};

/* The fixed colours, as drawn. */
const struct {
	uint8_t id;
	uint32_t rgb;
} ID_RGB[] = {
	{ 0x41, 0x202020 }, { 0x43, 0x808080 }, { 0x44, 0xff5868 },
	{ 0x45, 0xffff20 }, { 0x46, 0x80a0ff }, { 0x47, 0x60a0ff },
	{ 0x48, 0xe020ff }, { 0x49, 0xff80ff }, { 0x4c, 0xff4040 },
	{ 0x4e, 0xd0d080 }, { 0x4f, 0x00ff00 }, { 0x50, 0xe0ffe0 },
	{ 0x51, 0xa040ff }, { 0x52, 0x40ffff }, { 0x53, 0x20ff80 },
	{ 0x6b, 0xffffa0 }, { 0x6f, 0x00ff00 }, { 0x8f, 0xff40c0 },
};

/* The Font Colors id a colour id follows (0x1012b500), else 0. */
int id_config(int id)
{
	if (id >= 0x54 && id <= 0x6a)
		return 27 + id - 0x54;
	switch (id) {
	case 0x6c:
		return 155;
	case 0x6d:
		return 176;
	case 0x6e:
		return 179;
	case 0x70:
		return 203;
	case 0x71:
		return 204;
	}
	return 0;
}

enum Tab { T_ALL, T_PARTY, T_LS1, T_LS2, T_TELLS, T_BATTLE, T_COUNT };

const char *const TAB_NAME[T_COUNT] = { "All",	"Party", "LS 1",
					"LS 2", "Tells", "Battle" };

/* The channels by name, for the + tab's picker. */
const char *const CHAN_NAME[CH_COUNT] = { "Say",  "Shout", "Tell",  "Party",
					  "LS 1", "LS 2",  "Unity", "Emote",
					  "Yell", "Battle" };

/* Tabs the player makes with +, after the fixed ones: a channel mask each. */
enum { MAX_CUSTOM = 3, TABS_MAX = T_COUNT + MAX_CUSTOM };
uint32_t g_custom[MAX_CUSTOM];
int g_ncustom;

bool in_tab(int tab, Chan c)
{
	if (tab >= T_COUNT)
		return tab - T_COUNT < g_ncustom &&
		       (g_custom[tab - T_COUNT] >> c & 1);
	switch (tab) {
	case T_PARTY:
		return c == CH_PARTY;
	case T_LS1:
		return c == CH_LS1;
	case T_LS2:
		return c == CH_LS2;
	case T_TELLS:
		return c == CH_TELL;
	case T_BATTLE:
		return c == CH_BATTLE;
	default:
		return true;
	}
}

/* Where the next line goes: the channel pill. */
enum Say {
	S_SAY,
	S_PARTY,
	S_LS1,
	S_LS2,
	S_TELL,
	S_SHOUT,
	S_YELL,
	S_UNITY,
	S_COUNT
};

/* the pill's name, then the list's */
const char *const SAY_NAME[S_COUNT] = { "Say",	"Party", "LS 1", "LS 2",
					"Tell", "Shout", "Yell", "Unity" };
const char *const SAY_LONG[S_COUNT] = { "Say",	       "Party", "Linkshell 1",
					"Linkshell 2", "Tell",	"Shout",
					"Yell",	       "Unity" };
const char *const SAY_CMD[S_COUNT] = { "/s ", "/p ",  "/l ", "/l2 ",
				       "/t ", "/sh ", "/y ", "/u " };
const Chan SAY_CHAN[S_COUNT] = { CH_SAY,  CH_PARTY, CH_LS1,  CH_LS2,
				 CH_TELL, CH_SHOUT, CH_YELL, CH_UNITY };

/* The game's commands for each channel, short and long. */
const struct {
	const char *cmd;
	int say;
} CMDS[] = {
	{ "/s", S_SAY },    { "/say", S_SAY },
	{ "/p", S_PARTY },  { "/party", S_PARTY },
	{ "/l", S_LS1 },    { "/linkshell", S_LS1 },
	{ "/l2", S_LS2 },   { "/linkshell2", S_LS2 },
	{ "/t", S_TELL },   { "/tell", S_TELL },
	{ "/sh", S_SHOUT }, { "/shout", S_SHOUT },
	{ "/y", S_YELL },   { "/yell", S_YELL },
	{ "/u", S_UNITY },  { "/unity", S_UNITY },
};

/*
 * Auto-translate phrases, sent as the game's own tokens (FD 02 02 hi lo
 * FD): every reader sees them in their own language.
 */
struct Phrase {
	const char *label;
	unsigned char hi, lo;
};

const Phrase PHRASES[] = {
	{ "Thank you.", 0x01, 0x0c },  { "Yes, please.", 0x03, 0x03 },
	{ "Understood.", 0x03, 0x04 }, { "Ready!", 0x05, 0x05 },
	{ "I'm sorry.", 0x01, 0x05 },  { "Hello!", 0x01, 0x0b },
	{ "Busy now.", 0x03, 0x05 }, /* "I'm sorry. I'm busy now." */
};
const int NPHRASES = (int)(sizeof(PHRASES) / sizeof(PHRASES[0]));
/* the tell card's two replies */
const int REPLY_YES = 1, REPLY_BUSY = 6;

/* the values are kept in mod_chat.cfg */
enum State { PEEK = 1, FULL = 2 };

enum {
	NLINES = 400,
	LINE_MAX = 320,
	PEEK_LINES = 3,
	KEYS_LINES = 4, /* with the keyboard up */
};

const float TELL_NS = 15e9f, HOLD_NS = 0.5e9f, PEEK_NS = 10e9f;

/* in points */
const float MARGIN = 12, PEEK_W = 300, PEEK_FONT = 13, FONT = 14,
	    SPACING = 1.35f, PAD = 14, TAB_H = 34, CHIP_H = 30, INPUT_H = 40,
	    LIST_W = 210, LIST_ROW = 34, CHIP_GAP = 6, SWIPE = 24, MENU_W = 240,
	    MENU_ROW = 44, STILL = 10, SEND_W = 70;
/* of the screen's width */
const float SHEET_W = 0.66f;

const ImU32 SHEET_BG = IM_COL32(10, 10, 10, 240),
	    LIST_BG = IM_COL32(16, 16, 16, 255),
	    RULE = IM_COL32(42, 42, 42, 255),
	    STAMP = IM_COL32(107, 107, 107, 255),
	    LABEL = IM_COL32(154, 154, 154, 255),
	    CHIP_EDGE = IM_COL32(107, 107, 107, 255),
	    SOFT = IM_COL32(207, 207, 207, 255),
	    WHITE = IM_COL32(255, 255, 255, 255),
	    BLACK = IM_COL32(0, 0, 0, 255);

struct Line {
	Chan chan;
	int mode;
	int color_mode; /* the mode whose colour it takes */
	uint32_t seq;
	uint64_t when;
	char stamp[6]; /* the local time it came, "21:02" */
	int who; /* bytes of the sender's part, as "Name :", or 0 */
	char text[LINE_MAX];
};

/* The line menu's rows: the game's charlnk menu, without Cancel Request. */
enum LineAct {
	LA_TELL,
	LA_REQUEST,
	LA_COPY,
	LA_SEARCH,
	LA_TARGET,
	LA_WARN, /* these three only on Assist channel lines */
	LA_THUMBS,
	LA_MUTE,
	LA_COUNT,
};

const char *const LA_NAME[LA_COUNT] = {
	"Tell",	  "Request",	 "Copy to Clipboard", "Search",
	"Target", "Warn Player", "Thumbs Up",	      "Mute Player",
};

/* Their questions, from the game's help strings 1047-1049. */
const char *const LA_ASK[LA_COUNT] = {
	NULL,
	NULL,
	NULL,
	NULL,
	NULL,
	"Issue a warning?",
	"Give a thumbs up?",
	"Add to the Mute list?",
};

const int LA_ASSIST[LA_COUNT] = {
	0, 0, 0, 0, 0, MOD_ASSIST_WARN, MOD_ASSIST_THUMBS_UP, MOD_ASSIST_MUTE,
};

/* A line the log shows, for finding the one held. */
struct Shown {
	uint32_t seq;
	float y0, y1;
};

/* A spot to press, in the addons' pixels. */
enum Kind {
	K_NONE,
	K_TAB,
	K_CLOSE,
	K_PILL,
	K_LIST, /* the channel list's row i */
	K_FIELD,
	K_SEND,
	K_CHIP,
	K_COMMANDS,
	K_REPLY,
	K_PEEK,
	K_LOG,
	K_SHEET,
	K_MENU, /* the line menu's row i */
	K_ASK_YES,
	K_ASK_NO,
	K_PLUS,
	K_PICK, /* the picker's channel i */
	K_PICK_OK,
	K_PICK_REMOVE,
	K_PICK_CANCEL,
	K_PICK_BOX, /* the picker: keeps presses from the log */
};

struct Spot {
	Kind kind;
	int i;
	ImVec2 a, b;
};

struct St {
	Line lines[NLINES];
	int head = 0, count = 0; /* a ring: head is the next to write */
	uint32_t seq = 0;
	int unread[TABS_MAX] = {};
	State state = PEEK;
	bool sheet = false; /* Full holds the shared sheet */
	int tab = T_ALL;
	int say = S_SAY;
	char tell_to[32] = ""; /* the last who sent us a tell */
	char tell_text[LINE_MAX] = "";
	uint64_t tell_when = 0;
	/* the input line opens, then takes the channel's command or slash */
	int typing_wait = 0;
	bool slash = false;
	bool list = false; /* the channel list is open */
	/* the + tab's picker: the tab it edits (-1: a new one), its channels */
	bool pick = false;
	int pick_tab = -1;
	uint32_t pick_mask = 0;
	ImU32 color[CH_COUNT] = {}; /* 0: not read yet */
	ImU32 mode_color[256] = {}; /* by chat mode; 0: not read yet */
	uint64_t color_ns = 0;
	float scroll = 0, scroll0 = 0; /* the log, pixels up from the newest */
	Spot spots[48];
	int nspots = 0;
	Spot press = {};
	int held = -1;
	float x0 = 0, y0 = 0;
	float pt = 1;
	ImVec2 log_a, log_b;
	/* a hold on the log: when it went down, and whether it moved */
	uint64_t down_ns = 0;
	bool moved = false;
	Shown shown[64];
	int nshown = 0;
	/* the line menu: its sender, line and place; ask: the row asking */
	bool menu = false, assist = false;
	int ask = -1;
	uint32_t menu_seq = 0;
	char name[17] = "";
	char menu_text[LINE_MAX] = "";
	float menu_x = 0, menu_y = 0; /* where the line was held */
	char cfg[1100] = "";
	bool fake = false; /* XI_MODS_FAKE_CHAT: sample lines still to add */
} S;

/* --- lines --------------------------------------------------------------- */

/* "Name>> text" or ">>Name text": the name of who sent a tell. */
void tell_name(const char *t, char *out, size_t cap)
{
	const char *gt = strstr(t, ">>");
	size_t n;

	out[0] = 0;
	if (!gt || gt == t)
		return;
	n = (size_t)(gt - t);
	if (n >= cap)
		n = cap - 1;
	memcpy(out, t, n);
	out[n] = 0;
	while (n && out[n - 1] == ' ')
		out[--n] = 0;
}

/* How much of a line is its sender, by the game's line formats. */
int who_len(const char *t)
{
	const char *e = NULL;
	int n = 0;

	if (t[0] == '(')
		e = strstr(t, ") "), n = 1;
	else if (t[0] == '<' || t[0] == '[')
		e = strstr(t, "> "), n = 1;
	else if (t[0] == '{')
		e = strstr(t, "} "), n = 1;
	else {
		const char *tell = strstr(t, ">> "), *say = strstr(t, " : ");

		e = tell && (!say || tell < say) ? tell : say;
		n = 2;
	}
	if (!e || e - t + n > 40)
		return 0;
	return (int)(e - t) + n;
}

void stamp(char *out, size_t cap)
{
	SDL_Time now;
	SDL_DateTime dt;

	out[0] = 0;
	if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &dt, true))
		snprintf(out, cap, "%02d:%02d", dt.hour, dt.minute);
}

/* Bytes of a 7F code, which the log never draws (0x10129a70). */
int code_len(unsigned char b)
{
	if (b >= 0x34 && b <= 0x36)
		return 3;
	return b == 0x38 ? 4 : 2;
}

/*
 * Drops the log's own codes, which res_utf8 does not know: 1E xx and
 * 1F xx change the colour, and the 7F codes are for the game alone.
 * Their later bytes are often printable, so they go whole. Returns the
 * mode of a 1F code that opens the line, whose colour it takes, else -1.
 */
int strip_codes(const char *in, char *out, size_t cap)
{
	size_t n = 0;
	int lead = -1;

	while (*in && n + 1 < cap) {
		unsigned char b = (unsigned char)*in;
		int len = b == 0x7f ? code_len((unsigned char)in[1]) : 2;

		if ((b == 0x1e || b == 0x1f || b == 0x7f) &&
		    strnlen(in, len) == (size_t)len) {
			if (b == 0x1f && !n)
				lead = (unsigned char)in[1];
			in += len;
			continue;
		}
		/* an auto-translate phrase, FD .. FD, holds any bytes */
		if (b == 0xfd && strnlen(in, 6) == 6 &&
		    (unsigned char)in[5] == 0xfd && n + 6 < cap) {
			memcpy(out + n, in, 6);
			n += 6;
			in += 6;
			continue;
		}
		/* a lead byte: copy its pair whole, it may hold 1E or 1F */
		if (((b >= 0x81 && b <= 0x9f) || (b >= 0xe0 && b <= 0xef) ||
		     (b >= 0xfa && b <= 0xfc)) &&
		    in[1] && n + 2 < cap) {
			out[n++] = *in++;
			out[n++] = *in++;
			continue;
		}
		out[n++] = *in++;
	}
	out[n] = 0;
	return lead;
}

void chat(int mode, const char *text)
{
	Line *l = &S.lines[S.head];
	Chan c = chan_of(mode);
	char raw[sizeof(l->text)];

	if (mode == 150 || mode == 151)
		return; /* the event window's, never the log's */
	int lead = strip_codes(text, raw, sizeof(raw));

	res_utf8(raw, (size_t)-1, l->text, sizeof(l->text), 0);
	if (!l->text[0])
		return;
	l->chan = c;
	l->mode = mode;
	l->color_mode = lead >= 0 ? lead : mode;
	l->seq = ++S.seq;
	l->when = SDL_GetTicksNS();
	stamp(l->stamp, sizeof(l->stamp));
	l->who = c == CH_BATTLE || c == CH_EMOTE ? 0 : who_len(l->text);
	S.head = (S.head + 1) % NLINES;
	if (S.count < NLINES)
		++S.count;
	for (int t = 0; t < T_COUNT + g_ncustom; ++t)
		if (in_tab(t, c) && !(S.state == FULL && S.tab == t))
			++S.unread[t];
	if (mode == 12) { /* a tell to us */
		tell_name(l->text, S.tell_to, sizeof(S.tell_to));
		if (S.tell_to[0]) {
			snprintf(S.tell_text, sizeof(S.tell_text), "%s",
				 l->text);
			S.tell_when = l->when;
		}
	}
}

/* The n-th newest line, 0 the newest. */
const Line *line_at(int n)
{
	return &S.lines[((S.head - 1 - n) % NLINES + NLINES) % NLINES];
}

/* The held line, by the number it came in with. */
const Line *line_by_seq(uint32_t seq)
{
	for (int n = 0; n < S.count; ++n)
		if (line_at(n)->seq == seq)
			return line_at(n);
	return NULL;
}

bool assist_mode(int mode)
{
	return mode >= 219 && mode <= 222;
}

/* The text between open and close, from the first open. */
void between(const char *t, char open, char close, char *out, size_t cap)
{
	const char *a = strchr(t, open), *b = a ? strchr(a + 1, close) : NULL;
	size_t n;

	out[0] = 0;
	if (!b)
		return;
	n = SDL_min((size_t)(b - a - 1), cap - 1);
	memcpy(out, a + 1, n);
	out[n] = 0;
}

/* The text before stop, after any marks in front of the name. */
void before(const char *t, const char *stop, char *out, size_t cap)
{
	const char *e = strstr(t, stop);
	size_t n;

	out[0] = 0;
	while (*t && !SDL_isalpha((unsigned char)*t))
		++t;
	if (!e || e < t)
		return;
	n = SDL_min((size_t)(e - t), cap - 1);
	memcpy(out, t, n);
	out[n] = 0;
}

/*
 * Who sent a line, from the game's line formats (2026-12-03 0x10078350
 * and on): "Name : text", "Name>> text", ">>Name : text" (a tell you
 * sent), "(Name) text", "<Name> text", "{Name} text", "Name(J) : text".
 * Empty when it is not a player's line.
 */
void line_name(const Line *l, char *out, size_t cap)
{
	const char *t = l->text;
	size_t n;

	out[0] = 0;
	if (assist_mode(l->mode))
		before(t, "(", out, cap);
	else if (l->chan == CH_TELL && !strncmp(t, ">>", 2))
		before(t + 2, " :", out, cap);
	else if (l->chan == CH_TELL)
		tell_name(t, out, cap);
	else if (l->chan == CH_PARTY)
		between(t, '(', ')', out, cap);
	else if (l->chan == CH_LS1 || l->chan == CH_LS2)
		between(t, '<', '>', out, cap);
	else if (l->chan == CH_UNITY)
		between(t, '{', '}', out, cap);
	else if (l->chan == CH_SAY || l->chan == CH_SHOUT)
		before(t, " :", out, cap);
	n = strlen(out);
	/* a character's name is 3-15 letters */
	for (size_t i = 0; i < n; ++i)
		if (!SDL_isalpha((unsigned char)out[i]))
			n = 0;
	if (n < 3 || n > 15)
		out[0] = 0;
}

/* Empty before the party list is up. */
void own(char out[19])
{
	uint32_t p = xi_game_party_member(0);

	out[0] = 0;
	if (!p)
		return;
	xi_game_rd(p + 0x06, out, 18); /* partymember_t's name */
	out[18] = 0;
}

bool own_name(const char *name)
{
	char me[19];

	own(me);
	return me[0] && !SDL_strcasecmp(me, name);
}

/*
 * XI_MODS_FAKE_CHAT=1: a line of each kind the line menu reads, in the
 * game's formats, once the party list is up.
 */
void fake_chat(void)
{
	static const struct {
		int mode;
		const char *text;
	} LINES[] = {
		{ 9, "Corvina : Anyone selling Fire Crystals?" },
		{ 13, "(Aerith) Ready when you are." },
		{ 14, "<Belgarion> Dynamis tonight, meet in Jeuno." },
		{ 12, "Aerith>> Meet at the Chocobo stables." },
		{ 4, ">>Aerith : On my way." },
		{ 220, "Dhalmel(J) : How do I start a Trust?" },
	};
	char me[19], line[64];

	own(me);
	if (!me[0])
		return;
	for (const auto &l : LINES)
		chat(l.mode, l.text);
	snprintf(line, sizeof(line), "%s : Hello!", me);
	chat(1, line);
	S.fake = false;
}

/* --- doing things -------------------------------------------------------- */

void load_cfg(void)
{
	FILE *f;
	int st = PEEK, tab = T_ALL, say = S_SAY;

	snprintf(S.cfg, sizeof(S.cfg), "%smod_chat.cfg", xi_data_dir());
	f = fopen(S.cfg, "r");
	g_ncustom = 0;
	if (f) {
		unsigned m[MAX_CUSTOM] = {};
		int n = 0;

		if (fscanf(f, "state=%d tab=%d say=%d", &st, &tab, &say) != 3)
			st = PEEK, tab = T_ALL, say = S_SAY;
		else if (fscanf(f, " tabs=%d %x %x %x", &n, &m[0], &m[1],
				&m[2]) >= 1)
			for (int i = 0; i < SDL_clamp(n, 0, MAX_CUSTOM); ++i)
				if (m[i])
					g_custom[g_ncustom++] = m[i];
		fclose(f);
	}
	S.state = st == FULL ? FULL : PEEK;
	S.tab = SDL_clamp(tab, 0, T_COUNT + g_ncustom - 1);
	S.say = SDL_clamp(say, 0, S_COUNT - 1);
}

void save_cfg(void)
{
	FILE *f = S.cfg[0] ? fopen(S.cfg, "w") : NULL;

	if (!f)
		return;
	fprintf(f, "state=%d tab=%d say=%d\n", (int)S.state, S.tab, S.say);
	fprintf(f, "tabs=%d", g_ncustom);
	for (int i = 0; i < g_ncustom; ++i)
		fprintf(f, " %x", g_custom[i]);
	fprintf(f, "\n");
	fclose(f);
}

void close_menu(void)
{
	S.menu = false;
	S.ask = -1;
}

void set_state(State st)
{
	if (st != FULL)
		close_menu();
	S.state = st;
	S.scroll = 0;
	if (st == FULL)
		S.unread[S.tab] = 0;
	S.sheet = st == FULL;
	if (S.sheet)
		mods_sheet_claim(&MOD_CHAT);
	else
		mods_sheet_release(&MOD_CHAT);
	save_cfg();
}

/* The command a line to channel `say` starts with. */
void say_cmd(int say, const char *to, char *out, size_t cap)
{
	if (say == S_TELL)
		snprintf(out, cap, "/t %s ", to);
	else
		snprintf(out, cap, "%s", SAY_CMD[say]);
}

void send_phrase(int say, const char *to, const Phrase *p)
{
	char line[96];
	size_t n;

	if (say == S_TELL && !to[0])
		return;
	say_cmd(say, to, line, sizeof(line) - 7);
	n = strlen(line);
	line[n++] = (char)0xfd;
	line[n++] = 0x02;
	line[n++] = 0x02;
	line[n++] = (char)p->hi;
	line[n++] = (char)p->lo;
	line[n++] = (char)0xfd;
	line[n] = 0;
	xi_chat_queue(1, line);
}

/*
 * The game's input line, started with the channel's command, or with a
 * slash for a command of the player's own.
 */
void open_input(bool slash = false)
{
	if (xi_chat_typing())
		return;
	S.slash = slash;
	if (mods_game_hooks())
		mods_cmd_action(4); /* the command menu's Chat */
	else
		mods_press_key(SDL_SCANCODE_SPACE);
	S.typing_wait = 30;
}

/* A hold on the log at (x, y): the menu for that line's sender. */
void open_menu(float x, float y)
{
	const Line *l = NULL;

	for (int i = 0; i < S.nshown; ++i)
		if (y >= S.shown[i].y0 && y < S.shown[i].y1)
			l = line_by_seq(S.shown[i].seq);
	if (!l)
		return;
	line_name(l, S.name, sizeof(S.name));
	if (!S.name[0] || own_name(S.name))
		return;
	S.menu = true;
	S.ask = -1;
	S.menu_seq = l->seq;
	S.assist = assist_mode(l->mode);
	S.menu_x = x;
	S.menu_y = y;
	snprintf(S.menu_text, sizeof(S.menu_text), "%s", l->text);
}

/* The rows run what the game's own rows run (2026-12-03 0x1013a080). */
void run_menu(int act)
{
	char line[64];

	switch (act) {
	case LA_TELL:
		snprintf(line, sizeof(line), "/tell %s ", S.name);
		if (!mods_chat_open(line)) {
			snprintf(S.tell_to, sizeof(S.tell_to), "%s", S.name);
			S.say = S_TELL;
			open_input();
		}
		break;
	case LA_REQUEST:
		snprintf(line, sizeof(line), "/partyrequestcmd add %s", S.name);
		xi_chat_queue(1, line);
		break;
	case LA_COPY:
		SDL_SetClipboardText(S.menu_text);
		break;
	case LA_SEARCH:
		/* the main menu's Search, else the game's results window */
		if (!mods_ask_search(S.name)) {
			snprintf(line, sizeof(line), "/search %s", S.name);
			xi_chat_queue(1, line);
		}
		set_state(PEEK);
		break;
	case LA_TARGET:
		snprintf(line, sizeof(line), "/target %s", S.name);
		xi_chat_queue(1, line);
		break;
	default:
		if (act >= LA_WARN && act < LA_COUNT && S.assist) {
			S.ask = act;
			return;
		}
		break;
	}
	close_menu();
}

/* --- drawing ------------------------------------------------------------- */

float P(float points)
{
	return points * S.pt;
}

void spot(Kind k, int i, ImVec2 a, ImVec2 b)
{
	if (S.nspots < (int)(sizeof(S.spots) / sizeof(S.spots[0])))
		S.spots[S.nspots++] = Spot{ k, i, a, b };
}

bool pressed(Kind k, int i)
{
	return S.held >= 0 && S.press.kind == k && S.press.i == i;
}

/* A key: dark box, centred label. lit: chosen. */
void key(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, const char *text,
	 bool lit, ImU32 col = MOD_TEXT)
{
	ImFont *f = mod_font(1);
	float size = P(13);
	ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, text);

	dl->AddRectFilled(a, b,
			  lit		? MOD_KEY_LIT :
			  pressed(k, i) ? MOD_KEY_BG_DOWN :
					  MOD_KEY_BG);
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	dl->AddText(f, size,
		    ImVec2(a.x + (b.x - a.x - ts.x) / 2,
			   a.y + (b.y - a.y - ts.y) / 2),
		    lit ? MOD_TEXT_DARK : col, text);
	spot(k, i, a, b);
}

ImU32 chan_color(int c)
{
	return S.color[c] ? S.color[c] : CHAN_COLOR[c];
}

ImU32 half_scale(int v)
{
	return IM_COL32(SDL_min(2 * (v >> 16 & 0xff), 255),
			SDL_min(2 * (v >> 8 & 0xff), 255),
			SDL_min(2 * (v & 0xff), 255), 255);
}

/* A mode's colour as the game's log draws it; 0 when out of reach. */
ImU32 read_mode_color(int mode)
{
	int id = mode < (int)SDL_arraysize(MODE_COLOR_ID) ?
			 MODE_COLOR_ID[mode] :
			 0;
	int cfg = id_config(id);

	if (cfg) {
		int v = mods_config_get(cfg);

		return v == -1 ? 0 : half_scale(v);
	}
	for (const auto &r : ID_RGB)
		if (r.id == id)
			return IM_COL32(r.rgb >> 16, r.rgb >> 8 & 0xff,
					r.rgb & 0xff, 255);
	return IM_COL32(255, 255, 255, 255);
}

/* The player's colours, read again each second so a change shows. */
void read_colors(void)
{
	uint64_t now = SDL_GetTicksNS();

	if (S.color_ns && now - S.color_ns < 1000000000ull)
		return;
	S.color_ns = now;
	if (!mods_config_ready())
		return;
	for (int c = 0; c < CH_COUNT; ++c) {
		/*
		 * 0x80RRGGBB at half scale: 0x80 is full, as the game draws
		 * them. -1 when the game's settings are out of reach.
		 */
		int v = mods_config_get(CHAN_CONFIG[c]);

		if (v != -1)
			S.color[c] =
				IM_COL32(SDL_min(2 * (v >> 16 & 0xff), 255),
					 SDL_min(2 * (v >> 8 & 0xff), 255),
					 SDL_min(2 * (v & 0xff), 255), 255);
	}
	for (int m = 0; m < 256; ++m)
		S.mode_color[m] = read_mode_color(m);
}

ImU32 line_color(const Line *l)
{
	ImU32 c = S.mode_color[l->color_mode & 0xff];

	return c ? c : chan_color(l->chan);
}

ImU32 fade(ImU32 col, float alpha)
{
	unsigned a = (unsigned)((col >> IM_COL32_A_SHIFT) & 0xff);

	a = (unsigned)((float)a * SDL_clamp(alpha, 0.0f, 1.0f));
	return (col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

/* Label text in capitals, as the board's labels. */
void caps(const char *in, char *out, size_t cap)
{
	size_t n = 0;

	for (; *in && n + 1 < cap; ++in)
		out[n++] = (char)SDL_toupper((unsigned char)*in);
	out[n] = 0;
}

/* A line in three colours: [0, cut[0]), [cut[0], cut[1]), then the rest. */
struct Rich {
	const char *text;
	int cut[2];
	ImU32 col[3];
};

/*
 * Draws r wrapped to wrap, a run of one colour at a time. Returns its
 * height. draw false only measures; shadow puts a dark copy under it.
 */
float rich(ImDrawList *dl, ImFont *f, float size, ImVec2 at, float wrap,
	   const Rich &r, bool draw, bool shadow = false, float alpha = 1)
{
	const char *s = r.text, *end = s + strlen(s);
	float y = at.y, lh = size * SPACING;

	while (s < end) {
		const char *brk = f->CalcWordWrapPosition(size, s, end, wrap);
		const char *nl =
			(const char *)memchr(s, '\n', (size_t)(brk - s));

		if (nl)
			brk = nl;
		if (brk <= s && !nl)
			brk = s + 1;
		for (const char *q = s, *e; draw && q < brk; q = e) {
			int k = q - r.text < r.cut[0] ? 0 :
				q - r.text < r.cut[1] ? 1 :
							2;
			float x = at.x +
				  f->CalcTextSizeA(size, FLT_MAX, 0, s, q).x;

			e = k < 2 ? SDL_min(brk, r.text + r.cut[k]) : brk;
			if (shadow)
				dl->AddText(f, size,
					    ImVec2(x + P(1),
						   y + P(1) + (lh - size) / 2),
					    fade(IM_COL32(0, 0, 0, 200), alpha),
					    q, e);
			dl->AddText(f, size, ImVec2(x, y + (lh - size) / 2),
				    fade(r.col[k], alpha), q, e);
		}
		y += lh;
		s = brk;
		while (s < end && (*s == ' ' || *s == '\n'))
			++s;
	}
	return y - at.y;
}

/* A log line, its time if asked for, in its colour whole as the game's. */
Rich line_rich(const Line *l, bool with_stamp, char *buf, size_t cap)
{
	ImU32 col = line_color(l);
	int at = 0;

	if (with_stamp && l->stamp[0]) {
		snprintf(buf, cap, "%s %s", l->stamp, l->text);
		at = (int)strlen(l->stamp) + 1;
	} else {
		snprintf(buf, cap, "%s", l->text);
	}
	return Rich{ buf, { at, at + l->who }, { STAMP, col, col } };
}

/*
 * Lines, newest at the bottom, from b.y up; returns the top used.
 * record: keep where each line went, for a hold on it.
 */
float draw_lines(ImDrawList *dl, ImVec2 a, ImVec2 b, int tab, int max,
		 float skip, bool record = false)
{
	ImFont *f = mod_font(0);
	float size = P(FONT), wrap = b.x - a.x, y = b.y + skip;
	char buf[LINE_MAX + 8];
	int shown = 0;

	for (int n = 0; n < S.count && shown < max && y > a.y; ++n) {
		const Line *l = line_at(n);

		if (!in_tab(tab, l->chan))
			continue;
		Rich r = line_rich(l, true, buf, sizeof(buf));
		float lh = rich(dl, f, size, a, wrap, r, false);
		y -= lh;
		++shown;
		if (y > b.y)
			continue;
		if (record && S.nshown < (int)SDL_arraysize(S.shown))
			S.shown[S.nshown++] = Shown{ l->seq, y, y + lh };
		if (record && S.menu && l->seq == S.menu_seq)
			dl->AddRectFilled(ImVec2(a.x - P(4), y),
					  ImVec2(b.x + P(4), y + lh),
					  IM_COL32(255, 255, 255, 40));
		rich(dl, f, size, ImVec2(a.x, y), wrap, r, true);
	}
	return y;
}

/* Under the floating log. */
void draw_tell_card(ImDrawList *dl, uint64_t now, float top)
{
	ImFont *f = mod_font(0);
	float x = P(MARGIN), w = P(PEEK_W);
	float y = top + P(10);
	float size = P(FONT);
	ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, w - P(16), S.tell_text);
	ImVec2 a(x, y), b(x + w, y + ts.y + P(52));
	float alpha =
		SDL_min(1.0f, (TELL_NS - (float)(now - S.tell_when)) / 1e9f);

	dl->AddRectFilled(a, b, fade(IM_COL32(40, 16, 34, 220), alpha));
	dl->AddRect(a, b, fade(chan_color(CH_TELL), alpha), 0, 0, P(1));
	dl->AddText(f, size, ImVec2(a.x + P(8), a.y + P(6)),
		    fade(chan_color(CH_TELL), alpha), S.tell_text, NULL,
		    w - P(16));
	float cy = b.y - P(40), cx = a.x + P(8);
	const int replies[] = { REPLY_YES, REPLY_BUSY };
	for (int r : replies) {
		ImFont *bf = mod_font(1);
		ImVec2 cs =
			bf->CalcTextSizeA(P(13), FLT_MAX, 0, PHRASES[r].label);
		key(dl, K_REPLY, r, ImVec2(cx, cy),
		    ImVec2(cx + cs.x + P(20), cy + P(32)), PHRASES[r].label,
		    false);
		cx += cs.x + P(20) + P(CHIP_GAP);
	}
}

/*
 * The peek: the newest lines in the top left, over a shade that fades out
 * to the right, so the world shows through. Returns its bottom.
 */
float draw_peek(ImDrawList *dl, uint64_t now)
{
	const ImU32 SHADE = IM_COL32(0, 0, 0, 140),
		    CLEAR = IM_COL32(0, 0, 0, 0);
	const char *hint = "PULL DOWN FOR THE LOG";
	ImFont *f = mod_font(0), *bf = mod_font(1);
	float size = P(PEEK_FONT), wrap = P(PEEK_W), x = P(MARGIN);
	float y = P(MARGIN), h = 0, alpha[PEEK_LINES];
	char buf[PEEK_LINES][LINE_MAX + 8];
	Rich r[PEEK_LINES];
	int n = 0;

	/* the newest lines still in view, newest first */
	for (int i = 0; i < S.count && n < PEEK_LINES; ++i) {
		const Line *l = line_at(i);
		float age = (float)(now - l->when);

		if (age >= PEEK_NS + 1e9f)
			break;
		alpha[n] = SDL_min(1.0f, (PEEK_NS + 1e9f - age) / 1e9f);
		r[n] = line_rich(l, false, buf[n], sizeof(buf[n]));
		h += rich(dl, f, size, ImVec2(x, 0), wrap, r[n], false);
		++n;
	}
	float hint_h = P(11) + P(6);
	ImVec2 b(x + wrap, y + h + hint_h);

	dl->AddRectFilledMultiColor(ImVec2(0, y - P(6)),
				    ImVec2(b.x + P(40), b.y + P(6)), SHADE,
				    CLEAR, CLEAR, SHADE);
	for (int i = n - 1; i >= 0; --i)
		y += rich(dl, f, size, ImVec2(x, y), wrap, r[i], true, true,
			  alpha[i]);
	dl->AddText(bf, P(11), ImVec2(x, y + P(4)), LABEL, hint);
	/* the whole box takes taps and pulls, even when empty */
	spot(K_PEEK, 0, ImVec2(0, 0), ImVec2(b.x, b.y + P(6)));
	return b.y + P(6);
}

/* The line menu, by the line held, inside (sa, sb). */
void draw_menu(ImDrawList *dl, ImVec2 sa, ImVec2 sb)
{
	const ImU32 RED = IM_COL32(255, 143, 143, 255);
	float w = P(MENU_W), head = P(40), rh = P(MENU_ROW), h, x, y;
	int rows[LA_COUNT], n = 0;

	for (int i = 0; i < LA_COUNT; ++i)
		if (i < LA_WARN || S.assist)
			rows[n++] = i;
	h = S.ask >= 0 ? head + P(36) + rh + P(10) : head + (float)n * rh;
	x = SDL_clamp(S.menu_x - w / 2, sa.x + P(8), sb.x - w - P(8));
	y = SDL_clamp(S.menu_y - h / 2, sa.y + P(8), sb.y - h - P(8));
	ImVec2 a(x, y), b(x + w, y + h);

	dl->AddRectFilled(a, b, IM_COL32(14, 16, 20, 245));
	dl->AddRect(a, b, MOD_KEY_EDGE, 0, 0, P(1));
	mod_text(dl, true, P(15), ImVec2(a.x + P(12), a.y + P(11)), w - P(24),
		 MOD_TEXT, S.name);
	y = a.y + head;
	dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), MOD_KEY_EDGE, P(1));
	if (S.ask >= 0) {
		float kw = (w - P(30)) / 2;

		mod_text(dl, false, P(14), ImVec2(a.x + P(12), y + P(10)),
			 w - P(24), MOD_TEXT, LA_ASK[S.ask]);
		y += P(36);
		key(dl, K_ASK_YES, 0, ImVec2(a.x + P(10), y),
		    ImVec2(a.x + P(10) + kw, y + rh), "Yes", false);
		key(dl, K_ASK_NO, 0, ImVec2(b.x - P(10) - kw, y),
		    ImVec2(b.x - P(10), y + rh), "No", false);
		return;
	}
	for (int k = 0; k < n; ++k, y += rh) {
		int i = rows[k];
		ImVec2 ra(a.x, y), rb(b.x, y + rh);
		bool warn = i == LA_WARN || i == LA_MUTE;

		if (pressed(K_MENU, i))
			dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
		mod_text(dl, false, P(14),
			 ImVec2(a.x + P(14), y + (rh - P(17)) / 2), w - P(28),
			 warn ? RED : MOD_TEXT, LA_NAME[i]);
		if (k + 1 < n)
			dl->AddLine(ImVec2(a.x, rb.y), ImVec2(b.x, rb.y),
				    IM_COL32(255, 255, 255, 24), P(1));
		spot(K_MENU, i, ra, rb);
	}
}

/* An outlined box, filled while pressed. */
void box(ImDrawList *dl, Kind k, int i, ImVec2 a, ImVec2 b, ImU32 edge)
{
	if (pressed(k, i))
		dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
	dl->AddRect(a, b, edge, 0, 0, P(1));
	spot(k, i, a, b);
}

/* Text centred in (a, b). */
void centred(ImDrawList *dl, ImFont *f, float size, ImVec2 a, ImVec2 b,
	     ImU32 col, const char *text)
{
	ImVec2 ts = f->CalcTextSizeA(size, FLT_MAX, 0, text);

	dl->AddText(f, size,
		    ImVec2(a.x + (b.x - a.x - ts.x) / 2,
			   a.y + (b.y - a.y - ts.y) / 2),
		    col, text);
}

/*
 * A tab's name. A made tab is named for its channels: two by name, more
 * as the first and how many others.
 */
void tab_name(int t, char *out, size_t cap)
{
	uint32_t m;
	int n = 0, first = -1, second = -1;

	if (t < T_COUNT) {
		snprintf(out, cap, "%s", TAB_NAME[t]);
		return;
	}
	m = g_custom[t - T_COUNT];
	for (int c = 0; c < CH_COUNT; ++c) {
		if (!(m >> c & 1))
			continue;
		if (first < 0)
			first = c;
		else if (second < 0)
			second = c;
		++n;
	}
	if (n <= 1)
		snprintf(out, cap, "%s", first < 0 ? "" : CHAN_NAME[first]);
	else if (n == 2)
		snprintf(out, cap, "%s + %s", CHAN_NAME[first],
			 CHAN_NAME[second]);
	else
		snprintf(out, cap, "%s +%d", CHAN_NAME[first], n - 1);
}

/* The tab row, with + and Close at its end. Returns its bottom. */
float draw_tabs(ImDrawList *dl, float l, float r, float y)
{
	ImFont *bf = mod_font(1);
	float size = P(13), x = l, ty = y + (P(TAB_H) - size) / 2;
	float close_w = bf->CalcTextSizeA(size, FLT_MAX, 0, "CLOSE").x + P(16);
	float plus_w = bf->CalcTextSizeA(size, FLT_MAX, 0, "+").x + P(16);
	char text[64], name[64], count[16];

	for (int t = 0; t < T_COUNT + g_ncustom; ++t) {
		bool on = t == S.tab;

		tab_name(t, text, sizeof(text));
		caps(text, name, sizeof(name));
		count[0] = 0;
		if (S.unread[t] && !on)
			snprintf(count, sizeof(count), " \xc2\xb7 %d",
				 S.unread[t]);
		float nw = bf->CalcTextSizeA(size, FLT_MAX, 0, name).x;
		float cw = bf->CalcTextSizeA(size, FLT_MAX, 0, count).x;
		ImVec2 a(x, y), b(x + nw + cw + P(16), y + P(TAB_H));

		if (b.x > r - close_w - plus_w)
			break;

		if (pressed(K_TAB, t))
			dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
		dl->AddText(bf, size, ImVec2(x + P(8), ty), on ? WHITE : LABEL,
			    name);
		dl->AddText(bf, size, ImVec2(x + P(8) + nw, ty), WHITE, count);
		if (on)
			dl->AddRectFilled(ImVec2(a.x, b.y - P(1.5f)), b, WHITE);
		spot(K_TAB, t, a, b);
		x = b.x + P(2);
	}
	if (g_ncustom < MAX_CUSTOM) {
		ImVec2 a(x, y), b(x + plus_w, y + P(TAB_H));

		if (pressed(K_PLUS, 0))
			dl->AddRectFilled(a, b, MOD_KEY_BG_DOWN);
		centred(dl, bf, size, a, b, LABEL, "+");
		spot(K_PLUS, 0, a, b);
	}
	ImVec2 ca(r - close_w, y), cb(r, y + P(TAB_H));
	if (pressed(K_CLOSE, 0))
		dl->AddRectFilled(ca, cb, MOD_KEY_BG_DOWN);
	centred(dl, bf, size, ca, cb, LABEL, "CLOSE");
	spot(K_CLOSE, 0, ca, cb);
	dl->AddLine(ImVec2(l, y + P(TAB_H)), ImVec2(r, y + P(TAB_H)), RULE,
		    P(1));
	return y + P(TAB_H);
}

/* An outlined chip; returns its right edge. */
float chip(ImDrawList *dl, Kind k, int i, float x, float y, const char *text)
{
	ImFont *bf = mod_font(1);
	float w = bf->CalcTextSizeA(P(12), FLT_MAX, 0, text).x + P(16);
	ImVec2 a(x, y), b(x + w, y + P(CHIP_H));

	box(dl, k, i, a, b, CHIP_EDGE);
	centred(dl, bf, P(12), a, b, SOFT, text);
	return b.x;
}

float chip_w(const char *text)
{
	return mod_font(1)->CalcTextSizeA(P(12), FLT_MAX, 0, text).x + P(16);
}

/*
 * The phrase chips and / Commands, as many as fit. With the keyboard up
 * Close sits at the end, since the tabs are gone.
 */
void draw_chips(ImDrawList *dl, float l, float r, float y, bool keys)
{
	char label[48], text[48];
	float end = r - chip_w("/ COMMANDS") - P(CHIP_GAP), x = l;

	if (keys)
		end -= chip_w("CLOSE") + P(CHIP_GAP);
	for (int i = 0; i < NPHRASES; ++i) {
		caps(PHRASES[i].label, text, sizeof(text));
		snprintf(label, sizeof(label), "{ %s }", text);
		if (x + chip_w(label) > end)
			break;
		x = chip(dl, K_CHIP, i, x, y, label) + P(CHIP_GAP);
	}
	chip(dl, K_COMMANDS, 0, x, y, "/ COMMANDS");
	if (keys)
		chip(dl, K_CLOSE, 0, r - chip_w("CLOSE"), y, "CLOSE");
}

/*
 * The typed line's channel, from its command. Returns the say, or -1
 * when it starts with no channel's command yet; rest: past the command
 * and a tell's name, to: the tell's name.
 */
int typed_say(const char *t, char *to, size_t cap, const char **rest)
{
	const char *sp = strchr(t, ' ');

	*rest = t;
	if (t[0] != '/')
		return S_SAY;
	if (!sp)
		return -1;
	for (const auto &c : CMDS) {
		if (strlen(c.cmd) != (size_t)(sp - t) ||
		    SDL_strncasecmp(t, c.cmd, (size_t)(sp - t)))
			continue;
		if (c.say != S_TELL) {
			*rest = sp + 1;
			return c.say;
		}
		const char *name = sp + 1, *e = strchr(name, ' ');
		size_t n;

		if (!e)
			return -1;
		n = SDL_min((size_t)(e - name), cap - 1);
		memcpy(to, name, n);
		to[n] = 0;
		*rest = e + 1;
		return S_TELL;
	}
	return -1;
}

/* A small triangle pointing down: the pill's list. */
void caret(ImDrawList *dl, float x, float y, ImU32 col)
{
	dl->AddTriangleFilled(ImVec2(x, y), ImVec2(x + P(8), y),
			      ImVec2(x + P(4), y + P(5)), col);
}

/* The channel pill, the typed line and Send. */
void draw_input(ImDrawList *dl, float l, float r, float y, bool typing)
{
	ImFont *bf = mod_font(1);
	float size = P(13), h = P(INPUT_H);
	char pill[48], typed[LINE_MAX], shown[LINE_MAX];
	const char *rest = "";

	if (typing) {
		char to[32];

		xi_chat_input(typed, sizeof(typed));
		res_utf8(typed, (size_t)-1, shown, sizeof(shown), 0);
		typed_say(shown, to, sizeof(to), &rest);
	}
	ImU32 col = chan_color(SAY_CHAN[S.say]);
	caps(SAY_NAME[S.say], pill, sizeof(pill));
	float pw = bf->CalcTextSizeA(size, FLT_MAX, 0, pill).x + P(34);
	ImVec2 pa(l, y), pb(l + pw, y + h);
	box(dl, K_PILL, 0, pa, pb, col);
	dl->AddText(bf, size, ImVec2(pa.x + P(10), y + (h - size) / 2), col,
		    pill);
	caret(dl, pb.x - P(18), y + h / 2 - P(2), col);

	ImVec2 sa(r - P(SEND_W), y), sb(r, y + h);
	dl->AddRectFilled(sa, sb, pressed(K_SEND, 0) ? SOFT : WHITE);
	centred(dl, bf, size, sa, sb, BLACK, "SEND");
	spot(K_SEND, 0, sa, sb);

	ImVec2 fa(pb.x + P(CHIP_GAP), y), fb(sa.x - P(CHIP_GAP), y + h);
	box(dl, K_FIELD, 0, fa, fb, SOFT);
	dl->PushClipRect(fa, fb, true);
	if (typing) {
		/* a bar for the caret, after the text */
		snprintf(typed, sizeof(typed), "%s|", rest);
		mod_text(dl, false, P(FONT),
			 ImVec2(fa.x + P(10), y + (h - P(FONT)) / 2), FLT_MAX,
			 WHITE, typed);
	} else {
		mod_text(dl, false, P(FONT),
			 ImVec2(fa.x + P(10), y + (h - P(FONT)) / 2), FLT_MAX,
			 MOD_TEXT_DIM, "Message");
	}
	dl->PopClipRect();
}

/* The pill's list of channels, its bottom at y. */
void draw_list(ImDrawList *dl, float l, float y)
{
	ImFont *f = mod_font(0);
	float rh = P(LIST_ROW), size = P(FONT);
	int rows[S_COUNT], n = 0;
	char name[48];

	for (int i = 0; i < S_COUNT; ++i)
		if (i != S_TELL || S.tell_to[0])
			rows[n++] = i;
	ImVec2 a(l, y - (float)n * rh), b(l + P(LIST_W), y);
	dl->AddRectFilled(a, b, LIST_BG);
	for (int k = 0; k < n; ++k) {
		int i = rows[k];
		ImVec2 ra(a.x, a.y + (float)k * rh), rb(b.x, ra.y + rh);
		float ty = ra.y + (rh - size) / 2;

		if (i == S.say || pressed(K_LIST, i))
			dl->AddRectFilled(ra, rb, RULE);
		if (i == S_TELL)
			snprintf(name, sizeof(name), "Tell %s", S.tell_to);
		else
			snprintf(name, sizeof(name), "%s", SAY_LONG[i]);
		dl->AddText(f, size, ImVec2(ra.x + P(10), ty),
			    chan_color(SAY_CHAN[i]), name);
		float cw = f->CalcTextSizeA(P(12), FLT_MAX, 0, SAY_CMD[i]).x;
		dl->AddText(f, P(12), ImVec2(rb.x - P(10) - cw, ty + P(1)),
			    LABEL, SAY_CMD[i]);
		if (k + 1 < n)
			dl->AddLine(ImVec2(ra.x, rb.y), rb, RULE, P(1));
		spot(K_LIST, i, ra, rb);
	}
	dl->AddRect(a, b, SOFT, 0, 0, P(1));
}

void open_pick(int tab)
{
	S.pick = true;
	S.pick_tab = tab;
	S.pick_mask = tab >= 0 ? g_custom[tab] : 0;
	S.list = false;
}

/* Keeps or drops the picker's tab. */
void close_pick(bool keep, bool remove)
{
	int k = S.pick_tab;

	S.pick = false;
	if (remove && k >= 0) {
		for (int i = k; i + 1 < g_ncustom; ++i) {
			g_custom[i] = g_custom[i + 1];
			S.unread[T_COUNT + i] = S.unread[T_COUNT + i + 1];
		}
		--g_ncustom;
		if (S.tab == T_COUNT + k)
			S.tab = T_ALL;
		else if (S.tab > T_COUNT + k)
			--S.tab;
	} else if (keep && S.pick_mask && k >= 0) {
		g_custom[k] = S.pick_mask;
	} else if (keep && S.pick_mask && g_ncustom < MAX_CUSTOM) {
		g_custom[g_ncustom] = S.pick_mask;
		S.tab = T_COUNT + g_ncustom++;
		S.unread[S.tab] = 0;
		S.scroll = 0;
	}
	save_cfg();
}

/*
 * The + tab's picker over the log: a box per channel, in two columns,
 * then Cancel, Remove (for a made tab) and Add or Save.
 */
void draw_pick(ImDrawList *dl, ImVec2 la, ImVec2 lb)
{
	ImFont *f = mod_font(0), *bf = mod_font(1);
	const int ROWS = (CH_COUNT + 1) / 2;
	float w = SDL_min(P(380), lb.x - la.x), rh = P(30), head = P(34);
	float h = head + (float)ROWS * rh + P(10) + P(CHIP_H) + P(12);
	float x = la.x + (lb.x - la.x - w) / 2;
	float y = SDL_max(la.y, lb.y - h);
	ImVec2 a(x, y), b(x + w, y + h);
	const char *ok = S.pick_tab < 0 ? "ADD" : "SAVE";

	dl->AddRectFilled(a, b, LIST_BG);
	dl->AddRect(a, b, SOFT, 0, 0, P(1));
	spot(K_PICK_BOX, 0, a, b);
	dl->AddText(bf, P(13), ImVec2(a.x + P(12), a.y + (head - P(13)) / 2),
		    WHITE, S.pick_tab < 0 ? "NEW TAB" : "EDIT TAB");
	dl->AddLine(ImVec2(a.x, a.y + head), ImVec2(b.x, a.y + head), RULE,
		    P(1));
	for (int c = 0; c < CH_COUNT; ++c) {
		float cx = a.x + (c < ROWS ? 0 : w / 2);
		float cy = a.y + head + (float)(c % ROWS) * rh;
		ImVec2 ra(cx, cy), rb(cx + w / 2, cy + rh);
		ImVec2 ka(cx + P(12), cy + (rh - P(14)) / 2);
		ImVec2 kb(ka.x + P(14), ka.y + P(14));
		ImU32 col = chan_color(c);

		if (pressed(K_PICK, c))
			dl->AddRectFilled(ra, rb, RULE);
		if (S.pick_mask >> c & 1)
			dl->AddRectFilled(ka, kb, col);
		dl->AddRect(ka, kb, col, 0, 0, P(1));
		dl->AddText(f, P(FONT),
			    ImVec2(kb.x + P(10), cy + (rh - P(FONT)) / 2), col,
			    CHAN_NAME[c]);
		spot(K_PICK, c, ra, rb);
	}
	float by = b.y - P(12) - P(CHIP_H);
	float okw = chip_w(ok), rx = b.x - P(12) - okw;
	ImVec2 oa(rx, by), ob(b.x - P(12), by + P(CHIP_H));

	dl->AddRectFilled(oa, ob,
			  !S.pick_mask		? RULE :
			  pressed(K_PICK_OK, 0) ? SOFT :
						  WHITE);
	centred(dl, bf, P(12), oa, ob, BLACK, ok);
	spot(K_PICK_OK, 0, oa, ob);
	chip(dl, K_PICK_CANCEL, 0, a.x + P(12), by, "CANCEL");
	if (S.pick_tab >= 0)
		chip(dl, K_PICK_REMOVE, 0, rx - P(CHIP_GAP) - chip_w("REMOVE"),
		     by, "REMOVE");
}

/*
 * The sheet: tabs, the log, phrase chips and the input row. While typing
 * with the keyboard up, only the newest lines, the chips and the input,
 * from the top: just what fits above a phone's keyboard.
 */
void draw_full(ImDrawList *dl, float w, float h)
{
	bool typing = xi_chat_typing();
	SDL_Window *win = SDL_GetKeyboardFocus();
	bool keys = typing && win && SDL_ScreenKeyboardShown(win);
	float lines = P(FONT) * SPACING * KEYS_LINES;
	float tall = P(6) + lines + P(8) + P(CHIP_H) + P(CHIP_GAP) +
		     P(INPUT_H) + P(6);
	ImVec2 a(0, 0), b(SDL_floorf(w * SHEET_W), keys ? SDL_min(tall, h) : h);
	float l = a.x + P(PAD), r = b.x - P(PAD), y = a.y + P(6);

	dl->AddRectFilled(a, b, SHEET_BG);
	spot(K_SHEET, 0, a, b);
	if (!keys)
		y = draw_tabs(dl, l, r, y);
	float iy = b.y - P(keys ? 6 : 12) - P(INPUT_H);
	float cy = iy - P(CHIP_GAP) - P(CHIP_H);
	draw_input(dl, l, r, iy, typing);
	draw_chips(dl, l, r, cy, keys);

	S.log_a = ImVec2(l, keys ? y : y + P(6));
	S.log_b = ImVec2(r, cy - P(8));
	dl->PushClipRect(S.log_a, S.log_b, true);
	S.nshown = 0;
	float top = draw_lines(dl, S.log_a, S.log_b, keys ? T_ALL : S.tab,
			       keys ? KEYS_LINES : NLINES, keys ? 0 : S.scroll,
			       !keys);
	dl->PopClipRect();
	/* no scrolling past the oldest line */
	if (top > S.log_a.y && S.scroll > 0)
		S.scroll = SDL_max(0.0f, S.scroll - (top - S.log_a.y));
	if (!keys)
		spot(K_LOG, 0, S.log_a, S.log_b);
	/* last, so it is over the rest and takes its presses first */
	if (S.list)
		draw_list(dl, l, iy - P(CHIP_GAP));
	if (S.pick && !keys)
		draw_pick(dl, S.log_a, S.log_b);
	if (S.menu)
		draw_menu(dl, S.log_a, S.log_b);
}

/*
 * The typed line with its channel command swapped for say's, and a
 * tell's name with it.
 */
void switch_channel(int say)
{
	char typed[LINE_MAX], line[LINE_MAX], cmd[64], to[32];
	const char *rest;

	xi_chat_input(typed, sizeof(typed));
	typed_say(typed, to, sizeof(to), &rest);
	say_cmd(say, S.tell_to, cmd, sizeof(cmd));
	snprintf(line, sizeof(line), "%s%s", cmd, rest);
	xi_chat_set_input(line);
}

void draw(float w, float h)
{
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	uint64_t now = SDL_GetTicksNS();
	struct mod_rect hits[48];
	int n = 0;

	S.nspots = 0;
	S.pt = mod_points(w);
	if (!xi_game_char()) {
		mods_set_hits(&MOD_CHAT, NULL, 0);
		return;
	}
	if (S.state == FULL || xi_chat_typing()) {
		draw_full(dl, w, h);
	} else {
		float bottom = draw_peek(dl, now);

		if (S.tell_when && now - S.tell_when < (uint64_t)TELL_NS)
			draw_tell_card(dl, now, bottom);
	}
	for (int i = 0; i < S.nspots && n < 48; ++i)
		hits[n++] = mod_rect{ S.spots[i].a.x, S.spots[i].a.y,
				      S.spots[i].b.x - S.spots[i].a.x,
				      S.spots[i].b.y - S.spots[i].a.y };
	mods_set_hits(&MOD_CHAT, hits, n);
}

/* --- touch --------------------------------------------------------------- */

/*
 * The spot under a point: keys first, the last drawn on top, then the
 * areas behind them.
 */
const Spot *spot_at(float x, float y)
{
	const Spot *area = NULL;

	for (int i = S.nspots - 1; i >= 0; --i) {
		const Spot *s = &S.spots[i];

		if (x < s->a.x || x >= s->b.x || y < s->a.y || y >= s->b.y)
			continue;
		if (s->kind == K_PEEK || s->kind == K_LOG ||
		    s->kind == K_SHEET || s->kind == K_PICK_BOX)
			area = area ? area : s;
		else
			return s;
	}
	return area;
}

/* Close: the sheet, then the game's line, once the sheet lets Escape by. */
void close_sheet(void)
{
	if (S.state == FULL)
		set_state(PEEK);
	if (xi_chat_typing())
		mods_press_key(SDL_SCANCODE_ESCAPE);
}

void tap(const Spot *s)
{
	bool typing = xi_chat_typing();

	if (s->kind != K_PILL && s->kind != K_LIST)
		S.list = false;
	switch (s->kind) {
	case K_PLUS:
		open_pick(-1);
		break;
	case K_PICK:
		S.pick_mask ^= 1u << s->i;
		break;
	case K_PICK_OK:
		if (S.pick_mask)
			close_pick(true, false);
		break;
	case K_PICK_REMOVE:
		close_pick(false, true);
		break;
	case K_PICK_CANCEL:
		close_pick(false, false);
		break;
	case K_TAB:
		S.tab = s->i, S.scroll = 0, S.unread[s->i] = 0;
		if (s->i == T_TELLS && S.tell_to[0])
			S.say = S_TELL;
		save_cfg();
		break;
	case K_CLOSE:
		close_sheet();
		break;
	case K_PILL:
		S.list = !S.list;
		break;
	case K_LIST:
		S.say = s->i;
		S.list = false;
		if (typing)
			switch_channel(S.say);
		save_cfg();
		break;
	case K_FIELD:
		if (!typing)
			open_input();
		else if (SDL_GetKeyboardFocus())
			SDL_StartTextInput(SDL_GetKeyboardFocus());
		break;
	case K_SEND:
		if (typing)
			mods_press_key(SDL_SCANCODE_RETURN);
		else
			open_input();
		break;
	case K_CHIP:
		send_phrase(S.say, S.tell_to, &PHRASES[s->i]);
		break;
	case K_COMMANDS:
		if (typing)
			xi_chat_set_input("/");
		else
			open_input(true);
		break;
	case K_REPLY:
		send_phrase(S_TELL, S.tell_to, &PHRASES[s->i]);
		S.tell_when = 0;
		break;
	case K_PEEK:
		set_state(FULL);
		break;
	case K_MENU:
		run_menu(s->i);
		break;
	case K_ASK_YES:
		if (S.ask >= 0)
			mods_assist(S.name, LA_ASSIST[S.ask]);
		close_menu();
		break;
	case K_ASK_NO:
		close_menu();
		break;
	default:
		break;
	}
}

/* The held pointer went down on the log. */
bool on_log(void)
{
	return (S.press.kind == K_LOG || S.press.kind == K_SHEET) &&
	       S.x0 >= S.log_a.x && S.x0 < S.log_b.x && S.y0 >= S.log_a.y &&
	       S.y0 < S.log_b.y;
}

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Spot *s = spot_at(x, y);

		if (S.held >= 0)
			return;
		S.held = id, S.x0 = x, S.y0 = y;
		S.press = s ? *s : Spot{};
		S.scroll0 = S.scroll;
		S.down_ns = SDL_GetTicksNS();
		S.moved = false;
		/* a press off the open list, picker or menu only closes it */
		if (S.pick && (!s || s->kind < K_PLUS)) {
			S.pick = false;
			S.press = Spot{};
		}
		if (S.list &&
		    (!s || (s->kind != K_LIST && s->kind != K_PILL))) {
			S.list = false;
			S.press = Spot{};
		}
		if (S.menu &&
		    (!s || (s->kind != K_MENU && s->kind != K_ASK_YES &&
			    s->kind != K_ASK_NO))) {
			close_menu();
			S.press = Spot{};
		}
		return;
	}
	if (id != S.held)
		return;
	float dx = x - S.x0, dy = y - S.y0;
	if (phase == MOD_MOVE) {
		if (fabsf(dx) >= P(STILL) || fabsf(dy) >= P(STILL))
			S.moved = true;
		if (S.menu)
			return;
		if (S.press.kind == K_LOG ||
		    (S.press.kind == K_SHEET && S.y0 >= S.log_a.y))
			S.scroll = SDL_max(0.0f, S.scroll0 + dy);
		return;
	}
	Spot p = S.press;
	S.held = -1;
	S.press = Spot{};
	if (phase == MOD_CANCEL || p.kind == K_NONE)
		return;
	bool swipe = fabsf(dy) >= P(SWIPE) && fabsf(dy) > fabsf(dx);
	/* the tab row is the sheet's handle; elsewhere a drag scrolls */
	bool handle = p.kind == K_TAB || p.kind == K_CLOSE ||
		      (p.kind == K_SHEET && S.y0 < S.log_a.y);
	/*
	 * Up anywhere on the sheet closes it. On the log, only at its newest
	 * line: above that, a drag up scrolls back down.
	 */
	bool sheet_key = p.kind != K_PEEK && p.kind != K_REPLY &&
			 p.kind < K_MENU;
	if (swipe && dy < 0 && S.state == FULL && !S.menu && !S.pick &&
	    (handle || sheet_key) &&
	    (S.scroll0 <= 0 || (p.kind != K_LOG && p.kind != K_SHEET))) {
		set_state(PEEK);
		return;
	}
	if (!handle && (p.kind == K_LOG || p.kind == K_SHEET) && swipe)
		return;
	if (p.kind == K_LOG)
		return; /* a scroll */
	if (swipe) {
		/* pull the peek down to open the log */
		if (dy > 0 && p.kind == K_PEEK)
			set_state(FULL);
		return;
	}
	const Spot *over = spot_at(x, y);
	if (over && over->kind == p.kind && over->i == p.i)
		tap(&p); /* like a button: fires on release over it */
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	const char *v = getenv("XI_MODS_FAKE_CHAT");

	S.fake = on && v && v[0] && strcmp(v, "0") != 0;
	if (on)
		load_cfg();
	else
		S.held = -1, S.typing_wait = 0, S.list = false, S.pick = false;
}

/*
 * The pill follows the typed line's command. The line holds the pill's
 * command out of sight, so a command typed after it takes its place.
 */
void follow_typed(void)
{
	char typed[LINE_MAX], line[LINE_MAX], to[32] = "", to2[32];
	const char *rest, *rest2;
	int say;

	if (!xi_chat_typing())
		return;
	xi_chat_input(typed, sizeof(typed));
	say = typed_say(typed, to, sizeof(to), &rest);
	if (rest != typed && rest[0] == '/' &&
	    typed_say(rest, to2, sizeof(to2), &rest2) >= 0) {
		snprintf(line, sizeof(line), "%s", rest);
		xi_chat_set_input(line);
		say = typed_say(line, to, sizeof(to), &rest);
	}
	if (say < 0)
		return;
	if (say == S_TELL)
		snprintf(S.tell_to, sizeof(S.tell_to), "%s", to);
	if (say != S.say) {
		S.say = say;
		save_cfg();
	}
}

void frame(void)
{
	char cmd[64];

	read_colors();
	/* Full is a sheet: another sheet or Escape puts it back to Peek */
	if (S.state == FULL && !S.sheet) {
		S.sheet = true;
		mods_sheet_claim(&MOD_CHAT);
	} else if (S.state == FULL && !mods_sheet_held(&MOD_CHAT)) {
		set_state(PEEK);
	}
	if (S.fake)
		fake_chat();
	if (S.menu && (S.state != FULL || xi_chat_typing()))
		close_menu();
	if (S.list && S.state != FULL && !xi_chat_typing())
		S.list = false;
	if (S.pick && S.state != FULL)
		S.pick = false;
	/* a still hold on a made tab opens it in the picker */
	if (S.held >= 0 && S.press.kind == K_TAB && S.press.i >= T_COUNT &&
	    !S.moved && SDL_GetTicksNS() - S.down_ns >= (uint64_t)HOLD_NS) {
		open_pick(S.press.i - T_COUNT);
		S.press = Spot{};
	}
	/* a still hold on a line opens its menu; the release then does nothing */
	if (S.held >= 0 && on_log() && !S.moved && !S.menu &&
	    SDL_GetTicksNS() - S.down_ns >= (uint64_t)HOLD_NS) {
		open_menu(S.x0, S.y0);
		S.press = Spot{};
	}
	if (!S.typing_wait) {
		follow_typed();
		return;
	}
	if (xi_chat_typing()) {
		say_cmd(S.say, S.tell_to, cmd, sizeof(cmd));
		if (S.slash)
			xi_chat_set_input("/");
		else if (S.say != S_SAY)
			xi_chat_set_input(cmd);
		S.typing_wait = 0;
	} else {
		--S.typing_wait;
	}
}

} // namespace

extern "C" const struct mod MOD_CHAT = {
	"chat",
	"Chat",
	"A touch chat log: a peek, a full log with tabs, a channel pill and phrase replies. Turns off the game's log windows and input line.",
	1u << MOD_BLOCK_CHAT_LOG,
	on,
	frame,
	draw,
	pointer,
	chat,
};
