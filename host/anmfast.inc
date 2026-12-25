/*
 * The shape of an animated effect model (birds, butterflies, flags) between
 * its key frames, part of FFXI_FXDRAW. Included by fxdraw.c.
 *
 *   fx_anm_blend  1003f6b0, YmAnmElem's: up to five frames by their weights,
 *                 a place and a normal at a time, into a block of its own
 *
 * The sums are the game's to the bit: a float times a float is exact in a
 * double, so a fused add rounds where the x87 does.
 */
#if defined(FFXI_WRAP_FX_ANM_BLEND) && FFXI_WRAP_FX_ANM_BLEND == 0x1003f6b0u
extern GuestFn rt_wrap_fx_anm_blend;
extern const GuestFn rt_orig_fx_anm_blend;

enum {
	ANM_ALLOC = 0x10028450, /* bytes, 4: a block, 0 when memory is full */
	ANM_FREE = 0x10028510,
	ANM_FRAMES = 0x32, /* a byte, the top bit another flag */
	ANM_PLACES = 0x34,
	ANM_NORMALS = 0x36,
	ANM_DATA = 0x50, /* a frame: its places, then its packed normals */
	ANM_MOST = 5,
	ANM_STEP = 0x24, /* a point of the result: 3 floats, then 3 more */
	ANM_AT_ONCE = 16,
};

static int16_t anm_i16(uint32_t a)
{
	return (int16_t)rd16(a);
}

/* A weight a frame, together 1. None at all: the last shown is shown. */
static void anm_weights(uint32_t asked, uint32_t shown, int n, float *w)
{
	double sum = rdf32(asked);
	int most = 0;

	for (int k = 1; k < n; k++)
		sum += rdf32(asked + 4u * (uint32_t)k);
	if (sum < 0x1p-126) {
		for (int k = 1; k < n; k++)
			if (rdf32(shown + 4u * (uint32_t)most) <
			    rdf32(shown + 4u * (uint32_t)k))
				most = k;
		wrf32(asked + 4u * (uint32_t)most, 1.0f);
		sum = 1.0;
	}
	sum = 1.0 / sum;
	for (int k = 0; k < n; k++)
		w[k] = (float)(sum * rdf32(asked + 4u * (uint32_t)k));
}

/* Words in before floats out: a load behind its own store waits for it. */
static void anm_places(uint32_t from, uint32_t step, uint32_t to, int n,
		       const float *w, uint32_t count)
{
	union {
		uint32_t u[3 * ANM_AT_ONCE];
		float f[3 * ANM_AT_ONCE];
	} in, sum;

	for (uint32_t i = 0; i < count; i += ANM_AT_ONCE) {
		const uint32_t m =
			3 * (count - i < ANM_AT_ONCE ? count - i : ANM_AT_ONCE);

		memset(&sum, 0, sizeof(sum));
		for (int k = 0; k < n; k++) {
			const uint32_t a = from + (uint32_t)k * step + 12 * i;
			const double by = w[k];

			for (uint32_t j = 0; j < m; j++)
				in.u[j] = rd32(a + 4 * j);
			for (uint32_t j = 0; j < m; j++)
				sum.f[j] = (float)fma(in.f[j], by, sum.f[j]);
		}
		for (uint32_t j = 0; j < m; j += 3) {
			const uint32_t a = to + (i + j / 3) * ANM_STEP;

			wr32(a, sum.u[j]);
			wr32(a + 4, sum.u[j + 1]);
			wr32(a + 8, sum.u[j + 2]);
		}
	}
}

/* Ten bits an axis, 512 a unit. */
static void anm_normals(uint32_t from, uint32_t step, uint32_t to, int n,
			const float *w, uint32_t count)
{
	for (uint32_t i = 0; i < count; i++, to += ANM_STEP) {
		float x = 0.0f, y = 0.0f, z = 0.0f;

		for (int k = 0; k < n; k++) {
			const uint32_t v =
				rd32(from + (uint32_t)k * step + 4 * i);
			const double by = w[k] * 0x1p-9;

			x = (float)fma((int32_t)(v << 22) >> 22, by, x);
			y = (float)fma((int32_t)(v << 12) >> 22, by, y);
			z = (float)fma((int32_t)(v << 2) >> 22, by, z);
		}
		wrf32(to, x);
		wrf32(to + 4, y);
		wrf32(to + 8, z);
	}
}

static void anm_blend_into(uint32_t o, uint32_t asked, uint32_t shown, int n,
			   uint32_t to)
{
	const int32_t places = anm_i16(o + ANM_PLACES),
		      normals = anm_i16(o + ANM_NORMALS);
	const uint32_t step = 4u * (uint32_t)(places * 3 + normals),
		       from = o + ANM_DATA;
	float w[ANM_MOST];

	anm_weights(asked, shown, n, w);
	anm_places(from, step, to, n, w, (uint32_t)places);
	anm_normals(from + 12u * (uint32_t)places, step, to + 12, n, w,
		    (uint32_t)normals);
}

#if defined(XI_WII_GAME_TEST)
/* the game's block against ours, in a second one: the words that differ */
static void anm_check(uint32_t o, uint32_t asked, uint32_t shown, int n,
		      uint32_t b, uint32_t bytes)
{
	static uint32_t blocks, points, bad;
	uint32_t a[2] = { bytes, 4 }, t = guest_call(ANM_ALLOC, 2, a);

	if (!t)
		return;
	for (uint32_t i = 0; i < bytes; i += 4)
		wr32(t + i, rd32(b + i));
	anm_blend_into(o, asked, shown, n, t);
	for (uint32_t i = 0; i < bytes; i += 4)
		bad += rd32(t + i) != rd32(b + i);
	guest_call(ANM_FREE, 1, &t);
	points += bytes / ANM_STEP;
	if (blocks++ % 512 == 0 || bad)
		rt_log("[anmfast] %u blocks compared, %u points, %u different\n",
		       blocks, points, bad);
}
#endif

static void anm_blend_wrap(Guest *g)
{
	const uint32_t o = g->ecx, asked = rt_arg(g, 0), shown = rt_arg(g, 1);
	const int n = (int8_t)(rd8(o + ANM_FRAMES) << 1) >> 1;
	const int32_t places = anm_i16(o + ANM_PLACES),
		      normals = anm_i16(o + ANM_NORMALS),
		      most = places > normals ? places : normals;
	uint32_t a[2] = { (uint32_t)most * ANM_STEP, 4 }, b;

	if (n < 1 || n > ANM_MOST || places < 0 || normals < 0) {
		rt_orig_fx_anm_blend(g);
		return;
	}
#if defined(XI_WII_GAME_TEST)
	if (g_dry.on) {
		float keep[ANM_MOST];

		for (int k = 0; k < n; k++)
			keep[k] = rdf32(asked + 4u * (uint32_t)k);
		rt_orig_fx_anm_blend(g);
		b = g->eax;
		for (int k = 0; k < n; k++)
			wrf32(asked + 4u * (uint32_t)k, keep[k]);
		anm_check(o, asked, shown, n, b, a[0]);
		g->eax = b;
		return;
	}
#endif
	b = guest_call(ANM_ALLOC, 2, a);
	if (b)
		anm_blend_into(o, asked, shown, n, b);
	rt_return(g, b, 8);
}

static void anm_set(int on)
{
	RT_WRAP_IF(fx_anm_blend, on, RT_ORDER_NORMAL, anm_blend_wrap);
}
#else
static void anm_set(int on)
{
	(void)on;
}
#endif
