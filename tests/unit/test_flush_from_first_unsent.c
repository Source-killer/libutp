#include "utp_test.h"

int main(void)
{
	enum { HEADER = 20, UDP_MTU = 576, DATA_SIZE = UDP_MTU - HEADER };
	struct test_conn c = test_connected(&test_ipv4, UDP_MTU, 0, 65530);

	test_expect(utp_write(c.s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == 2 && test_seq_of(test_sent) == 65531, "send first DATA");
	test_now_ms += 20;
	test_conn_ack(&c, 65531);
	for (int i = 0; i < 2; i++)
		(void)utp_write(c.s, test_data, DATA_SIZE);
	test_expect(test_sent_count == 4 && test_seq_of(test_sent) == 65533, "send two more DATA");
	test_now_ms += 20;
	test_conn_ack(&c, 65533);
	for (int i = 0; i < 3; i++)
		(void)utp_write(c.s, test_data, DATA_SIZE);
	test_expect(test_sent_count == 7 && test_seq_of(test_sent) == 0,
		"leave three packets in flight across the wrap, got %zu sends, last %u",
		test_sent_count, (unsigned)test_seq_of(test_sent));
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == 7, "flushing skips the outstanding packets");

	// The first timeout sends a tail loss probe; the second fires the RTO and
	// marks the rest of the flight for resending.
	test_now_ms += 1000;
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == 8 && test_seq_of(test_sent) == 65534,
		"tail loss probe retransmits the oldest packet");
	test_now_ms += 1000;
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == 9 && test_seq_of(test_sent) == 65534,
		"timeout retransmits the oldest packet");
	test_now_ms += 80;
	test_conn_ack(&c, 65534);
	test_expect(test_sent_count == 10 && test_seq_of(test_sent) == 65535,
		"the fast timeout ACK path resends the next packet");
	// The fast timeout path resends one packet per ACK. The window has room for
	// one more: the next flush has to find sequence zero across the wrap before
	// the tail loss probe timer (2 * rtt + 10 = 50 ms) fires.
	test_now_ms += 20; // 100 ms since the previous utp_check_timeouts()
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == 11 && test_seq_of(test_sent) == 0,
		"flushing resends the marked packet after the wrap, got %zu sends, last %u",
		test_sent_count, (unsigned)test_seq_of(test_sent));

	utp_destroy(c.ctx);
	return test_result();
}
