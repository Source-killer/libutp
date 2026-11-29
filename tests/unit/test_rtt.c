/*
 * UTP_RTT: the socket's smoothed round trip time, read with utp_getsockopt().
 */
#include "utp_test.h"

#include <string.h>

int main(void)
{
	utp_context *ctx = test_context(1452);
	utp_socket *s = test_connect(ctx, &test_ipv4);
	byte syn[20];
	memcpy(syn, test_sent, sizeof syn);

	test_expect(utp_getsockopt(s, UTP_RTT) == 0, "rtt: 0 before any ACK, got %d",
		utp_getsockopt(s, UTP_RTT));

	// The first sample is taken as it is.
	test_now_ms += 20;
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));
	test_expect(utp_getsockopt(s, UTP_RTT) == 20, "rtt: first sample 20, got %d",
		utp_getsockopt(s, UTP_RTT));

	// Later ones move it by an eighth of the difference: 20 - 20/8 + 40/8.
	(void)utp_write(s, test_data, 1000);
	test_now_ms += 40;
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	test_expect(utp_getsockopt(s, UTP_RTT) == 23, "rtt: smoothed to 23, got %d",
		utp_getsockopt(s, UTP_RTT));

	// It is read-only, and a socket option only.
	test_expect(utp_setsockopt(s, UTP_RTT, 5) == -1, "rtt: setsockopt refuses it");
	test_expect(utp_getsockopt(s, UTP_RTT) == 23, "rtt: unchanged by setsockopt");
	test_expect(utp_context_get_option(ctx, UTP_RTT) == -1, "rtt: not a context option");

	utp_destroy(ctx);
	return test_result();
}
