/*
 * Crash dumps on the card.
 *
 * A CPU exception that nothing handles reaches libogc's panic hook. There
 * interrupts are off and IOS cannot answer, so the card cannot be written.
 * crash_hook keeps the registers and returns into crash_dump instead, on a
 * stack of its own with interrupts on. libogc's handler restores whatever
 * context the hook leaves, so the crashed thread runs on as a normal one.
 *
 * crash_dump writes the dump to the game's log and to crash.txt, then
 * calls the rest of the panic chain with the saved registers: the crash
 * screen, as before. A timer brings the screen up anyway if the card has
 * not answered after DUMP_MS.
 *
 * A crash with interrupts already off (an interrupt handler, a critical
 * section) cannot be resumed safely, nor can a second crash. Both go
 * straight to the screen, with no dump.
 */
#include "crash_dump.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <ogc/irq.h>
#include <ogc/system.h>
#include <tuxedo/ppc/exception.h>
#include <tuxedo/ppc/spr.h>

#include "app_wii.h"
#include "wl/platform/backtrace.h"

#define DUMP_MS 15000
#define CALLERS 24

static PPCExcptPanicFn g_next;
static PPCContext g_ctx;
static unsigned int g_exid;
static uint32_t g_dar, g_dsisr;
static int g_crashed, g_screen;
static syswd_t g_alarm;
static uint8_t g_stack[64 * 1024] __attribute__((aligned(32)));

static const char *exception_name(unsigned int exid)
{
	switch (exid) {
	case PPC_EXCPT_MCHK:
		return "machine check";
	case PPC_EXCPT_DSI:
		return "data access (DSI)";
	case PPC_EXCPT_ISI:
		return "instruction access (ISI)";
	case PPC_EXCPT_ALIGN:
		return "alignment";
	case PPC_EXCPT_UNDEF:
		return "program";
	case PPC_EXCPT_FPU:
		return "floating point unavailable";
	default:
		return "exception";
	}
}

/* The rest of the panic chain draws the crash screen and never returns. */
static void crash_screen(void)
{
	IRQ_Disable();
	if (!__sync_lock_test_and_set(&g_screen, 1))
		g_next(g_exid, &g_ctx);
	for (;;)
		;
}

static void dump_late(syswd_t alarm, void *arg)
{
	(void)alarm;
	(void)arg;
	crash_screen();
}

/* One line to the game's log, as "[crash] ...", and to crash.txt. */
static void dump_line(FILE *f, const char *fmt, ...)
{
	char line[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	xi_logf("[crash] %s", line);
	if (f)
		fprintf(f, "%s\n", line);
}

static void crash_dump(void)
{
	struct timespec late = { DUMP_MS / 1000, 0 };
	uint32_t callers[CALLERS];
	char list[CALLERS * 9 + 1];
	unsigned int n, i;
	FILE *f;

	if (SYS_CreateAlarm(&g_alarm) == 0)
		SYS_SetAlarm(g_alarm, &late, dump_late, NULL);
	f = fopen(XI_WII_DIR "/crash.txt", "w");
	dump_line(f, "%s exception (%u) at %08x", exception_name(g_exid),
		  g_exid, (unsigned int)g_ctx.pc);
	dump_line(f, "lr %08x msr %08x cr %08x ctr %08x dar %08x dsisr %08x",
		  (unsigned int)g_ctx.lr, (unsigned int)g_ctx.msr,
		  (unsigned int)g_ctx.cr, (unsigned int)g_ctx.ctr,
		  (unsigned int)g_dar, (unsigned int)g_dsisr);
	for (i = 0; i < 32; i += 4)
		dump_line(f, "r%-2u %08x %08x %08x %08x", i,
			  (unsigned int)g_ctx.gpr[i],
			  (unsigned int)g_ctx.gpr[i + 1],
			  (unsigned int)g_ctx.gpr[i + 2],
			  (unsigned int)g_ctx.gpr[i + 3]);
	n = wl_platform_backtrace_from(g_ctx.gpr[1], g_ctx.lr, callers,
				       CALLERS);
	list[0] = '\0';
	for (i = 0; i < n; i++)
		snprintf(list + 9 * i, sizeof(list) - 9 * i, " %08x",
			 (unsigned int)callers[i]);
	dump_line(f, "callers:%s", list);
	if (f)
		fclose(f);
	xi_wii_card_sync();
	/* The log's own thread writes the lines out meanwhile. */
	usleep(2000000);
	crash_screen();
}

static void crash_hook(unsigned int exid, PPCContext *ctx)
{
	uint32_t r2, r13, sp;

	if (__sync_lock_test_and_set(&g_crashed, 1) || !(ctx->msr & MSR_EE)) {
		g_next(exid, ctx);
		return;
	}
	__asm__ volatile("mfspr %0,19" : "=r"(g_dar));
	__asm__ volatile("mfspr %0,18" : "=r"(g_dsisr));
	__asm__ volatile("mr %0,2" : "=r"(r2));
	__asm__ volatile("mr %0,13" : "=r"(r13));
	g_exid = exid;
	g_ctx = *ctx;
	sp = (uint32_t)(uintptr_t)(g_stack + sizeof(g_stack) - 64);
	*(uint32_t *)(uintptr_t)sp = 0; /* the end of the frame chain */
	ctx->pc = (uint32_t)(uintptr_t)crash_dump;
	ctx->lr = 0;
	ctx->gpr[1] = sp;
	ctx->gpr[2] = r2;
	ctx->gpr[13] = r13;
	/* MSR[FP] stays as it was: libogc hands the FPU over lazily. */
	ctx->msr = (ctx->msr | MSR_EE | MSR_IR | MSR_DR | MSR_RI) &
		   ~(MSR_SE | MSR_BE);
}

static void *crash_test(void *arg)
{
	sleep((unsigned int)(uintptr_t)arg);
	xi_logf("[crash] FFXI_WII_CRASHTEST: crashing on purpose");
	/* A store to address 4, where nothing is mapped. */
	__asm__ volatile("stw %0,4(0)" : : "r"(0) : "memory");
	return NULL;
}

void xi_crash_dump_install(void)
{
	const char *t = getenv("FFXI_WII_CRASHTEST");
	pthread_t th;

	if (PPCExcptCurPanicFn == crash_hook)
		return;
	g_next = PPCExcptCurPanicFn;
	PPCExcptCurPanicFn = crash_hook;
	if (t && atoi(t) > 0)
		pthread_create(&th, NULL, crash_test,
			       (void *)(uintptr_t)atoi(t));
}
