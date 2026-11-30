/*
 * Helpers for libutp's unit tests.
 *
 * A test drives libutp through its public API with fake callbacks: a clock
 * the test sets, a UDP MTU the test sets, and a sendto that keeps the last
 * packet sent. MTU search state is read back from the UTP_LOG_MTU lines.
 */
#ifndef UTP_TEST_H
#define UTP_TEST_H

#include <libutp/utp.h>

// Inputs the fake callbacks return.
extern uint64 test_udp_mtu;
extern uint64 test_now_ms;
// What UTP_GET_RANDOM returns, and so the seq_nr of the SYN that
// utp_connect() sends. 0, as test_context() sets it, gives libutp's default.
extern uint16 test_random;

// The last packet libutp sent, and the last one it sent with
// UTP_UDP_DONTFRAG (an MTU probe).
extern byte test_sent[2048];
extern size_t test_sent_len;
extern byte test_dontfrag[2048];
extern size_t test_dontfrag_len;

// Every packet sent since test_context(): how many, their bytes, and how
// many were sent with UTP_UDP_DONTFRAG.
extern size_t test_sent_count, test_sent_bytes, test_dontfrag_count;

// A peer address, by family.
struct test_peer {
	const char *name;
	struct sockaddr_storage ss;
	socklen_t len;
};
extern struct test_peer test_ipv4, test_ipv6, test_v4_mapped;

// Each peer, with the floor its MTU search starts at.
struct test_family {
	const struct test_peer *peer;
	int floor;
};
enum { TEST_FAMILIES = 3 };
extern const struct test_family test_families[TEST_FAMILIES];

// MTU search state from the last "MTU [<tag>]" log line.
struct test_mtu {
	int seen;
	int floor, ceiling, current;
};

// A context with the fake callbacks and UTP_LOG_MTU on; resets the inputs
// to a UDP MTU of `udp_mtu` and a clock of 1000 ms. A `udp_mtu` of 0 keeps
// libutp's default UTP_GET_UDP_MTU.
utp_context *test_context(uint64 udp_mtu);

// A socket connecting to `peer`; test_sent holds its SYN.
utp_socket *test_connect(utp_context *ctx, const struct test_peer *peer);

// Hand `len` bytes to libutp as a datagram from `peer`.
void test_receive(utp_context *ctx, const struct test_peer *peer, const byte *buf, size_t len);

// A STATE packet from `peer` on the connection whose SYN is `syn`: an ACK up
// to `ack_nr`, a receive window of `window` bytes, and a selective ACK of the
// packets in `sack` (bit i: seq_nr ack_nr + 2 + i; 0 for none). Its
// timestamps give our packets a steady 1 ms delay, so libutp's window grows.
void test_receive_state(utp_context *ctx, const struct test_peer *peer, const byte *syn,
	uint16 ack_nr, uint32 window, uint32 sack);

// The peer's side of a connection we opened. `syn` is the first 20 bytes
// of our SYN; seq_nrs and ACKs are taken from packets in test_sent.
uint16 test_seq_of(const byte *pkt);
// The receive window test_receive_ack() and test_receive_sack() advertise;
// test_context() sets it to 1 MiB.
extern uint32 test_peer_window;
void test_receive_ack(utp_context *ctx, const struct test_peer *peer, const byte *syn, uint16 ack_nr);
void test_receive_sack(utp_context *ctx, const struct test_peer *peer, const byte *syn,
	uint16 ack_nr, uint32 sack);
// The selective-ACK bit for `seq`, in a STATE packet that acks up to `ack_nr`.
uint32 test_sack_bit(uint16 ack_nr, uint16 seq);

// 64 KiB of 'x', for utp_write().
extern byte test_data[64 * 1024];

// Copy our SYN to `syn`, accept the connection, then write test_data and ACK
// everything sent until a probe goes out, 10 ms per round trip. Leaves the
// probe unacked; returns its seq_nr.
uint16 test_send_until_probe(utp_context *ctx, utp_socket *s, const struct test_peer *peer, byte *syn);

// A connection to `peer` with a probe in flight: test_context(udp_mtu),
// test_connect() and test_send_until_probe().
struct test_conn {
	utp_context *ctx;
	utp_socket *s;
	const struct test_peer *peer;
	byte syn[20];
	uint16 probe;
};
struct test_conn test_probe_out(const struct test_peer *peer, uint64 udp_mtu);
// test_receive_ack() on that connection.
void test_conn_ack(struct test_conn *c, uint16 ack_nr);

// The last "MTU [<tag>]" line logged since test_context(), e.g. "RESET".
struct test_mtu test_last_mtu(const char *tag);

// Report one check; -1 means "any value".
void test_expect_mtu(const char *what, const struct test_peer *peer, const char *tag,
	int floor, int ceiling, int current);
void test_expect(int ok, const char *format, ...);

// Exit status for main(): 1 if any check failed.
int test_result(void);

#endif
