// clock_gettime() in a strict C11 build; macOS hides CLOCK_MONOTONIC_RAW without the second
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE

#include "utp_test.h"

#include <time.h>

#ifndef WIN32
enum { UDP_MTU = 1472 };

#ifdef __APPLE__
#define DEFAULT_CLOCK CLOCK_MONOTONIC_RAW
#else
#define DEFAULT_CLOCK CLOCK_MONOTONIC
#endif

static uint32 os_clock_us(void)
{
	struct timespec ts = { 0, 0 };
	test_expect(clock_gettime(DEFAULT_CLOCK, &ts) == 0, "read the OS clock");
	return (uint32)((uint64)ts.tv_sec * 1000000 + (uint64)ts.tv_nsec / 1000);
}

static uint64 on_mtu(utp_callback_arguments *a)
{
	(void)a;
	return UDP_MTU;
}

// A caller converts kernel receive timestamps to the default clock, so it is the clock utp.h names.
static void check_default_clock_is_the_os_clock(void)
{
	// Initialize the peer fixtures, then make a context with the default clocks.
	utp_destroy(test_context(UDP_MTU));
	utp_context *ctx = utp_init(2);
	utp_set_callback(ctx, UTP_SENDTO, test_on_sendto);
	utp_set_callback(ctx, UTP_GET_UDP_MTU, on_mtu);

	uint32 const before = os_clock_us();
	test_connect(ctx, &test_ipv4);
	uint32 const after = os_clock_us();

	uint32 const stamp = test_be32(test_sent + 4);
	test_expect(test_type_of(test_sent) == TEST_ST_SYN && stamp - before <= after - before,
		"the SYN's timestamp %u is between %u and %u",
		(unsigned)stamp, (unsigned)before, (unsigned)after);
	utp_destroy(ctx);
}
#endif

int main(void)
{
#ifndef WIN32
	check_default_clock_is_the_os_clock();
#endif
	return test_result();
}
