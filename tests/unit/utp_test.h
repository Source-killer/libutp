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

// The last packet libutp sent, and the last one it sent with
// UTP_UDP_DONTFRAG (an MTU probe).
extern byte test_sent[2048];
extern size_t test_sent_len;
extern byte test_dontfrag[2048];
extern size_t test_dontfrag_len;

// A peer address, by family.
struct test_peer {
	const char *name;
	struct sockaddr_storage ss;
	socklen_t len;
};
extern struct test_peer test_ipv4, test_ipv6, test_v4_mapped;

// MTU search state from the last "MTU [<tag>]" log line.
struct test_mtu {
	int seen;
	int floor, ceiling, current;
};

// A context with the fake callbacks and UTP_LOG_MTU on; resets the inputs
// to a UDP MTU of `udp_mtu` and a clock of 1000 ms.
utp_context *test_context(uint64 udp_mtu);

// A socket connecting to `peer`; test_sent holds its SYN.
utp_socket *test_connect(utp_context *ctx, const struct test_peer *peer);

// Hand `len` bytes to libutp as a datagram from `peer`.
void test_receive(utp_context *ctx, const struct test_peer *peer, const byte *buf, size_t len);

// The last "MTU [<tag>]" line logged since test_context(), e.g. "RESET".
struct test_mtu test_last_mtu(const char *tag);

// Report one check; -1 means "any value".
void test_expect_mtu(const char *what, const struct test_peer *peer, const char *tag,
	int floor, int ceiling, int current);
void test_expect(int ok, const char *format, ...);

// Exit status for main(): 1 if any check failed.
int test_result(void);

#endif
