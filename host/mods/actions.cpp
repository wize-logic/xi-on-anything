/*
 * Actions and macros: a touch replacement for the game's command menu and
 * macro palettes. While it is on, the game's own menu and palettes are off
 * (mods_blocks), and so are the on-screen pad's face buttons and L2 / R2.
 *
 * One block of square keys in the lower right, on one grid:
 *
 *                                    [Tab   ] [Menu ]
 *                                    [NPC   ] [Trust]
 *                                    [Cancel] [Equip]
 *   [ macro grid, 5 x 2 ] [Ctrl]
 *   [ macro grid        ] [Alt ]
 *   [ the target's actions, across ]
 *
 *  - Tab, NPC and Cancel never change: the game's Tab (next target), F8
 *    (nearest NPC) and Escape, in a column beside the side keys. A mod's
 *    sheet hides them, as it does the side keys.
 *  - The bottom row is what the game's command menu would offer for the
 *    current target: Attack and Check on a monster, Switch Target and
 *    Disengage while engaged, Invite and Check on a player, and so on. The
 *    last one, in the corner, is the main one. Talk, Open and Harvest are
 *    the game's confirm key. Magic, Abilities, Trust and Items never change,
 *    so they are left out. Your Adventuring Fellow has the game's Talk,
 *    Trade and Disband rows; Disband asks the game's yes or no.
 *    XI_MODS_FAKE_FELLOW=1 takes any NPC for the fellow and only logs.
 *  - Ctrl and Alt open the player's own macros of the current set (the
 *    game's macro files, macros.c) as a 5 x 2 grid above. Opening one closes
 *    the other, and pressing it again closes it. The grid is hidden until
 *    then, so world taps reach the game.
 *  - A swipe up or down on the grid moves to the next or previous set, left
 *    or right to the next or previous book. The choice is kept in
 *    <data>/mod_actions.cfg.
 *
 * Sizes are in points (the window's, so a key keeps its size on any
 * screen), turned into the addons' pixels each frame.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "../svc/game.h"
#include "host.h"
#include "macros.h"
#include "mods.h"
#include "ui.hpp"
#include "../svc/xi.h"

namespace
{

/* entity_t and target_t (host/addons/game_fields.inc) */
enum : uint32_t {
	ENT_NAME = 0x7C,
	ENT_STATUS = 0x170,
	ENT_SPAWN_FLAGS = 0x1D0,
	ENT_FELLOW = 0x2A0, /* the player's fellow's index, 0 none */
	TARGET_INDEX = 0x0,
	TARGET_ENTITY = 0x8,
};

/* entity Status */
enum { ST_ENGAGED = 1, ST_CHOCOBO = 5, ST_MOUNT = 85 };

/* SpawnFlags */
enum { SPAWN_PC = 0x01, SPAWN_NPC = 0x02, SPAWN_MONSTER = 0x10 };

enum Ctx {
	CTX_NONE,
	CTX_SELF,
	CTX_PLAYER,
	CTX_NPC,
	CTX_DOOR,
	CTX_HELM,
	CTX_MONSTER,
	CTX_ENGAGED,
	CTX_CHOCOBO,
	CTX_MOUNT,
	CTX_TRUST,
	CTX_FELLOW,
	CTX_COUNT,
};

/*
 * An entry of the game's command menu: its id there (cmd_do_action, run as
 * the menu does), else a text command, else a key pressed for the game (an
 * SDL scancode). The line is for builds without the game's hooks.
 */
struct Entry {
	const char *label;
	int id;
	const char *line;
	int key;
};

struct Row {
	Entry e[4];
	int n;
};

/* the game's command ids (cmd_do_action) */
enum {
	CMD_ATTACK = 1,
	CMD_HELP = 2,
	CMD_DISENGAGE = 3,
	CMD_CHAT = 4,
	CMD_TELL = 5,
	CMD_CHECK = 10,
	CMD_FISH = 13,
	CMD_DIG = 14,
	CMD_DISMOUNT = 15,
	CMD_INVITE = 16,
	CMD_SWITCH = 18,
	CMD_TRADE = 19,
	CMD_RELEASE = 26,
	/* the fellow's rows of the command menu (playermo) */
	CMD_FELLOW_TALK = 6,
	CMD_FELLOW_DISBAND = 17,
	CMD_FELLOW_TRADE = 20,
};

const int ENTER = SDL_SCANCODE_RETURN;

/* In enum Ctx's order. The last entry is the main one, in the corner. */
const Row ROWS[CTX_COUNT] = {
	/* nothing targeted: the game's Chat */
	{ { { "Chat", CMD_CHAT, NULL, SDL_SCANCODE_SPACE } }, 1 },
	/* yourself: Check is Fish where you can fish */
	{ { { "Chat", CMD_CHAT, NULL, SDL_SCANCODE_SPACE },
	    { "Fish", CMD_FISH, "/fish", 0 } },
	  2 },
	{ { { "Invite", CMD_INVITE, "/pcmd add <t>", 0 },
	    { "Trade", CMD_TRADE, NULL, 0 },
	    { "Tell", CMD_TELL, NULL, 0 },
	    { "Check", CMD_CHECK, "/check <t>", 0 } },
	  4 },
	{ { { "Talk", 0, NULL, ENTER } }, 1 },
	{ { { "Open", 0, NULL, ENTER } }, 1 },
	{ { { "Harvest", 0, NULL, ENTER } }, 1 },
	{ { { "Check", CMD_CHECK, "/check <t>", 0 },
	    { "Attack", CMD_ATTACK, "/attack <t>", 0 } },
	  2 },
	{ { { "Check", CMD_CHECK, "/check <t>", 0 },
	    { "Switch Target", CMD_SWITCH, "/attack <stnpc>", 0 },
	    { "Call for Help", CMD_HELP, "/help", 0 },
	    { "Disengage", CMD_DISENGAGE, "/attackoff", 0 } },
	  4 },
	{ { { "Dig", CMD_DIG, "/dig", 0 },
	    { "Dismount", CMD_DISMOUNT, "/dismount", 0 } },
	  2 },
	{ { { "Dismount", CMD_DISMOUNT, "/dismount", 0 } }, 1 },
	{ { { "Release", CMD_RELEASE, "/refa <t>", 0 } }, 1 },
	{ { { "Disband", CMD_FELLOW_DISBAND, NULL, 0 },
	    { "Trade", CMD_FELLOW_TRADE, NULL, 0 },
	    { "Talk", CMD_FELLOW_TALK, NULL, ENTER } },
	  3 },
};

/* The keys beside the side keys, the same for any target. */
const Entry FIXED[] = {
	{ "Tab", 0, NULL, SDL_SCANCODE_TAB },
	{ "NPC", 0, NULL, SDL_SCANCODE_F8 },
	{ "Cancel", 0, NULL, SDL_SCANCODE_ESCAPE },
};
enum { NFIXED = SDL_arraysize(FIXED) };

/* points */
const float KEY_W = 64, KEY_H = 44, GAP = 4, MARGIN_X = 12, MARGIN_Y = 14,
	    SWIPE = 24;
enum { COLS = 6, ROWS_N = 3 };

enum Palette { NONE = -1, CTRL = 0, ALT = 1 };

/* What a key on screen is. */
enum Kind { K_NONE, K_LAUNCH, K_MACRO, K_ACTION, K_FIXED };
struct Key {
	Kind kind;
	int i; /* palette, macro 0-9, or entry */
	float x, y, w, h; /* addon pixels */
};

struct State {
	int palette = NONE;
	int book = 0, set = 0;
	struct macro_set macros;
	int loaded = 0;
	int synced = 0; /* book and set taken from the game once logged in */
	Ctx ctx = CTX_NONE;
	char target_name[32] = "";
	/* the held pointer */
	int held = -1;
	Key press = {};
	float x0 = 0, y0 = 0, x = 0, y = 0;
	uint64_t last_ns = 0;
	char cfg[1100] = "";
	/* this frame's layout */
	Key keys[COLS * ROWS_N + NFIXED];
	int nkeys = 0;
	float grid_x = 0, grid_y = 0, grid_w = 0, grid_h = 0, pt = 1;
} S;

void load_cfg(void)
{
	snprintf(S.cfg, sizeof S.cfg, "%smod_actions.cfg", xi_data_dir());
	FILE *f = fopen(S.cfg, "r");
	if (!f)
		return;
	if (fscanf(f, "book=%d set=%d", &S.book, &S.set) != 2)
		S.book = S.set = 0;
	fclose(f);
	S.book = SDL_clamp(S.book, 0, 39), S.set = SDL_clamp(S.set, 0, 9);
}

void save_cfg(void)
{
	FILE *f = S.cfg[0] ? fopen(S.cfg, "w") : NULL;
	if (f)
		fprintf(f, "book=%d set=%d\n", S.book, S.set), fclose(f);
}

void load_set(void)
{
	S.loaded = macros_load(S.book, S.set, &S.macros);
}

/* --- the target ---------------------------------------------------------- */

int name_has(const char *name, const char *word)
{
	return strstr(name, word) != NULL;
}

bool fake_fellow(void)
{
	static int on = -1;

	if (on < 0) {
		const char *v = getenv("XI_MODS_FAKE_FELLOW");

		on = v && v[0] && strcmp(v, "0") != 0;
	}
	return on;
}

Ctx read_ctx(void)
{
	S.target_name[0] = 0;
	int32_t me = xi_game_player_index();
	uint32_t self = me >= 0 ? xi_game_entity((uint32_t)me) : 0;
	if (!self)
		return CTX_NONE;
	uint32_t status = xi_game_rd32(self + ENT_STATUS);
	if (status == ST_CHOCOBO)
		return CTX_CHOCOBO;
	if (status == ST_MOUNT)
		return CTX_MOUNT;
	if (status == ST_ENGAGED)
		return CTX_ENGAGED;
	uint32_t t = xi_game_target();
	uint32_t ent = t ? xi_game_rd32(t + TARGET_ENTITY) : 0;
	if (!ent)
		return CTX_NONE;
	uint32_t index = xi_game_rd32(t + TARGET_INDEX);
	xi_game_rd(ent + ENT_NAME, S.target_name, sizeof S.target_name - 1);
	S.target_name[sizeof S.target_name - 1] = 0;
	if ((int32_t)index == me)
		return CTX_SELF;
	uint32_t flags = xi_game_rd32(ent + ENT_SPAWN_FLAGS);
	if (flags & SPAWN_MONSTER)
		return CTX_MONSTER;
	if (flags & SPAWN_PC)
		return CTX_PLAYER;
	if (xi_game_own_trust(ent))
		return CTX_TRUST;
	if ((index && xi_game_rd16(self + ENT_FELLOW) == index) ||
	    fake_fellow())
		return CTX_FELLOW;
	const char *n = S.target_name;
	if (name_has(n, "Door") || name_has(n, "Gate"))
		return CTX_DOOR;
	if (name_has(n, " Point"))
		return CTX_HELM;
	return CTX_NPC;
}

/* --- doing things -------------------------------------------------------- */

void run_entry(const Entry *e)
{
	if (S.ctx == CTX_FELLOW && fake_fellow()) {
		fprintf(stderr, "[actions] fake fellow: %s, nothing run\n",
			e->label);
		return;
	}
	if (e->id && mods_game_hooks())
		mods_cmd_action(e->id);
	else if (e->line)
		xi_chat_queue(1, e->line);
	else if (e->key)
		mods_press_key(e->key);
}

void change_set(int dbook, int dset)
{
	S.set += dset, S.book += dbook;
	if (S.set > 9)
		S.set = 0, ++S.book;
	if (S.set < 0)
		S.set = 9, --S.book;
	S.book = (S.book % 40 + 40) % 40;
	load_set();
	save_cfg();
}

/* --- layout -------------------------------------------------------------- */

void layout(float w, float h)
{
	float pt = S.pt = mod_points(w);
	float kw = KEY_W * pt, kh = KEY_H * pt, gap = GAP * pt;
	float block_w = COLS * kw + (COLS - 1) * gap;
	float left = w - MARGIN_X * pt - block_w;
	float top = h - MARGIN_Y * pt - ROWS_N * kh - (ROWS_N - 1) * gap;
	S.nkeys = 0;
	auto add = [&](Kind k, int i, float x, float y, float kw_, float kh_) {
		S.keys[S.nkeys++] = Key{ k, i, x, y, kw_, kh_ };
	};
	float col5 = left + 5 * (kw + gap);
	add(K_LAUNCH, CTRL, col5, top, kw, kh);
	add(K_LAUNCH, ALT, col5, top + kh + gap, kw, kh);
	S.grid_x = left, S.grid_y = top;
	S.grid_w = 5 * kw + 4 * gap, S.grid_h = 2 * kh + gap;
	if (S.palette != NONE)
		for (int r = 0; r < 2; ++r)
			for (int c = 0; c < 5; ++c)
				add(K_MACRO, r * 5 + c, left + c * (kw + gap),
				    top + r * (kh + gap), kw, kh);
	const Row *row = &ROWS[S.ctx];
	float aw = (block_w - (row->n - 1) * gap) / row->n,
	      ay = top + 2 * (kh + gap);
	for (int i = 0; i < row->n; ++i)
		add(K_ACTION, i, left + i * (aw + gap), ay, aw, kh);
	if (!mods_sheet_up())
		for (int i = 0; i < NFIXED; ++i) {
			/* the side keys are as tall as these keys */
			ImVec2 sk = mod_side_key(w, h, i);

			add(K_FIXED, i, sk.x - gap - kh, sk.y, kh, kh);
		}

	struct mod_rect hits[COLS * ROWS_N + NFIXED + 1];
	int n = 0;
	for (int i = 0; i < S.nkeys; ++i)
		if (S.keys[i].kind != K_MACRO)
			hits[n++] = mod_rect{ S.keys[i].x, S.keys[i].y,
					      S.keys[i].w, S.keys[i].h };
	if (S.palette != NONE) /* the whole grid, gaps too: swipes */
		hits[n++] = mod_rect{ S.grid_x, S.grid_y, S.grid_w, S.grid_h };
	mods_set_hits(&MOD_ACTIONS, hits, n);
}

const Key *key_at(float x, float y)
{
	for (int i = 0; i < S.nkeys; ++i) {
		const Key *k = &S.keys[i];
		if (x >= k->x && x < k->x + k->w && y >= k->y &&
		    y < k->y + k->h)
			return k;
	}
	return NULL;
}

/* --- drawing ------------------------------------------------------------- */

/* Text centred in a box, shrunk to fit its width. */
void label(ImDrawList *dl, const Key *k, const char *text, ImU32 col,
	   float size)
{
	ImFont *f = mod_font(1);
	ImVec2 sz = f->CalcTextSizeA(size, FLT_MAX, 0, text);
	float room = k->w - 8 * S.pt;
	if (sz.x > room && sz.x > 0) {
		size *= room / sz.x;
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, text);
	}
	ImVec2 at(k->x + (k->w - sz.x) * 0.5f, k->y + (k->h - sz.y) * 0.5f);
	dl->AddText(f, size, at, col, text);
}

void draw_key(ImDrawList *dl, const Key *k, int pressed, int lit, int main,
	      const char *text, int dim)
{
	ImU32 bg = lit ? MOD_KEY_LIT : pressed ? MOD_KEY_BG_DOWN : MOD_KEY_BG;
	ImVec2 a(k->x, k->y), b(k->x + k->w, k->y + k->h);
	dl->AddRectFilled(a, b, bg);
	dl->AddRect(a, b, main ? MOD_KEY_MAIN : MOD_KEY_EDGE, 0, 0,
		    (main ? 1.5f : 1.0f) * S.pt);
	label(dl, k, text,
	      lit ? MOD_TEXT_DARK :
	      dim ? MOD_TEXT_DIM :
		    MOD_TEXT,
	      13.0f * S.pt);
}

int is_pressed(const Key *k)
{
	return S.held >= 0 && S.press.kind == k->kind && S.press.i == k->i &&
	       S.press.kind != K_NONE;
}

void draw(float w, float h)
{
	if (!xi_game_char())
		return; /* the title and sign-in screens */
	layout(w, h);
	ImDrawList *dl = ImGui::GetForegroundDrawList();
	const Row *row = &ROWS[S.ctx];
	for (int i = 0; i < S.nkeys; ++i) {
		const Key *k = &S.keys[i];
		char text[32];
		switch (k->kind) {
		case K_LAUNCH:
			draw_key(dl, k, is_pressed(k), S.palette == k->i, 0,
				 k->i == CTRL ? "Ctrl" : "Alt", 0);
			break;
		case K_MACRO: {
			const struct macro *m =
				&S.macros.m[S.palette * 10 + k->i];
			int empty = !S.loaded || !m->line[0][0];
			if (m->name[0])
				snprintf(text, sizeof text, "%s", m->name);
			else
				snprintf(text, sizeof text, "%s %d",
					 S.palette == CTRL ? "C" : "A",
					 (k->i + 1) % 10);
			draw_key(dl, k, is_pressed(k), 0, 0, text, empty);
			break;
		}
		case K_ACTION:
			draw_key(dl, k, is_pressed(k), 0, k->i == row->n - 1,
				 row->e[k->i].label, 0);
			break;
		case K_FIXED:
			draw_key(dl, k, is_pressed(k), 0, 0, FIXED[k->i].label,
				 0);
			break;
		default:
			break;
		}
	}
	if (S.palette != NONE) {
		char set[64];
		snprintf(set, sizeof set, "BOOK %d  \xc2\xb7  SET %d",
			 S.book + 1, S.set + 1);
		float size = 11.0f * S.pt;
		dl->AddText(mod_font(1), size,
			    ImVec2(S.grid_x, S.grid_y - size - 4 * S.pt),
			    MOD_TEXT, set);
	}
}

/* --- input --------------------------------------------------------------- */

void pointer(int id, int phase, float x, float y)
{
	if (phase == MOD_DOWN) {
		const Key *k = key_at(x, y);
		S.held = id, S.x0 = S.x = x, S.y0 = S.y = y;
		S.press = k ? *k : Key{};
		return;
	}
	if (id != S.held)
		return;
	S.x = x, S.y = y;
	if (phase == MOD_MOVE)
		return;
	Key k = S.press;
	S.held = -1;
	S.press = Key{};
	if (phase == MOD_CANCEL)
		return;
	float dx = x - S.x0, dy = y - S.y0, swipe = SWIPE * S.pt;
	int on_grid = S.palette != NONE && S.x0 >= S.grid_x &&
		      S.x0 < S.grid_x + S.grid_w && S.y0 >= S.grid_y &&
		      S.y0 < S.grid_y + S.grid_h;
	if (on_grid && (fabsf(dx) >= swipe || fabsf(dy) >= swipe)) {
		if (fabsf(dy) >= fabsf(dx))
			change_set(0, dy < 0 ? 1 : -1); /* up: the next set */
		else
			change_set(dx < 0 ? 1 : -1, 0);
		return;
	}
	const Key *over = key_at(x, y);
	if (!over || over->kind != k.kind || over->i != k.i)
		return; /* like a button: fires on release over it */
	switch (k.kind) {
	case K_LAUNCH:
		S.palette = S.palette == k.i ? NONE : k.i;
		if (S.palette != NONE)
			load_set();
		break;
	case K_MACRO: {
		const struct macro *m = &S.macros.m[S.palette * 10 + k.i];
		if (S.loaded && m->line[0][0])
			macros_run(m);
		break;
	}
	case K_ACTION:
		run_entry(&ROWS[S.ctx].e[k.i]);
		break;
	case K_FIXED:
		mods_press_key(FIXED[k.i].key);
		break;
	default:
		break;
	}
}

/* --- the mod ------------------------------------------------------------- */

void on(int on)
{
	if (on) {
		load_cfg();
		load_set();
	} else {
		S.palette = NONE, S.held = -1;
	}
}

void frame(void)
{
	uint64_t now = SDL_GetTicksNS();
	double dt = S.last_ns ? (double)(now - S.last_ns) / 1e9 : 0;
	S.last_ns = now;
	macros_frame(dt);
	if (!xi_game_char())
		S.synced = 0;
	else if (!S.synced) {
		/* start where the game's own palettes were */
		int book, set;

		S.synced = 1;
		if (mods_macro_now(&book, &set) &&
		    (book != S.book || set != S.set))
			S.book = book, S.set = set, load_set();
	}
	Ctx c = xi_game_char() ? read_ctx() : CTX_NONE;
	if (c != S.ctx && S.held >= 0 && S.press.kind == K_ACTION)
		S.held = -1,
		S.press = Key{}; /* the row changed under a finger */
	S.ctx = c;
}

} // namespace

extern "C" const struct mod MOD_ACTIONS = {
	"actions",
	"Actions & Macros",
	"Touch keys for the target's actions and your macros. Turns off the game's command menu and macro palettes.",
	1u << MOD_BLOCK_COMMAND_MENU | 1u << MOD_BLOCK_MACROS |
		1u << MOD_BLOCK_FACE_BUTTONS,
	on,
	frame,
	draw,
	pointer,
	NULL,
};
