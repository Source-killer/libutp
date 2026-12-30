/*
 * utp_read_drained() tells the peer of a larger receive window. The peer may hold back data until
 * then: the update goes out at once when the window leaves 0, and when it reaches a full Ethernet
 * packet, or the whole buffer if that is smaller. Else it waits with the deferred ACKs.
 */
#include "utp_test.h"

enum { ETHERNET_MTU = 1500, DEFAULT_RCVBUF = 1 << 20 };

static size_t read_buffered;
static uint64 on_get_read_buffer_size(utp_callback_arguments *a) { (void)a; return read_buffered; }

// Full uTP payload at Ethernet MTU for `peer`'s IP family (1452 IPv4/v4-mapped, 1432 IPv6).
static uint32 full_packet_of(const struct test_peer *peer)
{
	return ETHERNET_MTU - (uint32)test_ip_overhead(peer) - TEST_HEADER;
}

static int sent_window(uint32 window)
{
	return test_type_of(test_sent) == TEST_ST_STATE && test_be32(test_sent + 12) == window;
}

// A connection whose ACK of the peer's DATA advertised `window` of a `rcvbuf` byte buffer.
// libutp sends no data here, so its own packets stay at the floor of the MTU search, under a
// full packet.
static struct test_conn advertised(const struct test_peer *peer, uint32 rcvbuf, uint32 window)
{
	read_buffered = rcvbuf - window;
	struct test_conn c = test_accept(peer, 77, 500);
	utp_set_callback(c.ctx, UTP_GET_READ_BUFFER_SIZE, on_get_read_buffer_size);
	test_expect(utp_setsockopt(c.s, UTP_RCVBUF, (int)rcvbuf) == 0, "%s: UTP_RCVBUF %u",
		peer->name, rcvbuf);
	test_send_seq(&c, c.peer_seq, 100);
	test_expect(test_flush_ack(&c) && sent_window(window), "%s: the ACK advertises %u",
		peer->name, window);
	return c;
}

// The application reads until the window is `window`, and calls utp_read_drained().
static void check_read(struct test_conn *c, uint32 window, int at_once)
{
	int const opt = utp_getsockopt(c->s, UTP_RCVBUF);
	test_expect(opt > 0, "%s: UTP_RCVBUF %d", c->peer->name, opt);
	// opt > 0 checked above, so the sign-changing cast to uint32 is safe.
	uint32 const rcvbuf = (uint32)opt;
	read_buffered = rcvbuf - window;
	size_t const before = test_sent_count;
	utp_read_drained(c->s);
	size_t const now = test_sent_count - before;
	test_expect(now == (at_once ? 1U : 0U) && (!at_once || sent_window(window)),
		"%s, read to a window of %u: %zu packets at once (want %d)", c->peer->name, window, now,
		at_once);
}

// One read of the whole buffer after a window of `window`. An update that waits goes out with
// the deferred ACKs.
static void check_drain(const struct test_peer *peer, uint32 rcvbuf, uint32 window, int at_once)
{
	struct test_conn c = advertised(peer, rcvbuf, window);
	check_read(&c, rcvbuf, at_once);
	if (at_once)
		test_expect(!test_flush_ack(&c), "%s, window %u: no deferred ACK left after send",
			peer->name, window);
	else
		test_expect(test_flush_ack(&c) && sent_window(rcvbuf),
			"%s, window %u: the update goes out with the deferred ACKs", peer->name, window);
	utp_destroy(c.ctx);
}

// Small reads after a window of 0 send one update, not one each, until the window reaches a full
// packet, or the whole of a smaller buffer. Deferred updates go out on flush, and an immediate
// update clears any earlier deferred one.
static void check_small_reads(const struct test_peer *peer, uint32 rcvbuf)
{
	uint32 const eth = full_packet_of(peer);
	uint32 const full = rcvbuf < eth ? rcvbuf : eth;
	struct test_conn c = advertised(peer, rcvbuf, 0);
	check_read(&c, 100, 1);
	test_expect(!test_flush_ack(&c), "%s, rcvbuf %u: no deferred ACK after leaving 0",
		peer->name, rcvbuf);
	check_read(&c, 200, 0);
	test_expect(test_flush_ack(&c) && sent_window(200),
		"%s, rcvbuf %u: small sub-full read is deferred and flushed", peer->name, rcvbuf);
	check_read(&c, 300, 0);
	check_read(&c, full - 1, 0);
	check_read(&c, full, 1);
	test_expect(!test_flush_ack(&c),
		"%s, rcvbuf %u: immediate ACK clears earlier deferred update", peer->name, rcvbuf);
	utp_destroy(c.ctx);
}

// Raising UTP_RCVBUF and calling utp_read_drained() in UTP_ON_ACCEPT when the context default is
// below a full packet must not query the read buffer, emit a premature SYN-ACK (with
// reply_micro 0), or duplicate the SYN-ACK.
static size_t read_buffer_calls;
static uint64 on_get_read_buffer_size_counted(utp_callback_arguments *a)
{
	(void)a;
	++read_buffer_calls;
	return 0;
}

static uint64 on_accept_raise_window(utp_callback_arguments *a)
{
	test_expect(utp_setsockopt(a->socket, UTP_RCVBUF, DEFAULT_RCVBUF) == 0,
		"UTP_ON_ACCEPT: UTP_RCVBUF");
	utp_read_drained(a->socket);
	test_expect(read_buffer_calls == 0,
		"UTP_ON_ACCEPT: utp_read_drained() made %zu read-buffer queries (want 0)",
		read_buffer_calls);
	return 0;
}

static void check_accept_small_ctx_rcvbuf(const struct test_peer *peer)
{
	utp_context *ctx = test_context(1452);
	test_track(ctx);
	read_buffer_calls = 0;
	utp_set_callback(ctx, UTP_GET_READ_BUFFER_SIZE, on_get_read_buffer_size_counted);
	utp_set_callback(ctx, UTP_ON_ACCEPT, on_accept_raise_window);
	test_expect(utp_context_set_option(ctx, UTP_RCVBUF, 500) == 0, "%s: ctx UTP_RCVBUF 500",
		peer->name);
	struct test_pkt syn = test_pkt(TEST_ST_SYN, 77, 500, 0);
	syn.tv_usec = 12345;
	test_now_ms += 5;
	test_receive_pkt(ctx, peer, &syn);
	test_expect(test_sent_count == 1 && sent_window(DEFAULT_RCVBUF)
		&& test_be32(test_sent + 8) != 0,
		"%s: UTP_ON_ACCEPT sends one SYN-ACK with raised window and reply_micro (%zu sent)",
		peer->name, test_sent_count);
	size_t const after = test_sent_count;
	utp_issue_deferred_acks(ctx);
	test_expect(test_sent_count == after, "%s: no deferred ACK after accept", peer->name);
	utp_destroy(ctx);
}

// After SYN-ACK advertises a small window, utp_read_drained() in CS_SYN_RECV sends the update at
// once once the window reaches a full packet.
static void check_syn_recv_after_synack(const struct test_peer *peer)
{
	uint32 const full = full_packet_of(peer);
	utp_context *ctx = test_context(1452);
	test_track(ctx);
	utp_set_callback(ctx, UTP_GET_READ_BUFFER_SIZE, on_get_read_buffer_size);
	read_buffered = DEFAULT_RCVBUF - 500;
	struct test_pkt const syn = test_pkt(TEST_ST_SYN, 77, 500, 0);
	test_receive_pkt(ctx, peer, &syn);
	test_expect(test_sent_count == 1 && sent_window(500),
		"%s: SYN-ACK advertises 500", peer->name);
	struct test_conn c = { 0 };
	c.ctx = ctx;
	c.s = test_accepted;
	c.peer = peer;
	check_read(&c, full, 1);
	utp_destroy(ctx);
}

// Calling utp_read_drained() inside UTP_ON_READ must not send a premature ACK with stale ack_nr
// or a false selective ACK while held packets are draining from the reorder buffer.
static uint64 on_read_drain(utp_callback_arguments *a)
{
	read_buffered = 0;
	utp_read_drained(a->socket);
	return 0;
}

static void check_in_on_read(const struct test_peer *peer)
{
	struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
	// Hold 3 out-of-order packets past c.peer_seq + 1.
	uint16 const missing = (uint16)(c.peer_seq + 1);
	for (uint16 i = 1; i <= 3; i++)
		test_send_seq(&c, (uint16)(missing + i), 100);
	test_expect(test_flush_ack(&c) && sent_window(500), "%s: SACK advertises 500", peer->name);

	utp_set_callback(c.ctx, UTP_ON_READ, on_read_drain);
	size_t const before = test_sent_count;
	test_send_seq(&c, missing, 100);
	test_expect(test_sent_count == before,
		"%s: utp_read_drained() in UTP_ON_READ sends 0 premature ACKs (%zu sent)",
		peer->name, test_sent_count - before);
	size_t sack_len = 0;
	int const flushed = test_flush_ack(&c);
	test_expect(flushed && sent_window(DEFAULT_RCVBUF)
		&& test_ack_of(test_sent) == (uint16)(missing + 3)
		&& test_sent_sack(&sack_len) == NULL,
		"%s: deferred ACK carries final ack_nr %u, window %u, no SACK",
		peer->name, test_ack_of(test_sent), test_be32(test_sent + 12));
	utp_destroy(c.ctx);
}

static void on_destroying_drain(utp_socket *s, int state)
{
	if (state != UTP_STATE_DESTROYING) return;
	utp_context *const ctx = utp_get_context(s);
	// Exercise both a sub-full read (would defer) and a full drain (would send at once).
	read_buffered = DEFAULT_RCVBUF - 600;
	utp_read_drained(s);
	utp_issue_deferred_acks(ctx);
	read_buffered = 0;
	utp_read_drained(s);
	utp_issue_deferred_acks(ctx);
}

static void expect_inactive_drain(struct test_conn *c, const char *state)
{
	size_t const before = test_sent_count;
	read_buffered = 0;
	utp_read_drained(c->s);
	test_expect(test_sent_count == before && !test_flush_ack(c),
		"%s: %s sends/schedules nothing", c->peer->name, state);
	utp_destroy(c->ctx);
}

// Non-receiving states (CS_SYN_SENT, CS_GOT_FIN, CS_FIN_SENT, CS_RESET, and ~UTPSocket() during
// utp_destroy()) neither send nor schedule an ACK on utp_read_drained().
static void check_inactive_states(const struct test_peer *peer)
{
	// CS_SYN_SENT
	{
		struct test_conn c = test_syn_sent(peer, 1452, 1000);
		test_expect(utp_setsockopt(c.s, UTP_RCVBUF, 500) == 0, "%s: SYN_SENT rcvbuf", peer->name);
		// Resend SYN so last_rcv_win is 500.
		test_now_ms += 4000;
		utp_check_timeouts(c.ctx);
		test_expect(test_type_of(test_sent) == TEST_ST_SYN && test_be32(test_sent + 12) == 500,
			"%s: resent SYN advertises 500", peer->name);
		test_expect(utp_setsockopt(c.s, UTP_RCVBUF, DEFAULT_RCVBUF) == 0,
			"%s: SYN_SENT raise", peer->name);
		expect_inactive_drain(&c, "CS_SYN_SENT");
	}
	// CS_GOT_FIN
	{
		struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
		struct test_pkt const fin = test_conn_pkt(&c, TEST_ST_FIN, (uint16)(c.peer_seq + 1));
		test_receive_pkt(c.ctx, peer, &fin);
		test_expect(test_on_eof == 1, "%s: CS_GOT_FIN reached", peer->name);
		(void)test_flush_ack(&c);
		expect_inactive_drain(&c, "CS_GOT_FIN");
	}
	// CS_FIN_SENT
	{
		struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
		utp_close(c.s);
		expect_inactive_drain(&c, "CS_FIN_SENT");
	}
	// CS_RESET
	{
		struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
		struct test_pkt const rst = test_conn_pkt(&c, TEST_ST_RESET, c.peer_seq);
		test_receive_pkt(c.ctx, peer, &rst);
		test_expect(test_error == UTP_ECONNRESET, "%s: CS_RESET reached", peer->name);
		expect_inactive_drain(&c, "CS_RESET");
	}
	// ~UTPSocket() during utp_destroy() on an active socket
	{
		struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
		size_t const before = test_sent_count;
		test_on_state = on_destroying_drain;
		utp_destroy(c.ctx);
		test_on_state = NULL;
		test_expect(test_on_destroying == 1 && test_sent_count == before,
			"%s: utp_read_drained() in UTP_STATE_DESTROYING sends/schedules nothing", peer->name);
	}
}

// A queued outgoing packet held by Nagle must not overwrite last_rcv_win before it is sent, or
// utp_read_drained() would wrongly conclude the peer already knows the opened window.
static void check_unsent_write_keeps_window(const struct test_peer *peer)
{
	struct test_conn c = advertised(peer, DEFAULT_RCVBUF, 500);
	// First small write goes out immediately, still advertising 500.
	test_expect(utp_write(c.s, test_data, 100) == 100 && test_be32(test_sent + 12) == 500,
		"%s: first write advertises 500", peer->name);
	// Drain the read buffer, then make a second small write that Nagle holds unsent.
	read_buffered = 0;
	size_t const before_nagle = test_sent_count;
	test_expect(utp_write(c.s, test_data, 100) == 100 && test_sent_count == before_nagle,
		"%s: second write is held by Nagle", peer->name);
	check_read(&c, DEFAULT_RCVBUF, 1);
	utp_destroy(c.ctx);
}

static void check_all(const struct test_peer *peer)
{
	uint32 const full = full_packet_of(peer);
	check_drain(peer, DEFAULT_RCVBUF, 0, 1);
	check_drain(peer, DEFAULT_RCVBUF, 1000, 1);
	check_drain(peer, DEFAULT_RCVBUF, full - 1, 1);
	check_drain(peer, DEFAULT_RCVBUF, full, 0);
	check_drain(peer, 1000, 999, 1);
	check_small_reads(peer, DEFAULT_RCVBUF);
	check_small_reads(peer, 1000);
	check_accept_small_ctx_rcvbuf(peer);
	check_syn_recv_after_synack(peer);
	check_in_on_read(peer);
	check_inactive_states(peer);
	check_unsent_write_keeps_window(peer);
}

int main(void)
{
	return test_each_family(check_all);
}
