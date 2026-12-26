// The order of the steps in one received packet.
#include "utp_test.h"

#include <string.h>

// The delay estimate is capped at the round trip of the packets an ACK acks, also
// of the packets that only its selective ACK acks.
static void check_delay_cap_from_sack(const struct test_peer *peer)
{
	struct test_conn c = test_connected(peer, 1452, 10, 1000);
	uint16 first;
	// three round trips at a 1 ms one-way delay: the delay base
	for (int i = 0; i < 3; i++) test_conn_round_trip(&c, 10, 1000);
	test_conn_fill(&c, &first);
	// The peer selectively acks the second packet 10 ms later, with 101 ms of delay.
	// Three such samples fill the current-delay history and cap it; the fourth shows the cap.
	for (int i = 0; i < 4; i++) {
		test_now_ms += 10;
		struct test_pkt p = test_conn_pkt(&c, TEST_ST_STATE, c.peer_seq);
		p.ack_nr = (uint16)(first - 1);
		p.reply_micro = 101000;
		p.sack = test_sack_bit((uint16)(first - 1), (uint16)(first + 1 + i));
		p.sack_len = 4;
		test_receive_pkt(c.ctx, c.peer, &p);
	}
	uint32 ours = 0, theirs = 0, age = 0;
	utp_get_delays(c.s, &ours, &theirs, &age);
	test_expect(ours <= 50000, "%s: delay capped at the round trip (%u us)", peer->name, ours);
	utp_destroy(c.ctx);
}

static struct test_conn reuse_c;
static byte reuse_buf[TEST_HEADER + 5]; // the application's one receive buffer
static int reused;

static void put16(byte *p, uint32 v) { p[0] = (byte)(v >> 8); p[1] = (byte)v; }
static void put32(byte *p, uint32 v) { put16(p, v >> 16); put16(p + 2, v); }

static void put_header(const struct test_pkt *p)
{
	reuse_buf[0] = (byte)(p->type << 4 | 1);
	reuse_buf[1] = 0;
	put16(reuse_buf + 2, p->conn_id);
	put32(reuse_buf + 4, p->tv_usec);
	put32(reuse_buf + 8, p->reply_micro);
	put32(reuse_buf + 12, p->window);
	put16(reuse_buf + 16, p->seq_nr);
	put16(reuse_buf + 18, p->ack_nr);
}

// From a callback of the first packet: DATA past a missing packet, in the same buffer.
static void receive_in_callback(utp_socket *s, int state)
{
	(void)s;
	(void)state;
	if (reused++) return;
	struct test_pkt p = test_conn_pkt(&reuse_c, TEST_ST_DATA, (uint16)(reuse_c.peer_seq + 1));
	put_header(&p);
	memset(reuse_buf + TEST_HEADER, 'q', 5);
	test_receive(reuse_c.ctx, reuse_c.peer, reuse_buf, TEST_HEADER + 5);
}

// The fields of a packet are read before the callbacks: an application may receive
// the next packet into the same buffer from one of them.
static void check_reused_buffer(const struct test_peer *peer)
{
	reuse_c = test_connected(peer, 1452, 10, 1000);
	uint16 first;
	test_conn_fill(&reuse_c, &first);
	test_now_ms += 10;
	// a STATE that acks the first packet, and so makes the socket writable
	struct test_pkt p = test_conn_pkt(&reuse_c, TEST_ST_STATE, reuse_c.peer_seq);
	p.ack_nr = first;
	put_header(&p);
	reused = 0;
	test_on_state = receive_in_callback;
	test_receive(reuse_c.ctx, reuse_c.peer, reuse_buf, TEST_HEADER);
	test_on_state = NULL;
	test_expect(reused > 0, "%s: a callback received the second packet", peer->name);
	utp_issue_deferred_acks(reuse_c.ctx);
	test_expect(test_ack_of(test_sent) == (uint16)(reuse_c.peer_seq - 1) && test_read_len == 0,
		"%s: nothing past the missing packet is read (ack_nr %u, %zu bytes)", peer->name,
		test_ack_of(test_sent), test_read_len);
	utp_destroy(reuse_c.ctx);
}

static void checks(const struct test_peer *peer)
{
	check_delay_cap_from_sack(peer);
	check_reused_buffer(peer);
}

int main(void)
{
	return test_each_family(checks);
}
