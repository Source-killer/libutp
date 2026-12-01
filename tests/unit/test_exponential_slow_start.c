#include "utp_test.h"

#include <string.h>

enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER };

static uint64 initial_sequence(utp_callback_arguments *a)
{
	(void)a;
	return 1;
}

static utp_socket *open_connection(utp_context *ctx, byte *syn)
{
	utp_set_callback(ctx, UTP_GET_RANDOM, initial_sequence);
	utp_socket *s = test_connect(ctx, &test_ipv4);
	memcpy(syn, test_sent, HEADER);
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));
	return s;
}

static void check_timeout_flush(int sack_tail)
{
	enum { FLIGHT = 6 };
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = open_connection(ctx, syn);

	for (size_t flight = 1; flight <= 4; flight *= 2) {
		test_expect(utp_write(s, test_data, flight * DATA_SIZE) == (ssize_t)(flight * DATA_SIZE),
			"grow the send window to fit the timeout test");
		test_now_ms += 20;
		test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	}
	uint16 const prior_ack = test_seq_of(test_sent);
	uint16 const oldest = (uint16)(prior_ack + 1);
	size_t const before = test_sent_count;
	test_expect(utp_write(s, test_data, FLIGHT * DATA_SIZE) == FLIGHT * DATA_SIZE &&
		test_sent_count == before + FLIGHT, "send a six-packet flight");
	if (sack_tail)
		test_receive_sack(ctx, &test_ipv4, syn, prior_ack, test_sack_bit(prior_ack, test_seq_of(test_sent)));

	// The minimum data RTO is one second.
	test_now_ms += 1100;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + FLIGHT + 1 && test_seq_of(test_sent) == oldest,
		"timeout retransmits the oldest packet");
	test_now_ms += 20;
	test_receive_ack(ctx, &test_ipv4, syn, oldest);
	test_expect(test_sent_count == before + FLIGHT + 3 && test_seq_of(test_sent) == (uint16)(oldest + 2),
		"ACK flushes two retransmissions with %s tail", sack_tail ? "a selectively acknowledged" : "an outstanding");

	utp_destroy(ctx);
}

static void check_idle_keeps_ssthresh(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = open_connection(ctx, syn);

	for (size_t flight = 1; flight <= 8; flight *= 2) {
		test_expect(utp_write(s, test_data, flight * DATA_SIZE) == (ssize_t)(flight * DATA_SIZE),
			"grow the send window before idling");
		test_now_ms += 20;
		test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	}

	// Idle with nothing in flight. Each RTO doubles, and each one decays the
	// window until it is one packet; the timeouts after that find it there.
	for (unsigned i = 0; i < 10; ++i) {
		test_now_ms += 1000u << (i + 1);
		utp_check_timeouts(ctx);
	}

	for (size_t flight = 1; flight <= 8; flight *= 2) {
		size_t const before = test_sent_count;
		ssize_t written = utp_write(s, test_data, flight * DATA_SIZE);
		test_expect(written == (ssize_t)(flight * DATA_SIZE) && test_sent_count == before + flight,
			"idle: slow start after idle sends a full %zu-packet flight (sent %zu)",
			flight, test_sent_count - before);
		test_now_ms += 20;
		test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	}

	utp_destroy(ctx);
}

int main(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = open_connection(ctx, syn);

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
	check_timeout_flush(0);
	check_timeout_flush(1);
	check_idle_keeps_ssthresh();
	return test_result();
}
