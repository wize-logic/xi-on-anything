/*
 * What the PS2 client does before it looks at the map's triangles and this
 * client does not (FFXI_MAPFAST=2). host/mapfast.c includes this file.
 *
 *  - The PS2 refuses a cell, then a collision group, whose bounds the line
 *    misses (KO_LineCollision, CheckChips_LineByVu). Here a block, one cell's
 *    share of the map, has bounds in x and z, and so has each triangle in it.
 *  - The PS2's XiCollisionActor::OnMove keeps its last answer for a point.
 *    Here the last answers are kept by line, for every caller.
 *
 * The answers are the game's, to the bit:
 *  - The bounds hold every point the game's test can take for a hit
 *    (mc_region), so a refused triangle was no hit. The others are tested as
 *    before, in the game's order.
 *  - Every walk reads the cells, the heads and the chains again. That is
 *    where doors open and close and where a second map part comes and goes.
 *  - A door's block is never kept, so a moved door is seen. Lifts are not in
 *    the grid: the game asks LiftRectHitCk about them.
 *  - The game does not write to the map's own blocks once it has loaded them.
 *    All is dropped when it frees memory that was read for them (mc_freed).
 */

enum {
	MC_SIDE = 16, /* cells apart before two share a place */
	MC_BLOCKS = MC_SIDE * MC_SIDE,
	MC_RING = 2048, /* words */
	MC_LAST = 64,
	MC_WAYS = 4,
	MC_KEY_BLOCKS = 5, /* the most blocks a kept answer may come from */
	MC_KEY = 8 + MC_KEY_BLOCKS,
	MC_OPEN = 8, /* blocks gathered before they are tested */
	/* What a frame may measure. Past it a block is tested as at level 1. */
	MC_FRAME_BLOCKS = 24,
	MC_FRAME_WORDS = MC_RING / 4,
	MC_FAR = 0x45000000, /* 2048.0f: the bounds hold for lines within it */
	MC_HIT_WORDS = 9, /* from MP_HIT_N to MP_HIT_D */
};

/* A block's bounds. Nothing in it can be hit from outside them. */
struct mc_block {
	uint32_t block, head;
	float x0, x1, z0, z1;
	uint32_t at; /* where its triangles' bounds are in the ring */
	uint16_t words; /* how many they take: a count a pair, one a triangle */
	uint16_t shift; /* their unit is 1/16 << shift */
};

/* A line and its answer. */
struct mc_last {
	uint32_t key[MC_KEY];
	uint32_t found, area;
	float best;
	uint32_t hit[MC_HIT_WORDS], local[3], point[3];
	uint32_t spare;
};

struct mc_tables {
	struct mc_block block[MC_BLOCKS];
	uint32_t ring[MC_RING];
	struct mc_last last[MC_LAST];
	uint32_t tag[MC_LAST]; /* a hash of the key, 0 for no answer */
	uint32_t seen[MC_LAST]; /* of lines that came once */
};

/* The memory read for one map part's blocks: hi is past the last. */
struct mc_range {
	uint32_t lo, hi;
};

static struct mc_tables *g_mc;
static struct {
	uint32_t self, cells; /* the map they are of */
	struct mc_range used[2]; /* the second for MP_BK_PART */
	uint32_t end; /* words put in the ring since the start */
	uint32_t turn; /* which answer of a set goes next */
	uint32_t blocks_left, words_left; /* for this frame */
	uint32_t reused, measured, drops;
} g_mcs;

static void mc_drop(void)
{
	for (int i = 0; i < MC_BLOCKS; ++i)
		g_mc->block[i].block = 0;
	memset(g_mc->tag, 0, sizeof(g_mc->tag));
	memset(g_mc->seen, 0, sizeof(g_mc->seen));
	for (int i = 0; i < 2; ++i) {
		g_mcs.used[i].lo = ~0u;
		g_mcs.used[i].hi = 0;
	}
	g_mcs.end = 0;
	g_mcs.drops++;
}

/* Starts empty. 0 when there is no memory. */
static int mc_open_tables(void)
{
	if (!g_mc) {
		/* A block's bounds then fill one cache line. */
		char *p = calloc(1, sizeof(*g_mc) + 31);

		if (!p)
			return 0;
		g_mc = (struct mc_tables *)(((uintptr_t)p + 31) &
					    ~(uintptr_t)31);
	}
	mc_drop();
	g_mcs.self = 0;
	g_mcs.blocks_left = MC_FRAME_BLOCKS;
	g_mcs.words_left = MC_FRAME_WORDS;
	return 1;
}

static void mc_frame(void)
{
	g_mcs.blocks_left = MC_FRAME_BLOCKS;
	g_mcs.words_left = MC_FRAME_WORDS;
}

/* The game's block free, at its entry: [esp + 4] is the block's header. */
static void mc_freed(Guest *g)
{
	const uint32_t b = rd32(g->esp + 4);
	uint32_t next;

	if (!b || !rd32(b + 4) || mp_mut(8))
		return;
	next = rd32(b + 8);
	for (int i = 0; i < 2; ++i) {
		const struct mc_range *r = &g_mcs.used[i];

		/* The heap's last block has no known end. */
		if (b < r->hi && (next <= b || next > r->lo))
			mc_drop();
	}
}

/* The tables now depend on the memory at this address. */
static void mc_uses(struct mc_range *r, uint32_t at)
{
	if (at < r->lo)
		r->lo = at;
	if (at >= r->hi)
		r->hi = at + 1;
}

/* ---- bounds ---- */

/* The way back from a placement's space to the world's x and z. */
struct mc_back {
	double m[3][2], step[3];
	double slack[2]; /* how far rounding can move a hit, in the world */
};

/*
 * The game turns the line with the placement's stored inverse, so that is what
 * is undone here, not the placement's own matrix. 0 when it cannot be undone
 * closely.
 */
static int mc_back_get(struct mc_back *to, uint32_t pl)
{
	double m[4][3], cof[2][3], det = 0.0, most = 0.0;

	for (uint32_t r = 0; r < 4; ++r)
		for (uint32_t c = 0; c < 3; ++c) {
			m[r][c] = rdf32(pl + MP_PL_INVERSE + 16 * r + 4 * c);
			if (!(fabs(m[r][c]) < 65536.0))
				return 0;
		}
	for (int j = 0; j < 2; ++j) {
		const double *p = m[j ? 0 : 1], *q = m[j ? 1 : 2];

		cof[j][0] = p[1] * q[2] - p[2] * q[1];
		cof[j][1] = p[2] * q[0] - p[0] * q[2];
		cof[j][2] = p[0] * q[1] - p[1] * q[0];
	}
	for (int k = 0; k < 3; ++k)
		det += m[0][k] * cof[0][k];
	if (!(fabs(det) > 1e-9))
		return 0;
	for (int j = 0; j < 2; ++j)
		for (int k = 0; k < 3; ++k)
			to->m[k][j] = cof[j][k] / det;
	for (int r = 0; r < 3; ++r)
		for (int j = 0; j < 2; ++j) {
			double one = m[r][0] * to->m[0][j] +
				     m[r][1] * to->m[1][j] +
				     m[r][2] * to->m[2][j];

			if (!(fabs(one - (r == 2 * j)) < 1e-9))
				return 0;
		}
	/* The largest coordinate a line within MC_FAR can have here. */
	for (int k = 0; k < 3; ++k) {
		const double size = 2048.0 * (fabs(m[0][k]) + fabs(m[1][k]) +
					      fabs(m[2][k])) +
				    fabs(m[3][k]);

		to->step[k] = m[3][k];
		if (size > most)
			most = size;
	}
	for (int j = 0; j < 2; ++j)
		to->slack[j] = most * 0x1p-18 *
				       (fabs(to->m[0][j]) + fabs(to->m[1][j]) +
					fabs(to->m[2][j])) +
			       0x1p-10;
	return 1;
}

/*
 * The corners of a triangle that holds every point the game's inner test can
 * say yes to, on the plane of n through v[0]. 0 when there is no such bound.
 *
 * The test asks that each edge's cross product, times n, is not below eps. On
 * n's longest axis the three add up to the same sum everywhere: twice the
 * area times n. So a point's share of each corner is at least -out, whichever
 * way round the triangle is. q is what the products' rounding adds, which
 * grows with the point's distance and so with out itself.
 */
static int mc_region(double to[3][3], const float v[3][3], const float *n,
		     double eps)
{
	int k = fabsf(n[1]) >= fabsf(n[0]) ? 1 : 0, i, j;
	double size, sum, out, q, longest = 0.0;

	if (fabsf(n[2]) > fabsf(n[k]))
		k = 2;
	i = (k + 1) % 3;
	j = (k + 2) % 3;
	size = fabs((double)n[k]);
	if (!(size > 1e-3) || !(size < 1e3) || !(fabsf(n[i]) < 1e3f) ||
	    !(fabsf(n[j]) < 1e3f))
		return 0;
	for (int c = 0; c < 3; ++c) {
		const float *a = v[c], *b = v[(c + 1) % 3];
		const double di = (double)b[i] - a[i], dj = (double)b[j] - a[j];
		const double d = di * di + dj * dj;

		if (!(fabsf(a[0]) < 65536.0f) || !(fabsf(a[1]) < 65536.0f) ||
		    !(fabsf(a[2]) < 65536.0f))
			return 0;
		if (d > longest)
			longest = d;
	}
	sum = fabs(((double)v[1][i] - v[0][i]) * ((double)v[2][j] - v[0][j]) -
		   ((double)v[1][j] - v[0][j]) * ((double)v[2][i] - v[0][i])) *
	      size;
	if (!(sum > 1e-9))
		return 0;
	q = 0x1p-21 * longest * size / sum;
	if (!(q < 0.0625))
		return 0;
	out = (2.002 * fabs(eps) / sum + q) * (4.0 / 3.0);
	if (mp_mut(9))
		out = -0.02;
	for (int c = 0; c < 3; ++c) {
		const double mi = (double)v[0][i] + v[1][i] + v[2][i];
		const double mj = (double)v[0][j] + v[1][j] + v[2][j];

		to[c][i] = v[c][i] + out * (3.0 * v[c][i] - mi);
		to[c][j] = v[c][j] + out * (3.0 * v[c][j] - mj);
		to[c][k] = v[0][k] - (n[i] * (to[c][i] - v[0][i]) +
				      n[j] * (to[c][j] - v[0][j])) /
					     n[k];
	}
	return 1;
}

/*
 * A triangle's bounds in the world: x0, x1, z0, z1. back is NULL when they
 * cannot be known.
 */
static void mc_tri(float *to, const struct mc_back *back, uint32_t points,
		   uint32_t normals, uint32_t tri, double eps)
{
	const uint32_t at[3] = {
		points + 12u * (rd16(tri) & 0x7fffu),
		points + 12u * (rd16(tri + 2) & 0x3fffu),
		points + 12u * (rd16(tri + 4) & 0x3fffu),
	};
	const uint32_t normal = normals + 12u * (rd16(tri + 6) & 0x7fffu);
	float v[3][3], n[3];
	double c[3][3];

	to[0] = to[2] = -1e30f;
	to[1] = to[3] = 1e30f;
	for (uint32_t i = 0; i < 3; ++i) {
		n[i] = rdf32(normal + 4 * i);
		for (uint32_t k = 0; k < 3; ++k)
			v[i][k] = rdf32(at[i] + 4 * k);
	}
	if (!back || !mc_region(c, v, n, eps))
		return;
	for (int j = 0; j < 2; ++j) {
		double lo = 1e30, hi = -1e30;

		for (int i = 0; i < 3; ++i) {
			const double w =
				(c[i][0] - back->step[0]) * back->m[0][j] +
				(c[i][1] - back->step[1]) * back->m[1][j] +
				(c[i][2] - back->step[2]) * back->m[2][j];

			lo = w < lo ? w : lo;
			hi = w > hi ? w : hi;
		}
		to[2 * j] = (float)(lo - back->slack[j]);
		to[2 * j + 1] = (float)(hi + back->slack[j]);
	}
}

/* A place along the block, 0 to 127. A larger v never gives a smaller one. */
static inline MP_ALWAYS uint32_t mc_place(float v, float from, int shift)
{
	static const double unit[4] = { 16.0, 8.0, 4.0, 2.0 };
	const double at = ((double)v - from) * unit[shift];

	if (!(at > 0.0))
		return 0;
	return at < 127.0 ? (uint32_t)(int32_t)at : 127u;
}

/*
 * Bounds as four bytes of 7 bits, the upper ones counted from the other end.
 * A line's word has its upper and lower bounds changed over. The two meet when
 * no byte of the line's is below the triangle's (mc_meets).
 */
static uint32_t mc_pack(const struct mc_block *e, float x0, float x1, float z0,
			float z1)
{
	return mc_place(x0, e->x0, e->shift) << 24 |
	       (127u - mc_place(x1, e->x0, e->shift)) << 16 |
	       mc_place(z0, e->z0, e->shift) << 8 |
	       (127u - mc_place(z1, e->z0, e->shift));
}

/*
 * Goes over a block's triangles. Without words it finds the block's own bounds
 * and how many words it needs, else it writes them. 0 when they are now more
 * than they were.
 */
static int mc_measure(struct mc_block *e, uint32_t *words, double eps)
{
	struct mc_range *used = &g_mcs.used[!!(e->head & MP_BK_PART)];
	uint32_t at = e->block + 4, need = 0;
	float b[4], all[4] = { 1e30f, -1e30f, 1e30f, -1e30f };
	float wide;

	for (uint32_t n = e->head & MP_BK_PAIRS; n; --n, at += 8) {
		const uint32_t pl = rd32(at), mesh = rd32(at + 4);
		const int count = mesh ? (int16_t)rd16(mesh + MP_ME_COUNT) : 0;
		uint32_t points, normals, tris;
		struct mc_back back;
		const struct mc_back *known;

		need += 1 + (count > 0 ? (uint32_t)count : 0);
		if (words && need > e->words)
			return 0;
		if (words)
			*words++ = count > 0 ? (uint32_t)count : 0;
		if (mesh)
			mc_uses(used, mesh);
		if (count <= 0)
			continue;
		points = rd32(mesh + MP_ME_POINTS);
		normals = rd32(mesh + MP_ME_NORMALS);
		tris = rd32(mesh + MP_ME_TRIS);
		mc_uses(used, pl);
		mc_uses(used, points);
		mc_uses(used, normals);
		mc_uses(used, tris);
		known = mc_back_get(&back, pl) ? &back : NULL;
		for (int i = 0; i < count; ++i) {
			mc_tri(b, known, points, normals,
			       tris + 8u * (uint32_t)i, eps);
			if (words) {
				*words++ = mc_pack(e, b[0], b[1], b[2], b[3]);
				continue;
			}
			for (int k = 0; k < 4; k += 2) {
				all[k] = b[k] < all[k] ? b[k] : all[k];
				all[k + 1] = b[k + 1] > all[k + 1] ? b[k + 1] :
								     all[k + 1];
			}
		}
	}
	if (words)
		return 1;
	e->x0 = all[0];
	e->x1 = all[1];
	e->z0 = all[2];
	e->z1 = all[3];
	e->words = need > MC_RING ? MC_RING : (uint16_t)need;
	wide = all[1] - all[0] > all[3] - all[2] ? all[1] - all[0] :
						   all[3] - all[2];
	e->shift = wide > 32.0f ? 3 : wide > 16.0f ? 2 : wide > 8.0f ? 1 : 0;
	return 1;
}

/* 0 when this frame has measured enough. */
static MP_NOINLINE int mc_block_new(struct mc_block *e, uint32_t block,
				    uint32_t head, double eps)
{
	if (!g_mcs.blocks_left)
		return 0;
	g_mcs.blocks_left--;
	g_mcs.measured++;
	e->block = block;
	e->head = head;
	e->at = g_mcs.end - MC_RING - 1;
	mc_uses(&g_mcs.used[!!(head & MP_BK_PART)], block);
	mc_measure(e, NULL, eps);
	return 1;
}

/* A block's bounds, or NULL. */
static inline MP_ALWAYS struct mc_block *
mc_block_get(uint32_t block, uint32_t head, int32_t x, int32_t z, double eps)
{
	/* The second map part's blocks sit half the table away. */
	struct mc_block *e =
		&g_mc->block[(((uint32_t)z % MC_SIDE) * MC_SIDE +
			      (uint32_t)x % MC_SIDE) ^
			     (head & MP_BK_PART ? MC_BLOCKS / 2 : 0)];

	if ((e->block == block && e->head == head) ||
	    mc_block_new(e, block, head, eps))
		return e;
	return NULL;
}

/*
 * A block's words, or NULL when there are none and no room to make them. New
 * words overwrite the oldest, so a block's are whole while fewer than MC_RING
 * have been put in the ring since.
 */
static const uint32_t *mc_words(struct mc_block *e, double eps)
{
	const uint32_t n = e->words;
	uint32_t at = g_mcs.end;

	if (at - e->at <= MC_RING)
		return g_mc->ring + e->at % MC_RING;
	if (n > MC_FRAME_WORDS || n > g_mcs.words_left)
		return NULL;
	g_mcs.words_left -= n;
	if (at % MC_RING + n > MC_RING)
		at += MC_RING - at % MC_RING;
	e->at = at;
	g_mcs.end = at + n;
	if (!mc_measure(e, g_mc->ring + at % MC_RING, eps)) {
		e->block = 0;
		return NULL;
	}
	return g_mc->ring + at % MC_RING;
}

/* ---- the walk ---- */

struct mc_open {
	uint32_t block, head;
	struct mc_block *known; /* NULL: tested as at level 1 */
};

/* A line's bounds, in x and z. */
struct mc_line {
	float x0, x1, z0, z1;
};

static MP_NOINLINE void mc_walk_mesh(struct walk *w, uint32_t pl, uint32_t mesh,
				     int area, const uint32_t *words,
				     uint32_t line)
{
	mesh_tris(w, pl, mesh, area, words, line);
}

static void mc_walk_block(struct walk *w, const struct mc_open *o,
			  const struct mc_line *l)
{
	const uint32_t *words = NULL;
	uint32_t at = o->block + 4, line;

	/* A later block of the same cell may have taken its place. */
	if (o->known && o->known->block == o->block)
		words = mc_words(o->known, w->eps);
	if (!words) {
		walk_block(w, o->block, o->head);
		return;
	}
	line = mc_pack(o->known, l->x1, l->x0, l->z1, l->z0);
	for (uint32_t n = o->head & MP_BK_PAIRS; n; --n, at += 8) {
		const uint32_t count = *words++;
		uint32_t i = 0;

		while (i < count && !mc_meets(line, words[i]))
			++i;
		if (i < count) {
			const uint32_t pl = rd32(at), mesh = rd32(at + 4);
			const int same = rd16(mesh + MP_ME_COUNT) == count;

			if (!pair_missed(w, pl))
				mc_walk_mesh(w, pl, mesh,
					     !(o->head & MP_BK_DOOR),
					     same ? words : NULL, line);
		}
		words += count;
	}
}

static void mc_walk_blocks(struct walk *w, const struct mc_open *o,
			   unsigned int n, const struct mc_line *l)
{
	for (; n; --n, ++o)
		mc_walk_block(w, o, l);
}

/* ---- the last answers ---- */

/* What an answer hangs on, as words. Returns their number. */
static unsigned int mc_key(uint32_t *key, const struct walk *w,
			   const struct mc_open *o, unsigned int n)
{
	if (mp_mut(10))
		n = 0;
	key[0] = (uint32_t)w->kind | n << 8;
	key[1] = mp_mut(12) ? 0 : rd32(w->self + MP_SELF);
	for (int i = 0; i < 3; ++i) {
		key[2 + i] = w->a.u[i];
		key[5 + i] = mp_mut(11) ? 0 : w->b.u[i];
	}
	for (unsigned int i = 0; i < n; ++i)
		key[8 + i] = o[i].block;
	return 8 + n;
}

static void mc_last_put(struct mc_last *e, const struct walk *w)
{
	e->found = (uint32_t)w->found;
	e->best = w->best;
	e->area = rd32(w->self + MP_HIT_AREA);
	for (uint32_t i = 0; i < MC_HIT_WORDS; ++i)
		e->hit[i] = rd32(w->self + MP_HIT_N + 4 * i);
	for (uint32_t i = 0; i < 3; ++i) {
		e->local[i] = rd32(w->self + MP_HIT_LOCAL_N + 4 * i);
		e->point[i] = w->kind == MF_STATE ? 0 : rd32(w->out + 4 * i);
	}
}

/* Writes what the walk would, no more. */
static void mc_last_use(const struct mc_last *e, struct walk *w)
{
	const uint32_t self = w->self;

	w->best = e->best;
	w->found = (int)e->found;
	if (!e->found)
		return;
	wr32(self + MP_HIT_AREA, e->area);
	if (w->kind == MF_STATE) {
		wr32(self + MP_HIT_FLAGS,
		     e->hit[(MP_HIT_FLAGS - MP_HIT_N) / 4]);
		wr32(self + MP_HIT_BIT, e->hit[(MP_HIT_BIT - MP_HIT_N) / 4]);
		wr8(w->flag, 1);
		return;
	}
	for (uint32_t i = 0; i < MC_HIT_WORDS; ++i)
		wr32(self + MP_HIT_N + 4 * i, e->hit[i]);
	for (uint32_t i = 0; i < 3; ++i) {
		wr32(w->out + 4 * i, e->point[i]);
		if (w->kind == MF_FACE)
			wr32(self + MP_HIT_LOCAL_N + 4 * i, e->local[i]);
	}
}

/*
 * Tests the blocks gathered, or gives the answer they gave last time. The
 * answer hangs on the line, the area skipped and these blocks alone: the walk
 * has just refused the others. It is kept when the line comes a second time, so
 * a moving actor's lines push no other out.
 */
static MP_NOINLINE void mc_answer(struct walk *w, const struct mc_open *o,
				  unsigned int n, const struct mc_line *l)
{
	uint32_t key[MC_KEY], hash = 0;
	const unsigned int size = mc_key(key, w, o, n);
	const unsigned int turn = g_mcs.turn % MC_WAYS;
	int again = 0;
	uint32_t *tag, *seen;
	struct mc_last *e;

	for (unsigned int i = 0; i < size; ++i)
		hash = hash * 31u + key[i];
	/* The top bits are the best mixed. No tag is 0, which marks none. */
	hash = hash * 0x9e3779b1u | 1u;
	tag = g_mc->tag + (hash >> 28) * MC_WAYS;
	e = g_mc->last + (hash >> 28) * MC_WAYS;
	seen = g_mc->seen + (hash >> 28) * MC_WAYS;
	for (unsigned int i = 0; i < MC_WAYS; ++i) {
		uint32_t differ = tag[i] ^ hash;

		for (unsigned int k = 0; k < size && !differ; ++k)
			differ = e[i].key[k] ^ key[k];
		if (differ)
			continue;
		g_mcs.reused++;
		mc_last_use(e + i, w);
		return;
	}
	mc_walk_blocks(w, o, n, l);
	for (unsigned int i = 0; i < MC_WAYS; ++i)
		again |= seen[i] == hash;
	g_mcs.turn++;
	if (!again) {
		seen[turn] = hash;
		return;
	}
	memcpy(e[turn].key, key, 4 * size);
	mc_last_put(e + turn, w);
	tag[turn] = hash;
}

/* 1 when the 12 bytes at a and at b share any. */
static inline MP_ALWAYS int mc_overlap(uint32_t a, uint32_t b)
{
	return a - b + 11u < 23u;
}

/*
 * Whether this line can be walked here. The bounds are for lines near the
 * middle of the world. A line whose ends the walk may overwrite changes under
 * way, so level 1 has it.
 */
static int mc_can(const struct walk *w)
{
	uint32_t most = 0;

	for (int i = 0; i < 3; ++i) {
		const uint32_t a = w->a.u[i] & 0x7fffffffu;
		const uint32_t b = w->b.u[i] & 0x7fffffffu;

		most = a > most ? a : most;
		most = b > most ? b : most;
	}
	if (most > MC_FAR || w->p0 - w->self < MP_SIZE ||
	    w->p1 - w->self < MP_SIZE)
		return 0;
	return w->kind == MF_STATE ||
	       (!mc_overlap(w->out, w->p0) && !mc_overlap(w->out, w->p1));
}

static MP_NOINLINE void mc_walk(struct walk *w, const struct cells *c)
{
	struct mc_open open[MC_OPEN];
	const struct mc_line l = {
		w->a.f[0] < w->b.f[0] ? w->a.f[0] : w->b.f[0],
		w->a.f[0] < w->b.f[0] ? w->b.f[0] : w->a.f[0],
		w->a.f[2] < w->b.f[2] ? w->a.f[2] : w->b.f[2],
		w->a.f[2] < w->b.f[2] ? w->b.f[2] : w->a.f[2],
	};
	unsigned int n = 0;
	int keep = 1;

	/* Another map, or a count that is about to start again. */
	if (w->self != g_mcs.self || c->at != g_mcs.cells ||
	    g_mcs.end > 0xf0000000u) {
		mc_drop();
		g_mcs.self = w->self;
		g_mcs.cells = c->at;
	}
	for (int32_t z = c->z0; z <= c->z1; ++z) {
		uint32_t cell = c->at + 4u * (uint32_t)(c->nx * z + c->x0);

		for (int32_t x = c->x0; x <= c->x1; ++x, cell += 4) {
			uint32_t block = rd32(cell), head;

			for (; block; block = block_next(block, head)) {
				struct mc_block *e = NULL;

				head = rd32(block);
				if (head & MP_BK_OFF)
					continue;
				if (!(head & MP_BK_DOOR) || mp_mut(7))
					e = mc_block_get(block, head, x, z,
							 w->eps);
				if (e && (l.x1 < e->x0 || l.x0 > e->x1 ||
					  l.z1 < e->z0 || l.z0 > e->z1))
					continue;
				if (!e)
					keep = 0;
				if (n == MC_OPEN) {
					mc_walk_blocks(w, open, n, &l);
					n = 0;
					keep = 0;
				}
				open[n].block = block;
				open[n].head = head;
				open[n++].known = e;
			}
		}
	}
	if (!n)
		return;
	if (keep && n <= MC_KEY_BLOCKS)
		mc_answer(w, open, n, &l);
	else
		mc_walk_blocks(w, open, n, &l);
}
