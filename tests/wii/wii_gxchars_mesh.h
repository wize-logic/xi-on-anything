/*
 * FFXI_GX_CHARS_FAST bit 8 in host/gxchars.c, included by wii_gxchars_test.c:
 * random meshes walked and given in one call. Every group, the device after it
 * and the guest's memory must be the same, wherever the call stops.
 */
#pragma once

struct MeshRec {
	void **list;
	uint32_t seg, nops, idx, top, draws, verts, half;
	struct Sim st;
};
enum { MESH_RECS = 64 };
static struct MeshRec g_mrec[2][MESH_RECS];
static uint32_t g_mrecs[2];
static int g_mway; /* the list recorded into */
static int g_mesh_how; /* d3d8_chars_mesh_begin's answer */
static uint32_t g_mesh_room; /* the groups the call may draw */
static uint32_t g_mesh_took, g_mesh_calls;
static int g_mesh_fault; /* a wrong write left in the device */
static uint32_t g_mesh_ends, g_mesh_wrong;
static uint32_t g_mrand;
static int g_mesh_bench; /* the groups only counted */

static uint32_t mrand(uint32_t n)
{
	g_mrand ^= g_mrand << 13;
	g_mrand ^= g_mrand >> 17;
	g_mrand ^= g_mrand << 5;
	return (g_mrand >> 7) % n;
}

static struct MeshRec *mesh_rec(void)
{
	struct MeshRec *r = &g_mrec[g_mway][g_mrecs[g_mway] % MESH_RECS];

	g_mrecs[g_mway]++;
	memset(r, 0, sizeof(*r));
	r->st = g_sim;
	/* (a reflection's matrix is not in a group's name) */
	memset(r->st.xf17, 0, sizeof(r->st.xf17));
	return r;
}

static int mesh_walked(const struct GfxNative *gr, uint32_t draws,
		       uint32_t verts)
{
	if (g_mesh_bench)
		return 1;

	struct MeshRec *r = mesh_rec();

	r->list = gr->list;
	r->seg = gr->pal_seg;
	r->nops = gr->nops;
	r->draws = draws;
	r->verts = verts;
	r->half = gr->half != NULL;
	for (uint32_t i = 0; i < gr->nops; ++i) {
		r->idx += gr->ops[i].count;
		r->top = gr->ops[i].hi > r->top ? gr->ops[i].hi : r->top;
	}
	return 1;
}

int d3d8_chars_mesh_begin(void)
{
	return g_mesh_on ? g_mesh_how : 0;
}

void d3d8_chars_mesh_end(const char *what)
{
	++g_mesh_ends;
	g_mesh_wrong += what != NULL;
}

uint32_t d3d8_chars_mesh(const struct GfxNative *x,
			 const struct D3d8MeshGroup *g, uint32_t n)
{
	static const uint8_t type[] = { 1, 3, 4, 6, 24, 11 };
	const uint32_t halves = x->half ? 2 : 1;
	uint32_t k = 0;

	if (g_mesh_bench)
		return n;
	++g_mesh_calls;
	for (; k < n && g_mesh_room; ++k, --g_mesh_room) {
		const struct D3d8MeshGroup *m = &g[k];

		g_sim.tex[0] = m->tex[0];
		if (!m->keep)
			g_sim.tex[1] = m->tex[1];
		if (g_mesh_fault)
			g_sim.rs[99] = 1;
		if (g_mesh_how == 2)
			continue;
		struct MeshRec *r = mesh_rec();

		r->list = m->list;
		r->seg = m->seg;
		r->nops = m->nops;
		r->idx = m->idx;
		r->top = m->top;
		r->draws = m->nops * halves;
		r->verts = m->idx * halves;
		r->half = x->half != NULL;
		r->st.rs[60] = m->tfactor;
		r->st.tss[0][2] = r->st.tss[0][5] = m->textured ? 2 : 0;
		for (size_t i = 0; i < ARRAY_SIZE(type); ++i)
			r->st.tss[1][type[i]] =
				d3d8_mesh_stage(m->shine, type[i]);
	}
	g_mesh_took += k;
	return k;
}

/* a mesh of random records in b_guest's room; flat: environment maps too */
static void mesh_stream(int flat)
{
	static const char *const name[] = { "tex_a", "tex_b", "nothing" };
	static const float factor[] = { 1.0f, 1.0f, 0.75f };
	uint32_t p = STREAM, left = LIST_INDICES / 3;

	for (uint32_t k = 2 + mrand(12); k; --k) {
		const uint32_t what = mrand(8);

		if (what < 2) {
			p = s_tex(p, name[mrand(3)]);
		} else if (what < 4) {
			const uint32_t map = mrand(6);

			p = s_mat(p, 0x80000000u | mrand(0xffffff), mrand(8),
				  factor[mrand(3)],
				  (uint16_t)(flat && map == 0), 90.0f,
				  map == 1 ? 0.5f : 0.0f, (uint16_t)!mrand(4));
		} else {
			const uint32_t n = mrand(4) * 9;

			if (n > left)
				continue;
			left -= n;
			p = s_draw(p, 0x54, n);
			if (!mrand(4))
				p = s_draw(p, 0x43, 1 + mrand(3));
		}
	}
	if (!left && mrand(2))
		p = s_draw(p, 0x5453, STRIP_INDICES - 2);
	wr16(p, 0xffff);
}

/* what the game may change between two draws of the mesh */
static void mesh_change(void)
{
	const uint32_t l = FFXI_SCENE_ACTOR_LIGHTS + 0x68 * mrand(2);

	switch (mrand(10)) {
	case 0:
		wr32(FFXI_SCENE_TINT, 0x80000000u | mrand(0xffffff));
		break;
	case 1:
		wr8(MODEL + 0xa8 + mrand(9), (uint8_t)mrand(2));
		break;
	case 2:
		wr32(TEXOBJ_A + 0x40, mrand(2) ? TEX_IF_A : TEX_IF_B);
		break;
	case 3:
		wrf32(l + 4, 0.1f * (float)mrand(9));
		break;
	case 4:
		wr8(DEV + 0x921, (uint8_t)mrand(2));
		break;
	case 5:
		wr8(FFXI_SCENE_ACTOR_AMBIENT + mrand(3), (uint8_t)mrand(255));
		break;
	case 6:
		wr8(VBUF + 0x69, (uint8_t)mrand(2));
		break;
	case 7:
		wr32(FFXI_CHARS_B_REFLECT_TEX, mrand(3) ? TEXOBJ_R : 0);
		break;
	case 8: /* (another mesh's left behind) */
		g_sim.tex[1] = 0x700 + mrand(3);
		g_sim.tss[1][11] = mrand(2) ? 0x30001 : 0;
		break;
	default:
		break;
	}
}

static uint8_t g_mesh_mem[2][MEM];

static int mesh_draw_from(const uint8_t *mem, const struct Sim *sim, int way)
{
	Guest g;

	memcpy(rt_guest_base, mem, MEM);
	g_sim = *sim;
	g_mway = way;
	g_mrecs[way] = 0;
	memset(&g, 0, sizeof(g));
	g.esp = STACK;
	g.ecx = MESHOBJ;
	g_model_on = 1;
	g_model_res = RES;
	wr8(FFXI_SCENE_SKIN_FORCE, 1);
	wr8(MODEL + 0xb8, 0);
	const int r = gxchars_mesh_draw(&g, RES, MODEL, PAL, NB);

	g_model_on = 0;
	return r == 1;
}

/* one draw walked, then given in calls that stop anywhere; 0 not the same */
static int mesh_both(int pal, char *what, size_t n)
{
	static uint8_t mem[MEM];
	const struct Sim sim = g_sim;
	struct Sim end;

	memcpy(mem, rt_guest_base, MEM);
	g_mesh_how = 0;
	if (!mesh_draw_from(mem, &sim, 0))
		return snprintf(what, n, "not walked"), 0;
	end = g_sim;
	memcpy(g_mesh_mem[0], rt_guest_base, MEM);
	const uint32_t groups = g_mrecs[0];

	for (uint32_t room = 0; room <= groups; ++room) {
		g_mesh_how = 1;
		g_mesh_room = room;
		if (!mesh_draw_from(mem, &sim, 1))
			return snprintf(what, n, "not given"), 0;
		if (g_mrecs[1] != groups)
			return snprintf(what, n, "%u groups of %u",
					(unsigned int)g_mrecs[1],
					(unsigned int)groups),
			       0;
		for (uint32_t k = 0; k < groups; ++k) {
			const struct MeshRec *a = &g_mrec[0][k];
			const struct MeshRec *b = &g_mrec[1][k];

			if (d3d8_state_diff(&a->st, &b->st, what, n))
				return 0;
			if (memcmp(a, b, sizeof(*a)))
				return snprintf(what, n, "group %u's draws",
						(unsigned int)k),
				       0;
		}
		if (d3d8_state_diff(&end, &g_sim, what, n))
			return 0;
		if (memcmp(g_mesh_mem[0], rt_guest_base, MEM))
			return snprintf(what, n, "the guest's memory"), 0;
	}
	(void)pal;
	/* the dry check: the walk's draws, no difference found */
	g_mesh_how = 2;
	g_mesh_room = ~0u;
	g_mesh_wrong = 0;
	if (!mesh_draw_from(mem, &sim, 1) || g_mrecs[1] != groups ||
	    g_mesh_wrong || memcmp(&end, &g_sim, sizeof(end)))
		return snprintf(what, n, "the dry check"), 0;
	return 1;
}

static void test_mesh_run(int pal)
{
	uint32_t seeds = 0, whole = 0, bad = 0, total = 0;
	char what[160] = "";
	const uint8_t envcfg = g_envcfg;

	setenv("FFXI_GX_CHARS", "2", 1);
	setenv("FFXI_GX_CHARS_FAST", "15", 1);
	setenv("FFXI_GX_PALSKIN", pal ? "1" : "0", 1);
	setenv("FFXI_GX_PALSKIN_CUBE", "1", 1);
	unsetenv("FFXI_GX_CHARS_SIL");
	g_envcfg = 1;
	gxchars_setup(1);
	g_mesh_on = 1;
	for (uint32_t seed = 1; seed <= 400 && bad < 3; ++seed) {
		g_mrand = seed * 0x9e3779b9u | 1;
		b_guest();
		if (pal)
			pk_pre();
		mesh_stream(!pal || seed % 4 == 0);
		next_frame();
		/* (its textures looked up by the first) */
		g_mesh_how = 0;
		memcpy(g_mesh_mem[1], rt_guest_base, MEM);
		(void)mesh_draw_from(g_mesh_mem[1], &g_sim, 0);
		for (int k = 0; k < 6; ++k) {
			g_mesh_took = 0;
			if (!mesh_both(pal, what, sizeof(what))) {
				printf("gxchars mesh run: seed %u draw %d: %s\n",
				       (unsigned int)seed, k, what);
				++bad;
				break;
			}
			whole += g_mesh_took > 0 && g_mesh_how == 2;
			total += g_mrecs[0];
			mesh_change();
		}
		++seeds;
	}
	printf("gxchars mesh run%s: %u meshes, %u groups, given in %u draws, %u wrong\n",
	       pal ? " (palette)" : "", (unsigned int)seeds,
	       (unsigned int)total, (unsigned int)whole, (unsigned int)bad);
	check(!bad && whole > 800 && total > 2000,
	      "mesh run: every group, the device and the guest as the walk's");
	/* a wrong write left by the call: the dry check says so */
	b_guest();
	if (pal)
		pk_pre();
	memcpy(g_mesh_mem[1], rt_guest_base, MEM);
	g_envcfg = 0;
	g_mrand = 77;
	mesh_stream(0);
	memcpy(g_mesh_mem[1], rt_guest_base, MEM);
	g_mesh_how = 0;
	(void)mesh_draw_from(g_mesh_mem[1], &g_sim, 0);
	memcpy(g_mesh_mem[1], rt_guest_base, MEM);
	g_mesh_how = 2;
	g_mesh_room = ~0u;
	g_mesh_fault = 1;
	g_mesh_wrong = g_mesh_ends = 0;
	(void)mesh_draw_from(g_mesh_mem[1], &g_sim, 0);
	g_mesh_fault = 0;
	check(g_mesh_ends == 1 && g_mesh_wrong == 1,
	      "mesh run: a state left wrong found by the dry check");
	g_mesh_on = 0;
	g_envcfg = envcfg;
	unsetenv("FFXI_GX_CHARS_FAST");
	unsetenv("FFXI_GX_PALSKIN_CUBE");
	unsetenv("FFXI_GX_PALSKIN");
	gxchars_setup(1);
}

/*
 * For third_party/xiwl/tools/qemu_icount.py: GXCHARS_BENCH=<n>[m], n draws of a
 * mesh of three textured groups on the palette, the device stood in for: the
 * walk's own work under bits 1, 2 and 4, or (m) bit 8's.
 */
static int mesh_bench(const char *arg)
{
	const int n = atoi(arg);
	Guest g;
	uint32_t p = STREAM;

	pk_rest_mesh();
	setenv("FFXI_GX_CHARS", "2", 1);
	setenv("FFXI_GX_CHARS_FAST", strchr(arg, 'm') ? "15" : "7", 1);
	setenv("FFXI_GX_PALSKIN", "1", 1);
	gxchars_setup(1);
	b_guest();
	pk_pre();
	for (int k = 0; k < 3; ++k) {
		p = s_mat(p, 0x80604020u + (uint32_t)k, 1, 1.0f, 0, 0, 0, 0);
		p = s_tex(p, k & 1 ? "tex_a" : "tex_b");
		for (int i = 0; i < 4; ++i)
			p = s_draw(p, 0x54, 9);
	}
	wr16(p, 0xffff);
	g_mesh_on = g_mesh_bench = 1;
	g_mesh_how = 1;
	for (int k = 0; k < n + 4; ++k) {
		memset(&g, 0, sizeof(g));
		g.esp = STACK;
		g.ecx = MESHOBJ;
		if (gxchars_mesh_draw(&g, RES, MODEL, PAL, NB) != 1)
			return 1;
	}
	return 0;
}
