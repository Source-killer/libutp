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
#include <stdlib.h>

#include "utp_socket.h"

// Sentinel stored in inbuf when a packet's sequence number is tracked without holding its
// payload (zero-byte packets, and any packet held in CS_FIN_SENT). Its value is 0 so
// *(uint*)pp reads a zero-byte length like a heap entry.
uint reorder_empty_marker = 0;

#ifdef _DEBUG
void UTPSocket::check_invariant()
{
	if (reorder_count > 0) {
		assert(inbuf.get(ack_nr + 1) == NULL);
	}

	size_t held_packets = 0;
	size_t held_bytes = 0;
	for (size_t i = 0; i <= inbuf.mask; i++) {
		const void *const pp = inbuf.elements[i];
		if (pp == NULL) continue;
		held_packets++;
		if (pp != &reorder_empty_marker) {
			assert(*(const uint*)pp > 0);
			held_bytes += *(const uint*)pp;
		}
	}
	assert(held_packets == reorder_count);
	assert(held_bytes == reorder_bytes);

	size_t outstanding_bytes = 0;
	for (int i = 0; i < cur_window_packets; ++i) {
		OutgoingPacket *pkt = (OutgoingPacket*)outbuf.get(seq_nr - i - 1);
		if (pkt == 0) continue;
		if (pkt->transmissions == 0) assert(!pkt->missing_reported);
		if (pkt->transmissions <= 1) assert(!pkt->last_send_reported_missing);
		if (pkt->transmissions == 0 || pkt->need_resend) continue;
		outstanding_bytes += pkt->payload + pkt->padding;
	}
	assert(outstanding_bytes == cur_window);
	assert(loss_cut_send_nr <= next_send_nr);
	if (probe_lost_send_nr != 0) {
		const OutgoingPacket *const oldest_pkt = cur_window_packets > 0
			? (const OutgoingPacket*)outbuf.get(seq_nr - cur_window_packets) : NULL;
		assert(probe_sent && oldest_pkt != NULL && oldest_pkt->transmissions > 1
			&& probe_lost_send_nr < oldest_pkt->send_nr);
	}

	// flush_packets() starts at flush_from: every packet before it has been sent and is not
	// waiting for a resend. A flush_from outside the window means a full scan, and holds nothing.
	const uint16 oldest = (seq_nr - cur_window_packets) & ACK_NR_MASK;
	const uint16 flushed = (flush_from - oldest) & ACK_NR_MASK;
	if (flushed <= cur_window_packets) {
		for (uint16 i = 0; i < flushed; ++i) {
			assert(outbuf.get(oldest + i) == NULL
				|| (((OutgoingPacket*)outbuf.get(oldest + i))->transmissions > 0
					&& !((OutgoingPacket*)outbuf.get(oldest + i))->need_resend));
		}
	}
}
#endif

void *UTPSocket::take_reorder_entry(const size_t seq) noexcept
{
	void *const entry = inbuf.get(seq);
	if (entry == NULL)
		return NULL;
	inbuf.put(seq, NULL);
	assert(reorder_count > 0);
	reorder_count--;
	const uint count = *(const uint*)entry;
	assert(reorder_bytes >= count);
	reorder_bytes -= count;
	return entry;
}

void UTPSocket::drop_reorder_payload() noexcept
{
	for (size_t i = 0; i <= inbuf.mask && reorder_bytes > 0; i++) {
		void *const entry = inbuf.elements[i];
		if (entry == NULL)
			continue;
		const uint count = *(const uint*)entry;
		assert(reorder_bytes >= count);
		reorder_bytes -= count;
		inbuf.elements[i] = &reorder_empty_marker;
		free_inbuf_entry(entry);
	}
	assert(reorder_bytes == 0);
}

void UTPSocket::clear_reorder_buffer() noexcept
{
	drop_reorder_payload();
	zeromem(inbuf.elements, inbuf.size());
	reorder_count = 0;
}

void UTPSocket::drop_reorder_past_eof() noexcept
{
	// Entries are held less than inbuf.mask past ack_nr + 1. Measured from ack_nr now, not
	// from when the FIN was parsed: callbacks since then may have moved it.
	for (size_t i = (eof_pkt - ack_nr) & SEQ_NR_MASK; i < inbuf.mask && reorder_count > 0; i++)
		free_inbuf_entry(take_reorder_entry(ack_nr + 1 + i));
}

void UTPSocket::deliver_payload(const byte *const data, const size_t len)
{
	reading = true;
	utp_call_on_read(ctx, this, data, len);
	reading = false;
}
