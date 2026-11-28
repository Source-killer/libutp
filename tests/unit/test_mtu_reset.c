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

int main(void)
{
	check_init(&test_ipv4);
	check_init(&test_ipv6);
	check_init(&test_v4_mapped);
	return test_result();
}
