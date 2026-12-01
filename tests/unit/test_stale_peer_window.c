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

// A packet from the peer on the connection whose SYN is `syn`, with the
// peer's timestamp `usec`; a DATA packet carries one byte. The harness's
// STATE packets take the timestamp from test_now_ms, which also drives our
// own clock.
enum { ST_DATA = 0, ST_STATE = 2 };
struct peer_pkt { int type; uint16 seq, ack; uint32 window, usec, sack; };
static void put_be(byte *p, uint32 v, int n)
{
	for (int i = 0; i < n; i++) p[i] = (byte)(v >> 8 * (n - 1 - i));
}
static void receive(utp_context *ctx, const byte *syn, struct peer_pkt p)
{
	// BEP 29 header fields, by byte offset
	enum { TYPE_VER = 0, EXT = 1, CONN_ID = 2, TV_USEC = 4, REPLY_MICRO = 8,
		WINDOW = 12, SEQ_NR = 16, ACK_NR = 18 };
	byte b[HEADER + 6 + 1] = { [TYPE_VER] = (byte)(p.type << 4 | 1) };
	memcpy(b + CONN_ID, syn + CONN_ID, 2);
	put_be(b + TV_USEC, p.usec, 4);
	put_be(b + REPLY_MICRO, 1000, 4);
	put_be(b + WINDOW, p.window, 4);
	put_be(b + SEQ_NR, p.seq, 2);
	put_be(b + ACK_NR, p.ack, 2);
	size_t len = HEADER;
	if (p.sack) {
		b[EXT] = 1; // selective ACK: no next extension, 4 bytes of bits
		b[len++] = 0;
		b[len++] = 4;
		// the bitmask goes out least significant byte first
		for (int i = 0; i < 4; i++) b[len + i] = (byte)(p.sack >> 8 * i);
		len += 4;
	}
	if (p.type == ST_DATA) b[len++] = 'x';
	test_receive(ctx, &test_ipv4, b, len);
}

static void stale_data_packet(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connected(ctx, syn);
	uint16 const ack = test_seq_of(syn);

	// The harness's STATE packets carry seq_nr 100, so the peer's next DATA
	// is 100. Leave a gap there, so both later packets stay in the reorder
	// buffer. The replay of 101 carries the earlier open window.
	struct peer_pkt const old = { ST_DATA, 101, ack, 64 * 1024, 0, 0 };
	struct peer_pkt const current = { ST_DATA, 102, ack, 0, 0, 0 };
	receive(ctx, syn, old);
	receive(ctx, syn, current);
	receive(ctx, syn, old);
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

static size_t read_buffered;
static uint64 on_get_read_buffer_size(utp_callback_arguments *a) { (void)a; return read_buffered; }
static uint32 window_of(const byte *pkt)
{
	return (uint32)pkt[12] << 24 | (uint32)pkt[13] << 16 | (uint32)pkt[14] << 8 | pkt[15];
}

// A resend advertises our receive window as it is now, not as it was when
// the packet was built: a peer may take the window from any packet.
static void resend_advertises_current_window(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	utp_set_callback(ctx, UTP_GET_READ_BUFFER_SIZE, on_get_read_buffer_size);
	read_buffered = 0;
	byte syn[HEADER];
	utp_socket *s = connected(ctx, syn);
	int const rcvbuf = utp_getsockopt(s, UTP_RCVBUF);

	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE &&
		window_of(test_sent) == (uint32)rcvbuf, "the first send advertises the whole buffer");
	uint16 const seq = test_seq_of(test_sent);

	// The application stops reading; the packet is lost and times out.
	read_buffered = (size_t)rcvbuf - 1000;
	size_t const before = test_sent_count;
	// well past the RTO, which is 3 s at most here
	test_now_ms += 10000;
	utp_check_timeouts(ctx);
	test_expect(test_sent_count > before && test_seq_of(test_sent) == seq &&
		window_of(test_sent) == 1000,
		"the resend advertises the current window: %u (want 1000)", window_of(test_sent));

	utp_destroy(ctx);
}

// Two SACKs with the same ack_nr, swapped by the network: the older one
// carries the window from before the peer buffered more out-of-order data.
static void reordered_sack(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	byte syn[HEADER];
	utp_socket *s = connected(ctx, syn);
	uint16 acked = test_seq_of(syn);
	// grow the congestion window past three packets
	for (int round = 0; round < 10; round++) {
		(void)utp_write(s, test_data, DATA_SIZE);
		test_now_ms += 10;
		acked = test_seq_of(test_sent);
		test_receive_ack(ctx, &test_ipv4, syn, acked);
	}

	test_expect(utp_write(s, test_data, 3 * DATA_SIZE) == 3 * DATA_SIZE,
		"three packets go out");
	// The first packet is lost. The peer SACKs the second, then the third,
	// with less room each time. Its 32-bit clock wraps between the two.
	uint32 const bit2 = test_sack_bit(acked, (uint16)(acked + 2));
	uint32 const bit3 = test_sack_bit(acked, (uint16)(acked + 3));
	uint32 const before_wrap = 0xffffff00, after_wrap = 0x100;
	receive(ctx, syn, (struct peer_pkt){ ST_STATE, 100, acked, DATA_SIZE, after_wrap, bit2 | bit3 });
	size_t const before = test_sent_count;
	test_expect(utp_write(s, test_data, DATA_SIZE) == 0 && test_sent_count == before,
		"a window of one packet, with one in flight, holds back the next");
	receive(ctx, syn, (struct peer_pkt){ ST_STATE, 100, acked, 1 << 20, before_wrap, bit2 });
	test_expect(utp_write(s, test_data, DATA_SIZE) == 0 && test_sent_count == before,
		"an older SACK with the same ack_nr, sent before the clock wrapped, cannot reopen the window");

	// The window can come from a DATA packet, too: a SACK sent before it
	// is just as old.
	receive(ctx, syn, (struct peer_pkt){ ST_DATA, 101, acked, DATA_SIZE, after_wrap + 2000, 0 });
	receive(ctx, syn, (struct peer_pkt){ ST_STATE, 100, acked, 1 << 20, after_wrap + 1000, bit2 | bit3 });
	test_expect(utp_write(s, test_data, DATA_SIZE) == 0 && test_sent_count == before,
		"a SACK older than the DATA packet the window came from cannot reopen the window");

	// After 71.6 minutes the clock has wrapped again, and a newer ACK looks
	// more than 1 s older.
	receive(ctx, syn, (struct peer_pkt){ ST_STATE, 100, acked, 1 << 20, after_wrap - 2000000, bit2 | bit3 });
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE && test_sent_count == before + 1,
		"an ACK more than 1 s behind is newer, and reopens the window");

	utp_destroy(ctx);
}

int main(void)
{
	stale_data_packet();
	keepalive_reopens_window();
	resend_advertises_current_window();
	reordered_sack();
	return test_result();
}
