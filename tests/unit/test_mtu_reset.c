/*
 * The MTU search restarts every 30 minutes (mtu_reset()) and re-reads the
 * host's UDP MTU.
 */
#include "utp_test.h"

// Connect logs the packet size before it sets it: it must start at 0, not
// whatever an earlier socket left in that memory.
static void check_init(const struct test_peer *peer)
{
	utp_context *ctx = test_context(1452);
	test_connect(ctx, peer);
	utp_destroy(ctx);

	ctx = test_context(1452);
	test_connect(ctx, peer);
	test_expect_mtu("connect", peer, "RESET", -1, 1452, 0);
	utp_destroy(ctx);
}

// Thirty minutes after connect the SYN is resent, and send_packet() restarts
// the search with the host's new UDP MTU. The packet size must follow a
// narrower route, and stay put when the route did not change. A size at the
// floor is never probed, so the search must move it to the midpoint.
static void check_reset(const struct test_peer *peer, uint64 udp_mtu, uint64 new_udp_mtu, int current)
{
	utp_context *ctx = test_context(udp_mtu);
	test_connect(ctx, peer);
	test_udp_mtu = new_udp_mtu;
	test_now_ms += 31 * 60 * 1000;
	utp_check_timeouts(ctx);
	test_expect_mtu("reset after 30 min", peer, "RESET", -1, (int)new_udp_mtu, current);
	utp_destroy(ctx);
}

int main(void)
{
	check_init(&test_ipv4);
	check_init(&test_ipv6);
	check_init(&test_v4_mapped);

	check_reset(&test_ipv4, 1452, 1200, 1200);
	check_reset(&test_ipv6, 1452, 1300, 1300);
	check_reset(&test_v4_mapped, 1452, 1200, 1200);

	check_reset(&test_ipv4, 1452, 1452, 1452);
	check_reset(&test_ipv6, 1452, 1452, 1452);
	check_reset(&test_v4_mapped, 1452, 1452, 1452);

	// the size was the floor: the host reported less at connect, or (IPv6)
	// the search ended at 1232, and the route has widened since
	check_reset(&test_ipv4, 500, 1452, (576 + 1452) / 2);
	check_reset(&test_ipv6, 1232, 1452, (1232 + 1452) / 2);
	check_reset(&test_v4_mapped, 500, 1452, (576 + 1452) / 2);
	return test_result();
}
