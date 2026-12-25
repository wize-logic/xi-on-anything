/*
 * Plans a running route round an area from the game's own walls and ground.
 *
 *   cc -O2 -o build/route THIS_FILE -lm
 *   build/route MAP.tri X Z LENGTH OUT.txt [PICTURE.ppm]
 *
 * MAP.tri is what FFXI_MAP_DUMP writes (host/auto_route.h), with MAP.box,
 * whose exits the route stays out of. The route starts near X, Z (auto auto:
 * in the largest stretch of streets), is a loop of LENGTH yalms at most, and
 * keeps clear of whatever the character would run into.
 *
 * OUT.txt, "x z y" a line, is read by FFXI_AUTO_ROUTE and by a scene's
 * --players-along. Its first line has the place for the scene's --at. The
 * picture shows the ground, light where it can be stood on, with the route in
 * red.
 *
 * The ground becomes a grid of half-yalm squares. A square holds every height
 * that can be stood on, so a bridge and the street below it stay apart. Up is
 * minus y, as in the game.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	LAYERS = 4, /* heights a square can hold */
	BITS = 256, /* half yalms of height with something solid */
	GOALS = 9, /* places the loop is led past */
	REACH = 300 /* yalms from the start that are looked at */
};
#define STEP 0.5f /* a square's side, and a bit's height */
#define SLOPE 0.6f /* the least upward part of a normal that can be stood on */
#define CLIMB 0.42f /* the most a step may rise */
#define KEEP 1.0f /* yalms to stay clear of an edge or a wall */

struct Square {
	float y[LAYERS];
	uint8_t n;
	uint64_t solid[BITS / 64];
};
struct Heap {
	float key;
	uint32_t node;
};

static float (*g_tri)[3][3];
static uint32_t g_ntri;
static struct Square *g_sq;
static int g_w, g_h;
static float g_x0, g_z0, g_y0;
/* a node is a square and one of its heights */
static float *g_clear;
static struct Heap *g_heap;
static uint32_t g_nheap;

static void heap_put(float key, uint32_t node)
{
	uint32_t i = g_nheap++;

	while (i && g_heap[(i - 1) / 2].key > key) {
		g_heap[i] = g_heap[(i - 1) / 2];
		i = (i - 1) / 2;
	}
	g_heap[i] = (struct Heap){ key, node };
}

static struct Heap heap_take(void)
{
	const struct Heap top = g_heap[0], last = g_heap[--g_nheap];
	uint32_t i = 0;

	for (;;) {
		uint32_t k = 2 * i + 1;

		if (k >= g_nheap)
			break;
		k += k + 1 < g_nheap && g_heap[k + 1].key < g_heap[k].key;
		if (g_heap[k].key >= last.key)
			break;
		g_heap[i] = g_heap[k];
		i = k;
	}
	g_heap[i] = last;
	return top;
}

static struct Square *square_at(float x, float z)
{
	const int i = (int)floorf((x - g_x0) / STEP);
	const int j = (int)floorf((z - g_z0) / STEP);

	return i < 0 || j < 0 || i >= g_w || j >= g_h ? NULL :
							&g_sq[j * g_w + i];
}

static void solid_set(struct Square *s, float y)
{
	const int b = (int)floorf((y - g_y0) / STEP);

	if (b >= 0 && b < BITS)
		s->solid[b / 64] |= 1ull << b % 64;
}

static void floor_add(struct Square *s, float y)
{
	for (int i = 0; i < s->n; ++i)
		if (fabsf(s->y[i] - y) < 0.3f) {
			s->y[i] = fminf(s->y[i], y);
			return;
		}
	if (s->n < LAYERS)
		s->y[s->n++] = y;
}

/* a triangle into the squares it covers */
static void place(const float t[3][3])
{
	const float ax = t[1][0] - t[0][0], ay = t[1][1] - t[0][1],
		    az = t[1][2] - t[0][2], bx = t[2][0] - t[0][0],
		    by = t[2][1] - t[0][1], bz = t[2][2] - t[0][2];
	const float nx = ay * bz - az * by, ny = az * bx - ax * bz,
		    nz = ax * by - ay * bx;
	const float len = sqrtf(nx * nx + ny * ny + nz * nz);
	const float la = sqrtf(ax * ax + ay * ay + az * az),
		    lb = sqrtf(bx * bx + by * by + bz * bz);
	const int stand = fabsf(ny) > SLOPE * len;
	const int na = (int)(la / 0.2f) + 1, nb = (int)(lb / 0.2f) + 1;

	if (len < 1e-6f)
		return;
	for (int i = 0; i <= na; ++i)
		for (int j = 0; j <= nb; ++j) {
			const float u = (float)i / (float)na,
				    v = (float)j / (float)nb;
			struct Square *s;
			float y;

			if (u + v > 1.0f)
				break;
			s = square_at(t[0][0] + u * ax + v * bx,
				      t[0][2] + u * az + v * bz);
			if (!s)
				continue;
			y = t[0][1] + u * ay + v * by;
			solid_set(s, y);
			if (stand)
				floor_add(s, y);
		}
}

/* room for a body above the height */
static int body_fits(const struct Square *s, float y)
{
	for (float up = 0.75f; up < 2.0f; up += STEP) {
		const int b = (int)floorf((y - up - g_y0) / STEP);

		if (b >= 0 && b < BITS && s->solid[b / 64] >> b % 64 & 1)
			return 0;
	}
	return 1;
}

/*
 * The squares inside a box that leads out of the area are not to be stood on:
 * the game would freeze the character there and ask for the next area.
 */
static void exits(const char *map)
{
	char path[512], line[512], kind;
	float m[16];
	FILE *f;

	snprintf(path, sizeof(path), "%.*s.box", (int)strcspn(map, "\n") - 4,
		 map);
	f = fopen(path, "r");
	while (f && fgets(line, sizeof(line), f)) {
		const char *at = line + 1;
		int n = 0, used;

		kind = line[0];
		for (; n < 16 && sscanf(at, "%f%n", &m[n], &used) == 1; ++n)
			at += used;
		if (n < 16 || (kind != 'z' && kind != 'Z'))
			continue;
		for (int c = 0; c < g_w * g_h; ++c) {
			const float x = g_x0 + STEP * ((float)(c % g_w) + 0.5f);
			const float z = g_z0 + STEP * ((float)(c / g_w) + 0.5f);
			struct Square *s = &g_sq[c];
			int keep = 0;

			for (int k = 0; k < s->n; ++k) {
				int in = 1;

				for (int a = 0; a < 3; ++a) {
					const float b =
						x * m[a] +
						(s->y[k] - 0.5f) * m[4 + a] +
						z * m[8 + a] + m[12 + a];

					in &= fabsf(b) <= 0.5f;
				}
				if (!in)
					s->y[keep++] = s->y[k];
			}
			s->n = (uint8_t)keep;
		}
	}
	if (f)
		fclose(f);
}

static uint32_t node_of(int i, int j, int k)
{
	return (uint32_t)(j * g_w + i) * LAYERS + (uint32_t)k;
}

/* the node one square over, or -1 */
static int64_t next_to(uint32_t node, int di, int dj)
{
	const int c = (int)(node / LAYERS), i = c % g_w + di, j = c / g_w + dj;
	const float y = g_sq[c].y[node % LAYERS];
	const struct Square *s;

	if (i < 0 || j < 0 || i >= g_w || j >= g_h)
		return -1;
	s = &g_sq[j * g_w + i];
	for (int k = 0; k < s->n; ++k)
		if (fabsf(s->y[k] - y) <= (di && dj ? 1.4f : 1.0f) * CLIMB)
			return node_of(i, j, k);
	return -1;
}

/* the costs of going from a node to all others; from: the way back */
static void spread(uint32_t start, float *cost, uint32_t *from)
{
	const uint32_t n = (uint32_t)(g_w * g_h) * LAYERS;

	for (uint32_t i = 0; i < n; ++i)
		cost[i] = INFINITY;
	g_nheap = 0;
	cost[start] = 0;
	from[start] = start;
	heap_put(0, start);
	while (g_nheap) {
		const struct Heap h = heap_take();

		if (h.key > cost[h.node])
			continue;
		for (int d = 0; d < 9; ++d) {
			const int di = d % 3 - 1, dj = d / 3 - 1;
			const int64_t m = d == 4 ? -1 : next_to(h.node, di, dj);
			float c;

			if (m < 0 || g_clear[m] < KEEP)
				continue;
			c = STEP * (di && dj ? 1.414f : 1.0f);
			/* the middle of a street before its edge */
			c *= 1.0f + fmaxf(0.0f, 2.5f - g_clear[m]);
			c += h.key;
			if (c >= cost[m])
				continue;
			cost[m] = c;
			from[m] = h.node;
			heap_put(c, (uint32_t)m);
		}
	}
}

/* how far each node is from the nearest edge or wall */
static void clearances(void)
{
	const uint32_t n = (uint32_t)(g_w * g_h) * LAYERS;

	g_nheap = 0;
	for (uint32_t i = 0; i < n; ++i) {
		g_clear[i] = -1.0f;
		if (i % LAYERS >= g_sq[i / LAYERS].n)
			continue;
		g_clear[i] = INFINITY;
		for (int d = 0; d < 9; ++d)
			if (d != 4 && next_to(i, d % 3 - 1, d / 3 - 1) < 0) {
				g_clear[i] = 0.0f;
				heap_put(0.0f, i);
				break;
			}
	}
	while (g_nheap) {
		const struct Heap h = heap_take();

		if (h.key > g_clear[h.node])
			continue;
		for (int d = 0; d < 9; ++d) {
			const int di = d % 3 - 1, dj = d / 3 - 1;
			const int64_t m = d == 4 ? -1 : next_to(h.node, di, dj);
			const float c =
				h.key + STEP * (di && dj ? 1.414f : 1.0f);

			if (m >= 0 && c < g_clear[m]) {
				g_clear[m] = c;
				heap_put(c, (uint32_t)m);
			}
		}
	}
}

static void place_of(uint32_t node, float p[3])
{
	const int c = (int)(node / LAYERS);

	p[0] = g_x0 + STEP * ((float)(c % g_w) + 0.5f);
	p[1] = g_sq[c].y[node % LAYERS];
	p[2] = g_z0 + STEP * ((float)(c / g_w) + 0.5f);
}

/* whether a straight run between two nodes stays clear */
static int straight(uint32_t a, uint32_t b)
{
	float p[3], q[3];
	uint32_t at = a;
	int n;

	place_of(a, p);
	place_of(b, q);
	n = (int)(hypotf(q[0] - p[0], q[2] - p[2]) / (STEP / 2)) + 1;
	for (int i = 1; i <= n; ++i) {
		const float f = (float)i / (float)n;
		const int c = (int)(square_at(p[0] + f * (q[0] - p[0]),
					      p[2] + f * (q[2] - p[2])) -
				    g_sq);
		const int di = c % g_w - (int)(at / LAYERS) % g_w,
			  dj = c / g_w - (int)(at / LAYERS) / g_w;
		int64_t m;

		if (!di && !dj)
			continue;
		if (abs(di) > 1 || abs(dj) > 1)
			return 0;
		m = next_to(at, di, dj);
		if (m < 0 || g_clear[m] < KEEP)
			return 0;
		at = (uint32_t)m;
	}
	return at == b;
}

static void picture(const char *path, const uint32_t *way, uint32_t n)
{
	uint8_t *px = calloc((size_t)(g_w * g_h), 3);
	FILE *f = fopen(path, "wb");

	if (!px || !f) {
		perror(path);
		exit(1);
	}
	for (int c = 0; c < g_w * g_h; ++c) {
		float best = -1.0f;

		for (int k = 0; k < g_sq[c].n; ++k)
			best = fmaxf(best, g_clear[c * LAYERS + k]);
		memset(px + 3 * c,
		       best < 0	       ? 0 :
		       best < KEEP     ? 70 :
		       best < INFINITY ? (int)fminf(220, 110 + 20 * best) :
					 220,
		       3);
	}
	for (uint32_t i = 0; i < n; ++i) {
		float p[3], q[3];

		place_of(way[i], p);
		place_of(way[(i + 1) % n], q);
		for (float f1 = 0; f1 <= 1.0f; f1 += 0.01f)
			for (int o = 0; o < 9; ++o) {
				const struct Square *s = square_at(
					p[0] + f1 * (q[0] - p[0]) +
						STEP * (float)(o % 3 - 1),
					p[2] + f1 * (q[2] - p[2]) +
						STEP * (float)(o / 3 - 1));

				if (s)
					memcpy(px + 3 * (s - g_sq), "\xff\0\0",
					       3);
			}
	}
	fprintf(f, "P6 %d %d 255\n", g_w, g_h);
	fwrite(px, 3, (size_t)(g_w * g_h), f);
	fclose(f);
	free(px);
}

static void read_map(const char *path, float x, float z, int any)
{
	FILE *f = fopen(path, "rb");
	float hi[3] = { -INFINITY, -INFINITY, -INFINITY };
	float lo[3] = { INFINITY, INFINITY, INFINITY };
	long bytes;

	if (!f) {
		perror(path);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	bytes = ftell(f);
	rewind(f);
	g_ntri = (uint32_t)(bytes / 36);
	g_tri = malloc((size_t)bytes + 36);
	if (!g_ntri || !g_tri || fread(g_tri, 36, g_ntri, f) != g_ntri) {
		fprintf(stderr, "%s: nothing in it\n", path);
		exit(1);
	}
	fclose(f);
	for (uint32_t t = 0; t < g_ntri; ++t)
		for (int k = 0; k < 9; ++k) {
			const float v = g_tri[t][k / 3][k % 3];

			lo[k % 3] = fminf(lo[k % 3], v);
			hi[k % 3] = fmaxf(hi[k % 3], v);
		}
	if (any) {
		x = (lo[0] + hi[0]) / 2;
		z = (lo[2] + hi[2]) / 2;
	}
	g_x0 = fmaxf(lo[0], x - REACH);
	g_z0 = fmaxf(lo[2], z - REACH);
	g_y0 = lo[1];
	g_w = (int)((fminf(hi[0], x + REACH) - g_x0) / STEP) + 1;
	g_h = (int)((fminf(hi[2], z + REACH) - g_z0) / STEP) + 1;
	if (g_w < 2 || g_h < 2) {
		fprintf(stderr, "%s: %g %g is not on it\n", path, (double)x,
			(double)z);
		exit(1);
	}
}

static int height_order(const void *a, const void *b)
{
	const float x = *(const float *)a, y = *(const float *)b;

	return (x > y) - (x < y);
}

/* the height bits are around the ground near the start, or the middle one */
static void height_base(float x, float z, int any)
{
	float best = INFINITY, y = 0.0f;

	if (any) {
		float *h = malloc(g_ntri * sizeof(*h));

		for (uint32_t t = 0; t < g_ntri; ++t)
			h[t] = g_tri[t][0][1];
		qsort(h, g_ntri, sizeof(*h), height_order);
		g_y0 = fmaxf(g_y0, h[g_ntri / 2] - STEP * BITS / 2);
		free(h);
		return;
	}
	for (uint32_t t = 0; t < g_ntri; ++t) {
		const float d = hypotf(g_tri[t][0][0] - x, g_tri[t][0][2] - z);

		if (d < best) {
			best = d;
			y = g_tri[t][0][1];
		}
	}
	g_y0 = fmaxf(g_y0, y - STEP * BITS / 2);
}

/*
 * The start when none is given: in the connected ground with the most room that
 * is still near something, so that a bare plane under the map does not count.
 */
static uint32_t start_any(uint32_t nodes)
{
	uint8_t *seen = calloc(nodes, 1);
	uint32_t best = 0, most = 0;

	for (uint32_t s = 0; s < nodes; ++s) {
		uint32_t n = 0, mid = s;

		if (seen[s] || g_clear[s] < KEEP || g_clear[s] == INFINITY)
			continue;
		g_nheap = 0;
		seen[s] = 1;
		heap_put(0, s);
		while (g_nheap) {
			const uint32_t at = g_heap[--g_nheap].node;

			n += g_clear[at] < 6.0f;
			if (g_clear[at] > g_clear[mid])
				mid = at;
			for (int d = 0; d < 9; ++d) {
				const int64_t m = d == 4 ?
							  -1 :
							  next_to(at, d % 3 - 1,
								  d / 3 - 1);

				if (m < 0 || seen[m] || g_clear[m] < KEEP)
					continue;
				seen[m] = 1;
				g_heap[g_nheap++].node = (uint32_t)m;
			}
		}
		if (n > most) {
			most = n;
			best = mid;
		}
	}
	free(seen);
	if (!most) {
		fprintf(stderr, "nowhere to stand\n");
		exit(1);
	}
	return best;
}

static uint32_t start_node(float x, float z)
{
	uint32_t best = 0;
	float far = INFINITY;

	for (uint32_t i = 0; i < (uint32_t)(g_w * g_h) * LAYERS; ++i) {
		float p[3], d;

		if (g_clear[i] < 1.5f)
			continue;
		place_of(i, p);
		d = hypotf(p[0] - x, p[2] - z);
		if (d < far) {
			far = d;
			best = i;
		}
	}
	if (far == INFINITY) {
		fprintf(stderr, "nowhere to stand\n");
		exit(1);
	}
	return best;
}

/* the shortest loop through all goals from the first */
static float *g_cost[GOALS];
static uint32_t *g_from[GOALS], g_goal[GOALS];
static float g_best, g_far[GOALS][GOALS];
static int g_order[GOALS], g_try[GOALS], g_ngoal;

static void loops(int at, unsigned int used, float len)
{
	if (len >= g_best)
		return;
	if (at == g_ngoal) {
		len += g_far[g_try[at - 1]][0];
		if (len < g_best) {
			g_best = len;
			memcpy(g_order, g_try, sizeof(g_order));
		}
		return;
	}
	for (int k = 1; k < g_ngoal; ++k)
		if (!(used >> k & 1)) {
			g_try[at] = k;
			loops(at + 1, used | 1u << k,
			      len + g_far[g_try[at - 1]][k]);
		}
}

/*
 * Goals within reach of the start, each the place furthest from the ones before
 * it, and the loop past as many of them as fit in most. Its length, 0 none.
 */
static float plan(uint32_t nodes, float reach, float most)
{
	for (g_ngoal = 0; g_ngoal < GOALS;) {
		const int k = g_ngoal++;
		uint32_t best = 0;
		float far = 0.0f;

		if (k || g_cost[0][g_goal[0]] != 0.0f)
			spread(g_goal[k], g_cost[k], g_from[k]);
		for (uint32_t i = 0; i < nodes; ++i) {
			float near = g_cost[0][i];

			if (near == INFINITY || g_clear[i] < 2.0f ||
			    near > reach)
				continue;
			for (int j = 1; j <= k; ++j)
				near = fminf(near, g_cost[j][i]);
			if (near > far) {
				far = near;
				best = i;
			}
		}
		if (g_ngoal == GOALS || far < 10.0f)
			break;
		g_goal[g_ngoal] = best;
	}
	for (int a = 0; a < g_ngoal; ++a)
		for (int b = 0; b < g_ngoal; ++b)
			g_far[a][b] = g_cost[a][g_goal[b]];
	/* the last goals are the least: left out until the loop fits */
	for (; g_ngoal > 1; --g_ngoal) {
		g_best = INFINITY;
		g_try[0] = 0;
		loops(1, 1, 0.0f);
		if (g_best <= most)
			return g_best;
	}
	return 0.0f;
}

int main(int argc, char **argv)
{
	/* the parts of the length a goal may be from the start */
	static const float parts[] = { 0.4f, 0.32f, 0.26f, 0.2f, 0.16f, 0.12f };
	uint32_t *path, *way, npath = 0, nway = 0, nodes, open = 0;
	int any;
	float x, z, most, run = 0.0f, best = 0.0f, part = 0.0f;
	FILE *f;

	if (argc < 6) {
		fprintf(stderr,
			"route MAP.tri X Z LENGTH OUT.txt [PICTURE.ppm]\n");
		return 2;
	}
	any = !strcmp(argv[2], "auto");
	x = strtof(argv[2], NULL);
	z = strtof(argv[3], NULL);
	most = strtof(argv[4], NULL);
	read_map(argv[1], x, z, any);
	height_base(x, z, any);
	nodes = (uint32_t)(g_w * g_h) * LAYERS;
	g_sq = calloc((size_t)(g_w * g_h), sizeof(*g_sq));
	g_clear = malloc(nodes * sizeof(*g_clear));
	g_heap = malloc((size_t)nodes * 8 * sizeof(*g_heap));
	for (int k = 0; k < GOALS; ++k) {
		g_cost[k] = malloc(nodes * sizeof(*g_cost[k]));
		g_from[k] = malloc(nodes * sizeof(*g_from[k]));
	}
	for (uint32_t t = 0; t < g_ntri; ++t)
		place(g_tri[t]);
	for (int c = 0; c < g_w * g_h; ++c) {
		struct Square *s = &g_sq[c];
		int n = 0;

		for (int k = 0; k < s->n; ++k)
			if (body_fits(s, s->y[k]))
				s->y[n++] = s->y[k];
		s->n = (uint8_t)n;
	}
	exits(argv[1]);
	clearances();
	g_goal[0] = any ? start_any(nodes) : start_node(x, z);
	g_cost[0][g_goal[0]] = -1.0f;
	/* more places before a longer way */
	enum { PARTS = sizeof(parts) / sizeof(*parts) };

	for (size_t i = 0; i < PARTS; ++i) {
		const float len = plan(nodes, parts[i] * most, most);
		const float worth = len > 0.0f ? (float)g_ngoal + len / most :
						 0.0f;

		if (worth > best) {
			best = worth;
			part = parts[i];
		}
	}
	if (best == 0.0f) {
		fprintf(stderr, "%s: nowhere to go\n", argv[1]);
		return 1;
	}
	(void)plan(nodes, part * most, most);
	for (uint32_t i = 0; i < nodes; ++i)
		open += g_cost[0][i] != INFINITY;
	path = malloc((size_t)nodes * sizeof(*path));
	way = malloc((size_t)nodes * sizeof(*way));
	for (int k = 0; k < g_ngoal; ++k) {
		const int a = g_order[k], b = g_order[(k + 1) % g_ngoal];
		uint32_t at = g_goal[a];

		/* (from b back to a is the way from a to b) */
		while (at != g_goal[b]) {
			path[npath++] = at;
			at = g_from[b][at];
		}
	}
	for (uint32_t i = 0; i < npath;) {
		uint32_t to = i + 1;
		float p[3], q[3];

		way[nway++] = path[i];
		place_of(path[i], p);
		for (uint32_t j = i + 2; j < npath && j < i + 60; ++j) {
			place_of(path[j], q);
			if (hypotf(q[0] - p[0], q[2] - p[2]) > 10.0f)
				break;
			if (straight(path[i], path[j]))
				to = j;
		}
		i = to;
	}
	f = fopen(argv[5], "w");
	if (!f) {
		perror(argv[5]);
		return 1;
	}
	for (uint32_t i = 0; i < nway; ++i) {
		float p[3], q[3];

		place_of(way[i], p);
		place_of(way[(i + 1) % nway], q);
		if (!i)
			fprintf(f, "# --at %.2f,%.2f,%.2f,0\n", (double)p[0],
				(double)p[1], (double)p[2]);
		run += hypotf(q[0] - p[0], q[2] - p[2]);
		fprintf(f, "%.2f %.2f %.2f\n", (double)p[0], (double)p[2],
			(double)p[1]);
	}
	fclose(f);
	printf("%s: %u triangles, %.0f square yalms to run on, %d places, %u points, %.0f yalms round\n",
	       argv[5], g_ntri, (double)((float)open * STEP * STEP), g_ngoal,
	       nway, (double)run);
	if (argc > 6)
		picture(argv[6], way, nway);
	return 0;
}
