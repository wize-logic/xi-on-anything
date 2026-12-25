/*
 * A mesh's matrix palette from the actor's bones, in single precision pairs.
 * Included by gxchars_core.c alone (FFXI_GX_CHARS_FAST bit 1).
 *
 * As on the PS2, where an actor's joints are put in the view once a frame
 * (KzObject::MakePacketParam) and each vertex blends two of them:
 * - a bone is multiplied by the draw's matrices once a pose (pose_bone);
 * - a mesh lists the bones and rest poses it uses once each, made with the
 *   mesh (struct GxcPalTerm), and each is multiplied once a half (pose_term);
 * - an entry is then a blend of two of those (pose_blend), or a copy.
 *
 * Only a bone's place in the world is a large number, so it is taken from the
 * first bone's before it is multiplied. The first bone's place in the view is
 * found in double and added after. The rest fits single precision.
 *
 * Each kernel is paired-single assembly on the Wii and fmaf elsewhere, the same
 * operations in the same order. gxc_pose_selftest compares the two.
 */
#pragma once

enum {
	POSE_BONES = 256, /* a bone's number is a byte */
	/* the first rows of g_pal_rows hold the bones, the rest the terms */
	POSE_TERMS = PAL_TERMS - POSE_BONES,
	POSE_OFF = 0x8000 /* a slot's first term: its weights do not add to 1 */
};

/* what every bone of a pose is multiplied by (the asm reads it by offset) */
struct PoseView {
	float P[12]; /* 0: the position matrix */
	float N[12]; /* 48: the normal matrix, three rows of four */
	/* 96: (k, 0) a row: the origin's place in the view, P's column added */
	float K[6];
	float O[4]; /* 120: the origin: the first bone's place */
};

int gxc_pal_fast;

static struct PoseView g_pose_view;
static struct {
	uint32_t gen, nb;
	float P[12], N[9];
	uint16_t stamp, bone[POSE_BONES];
} g_pose;

static const float POSE_SIGN[4][4] = { { 1, 1, 1, 1 },
				       { -1, 1, 1, 1 },
				       { 1, -1, 1, 1 },
				       { 1, 1, -1, 1 } };
/* the rest pose of a rigid slot: the bone's matrix as it is */
static const float POSE_ID[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };

/*
 * o: the bone's position matrix, then its normal matrix, each three rows of
 * (x, y, translation, z), the order pose_term's sums take them in. A normal
 * row's translation is never read.
 */
static void pose_bone_model(float o[24], const float M[16],
			    const struct PoseView *v)
{
	float X[3][4]; /* a column of the bone's matrix: its rows, 3 and 2 */

	for (int c = 0; c < 3; ++c) {
		X[c][0] = M[c];
		X[c][1] = M[4 + c];
		X[c][2] = M[12 + c] - v->O[c];
		X[c][3] = M[8 + c];
	}
	for (int r = 0; r < 6; ++r) {
		const float *p = r < 3 ? v->P + 4 * r : v->N + 4 * (r - 3);

		for (int k = 0; k < 4; ++k) {
			float a = X[0][k] * p[0];

			a = fmaf(X[1][k], p[1], a);
			a = fmaf(X[2][k], p[2], a);
			if (r < 3 && k >= 2)
				a += v->K[2 * r + k - 2];
			o[4 * r + k] = a;
		}
	}
}

/*
 * q: the bone (pose_bone's) times a rest pose's inverse T (three rows of four),
 * the bone's axes signed: a position matrix, then nine floats of normal matrix
 */
static void pose_term_model(float q[24], const float b[24], const float T[12],
			    const float sg[4])
{
	float t[12];

	for (int j = 0; j < 3; ++j)
		for (int k = 0; k < 4; ++k)
			t[4 * j + k] = T[4 * j + k] * sg[j];
	for (int r = 0; r < 6; ++r) {
		const float *a = b + 4 * r;
		const int cols = r < 3 ? 4 : 3;
		float *o = r < 3 ? q + 4 * r : q + 12 + 3 * (r - 3);

		for (int k = 0; k < cols; ++k) {
			float s = t[k] * a[0];

			s = fmaf(t[4 + k], a[1], s);
			s = fmaf(t[8 + k], a[3], s);
			o[k] = k == 3 ? a[2] + s : s;
		}
	}
}

#if defined(GXC_HAVE_PS)
/* two rows of a view matrix, at p and q, times the bone's columns */
#define POSE_BONE_ROWS(p, q)            \
	"psq_l 0," p "(%[v]),0,0\n\t"   \
	"psq_l 1," q "(%[v]),0,0\n\t"   \
	"ps_muls0 6,10,0\n\t"           \
	"ps_muls0 7,13,0\n\t"           \
	"psq_l 2,8+" p "(%[v]),0,0\n\t" \
	"ps_muls0 8,10,1\n\t"           \
	"ps_muls0 9,13,1\n\t"           \
	"psq_l 3,8+" q "(%[v]),0,0\n\t" \
	"ps_madds1 6,11,0,6\n\t"        \
	"ps_madds1 7,4,0,7\n\t"         \
	"ps_madds1 8,11,1,8\n\t"        \
	"ps_madds1 9,4,1,9\n\t"         \
	"ps_madds0 6,12,2,6\n\t"        \
	"ps_madds0 7,5,2,7\n\t"         \
	"ps_madds0 8,12,3,8\n\t"        \
	"ps_madds0 9,5,3,9\n\t"

static void pose_bone(float o[24], const float M[16], const struct PoseView *v)
{
	__asm__ __volatile__(
		"psq_l 0,0(%[M]),0,0\n\t"
		"psq_l 1,8(%[M]),0,0\n\t"
		"psq_l 2,16(%[M]),0,0\n\t"
		"psq_l 3,24(%[M]),0,0\n\t"
		"ps_merge00 10,0,2\n\t" /* column x: rows 0 and 1 */
		"psq_l 4,32(%[M]),0,0\n\t"
		"ps_merge11 11,0,2\n\t" /* column y */
		"psq_l 6,48(%[M]),0,0\n\t"
		"ps_merge00 12,1,3\n\t" /* column z */
		"psq_l 8,120(%[v]),0,0\n\t"
		"psq_l 7,56(%[M]),0,0\n\t"
		"ps_sub 6,6,8\n\t"
		"psq_l 9,128(%[v]),0,0\n\t"
		"psq_l 5,40(%[M]),0,0\n\t"
		"ps_sub 7,7,9\n\t"
		"ps_merge00 13,6,4\n\t" /* column x: rows 3 and 2 */
		"ps_merge11 4,6,4\n\t" /* column y */
		"ps_merge00 5,7,5\n\t" /* column z */
		POSE_BONE_ROWS(
			"0",
			"16") "psq_l 0,96(%[v]),0,0\n\t"
			      "psq_l 1,104(%[v]),0,0\n\t"
			      "ps_add 7,7,0\n\t"
			      "ps_add 9,9,1\n\t"
			      "psq_st 6,0(%[o]),0,0\n\t"
			      "psq_st 8,16(%[o]),0,0\n\t"
			      "psq_st 7,8(%[o]),0,0\n\t"
			      "psq_st 9,24(%[o]),0,0\n\t" POSE_BONE_ROWS(
				      "32",
				      "48") "psq_l 0,112(%[v]),0,0\n\t"
					    "ps_add 7,7,0\n\t"
					    "psq_st 6,32(%[o]),0,0\n\t"
					    "psq_st 8,48(%[o]),0,0\n\t"
					    "psq_st 9,56(%[o]),0,0\n\t"
					    "psq_st 7,40(%[o]),0,0\n\t" POSE_BONE_ROWS(
						    "64",
						    "80") "psq_st 6,64(%[o]),0,0\n\t"
							  "psq_st 7,72(%[o]),0,0\n\t"
							  "psq_st 8,80(%[o]),0,0\n\t"
							  "psq_st 9,88(%[o]),0,0\n\t"
		:
		: [o] "b"(o), [M] "b"(M), [v] "b"(v)
		: "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8",
		  "fr9", "fr10", "fr11", "fr12", "fr13", "memory");
}

/* two of the bone's rows, at a and c, times the signed rest pose */
#define POSE_TERM_ROWS(a, c)            \
	"psq_l 6," a "(%[b]),0,0\n\t"   \
	"psq_l 8," c "(%[b]),0,0\n\t"   \
	"ps_muls0 10,0,6\n\t"           \
	"ps_muls0 11,1,6\n\t"           \
	"psq_l 7,8+" a "(%[b]),0,0\n\t" \
	"ps_muls0 12,0,8\n\t"           \
	"ps_muls0 13,1,8\n\t"           \
	"psq_l 9,8+" c "(%[b]),0,0\n\t" \
	"ps_madds1 10,2,6,10\n\t"       \
	"ps_madds1 11,3,6,11\n\t"       \
	"ps_madds1 12,2,8,12\n\t"       \
	"ps_madds1 13,3,8,13\n\t"       \
	"ps_madds1 10,4,7,10\n\t"       \
	"ps_madds1 11,5,7,11\n\t"       \
	"ps_madds1 12,4,9,12\n\t"       \
	"ps_madds1 13,5,9,13\n\t"

static void pose_term(float q[24], const float b[24], const float T[12],
		      const float sg[4])
{
	__asm__ __volatile__(
		"psq_l 6,0(%[sg]),0,0\n\t"
		"psq_l 0,0(%[T]),0,0\n\t"
		"psq_l 1,8(%[T]),0,0\n\t"
		"psq_l 7,8(%[sg]),0,0\n\t"
		"ps_muls0 0,0,6\n\t"
		"psq_l 2,16(%[T]),0,0\n\t"
		"ps_muls0 1,1,6\n\t"
		"psq_l 3,24(%[T]),0,0\n\t"
		"ps_muls1 2,2,6\n\t"
		"psq_l 4,32(%[T]),0,0\n\t"
		"ps_muls1 3,3,6\n\t"
		"psq_l 5,40(%[T]),0,0\n\t"
		"ps_muls0 4,4,7\n\t"
		"ps_muls0 5,5,7\n\t" POSE_TERM_ROWS("0", "16")
		/* the bone's translation added to the second lane */
		"ps_sum1 11,7,11,11\n\t"
		"ps_sum1 13,9,13,13\n\t"
		"psq_st 10,0(%[q]),0,0\n\t"
		"psq_st 12,16(%[q]),0,0\n\t"
		"psq_st 11,8(%[q]),0,0\n\t"
		"psq_st 13,24(%[q]),0,0\n\t" POSE_TERM_ROWS(
			"32", "48") "ps_sum1 11,7,11,11\n\t"
				    "psq_st 10,32(%[q]),0,0\n\t"
				    "psq_st 12,48(%[q]),0,0\n\t"
				    "psq_st 13,56(%[q]),1,0\n\t"
				    "psq_st 11,40(%[q]),0,0\n\t" POSE_TERM_ROWS(
					    "64",
					    "80") "psq_st 10,60(%[q]),0,0\n\t"
						  "psq_st 11,68(%[q]),1,0\n\t"
						  "psq_st 12,72(%[q]),0,0\n\t"
						  "psq_st 13,80(%[q]),1,0\n\t"
		:
		: [q] "b"(q), [b] "b"(b), [T] "b"(T), [sg] "b"(sg)
		: "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8",
		  "fr9", "fr10", "fr11", "fr12", "fr13", "memory");
}

/* four pairs of an entry at byte i: o = w0 a + w1 b */
#define POSE_BLEND_PAIRS(i)               \
	"psq_l 1," i "(%[a]),0,0\n\t"     \
	"psq_l 2,8+" i "(%[a]),0,0\n\t"   \
	"psq_l 3,16+" i "(%[a]),0,0\n\t"  \
	"ps_muls0 1,1,0\n\t"              \
	"psq_l 4,24+" i "(%[a]),0,0\n\t"  \
	"ps_muls0 2,2,0\n\t"              \
	"psq_l 5," i "(%[b]),0,0\n\t"     \
	"ps_muls0 3,3,0\n\t"              \
	"psq_l 6,8+" i "(%[b]),0,0\n\t"   \
	"ps_muls0 4,4,0\n\t"              \
	"psq_l 7,16+" i "(%[b]),0,0\n\t"  \
	"ps_madds1 1,5,0,1\n\t"           \
	"psq_l 8,24+" i "(%[b]),0,0\n\t"  \
	"ps_madds1 2,6,0,2\n\t"           \
	"ps_madds1 3,7,0,3\n\t"           \
	"psq_st 1," i "(%[o]),0,0\n\t"    \
	"ps_madds1 4,8,0,4\n\t"           \
	"psq_st 2,8+" i "(%[o]),0,0\n\t"  \
	"psq_st 3,16+" i "(%[o]),0,0\n\t" \
	"psq_st 4,24+" i "(%[o]),0,0\n\t"

static inline void pose_blend(float *o, const float *a, const float *b,
			      const float *w)
{
	__asm__ __volatile__("psq_l 0,0(%[w]),0,0\n\t" POSE_BLEND_PAIRS("0")
				     POSE_BLEND_PAIRS("32")
					     POSE_BLEND_PAIRS("64")
			     :
			     : [o] "b"(o), [a] "b"(a), [b] "b"(b), [w] "b"(w)
			     : "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6",
			       "fr7", "fr8", "memory");
}

static inline void pose_copy(float *o, const float *a)
{
	__asm__ __volatile__("psq_l 0,0(%[a]),0,0\n\t"
			     "psq_l 1,8(%[a]),0,0\n\t"
			     "psq_l 2,16(%[a]),0,0\n\t"
			     "psq_l 3,24(%[a]),0,0\n\t"
			     "psq_st 0,0(%[o]),0,0\n\t"
			     "psq_st 1,8(%[o]),0,0\n\t"
			     "psq_st 2,16(%[o]),0,0\n\t"
			     "psq_st 3,24(%[o]),0,0\n\t"
			     "psq_l 4,32(%[a]),0,0\n\t"
			     "psq_l 5,40(%[a]),0,0\n\t"
			     "psq_l 6,48(%[a]),0,0\n\t"
			     "psq_l 7,56(%[a]),0,0\n\t"
			     "psq_st 4,32(%[o]),0,0\n\t"
			     "psq_st 5,40(%[o]),0,0\n\t"
			     "psq_st 6,48(%[o]),0,0\n\t"
			     "psq_st 7,56(%[o]),0,0\n\t"
			     "psq_l 8,64(%[a]),0,0\n\t"
			     "psq_l 9,72(%[a]),0,0\n\t"
			     "psq_l 10,80(%[a]),0,0\n\t"
			     "psq_st 8,64(%[o]),0,0\n\t"
			     "psq_st 9,72(%[o]),0,0\n\t"
			     "psq_st 10,80(%[o]),0,0\n\t"
			     :
			     : [o] "b"(o), [a] "b"(a)
			     : "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6",
			       "fr7", "fr8", "fr9", "fr10", "memory");
}
#else
static void pose_bone(float o[24], const float M[16], const struct PoseView *v)
{
	pose_bone_model(o, M, v);
}
static void pose_term(float q[24], const float b[24], const float T[12],
		      const float sg[4])
{
	pose_term_model(q, b, T, sg);
}
static inline void pose_blend(float *o, const float *a, const float *b,
			      const float *w)
{
	gxc_pal_blend_model(o, a, b, w[0], w[1]);
}
static inline void pose_copy(float *o, const float *a)
{
	memcpy(o, a, 22 * sizeof(float));
}
#endif

/*
 * the paired kernels against their models on random numbers, bit for bit (the
 * Wii's; elsewhere 1): 1 ok
 */
int gxc_pose_selftest(void)
{
#if defined(GXC_HAVE_PS)
	static float in[96], o1[24], o2[24];
	static struct PoseView v;
	uint32_t r = 0x1f123bb5u;

	for (int k = 0; k < 256; ++k) {
		for (int i = 0; i < 96; ++i) {
			r ^= r << 13;
			r ^= r >> 17;
			r ^= r << 5;
			in[i] = (float)(int32_t)(r & 0xffffu) / 4096.0f - 8.0f;
		}
		memcpy(&v, in, sizeof(v));
		memset(o1, 0, sizeof(o1));
		memset(o2, 0, sizeof(o2));
		pose_bone(o1, in + 40, &v);
		pose_bone_model(o2, in + 40, &v);
		if (memcmp(o1, o2, sizeof(o1)))
			return 0;
		memset(o1, 0, sizeof(o1));
		memset(o2, 0, sizeof(o2));
		pose_term(o1, in, in + 24, POSE_SIGN[k & 3]);
		pose_term_model(o2, in, in + 24, POSE_SIGN[k & 3]);
		if (memcmp(o1, o2, sizeof(o1)))
			return 0;
		pose_blend(o1, in, in + 24, in + 48);
		gxc_pal_blend_model(o2, in, in + 24, in[48], in[49]);
		if (memcmp(o1, o2, sizeof(o1)))
			return 0;
	}
#endif
	return 1;
}

/* a half's term, found or added: its number, or -1 past the room for them */
static int pose_term_of(struct GxcPal *p, int half, uint32_t bone,
			uint32_t rest, uint32_t axis)
{
	const struct GxcPalTerm t = { (uint8_t)bone, (uint8_t)rest,
				      (uint8_t)axis, 0 };
	struct GxcPalTerm *list = p->term + (half ? p->nterm[0] : 0);
	uint32_t n = p->nterm[half];

	for (uint32_t i = 0; i < n; ++i)
		if (!memcmp(&list[i], &t, sizeof(t)))
			return (int)i;
	if (n >= POSE_TERMS)
		return -1;
	list[n] = t;
	return (int)p->nterm[half]++;
}

/*
 * the mesh's terms and each slot's two in each half; 1 made, 0 not (no memory,
 * or more terms than there is room for: the mesh keeps the other way)
 */
static int pose_terms_make(struct GxcPal *p)
{
	const uint32_t halves = p->mirror ? 2 : 1;
	const size_t slots = p->nslots;

	/* (a mesh of no triangles has no slots) */
	if (!slots || (p->rest && !p->rest->t))
		return 0;
	/* a slot adds two terms at most in each half */
	p->term = (struct GxcPalTerm *)malloc(slots * halves * 2 *
					      sizeof(*p->term));
	p->sref = (uint16_t (*)[2])malloc(slots * halves * sizeof(*p->sref));
	if (!p->term || !p->sref)
		goto fail;
	for (uint32_t h = 0; h < halves; ++h)
		for (uint32_t s = 0; s < p->nslots; ++s) {
			const struct GxcPalSlot *sl = &p->slot[s];
			const uint32_t rigid = sl->env ? 0 : GXC_PAL_TERM_RIGID;
			int a = pose_term_of(p, (int)h, h ? sl->am : sl->a,
					     sl->env ? sl->a : 0,
					     (h ? sl->axa : 0) | rigid);
			int b = sl->env ? pose_term_of(p, (int)h,
						       h ? sl->bm : sl->b,
						       sl->b, h ? sl->axb : 0) :
					  a;

			if (a < 0 || b < 0)
				goto fail;
			if (sl->env && (double)sl->wa + (double)sl->wb != 1.0)
				a |= POSE_OFF;
			p->sref[h * p->nslots + s][0] = (uint16_t)a;
			p->sref[h * p->nslots + s][1] = (uint16_t)b;
		}
	/* given back: the room the list did not use */
	{
		const size_t n = (size_t)p->nterm[0] + p->nterm[1];
		void *t = realloc(p->term, n * sizeof(*p->term));

		if (t)
			p->term = (struct GxcPalTerm *)t;
		p->bytes += (uint32_t)(n * sizeof(*p->term) +
				       slots * halves * sizeof(*p->sref));
	}
	return 1;
fail:
	free(p->term);
	free(p->sref);
	p->term = NULL;
	p->sref = NULL;
	p->nterm[0] = p->nterm[1] = 0;
	return 0;
}

/* the pose and the view the bones' rows are for; the rows kept when the same */
static int pose_begin(const float *pm, uint32_t nb, const float P[12],
		      const float N[9], uint32_t gen)
{
	if (gen && gen == g_pose.gen && nb == g_pose.nb &&
	    !memcmp(P, g_pose.P, sizeof(g_pose.P)) &&
	    !memcmp(N, g_pose.N, sizeof(g_pose.N)))
		return 1;
	/* the other way's kept terms are written over */
	g_pal_ctx.gen = 0;
	g_pose.gen = gen;
	g_pose.nb = nb;
	memcpy(g_pose.P, P, sizeof(g_pose.P));
	memcpy(g_pose.N, N, sizeof(g_pose.N));
	if (++g_pose.stamp == 0) {
		memset(g_pose.bone, 0, sizeof(g_pose.bone));
		g_pose.stamp = 1;
	}
	struct PoseView *v = &g_pose_view;

	memcpy(v->P, P, sizeof(v->P));
	for (int r = 0; r < 3; ++r) {
		const float *p = P + 4 * r;

		memcpy(v->N + 4 * r, N + 3 * r, 3 * sizeof(float));
		v->N[4 * r + 3] = 0.0f;
		v->O[r] = pm[12 + r];
		v->K[2 * r] =
			(float)((double)p[0] * pm[12] + (double)p[1] * pm[13] +
				(double)p[2] * pm[14] + (double)p[3]);
		v->K[2 * r + 1] = 0.0f;
	}
	v->O[3] = 0.0f;
	return 0;
}

static const float *pose_rest(const struct GxcPal *p,
			      const struct GxcPalTerm *t)
{
	if ((t->axis & GXC_PAL_TERM_RIGID) || !p->rest || t->rest >= p->rest->n)
		return POSE_ID;
	return p->rest->t + 12 * t->rest;
}

/* term t of the pose begun, in row i of the terms */
static void pose_term_at(const struct GxcPal *p, const struct GxcPalTerm *t,
			 const float *pm, uint32_t nb, uint32_t i)
{
	const uint32_t b = t->bone < nb ? t->bone : 0;

	if (g_pose.bone[b] != g_pose.stamp) {
		g_pose.bone[b] = g_pose.stamp;
		pose_bone(g_pal_rows[b], pm + 16 * b, &g_pose_view);
	}
	pose_term(g_pal_rows[POSE_BONES + i], g_pal_rows[b], pose_rest(p, t),
		  POSE_SIGN[t->axis & 3u]);
}

/* slot s of a half from its terms' rows */
static void pose_slot(const struct GxcPal *p, int h, uint32_t s,
		      const float P[12], float *o)
{
	const struct GxcPalSlot *sl = &p->slot[s];
	const uint16_t *ref = p->sref[(h ? p->nslots : 0) + s];
	const float (*q)[24] = (const float (*)[24])g_pal_rows + POSE_BONES;
	const float *a = q[ref[0] & (POSE_OFF - 1)];

	if (!sl->env) {
		pose_copy(o, a);
		return;
	}
	pose_blend(o, a, q[ref[1]], &sl->wa);
	if (ref[0] & POSE_OFF) {
		/* P's translation once, whatever the weights add to */
		const double c = (double)sl->wa + (double)sl->wb - 1.0;

		for (int r = 0; r < 3; ++r)
			o[4 * r + 3] = (float)((double)o[4 * r + 3] -
					       c * (double)P[4 * r + 3]);
	}
}

static void pose_compose(const struct GxcPal *p, const float *pm, uint32_t nb,
			 const float P[12], const float N[9], int half,
			 float *out, uint32_t gen, const float *first)
{
	const int h = half && p->mirror;
	const struct GxcPalTerm *t = p->term + (h ? p->nterm[0] : 0);
	const int zero = !((uintptr_t)out & 31u);

	g_pal_compose_kept += (uint64_t)pose_begin(pm, nb, P, N, gen);
	++g_pal_compose_n;
	g_pal_entries += p->nslots;
	g_pal_terms_made += p->nterm[h];
	for (uint32_t i = 0; i < p->nterm[h]; ++i)
		pose_term_at(p, &t[i], pm, nb, i);
	for (uint32_t s = 0; s < p->nslots; ++s) {
		float *o = out + 24 * (size_t)s;

		if (zero) {
			gxc_zero_line(o);
			gxc_zero_line(o + 8);
			gxc_zero_line(o + 16);
		}
		pose_slot(p, h, s, P, o);
		if (!zero)
			o[21] = o[22] = o[23] = 0.0f;
	}
	if (!h)
		return;
	/*
	 * A slot on the mirror's seam has the first half's place, bit for bit.
	 * Asked for without that half, its terms are made for it here.
	 */
	if (!first)
		for (uint32_t i = 0; i < p->nterm[0]; ++i)
			pose_term_at(p, &p->term[i], pm, nb, i);
	for (uint32_t s = 0; s < p->nslots; ++s) {
		float e[24];

		if (!p->slot[s].inv)
			continue;
		if (!first)
			pose_slot(p, 0, s, P, e);
		memcpy(out + 24 * (size_t)s, first ? first + 24 * (size_t)s : e,
		       48);
	}
}
