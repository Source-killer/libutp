#include "utp_test.h"

#include <string.h>

static uint64 start_near_wrap(utp_callback_arguments *a)
{
	(void)a;
	return 65533;
}

int main(void)
{
	enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER };
	utp_context *ctx = test_context(UDP_MTU);
	utp_set_callback(ctx, UTP_GET_RANDOM, start_near_wrap);
	utp_socket *s = test_connect(ctx, &test_ipv4);
	byte syn[HEADER];
	memcpy(syn, test_sent, sizeof syn);
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));

	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == 2 && test_seq_of(test_sent) == 65534, "send first DATA");
	test_now_ms += 20;
	test_receive_ack(ctx, &test_ipv4, syn, 65534);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == 3 && test_seq_of(test_sent) == 65535, "send the last DATA before sequence wrap");
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == 4 && test_seq_of(test_sent) == 0, "leave two packets in flight across the wrap");
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == 4, "flushing skips both outstanding packets");

	test_now_ms += 1000;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == 5 && test_seq_of(test_sent) == 65535,
		"timeout retransmits the oldest packet across the wrap");
	test_now_ms += 20;
	test_receive_ack(ctx, &test_ipv4, syn, 65535);
	// The fast timeout ACK path does not resend sequence zero: its
	// resend counter starts at one. The next flush has to find it.
	test_now_ms += 500;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == 6 && test_seq_of(test_sent) == 0,
		"advancing the ACK releases the second marked packet");

	utp_destroy(ctx);
	return test_result();
}
