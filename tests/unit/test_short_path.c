/*
 * The send window on a short path that keeps losing packets. A slow peer on
 * the same host or LAN drops what does not fit in its UDP receive buffer before
 * its queueing delay shows it. When it loses packets in windows in a row,
 * libutp caps the window at half of what was in flight, and raises the cap by
 * one packet per round trip; LEDBAT alone would grow it back by up to 3000
 * bytes per round trip. A single burst of losses, or a longer path, keeps
 * LEDBAT's growth.
 * max_window is read from libutp's log.
 */
#include "utp_test.h"

// BURST: packets lost at once; selective_ack() resends at most 4 per ACK
enum { MTU = 1452, PAYLOAD = MTU - TEST_HEADER, SYN_SEQ = 0x1001, ROUNDS = 20, BURST = 8 };

// Fill the window; returns the packets sent and the first one's seq_nr in `first`.
static size_t fill(struct test_conn *c, uint16 *first)
{
	// a fill writes at most 64 KiB
	size_t sent = test_conn_fill(c, first);
	uint16 next;
	for (size_t n; (n = test_conn_fill(c, &next)) > 0;) sent += n;
	return sent;
}

// Fill the window, then `rtt_ms` later ack it one packet at a time, as a peer
// does; returns the packets sent.
static size_t round_trip(struct test_conn *c, uint64 rtt_ms)
{
	uint16 first;
	size_t const sent = fill(c, &first);
	test_now_ms += rtt_ms;
	for (size_t i = 0; i < sent; i++) test_conn_ack(c, (uint16)(first + i));
	return sent;
}

// Grow the window past 160 KiB on a path of `rtt_ms`, about 3000 bytes per round trip, then lose BURST
// packets in each of `losses` windows in a row (the 32 after them are selectively acked, one per ACK),
// then run ROUNDS round trips without loss. Returns max_window then; `flight` gets the bytes in flight at the first loss.
static long window_after_loss(const struct test_peer *peer, uint64 rtt_ms, int losses, long *flight)
{
	struct test_conn c = test_connected(peer, MTU, rtt_ms, SYN_SEQ);
	for (int i = 0; i < 100 && round_trip(&c, rtt_ms) * PAYLOAD < 160 * 1024; i++) {}

	for (int loss = 0; loss < losses; loss++) {
		uint16 first;
		size_t const sent = fill(&c, &first);
		if (loss == 0) *flight = (long)(sent * PAYLOAD);
		test_now_ms += rtt_ms;
		// as a peer does: one selective ACK per packet that arrives after the lost ones
		for (int k = 1; k <= 32; k++)
			test_conn_sack(&c, (uint16)(first - 1), (uint32)((((uint64)1 << k) - 1) << (BURST - 1)));
		for (size_t i = 0; i < sent; i++) test_conn_ack(&c, (uint16)(first + i));
	}

	for (int i = 0; i < ROUNDS; i++) (void)round_trip(&c, rtt_ms);
	long const w = test_max_window;
	utp_destroy(c.ctx);
	return w;
}

static void check_paths(const struct test_peer *peer)
{
	// the cap: half the first flight, plus a packet per round trip after the loss
	long const step = ROUNDS + 1L;
	long flight;
	long w;
	// a loopback round trip measures 0 ms
	for (uint64 rtt_ms = 0; rtt_ms < 2; rtt_ms++) {
		w = window_after_loss(peer, rtt_ms, 2, &flight);
		test_expect(flight >= 160 * 1024 && w <= flight / 2 + step * PAYLOAD,
			"short path %s, %d ms, losses in two windows: %ld in flight, window %ld after %d round trips",
			peer->name, (int)rtt_ms, flight, w, (int)ROUNDS);
	}

	w = window_after_loss(peer, 1, 1, &flight);
	test_expect(flight >= 160 * 1024 && w > flight / 2 + step * PAYLOAD,
		"short path %s, one burst of losses: %ld in flight, window %ld after %d round trips", peer->name, flight, w,
		(int)ROUNDS);

	w = window_after_loss(peer, 20, 2, &flight);
	test_expect(flight >= 160 * 1024 && w > flight / 2 + step * PAYLOAD,
		"long path %s, losses in two windows: %ld in flight, window %ld after %d round trips", peer->name,
		flight, w, (int)ROUNDS);
}

int main(void)
{
	return test_each_family(check_paths);
}
