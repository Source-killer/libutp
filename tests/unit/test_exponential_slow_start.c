#include "utp_test.h"

#include <string.h>

int main(void)
{
	enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER };
	utp_context *ctx = test_context(UDP_MTU);
	utp_socket *s = test_connect(ctx, &test_ipv4);
	byte syn[HEADER];
	memcpy(syn, test_sent, sizeof syn);
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));

	for (size_t flight = 1; flight <= 16; flight *= 2) {
		size_t const before = test_sent_count;
		ssize_t written = utp_write(s, test_data, flight * DATA_SIZE);
		test_expect(written == (ssize_t)(flight * DATA_SIZE) && test_sent_count == before + flight,
			"slow start sends a full %zu-packet flight (sent %zu)", flight, test_sent_count - before);
		test_now_ms += 20;
		test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	}

	// Leave a full third packet queued behind two in flight. The peer's
	// window admits each partial write, but lacks one byte for the packet.
	uint16 const last_ack = test_seq_of(test_sent);
	test_receive_state(ctx, &test_ipv4, syn, last_ack, 3 * DATA_SIZE - 1, 0);
	size_t const before = test_sent_count;
	test_expect(utp_write(s, test_data, 2 * DATA_SIZE) == 2 * DATA_SIZE &&
		test_sent_count == before + 2, "send two packets in the limited receive window");
	test_expect(utp_write(s, test_data, 1) == 1 &&
		utp_write(s, test_data, DATA_SIZE - 1) == DATA_SIZE - 1 &&
		test_sent_count == before + 2, "queue a full third packet until the window opens");

	test_receive_ack(ctx, &test_ipv4, syn, last_ack);
	test_expect(test_sent_count == before + 3 && test_sent_len == UDP_MTU &&
		test_seq_of(test_sent) == (uint16)(last_ack + 3),
		"reopening the receive window flushes queued work without a new ACK");

	utp_destroy(ctx);
	return test_result();
}
