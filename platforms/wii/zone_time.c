#include "zone_time.h"
#include "gthread.h"
#include "runtime.h"

enum { IDLE, MIXED_FRAME, WAIT_LOADING, WAIT_TERRAIN };
int xi_zone_time_on, xi_zone_time_pending, xi_zone_sample_only;
static uint32_t visit, last_picks, last_lists;
static int zone;
static uint64_t start_ms;
static int visible_zone;
static uint64_t first_ns, last_ns, worst_ns, first_draws;
static uint32_t frames, slow;

int xi_zone_visible(void)
{
	return __atomic_load_n(&visible_zone, __ATOMIC_RELAXED);
}

void xi_zone_sample(uint64_t now_ns, uint64_t char_draws)
{
	uint64_t delta, elapsed;

	if (!xi_zone_visible() ||
	    (xi_zone_sample_only && zone != xi_zone_sample_only))
		return;
	if (!first_ns) {
		first_ns = last_ns = now_ns;
		first_draws = char_draws;
		return;
	}
	delta = now_ns - last_ns;
	last_ns = now_ns;
	frames++;
	if (delta > worst_ns)
		worst_ns = delta;
	if (delta > 50000000)
		slow++;
	elapsed = now_ns - first_ns;
	if (elapsed < 2000000000)
		return;
	rt_log("[zone-fps] visit=%u zone=%d frames=%u us=%llu max_us=%llu over50ms=%u chars=%llu\n",
	       visit, zone, frames, (unsigned long long)(elapsed / 1000),
	       (unsigned long long)(worst_ns / 1000), slow,
	       (unsigned long long)(char_draws - first_draws));
	first_ns = now_ns;
	first_draws = char_draws;
	worst_ns = frames = slow = 0;
}

void xi_zone_time_packet(uint16_t id, const uint8_t *packet, size_t len,
			 uint64_t receipt_ms)
{
	__atomic_store_n(&visible_zone, 0, __ATOMIC_RELAXED);
	first_ns = worst_ns = frames = slow = 0;
	/* The player left the zone: the load starts here. */
	if (id == 0x00b)
		rt_log("[zone-out] zone=%d receipt_ms=%llu\n", zone,
		       (unsigned long long)receipt_ms);
	if (xi_zone_time_pending)
		rt_log("[zone-time] visit=%u zone=%d cancelled=%s\n", visit,
		       zone, id == 0x00a ? "new-zone-in" : "zone-out");
	xi_zone_time_pending = IDLE;
	if (id == 0x00a) {
		++visit;
		gt_share_visit(visit);
		zone = len >= 0x32 ? packet[0x30] | packet[0x31] << 8 : -1;
		start_ms = receipt_ms;
		xi_zone_time_pending = MIXED_FRAME;
		rt_log("[zone-time] visit=%u zone=%d receipt_ms=%llu\n", visit,
		       zone, (unsigned long long)start_ms);
	}
}

/*
 * Just after wl_d3d8_present returns. Discard the frame straddling receipt,
 * even if it drew terrain: the draw can predate the packet. A separate low-draw
 * frame without a map pick must precede the list.
 */
void xi_zone_time_present(uint32_t frame, uint32_t frame_draws)
{
	const uint64_t ms = rt_monotonic_ns() / 1000000ull - start_ms;
	uint32_t picks, lists;

	gxworld_zone_counts(&picks, &lists);
	if (ms >= 300000) {
		rt_log("[zone-time] visit=%u zone=%d timeout frame=%u\n", visit,
		       zone, frame);
		xi_zone_time_pending = IDLE;
	} else if (xi_zone_time_pending == MIXED_FRAME)
		xi_zone_time_pending = WAIT_LOADING;
	else if (xi_zone_time_pending == WAIT_LOADING && picks == last_picks &&
		 lists == last_lists && frame_draws <= 20)
		xi_zone_time_pending = WAIT_TERRAIN;
	else if (xi_zone_time_pending == WAIT_TERRAIN && lists != last_lists) {
		rt_log("[zone-time] visit=%u zone=%d frame=%u first_zonegx_ms=%llu\n",
		       visit, zone, frame, (unsigned long long)ms);
		__atomic_store_n(&visible_zone, zone, __ATOMIC_RELAXED);
		xi_zone_time_pending = IDLE;
	} else if (xi_zone_time_pending == WAIT_TERRAIN && !xi_zone_visible() &&
		   picks != last_picks) {
		/* The fallback draws the map without native lists. */
		rt_log("[zone-time] visit=%u zone=%d frame=%u first_map_ms=%llu\n",
		       visit, zone, frame, (unsigned long long)ms);
		__atomic_store_n(&visible_zone, zone, __ATOMIC_RELAXED);
	}
	last_picks = picks;
	last_lists = lists;
}
