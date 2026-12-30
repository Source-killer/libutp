// A bad argument to an API function, or a call in the wrong socket state, returns an
// error. A debug build does not abort.
#include "utp_test.h"

#define EXPECT(cond) test_expect(cond, "line %d: %s", __LINE__, #cond)

static void no_context(void)
{
	uint8_t buf[1] = { 0 };
	// test_context() unbuffers stdout and initializes test_ipv4 before any output.
	utp_context *ctx = test_context(1452);
	const struct sockaddr *addr = (const struct sockaddr *)&test_ipv4.ss;
	utp_icmp_report report = { 0 };

	EXPECT(utp_init(1) == NULL);
	utp_destroy(NULL);
	utp_set_callback(NULL, UTP_SENDTO, NULL);
	EXPECT(utp_context_set_userdata(NULL, buf) == NULL);
	EXPECT(utp_context_get_userdata(NULL) == NULL);
	EXPECT(utp_context_set_time(NULL, 1, 1) == 0);
	EXPECT(utp_context_hold_time(NULL) == 0);
	utp_context_clear_time(NULL);
	EXPECT(utp_get_context_stats(NULL) == NULL);
	EXPECT(utp_context_set_option(NULL, UTP_LOG_NORMAL, 1) == -1);
	EXPECT(utp_context_get_option(NULL, UTP_LOG_NORMAL) == -1);
	utp_check_timeouts(NULL);
	utp_issue_deferred_acks(NULL);
	EXPECT(utp_create_socket(NULL) == NULL);

	EXPECT(utp_process_udp(NULL, buf, sizeof buf, addr, test_ipv4.len) == 0);
	EXPECT(utp_process_udp(ctx, NULL, sizeof buf, addr, test_ipv4.len) == 0);
	EXPECT(utp_process_udp(ctx, buf, sizeof buf, NULL, 0) == 0);
	EXPECT(utp_process_icmp_error(NULL, buf, sizeof buf, addr, test_ipv4.len) == 0);
	EXPECT(utp_process_icmp_error(ctx, NULL, sizeof buf, addr, test_ipv4.len) == 0);
	EXPECT(utp_process_icmp_error(ctx, buf, sizeof buf, NULL, 0) == 0);
	EXPECT(utp_process_icmp_fragmentation(NULL, buf, sizeof buf, addr, test_ipv4.len, 1400) == 0);
	report.buffer = buf;
	report.len = sizeof buf;
	EXPECT(utp_process_icmp(ctx, &report) == 0);
	utp_destroy(ctx);
}

static void no_socket(void)
{
	uint8_t buf[1] = { 0 };
	struct utp_iovec iov = { buf, sizeof buf };
	struct sockaddr_storage ss;
	socklen_t len = sizeof ss;

	EXPECT(utp_set_userdata(NULL, buf) == NULL);
	EXPECT(utp_get_userdata(NULL) == NULL);
	EXPECT(utp_get_context(NULL) == NULL);
	EXPECT(utp_get_stats(NULL) == NULL);
	EXPECT(utp_setsockopt(NULL, UTP_SNDBUF, 1) == -1);
	EXPECT(utp_getsockopt(NULL, UTP_SNDBUF) == -1);
	EXPECT(utp_connect(NULL, (const struct sockaddr *)&test_ipv4.ss, test_ipv4.len) == -1);
	EXPECT(utp_getpeername(NULL, (struct sockaddr *)&ss, &len) == -1);
	EXPECT(utp_get_delays(NULL, NULL, NULL, NULL) == -1);
	EXPECT(utp_get_rtt(NULL, NULL) == -1);
	EXPECT(utp_write(NULL, buf, sizeof buf) == -1);
	EXPECT(utp_writev(NULL, &iov, 1) == -1);
	EXPECT(utp_write_ref(NULL, 1) == -1);
	EXPECT(utp_write_ref_acked(NULL) == 0);
	EXPECT(utp_write_ref_copy(NULL, &iov, 1) == -1);
	utp_read_drained(NULL);
	utp_close(NULL);
}

static void wrong_state(void)
{
	struct sockaddr_storage ss;
	socklen_t len = sizeof ss;
	uint32_t ours = 1, theirs = 1, age = 1;
	uint8_t buf[1] = { 0 };
	struct utp_iovec iov = { buf, sizeof buf };

	utp_context *ctx = test_context(1452);
	utp_socket *s = utp_create_socket(ctx);
	EXPECT(utp_writev(s, &iov, 0) == -1);
	EXPECT(utp_writev(s, NULL, 1) == -1);
	EXPECT(utp_getpeername(s, (struct sockaddr *)&ss, &len) == -1);
	EXPECT(utp_get_delays(s, &ours, &theirs, &age) == -1);
	EXPECT(ours == 0 && theirs == 0 && age == 0);
	utp_read_drained(s);
	EXPECT(test_sent_count == 0);
	utp_close(s);

	utp_socket *conn = test_connect(ctx, &test_ipv4);
	EXPECT(utp_getpeername(conn, NULL, &len) == -1);
	EXPECT(utp_getpeername(conn, (struct sockaddr *)&ss, NULL) == -1);
	utp_destroy(ctx);
}

int main(void)
{
	no_context();
	no_socket();
	wrong_state();
	return test_result();
}
