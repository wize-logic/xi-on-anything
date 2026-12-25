/*
 * Stand-ins for the console in a be-game build (tools/build_wii.py be-game):
 * the pager's side of a freed heap block, GX's character cache and the
 * switches host/modern.c has only on the Wii.
 *
 * A freed block's whole pages are zeroed at once with FFXI_WII_DISCARD=1 (the
 * default), as the pager's next touch would find them. The same block of a
 * console run is only zero once its frame is gone, so this is the harsher.
 *
 * FFXI_WII_FAULTMAP=1 has the host give the heaps' ranges every 2 s. Here
 * that walks all five and reports a broken chain as a [heapcheck] line.
 *
 * FFXI_GAME_CHECK=1 runs the game's own resource searches beside whatever
 * stands in for them (resfast.inc has no dry mode) and compares the answers.
 * With the walk above it also asks for each heap's largest free block. The
 * [gamecheck] lines count both.
 *
 * A crash prints its stack: addr2line -f -e <program> names the functions.
 */
#include "game_parts.h"

#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "addons/d3d_ffi.h"
#include "build.h"
#include "d3d8.h"
#include "gthread.h"
#include "gwin.h"
#include "guest.h"
#include "page_discard.h"
#include "runtime.h"

int gxchars_on(void)
{
	return 0;
}

void gxchars_freed(uint32_t lo, uint32_t hi)
{
	(void)lo;
	(void)hi;
}

void gxchars_shapes_arm(int on)
{
	(void)on;
}

void gxchars_shapes_draw(void)
{
}

void gxchars_shapes_stats(uint32_t out[4])
{
	memset(out, 0, 4 * sizeof(out[0]));
}

int xi_ps2_limits(void)
{
	const char *e = getenv("FFXI_PS2");

	return !e || strcmp(e, "0");
}

int xi_chars_cap_mode(void)
{
#if defined(FFXI_HOOK_CHARS_CAP) && defined(FFXI_CHARS_DRAWN)
	const char *e = getenv("FFXI_WII_CHARCAP");
	int mode = e && *e ? atoi(e) : xi_ps2_limits();

	return mode < 0 || mode > 2 ? 0 : mode;
#else
	return 0;
#endif
}

uint8_t gwin_kind(uint32_t ea)
{
	(void)ea;
	return XI_GWKIND_OTHER;
}

int xi_mmu_pressure(struct XiMmuPressure *p)
{
	memset(p, 0, sizeof(*p));
	return 0;
}

int xi_mmu_discard_mode(void)
{
	const char *e = getenv("FFXI_WII_DISCARD");

	return e && !strcmp(e, "0") ? XI_MMU_DISCARD_OFF : XI_MMU_DISCARD_ON;
}

void xi_mmu_freed(uint32_t start, uint32_t end, uint32_t gave,
		  uint32_t gave_end)
{
	uint32_t first;
	uint32_t n = freed_new_pages(start, end, gave, gave_end, 0x20000000u,
				     &first);

	for (uint32_t p = first; p < first + n; ++p)
		if (!freed_head(p, gave))
			memset(GUEST_PTR(p * FREED_PAGE), 0, FREED_PAGE);
}

static int g_check; /* FFXI_GAME_CHECK=1 */
static uint32_t g_checked[5], g_differ[5];
static const char *const g_what[5] = { "find", "next", "under", "previous",
				       "largest free" };

static void compared(unsigned int kind, uint32_t about, uint32_t game,
		     uint32_t here)
{
	g_checked[kind]++;
	if (game == here)
		return;
	if (g_differ[kind]++ < 5u)
		fprintf(stderr,
			"[gamecheck] %s of %08x: the game %08x, here %08x\n",
			g_what[kind], about, game, here);
}

/* The chain from head to tail: prints the first thing wrong with it. */
static int heap_check(uint32_t heap, uint32_t head, uint32_t tail)
{
	uint32_t b = head, before = 0, was_free = 0, n = 0, most = 0;
	const char *bad = NULL;

	while (b < tail && !bad) {
		uint32_t next = rd32(b + 8u), used = rd32(b + 4u);

		if (next <= b || next > tail)
			bad = "next block";
		else if (before && rd32(b + 0xcu) != before)
			bad = "previous block";
		else if (was_free && !used)
			bad = "free block beside a free one";
		if (bad)
			break;
		if (!used && next - b - 0x20u > most)
			most = next - b - 0x20u;
		was_free = !used;
		before = b;
		b = next;
		n++;
	}
	if (!bad) {
#if defined(FFXI_WRAP_MCB_MAX)
		const uint32_t a[2] = { head, tail };

		if (g_check)
			compared(4, head, most,
				 guest_call(FFXI_WRAP_MCB_MAX, 2, a));
#endif
		return 1;
	}
	fprintf(stderr,
		"[heapcheck] heap %u broken at %08x, block %u: %s (+4 %08x +8 %08x +c %08x, before it %08x)\n",
		heap, b, n, bad, rd32(b + 4u), rd32(b + 8u), rd32(b + 0xcu),
		before);
	return 0;
}

void xi_mmu_regions_set(const struct XiMmuRegion *r, uint32_t n,
			uint8_t (*gwkind)(uint32_t ea))
{
	static uint32_t walks, bad;

	(void)gwkind;
	for (uint32_t i = 0; i < n; ++i)
		if (r[i].id >= XI_REG_HEAP_DATA && r[i].id <= XI_REG_HEAP_K6)
			bad += !heap_check(r[i].id - XI_REG_HEAP_DATA, r[i].lo,
					   r[i].hi);
	if (++walks % 30u == 0)
		fprintf(stderr, "[heapcheck] %u walks, %u broken heaps\n",
			walks, bad);
	if (g_check && walks % 30u == 0)
		for (unsigned int i = 0; i < 5; ++i)
			fprintf(stderr,
				"[gamecheck] %s: %u compared, %u differ\n",
				g_what[i], g_checked[i], g_differ[i]);
}

#if defined(FFXI_WRAP_RES_FIND) && defined(FFXI_WRAP_RES_NEXT) && \
	defined(FFXI_WRAP_RES_UNDER) && defined(FFXI_WRAP_RES_PREV)
/*
 * The game's own function on g's arguments, args of them, with its answer
 * put on the stack below g's instead of at the first. Leaves g as it was. A
 * find marks each directory it finishes with its serial, so this one gets a
 * serial of its own.
 */
static uint32_t game_answer(Guest *g, GuestFn orig, unsigned int args, int find)
{
	const Guest was = *g;
	const uint32_t sp = g->esp - 0x400u, out = g->esp - 0x100u;
	uint32_t h;

	wr32(sp, rd32(was.esp));
	for (unsigned int i = 0; i < args; ++i)
		wr32(sp + 4u + 4u * i, rt_arg(g, i));
	if (args)
		wr32(sp + 4u, out);
	if (find)
		wr32(sp + 16u, rt_arg(g, 3) ^ 0x40000000u);
	wr32(out, 0);
	g->esp = sp;
	orig(g);
	h = args ? rd32(out) : g->eax;
	*g = was;
	return h;
}

static void find_check(Guest *g)
{
	const uint32_t o = g->ecx, out = rt_arg(g, 0);
	const uint32_t h = game_answer(g, rt_orig_res_find, 4, 1);

	RT_NEXT(res_find, find_check, g);
	compared(0, o, h, rd32(out));
}

static void next_check(Guest *g)
{
	const uint32_t o = rt_arg(g, 1), out = rt_arg(g, 0);
	const uint32_t h = game_answer(g, rt_orig_res_next, 4, 0);

	RT_NEXT(res_next, next_check, g);
	compared(1, o, h, rd32(out));
}

static void under_check(Guest *g)
{
	const uint32_t o = g->ecx, out = rt_arg(g, 0);
	const uint32_t h = game_answer(g, rt_orig_res_under, 3, 0);

	RT_NEXT(res_under, under_check, g);
	compared(2, o, h, rd32(out));
}

static void prev_check(Guest *g)
{
	const uint32_t o = g->ecx;
	const uint32_t p = game_answer(g, rt_orig_res_prev, 0, 0);

	RT_NEXT(res_prev, prev_check, g);
	compared(3, o, p, g->eax);
}
#endif

#if defined(FFXI_HOOK_MCB_VISIT) && defined(FFXI_HOOK_MCB_VISIT_NEXT)
extern GuestFn rt_hook_mcb_visit, rt_hook_mcb_visit_next;
static uint32_t g_visited, g_passed; /* the zone change's walk of a heap */

static void visit_check(Guest *g)
{
	g_visited = g->esi;
}

/*
 * The walk read a next link of 0, from g_passed. Says where that is in the
 * heap's real chain. Runs before ps2limits.inc's hook puts it right.
 */
static void visit_next_check(Guest *g)
{
	uint32_t at = g_passed, head = 0, b, next = 0;

	if (g->esi || !at)
		return;
	for (uint32_t k = 0; k < 5; ++k)
		if (rd32(FFXI_HEAP_RANGES + 8u * k + 4u) == g->ebp)
			head = rd32(FFXI_HEAP_RANGES + 8u * k);
	for (b = head; b && b < g->ebp; b = next) {
		next = rd32(b + 8u);
		if (next <= b || next > at)
			break;
	}
	fprintf(stderr,
		"[gamecheck] the zone change's walk read 0 at %08x (+4 %08x +18 %08x), last visited %08x: that is in the %s block %08x to %08x, the heap ends at %08x\n",
		at, rd32(at + 4u), rd32(at + 0x18u), g_visited,
		b && rd32(b + 4u) ? "used" : "free", b, next, g->ebp);
}

/* Behind that hook: where the walk goes on. */
static void visit_goes_on(Guest *g)
{
	g_passed = g->esi;
}
#endif

__attribute__((constructor)) static void check_setup(void)
{
	const char *e = getenv("FFXI_GAME_CHECK");

	g_check = e && *e == '1';
	if (!g_check)
		return;
#if defined(FFXI_WRAP_RES_FIND) && defined(FFXI_WRAP_RES_NEXT) && \
	defined(FFXI_WRAP_RES_UNDER) && defined(FFXI_WRAP_RES_PREV)
	RT_WRAP(res_find, RT_ORDER_FIRST, find_check);
	RT_WRAP(res_next, RT_ORDER_FIRST, next_check);
	RT_WRAP(res_under, RT_ORDER_FIRST, under_check);
	RT_WRAP(res_prev, RT_ORDER_FIRST, prev_check);
#endif
#if defined(FFXI_HOOK_MCB_VISIT) && defined(FFXI_HOOK_MCB_VISIT_NEXT)
	RT_HOOK(mcb_visit, RT_ORDER_FIRST, visit_check);
	RT_HOOK(mcb_visit_next, RT_ORDER_FIRST, visit_next_check);
	RT_HOOK(mcb_visit_next, RT_ORDER_LATE, visit_goes_on);
#endif
}

/*
 * Called by d3d8.c's CreateDevice just after it sets the thread's x87 to 24
 * bits, which it leaves out only on the console. The Wii's translation stops
 * at that word (RT_FCW_GUARD), so it goes back to 53.
 */
void __real_user32_set_fullscreen(uint32_t hwnd, int on);
void __wrap_user32_set_fullscreen(uint32_t hwnd, int on)
{
	gt_self()->g.fcw |= 0x200u;
	__real_user32_set_fullscreen(hwnd, on);
}

static void crash_stack(int sig)
{
	void *at[40];
	int n = backtrace(at, 40);

	dprintf(2, "[crash] signal %d, the stack:\n", sig);
	backtrace_symbols_fd(at, n, 2);
	if (gt_self()) {
		const struct Guest *g = &gt_self()->g;

		dprintf(2,
			"[crash] eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x\n",
			g->eax, g->ecx, g->edx, g->ebx, g->esp, g->ebp, g->esi,
			g->edi);
		for (uint32_t i = 0; g->esi > 0x10000 && i < 0x60; i += 4)
			dprintf(2, "%s%08x", i % 32 ? " " : "\n[crash] ",
				rd32(g->esi + i));
		dprintf(2, "\n[crash] esi: a live heap block of %u; before it:",
			gheap_size(g->esi));
		for (uint32_t i = 0; g->esi > 0x10000 && i < 0x80; i += 4)
			dprintf(2, "%s%08x", i % 32 ? " " : "\n[crash] ",
				rd32(g->esi - 0x80 + i));
		dprintf(2, "\n[crash] the stack:");
		for (uint32_t i = 0; g->esp > 0x10000 && i < 0x100; i += 4)
			dprintf(2, "%s%08x", i % 32 ? " " : "\n[crash] ",
				rd32(g->esp - 0x80 + i));
		dprintf(2, "\n");
	}
	signal(sig, SIG_DFL);
	raise(sig);
}

__attribute__((constructor)) static void crash_setup(void)
{
	void *at[1];

	backtrace(at, 1); /* loads the unwinder before it is needed */
	signal(SIGSEGV, crash_stack);
	signal(SIGBUS, crash_stack);
	signal(SIGABRT, crash_stack);
	signal(SIGFPE, crash_stack);
	signal(SIGILL, crash_stack);
}

/*
 * What the shared sources call that neither sdl_wii.c, the null graphics nor
 * a build without the add-on host has.
 */
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode sc, SDL_Keymod mod, bool event)
{
	(void)sc;
	(void)mod;
	(void)event;
	return SDLK_UNKNOWN;
}

SDL_PowerState SDL_GetPowerInfo(int *seconds, int *percent)
{
	(void)seconds;
	(void)percent;
	return SDL_POWERSTATE_UNKNOWN;
}

int SDL_GetNumLogicalCPUCores(void)
{
	return 1;
}

int SDL_GetSystemRAM(void)
{
	return 0;
}

const char *SDL_GetDisplayName(SDL_DisplayID id)
{
	(void)id;
	return "none";
}

const SDL_DisplayMode *SDL_GetWindowFullscreenMode(SDL_Window *window)
{
	(void)window;
	return NULL;
}

void d3d8_grass_focus(const float *pos, uint32_t zone)
{
	(void)pos;
	(void)zone;
}

int xi_gui_d3d_texture_new(uint32_t id, int w, int h)
{
	(void)id;
	(void)w;
	(void)h;
	return 0;
}

void xi_gui_d3d_texture_upload(uint32_t id, const uint8_t *bgra, int x, int y,
			       int w, int h, int pitch)
{
	(void)id;
	(void)bgra;
	(void)x;
	(void)y;
	(void)w;
	(void)h;
	(void)pitch;
}

void xi_gui_d3d_layer(int layer)
{
	(void)layer;
}

void xi_gui_d3d_triangles(uint32_t tex, const XiD3DVert *v, uint32_t n,
			  int blend, int src, int dst)
{
	(void)tex;
	(void)v;
	(void)n;
	(void)blend;
	(void)src;
	(void)dst;
}

int xi_gui_d3d_text(const char *family, float size, int bold, int italic,
		    const char *utf8, size_t len, float x, float y,
		    uint32_t argb, float *w, float *h, int draw)
{
	(void)family;
	(void)size;
	(void)bold;
	(void)italic;
	(void)utf8;
	(void)len;
	(void)x;
	(void)y;
	(void)argb;
	(void)draw;
	*w = 0;
	*h = 0;
	return 0;
}

uint8_t *xi_image_decode(const uint8_t *p, size_t n, XiImageInfo *info)
{
	(void)p;
	(void)n;
	(void)info;
	return NULL;
}
