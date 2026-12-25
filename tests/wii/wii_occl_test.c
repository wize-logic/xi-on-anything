/*
 * Characters hidden behind scenery: host/occl.c, host/occl_core.h and
 * runtime/portable/gfx/gfx_gx_occl.c against a depth buffer drawn here, on
 * the host and on big-endian PowerPC under qemu-ppc.
 *
 * The scene is a floor, walls with windows and the actors' bodies, traced a
 * pixel at a time with the game's projection. For each actor the truth is
 * which pixels of its box show.
 *
 *  - standing: one frame, random scenes. A hidden box may show no opening
 *    larger than the plan says its samples can miss. Most boxes that show
 *    nothing must be found.
 *  - walking: a stand-in for the game's OnMove and OnDraw runs the whole path
 *    with a walking, turning camera and walking actors. It counts how long a
 *    box that shows stays hidden.
 *  - rules: who is never hidden, the camera's cuts, a late GPU, bad boxes,
 *    both byte orders, the room, and the guest's registers.
 *
 * Built with host/occl.c, gfx_gx_occl.c and runtime/hookreg.c, -DOCCL_TEST
 * -DRT_GUEST_WINDOW; again with -DOCCL_W=512 -DOCCL_H=384, the size the game
 * draws its world, and -DOCCL_X=16 -DOCCL_Y=64.
 *
 * Usage: wii_occl_test [scenes] [frames] [high|low] [loud], or
 * bench read|plan|test n
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "build.h"
#include "gfx_gx_occl.h"
#include "guest.h"
#include "occl.h"
#include "runtime.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

#ifndef OCCL_W
#define OCCL_W 640
#define OCCL_H 480
#endif
#ifndef OCCL_X /* where the scene starts in its target */
#define OCCL_X 0
#define OCCL_Y 0
#endif
enum { W = OCCL_W, H = OCCL_H, WALLS = 10, ACTORS = 15 };

/* The game's projection: near 0.1, far 65535, 350 over 192 upright. */
#define M11 (350.0f / 192.0f)
#define M00 (M11 * 0.75f)
#define ZA (65535.0 / (65535.0 - 0.1))
#define ZB (-0.1 * ZA)

/* ---- what the module needs of the runtime ---- */

unsigned char *rt_guest_base;
uint32_t rt_reloc_delta;
__typeof__(rt_lock_contended) rt_lock_contended;
static int g_loud;

void rt_safepoint(void)
{
}

void rt_log(const char *fmt, ...)
{
	va_list a;

	if (!g_loud)
		return;
	va_start(a, fmt);
	vprintf(fmt, a);
	va_end(a);
}

void rt_fatal(Guest *g, uint32_t a, const char *t)
{
	(void)g;
	fprintf(stderr, "%s %08x %s\n", __func__, a, t);
	exit(2);
}

/* A clock of its own, so every run is the same: 0.1 ms a look. */
uint64_t rt_monotonic_ns(void)
{
	static uint64_t t;

	return t += 100000;
}

/* ---- numbers ---- */

static uint64_t g_rng = 0x9e3779b97f4a7c15ull;

static uint64_t rng(void)
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 7;
	g_rng ^= g_rng << 17;
	return g_rng;
}

static float rf(float lo, float hi)
{
	return lo + (hi - lo) * (float)(rng() >> 40) / 16777216.0f;
}

static long g_checks, g_fails;

static void check(int ok, const char *what)
{
	g_checks++;
	if (ok)
		return;
	if (g_fails++ < 20)
		printf("FAIL %s\n", what);
}

/* ---- the scene ---- */

struct wall {
	float x, z, ux, uz, len; /* from (x, z) along (ux, uz) */
	float y0, y1;
	float hu0, hu1, hy0, hy1; /* a window, none when hu0 >= hu1 */
};

struct body {
	float x, z, c, s; /* its place and heading */
	float a, b, y; /* half its box's sides, and its height */
	float vx, vz;
};

static struct wall g_wall[WALLS];
static struct body g_body[ACTORS];
static int g_walls, g_bodies;
static float g_eye[3], g_yaw, g_pitch;
static float g_fwd[3], g_right[3], g_up[3];

static uint32_t g_depth[H][W], g_stamp[H][W], g_now;

static void camera(void)
{
	const float cy = cosf(g_yaw), sy = sinf(g_yaw);
	const float cp = cosf(g_pitch), sp = sinf(g_pitch);

	g_fwd[0] = sy * cp;
	g_fwd[1] = sp;
	g_fwd[2] = cy * cp;
	g_right[0] = cy;
	g_right[1] = 0.0f;
	g_right[2] = -sy;
	g_up[0] = -sy * sp;
	g_up[1] = cp;
	g_up[2] = -cy * sp;
	g_now++;
}

static void ray(int px, int py, float r[3])
{
	const float x = (((float)px + 0.5f) * 2.0f / W - 1.0f) / M00;
	const float y = (1.0f - ((float)py + 0.5f) * 2.0f / H) / M11;
	int i;

	for (i = 0; i < 3; i++)
		r[i] = g_fwd[i] + x * g_right[i] + y * g_up[i];
}

/* The distance along the view at which a ray meets a wall, 0 for none. */
static float hit_wall(const struct wall *w, const float r[3])
{
	const float nx = -w->uz, nz = w->ux;
	const float dn = r[0] * nx + r[2] * nz;
	float t, u, y, x, z;

	if (fabsf(dn) < 1e-6f)
		return 0.0f;
	t = ((w->x - g_eye[0]) * nx + (w->z - g_eye[2]) * nz) / dn;
	if (t < 0.1f)
		return 0.0f;
	x = g_eye[0] + t * r[0];
	y = g_eye[1] + t * r[1];
	z = g_eye[2] + t * r[2];
	u = (x - w->x) * w->ux + (z - w->z) * w->uz;
	if (u < 0.0f || u > w->len || y < w->y0 || y > w->y1)
		return 0.0f;
	if (u > w->hu0 && u < w->hu1 && y > w->hy0 && y < w->hy1)
		return 0.0f;
	return t;
}

/* The same for an actor's box, its sides and height scaled by k. */
static float hit_body(const struct body *b, const float r[3], float k)
{
	const float ex = g_eye[0] - b->x, ez = g_eye[2] - b->z;
	const float o[3] = { ex * b->c + ez * b->s, g_eye[1],
			     ez * b->c - ex * b->s };
	const float d[3] = { r[0] * b->c + r[2] * b->s, r[1],
			     r[2] * b->c - r[0] * b->s };
	const float lo[3] = { -b->a * k, 0.0f, -b->b * k };
	const float hi[3] = { b->a * k, b->y * k, b->b * k };
	float t0 = 0.1f, t1 = 1e9f, p, q, s;
	int i;

	for (i = 0; i < 3; i++) {
		if (fabsf(d[i]) < 1e-9f) {
			if (o[i] < lo[i] || o[i] > hi[i])
				return 0.0f;
			continue;
		}
		p = (lo[i] - o[i]) / d[i];
		q = (hi[i] - o[i]) / d[i];
		if (p > q) {
			s = p;
			p = q;
			q = s;
		}
		t0 = p > t0 ? p : t0;
		t1 = q < t1 ? q : t1;
	}
	return t0 <= t1 ? t0 : 0.0f;
}

static uint32_t z24(float t)
{
	double z = ZA + ZB / t;

	z = z < 0.0 ? 0.0 : z > 1.0 ? 1.0 : z;
	return (uint32_t)(z * 16777215.0);
}

static uint32_t depth_at(int x, int y)
{
	float r[3], t, best = 0.0f;
	int i;

	if (g_stamp[y][x] == g_now)
		return g_depth[y][x];
	ray(x, y, r);
	if (r[1] < -1e-6f)
		best = -g_eye[1] / r[1];
	for (i = 0; i < g_walls; i++) {
		t = hit_wall(&g_wall[i], r);
		if (t > 0.0f && (best <= 0.0f || t < best))
			best = t;
	}
	for (i = 0; i < g_bodies; i++) {
		t = hit_body(&g_body[i], r, 0.8f);
		if (t > 0.0f && (best <= 0.0f || t < best))
			best = t;
	}
	g_stamp[y][x] = g_now;
	g_depth[y][x] = best > 0.0f ? z24(best) : 0xffffff;
	return g_depth[y][x];
}

/* ---- the GPU ---- */

static int g_low_first, g_gpu_late;
static uint32_t g_copied, g_bad_copy;
static uint8_t *g_copy_mem;
static uint32_t g_copy_bytes;

void copy_begin(void *mem, uint32_t bytes)
{
	g_copy_mem = (uint8_t *)mem;
	g_copy_bytes = bytes;
	memset(mem, 0x55, bytes);
}

static void strip_of(void *to, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	uint8_t *t = (uint8_t *)to;
	uint32_t tx, ty, i, z;

	/* What GX asks of a copy: even numbers, and whole tiles here. */
	g_bad_copy += (x | y) & 1 || (w | h) & 3 || !w || !h || x + w > W ||
		      y + h > H || (uintptr_t)to % 32;
	g_bad_copy += t < g_copy_mem ||
		      t + w * h * 2 > g_copy_mem + g_copy_bytes ||
		      g_copy_bytes > OCCL_BYTES;
	for (ty = 0; ty < h; ty += 4)
		for (tx = 0; tx < w; tx += 4)
			for (i = 0; i < 16; i++, t += 2) {
				z = depth_at((int)(x + tx + i % 4),
					     (int)(y + ty + i / 4)) >>
				    8;
				t[g_low_first] = (uint8_t)(z >> 8);
				t[!g_low_first] = (uint8_t)z;
			}
	g_copied++;
}

void copy_strip(void *to, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	strip_of(to, x - OCCL_X, y - OCCL_Y, w, h);
}

uint32_t copy_end(void)
{
	return g_copied | 1;
}

int copy_done(uint32_t fence)
{
	(void)fence;
	return !g_gpu_late;
}

/* ---- the game's sums for an actor's box (OnMove) ---- */

/* Returns 0 when no corner is in front of the camera. */
static int box_of(const struct body *b, float lo[3], float hi[3])
{
	int i, front = 0, near_ = 0, k;
	float p[3], v[3], s[3], x, z, d;

	for (k = 0; k < 3; k++) {
		lo[k] = 1e9f;
		hi[k] = -1e9f;
	}
	for (i = 0; i < 8; i++) {
		x = i & 1 ? b->a : -b->a;
		z = i & 2 ? b->b : -b->b;
		p[0] = b->x + x * b->c - z * b->s - g_eye[0];
		p[1] = (i & 4 ? b->y : 0.0f) - g_eye[1];
		p[2] = b->z + x * b->s + z * b->c - g_eye[2];
		v[0] = p[0] * g_right[0] + p[1] * g_right[1] +
		       p[2] * g_right[2];
		v[1] = p[0] * g_up[0] + p[1] * g_up[1] + p[2] * g_up[2];
		d = p[0] * g_fwd[0] + p[1] * g_fwd[1] + p[2] * g_fwd[2];
		front += d > 0.0f;
		if (d < M11) {
			d = M11;
			near_ = 1;
		}
		s[0] = (M00 * v[0] / d + 1.0f) * (W / 2);
		s[1] = (1.0f - M11 * v[1] / d) * (H / 2);
		s[2] = (float)(ZA + ZB / d);
		for (k = 0; k < 3; k++) {
			lo[k] = s[k] < lo[k] ? s[k] : lo[k];
			hi[k] = s[k] > hi[k] ? s[k] : hi[k];
		}
	}
	if (near_)
		lo[2] = 0.01f;
	return front && hi[0] > 0.0f && lo[0] < W && hi[1] > 0.0f && lo[1] < H;
}

/* ---- the truth ---- */

static uint8_t g_mask[H][W];

struct truth {
	int x0, y0, x1, y1;
	long box, seen; /* pixels of the box on the screen, and those shown */
};

static void truth_of(const struct body *b, const float lo[3], const float hi[3],
		     struct truth *t)
{
	float r[3], d;
	int x, y;

	t->x0 = lo[0] < 0.0f ? 0 : (int)lo[0];
	t->y0 = lo[1] < 0.0f ? 0 : (int)lo[1];
	t->x1 = hi[0] > W - 1 ? W : (int)hi[0] + 1;
	t->y1 = hi[1] > H - 1 ? H : (int)hi[1] + 1;
	t->box = t->seen = 0;
	for (y = t->y0; y < t->y1; y++)
		for (x = t->x0; x < t->x1; x++) {
			ray(x, y, r);
			d = hit_body(b, r, 1.0f);
			g_mask[y][x] = d > 0.0f && z24(d) <= depth_at(x, y);
			t->box += d > 0.0f;
			t->seen += g_mask[y][x];
		}
}

/* Whether a w by h opening shows the box throughout. */
static int opening(const struct truth *t, int w, int h)
{
	static uint16_t up[W];
	int x, y, run;

	memset(up, 0, sizeof(up));
	for (y = t->y0; y < t->y1; y++) {
		run = 0;
		for (x = t->x0; x < t->x1; x++) {
			up[x] = g_mask[y][x] ? (uint16_t)(up[x] + 1) : 0;
			run = up[x] >= h ? run + 1 : 0;
			if (run >= w)
				return 1;
		}
	}
	return 0;
}

/* ---- random places ---- */

static void random_walls(void)
{
	int i;
	float a, d, turn;

	g_walls = WALLS;
	for (i = 0; i < g_walls; i++) {
		struct wall *w = &g_wall[i];

		a = rf(-0.8f, 0.8f);
		d = rf(3.0f, 35.0f);
		turn = rf(-0.9f, 0.9f);
		w->len = rf(1.0f, 18.0f);
		w->ux = cosf(turn);
		w->uz = sinf(turn);
		w->x = d * sinf(a) - w->ux * w->len * 0.5f;
		w->z = d * cosf(a) - w->uz * w->len * 0.5f;
		w->y0 = rng() % 8 ? 0.0f : rf(0.2f, 1.5f);
		w->y1 = w->y0 + (rng() % 4 ? rf(3.0f, 9.0f) : rf(0.5f, 2.0f));
		w->hu0 = w->hu1 = 0.0f;
		if (rng() % 3 == 0) {
			w->hu0 = rf(0.0f, w->len);
			w->hu1 = w->hu0 + rf(0.05f, 1.5f);
			w->hy0 = rf(0.0f, 1.8f);
			w->hy1 = w->hy0 + rf(0.05f, 1.5f);
		}
	}
}

static void random_bodies(float near_, float far_)
{
	int i;

	g_bodies = ACTORS;
	for (i = 0; i < g_bodies; i++) {
		struct body *b = &g_body[i];
		const float a = rf(-0.6f, 0.6f), d = rf(near_, far_);
		const float h = rf(0.0f, 6.28f);
		const int big = rng() % 12 == 0;

		b->x = d * sinf(a);
		b->z = d * cosf(a);
		b->c = cosf(h);
		b->s = sinf(h);
		b->a = big ? rf(1.0f, 3.0f) : rf(0.3f, 0.6f);
		b->b = big ? rf(1.0f, 3.0f) : rf(0.3f, 0.6f);
		b->y = big ? rf(2.0f, 5.0f) : rf(1.0f, 2.2f);
		b->vx = b->vz = 0.0f;
	}
}

/* ---- still ---- */

static const struct occl_view k_view = { W, H, M11 * H / 2, (float)ZA,
					 (float)ZB };

static void still(long scenes)
{
	static uint8_t mem[OCCL_ACTOR_BYTES] __attribute__((aligned(32)));
	static const char *const why[OCCL_WHYS] = { "tested", "off", "cut",
						    "near", "full" };
	long behind = 0, found = 0, wrong = 0, slits = 0, most = 0, part = 0;
	long lost[OCCL_WHYS] = { 0 }, shown = 0, tiles_h = 0;
	uint32_t tiles, bytes = 0, i, n;
	int across, down, k;
	long s;

	for (s = 0; s < scenes; s++) {
		g_eye[0] = g_eye[2] = 0.0f;
		g_eye[1] = rf(1.0f, 4.0f);
		g_yaw = rf(-0.3f, 0.3f);
		g_pitch = rf(-0.35f, 0.1f);
		random_walls();
		random_bodies(2.5f, 45.0f);
		camera();
		for (k = 0; k < g_bodies; k++) {
			struct occl_box b;
			struct occl_plan p;
			struct truth t;
			enum occl_why y;
			float lo[3], hi[3];
			int hidden = 0;

			if (!box_of(&g_body[k], lo, hi))
				continue;
			truth_of(&g_body[k], lo, hi, &t);
			if (!t.box)
				continue;
			b.x0 = lo[0] / W;
			b.y0 = lo[1] / H;
			b.x1 = hi[0] / W;
			b.y1 = hi[1] / H;
			b.z = lo[2];
			b.step = 0.0f;
			b.frame = 1;
			y = occl_plan(&b, &k_view, &p);
			if (y == OCCL_OK) {
				copy_begin(mem, p.bytes);
				n = p.w / 4u * OCCL_TILE;
				for (i = 0; i < p.strips; i++)
					strip_of(mem + i * n, p.x, p.y[i], p.w,
						 4);
				tiles = 0;
				hidden = occl_hidden(&p, mem, g_low_first,
						     &tiles);
				tiles_h += hidden ? tiles : 0;
				bytes = p.bytes > bytes ? p.bytes : bytes;
			}
			if (!t.seen) {
				behind++;
				found += hidden;
				lost[y] += !hidden;
			} else {
				shown++;
			}
			if (!hidden)
				continue;
			occl_plan_gap(&p, &across, &down);
			wrong += opening(&t, across + 1, down + 1);
			slits += t.seen > 0;
			most = t.seen > most ? t.seen : most;
			t.seen = t.seen * 100 / t.box;
			part = t.seen > part ? t.seen : part;
		}
	}
	check(!wrong, "a hidden box showed through a sampled opening");
	check(found * 2 > behind, "most boxes that show nothing are found");
	check(!g_bad_copy, "a copy GX would refuse");
	printf("standing: %ld scenes; boxes that show: %ld, hidden %ld (all in openings the samples miss, at most %ld pixels and %ld%% of a box); that show nothing: %ld, found %ld (%.0f%%)\n",
	       scenes, shown, slits, most, part, behind, found,
	       100.0 * (double)found / (double)(behind ? behind : 1));
	printf("  not found:");
	for (k = 0; k < OCCL_WHYS; k++)
		printf(" %s %ld", why[k], lost[k]);
	printf("; tiles read for a hidden box %.0f, most bytes %u\n",
	       (double)tiles_h / (double)(found + slits ? found + slits : 1),
	       bytes);
}

/* ---- the game's side ---- */

enum {
	MEM = 0x11000000, /* room for the image's addresses */
	HEAP = 0x01000000,
	SCENE = HEAP, /* the camera's owner, and the camera */
	CAM = HEAP + 0x100,
	DEV = HEAP + 0x1000,
	ATEL = HEAP + 0x10000, /* an actor's entry in the actor table */
	ACTOR = HEAP + 0x100000,
	ACTOR_N = 0x1000,
	STACK = HEAP + 0xf00000,
	PLAYER = 0
};

GuestFn rt_wrap_dispobj_ondraw;
static void game_on_draw(Guest *g);
const GuestFn rt_orig_dispobj_ondraw = game_on_draw;

static uint32_t g_tick; /* the game's frame count */
static int g_drawn[ACTORS], g_probed[ACTORS], g_ran[ACTORS];

static uint32_t actor_at(int i)
{
	return ACTOR + (uint32_t)i * ACTOR_N;
}

/* host64.c's wrap of 0x1006c110, with d3d8.c's answer in it. */
static void probe_test(Guest *g)
{
	int hidden = occl_probe(g);

	g->eax = 256;
	g->esp += 40;
	if (hidden)
		g->eax = 0;
}

static uint32_t call_probe(uint32_t actor, uint32_t ret)
{
	Guest g;
	uint32_t i;

	memset(&g, 0x5a, sizeof(g));
	g.esp = STACK;
	g.ecx = actor + 0x8f0;
	wr32(STACK, 0x1006c0ea);
	for (i = 1; i < 12; i++)
		wr32(STACK + 4 * i, 0xdead0000 + i);
	wr32(STACK + 48, ret);
	probe_test(&g);
	check(g.esp == STACK + 40 && g.ecx == actor + 0x8f0 &&
		      g.edi == 0x5a5a5a5a && g.ebx == 0x5a5a5a5a,
	      "the test's registers");
	return g.eax;
}

/* XiSkeletonActor::OnDraw's gate, 0x100cc291 to 0x100cc3d5. */
static void game_on_draw(Guest *g)
{
	const uint32_t a = g->ecx;
	const int i = (int)((a - ACTOR) / ACTOR_N);

	g_ran[i]++;
	g->esp += 4;
	if (i != PLAYER &&
	    (rd8(a + 0x9f8) || (g_tick & 3) == rd32(a + 0x9f0))) {
		wr8(a + 0x9f8, 0);
		g_probed[i]++;
		wr32(a + 0x9f4, call_probe(a, 0x100cc3cd));
	}
	if (i != PLAYER && !rd32(a + 0x9f4)) {
		wr8(a + 0xb0, 1);
		wr8(a + 0xb2, rd8(a + 0xb2) | 1);
		return;
	}
	g_drawn[i] = 1;
}

static void game_start(void)
{
	int i;

	if (!rt_guest_base) {
		rt_guest_base = (unsigned char *)mmap(
			NULL, MEM + 0x1000, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
		if (rt_guest_base == (unsigned char *)MAP_FAILED)
			exit(3);
	}
	wr32(FFXI_POSE_CAMERA, SCENE);
	wr32(SCENE + 0x50, CAM);
	wr32(FFXI_SCENE_DEV, DEV);
	wr8(DEV + 0x158, 2);
	wr32(DEV + 0x98 + 48 + 8, 512); /* the game's own size of the scene */
	wr32(DEV + 0x98 + 48 + 12, 384);
	wr8(FFXI_FX_FULL, 0);
	for (i = 0; i < ACTORS; i++) {
		const uint32_t a = actor_at(i), t = ATEL + (uint32_t)i * 0x200;

		memset(GUEST_PTR(a), 0, ACTOR_N);
		wr32(FFXI_ACTOR_TABLE + 4 * (uint32_t)(i + 1), t);
		wr32(t + 0x78, 0x100 + (uint32_t)i);
		wr32(t + 0xa0, a);
		wrf32(a + 0x59c, 1.0f);
		wrf32(a + 0x664, 1.0f);
		wr32(a + 0x6a4, 0x10);
		wr32(a + 0x9f0, (uint32_t)i & 3);
		wr32(a + 0x9f4, 256);
		wr8(a + 0x9f8, 1);
	}
	wr32(FFXI_REF_PLAYER + 4, PLAYER + 1);
	wr32(FFXI_REF_PLAYER + 8, 0x100 + PLAYER);
	wr32(FFXI_REF_TARGET + 4, 0);
	wr32(FFXI_REF_TARGET + 8, 0);
}

static float word(uint32_t u)
{
	float f;

	memcpy(&f, &u, 4);
	return f;
}

static GfxScene g_scene;

/* A frame of the game: OnMove, OnDraw, the scene's end, the present. */
static void game_frame(void)
{
	const float one = 1.0f;
	uint32_t a;
	float lo[3], hi[3];
	Guest g;
	int i, k;

	camera();
	g_tick++;
	for (k = 0; k < 3; k++)
		wrf32(CAM + 0x44 + 4 * (uint32_t)k, g_eye[k]);
	memset(g_drawn, 0, sizeof(g_drawn));
	memset(g_probed, 0, sizeof(g_probed));
	memset(g_ran, 0, sizeof(g_ran));
	for (i = 0; i < g_bodies; i++) {
		a = actor_at(i);
		wr8(a + 0xb2, rd8(a + 0xb2) & 0xfe);
		if (!box_of(&g_body[i], lo, hi)) {
			wr8(a + 0xb2, 1);
			continue;
		}
		/* The game's rectangle is in its own pixels. */
		wrf32(a + 0x8f8, lo[0] * 512.0f / W);
		wrf32(a + 0x8fc, lo[1] * 384.0f / H);
		wrf32(a + 0x900, lo[2]);
		wrf32(a + 0x908, hi[0] * 512.0f / W);
		wrf32(a + 0x90c, hi[1] * 384.0f / H);
		wrf32(a + 0x910, hi[2]);
	}
	for (i = 0; i < g_bodies; i++) {
		a = actor_at(i);
		if (rd8(a + 0xb2) & 1)
			continue;
		memset(&g, 0, sizeof(g));
		g.ecx = a;
		g.esp = STACK + 0x100;
		if (rt_wrap_dispobj_ondraw)
			rt_wrap_dispobj_ondraw(&g);
		else
			game_on_draw(&g);
		check(g.esp == STACK + 0x104 && g.ecx == a,
		      "OnDraw's stack and register");
	}
	g_scene.proj[0] = M00;
	g_scene.proj[5] = M11;
	g_scene.proj[10] = (float)-ZA;
	g_scene.proj[11] = -1.0f;
	g_scene.proj[14] = (float)ZB;
	g_scene.vp[0] = OCCL_X;
	g_scene.vp[1] = OCCL_Y;
	g_scene.vp[2] = W;
	g_scene.vp[3] = H;
	memcpy(&g_scene.vp[5], &one, 4);
	gfx_occl_scene(W + OCCL_X, H + OCCL_Y, &g_scene);
	occl_frame();
}

/* ---- moving ---- */

static void moving(int mode, long frames)
{
	long shows = 0, late = 0, area = 0, nothing = 0, left = 0, undrawn = 0;
	int run[ACTORS] = { 0 }, longest = 0, f, i;
	float turn = 0.0f, walk;
	struct truth t;
	float lo[3], hi[3];
	long n;

	game_start();
	check(occl_set(mode) == mode, "the switch");
	for (n = 0; n < frames; n++) {
		f = (int)(n % 240);
		if (!f) {
			g_eye[0] = g_eye[2] = 0.0f;
			g_eye[1] = rf(1.5f, 3.5f);
			g_yaw = rf(-0.3f, 0.3f);
			g_pitch = rf(-0.25f, 0.0f);
			random_walls();
			random_bodies(6.0f, 35.0f);
			for (i = 0; i < g_bodies; i += 3) {
				g_body[i].vx = rf(-0.3f, 0.3f);
				g_body[i].vz = rf(-0.3f, 0.3f);
			}
			memset(run, 0, sizeof(run));
		}
		/*
		 * 12 frames a second: stood still, then running at 5 yalms a
		 * second, then turning a quarter turn a second as well.
		 */
		walk = f < 80 ? 0.0f : 0.4f;
		if (f % 40 == 0)
			turn = f < 160 ? 0.0f : rf(-0.13f, 0.13f);
		g_yaw += turn;
		g_eye[0] += walk * sinf(g_yaw + 0.5f);
		g_eye[2] += walk * cosf(g_yaw + 0.5f);
		for (i = 0; i < g_bodies; i++) {
			g_body[i].x += g_body[i].vx;
			g_body[i].z += g_body[i].vz;
		}
		game_frame();
		for (i = 1; i < g_bodies; i++) {
			if (!box_of(&g_body[i], lo, hi)) {
				run[i] = 0;
				continue;
			}
			truth_of(&g_body[i], lo, hi, &t);
			if (!t.box)
				continue;
			undrawn += !g_drawn[i];
			if (!t.seen) {
				nothing++;
				left += !g_drawn[i];
				run[i] = 0;
				continue;
			}
			shows++;
			/* An opening the samples may miss is not late. */
			if (g_drawn[i] || !opening(&t, 5, 13)) {
				run[i] = 0;
				continue;
			}
			late++;
			area += t.seen * 100 / t.box;
			run[i]++;
			longest = run[i] > longest ? run[i] : longest;
		}
	}
	check(longest <= 2,
	      "a box that shows stays hidden for over two frames");
	check(left * 2 > nothing, "most boxes that show nothing are left out");
	check(!g_bad_copy, "a copy GX would refuse");
	printf("walking, FFXI_OCCL=%d: %ld frames; boxes that show %ld, hidden %ld (%.2f%%, on average %ld%% of the box showing, at most %d frames in a row); that show nothing %ld, not drawn %ld (%.0f%%)\n",
	       mode, frames, shows, late,
	       100.0 * (double)late / (double)(shows ? shows : 1),
	       late ? area / late : 0, longest, nothing, left,
	       100.0 * (double)left / (double)(nothing ? nothing : 1));
	occl_set(0);
}

/* ---- rules ---- */

/* A wall across the view at 7.5 yalms, and everyone at 15. */
static void behind_a_wall(void)
{
	int i;

	game_start();
	g_eye[0] = g_eye[2] = 0.0f;
	g_eye[1] = 1.5f;
	g_yaw = g_pitch = 0.0f;
	g_walls = 1;
	memset(&g_wall[0], 0, sizeof(g_wall[0]));
	g_wall[0].x = -20.0f;
	g_wall[0].z = 7.5f;
	g_wall[0].ux = 1.0f;
	g_wall[0].len = 40.0f;
	g_wall[0].y1 = 20.0f;
	random_bodies(6.0f, 7.0f);
	for (i = 0; i < g_bodies; i++) {
		g_body[i].x = 0.9f * (float)(i - g_bodies / 2);
		g_body[i].z = 15.0f;
		g_body[i].a = g_body[i].b = 0.5f;
		g_body[i].y = 1.8f;
	}
}

static int drawn(void)
{
	int i, n = 0;

	for (i = 1; i < g_bodies; i++)
		n += g_drawn[i];
	return n;
}

static void frames_of(int n)
{
	while (n--)
		game_frame();
}

static void rules(void)
{
	const uint32_t a = actor_at(4);
	uint32_t probes;
	int i, k, n;

	behind_a_wall();
	check(occl_set(0) == 0 && occl_get() == 0, "off");
	frames_of(12);
	check(drawn() == ACTORS - 1, "off: everyone drawn");
	check(rd8(a + 0x9f8) == 0, "off: nothing written");

	behind_a_wall();
	check(occl_set(1) == 1, "on");
	frames_of(12);
	check(drawn() == 0, "everyone behind the wall is hidden");
	check(rd8(a + 0xb0) == 1 && rd8(a + 0xb2) & 1,
	      "the game's hidden path ran");
	occl_set(0);

	behind_a_wall();
	occl_set(-2);
	check(occl_get() == -2, "dry");
	frames_of(12);
	check(drawn() == ACTORS - 1, "dry: everyone drawn");
	check(occl_st.behind > 0 && occl_st.hidden > 0, "dry: still counted");
	occl_set(0);

	behind_a_wall();
	occl_set(1);
	wr32(FFXI_REF_TARGET + 4, 5);
	wr32(FFXI_REF_TARGET + 8, 0x104);
	frames_of(12);
	check(drawn() == 1 && g_drawn[4], "the target is never hidden");
	wr32(FFXI_REF_TARGET + 8, 0);
	frames_of(12);
	check(drawn() == 0, "hidden once it is no target");
	wr8(FFXI_FX_FULL, 1);
	frames_of(5);
	check(drawn() == ACTORS - 1, "an event hides nobody");
	wr8(FFXI_FX_FULL, 0);
	frames_of(12);
	check(drawn() == 0, "hidden after the event");
	wrf32(actor_at(PLAYER) + 0x664, 0.5f);
	frames_of(1);
	check(drawn() == ACTORS - 1, "a see-through player hides nobody");
	wrf32(actor_at(PLAYER) + 0x664, 1.0f);
	wr32(FFXI_REF_PLAYER + 8, 0);
	frames_of(5);
	check(drawn() == ACTORS - 1, "no player known hides nobody");
	wr32(FFXI_REF_PLAYER + 8, 0x100);
	frames_of(12);
	check(drawn() == 0, "hidden again");

	g_eye[2] = -5.0f;
	frames_of(1);
	check(drawn() == ACTORS - 1, "a cut of the camera shows everyone");
	frames_of(12);
	check(drawn() == 0, "hidden after the cut");

	g_walls = 0;
	frames_of(1);
	n = drawn();
	frames_of(1);
	check(n == 0 && drawn() == ACTORS - 1,
	      "the wall gone: all shown a frame later");
	g_walls = 1;
	frames_of(12);
	check(drawn() == 0, "the wall back");

	g_gpu_late = 1;
	frames_of(1);
	check(drawn() == 0, "a late GPU: the last answers hold a frame");
	frames_of(3);
	check(drawn() == ACTORS - 1, "a stuck GPU: everyone is drawn");
	g_gpu_late = 0;
	frames_of(12);
	check(drawn() == 0, "the GPU back");

	/* A scene with no depth copy: a viewport of part of the depths. */
	g_scene.vp[4] = 0x3f000000;
	check(word(g_scene.vp[4]) == 0.5f, "the viewport's near depth");
	frames_of(4);
	check(drawn() == ACTORS - 1, "a part viewport hides nobody");
	g_scene.vp[4] = 0;
	occl_set(0);

	/* Boxes too many for the room: those that do not fit are drawn. */
	behind_a_wall();
	for (i = 1; i < g_bodies; i++) {
		g_body[i].x *= 0.6f;
		g_body[i].y = 5.0f;
	}
	occl_set(1);
	n = 0;
	for (k = 0; k < 40; k++) {
		game_frame();
		for (i = 1; i < g_bodies; i++)
			n |= !g_drawn[i] << i;
	}
	check(gfx_occl_st.why[OCCL_FULL] > 0, "more than fits");
	check(__builtin_popcount((unsigned int)n) > 5 && drawn() > 0,
	      "as many as fit are hidden, the rest drawn");
	occl_set(0);

	/* The test's other callers get the game's answer. */
	behind_a_wall();
	occl_set(1);
	frames_of(12);
	probes = occl_st.probes;
	check(call_probe(a, 0x1004a775) == 256 && occl_st.probes == probes,
	      "an effect's test is not an actor's");
	occl_set(0);

	/* Level 2: OnDraw runs on one frame of four. */
	behind_a_wall();
	occl_set(2);
	frames_of(12);
	for (n = 0, i = 0; i < 40; i++) {
		game_frame();
		n += g_ran[4];
		check(!g_drawn[4] && rd8(a + 0xb0) == 1 && rd8(a + 0xb2) & 1,
		      "level 2: hidden either way");
	}
	check(n == 10, "level 2: OnDraw on one frame of four");
	wr32(a + 0x68, 0x1234);
	frames_of(4);
	check(g_ran[4] == 1, "level 2: effects attached keep OnDraw");
	wr32(a + 0x68, 0);
	wr32(a + 0x6a4, 0);
	frames_of(1);
	check(g_ran[4] == 1, "level 2: never posed keeps OnDraw");
	wr32(a + 0x6a4, 0x10);
	g_walls = 0;
	frames_of(2);
	check(drawn() == ACTORS - 1, "level 2: the wall gone");
	occl_set(0);
	check(rt_wrap_dispobj_ondraw == NULL, "the wrap is taken off");
}

static void bad_boxes(void)
{
	static const float v[] = { -INFINITY, -1e30f,	-1.0f, 0.0f,
				   0.3f,      0.5f,	0.9f,  1.0f,
				   1e30f,     INFINITY, NAN };
	const int n = (int)ARRAY_SIZE(v);
	struct occl_plan p;
	struct occl_box b;
	uint32_t i;
	long k, planned = 0;

	for (k = 0; k < 200000; k++) {
		b.x0 = rng() % 8 ? rf(-0.05f, 1.0f) : v[rng() % n];
		b.y0 = rng() % 8 ? rf(-0.05f, 1.0f) : v[rng() % n];
		b.x1 = rng() % 8 ? b.x0 + rf(0.0f, 0.5f) : v[rng() % n];
		b.y1 = rng() % 8 ? b.y0 + rf(0.0f, 0.5f) : v[rng() % n];
		b.z = rng() % 8 ? rf(0.97f, 1.0f) : v[rng() % n];
		b.step = rng() % 8 ? rf(0.0f, 2.0f) : v[rng() % n];
		b.frame = 0;
		if (occl_plan(&b, &k_view, &p) != OCCL_OK)
			continue;
		planned++;
		check(p.x + p.w <= W && !(p.x & 3) && !(p.w & 3) && p.w &&
			      p.strips >= 1 && p.strips <= OCCL_STRIPS &&
			      p.bytes <= OCCL_ACTOR_BYTES && p.col_step,
		      "a plan within its bounds");
		for (i = 0; i < p.strips; i++)
			check(p.y[i] + 4 <= H && !(p.y[i] & 1) &&
				      (!i || p.y[i] >= p.y[i - 1] + 4),
			      "a strip on the screen, below the last");
	}
	printf("bad boxes: 200000, %ld planned\n", planned);
}

/*
 * For qemu_icount.py: n of one piece of the work, on a box at 15 yalms behind
 * a wall. The answers go to stdout so that nothing is left out.
 */
static int bench(const char *what, long n)
{
	static uint8_t mem[OCCL_ACTOR_BYTES] __attribute__((aligned(32)));
	struct occl_box b = { 0.45f, 0.42f, 0.55f, 0.53f, 0.99333f, 0.0f, 1 };
	struct occl_plan p = { 0 };
	uint32_t i, tiles = 0, sum = 0, row;

	behind_a_wall();
	camera();
	occl_plan(&b, &k_view, &p);
	row = p.w / 4u * OCCL_TILE;
	copy_begin(mem, p.bytes);
	for (i = 0; i < p.strips; i++)
		strip_of(mem + i * row, p.x, p.y[i], p.w, 4);
	occl_set(1);
	frames_of(12);
	while (n-- > 0) {
		if (what[0] == 'r') {
			sum += (uint32_t)occl_hidden(&p, mem, g_low_first,
						     &tiles);
		} else if (what[0] == 'p') {
			b.x0 += 1e-7f;
			sum += (uint32_t)occl_plan(&b, &k_view, &p) + p.x;
		} else {
			sum += call_probe(actor_at(1 + (int)(n % 14)),
					  0x100cc3cd);
		}
	}
	printf("%s: %u, a plan of %u by %u strips, %u tiles\n", what, sum, p.w,
	       p.strips, tiles);
	return 0;
}

int main(int argc, char **argv)
{
	const long scenes = argc > 1 ? atol(argv[1]) : 2000;
	const long frames = argc > 2 ? atol(argv[2]) : 4800;

	if (argc > 3 && !strcmp(argv[1], "bench"))
		return bench(argv[2], atol(argv[3]));
	/* The byte order is found once a run, so each order is a run. */
	g_low_first = argc > 3 && !strcmp(argv[3], "low");
	g_loud = argc > 4;
	bad_boxes();
	still(scenes);
	rules();
	moving(1, frames);
	moving(2, frames);
	printf("%ld checks, %ld failed\n", g_checks, g_fails);
	return g_fails != 0;
}
