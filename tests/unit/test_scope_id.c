// A link-local IPv6 address names a peer only together with its scope ID, the
// interface: libutp keeps both. Other IPv6 addresses name their peer alone.
#include "utp_test.h"

#include <string.h>

static struct sockaddr_in6 sent_to;

static void keep_address(utp_callback_arguments *a)
{
	memcpy(&sent_to, a->address, sizeof sent_to); // every peer here is IPv6
}

// test_ipv6's address and port with the scope ID `scope`; fe80::1 if `link_local`
static struct test_peer scoped_peer(int link_local, unsigned scope)
{
	struct test_peer peer = test_ipv6;
	struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&peer.ss;
	if (link_local) {
		peer.name = "link-local";
		memset(&sin6->sin6_addr, 0, sizeof sin6->sin6_addr);
		sin6->sin6_addr.s6_addr[0] = 0xfe;
		sin6->sin6_addr.s6_addr[1] = 0x80;
		sin6->sin6_addr.s6_addr[15] = 1;
	}
	sin6->sin6_scope_id = scope;
	return peer;
}

static utp_context *new_context(void)
{
	utp_context *ctx = test_context(1452);
	test_track(ctx);
	test_sendto_hook = keep_address;
	return ctx;
}

// The SYN-ACK to the SYN in test_sent
static struct test_pkt syn_ack(void)
{
	return test_pkt(TEST_ST_STATE, test_conn_id_of(test_sent), 100, test_seq_of(test_sent));
}

static void check_connect(void)
{
	utp_context *ctx = new_context();
	struct test_peer const peer = scoped_peer(1, 2), other = scoped_peer(1, 3);
	utp_socket *s = test_connect(ctx, &peer);
	test_expect(sent_to.sin6_scope_id == 2, "SYN goes to scope 2, got %u",
		(unsigned)sent_to.sin6_scope_id);
	struct test_pkt const reply = syn_ack();

	struct sockaddr_storage name;
	socklen_t len = sizeof name;
	test_expect(utp_getpeername(s, (struct sockaddr *)&name, &len) == 0 &&
		((struct sockaddr_in6 *)&name)->sin6_scope_id == 2, "getpeername gives scope 2");

	// the same address on another interface is another host: it gets a RST
	test_receive_pkt(ctx, &other, &reply);
	test_expect(test_on_connect == 0, "SYN-ACK from scope 3 does not connect");
	test_expect(test_type_of(test_sent) == TEST_ST_RESET && sent_to.sin6_scope_id == 3,
		"RST goes to scope 3, got packet type %d to scope %u", test_type_of(test_sent),
		(unsigned)sent_to.sin6_scope_id);

	test_receive_pkt(ctx, &peer, &reply);
	test_expect(test_on_connect == 1, "SYN-ACK from scope 2 connects");
	utp_destroy(ctx);
}

static void check_accept(void)
{
	utp_context *ctx = new_context();
	struct test_pkt const syn = test_pkt(TEST_ST_SYN, 1000, 1, 0);
	for (unsigned scope = 2; scope <= 3; ++scope) {
		struct test_peer const peer = scoped_peer(1, scope);
		test_receive_pkt(ctx, &peer, &syn);
		test_expect(test_accept_count == (int)scope - 1 && sent_to.sin6_scope_id == scope,
			"SYN on scope %u opens its own connection", scope);
	}
	utp_destroy(ctx);
}

// The scope ID of a global address means nothing: the application may leave one
// in it, and recvfrom() gives 0.
static void check_global(void)
{
	utp_context *ctx = new_context();
	struct test_peer const to = scoped_peer(0, 2), from = scoped_peer(0, 0);
	(void)test_connect(ctx, &to);
	struct test_pkt const reply = syn_ack();
	test_receive_pkt(ctx, &from, &reply);
	test_expect(test_on_connect == 1, "a global peer connects whatever scope ID it was given");
	utp_destroy(ctx);
}

int main(void)
{
	check_connect();
	check_accept();
	check_global();
	return test_result();
}
