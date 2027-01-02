/*
 * The advertised receive window is UTP_RCVBUF less the unread bytes and the bytes in the reorder
 * buffer. A sender does not count SACKed packets as in flight: if the window counted their bytes
 * as free, it would send more than UTP_RCVBUF has room for once the missing packet arrives.
 */
#include "utp_test.h"

enum { ID = 0x2000, SEQ = 1000, RCVBUF = 1000, HOLE = 200, HELD = 400 };

static size_t app_buffered;

static uint64_t on_get_rbuf(utp_callback_arguments *a)
{
	(void)a;
	return app_buffered;
}

static uint64_t on_read(utp_callback_arguments *a)
{
	app_buffered += a->len;
	return 0;
}

static void expect_ack(struct test_conn *c, const char *what, uint16_t ack, uint32_t sack,
	uint32_t window)
{
	int const acked = test_flush_ack(c);
	test_expect(acked && test_ack_of(test_sent) == ack && test_sack_of_sent(NULL) == sack
		&& test_wnd_size_of(test_sent) == window,
		"%s, %s: ack %u sack 0x%x wnd %u (want %u 0x%x %u)", c->peer->name, what,
		test_ack_of(test_sent), (unsigned)test_sack_of_sent(NULL), test_wnd_size_of(test_sent),
		ack, (unsigned)sack, window);
}

static void check_held_window(const struct test_peer *peer)
{
	struct test_conn c = test_accept(peer, ID, SEQ);
	app_buffered = 0;
	utp_set_callback(c.ctx, UTP_GET_READ_BUFFER_SIZE, on_get_rbuf);
	utp_set_callback(c.ctx, UTP_ON_READ, on_read);
	test_expect(utp_setsockopt(c.s, UTP_RCVBUF, RCVBUF) == 0, "%s: UTP_RCVBUF", peer->name);

	// SEQ + 1 is lost.
	test_send_seq(&c, SEQ + 2, HELD);
	expect_ack(&c, "one held", SEQ, 0x1, RCVBUF - HELD);
	test_send_seq(&c, SEQ + 3, HELD);
	expect_ack(&c, "two held", SEQ, 0x3, RCVBUF - 2 * HELD);

	// The resend takes the room that is left: nothing the window allowed is dropped.
	test_send_seq(&c, SEQ + 1, HOLE);
	expect_ack(&c, "hole filled", SEQ + 3, 0, 0);
	test_expect(app_buffered == RCVBUF, "%s: %zu bytes read (want %d)", peer->name, app_buffered,
		RCVBUF);

	app_buffered = 0;
	utp_read_drained(c.s);
	test_expect(test_wnd_size_of(test_sent) == RCVBUF, "%s: window %u after the drain (want %d)",
		peer->name, test_wnd_size_of(test_sent), RCVBUF);
	utp_destroy(c.ctx);
}

int main(void)
{
	return test_each_family(check_held_window);
}
