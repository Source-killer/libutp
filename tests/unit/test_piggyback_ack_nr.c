/*
 * A packet that libutp sends for the ACK in a DATA packet carries the ack_nr that includes that
 * DATA (BEP 29: ack_nr is the last seq_nr received).
 */
#include "utp_test.h"

enum { UDP_MTU = 576, RTT_MS = 20 };

// Two small writes, so Nagle holds the second; `first` is the number of the first
static struct test_conn nagle_holds(uint16 *first)
{
	struct test_conn c = test_connected(&test_ipv4, UDP_MTU, RTT_MS, 1000);
	utp_write(c.s, test_data, 100);
	*first = test_seq_of(test_sent);
	utp_write(c.s, test_data, 100);
	test_now_ms += RTT_MS;
	return c;
}

// The peer's DATA `seq` acks up to `ack_nr`: libutp sends packet `sent`, with ack_nr `expected`
static void receive_data(struct test_conn *c, uint16 seq, uint16 ack_nr, const char *what,
	uint16 sent, uint16 expected)
{
	size_t const before = test_sent_count;
	c->peer_ack = ack_nr;
	test_send_seq(c, seq, 10);
	int found = 0;
	for (size_t i = before; i < test_sent_count; i++) {
		byte const *const head = test_sent_nth(i)->head;
		if (test_type_of(head) != TEST_ST_DATA || test_seq_of(head) != sent) continue;
		found = 1;
		test_expect(test_ack_of(head) == expected, "%s: ack_nr %u, expected %u", what,
			test_ack_of(head), expected);
	}
	test_expect(found, "%s: packet %u sent", what, sent);
}

// DATA `gap` past the peer's next seq_nr acks the first packet: the held tail goes out
static void check_nagle_flush(uint16 gap)
{
	uint16 first;
	struct test_conn c = nagle_holds(&first);
	// the tail fits the peer's window, so it goes at once, though the window is under one full packet
	test_peer_window = 100;
	receive_data(&c, (uint16)(c.peer_seq + gap), first, gap ? "out of order" : "Nagle flush",
		(uint16)(first + 1), gap ? (uint16)(c.peer_seq - 1) : c.peer_seq);
	// the ACK also goes on its own, as the data packet may be lost
	test_expect(test_flush_ack(&c) == 1, "gap %u: a separate ACK", gap);
	utp_destroy(c.ctx);
}

// The peer's DATA closes its window while Nagle holds a packet: the packet stays queued
static void check_window_closes(void)
{
	uint16 first;
	struct test_conn c = nagle_holds(&first);
	test_peer_window = 0;
	size_t const before = test_sent_count;
	c.peer_ack = first;
	test_send_seq(&c, c.peer_seq, 10);
	test_expect(test_sent_count == before, "window 0: the tail stays queued (%zu sent)",
		test_sent_count - before);
	utp_destroy(c.ctx);
}

static utp_socket *close_on_callback;

static uint64 close_in_callback(utp_callback_arguments *a)
{
	(void)a;
	utp_close(close_on_callback);
	return 0;
}

// The application closes the socket in `callback`, which runs as libutp takes the DATA that lets
// the tail go: the FIN queues behind the tail, which still goes at once. DATA `gap` as above.
static void check_close_in(int callback, const char *what, uint16 gap)
{
	uint16 first;
	struct test_conn c = nagle_holds(&first);
	test_peer_window = 100;
	close_on_callback = c.s;
	utp_set_callback(c.ctx, callback, close_in_callback);
	receive_data(&c, (uint16)(c.peer_seq + gap), first, what, (uint16)(first + 1),
		gap ? (uint16)(c.peer_seq - 1) : c.peer_seq);
	utp_destroy(c.ctx);
}

// A flight times out; the DATA acks the packet the timeout resent
static void check_fast_timeout_retry(void)
{
	struct test_conn c = test_connected(&test_ipv4, UDP_MTU, RTT_MS, 1000);
	uint16 first;
	size_t const n = test_conn_fill(&c, &first);
	test_expect(n >= 2, "%zu packets in flight", n);
	test_now_ms += 3000;
	utp_check_timeouts(c.ctx);
	test_now_ms += 3000;
	utp_check_timeouts(c.ctx);
	test_now_ms += RTT_MS;
	receive_data(&c, c.peer_seq, first, "fast timeout-retry", (uint16)(first + 1), c.peer_seq);
	utp_destroy(c.ctx);
}

int main(void)
{
	check_nagle_flush(0);
	check_nagle_flush(1);
	check_window_closes();
	check_close_in(UTP_ON_READ, "close in UTP_ON_READ", 0);
	check_close_in(UTP_ON_DELAY_SAMPLE, "close in UTP_ON_DELAY_SAMPLE", 0);
	check_close_in(UTP_ON_DELAY_SAMPLE, "close in UTP_ON_DELAY_SAMPLE, out of order", 1);
	check_fast_timeout_retry();
	return test_result();
}
