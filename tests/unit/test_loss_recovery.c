#include "utp_test.h"

#include <string.h>

enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER, RTT_MS = 20 };

static utp_socket *connect_with_rtt(utp_context *ctx, byte *syn)
{
	utp_socket *s = test_connect(ctx, &test_ipv4);
	memcpy(syn, test_sent, HEADER);
	test_now_ms += RTT_MS;
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send RTT sample");
	test_now_ms += RTT_MS;
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
	return s;
}

static void check_tail_loss(uint64 wait_ms)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connect_with_rtt(ctx, syn);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send tail packet");

	size_t const before = test_sent_count;
	uint16 const tail = test_seq_of(test_sent);
	test_now_ms += wait_ms;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == tail,
		"recover the tail after %llu ms", (unsigned long long)wait_ms);

	test_now_ms += RTT_MS;
	test_receive_ack(ctx, &test_ipv4, syn, tail);
	test_now_ms += 300;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + 1, "ACK stops retransmission");
	utp_destroy(ctx);
}

static void check_mtu_probe_timeout(void)
{
	struct test_conn c = test_probe_out(&test_ipv4, UDP_MTU);
	test_expect(test_dontfrag_count == 1, "send a DF MTU probe");
	test_receive_ack(c.ctx, c.peer, c.syn, (uint16)(c.probe - 1));

	size_t const before = test_sent_count;
	test_now_ms += 100;
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == before, "tail recovery leaves the DF probe outstanding");

	test_now_ms += 200;
	utp_check_timeouts(c.ctx);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == c.probe &&
		test_dontfrag_count == 1, "the MTU timeout retries without DF");
	test_receive_ack(c.ctx, c.peer, c.syn, c.probe);
	test_expect_mtu("fragmentable retry", c.peer, "PROBE-TIMEOUT", 576,
		(int)test_dontfrag_len - 1, -1);
	test_expect(!test_last_mtu("ACK").seen, "the retry ACK does not validate the probe size");
	utp_destroy(c.ctx);
}

static void check_selective_ack(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connect_with_rtt(ctx, syn);
	uint16 const ack = test_seq_of(test_sent);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send first packet");
	uint16 const missing = test_seq_of(test_sent);
	test_now_ms += 10; // More than a quarter RTT.
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send later packet");
	uint16 const received = test_seq_of(test_sent);
	test_expect(received == (uint16)(ack + 2), "later DATA is the first SACK bit");

	size_t const before = test_sent_count;
	test_now_ms += RTT_MS;
	test_receive_sack(ctx, &test_ipv4, syn, ack, 1);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == missing,
		"SACK of one later packet triggers time-based recovery");
	utp_destroy(ctx);
}

static void check_spurious_timeout(int repeat_sack)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connect_with_rtt(ctx, syn);
	if (repeat_sack) {
		// Grow past three packets before leaving a gap and SACKing the tail.
		for (unsigned i = 0; i < 18; ++i) {
			test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "grow the send window");
			test_now_ms += RTT_MS;
			test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));
		}
	}
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send first packet");
	uint16 const first = test_seq_of(test_sent);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send second packet");

	uint16 const prior_ack = (uint16)(first - 1);
	uint32 const sack = test_sack_bit(prior_ack, (uint16)(first + 2));
	if (repeat_sack) {
		test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send third packet");
		test_now_ms += RTT_MS;
		test_receive_sack(ctx, &test_ipv4, syn, prior_ack, sack);
	}

	size_t const before = test_sent_count;
	test_now_ms += 300;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == first,
		"timeout retransmits the first packet");
	if (repeat_sack)
		test_receive_sack(ctx, &test_ipv4, syn, prior_ack, sack);

	test_now_ms += 1; // Too soon to be a response to the retransmission.
	test_receive_ack(ctx, &test_ipv4, syn, first);
	test_expect(test_sent_count == before + 1,
		"ACK of the original packet leaves the second one in flight");
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == before + 2 && test_seq_of(test_sent) == (uint16)(first + 2 + repeat_sack),
		"restored window sends new DATA without resending the second packet");
	utp_destroy(ctx);
}

// A tail loss probe, then the timeout, resend the first packet. An ACK just after the timeout's
// resend comes a round trip after the probe's: it answers the probe, the original was lost.
static void check_probe_then_timeout(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connect_with_rtt(ctx, syn);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send first packet");
	uint16 const first = test_seq_of(test_sent);
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send second packet");

	size_t const before = test_sent_count;
	test_now_ms += 100;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == first,
		"tail loss probe resends the first packet");
	test_now_ms += 200;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count == before + 2 && test_seq_of(test_sent) == first,
		"timeout resends the first packet");

	test_now_ms += 1; // Soon after the timeout's resend, but a round trip after the probe.
	test_receive_ack(ctx, &test_ipv4, syn, first);
	test_expect(test_sent_count == before + 3 && test_seq_of(test_sent) == (uint16)(first + 1),
		"the ACK of the probe keeps the timeout: the second packet is resent");
	utp_destroy(ctx);
}

// How many packets fill the window after `idle_ms` without an ACK, nothing in flight.
static size_t fill_after_idle(uint64 idle_ms)
{
	struct test_conn c = test_connected(&test_ipv4, UDP_MTU, RTT_MS, 1000);
	test_conn_grow(&c, 6);
	test_now_ms += idle_ms;
	utp_check_timeouts(c.ctx);
	uint16 first;
	size_t const n = test_conn_fill(&c, &first);
	utp_destroy(c.ctx);
	return n;
}

static void check_idle_decay(void)
{
	size_t const busy = fill_after_idle(0);
	size_t const pause = fill_after_idle(300);
	size_t const idle = fill_after_idle(1100);
	test_expect(pause == busy, "a 300 ms pause keeps the window: %zu packets, %zu before", pause, busy);
	test_expect(idle < busy, "1.1 s idle shrinks the window: %zu packets, %zu before", idle, busy);
}

int main(void)
{
	check_tail_loss(100); // Tail-loss probe after two 20 ms RTTs.
	check_tail_loss(300); // RTO without an earlier timeout check to send a probe.
	check_mtu_probe_timeout();
	check_selective_ack();
	check_spurious_timeout(0);
	check_spurious_timeout(1);
	check_probe_then_timeout();
	check_idle_decay();
	return test_result();
}
