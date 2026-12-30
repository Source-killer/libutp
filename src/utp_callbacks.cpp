// vim:set ts=4 sw=4 ai:

/*
 * Copyright (c) 2010-2013 BitTorrent, Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <assert.h>
#include <algorithm>

#include "utp_callbacks.h"
#include "utp_internal.h"

static uint64_t utp_call_address_callback(utp_context *ctx, utp_socket *socket, int type,
	const struct sockaddr *address, socklen_t address_len)
{
	return utp_call_callback(ctx, socket, type, [&](utp_callback_arguments &args) {
		args.address = address;
		args.address_len = address_len;
	});
}

bool utp_call_on_firewall(utp_context *ctx, const struct sockaddr *address, socklen_t address_len)
{
	return utp_call_address_callback(ctx, NULL, UTP_ON_FIREWALL, address, address_len) != 0;
}

void utp_call_on_accept(utp_context *ctx, utp_socket *socket, const struct sockaddr *address,
	socklen_t address_len)
{
	utp_call_address_callback(ctx, socket, UTP_ON_ACCEPT, address, address_len);
}

void utp_call_on_connect(utp_context *ctx, utp_socket *socket)
{
	utp_call_callback(ctx, socket, UTP_ON_CONNECT);
}

void utp_call_on_error(utp_context *ctx, utp_socket *socket, int error_code)
{
	utp_call_callback(ctx, socket, UTP_ON_ERROR, [&](utp_callback_arguments &args) {
		args.error_code = error_code;
	});
}

void utp_call_on_read(utp_context *ctx, utp_socket *socket, const uint8_t *buf, size_t len)
{
	utp_call_callback(ctx, socket, UTP_ON_READ, [&](utp_callback_arguments &args) {
		args.buf = buf;
		args.len = len;
	});
}

void utp_call_on_overhead_statistics(utp_context *ctx, utp_socket *socket, int send, size_t len,
	int type)
{
	utp_call_callback(ctx, socket, UTP_ON_OVERHEAD_STATISTICS,
		[&](utp_callback_arguments &args) {
			args.send = send;
			args.len = len;
			args.type = type;
		});
}

void utp_call_on_delay_sample(utp_context *ctx, utp_socket *socket, int sample_ms)
{
	utp_call_callback(ctx, socket, UTP_ON_DELAY_SAMPLE, [&](utp_callback_arguments &args) {
		args.sample_ms = sample_ms;
	});
}

void utp_call_on_state_change(utp_context *ctx, utp_socket *socket, int state)
{
	utp_call_callback(ctx, socket, UTP_ON_STATE_CHANGE, [&](utp_callback_arguments &args) {
		args.state = state;
	});
}

uint16_t utp_call_get_udp_mtu(utp_context *ctx, utp_socket *socket, const struct sockaddr *address,
	socklen_t address_len)
{
	return (uint16_t)std::min<uint64_t>(
		utp_call_address_callback(ctx, socket, UTP_GET_UDP_MTU, address, address_len),
		UINT16_MAX);
}

uint16_t utp_call_get_udp_overhead(utp_context *ctx, utp_socket *socket,
	const struct sockaddr *address, socklen_t address_len)
{
	return (uint16_t)utp_call_address_callback(ctx, socket, UTP_GET_UDP_OVERHEAD, address,
		address_len);
}

// A time set by utp_context_set_time(), or a received_us, may be ahead of the clock. Until the
// clock catches up, a read returns the latest time handed out, so libutp's clock does not go back.
// A step back of half the 32-bit range or more is a custom clock's wrapping counter, such as
// GetTickCount(), and passes through.
uint64_t utp_clock_floor(uint64_t now, uint64_t *last, bool *floor)
{
	if (*floor && now < *last && *last - now < 0x80000000ULL)
		return *last;
	*floor = false;
	*last = now;
	return now;
}

// Callers in utp_clock.h handle time_held before invoking the clock callbacks.
static uint64_t utp_call_clock(utp_context *ctx, utp_socket *socket, int type,
	uint64_t *last, bool *floor)
{
	assert(!ctx->time_held);
	// without a clock, utp_clock_floor() must not take 0 for a time
	if (!ctx->callbacks[type]) return 0;
	return utp_clock_floor(utp_call_callback(ctx, socket, type), last, floor);
}

uint64_t utp_call_get_milliseconds(utp_context *ctx, utp_socket *socket)
{
	return utp_call_clock(ctx, socket, UTP_GET_MILLISECONDS, &ctx->last_time_ms, &ctx->floor_ms);
}

uint64_t utp_call_get_microseconds(utp_context *ctx, utp_socket *socket)
{
	return utp_call_clock(ctx, socket, UTP_GET_MICROSECONDS, &ctx->last_time_us, &ctx->floor_us);
}

uint32_t utp_call_get_random(utp_context *ctx, utp_socket *socket)
{
	return (uint32_t)utp_call_callback(ctx, socket, UTP_GET_RANDOM);
}

void utp_call_log(utp_context *ctx, utp_socket *socket, int level, const uint8_t *buf)
{
	utp_call_callback(ctx, socket, UTP_LOG, [&](utp_callback_arguments &args) {
		args.type = level;
		args.buf = buf;
	});
}

