/*
 * Minimap: the game's own zone map, round, in a corner of the screen. You
 * are the arrow in its middle, over a cone that shows where the camera looks.
 * Dots mark who the game draws nearby.
 *
 * It stands in for the game's compass, which it hides. Under it are what
 * the compass showed and more: the weekday, the Vana'diel time, the weather
 * and where you are on the map's grid. Weekdays and weathers show as their
 * element's colour. On a phone it takes the compass's place past the stick.
 *
 * The game keeps one map image per zone and floor, and a table that says
 * where each sits in the world (xi_game_map). East is +X and north is +Z:
 *
 *	image x = x * scale * 0.2 - ox
 *	image y = -z * scale * 0.2 - oy
 *
 * The floor comes from a ray down through the collision mesh
 * (xi_game_floor), cast again each time you move.
 *
 * The wheel over the map zooms it. Shift and a drag move it, and Shift and
 * the wheel size it. Places are kept in mods.cfg under [minimap].
 *
 * Angles are clockwise from north, in radians. The game's yaw is 0 facing
 * east.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xi_mod.h"

#define PI_F 3.14159265f
#define PX_PER_SCALE 0.2f /* map pixels per yalm, per unit of map scale */
#define PAD 256 /* empty pixels around the image: the disc never leaves it */
#define SEGMENTS 64
#define DOT_SEGMENTS 10
#define RANGE 75.0f /* yalms from you to the edge, at zoom 1 */
#define CHAT_MODE 207 /* the chat mode of the host's own lines */
#define TOUCH_ACROSS 104 /* points across, in the compass's place */
#define VANA_DAY 3456 /* Vana'diel seconds */
#define VANA_HOUR 144
#define INFO_NS 250000000ull
#define INFO_ROW 18 /* points: the line under the disc */
/* weather: zone-in (0x00A) at +0x68, a change (0x057) at +0x08 */
#define PKT_ZONE_IN 0x00a
#define PKT_WEATHER 0x057
#define ZONE_IN_WEATHER 0x68
#define CHANGE_WEATHER 0x08

/* entity_t */
#define E_POS 0x04 /* x, height, z */
#define E_YAW 0x18
#define E_HPP 0xec /* u8 */
#define E_FLAGS0 0x120
#define E_STATUS 0x170
#define E_CLAIM 0x188
#define E_SPAWN 0x1d0
#define DRAWN 0x200 /* E_FLAGS0: the game draws the entity */
#define SPAWN_PC 0x01
#define SPAWN_MOB 0x10
#define STATUS_DEAD 2
#define STATUS_DEAD_ENGAGED 3
#define STATUS_EVENT 4
/* partymember_t */
#define P_SERVER_ID 0x18
#define P_INDEX 0x1c
#define P_ACTIVE 0x7a /* u8 */

#define MEMBERS 18
#define MAX_DOTS 128

#define ACROSS_MIN 0.1f
#define ACROSS_MAX 0.6f
#define ZOOM_MIN 0.5f
#define ZOOM_MAX 4.0f
#define WHEEL_STEP 1.15f
#define STILL_NS 3000000000ull /* standing this long starts the fade */
#define FADE_NS 500000000.0f
#define MOVED 0.01f

/* Window messages, as the mouse event has them. */
#define MSG_MOVE 0x200
#define MSG_LEFT_DOWN 0x201
#define MSG_LEFT_UP 0x202
#define MSG_WHEEL 0x20a
#define DIK_LSHIFT 0x2a
#define DIK_RSHIFT 0x36

/* The elements in weekday order, Firesday first, with a colour each. */
enum element {
	EL_FIRE,
	EL_EARTH,
	EL_WATER,
	EL_WIND,
	EL_ICE,
	EL_THUNDER,
	EL_LIGHT,
	EL_DARK,
	EL_COUNT
};

static const uint32_t ELEMENT_RGB[EL_COUNT] = {
	0xff5a46, 0xd8b25a, 0x4a90ff, 0x5ad070,
	0x9ad8ff, 0xc080ff, 0xf4f4f4, 0x8a6aa8,
};
/* weathers 4 to 19 come in pairs, the weak one first */
static const enum element WEATHER_EL[8] = {
	EL_FIRE, EL_WATER,   EL_EARTH, EL_WIND,
	EL_ICE,	 EL_THUNDER, EL_LIGHT, EL_DARK,
};
/* clear, sunny, cloudy, fog */
static const uint32_t SKY_RGB[4] = { 0x9ad8ff, 0xffd84a, 0xb0b4bc, 0x80848c };

enum dot_kind { DOT_NPC, DOT_PC, DOT_ENEMY, DOT_CLAIMED, DOT_PARTY, DOT_KINDS };
enum dots_shown { DOTS_OFF, DOTS_PARTY, DOTS_ALL };

static const uint32_t DOT_RGB[DOT_KINDS] = {
	0x7fdc7f, 0xffffff, 0xf0c040, 0xf04a3c, 0x5ab4ff,
};

struct dot {
	float x, z; /* yalms from you */
	enum dot_kind kind;
};

static struct {
	/* settings */
	int shown, turn, dots, fade;
	float x, y; /* 0 at the left (top) edge, 1 at the right (bottom) */
	float size; /* across, a part of the screen's height */
	float zoom, opacity;
	/* what the game says */
	int live, has_map, known;
	struct xi_map map;
	uint32_t zone;
	float px, pz, yaw, cam;
	float at[3]; /* where the floor was last read */
	uint64_t moved_ns, step_ns;
	float alpha; /* the fade, 0 to 1 */
	struct dot dot[MAX_DOTS];
	int ndots;
	/* the picture loaded */
	uint32_t file, image;
	int iw, ih;
	/* what the compass showed: the weekday is Firesday 0 to Darksday 7 */
	int hour, minute, weekday, weather;
	char grid[16];
	uint64_t info_ns;
	/* the disc as last drawn, for the mouse; strip: the facts' height */
	float w, h, cx, cy, r, strip;
	int dragging;
	float grab_x, grab_y;
} g_mm;

static float clampf(float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static void save(void)
{
	config_set_float("minimap", "x", g_mm.x);
	config_set_float("minimap", "y", g_mm.y);
	config_set_float("minimap", "size", g_mm.size);
	config_set_float("minimap", "zoom", g_mm.zoom);
	config_set_float("minimap", "opacity", g_mm.opacity);
}

/* --- the game's state ----------------------------------------------------- */

struct party {
	uint32_t index[MEMBERS], id[MEMBERS];
	int n;
};

static void read_party(struct party *p)
{
	p->n = 0;
	for (uint32_t i = 0; i < MEMBERS; ++i) {
		uint32_t m = xi_game_party_member(i);

		if (!m || !xi_game_rd8(m + P_ACTIVE))
			continue;
		p->index[p->n] = xi_game_rd32(m + P_INDEX);
		p->id[p->n++] = xi_game_rd32(m + P_SERVER_ID);
	}
}

static int in(const uint32_t *set, int n, uint32_t v)
{
	for (int i = 0; i < n; ++i)
		if (set[i] == v)
			return 1;
	return 0;
}

/* The dot entity e at index i gets, or -1 for none. */
static int kind_of(uint32_t e, uint32_t i, const struct party *p)
{
	uint32_t spawn = xi_game_rd32(e + E_SPAWN);
	uint32_t status = xi_game_rd32(e + E_STATUS), claim;

	if (!(xi_game_rd32(e + E_FLAGS0) & DRAWN) || status == STATUS_DEAD ||
	    status == STATUS_DEAD_ENGAGED)
		return -1;
	if (in(p->index, p->n, i))
		return DOT_PARTY;
	if (g_mm.dots != DOTS_ALL)
		return -1;
	if (spawn & SPAWN_PC)
		return DOT_PC;
	if (!(spawn & SPAWN_MOB))
		return DOT_NPC;
	if (!xi_game_rd8(e + E_HPP))
		return -1;
	claim = xi_game_rd32(e + E_CLAIM);
	return claim && in(p->id, p->n, claim) ? DOT_CLAIMED : DOT_ENEMY;
}

static void read_dots(int32_t me)
{
	float range = RANGE / g_mm.zoom;
	uint32_t count = xi_game_entity_count();
	struct party p;

	g_mm.ndots = 0;
	if (g_mm.dots == DOTS_OFF)
		return;
	read_party(&p);
	for (uint32_t i = 0; i < count && g_mm.ndots < MAX_DOTS; ++i) {
		uint32_t e = (int32_t)i == me ? 0 : xi_game_entity(i);
		float pos[3], x, z;
		int kind;

		if (!e || !xi_game_rd(e + E_POS, pos, sizeof(pos)))
			continue;
		x = pos[0] - g_mm.px;
		z = pos[2] - g_mm.pz;
		if (x * x + z * z > range * range)
			continue;
		kind = kind_of(e, i, &p);
		if (kind >= 0)
			g_mm.dot[g_mm.ndots++] = (struct dot){ x, z, kind };
	}
}

static void read_map(const float pos[3])
{
	uint32_t zone = xi_game_map_zone();
	int floor = xi_game_floor(pos[0], pos[1], pos[2]);
	struct xi_map m;

	/* The ray can miss on a ledge. The floor you were on still holds. */
	if (floor < 0 && zone == g_mm.zone && g_mm.has_map)
		return;
	g_mm.has_map = xi_game_map(zone, floor < 0 ? 0 : floor, &m);
	g_mm.zone = zone;
	if (g_mm.has_map) {
		g_mm.map = m;
		g_mm.known = xi_game_map_shown(&m);
	}
}

static void fade(uint64_t now)
{
	float step = (float)(now - g_mm.step_ns) / FADE_NS;
	int hide = g_mm.fade && !g_mm.dragging &&
		   now - g_mm.moved_ns > STILL_NS;

	g_mm.step_ns = now;
	g_mm.alpha = clampf(g_mm.alpha + (hide ? -step : step), 0, 1);
}

/*
 * The game takes its compass away under menus that open over it and in
 * events. The minimap goes with it. Its small prompts leave the compass
 * up, so the minimap also steps aside for them: a phone's minimap covers
 * their keys.
 */
static const char *const PROMPTS[] = { "yesno", "comyn",   "confyn",
				       "aucyn", "merityn", "sortyn",
				       "ok",	"dead",	   "evitem01" };

static int compass_up(void)
{
	if (!gameui_ready())
		return 1;
	for (size_t i = 0; i < sizeof(PROMPTS) / sizeof(*PROMPTS); ++i)
		if (gameui_window_up(PROMPTS[i]))
			return 0;
	return gameui_window_up("compass");
}

/* The newer of the zone-in's weather and the last change's; -1: unknown. */
static int read_weather(void)
{
	uint8_t b[0x80];
	uint64_t zoned = 0, changed = 0;
	size_t nz = xi_packet_last(0, PKT_ZONE_IN, b, sizeof(b), &zoned);
	int w = nz > ZONE_IN_WEATHER + 1 ?
			b[ZONE_IN_WEATHER] | b[ZONE_IN_WEATHER + 1] << 8 :
			-1;
	size_t nc = xi_packet_last(0, PKT_WEATHER, b, sizeof(b), &changed);

	if (nc > CHANGE_WEATHER && (!nz || changed >= zoned))
		w = b[CHANGE_WEATHER];
	return w >= 0 && w < 20 ? w : -1;
}

static void read_info(uint64_t now)
{
	double s;

	if (now - g_mm.info_ns < INFO_NS)
		return;
	g_mm.info_ns = now;
	s = xi_game_vana_seconds();
	if (s >= 0) {
		uint32_t t = (uint32_t)s;

		g_mm.hour = (int)(t % VANA_DAY / VANA_HOUR);
		g_mm.minute = (int)(t % VANA_HOUR * 60 / VANA_HOUR);
		g_mm.weekday = (int)(t / VANA_DAY % 8);
	} else {
		g_mm.hour = -1;
	}
	g_mm.weather = read_weather();
	if (!xi_game_map_grid(g_mm.grid, sizeof(g_mm.grid)))
		snprintf(g_mm.grid, sizeof(g_mm.grid), "(?-?)");
}

static void step(void)
{
	int32_t me = xi_game_player_index();
	uint32_t e = me >= 0 ? xi_game_entity((uint32_t)me) : 0;
	uint64_t now = life_now_ns();
	float pos[3], cam[6];

	g_mm.live = g_mm.shown && e && xi_game_login_status() == 2 &&
		    xi_game_rd32(e + E_STATUS) != STATUS_EVENT && compass_up();
	if (!g_mm.live) {
		g_mm.dragging = 0;
		return;
	}
	frame_motion(pos, cam);
	g_mm.px = pos[0];
	g_mm.pz = pos[2];
	xi_game_rd(e + E_YAW, &g_mm.yaw, sizeof(g_mm.yaw));
	g_mm.yaw += PI_F / 2;
	if (cam[3] != cam[0] || cam[5] != cam[2])
		g_mm.cam = atan2f(cam[3] - cam[0], cam[5] - cam[2]);
	if (xi_game_map_zone() != g_mm.zone || !g_mm.moved_ns ||
	    fabsf(pos[0] - g_mm.at[0]) > MOVED ||
	    fabsf(pos[1] - g_mm.at[1]) > MOVED ||
	    fabsf(pos[2] - g_mm.at[2]) > MOVED) {
		read_map(pos);
		memcpy(g_mm.at, pos, sizeof(pos));
		g_mm.moved_ns = now;
	}
	fade(now);
	read_dots(me);
	read_info(now);
}

/* --- drawing -------------------------------------------------------------- */

static uint32_t argb(uint32_t rgb, float alpha)
{
	alpha *= g_mm.opacity * g_mm.alpha;
	return (uint32_t)lrintf(255 * clampf(alpha, 0, 1)) << 24 | rgb;
}

/* The same, without the fade: the compass's facts stay in view. */
static uint32_t argb_info(uint32_t rgb, float alpha)
{
	alpha *= g_mm.opacity;
	return (uint32_t)lrintf(255 * clampf(alpha, 0, 1)) << 24 | rgb;
}

/* The map's image with PAD empty pixels on every side. */
static void load(uint32_t file)
{
	int w = 0, h = 0;
	uint8_t *px, *buf;
	size_t pitch;

	draw_image_free(g_mm.image);
	g_mm.image = 0;
	g_mm.file = file;
	px = res_map_rgba(file, &w, &h);
	if (!px)
		return;
	g_mm.iw = w + 2 * PAD;
	g_mm.ih = h + 2 * PAD;
	pitch = (size_t)g_mm.iw * 4;
	buf = calloc((size_t)g_mm.ih, pitch);
	if (buf) {
		for (int y = 0; y < h; ++y)
			memcpy(buf + (size_t)(y + PAD) * pitch + PAD * 4,
			       px + (size_t)y * (size_t)w * 4, (size_t)w * 4);
		g_mm.image = draw_image_new(buf, g_mm.iw, g_mm.ih);
	}
	free(buf);
	free(px);
}

/* The band between two radii about (x, y), a colour at each edge. */
static void ring(float x, float y, float r0, float r1, uint32_t c0, uint32_t c1)
{
	struct draw_vert v[SEGMENTS * 6];

	for (int i = 0; i < SEGMENTS; ++i) {
		float a = 2 * PI_F * (float)i / SEGMENTS;
		float b = 2 * PI_F * (float)(i + 1) / SEGMENTS;
		struct draw_vert p = { x + r0 * cosf(a), y + r0 * sinf(a), 0, 0,
				       c0 };
		struct draw_vert q = { x + r1 * cosf(a), y + r1 * sinf(a), 0, 0,
				       c1 };
		struct draw_vert r = { x + r1 * cosf(b), y + r1 * sinf(b), 0, 0,
				       c1 };
		struct draw_vert s = { x + r0 * cosf(b), y + r0 * sinf(b), 0, 0,
				       c0 };
		struct draw_vert *o = v + (size_t)i * 6;

		o[0] = p;
		o[1] = q;
		o[2] = r;
		o[3] = p;
		o[4] = r;
		o[5] = s;
	}
	draw_triangles(0, v, SEGMENTS * 6);
}

/*
 * The disc: a plain ground, then the map over it. up is the way the disc's
 * top faces, and px the screen pixels in a yalm.
 */
static void draw_ground(float up, float px)
{
	struct draw_vert v[SEGMENTS * 3];
	int textured = g_mm.has_map && g_mm.map.has_pos && g_mm.image;
	float scale = (float)g_mm.map.scale * PX_PER_SCALE, k = scale / px;
	float mx = PAD + g_mm.px * scale - (float)g_mm.map.ox;
	float my = PAD - g_mm.pz * scale - (float)g_mm.map.oy;
	float c = cosf(up), s = sinf(up);

	for (int i = 0; i < SEGMENTS * 3; ++i) {
		int rim = i % 3, seg = i / 3 + (rim == 2);
		float a = 2 * PI_F * (float)seg / SEGMENTS;
		float dx = rim ? g_mm.r * cosf(a) : 0;
		float dy = rim ? g_mm.r * sinf(a) : 0;

		v[i] = (struct draw_vert){
			g_mm.cx + dx,
			g_mm.cy + dy,
			(mx + (dx * c - dy * s) * k) / (float)g_mm.iw,
			(my + (dx * s + dy * c) * k) / (float)g_mm.ih,
			argb(0x101418, 0.75f),
		};
	}
	draw_triangles(0, v, SEGMENTS * 3);
	if (!textured)
		return;
	for (int i = 0; i < SEGMENTS * 3; ++i)
		v[i].argb = argb(0xffffff, 1);
	draw_triangles(g_mm.image, v, SEGMENTS * 3);
}

/* The way the camera looks, fading out from the middle. */
static void draw_cone(float turn)
{
	enum { PARTS = 8 };
	struct draw_vert v[PARTS * 3];
	float spread = PI_F / 3, r = g_mm.r * 0.6f;

	for (int i = 0; i < PARTS * 3; ++i) {
		int rim = i % 3, part = i / 3 + (rim == 2);
		float a = turn + spread * ((float)part / PARTS - 0.5f);

		v[i] = (struct draw_vert){
			g_mm.cx + (rim ? r * sinf(a) : 0),
			g_mm.cy - (rim ? r * cosf(a) : 0),
			0,
			0,
			argb(0xffffff, rim ? 0 : 0.6f),
		};
	}
	draw_triangles(0, v, PARTS * 3);
}

/* An arrow head, size from its middle to its tip. */
static void arrow_head(float turn, float size, uint32_t colour)
{
	static const float SHAPE[6][2] = {
		{ 0, -1 }, { 0.7f, 0.8f }, { 0, 0.4f },
		{ 0, -1 }, { 0, 0.4f },	   { -0.7f, 0.8f },
	};
	struct draw_vert v[6];
	float c = cosf(turn) * size, s = sinf(turn) * size;

	for (int i = 0; i < 6; ++i)
		v[i] = (struct draw_vert){
			g_mm.cx + SHAPE[i][0] * c - SHAPE[i][1] * s,
			g_mm.cy + SHAPE[i][0] * s + SHAPE[i][1] * c,
			0,
			0,
			colour,
		};
	draw_triangles(0, v, 6);
}

static void disc(float x, float y, float r, uint32_t colour)
{
	struct draw_vert v[DOT_SEGMENTS * 3];

	for (int i = 0; i < DOT_SEGMENTS * 3; ++i) {
		int rim = i % 3, seg = i / 3 + (rim == 2);
		float a = 2 * PI_F * (float)seg / DOT_SEGMENTS;

		v[i] = (struct draw_vert){ x + (rim ? r * cosf(a) : 0),
					   y + (rim ? r * sinf(a) : 0), 0, 0,
					   colour };
	}
	draw_triangles(0, v, DOT_SEGMENTS * 3);
}

/* The party's dots go last, so a crowd does not cover them. */
static void draw_dots(float up, float px, float unit)
{
	float c = cosf(up), s = sinf(up), edge = g_mm.r - 4 * unit;

	for (int kind = 0; kind < DOT_KINDS; ++kind) {
		for (int i = 0; i < g_mm.ndots; ++i) {
			const struct dot *d = &g_mm.dot[i];
			float x = d->x * px, y = -d->z * px;

			if ((int)d->kind != kind || x * x + y * y > edge * edge)
				continue;
			disc(g_mm.cx + x * c + y * s, g_mm.cy - x * s + y * c,
			     3.5f * unit, argb(0x000000, 0.8f));
			disc(g_mm.cx + x * c + y * s, g_mm.cy - x * s + y * c,
			     2.5f * unit, argb(DOT_RGB[kind], 1));
		}
	}
}

static void draw_frame(float up, float unit)
{
	float r = g_mm.r, size = 13 * unit;
	float x = g_mm.cx - sinf(up) * r, y = g_mm.cy - cosf(up) * r;

	ring(g_mm.cx, g_mm.cy, r - 2 * unit, r - unit, argb(0x1a1c20, 0),
	     argb(0x1a1c20, 1));
	ring(g_mm.cx, g_mm.cy, r - unit, r + unit, argb(0xd8d2c0, 1),
	     argb(0x9a9480, 1));
	ring(g_mm.cx, g_mm.cy, r + unit, r + 2.5f * unit, argb(0x1a1c20, 1),
	     argb(0x1a1c20, 0));
	disc(x, y, 8 * unit, argb(0x1a1c20, 1));
	draw_text(x - draw_text_width(size, "N") / 2, y - size / 2, size,
		  argb(0xffffff, 1), "N");
}

static void diamond(float x, float y, float r, uint32_t colour)
{
	struct draw_vert v[6] = {
		{ x, y - r, 0, 0, colour }, { x + r, y, 0, 0, colour },
		{ x, y + r, 0, 0, colour }, { x, y - r, 0, 0, colour },
		{ x, y + r, 0, 0, colour }, { x - r, y, 0, 0, colour },
	};

	draw_triangles(0, v, 6);
}

/* Its element's diamond, two for a strong one; the sky's dot otherwise. */
static void weather_icon(float x, float y, float r, float a)
{
	int w = g_mm.weather;

	if (w < 0)
		return;
	if (w < 4) {
		disc(x, y, r * 0.8f, argb_info(SKY_RGB[w], a));
		return;
	}
	if (w % 2) {
		diamond(x - r * 0.45f, y, r * 0.8f,
			argb_info(ELEMENT_RGB[WEATHER_EL[(w - 4) / 2]], a));
		diamond(x + r * 0.45f, y, r * 0.8f,
			argb_info(ELEMENT_RGB[WEATHER_EL[(w - 4) / 2]], a));
	} else {
		diamond(x, y, r,
			argb_info(ELEMENT_RGB[WEATHER_EL[(w - 4) / 2]], a));
	}
}

/* Text with a dark copy under it, so it reads over any ground. */
static float shadowed(float x, float y, float size, const char *text)
{
	float s = size / 13;

	draw_text(x + s, y + s, size, argb_info(0x000000, 0.8f), text);
	return draw_text(x, y, size, argb_info(0xffffff, 1), text);
}

/*
 * One line under the disc, on the ground itself: the weekday and the
 * time, then the weather and the grid. It stays when the map fades.
 */
static void draw_info(float unit)
{
	float size = 13 * unit, icon = 5 * unit, gap = 5 * unit;
	float y = g_mm.cy + g_mm.r + 4 * unit, mid = y + INFO_ROW * unit / 2;
	float ty = mid - size / 2, w = 0, x;
	char clock[8] = "";

	if (g_mm.hour >= 0)
		snprintf(clock, sizeof(clock), "%02d:%02d", g_mm.hour,
			 g_mm.minute);
	if (clock[0])
		w += 2 * icon + gap + draw_text_width(size, clock) + 3 * gap;
	if (g_mm.weather >= 0)
		w += 2 * icon + gap;
	w += draw_text_width(size, g_mm.grid);
	x = g_mm.cx - w / 2;
	if (clock[0]) {
		diamond(x + icon, mid, icon,
			argb_info(ELEMENT_RGB[g_mm.weekday], 1));
		x += 2 * icon + gap;
		x += shadowed(x, ty, size, clock) + 3 * gap;
	}
	if (g_mm.weather >= 0) {
		weather_icon(x + icon, mid, icon, 1);
		x += 2 * icon + gap;
	}
	shadowed(x, ty, size, g_mm.grid);
}

/* Where it goes: the compass's place on a phone, else the player's. */
static void place(float w, float h, float unit)
{
	float left, bottom;

	g_mm.w = w;
	g_mm.h = h;
	g_mm.strip = (INFO_ROW + 6) * unit;
	if (gameui_compass_spot(&left, &bottom)) {
		g_mm.r = TOUCH_ACROSS * unit / 2;
		g_mm.cx = left * w + g_mm.r;
		g_mm.cy = bottom * h - g_mm.strip - g_mm.r;
		return;
	}
	g_mm.r = g_mm.size * h / 2;
	g_mm.cx = g_mm.r + (w - 2 * g_mm.r) * g_mm.x;
	g_mm.cy = g_mm.r + (h - 2 * g_mm.r - g_mm.strip) * g_mm.y;
}

static void draw(uint32_t w, uint32_t h)
{
	float unit = fmaxf((float)h / 1080, draw_points(w)), up, px;
	uint32_t file;

	if (!g_mm.live)
		return;
	place((float)w, (float)h, unit);
	draw_info(unit);
	if (g_mm.alpha <= 0)
		return;
	file = g_mm.known ? g_mm.map.file : g_mm.map.blank;
	if (g_mm.has_map && file != g_mm.file)
		load(file);
	up = g_mm.turn ? g_mm.cam : 0;
	px = g_mm.r * g_mm.zoom / RANGE;
	draw_ground(up, px);
	draw_cone(g_mm.cam - up);
	draw_dots(up, px, unit);
	arrow_head(g_mm.yaw - up, 10 * unit, argb(0x000000, 0.9f));
	arrow_head(g_mm.yaw - up, 7.5f * unit, argb(0xffe066, 1));
	draw_frame(up, unit);
}

/* --- the mouse ------------------------------------------------------------ */

static void set_place(float cx, float cy)
{
	float fw = g_mm.w - 2 * g_mm.r, fh = g_mm.h - 2 * g_mm.r - g_mm.strip;

	if (fw > 0)
		g_mm.x = clampf((cx - g_mm.r) / fw, 0, 1);
	if (fh > 0)
		g_mm.y = clampf((cy - g_mm.r) / fh, 0, 1);
}

static void wheel(float by, int shift)
{
	if (shift)
		g_mm.size = clampf(g_mm.size * by, ACROSS_MIN, ACROSS_MAX);
	else
		g_mm.zoom = clampf(g_mm.zoom * by, ZOOM_MIN, ZOOM_MAX);
	save();
}

/* Returns 1 to keep the event from the game. */
static int mouse(int msg, float x, float y, int delta, int blocked)
{
	int shift = xi_key_down(DIK_LSHIFT) || xi_key_down(DIK_RSHIFT);
	float dx = x - g_mm.cx, dy = y - g_mm.cy;
	int over = g_mm.live && g_mm.alpha > 0 && !blocked &&
		   dx * dx + dy * dy <= g_mm.r * g_mm.r;

	if (g_mm.dragging) {
		if (msg == MSG_MOVE)
			set_place(x - g_mm.grab_x, y - g_mm.grab_y);
		if (msg != MSG_LEFT_UP)
			return 1;
		g_mm.dragging = 0;
		save();
		return 1;
	}
	if (!over)
		return 0;
	if (msg == MSG_WHEEL && delta) {
		wheel(delta > 0 ? WHEEL_STEP : 1 / WHEEL_STEP, shift);
		return 1;
	}
	if (msg == MSG_LEFT_DOWN && shift) {
		g_mm.dragging = 1;
		g_mm.grab_x = dx;
		g_mm.grab_y = dy;
		return 1;
	}
	return 0;
}

static void raise_event(struct xi_event *e, int kind)
{
	(void)kind;
	if (!strcmp(e->name, "mouse") &&
	    mouse(e->msg, (float)e->x, (float)e->y, e->delta, e->blocked))
		e->blocked = 1;
}

static int listens(const char *name)
{
	return !strcmp(name, "mouse");
}

static int active(void)
{
	return g_mm.live;
}

static const struct xi_events_client EVENTS = { raise_event, listens, active };

/* --- settings ------------------------------------------------------------- */

static void set_shown(float v)
{
	g_mm.shown = v != 0;
	if (g_mm.shown)
		gameui_hide("compass");
	else
		gameui_show("compass");
}

static void set_turn(float v)
{
	g_mm.turn = v != 0;
}

static void set_dots(float v)
{
	g_mm.dots = (int)v;
}

static void set_fade(float v)
{
	g_mm.fade = v != 0;
	g_mm.moved_ns = 0;
}

static const struct config_row ROWS[] = {
	{ "HUD",
	  "Minimap",
	  "Minimap",
	  "minimap",
	  "shown",
	  2,
	  { "Off", "On" },
	  { 0, 1 },
	  1,
	  "The wheel zooms it. Shift+drag moves it, Shift+wheel sizes it.",
	  set_shown },
	{ "HUD",
	  "Minimap",
	  "Direction",
	  "minimap",
	  "turn",
	  2,
	  { "North Up", "Camera Up" },
	  { 0, 1 },
	  0,
	  "Which way the top of the minimap faces.",
	  set_turn },
	{ "HUD",
	  "Minimap",
	  "Markers",
	  "minimap",
	  "dots",
	  3,
	  { "Off", "Party", "All" },
	  { DOTS_OFF, DOTS_PARTY, DOTS_ALL },
	  DOTS_ALL,
	  "Who the minimap marks.",
	  set_dots },
	{ "HUD",
	  "Minimap",
	  "Standing Still",
	  "minimap",
	  "fade",
	  2,
	  { "Show", "Fade" },
	  { 0, 1 },
	  0,
	  "Fade: the minimap goes away until you move.",
	  set_fade },
};

static void place_defaults(void)
{
	g_mm.x = 0.01f;
	g_mm.y = 0.15f;
	g_mm.size = 0.22f;
	g_mm.zoom = 1;
	g_mm.opacity = 1;
}

/* A number setting: sets it if the line has one, then says what it is. */
static void number(const char *name, const char *arg, float *v, float lo,
		   float hi)
{
	char line[96];

	if (*arg) {
		*v = clampf((float)atof(arg), lo, hi);
		save();
	}
	snprintf(line, sizeof(line), "Minimap %s: %.2f (%.2f to %.2f)", name,
		 *v, lo, hi);
	xi_chat_write(CHAT_MODE, line);
}

static int command(const char *line, int console)
{
	char w[3][256] = { "", "", "" };
	int n = xi_cmd_words(line, w, 3);

	(void)console;
	if (n < 2) {
		set_shown(!g_mm.shown);
		config_set_float("minimap", "shown", (float)g_mm.shown);
	} else if (!strcmp(w[1], "zoom")) {
		number("zoom", w[2], &g_mm.zoom, ZOOM_MIN, ZOOM_MAX);
	} else if (!strcmp(w[1], "size")) {
		number("size", w[2], &g_mm.size, ACROSS_MIN, ACROSS_MAX);
	} else if (!strcmp(w[1], "opacity")) {
		number("opacity", w[2], &g_mm.opacity, 0.1f, 1);
	} else if (!strcmp(w[1], "reset")) {
		place_defaults();
		save();
	} else {
		xi_chat_write(CHAT_MODE, "/minimap: show or hide it");
		xi_chat_write(CHAT_MODE,
			      "/minimap zoom|size|opacity [number], reset");
	}
	return 1;
}

int mod_minimap(void)
{
	place_defaults();
	g_mm.x = clampf(config_get_float("minimap", "x", g_mm.x), 0, 1);
	g_mm.y = clampf(config_get_float("minimap", "y", g_mm.y), 0, 1);
	g_mm.size = clampf(config_get_float("minimap", "size", g_mm.size),
			   ACROSS_MIN, ACROSS_MAX);
	g_mm.zoom = clampf(config_get_float("minimap", "zoom", g_mm.zoom),
			   ZOOM_MIN, ZOOM_MAX);
	g_mm.opacity =
		clampf(config_get_float("minimap", "opacity", 1), 0.1f, 1);
	for (size_t i = 0; i < sizeof(ROWS) / sizeof(*ROWS); ++i) {
		const struct config_row *r = &ROWS[i];

		r->changed(config_get_float(r->section, r->key, r->dflt));
		config_row_add(r);
	}
	gameui_watch("compass");
	for (size_t i = 0; i < sizeof(PROMPTS) / sizeof(*PROMPTS); ++i)
		gameui_watch(PROMPTS[i]);
	life_add(LIFE_FRAME, LIFE_ORDER_NORMAL, "minimap", step);
	draw_add("minimap", DRAW_UNDER, draw);
	xi_events_add(&EVENTS);
	return xi_cmd_add("minimap", command);
}
