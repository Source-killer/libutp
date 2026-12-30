/*
 * The peer chooses timestamp_difference_microseconds (BEP 29). Any value of it
 * must leave the connection up: a debug build must not abort, and the 5 s
 * average of the delay samples must not overflow.
 *
 * libutp holds the window down for a peer whose clock runs slow: its delay
 * samples fall steadily. A step of its clock or a late packet is not that.
 */
#include "utp_test.h"

#include <limits.h>

enum { UDP_MTU = 1452, BASE = 1000, SECOND = 1000000, LOW_TARGET = 10000 };

// Hand libutp `p`, with delay sample `delay`. The peer's clock is that much ahead, so
// the packet echoes one sent now.
static void receive(struct test_conn *c, struct test_pkt p, uint32_t delay)
{
	p.tv_usec = (uint32_t)(test_now_ms * 1000) + delay;
	p.reply_micro = delay;
	test_receive_pkt(c->ctx, c->peer, &p);
}

// A byte of the peer's data, `ms` after the last packet. Unlike ACKs, three of them do not
// report a loss.
static void sample(struct test_conn *c, uint64_t ms, uint32_t delay)
{
	test_now_ms += ms;
	struct test_pkt p = test_conn_pkt(c, TEST_ST_DATA, c->peer_seq++);
	p.data = test_data;
	p.len = 1;
	receive(c, p, delay);
}

// A full window sent and acked, 10 ms round trip; returns max_window.
static long round_trip(struct test_conn *c, uint32_t delay)
{
	uint16_t first;
	(void)test_conn_fill(c, &first);
	test_now_ms += 10;
	c->peer_ack = test_seq_of(test_sent);
	receive(c, test_conn_pkt(c, TEST_ST_STATE, c->peer_seq), delay);
	return test_max_window;
}

// The same, past the 5 s window of the average.
static long flight(struct test_conn *c, uint32_t delay)
{
	test_now_ms += 5000;
	return round_trip(c, delay);
}

// A connection whose window has grown over five such flights.
static struct test_conn grown(const struct test_peer *peer, long *window)
{
	struct test_conn c = test_connected(peer, UDP_MTU, 0, 1000);
	test_expect(utp_context_set_option(c.ctx, UTP_LOG_NORMAL, 1) == 0, "log max_window");
	for (int i = 0; i < 5; i++)
		*window = flight(&c, BASE);
	return c;
}

// The window does not shrink from `window` while each sample is `delay`, for long
// enough to show a change that counts in more than one 5 s window. At the low delay
// target, a small penalty shows too.
static void expect_hold(struct test_conn *c, long window, uint32_t delay, const char *what)
{
	test_expect(utp_setsockopt(c->s, UTP_TARGET_DELAY, LOW_TARGET) == 0, "set a low delay target");
	for (int j = 0; j < 8; j++) {
		long const after = flight(c, delay);
		test_expect(after >= window, "%s %s, delay %u: the window holds, flight %d (%ld to %ld bytes)",
			c->peer->name, what, (unsigned)delay, j, window, after);
		window = after;
	}
	utp_destroy(c->ctx);
}

// The peer's clock steps once, and its delay samples with it.
static void clock_step(const struct test_peer *peer, uint32_t step)
{
	uint32_t const after = BASE + step;
	long window = 0;
	struct test_conn c = grown(peer, &window);
	expect_hold(&c, window, after, "step between two 5 s windows");

	c = grown(peer, &window);
	window = round_trip(&c, BASE);
	expect_hold(&c, window, after, "step inside a 5 s window");

	// packets from before the step arrive between those from after it
	c = grown(peer, &window);
	window = round_trip(&c, after);
	for (int i = 0; i < 3; i++) {
		sample(&c, 1, BASE);
		sample(&c, 1, after);
	}
	expect_hold(&c, window, after, "reordered step");
}

// One packet is 2 s late, in a 5 s window of `others` more.
static void spike(const struct test_peer *peer, int others)
{
	long window = 0;
	struct test_conn c = grown(peer, &window);
	sample(&c, 1, BASE + 2 * SECOND);
	for (int i = 0; i < others; i++)
		sample(&c, 1, BASE);
	expect_hold(&c, window, BASE, others ? "spike" : "lone spike");
}

// The path stalls for 10 s: the first packet through it is 10 s late, and each
// one after it 1 s less.
static void stall(const struct test_peer *peer)
{
	long window = 0;
	struct test_conn c = grown(peer, &window);
	test_now_ms += 5000;
	for (uint32_t late = 10; late > 0; late--)
		window = round_trip(&c, BASE + late * SECOND);
	expect_hold(&c, window, BASE, "stall");
}

// The peer's clock runs `percent` slow: its delay falls by that part of the time. The window takes
// a few KB per round trip, so this needs as many of them as a transfer has.
static void slow_clock(const struct test_peer *peer, uint32_t percent, int target_us)
{
	long window = 0;
	struct test_conn c = grown(peer, &window);
	test_expect(utp_setsockopt(c.s, UTP_TARGET_DELAY, target_us) == 0, "set the delay target");
	long after = window;
	for (uint32_t ms = 100; ms <= 120000; ms += 100) {
		test_now_ms += 90; // round_trip() adds 10
		after = round_trip(&c, BASE - ms * 10 * percent);
	}
	test_expect(after < window / 2, "%s: a clock %u %% slow holds the window down (%ld to %ld bytes)",
		peer->name, (unsigned)percent, window, after);
	utp_destroy(c.ctx);
}

static void check(const struct test_peer *peer)
{
	// Deltas from the first sample: the widest upwards, the widest downwards,
	// and two windows of opposite sign, whose difference is the clock drift.
	static const uint32_t cases[][3] = {
		{ 0x7fffffffu, 0x7fffffffu, 0x7fffffffu },
		{ 0x80000000u, 0x80000000u, 0x80000000u },
		{ 0x70000000u, 0x90000000u, 0x70000000u },
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		struct test_conn c = test_connected(peer, UDP_MTU, 0, 1000);
		sample(&c, 6000, BASE);
		for (int j = 0; j < 3; j++)
			sample(&c, 6000, BASE + cases[i][j]);
		test_expect(utp_write(c.s, test_data, 10) == 10,
			"case %zu: the connection takes a write", i);
		utp_destroy(c.ctx);
	}

	// 10 s; more than INT_MAX / 4; near the most that a sample can move
	static const uint32_t steps[] = { 10 * SECOND, INT_MAX / 3, 0x70000000u };
	for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
		clock_step(peer, 0 - steps[i]);
		clock_step(peer, steps[i]);
	}
	spike(peer, 100);
	spike(peer, 0);
	stall(peer);
	slow_clock(peer, 10, LOW_TARGET);
	slow_clock(peer, 40, 100000);
}

int main(void)
{
	return test_each_family(check);
}
