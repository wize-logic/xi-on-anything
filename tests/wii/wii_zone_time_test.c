/*
 * The zone-in timer (platforms/wii/zone_time.c) through the Wii packet
 * tap, with a clock and render counters supplied here.
 */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include "addons/addons.h"
#include "runtime.h"
#include "svc/packets.h"
#include "zone_time.h"

static void (*packet_seen)(const uint8_t *, size_t);

void xi_packet_tap(void (*tap)(const uint8_t *, size_t))
{
	packet_seen = tap;
}

static uint64_t clock_ms;
static uint32_t picks, lists, frame;
static char logbuf[2048];
void gt_share_visit(uint32_t visit)
{
	(void)visit;
}

uint64_t rt_monotonic_ns(void)
{
	return clock_ms * 1000000ull;
}
void gxworld_zone_counts(uint32_t *p, uint32_t *l)
{
	*p = picks;
	*l = lists;
}
void rt_log(const char *fmt, ...)
{
	if (strncmp(fmt, "[zone-time] ", 12) && strncmp(fmt, "[zone-fps] ", 11))
		return;
	size_t n = strlen(logbuf);
	va_list ap;

	va_start(ap, fmt);
	int len = vsnprintf(logbuf + n, sizeof(logbuf) - n, fmt, ap);

	va_end(ap);
	assert(len > 0 && (size_t)len < sizeof(logbuf) - n);
}

static void receive(uint8_t id, int copies)
{
	uint8_t packet[0x34] = { id, sizeof(packet) / 2, [0x30] = 0x23,
				 [0x31] = 1 };

	for (int i = 0; i < copies; ++i)
		packet_seen(packet, sizeof(packet));
}

static void present(uint32_t draws, uint32_t map_picks, uint32_t map_lists)
{
	picks += map_picks;
	lists += map_lists;
	++clock_ms;
	if (xi_zone_time_pending)
		xi_zone_time_present(frame, draws);
	++frame;
}

int main(void)
{
	unsetenv("FFXI_WII_ZONE_TIME");
	unsetenv("FFXI_WII_PROFILE_ZONE");
	unsetenv("FFXI_WII_ZONE_ONLY");
	addons_init(NULL);
	receive(0xa, 1);
	assert(!xi_zone_time_pending && !*logbuf);
	setenv("FFXI_WII_ZONE_TIME", "10", 1);
	addons_init(NULL);
	receive(0xa, 1);
	assert(!xi_zone_time_pending && !*logbuf);
	setenv("FFXI_WII_ZONE_TIME", "1", 1);
	addons_init(NULL);

	clock_ms = 15000;
	lists = UINT32_MAX -
		1; /* already drawn before receipt, and about to wrap */
	/* same zone AND timestamp, in a single decrypted datagram */
	receive(0xa, 2);
	present(10, 0, 0); /* mixed frame: cannot establish a loading gap */
	present(600, 40, 1); /* old world still drawn */
	present(21, 0, 0); /* no map pick alone isn't a loading screen */
	present(15, 1, 0); /* few draws alone aren't a loading screen, either */
	present(500, 50, 3);
	present(20, 0, 0); /* separate loading frame */
	present(100, 0, 0); /* portrait/menu draws */
	assert(!xi_zone_visible());
	present(500, 30, 0); /* fallback before the first native list */
	assert(xi_zone_visible() == 291);
	clock_ms = 18120;
	present(500, 30, 1);
	present(500, 30, 1);
	assert(!xi_zone_time_pending);

	receive(0xa, 1);
	present(500, 30, 1); /* mixed frame has terrain */
	present(7, 0, 0);
	receive(0xb,
		1); /* out before world; no reuse of the previous loading gap */
	receive(0xa, 1);
	present(500, 30, 1);
	present(500, 30, 1);
	present(7, 0, 0);
	/* never left loading; a much later draw can't complete it */
	clock_ms += 300000;
	present(7, 0, 0);
	present(500, 30, 1);
	assert(!xi_zone_time_pending);

	clock_ms = UINT64_C(1) << 32;
	/* re-entry to the same zone can complete again, with its own clock */
	receive(0xa, 1);
	present(500, 30, 1);
	present(7, 0, 0);
	present(500, 30, 1);
	assert(!xi_zone_time_pending);
	assert(!strcmp(
		logbuf,
		"[zone-time] visit=1 zone=291 receipt_ms=15000\n[zone-time] visit=1 zone=291 cancelled=new-zone-in\n[zone-time] visit=2 zone=291 receipt_ms=15000\n[zone-time] visit=2 zone=291 frame=7 first_map_ms=8\n[zone-time] visit=2 zone=291 frame=8 first_zonegx_ms=3121\n[zone-time] visit=3 zone=291 receipt_ms=18122\n[zone-time] visit=3 zone=291 cancelled=zone-out\n[zone-time] visit=4 zone=291 receipt_ms=18124\n[zone-time] visit=4 zone=291 timeout frame=15\n[zone-time] visit=5 zone=291 receipt_ms=4294967296\n[zone-time] visit=5 zone=291 frame=19 first_zonegx_ms=3\n"));
	logbuf[0] = 0;
	xi_zone_sample(1000000000, 17);
	for (int i = 1; i <= 39; i++)
		xi_zone_sample(1000000000ull + i * 50000000ull, 17 + i * 150);
	assert(!*logbuf);
	xi_zone_sample(3010000000ull, 6017);
	assert(!strcmp(
		logbuf,
		"[zone-fps] visit=5 zone=291 frames=40 us=2010000 max_us=60000 over50ms=1 chars=6000\n"));
	logbuf[0] = 0;
	xi_zone_sample(5010000000ull, 6134);
	assert(strstr(logbuf, "chars=117\n"));
	logbuf[0] = 0;
	receive(0xb, 1);
	assert(!xi_zone_visible());
	xi_zone_sample(8000000000ull, 0);
	assert(!*logbuf);
	unsetenv("FFXI_WII_ZONE_TIME");
	setenv("FFXI_WII_ZONE_ONLY", "235", 1);
	addons_init(NULL);
	receive(0xa, 1);
	present(7, 0, 0);
	present(7, 0, 0);
	present(500, 30, 1);
	assert(xi_zone_visible() == 291);
	logbuf[0] = 0;
	xi_zone_sample(9000000000ull, 0);
	xi_zone_sample(11000000000ull, 0);
	assert(!*logbuf);

	setenv("FFXI_WII_ZONE_ONLY", "291", 1);
	addons_init(NULL);
	xi_zone_sample(12000000000ull, 8500);
	xi_zone_sample(14000000000ull, 8700);
	assert(strstr(logbuf, "zone=291 frames=1 us=2000000"));
	assert(strstr(logbuf, "chars=200\n"));
	puts("zone-time: receipt, loading gap, list, cancellation and timeout passed");
	return 0;
}
