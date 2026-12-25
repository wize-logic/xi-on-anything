/*
 * The Wii's test aids in a be-game build: FFXI_AUTO_LOBBY, FFXI_AUTO_WALK,
 * FFXI_FRAME_LOG and FFXI_PACKET_LOG (host/addons_none.c). That file has them
 * for the console only, and nothing it includes for it needs one.
 */
#define FFXI_WII
#include "../../host/addons_none.c"

int xi_zone_time_on, xi_zone_sample_only;

void xi_zone_time_packet(uint16_t id, const uint8_t *packet, size_t len,
			 uint64_t now_ms)
{
	(void)id;
	(void)packet;
	(void)len;
	(void)now_ms;
}
