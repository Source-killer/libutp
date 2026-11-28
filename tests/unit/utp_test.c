/*
 * Helpers for libutp's unit tests; see utp_test.h.
 */
#include "utp_test.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64 test_udp_mtu;
uint64 test_now_ms;
byte test_sent[2048];
size_t test_sent_len;
byte test_dontfrag[2048];
size_t test_dontfrag_len;
struct test_peer test_ipv4, test_ipv6, test_v4_mapped;

static char mtu_lines[32][128];
static size_t mtu_line_count;
static int failures;

static uint64 on_sendto(utp_callback_arguments *a)
{
	test_sent_len = a->len < sizeof test_sent ? a->len : sizeof test_sent;
	memcpy(test_sent, a->buf, test_sent_len);
	if (a->flags & UTP_UDP_DONTFRAG) {
		test_dontfrag_len = test_sent_len;
		memcpy(test_dontfrag, a->buf, test_sent_len);
	}
	return 0;
}

static uint64 on_log(utp_callback_arguments *a)
{
	const char *line = strstr((const char *)a->buf, "MTU [");
	if (line != NULL) {
		(void)snprintf(mtu_lines[mtu_line_count % 32], sizeof mtu_lines[0], "%s", line);
		mtu_line_count++;
	}
	return 0;
}

static uint64 on_get_udp_mtu(utp_callback_arguments *a) { (void)a; return test_udp_mtu; }
static uint64 on_get_milliseconds(utp_callback_arguments *a) { (void)a; return test_now_ms; }
static uint64 on_get_microseconds(utp_callback_arguments *a) { (void)a; return test_now_ms * 1000; }

// Documentation addresses (RFC 5737, RFC 3849); filled in by bytes, so no
// winsock call is needed before WSAStartup().
static void init_peers(void)
{
	static const byte v4[4] = { 192, 0, 2, 1 };
	static const byte v6[16] = { 0x20, 0x01, 0x0d, 0xb8, [15] = 1 };
	static const byte mapped[16] = { [10] = 0xff, 0xff, 192, 0, 2, 1 };
	struct sockaddr_in *sin = (struct sockaddr_in *)&test_ipv4.ss;
	struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&test_ipv6.ss;
	struct sockaddr_in6 *sin6_mapped = (struct sockaddr_in6 *)&test_v4_mapped.ss;

	test_ipv4.name = "IPv4";
	test_ipv4.len = sizeof *sin;
	sin->sin_family = AF_INET;
	sin->sin_port = 0x1a1a; // same in both byte orders
	memcpy(&sin->sin_addr, v4, sizeof v4);

	test_ipv6.name = "IPv6";
	test_ipv6.len = sizeof *sin6;
	sin6->sin6_family = AF_INET6;
	sin6->sin6_port = 0x1a1a;
	memcpy(&sin6->sin6_addr, v6, sizeof v6);

	// a dual-stack socket sees an IPv4 peer as v4-mapped IPv6
	test_v4_mapped = test_ipv6;
	test_v4_mapped.name = "v4-mapped";
	memcpy(&sin6_mapped->sin6_addr, mapped, sizeof mapped);
}

utp_context *test_context(uint64 udp_mtu)
{
	static int once;
	if (!once) {
		once = 1;
		// unbuffered, so the lines before a failed assert() are not lost;
		// only before the first output, as C requires
		(void)setvbuf(stdout, NULL, _IONBF, 0);
		init_peers();
	}
	utp_context *ctx = utp_init(2);
	utp_set_callback(ctx, UTP_SENDTO, on_sendto);
	utp_set_callback(ctx, UTP_LOG, on_log);
	utp_set_callback(ctx, UTP_GET_UDP_MTU, on_get_udp_mtu);
	utp_set_callback(ctx, UTP_GET_MILLISECONDS, on_get_milliseconds);
	utp_set_callback(ctx, UTP_GET_MICROSECONDS, on_get_microseconds);
	utp_context_set_option(ctx, UTP_LOG_MTU, 1);
	test_udp_mtu = udp_mtu;
	test_now_ms = 1000;
	test_sent_len = 0;
	test_dontfrag_len = 0;
	mtu_line_count = 0;
	return ctx;
}

utp_socket *test_connect(utp_context *ctx, const struct test_peer *peer)
{
	utp_socket *s = utp_create_socket(ctx);
	utp_connect(s, (const struct sockaddr *)&peer->ss, peer->len);
	return s;
}

void test_receive(utp_context *ctx, const struct test_peer *peer, const byte *buf, size_t len)
{
	(void)utp_process_udp(ctx, buf, len, (const struct sockaddr *)&peer->ss, peer->len);
}

static int field(const char *line, const char *name)
{
	const char *p = strstr(line, name);
	return p ? (int)strtol(p + strlen(name), NULL, 10) : -1;
}

struct test_mtu test_last_mtu(const char *tag)
{
	struct test_mtu m = { 0, -1, -1, -1 };
	char prefix[32];
	(void)snprintf(prefix, sizeof prefix, "MTU [%s]", tag);
	size_t const first = mtu_line_count > 32 ? mtu_line_count - 32 : 0;
	for (size_t i = mtu_line_count; i-- > first;) {
		const char *line = mtu_lines[i % 32];
		if (strncmp(line, prefix, strlen(prefix)) == 0) {
			m.seen = 1;
			m.floor = field(line, "floor:");
			m.ceiling = field(line, "ceiling:");
			m.current = field(line, "current:");
			break;
		}
	}
	return m;
}

void test_expect(int ok, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	printf("%s ", ok ? "ok  " : "FAIL");
	vprintf(format, args);
	printf("\n");
	va_end(args);
	if (!ok) failures++;
}

void test_expect_mtu(const char *what, const struct test_peer *peer, const char *tag,
	int floor, int ceiling, int current)
{
	struct test_mtu const m = test_last_mtu(tag);
	int const ok = m.seen && m.floor <= m.ceiling
		&& (floor < 0 || m.floor == floor)
		&& (ceiling < 0 || m.ceiling == ceiling)
		&& (current < 0 || m.current == current);
	test_expect(ok, "%s %s: [%s] floor:%d ceiling:%d current:%d (want %d %d %d)",
		what, peer->name, tag, m.floor, m.ceiling, m.current, floor, ceiling, current);
}

int test_result(void)
{
	return failures ? 1 : 0;
}
