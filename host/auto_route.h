/*
 * Test aids for the console: a character that runs a set route by itself, and
 * the ground and walls such a route is planned from. Included by addons_none.c.
 *
 * FFXI_AUTO_ROUTE=<folder>: FFXI_AUTO_ROUTE_S seconds (10) after a zone-in the
 * character runs the route in <folder>/<zone>.txt, one "x z" a line, round and
 * round. It is steered through the keyboard, so the game moves it, and tests it
 * against the walls, as in play. tools/replay/route.c makes the files.
 *
 * FFXI_MAP_DUMP=<folder>: a while after a zone-in the zone's collision
 * triangles go to <folder>/<zone>.tri, nine little-endian floats each, and its
 * boxes that do something (a 'z' leads out of the zone) to <zone>.box, a line
 * each: the kind and the 16 numbers of the matrix to the box's own space, where
 * it reaches from -0.5 to 0.5.
 */
#pragma once
#include <math.h>

#include "frame.h"

enum {
	/* numpad 8, 6, 2 and 4 move away from the camera, right, to it, left */
	ROUTE_FORWARD = 0x48,
	ROUTE_RIGHT = 0x4D,
	ROUTE_BACK = 0x50,
	ROUTE_LEFT = 0x4B,
	/* the arrows turn the camera */
	ROUTE_CAM_LEFT = 203,
	ROUTE_CAM_RIGHT = 205,
	ROUTE_POINTS = 1024
};

static struct {
	const char *folder;
	uint32_t settle_ms, zone_in, zone;
	float (*at)[2];
	uint32_t n, next, laps;
	/* where and when the character was last seen to have moved on */
	float seen[2];
	uint32_t seen_ms, log_ms, shake_ms;
	double run;
	uint32_t stuck, skipped;
	uint8_t held[4], cam[2];
} g_route;

static void route_hold(uint8_t *held, uint8_t key, int down)
{
	if (*held == (uint8_t)down)
		return;
	*held = (uint8_t)down;
	input_inject_key(key, down);
}

/* the eight directions the keys give, from straight on, clockwise */
static void route_move(int dir)
{
	static const uint8_t key[4] = { ROUTE_FORWARD, ROUTE_RIGHT, ROUTE_BACK,
					ROUTE_LEFT };

	for (int k = 0; k < 4; ++k) {
		const int off = dir < 0 ? 4 : (dir - 2 * k + 8) % 8;

		route_hold(&g_route.held[k], key[k],
			   off == 0 || off == 1 || off == 7);
	}
}

static void route_stop(void)
{
	route_move(-1);
	route_hold(&g_route.cam[0], ROUTE_CAM_LEFT, 0);
	route_hold(&g_route.cam[1], ROUTE_CAM_RIGHT, 0);
}

static void route_load(uint32_t zone)
{
	char path[256], line[96];
	FILE *f;

	free(g_route.at);
	g_route.at = NULL;
	g_route.n = g_route.next = g_route.laps = 0;
	g_route.stuck = g_route.skipped = 0;
	g_route.run = 0.0;
	g_route.seen_ms = 0;
	g_route.zone = zone;
	snprintf(path, sizeof(path), "%s/%u.txt", g_route.folder, zone);
	f = fopen(path, "r");
	if (!f) {
		rt_log("[route] zone %u: no %s\n", zone, path);
		return;
	}
	g_route.at = malloc(ROUTE_POINTS * sizeof(*g_route.at));
	while (g_route.at && g_route.n < ROUTE_POINTS &&
	       fgets(line, sizeof(line), f)) {
		float *p = g_route.at[g_route.n];

		if (sscanf(line, "%f %f", &p[0], &p[1]) == 2)
			g_route.n++;
	}
	fclose(f);
	rt_log("[route] zone %u: %u points\n", zone, g_route.n);
}

static float route_far(const float p[3], uint32_t i)
{
	return hypotf(g_route.at[i][0] - p[0], g_route.at[i][1] - p[2]);
}

/* the point the character is nearest to when it sets out */
static uint32_t route_nearest(const float p[3])
{
	uint32_t best = 0;

	for (uint32_t i = 1; i < g_route.n; ++i)
		if (route_far(p, i) < route_far(p, best))
			best = i;
	return best;
}

/*
 * The way the camera looks along the ground. A build without the camera's
 * object (the Wii's) has the game's view matrix: its third column.
 */
static int route_look(const float cam[6], float look[2])
{
	look[0] = cam[3] - cam[0];
	look[1] = cam[5] - cam[2];
#if defined(FFXI_SCENE_MGR) && FFXI_SCENE_MGR == 0x105fd17cu
	if (look[0] == 0.0f && look[1] == 0.0f) {
		enum { SYSTEM = 0x10479df8, VIEW = 0xb50 };
		const uint32_t sys = rd32(SYSTEM);

		if (sys) {
			look[0] = rdf32(sys + VIEW + 4 * 2);
			look[1] = rdf32(sys + VIEW + 4 * 10);
		}
	}
#endif
	return look[0] != 0.0f || look[1] != 0.0f;
}

static void route_step(uint32_t now)
{
	float p[3], cam[6], look[2], want, view, off;
	int dir;

	frame_motion(p, cam);
	if ((p[0] == 0.0f && p[2] == 0.0f) || !route_look(cam, look)) {
		if (now - g_route.log_ms >= 5000) {
			g_route.log_ms = now;
			rt_log("[route] zone %u: no place (%.1f %.1f) or camera yet\n",
			       g_route.zone, p[0], p[2]);
		}
		return;
	}
	if (!g_route.seen_ms) {
		g_route.next = route_nearest(p);
		g_route.seen_ms = g_route.log_ms = now;
		g_route.seen[0] = p[0];
		g_route.seen[1] = p[2];
		rt_log("[route] zone %u from %.1f %.1f %.1f, to point %u\n",
		       g_route.zone, p[0], p[1], p[2], g_route.next);
	}
	if (route_far(p, g_route.next) < 0.8f) {
		g_route.next = (g_route.next + 1) % g_route.n;
		g_route.laps += !g_route.next;
	}
	const float gone =
		hypotf(p[0] - g_route.seen[0], p[2] - g_route.seen[1]);

	if (gone > 1.0f) {
		g_route.run += gone;
		g_route.seen[0] = p[0];
		g_route.seen[1] = p[2];
		g_route.seen_ms = now;
	} else if (now - g_route.seen_ms > 3000) {
		/* against something: aside for a second, then the next point */
		rt_log("[route] stuck at %.1f %.1f, point %u of %u\n", p[0],
		       p[2], g_route.next, g_route.n);
		g_route.seen_ms = now;
		g_route.shake_ms = now + 1000;
		if (++g_route.stuck % 3 == 0) {
			g_route.skipped++;
			g_route.next = (g_route.next + 1) % g_route.n;
		}
	}
	/* angles clockwise from +z, as seen from above */
	view = atan2f(look[0], look[1]);
	want = atan2f(g_route.at[g_route.next][0] - p[0],
		      g_route.at[g_route.next][1] - p[2]);
	off = remainderf(want - view, 2.0f * (float)M_PI);
	dir = ((int)lroundf(off / ((float)M_PI / 4.0f)) + 8) % 8;
	if ((int32_t)(g_route.shake_ms - now) > 0)
		dir = (dir + (g_route.stuck & 1 ? 2 : 6)) % 8;
	route_move(dir);
	route_hold(&g_route.cam[0], ROUTE_CAM_LEFT, off < -0.15f);
	route_hold(&g_route.cam[1], ROUTE_CAM_RIGHT, off > 0.15f);
	if (now - g_route.log_ms >= 5000) {
		g_route.log_ms = now;
		rt_log("[route] zone %u at %.1f %.1f %.1f, point %u of %u, lap %u, %.0f yalms, stuck %u, skipped %u\n",
		       g_route.zone, p[0], p[1], p[2], g_route.next, g_route.n,
		       g_route.laps, g_route.run, g_route.stuck,
		       g_route.skipped);
	}
}

static void auto_route(uint32_t zone, uint32_t zone_in_ms)
{
	static int on = -1;
	const uint32_t now = (uint32_t)(rt_monotonic_ns() / 1000000ull);

	if (on < 0) {
		const char *s = getenv("FFXI_AUTO_ROUTE_S");

		g_route.folder = getenv("FFXI_AUTO_ROUTE");
		g_route.settle_ms = (s && *s ? (uint32_t)atoi(s) : 10u) * 1000u;
		on = g_route.folder && *g_route.folder;
	}
	if (!on)
		return;
	if (!zone_in_ms || now - zone_in_ms < g_route.settle_ms) {
		route_stop();
		return;
	}
	if (g_route.zone_in != zone_in_ms) {
		g_route.zone_in = zone_in_ms;
		route_load(zone);
	}
	if (g_route.n)
		route_step(now);
}

#ifdef FFXI_SCENE_MGR
enum { MAP_SEEN = 1 << 20 };

static int map_ready(void)
{
	const uint32_t mgr = rd32(FFXI_SCENE_MGR);

	const uint32_t cells = mgr ? rd32(mgr + 0x1d8) : 0;
	const uint32_t n = cells ? rd32(mgr + 0x1c0) * rd32(mgr + 0x1c4) : 0;

	for (uint32_t c = 0; c < n; ++c)
		if (rd32(cells + 4 * c))
			return 1;
	return 0;
}

/* a mesh's triangle, its corners in the world */
static void map_tri(FILE *f, uint32_t in, uint32_t vtx, uint32_t tri)
{
	for (int v = 0; v < 9; ++v) {
		const uint32_t ix = rd16(tri + 2 * (v / 3)) &
				    (v < 3 ? 0x7fffu : 0x3fffu);
		const uint32_t p = vtx + 12 * ix, row = in + 4 * (v % 3);
		float w = rdf32(row + 0x30);
		uint32_t u;

		for (int j = 0; j < 3; ++j)
			w += rdf32(p + 4 * j) * rdf32(row + 16 * j);
		memcpy(&u, &w, 4);
		for (int j = 0; j < 4; ++j)
			fputc((int)(u >> 8 * j & 0xff), f);
	}
}

/* a mesh in its place, once: a large one is in many squares of the grid */
static uint32_t map_mesh(FILE *f, uint64_t *seen, uint32_t in, uint32_t m)
{
	const uint64_t key = (uint64_t)in << 32 | m;
	const uint32_t vtx = rd32(m), tri = rd32(m + 8);
	const int n = (int16_t)rd16(m + 0xc);
	uint32_t at = (in ^ m * 31u) >> 2;

	while (seen[at % MAP_SEEN] && seen[at % MAP_SEEN] != key)
		at++;
	if (seen[at % MAP_SEEN])
		return 0;
	seen[at % MAP_SEEN] = key;
	for (int t = 0; t < n; ++t)
		map_tri(f, in, vtx, tri + 8 * (uint32_t)t);
	return n > 0 ? (uint32_t)n : 0;
}

/* the collision grid: host/gxshadow_core.h's gs_parts walks the same */
static uint32_t map_dump(FILE *f)
{
	const uint32_t mgr = rd32(FFXI_SCENE_MGR);
	const uint32_t parts = mgr && rd32(mgr + 0x1d8) ? mgr + 0x180 : 0;
	const uint32_t cells = parts ? rd32(parts + 0x58) : 0;
	const uint32_t n = parts ? rd32(parts + 0x40) * rd32(parts + 0x44) : 0;
	uint64_t *seen = calloc(MAP_SEEN, sizeof(*seen));
	uint32_t tris = 0;

	for (uint32_t c = 0; seen && c < n; ++c)
		for (uint32_t b = rd32(cells + 4 * c); b;) {
			const uint32_t hdr = rd32(b), k = hdr & 0x7ffu;

			for (uint32_t i = 0; i < k && !(hdr & 0x2000u); ++i)
				tris += map_mesh(f, seen, rd32(b + 4 + 8 * i),
						 rd32(b + 8 + 8 * i));
			b = rd32(b + 4 + 8 * k);
		}
	free(seen);
	return tris;
}
#endif

#if defined(FFXI_SCENE_MGR) && FFXI_SCENE_MGR == 0x105fd17cu
/* KO_Rid's rectangles, as ZoneRectHitCk (0x10174040) walks them */
static void map_boxes(const char *path)
{
	enum { LIST = 0x105ecc60, KIND = 0x40, SIZE = 0xf4 };
	FILE *f = fopen(path, "w");

	if (!f)
		return;
	for (uint32_t r = rd32(LIST); r; r = rd32(r))
		for (uint32_t i = 0; i < rd32(r + 0x10); ++i) {
			const uint32_t b = rd32(r + 0xc) + SIZE * i;
			const uint8_t kind = rd8(b + KIND);

			if (kind < 33 || kind > 126)
				continue;
			fputc(kind, f);
			for (uint32_t k = 0; k < 16; ++k)
				fprintf(f, " %g", (double)rdf32(b + 4 * k));
			fputc('\n', f);
		}
	fclose(f);
}
#else
static void map_boxes(const char *path)
{
	(void)path;
}
#endif

static void auto_map_dump(uint32_t zone, uint32_t zone_in_ms)
{
#ifdef FFXI_SCENE_MGR
	static const char *folder;
	static int on = -1;
	static uint32_t done;
	const uint32_t now = (uint32_t)(rt_monotonic_ns() / 1000000ull);
	char path[256];
	FILE *f;

	if (on < 0) {
		folder = getenv("FFXI_MAP_DUMP");
		on = folder && *folder;
	}
	/* (the old zone's map may still be there at first) */
	if (!on || !zone_in_ms || done == zone_in_ms ||
	    now - zone_in_ms < 5000 || !map_ready())
		return;
	done = zone_in_ms;
	snprintf(path, sizeof(path), "%s/%u.tri", folder, zone);
	f = fopen(path, "wb");
	if (!f)
		return;
	rt_log("[route] zone %u: %u triangles to %s\n", zone, map_dump(f),
	       path);
	fclose(f);
	snprintf(path, sizeof(path), "%s/%u.box", folder, zone);
	map_boxes(path);
#else
	(void)zone;
	(void)zone_in_ms;
#endif
}
