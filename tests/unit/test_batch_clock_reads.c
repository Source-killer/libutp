#include "utp_test.h"

#include <string.h>

enum { HEADER = 20, UDP_MTU = 1452, DATA_SIZE = UDP_MTU - HEADER };

static unsigned ms_reads, us_reads, packets;
static int timestamps_match;

static uint64 on_ms(utp_callback_arguments *a)
{
	(void)a;
	++ms_reads;
	return test_now_ms;
}

static uint64 on_us(utp_callback_arguments *a)
{
	(void)a;
	++us_reads;
	return test_now_ms * 1000 + us_reads;
}

static uint64 on_send(utp_callback_arguments *a)
{
	uint32 const timestamp = (uint32)a->buf[4] << 24 | (uint32)a->buf[5] << 16 |
		(uint32)a->buf[6] << 8 | a->buf[7];
	++packets;
	timestamps_match &= timestamp == test_now_ms * 1000 + 1;
	return 0;
}

int main(void)
{
	utp_context *ctx = test_context(UDP_MTU);
	utp_socket *s = test_connect(ctx, &test_ipv4);
	byte syn[HEADER];
	memcpy(syn, test_sent, sizeof syn);
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(syn));
	test_expect(utp_write(s, test_data, DATA_SIZE) == DATA_SIZE, "send RTT sample");
	test_now_ms += 20;
	test_receive_ack(ctx, &test_ipv4, syn, test_seq_of(test_sent));

	utp_set_callback(ctx, UTP_GET_MILLISECONDS, on_ms);
	utp_set_callback(ctx, UTP_GET_MICROSECONDS, on_us);
	utp_set_callback(ctx, UTP_SENDTO, on_send);
	timestamps_match = 1;
	test_expect(utp_write(s, test_data, 2 * DATA_SIZE) == 2 * DATA_SIZE && packets == 2,
		"one write emits two packets");
	test_expect(ms_reads == 1 && us_reads == 1 && timestamps_match,
		"both packets share one clock sample (read counts: %u ms, %u us)", ms_reads, us_reads);

	utp_destroy(ctx);
	return test_result();
}
