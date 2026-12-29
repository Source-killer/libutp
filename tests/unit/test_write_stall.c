/*
 * After a write that takes fewer bytes than it was given, UTP_STATE_WRITABLE tells the
 * application to write the rest. Also when only a short piece has to wait: as an MTU probe it
 * needs more padding than a full packet, so it may have to go out alone while a full packet fits.
 */
#include "utp_test.h"

static void check_short_piece(const struct test_peer *peer)
{
	enum { UDP_MTU = 1452, SHORT = 100 };
	size_t const full = (size_t)test_family_floor(peer) - TEST_HEADER;
	struct test_conn c = test_connected(peer, UDP_MTU, 10, 1000);
	// room for a probe and three packets after it if the probe is a full packet, not if it is SHORT
	test_peer_window = (uint32)(3 * full + UDP_MTU - TEST_HEADER + (full - SHORT) / 2);
	test_conn_ack(&c, c.peer_ack);

	test_expect(utp_write(c.s, test_data, full) == (ssize_t)full, "%s: write one packet",
		peer->name);
	uint16 const last = test_seq_of(test_sent);

	ssize_t const written = utp_write(c.s, test_data, SHORT);
	test_expect(written == 0, "%s: the short piece waits for the packet in flight (%zd written)",
		peer->name, written);

	test_now_ms += 10;
	test_conn_ack(&c, last);
	test_expect(test_on_writable == 1, "%s: UTP_STATE_WRITABLE on the last ACK (%d)",
		peer->name, test_on_writable);
	ssize_t const rest = utp_write(c.s, test_data, SHORT);
	test_expect(rest == SHORT && test_dontfrag_len == UDP_MTU,
		"%s: the short piece goes out as the probe (%zd written, %zu-byte probe)", peer->name, rest,
		test_dontfrag_len);
	utp_destroy(c.ctx);
}

int main(void)
{
	return test_each_family(check_short_piece);
}
