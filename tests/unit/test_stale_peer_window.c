#include "utp_test.h"

#include <string.h>

enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER };

// A socket connected to test_ipv4: its SYN goes to `syn`, and the peer acks it.
static utp_socket *connected(utp_context *ctx, byte *syn)
{
	utp_socket *s = test_connect(ctx, &test_ipv4);
	memcpy(syn, test_sent, HEADER);
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));
	return s;
}

static void stale_data_packet(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connected(ctx, syn);
	uint16 const ack = test_seq_of(syn);

	// Leave a gap at sequence 100, so both later packets stay in the
	// reorder buffer. The replay of 101 carries the earlier open window.
	byte old[] = { 1, 0, syn[2], syn[3], [13] = 1,
		[17] = 101, (byte)(ack >> 8), (byte)ack, 'x' };
	byte current[sizeof old];
	memcpy(current, old, sizeof current);
	current[13] = 0;
	current[17] = 102;
	test_receive(ctx, &test_ipv4, old, sizeof old);
	test_receive(ctx, &test_ipv4, current, sizeof current);
	test_receive(ctx, &test_ipv4, old, sizeof old);
	size_t const before = test_sent_count;
	test_expect(utp_write(s, test_data, DATA_SIZE) == 0 && test_sent_count == before,
		"an older DATA packet cannot reopen a zero receive window");

	test_receive_ack(ctx, &test_ipv4, syn, ack);
	size_t const reopened = test_sent_count;
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == reopened + 1 && test_sent_len == UDP_MTU,
		"a current STATE packet reopens the window");

	utp_destroy(ctx);
}

// A keepalive acks one packet less than the peer has (send_keep_alive()).
// When the ACK that opened the peer's window was lost, it is the only
// packet that tells us: the peer does not advertise the window again.
static void keepalive_reopens_window(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connected(ctx, syn);

	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "the first packet goes out");
	uint16 const last = test_seq_of(test_sent);
	// The peer's buffer is full: it acks all we sent, with room for less
	// than one packet. A non-zero window starts no zero-window timer.
	test_receive_state(ctx, &test_ipv4, syn, last, 100, 0);
	size_t const before = test_sent_count;
	test_expect(utp_write(s, test_data, DATA_SIZE) == 0 && test_sent_count == before,
		"a window of 100 bytes holds back a full packet");

	// The ACK that opens the window is lost. 29 s later the peer's
	// keepalive acks `last - 1`, with the open window.
	test_now_ms += 29000;
	utp_check_timeouts(ctx);
	test_receive_state(ctx, &test_ipv4, syn, (uint16)(last - 1), 1 << 20, 0);
	size_t const reopened = test_sent_count;
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		test_sent_count == reopened + 1,
		"a keepalive reopens a window lost with the peer's last ACK");

	utp_destroy(ctx);
}

int main(void)
{
	stale_data_packet();
	keepalive_reopens_window();
	return test_result();
}
