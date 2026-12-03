#include "utp_test.h"

#include <string.h>

enum { UDP_MTU = 1452, FLIGHT = 5 };

struct flight {
	utp_context *ctx;
	byte syn[20];
	uint16 first, last;
};

// A connection whose SYN has seq_nr `seq`, with FLIGHT or more DATA packets
// unacked. utp_write() sends only what the window allows, so ACK each
// flight until one is that large.
static struct flight send_flight(uint16 seq)
{
	struct flight f;
	f.ctx = test_context(UDP_MTU);
	test_set_random(f.ctx, (uint32)seq - 1); // conn_seed, then the SYN's seq_nr
	utp_socket *s = test_connect(f.ctx, &test_ipv4);
	memcpy(f.syn, test_sent, sizeof f.syn);
	test_receive_ack(f.ctx, &test_ipv4, f.syn, seq);

	size_t sent = 0;
	for (int round = 0; round < 50; round++) {
		size_t before = test_sent_count;
		(void)utp_write(s, test_data, sizeof test_data);
		sent = test_sent_count - before;
		if (sent >= FLIGHT) break;
		test_now_ms += 10;
		test_receive_ack(f.ctx, &test_ipv4, f.syn, test_seq_of(test_sent));
	}
	test_expect(sent >= FLIGHT, "SYN %u: a flight of %d packets, got %zu",
		(unsigned)seq, FLIGHT, sent);
	f.last = test_seq_of(test_sent);
	f.first = (uint16)(f.last - sent + 1);
	return f;
}

// The peer ACKs the packet before the flight and selectively ACKs the three
// after its first: the first is lost (DUPLICATE_ACKS_BEFORE_RESEND).
static void sack_three_after_first(const struct flight *f)
{
	const uint16 ack_nr = (uint16)(f->first - 1);
	const uint32 sack = test_sack_bit(ack_nr, (uint16)(f->first + 1)) |
		test_sack_bit(ack_nr, (uint16)(f->first + 2)) |
		test_sack_bit(ack_nr, (uint16)(f->first + 3));
	test_now_ms += 10;
	test_receive_sack(f->ctx, &test_ipv4, f->syn, ack_nr, sack);
}

// Let the flight time out: the timeout resends its first packet.
static void time_out(const struct flight *f, uint16 seq)
{
	const size_t before = test_sent_count;
	for (int i = 0; i < 10 && test_sent_count == before; i++) {
		test_now_ms += 1000;
		utp_check_timeouts(f->ctx);
	}
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == f->first,
		"SYN %u: timeout resends packet %u, got %zu sends, last %u",
		(unsigned)seq, (unsigned)f->first, test_sent_count - before,
		(unsigned)test_seq_of(test_sent));
}

// A selective ACK of three packets after a lost one resends the lost one
// at once, with no timeout.
static void check_sack_resend(uint16 seq)
{
	struct flight f = send_flight(seq);
	const size_t before = test_sent_count;
	sack_three_after_first(&f);
	test_expect(test_sent_count == before + 1 && test_seq_of(test_sent) == f.first,
		"SYN %u: lost packet %u resent at once, got %zu sends, last %u",
		(unsigned)seq, (unsigned)f.first, test_sent_count - before,
		(unsigned)test_seq_of(test_sent));
	utp_destroy(f.ctx);
}

// After a timeout, each ACK inside the timed-out flight resends the next
// packet of it (fast timeout-retry).
static void check_timeout_resend(uint16 seq)
{
	struct flight f = send_flight(seq);
	time_out(&f, seq);

	// A duplicate ACK of the packet before the flight acknowledges nothing:
	// the timeout already resent the oldest packet, so nothing goes out.
	size_t before = test_sent_count;
	test_now_ms += 10;
	test_receive_ack(f.ctx, &test_ipv4, f.syn, (uint16)(f.first - 1));
	test_expect(test_sent_count == before, "SYN %u: duplicate ACK resends nothing, got %zu sends",
		(unsigned)seq, test_sent_count - before);
	before = test_sent_count;
	test_now_ms += 10;
	test_receive_ack(f.ctx, &test_ipv4, f.syn, f.first);
	test_expect(test_sent_count == before + 1 &&
		test_seq_of(test_sent) == (uint16)(f.first + 1),
		"SYN %u: ACK of %u resends packet %u, got %zu sends, last %u",
		(unsigned)seq, (unsigned)f.first, (unsigned)(uint16)(f.first + 1),
		test_sent_count - before, (unsigned)test_seq_of(test_sent));
	utp_destroy(f.ctx);
}

// A selective ACK the peer sent before the timeout's resend reached it does
// not resend the oldest packet a second time.
static void check_timeout_sack(uint16 seq)
{
	struct flight f = send_flight(seq);
	time_out(&f, seq);
	const size_t before = test_sent_count;
	sack_three_after_first(&f);
	test_expect(test_sent_count == before,
		"SYN %u: SACK sent before the resend arrived resends nothing, got %zu sends, last %u",
		(unsigned)seq, test_sent_count - before, (unsigned)test_seq_of(test_sent));
	utp_destroy(f.ctx);
}

int main(void)
{
	check_sack_resend(100);   // near 1: worked before the fix
	check_sack_resend(40000); // more than half the seq_nr space from 1
	check_timeout_resend(100);
	check_timeout_resend(40000);
	check_timeout_sack(100);
	check_timeout_sack(40000);

	// The flight's seq_nrs wrap to zero.
	struct flight f = send_flight(65530);
	test_expect(f.first > f.last, "SYN 65530: flight %u..%u wraps",
		(unsigned)f.first, (unsigned)f.last);
	utp_destroy(f.ctx);
	check_sack_resend(65530);
	check_timeout_resend(65530);
	check_timeout_sack(65530);
	return test_result();
}
