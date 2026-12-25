/* The runtime a translation under wii_xlat_diff.c links with. */
#include "wii_xlat_diff.h"

int rt_native_check;
unsigned char *rt_guest_base;
uint32_t rt_reloc_delta, rt_image_lo, rt_image_hi;
/* contended, so every 64th turn of a loop calls rt_safepoint */
uint32_t rt_lock_contended = 1;

void rt_call_indirect(Guest *g, uint32_t target)
{
	xd_indirect(g, target);
}

void rt_fatal(Guest *g, uint32_t addr, const char *what)
{
	(void)g;
	(void)what;
	xd_fatal(addr);
	__builtin_unreachable();
}

void rt_safepoint(void)
{
	xd_turn();
}

void rt_cpuid(Guest *g)
{
	g->eax = g->ebx = g->ecx = g->edx = 0;
}

void rt_rdtsc(Guest *g)
{
	g->eax = g->edx = 0;
}

jmp_buf *rt_setjmp_slot(Guest *g, uint32_t resume)
{
	static jmp_buf jb;

	(void)g;
	(void)resume;
	return &jb;
}

/* The host's own product (runtime.c): neither translation's. */
void rt_mat_mul(unsigned char *gb, unsigned int cw, uint32_t out, uint32_t l,
		uint32_t r, int kind)
{
	(void)gb;
	(void)cw;
	(void)kind;
	xd_fatal(out ^ l ^ r);
}

void rt_x87_off(Guest *g, uint32_t at)
{
	(void)g;
	(void)at;
}

void rt_poison_off(Guest *g, uint32_t at, unsigned int reg, uint32_t got)
{
	(void)g;
	(void)reg;
	(void)got;
	xd_fatal(at);
}

void rt_log(const char *fmt, ...)
{
	(void)fmt;
}

void xd_init(unsigned char *base, const RtEntry **table, unsigned int *count)
{
	rt_guest_base = base;
	*table = rt_table;
	*count = rt_table_count;
}
