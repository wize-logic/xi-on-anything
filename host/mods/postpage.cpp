/*
 * Delivery Box: the game's two boxes on the left, a box's 8 slots on the
 * right. See postpage.hpp. The box is read and driven through postio.c.
 *
 * Receive lists what came in. Pick an item, then Take, Dispose or
 * Return. Send lists the send box. Its key opens the game's send window
 * and drives it from here (sendio.c): the recipient's name or the
 * cancel delivery mode, the 8 slots, the item list and the count, gil,
 * and Yes or No about a slot already sent. Escape while typing closes
 * the input line and keeps what was there.
 *
 * "Take", "Dispose", "Return", "Send", "OK", "-" and "+" are ours, as the
 * game's keys are pictures. The title, box names, help lines, "Sender:",
 * the recipient labels, "Yes", "No", "Cancel.", "Cancel Delivery" and
 * the gil item's name are the game's.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "imgui.h"

#include "gamewin.h"
#include "lineedit.h"
#include "menulist.hpp"
#include "mods.h"
#include "postio.h"
#include "postpage.hpp"
#include "sendio.h"
#include "../svc/game.h"
#include "../svc/res.h"
#include "ui.hpp"

namespace
{

enum {
	CAT_LABELS = 9,
	CAT_TITLES = 0xd,
	CAT_HELP = 0xe,
	T_DELIVERY = 87,
	L_SENDER = 51,
	/* the "mogpost" rows' help lines, as the rows are pictures */
	H_RECEIVE = 715,
	H_SEND = 716,
	H_PICK = 380, /* "Select an item from the delivery box." */
	H_SEND_PICK = 377,
	H_TAKE = 381,
	H_DISPOSE = 382,
	H_RETURN = 383,
	H_SEND_KEY = 378,
	H_CANCEL_KEY = 379,
	H_NAME = 485,
	H_NAME_OK = 486,
	H_NAME_CANCEL = 487,
	L_INVENTORY = 44,
	L_RECIPIENT = 46,
	L_CANCEL_MODE = 50,
	L_YES = 108,
	L_NO = 109,
	T_CANCEL_DELIVERY = 17,
	H_CANCEL_DELIVERY = 53,
	NLABEL = 4, /* "Recipient" and its 3 states, from L_RECIPIENT */
};
enum { SIDE_RECV, SIDE_SEND, NSIDE };
enum { NAME = 64, HELP = 320 };

const char *const KEYS[] = { "Take", "Dispose", "Return" };
const char *const SEND = "Send";
const char *const OK = "OK";

enum { B_CELL = 1, B_KEY, B_SLOT, B_ITEM, B_SEND };
/* the send keys */
enum {
	K_SEND,
	K_CANCEL,
	K_FIELD,
	K_NAME_OK,
	K_NAME_CANCEL,
	K_LESS,
	K_MORE,
	K_OK,
	K_YES,
	K_NO,
	K_GIL,
	K_GIL_FIELD,
	K_CANCEL_MODE,
	NKEY,
};
enum { MAX_ITEMS = 80, OPEN_WAIT = 120 };

/* points */
const float PAD = 14, CELL_H = 52, GAP = 6, KEY_H = 44, HELP_H = 40,
	    FOOT_H = 64, ICON = 28;

const ImU32 LINE = IM_COL32(42, 42, 42, 255),
	    CELL_BG = IM_COL32(21, 21, 21, 255),
	    CELL_EDGE = IM_COL32(68, 68, 68, 255),
	    LIT = IM_COL32(38, 38, 38, 255), INK = IM_COL32(207, 207, 207, 255),
	    DIM = IM_COL32(154, 154, 154, 255),
	    WHITE = IM_COL32(255, 255, 255, 255);

struct Slot {
	struct postio_slot s;
	char name[NAME], sub[NAME + 32];
};

/* The send window, while we drive it. */
struct Send {
	bool on, seen, typing, gil; /* gil: the line types the amount */
	int wait, last, n;
	struct sendio io;
	char raw[POSTIO_NAME]; /* the typed name, game text */
	char typed[NAME];
	struct gamewin_item items[MAX_ITEMS];
	char item_names[MAX_ITEMS][NAME];
	int nitems;
	char help[NKEY][HELP]; /* game text for keys and their help */
	char labels[NLABEL][NAME], inventory[HELP], cancel_mode[HELP];
	char ask[HELP];
	char gil_label[NAME], cancel_title[NAME];
};

struct St {
	MenuList list;
	Slot slots[POSTIO_SLOTS];
	int side, sel, wait;
	int tip; /* the receive key last tapped, for its help line */
	char side_names[NSIDE][HELP], helps[NSIDE][HELP];
	char key_help[3][HELP], sender[NAME];
	const char *side_p[NSIDE];
	char title[NAME], crumb[96];
	Send snd;
} S;

float P(float points)
{
	return menu_list_pt(&S.list, points);
}

float text_h(float size)
{
	return mod_font(1)->CalcTextSizeA(P(size), FLT_MAX, 0, "A").y;
}

void game_text(int cat, int id, char *out, size_t n)
{
	char raw[HELP];

	out[0] = 0;
	if (mods_game_string(cat, id, raw, sizeof(raw)))
		res_utf8(raw, (size_t)-1, out, n, 0);
}

void item_name(uint16_t id, char *out, size_t n)
{
	const ResItem *r = res_item(id);
	int l = xi_game_language() == 0 ? 1 : 0;

	out[0] = 0;
	if (r)
		res_utf8(r->name[l][0] ? r->name[l] : r->name[!l], (size_t)-1,
			 out, n, 0);
}

void read_box(void)
{
	struct postio_slot raw[POSTIO_SLOTS];

	postio_read(S.side == SIDE_RECV ? POSTIO_RECV : POSTIO_SEND, raw);
	for (int i = 0; i < POSTIO_SLOTS; ++i) {
		Slot *s = &S.slots[i];

		s->s = raw[i];
		char from[NAME];

		item_name(raw[i].item, s->name, sizeof(s->name));
		res_utf8(raw[i].from, (size_t)-1, from, sizeof(from), 0);
		s->sub[0] = 0;
		if (from[0])
			snprintf(s->sub, sizeof(s->sub), "%s %s", S.sender,
				 from);
	}
	if (S.sel >= 0 && !S.slots[S.sel].s.used)
		S.sel = -1;
}

/* A receive key held or last tapped shows the game's help line for it. */
const char *help_line(void)
{
	for (int k = 0; S.side == SIDE_RECV && k < 3; ++k)
		if (menu_list_body_pressed(&S.list, B_KEY * 10000 + k, -1))
			return S.key_help[k];
	if (S.side == SIDE_RECV && S.tip >= 0)
		return S.key_help[S.tip];
	return S.helps[S.side];
}

void draw_cell(ImDrawList *dl, int i, ImVec2 ca, ImVec2 cb, int spot)
{
	const Slot *s = &S.slots[i];
	ImTextureID t = mod_item_icon(s->s.item);
	float x = ca.x + P(8), w;
	char n[24] = "";
	bool on = i == S.sel;

	dl->AddRectFilled(ca, cb,
			  menu_list_body_pressed(&S.list, spot, -1) ?
				  MOD_KEY_BG_DOWN :
			  on ? LIT :
			       CELL_BG);
	dl->AddRect(ca, cb, on ? WHITE : CELL_EDGE, 0, 0, P(1));
	if (t)
		dl->AddImage(ImTextureRef(t),
			     ImVec2(x, ca.y + (P(CELL_H) - P(ICON)) / 2),
			     ImVec2(x + P(ICON),
				    ca.y + (P(CELL_H) + P(ICON)) / 2));
	x += P(ICON) + P(8);
	w = cb.x - P(8) - x;
	if (s->s.count > 1 || s->s.item == POSTIO_GIL) {
		float tw;

		snprintf(n, sizeof(n), "%u", (unsigned)s->s.count);
		tw = mod_font(0)->CalcTextSizeA(P(13), FLT_MAX, 0, n).x;
		w -= tw + P(6);
		dl->AddText(mod_font(0), P(13),
			    ImVec2(cb.x - P(8) - tw, ca.y + P(8)), DIM, n);
	}
	mod_text(dl, on, P(13), ImVec2(x, ca.y + P(8)), w, on ? WHITE : INK,
		 s->name);
	if (s->sub[0])
		mod_text(dl, false, P(11), ImVec2(x, cb.y - text_h(11) - P(8)),
			 cb.x - P(8) - x, DIM, s->sub);
}

void draw_slots(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	int shown[POSTIO_SLOTS], n = 0;
	float scroll;

	for (int i = 0; i < POSTIO_SLOTS; ++i)
		if (S.slots[i].s.used)
			shown[n++] = i;
	scroll = menu_list_body_area(
		&S.list, MENU_AREA_ROWS, a, b,
		(float)n * (P(CELL_H) + P(GAP)) + 2 * P(PAD), false);
	dl->PushClipRect(a, b, true);
	for (int k = 0; k < n; ++k) {
		int i = shown[k];
		ImVec2 ca(a.x + P(PAD),
			  a.y + P(PAD) + (float)k * (P(CELL_H) + P(GAP)) -
				  scroll);
		ImVec2 cb(b.x - P(PAD), ca.y + P(CELL_H));

		if (cb.y < a.y || ca.y > b.y)
			continue;
		draw_cell(dl, i, ca, cb, B_CELL * 10000 + i);
		if (S.side == SIDE_RECV)
			menu_list_body_spot(&S.list, B_CELL * 10000 + i, -1, ca,
					    cb, MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

void draw_foot(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float kw = P(110), right = b.x - P(PAD);
	float y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;
	bool idle = postio_idle() != 0;

	dl->AddLine(a, ImVec2(b.x, a.y), LINE, P(1));
	if (S.side == SIDE_SEND) {
		bool on = !postio_game_window();

		menu_list_body_key(&S.list, dl, B_KEY * 10000 + 3, -1,
				   ImVec2(right - kw, y),
				   ImVec2(right, y + P(KEY_H)), SEND, on, !on);
		return;
	}
	for (int k = 0; k < 3; ++k) {
		float kx =
			right - (float)(3 - k) * kw - (float)(2 - k) * P(GAP);
		bool on = idle && S.sel >= 0 && S.slots[S.sel].s.can;

		menu_list_body_key(&S.list, dl, B_KEY * 10000 + k, -1,
				   ImVec2(kx, y), ImVec2(kx + kw, y + P(KEY_H)),
				   KEYS[k], on && k == 0, !on);
	}
}

/* --- send ---------------------------------------------------------------- */

void send_texts(void)
{
	Send *d = &S.snd;

	game_text(CAT_HELP, H_SEND_KEY, d->help[K_SEND], HELP);
	game_text(CAT_HELP, H_CANCEL_KEY, d->help[K_CANCEL], HELP);
	game_text(CAT_HELP, H_NAME, d->help[K_FIELD], HELP);
	game_text(CAT_HELP, H_NAME_OK, d->help[K_NAME_OK], HELP);
	game_text(CAT_HELP, H_NAME_CANCEL, d->help[K_NAME_CANCEL], HELP);
	game_text(CAT_LABELS, L_YES, d->help[K_YES], HELP);
	game_text(CAT_LABELS, L_NO, d->help[K_NO], HELP);
	for (int i = 0; i < NLABEL; ++i)
		game_text(CAT_LABELS, L_RECIPIENT + i, d->labels[i], NAME);
	game_text(CAT_LABELS, L_INVENTORY, d->inventory, HELP);
	game_text(CAT_LABELS, L_CANCEL_MODE, d->cancel_mode, HELP);
	game_text(CAT_HELP, H_CANCEL_DELIVERY, d->help[K_CANCEL_MODE], HELP);
	game_text(CAT_TITLES, T_CANCEL_DELIVERY, d->cancel_title, NAME);
	item_name(POSTIO_GIL, d->gil_label, NAME);
}

const char *label_text(int id)
{
	int i = id ? id - L_RECIPIENT : 0;

	return i >= 0 && i < NLABEL ? S.snd.labels[i] : "";
}

/* The send window's slots into the cells. */
void send_slots(void)
{
	const struct sendio *io = &S.snd.io;

	for (int i = 0; i < POSTIO_SLOTS; ++i) {
		const struct sendio_slot *v = &io->slot[i];
		Slot *s = &S.slots[i];
		char to[NAME];

		memset(&s->s, 0, sizeof(s->s));
		s->s.used = v->used;
		s->s.item = v->item;
		s->s.count = v->count;
		s->name[0] = s->sub[0] = 0;
		if (!v->used)
			continue;
		item_name(v->item, s->name, sizeof(s->name));
		res_utf8(v->to, (size_t)-1, to, sizeof(to), 0);
		if (v->label)
			snprintf(s->sub, sizeof(s->sub), "%s %s",
				 label_text(v->label), to);
	}
}

void send_items(void)
{
	Send *d = &S.snd;

	d->nitems = sendio_items(d->items, MAX_ITEMS);
	for (int i = 0; i < d->nitems; ++i)
		item_name((uint16_t)d->items[i].id, d->item_names[i], NAME);
}

/* Closes the input line and keeps the name as it was. */
void stop_typing(void)
{
	if (S.snd.typing)
		le_end();
	S.snd.typing = false;
	S.snd.gil = false;
	res_utf8(S.snd.raw, (size_t)-1, S.snd.typed, NAME, 0);
}

void poll_typing(void)
{
	char t[POSTIO_NAME];
	int r;

	if (!S.snd.typing)
		return;
	r = le_poll(t, sizeof(t));
	if (S.snd.gil) {
		if (r == LE_TYPING || r == LE_DONE)
			S.snd.n = SDL_clamp(atoi(t), 0, S.snd.io.most);
		if (r != LE_TYPING)
			S.snd.typing = S.snd.gil = false;
		return;
	}
	if (r == LE_TYPING) {
		res_utf8(t, (size_t)-1, S.snd.typed, NAME, 0);
		return;
	}
	S.snd.typing = false;
	if (r != LE_DONE) {
		fprintf(stderr, "[send] name typing canceled, name kept\n");
		res_utf8(S.snd.raw, (size_t)-1, S.snd.typed, NAME, 0);
		return;
	}
	snprintf(S.snd.raw, sizeof(S.snd.raw), "%s", t);
	res_utf8(t, (size_t)-1, S.snd.typed, NAME, 0);
}

void send_frame(void)
{
	Send *d = &S.snd;
	int was = d->io.step;

	if (!d->on)
		return;
	poll_typing();
	sendio_read(&d->io);
	if (d->io.step != SENDIO_NONE) {
		d->seen = true;
	} else if (d->seen || --d->wait <= 0) {
		stop_typing();
		d->on = false;
		S.wait = 0;
		return;
	}
	if (S.side == SIDE_SEND)
		send_slots();
	if (d->io.step == SENDIO_ITEMS)
		send_items();
	if (d->io.step == SENDIO_COUNT && was != SENDIO_COUNT)
		d->n = d->io.count > 0 ? d->io.count : 1;
	if (d->io.step == SENDIO_GIL && was != SENDIO_GIL)
		d->n = d->io.count;
	if (d->io.step != SENDIO_NAME && d->io.step != SENDIO_GIL)
		stop_typing();
	if (d->io.step == SENDIO_ASK && d->io.ask >= 0 &&
	    d->io.ask < POSTIO_SLOTS) {
		const struct sendio_slot *v = &d->io.slot[d->io.ask];
		char to[NAME];

		res_utf8(v->to, (size_t)-1, to, sizeof(to), 0);
		snprintf(d->ask, sizeof(d->ask), "%s %s",
			 label_text(v->label ? v->label : L_RECIPIENT), to);
	}
	d->last = d->io.step;
}

const char *send_help(void)
{
	const Send *d = &S.snd;

	static const int KEYS_HELP[] = { K_SEND, K_CANCEL, K_CANCEL_MODE };

	for (int k : KEYS_HELP)
		if (menu_list_body_pressed(&S.list, B_SEND * 10000 + k, -1))
			return d->help[k];
	switch (d->io.step) {
	case SENDIO_NAME:
		return d->raw[0] ? d->help[K_NAME_OK] : d->help[K_FIELD];
	case SENDIO_ITEMS:
		return d->inventory;
	case SENDIO_ASK:
		return d->ask;
	case SENDIO_SLOTS:
		if (d->io.cancel_mode)
			return d->cancel_mode;
		break;
	default:
		break;
	}
	return S.helps[SIDE_SEND];
}

void send_key(ImDrawList *dl, int k, int at, ImVec2 a, ImVec2 b,
	      const char *label, bool lit, bool off)
{
	float kw = P(110), right = b.x - P(PAD) - (float)at * (kw + P(GAP));
	float y = a.y + (P(FOOT_H) - P(KEY_H)) / 2;

	menu_list_body_key(&S.list, dl, B_SEND * 10000 + k, -1,
			   ImVec2(right - kw, y), ImVec2(right, y + P(KEY_H)),
			   label, lit, off);
}

/* The 8 slots, each a tap on the game's row. */
void send_grid(ImDrawList *dl, ImVec2 a, ImVec2 b, bool live)
{
	float cw = (b.x - a.x - 2 * P(PAD) - P(GAP)) / 2;

	for (int i = 0; i < POSTIO_SLOTS; ++i) {
		float x = a.x + P(PAD) + (float)(i % 2) * (cw + P(GAP));
		float y = a.y + P(PAD) + (float)(i / 2) * (P(CELL_H) + P(GAP));
		ImVec2 ca(x, y), cb(x + cw, y + P(CELL_H));

		if (ca.y > b.y)
			break;
		draw_cell(dl, i, ca, cb, B_SLOT * 10000 + i);
		if (live)
			menu_list_body_spot(&S.list, B_SLOT * 10000 + i, -1, ca,
					    cb, -1);
	}
}

void send_list(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Send *d = &S.snd;
	float h = P(36), scroll;

	scroll = menu_list_body_area(&S.list, MENU_AREA_ROWS, a, b,
				     (float)d->nitems * h + 2 * P(PAD), false);
	dl->PushClipRect(a, b, true);
	for (int i = 0; i < d->nitems; ++i) {
		ImVec2 ra(a.x + P(PAD), a.y + P(PAD) + (float)i * h - scroll);
		ImVec2 rb(b.x - P(PAD), ra.y + h);
		bool dim = d->items[i].dim != 0;
		int id = B_ITEM * 10000 + i;

		if (rb.y < a.y || ra.y > b.y)
			continue;
		if (menu_list_body_pressed(&S.list, id, -1))
			dl->AddRectFilled(ra, rb, MOD_KEY_BG_DOWN);
		dl->AddLine(ImVec2(ra.x, rb.y), rb, LINE, P(1));
		mod_text(dl, false, P(14),
			 ImVec2(ra.x + P(8), ra.y + (h - text_h(14)) / 2),
			 rb.x - ra.x - P(16), dim ? DIM : INK,
			 d->item_names[i]);
		if (!dim)
			menu_list_body_spot(&S.list, id, -1, ra, rb,
					    MENU_AREA_ROWS);
	}
	dl->PopClipRect();
	menu_list_body_scrollbar(&S.list, dl, MENU_AREA_ROWS);
}

/* A field that a tap types into, through the game's input line. */
void send_field(ImDrawList *dl, ImVec2 a, ImVec2 b, int k, const char *t,
		bool set)
{
	ImVec2 fa(a.x + P(PAD), a.y + P(PAD)), fb(b.x - P(PAD), fa.y + P(44));
	int id = B_SEND * 10000 + k;

	dl->AddRectFilled(fa, fb,
			  menu_list_body_pressed(&S.list, id, -1) ?
				  MOD_KEY_BG_DOWN :
				  CELL_BG);
	dl->AddRect(fa, fb, S.snd.typing ? WHITE : CELL_EDGE, 0, 0, P(1));
	mod_text(dl, false, P(15),
		 ImVec2(fa.x + P(10), fa.y + (P(44) - text_h(15)) / 2),
		 fb.x - fa.x - P(20), set ? WHITE : DIM, t);
	menu_list_body_spot(&S.list, id, -1, fa, fb, -1);
}

void send_name(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Send *d = &S.snd;

	send_field(dl, a, b, K_FIELD, d->typed[0] ? d->typed : d->help[K_FIELD],
		   d->typed[0]);
}

void send_gil(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Send *d = &S.snd;
	char t[64];

	snprintf(t, sizeof(t), "%d / %d %s", d->n, d->io.most, d->gil_label);
	send_field(dl, a, b, K_GIL_FIELD, t, d->n > 0);
}

void send_count(ImDrawList *dl, ImVec2 a)
{
	const Send *d = &S.snd;
	float k = P(KEY_H), y = a.y + P(PAD), x = a.x + P(PAD);
	char t[24];

	snprintf(t, sizeof(t), "%d / %d", d->n, d->io.most);
	menu_list_body_key(&S.list, dl, B_SEND * 10000 + K_LESS, -1,
			   ImVec2(x, y), ImVec2(x + k, y + k), "-", false,
			   d->n <= 1);
	mod_text(dl, true, P(14), ImVec2(x + k, y + (k - text_h(14)) / 2),
		 P(90), WHITE, t, true);
	x += k + P(90);
	menu_list_body_key(&S.list, dl, B_SEND * 10000 + K_MORE, -1,
			   ImVec2(x, y), ImVec2(x + k, y + k), "+", false,
			   d->n >= d->io.most);
}

void send_draw(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	const Send *d = &S.snd;
	ImVec2 fa(a.x, b.y - P(FOOT_H)), body_b(b.x, fa.y);
	int step = d->io.step;
	bool slots = step == SENDIO_SLOTS;

	dl->AddLine(fa, ImVec2(b.x, fa.y), LINE, P(1));
	switch (step) {
	case SENDIO_NAME:
		send_name(dl, a, body_b);
		send_key(dl, K_NAME_OK, 0, fa, b, d->help[K_YES], true,
			 !d->raw[0] || d->typing);
		send_key(dl, K_NAME_CANCEL, 1, fa, b, d->help[K_NAME_CANCEL],
			 false, false);
		send_key(dl, K_CANCEL_MODE, 2, fa, b, d->cancel_title, false,
			 d->typing);
		return;
	case SENDIO_GIL:
		send_gil(dl, a, body_b);
		send_key(dl, K_OK, 0, fa, b, OK, true, d->n <= 0 || d->typing);
		send_key(dl, K_CANCEL, 1, fa, b, d->help[K_CANCEL], false,
			 false);
		return;
	case SENDIO_ITEMS:
		send_list(dl, a, body_b);
		send_key(dl, K_CANCEL, 0, fa, b, d->help[K_CANCEL], false,
			 false);
		return;
	case SENDIO_COUNT:
		send_grid(dl, ImVec2(a.x, a.y + P(KEY_H) + P(PAD)), body_b,
			  false);
		send_count(dl, a);
		send_key(dl, K_OK, 0, fa, b, OK, true, false);
		send_key(dl, K_CANCEL, 1, fa, b, d->help[K_CANCEL], false,
			 false);
		return;
	case SENDIO_ASK:
		send_grid(dl, a, body_b, false);
		send_key(dl, K_YES, 0, fa, b, d->help[K_YES], true, false);
		send_key(dl, K_NO, 1, fa, b, d->help[K_NO], false, false);
		return;
	default:
		send_grid(dl, a, body_b, slots);
		send_key(dl, K_SEND, 0, fa, b, SEND,
			 slots && !d->io.cancel_mode,
			 !slots || d->io.cancel_mode);
		send_key(dl, K_CANCEL, 1, fa, b, d->help[K_CANCEL], false,
			 !slots);
		send_key(dl, K_GIL, 2, fa, b, d->gil_label, false,
			 !slots || d->io.cancel_mode);
		return;
	}
}

void send_press(int k)
{
	Send *d = &S.snd;

	switch (k) {
	case K_SEND:
		sendio_tap(SENDIO_ROW_SEND);
		break;
	case K_CANCEL:
		if (d->io.step == SENDIO_ITEMS)
			sendio_pick(-1);
		else if (d->io.step == SENDIO_COUNT)
			sendio_count(0);
		else if (d->io.step == SENDIO_GIL)
			sendio_gil(0);
		else
			sendio_tap(SENDIO_ROW_CANCEL);
		break;
	case K_FIELD:
		if (!d->typing && !le_active() &&
		    le_begin(d->raw, POSTIO_NAME - 1))
			d->typing = true;
		fprintf(stderr, "[send] name field tapped: typing %s\n",
			d->typing ? "started" : "refused");
		break;
	case K_NAME_OK:
		if (d->raw[0] && !d->typing)
			sendio_name(d->raw);
		break;
	case K_NAME_CANCEL:
		stop_typing();
		sendio_name(NULL);
		break;
	case K_LESS:
		if (d->n > 1)
			--d->n;
		break;
	case K_MORE:
		if (d->n < d->io.most)
			++d->n;
		break;
	case K_OK:
		if (d->io.step == SENDIO_GIL)
			sendio_gil(d->n);
		else
			sendio_count(d->n);
		break;
	case K_GIL:
		sendio_tap(SENDIO_ROW_GIL);
		break;
	case K_GIL_FIELD:
		if (!d->typing && !le_active() && le_begin("", 9)) {
			d->typing = true;
			d->gil = true;
		}
		fprintf(stderr, "[send] gil field tapped: typing %s\n",
			d->typing ? "started" : "refused");
		break;
	case K_CANCEL_MODE:
		stop_typing();
		sendio_cancel_mode();
		break;
	case K_YES:
	case K_NO:
		sendio_answer(k == K_YES);
		break;
	default:
		break;
	}
}

void send_start(void)
{
	Send *d = &S.snd;

	memset(d, 0, sizeof(*d));
	send_texts();
	if (!sendio_open())
		return;
	d->on = true;
	d->wait = OPEN_WAIT;
	if (postio_fake()) {
		/* lets a test go past the name without a keyboard */
		snprintf(d->raw, sizeof(d->raw), "Testname");
		snprintf(d->typed, sizeof(d->typed), "Testname");
		fprintf(stderr, "[send] fake name prefilled: Testname\n");
	}
	S.sel = -1;
	menu_list_rows_top(&S.list);
}

} // namespace

bool post_ready(void)
{
	return postio_ready() != 0;
}

void post_open(void)
{
	S.side = SIDE_RECV;
	S.sel = -1;
	S.tip = -1;
	S.wait = 0;
	menu_list_reset(&S.list);
	game_text(CAT_TITLES, T_DELIVERY, S.title, sizeof(S.title));
	snprintf(S.crumb, sizeof(S.crumb), "Menu / Mog House / %s", S.title);
	game_text(CAT_HELP, H_RECEIVE, S.side_names[SIDE_RECV], HELP);
	game_text(CAT_HELP, H_SEND, S.side_names[SIDE_SEND], HELP);
	game_text(CAT_HELP, H_PICK, S.helps[SIDE_RECV], HELP);
	game_text(CAT_HELP, H_SEND_PICK, S.helps[SIDE_SEND], HELP);
	game_text(CAT_HELP, H_TAKE, S.key_help[0], HELP);
	game_text(CAT_HELP, H_DISPOSE, S.key_help[1], HELP);
	game_text(CAT_HELP, H_RETURN, S.key_help[2], HELP);
	game_text(CAT_LABELS, L_SENDER, S.sender, sizeof(S.sender));
	for (int i = 0; i < NSIDE; ++i)
		S.side_p[i] = S.side_names[i];
	postio_open();
	read_box();
}

void post_close(void)
{
	if (S.snd.on)
		sendio_close();
	stop_typing();
	S.snd.on = false;
	postio_close();
	menu_list_reset(&S.list);
}

/* The server fills the box a little later: look twice a second. */
void post_frame(void)
{
	postio_frame();
	send_frame();
	if (S.snd.on)
		return;
	if (--S.wait > 0)
		return;
	S.wait = 30;
	read_box();
}

void post_draw(ImDrawList *dl, ImVec2 a, ImVec2 b, float pt)
{
	MenuListView v;

	v.crumb = S.crumb;
	v.title = S.title;
	v.side_title = S.title;
	v.side = S.side_p;
	v.nside = NSIDE;
	v.side_lit = S.side;
	v.rows = NULL;
	v.nrows = 0;
	v.side_tags = NULL;
	v.side_warn = 0;
	v.side_grey = 0;
	v.body = true;
	menu_list_draw(&S.list, dl, a, b, pt, &v);
	a = S.list.body_a;
	b = S.list.body_b;
	dl->AddText(mod_font(0), P(13),
		    ImVec2(a.x + P(PAD), a.y + (P(HELP_H) - text_h(13)) / 2),
		    INK,
		    S.snd.on && S.side == SIDE_SEND ? send_help() : help_line(),
		    NULL, b.x - a.x - 2 * P(PAD));
	dl->AddLine(ImVec2(a.x, a.y + P(HELP_H)), ImVec2(b.x, a.y + P(HELP_H)),
		    LINE, P(1));
	if (S.snd.on && S.side == SIDE_SEND) {
		send_draw(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)), b);
		return;
	}
	draw_slots(dl, ImVec2(a.x, a.y + P(HELP_H) + P(1)),
		   ImVec2(b.x, b.y - P(FOOT_H)));
	draw_foot(dl, ImVec2(a.x, b.y - P(FOOT_H)), b);
}

bool post_escape(void)
{
	if (!S.snd.typing)
		return false;
	/* lineedit closes the line once the key is up */
	fprintf(stderr, "[send] Escape while typing: the screen stays\n");
	return true;
}

int post_pointer(int id, int phase, float x, float y)
{
	int i = -1, t = menu_list_pointer(&S.list, id, phase, x, y, &i);

	switch (t) {
	case MENU_TAP_BACK:
		return POST_BACK;
	case MENU_TAP_CLOSE:
		return POST_CLOSE;
	case MENU_TAP_SIDE:
		if (i >= 0 && i < NSIDE && i != S.side) {
			S.side = i;
			S.sel = -1;
			S.tip = -1;
			menu_list_rows_top(&S.list);
			read_box();
		}
		return POST_STAY;
	case MENU_TAP_BODY:
		break;
	default:
		return POST_STAY;
	}
	switch (i / 10000) {
	case B_CELL:
		if (i % 10000 < POSTIO_SLOTS && S.slots[i % 10000].s.used)
			S.sel = i % 10000;
		break;
	case B_SLOT:
		sendio_tap(i % 10000 + 1);
		break;
	case B_ITEM:
		if (i % 10000 < S.snd.nitems)
			sendio_pick(S.snd.items[i % 10000].index);
		break;
	case B_SEND:
		send_press(i % 10000);
		break;
	case B_KEY:
		if (i % 10000 == 3 && sendio_ready()) {
			if (!postio_game_window())
				send_start();
			return POST_STAY;
		}
		if (i % 10000 == 3)
			return !postio_game_window() && postio_send_window() ?
				       POST_GAME :
				       POST_STAY;
		S.tip = i % 10000;
		if (S.sel >= 0 && postio_act(i % 10000, S.sel)) {
			S.wait = 0;
			if (postio_fake())
				S.sel = -1;
		}
		break;
	default:
		break;
	}
	return POST_STAY;
}
