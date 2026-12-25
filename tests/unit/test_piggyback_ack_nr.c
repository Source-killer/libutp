/*
 * A packet that libutp sends for the ACK in a DATA packet carries the ack_nr that includes that
 * DATA (BEP 29: ack_nr is the last seq_nr received). The timeout-retry that such a packet starts
 * goes as for an ST_STATE: once, also with a selective ACK.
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

// A flight of packets; `first` is its oldest one
static struct test_conn in_flight(uint16 *first)
{
	struct test_conn c = test_connected(&test_ipv4, UDP_MTU, RTT_MS, 1000);
	test_conn_grow(&c, 3);
	size_t const n = test_conn_fill(&c, first);
	test_expect(n >= 13, "%zu packets in flight", n);
	return c;
}

// The flight times out twice, so libutp resends it as ACKs arrive
static void time_out(struct test_conn *c)
{
	test_now_ms += 3000;
	utp_check_timeouts(c->ctx);
	test_now_ms += 3000;
	utp_check_timeouts(c->ctx);
	test_now_ms += RTT_MS;
}

// The DATA acks the packet the timeout resent
static void check_fast_timeout_retry(void)
{
	uint16 first;
	struct test_conn c = in_flight(&first);
	time_out(&c);
	receive_data(&c, c.peer_seq, first, "fast timeout-retry", (uint16)(first + 1), c.peer_seq);
	utp_destroy(c.ctx);
}

// Whether the packet `seq` is among those sent since `before`
static int sent_since(size_t before, uint16 seq)
{
	for (size_t i = before; i < test_sent_count; i++) {
		byte const *const head = test_sent_nth(i)->head;
		if (test_type_of(head) == TEST_ST_DATA && test_seq_of(head) == seq) return 1;
	}
	return 0;
}

// The peer's `type` packet acks `ack_nr`, with a selective ACK of `sack` and its window closed, so
// that only the fast resends send
static void receive_sack(struct test_conn *c, int type, uint16 ack_nr, uint64 sack)
{
	c->peer_ack = ack_nr;
	struct test_pkt p = test_conn_pkt(c, type, c->peer_seq);
	p.sack = sack;
	p.sack_len = 4;
	p.window = 0;
	p.data = test_data;
	p.len = type == TEST_ST_DATA ? 10 : 0;
	test_receive_pkt(c->ctx, c->peer, &p);
}

// Six packets are lost before the timeout, and only four of them are resent as losses. The next
// selective ACK resends a later hole only: the timeout-retry still resends the fifth
static void check_fast_timeout_sack(int type, const char *what)
{
	uint16 first;
	struct test_conn c = in_flight(&first);
	receive_sack(&c, TEST_ST_STATE, (uint16)(first - 1), 0xE0); // holds first + 6 to + 8
	time_out(&c);
	size_t const before = test_sent_count;
	// acks the four; holds first + 6 to + 8 and + 10 to + 12
	receive_sack(&c, type, (uint16)(first + 3), 0xEE);
	test_expect(sent_since(before, (uint16)(first + 9)), "%s: packet %u resent", what,
		(uint16)(first + 9));
	test_expect(sent_since(before, (uint16)(first + 4)), "%s: packet %u resent", what,
		(uint16)(first + 4));
	utp_destroy(c.ctx);
}

static struct test_conn *reentrant;

static void receive_missing(utp_callback_arguments *a)
{
	(void)a;
	test_sendto_hook = NULL;
	test_send_seq(reentrant, reentrant->peer_seq, 10);
}

// DATA past the peer's next one starts the timeout-retry; UTP_SENDTO then hands libutp the missing
// DATA, so the same call reads both
static void check_fast_timeout_reentrant(void)
{
	uint16 first;
	struct test_conn c = in_flight(&first);
	time_out(&c);
	reentrant = &c;
	c.peer_ack = first;
	test_peer_window = 0; // only the timeout-retry sends
	test_sendto_hook = receive_missing;
	test_send_seq(&c, (uint16)(c.peer_seq + 1), 10);
	test_expect(test_sendto_hook == NULL, "re-entrant: the missing DATA arrived");
	// the peer acks the retry: the next packet is a timeout-retry too. The counter tells it from
	// the resend past a closed window that flush_packets() makes anyway
	c.peer_seq += 2; // past both DATA
	uint32 const retries = utp_get_stats(c.s)->fastrexmit;
	test_conn_ack(&c, (uint16)(first + 1));
	test_expect(utp_get_stats(c.s)->fastrexmit == retries + 1, "re-entrant: %u timeout-retries (want 1)",
		(unsigned)(utp_get_stats(c.s)->fastrexmit - retries));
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
	check_fast_timeout_sack(TEST_ST_STATE, "selective ACK on ST_STATE");
	check_fast_timeout_sack(TEST_ST_DATA, "selective ACK on DATA");
	check_fast_timeout_reentrant();
	return test_result();
}
