#!/usr/bin/env python3
"""Forges ICMP "fragmentation needed" and ICMPv6 "packet too big" for a uTP flow through the fw.

    icmpforge.py --iface DEV [--port P] [--duration S] [--interval S]

Runs on the fw (the icmpforge scenario). It sniffs a UDP datagram that arrives on DEV for port P
(default 6881), and answers its source with a forged too-big error that quotes that datagram: its
IP header, its UDP header and the start of its uTP packet, so the kernel hands it to the sender's
socket and libutp finds the connection. Each error carries the next of a list of bogus next-hop
MTUs: 68, 575, 0 and 65535, and 1279 for IPv6. It does that every S seconds (default 0.05), each
time for a datagram sniffed afresh, for --duration seconds (default 3). Prints what it sent.
"""
import argparse
import socket
import struct
import sys
import time

ETH_P_ALL = 0x0003
ETH_P_IP = 0x0800
ETH_P_IPV6 = 0x86DD
PACKET_OUTGOING = 4
MTUS = {4: [68, 575, 0, 65535], 6: [68, 575, 1279, 0, 65535]}
QUOTE = {4: 576 - 20 - 8, 6: 1280 - 40 - 8}  # what fits in the smallest MTU each family guarantees


def checksum(data: bytes) -> int:
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack(f"!{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


def sniff(iface: str, port: int, end: float):
    """The next incoming UDP datagram for PORT: (family, source address, the IP packet), or
    None when the clock passes END first."""
    # A new socket for each datagram: one kept open queues datagrams between two calls, and those
    # are acked by the time they are quoted, so libutp ignores the report.
    with socket.socket(socket.AF_PACKET, socket.SOCK_DGRAM, 0) as sock:
        sock.bind((iface, ETH_P_ALL))
        return receive(sock, port, end)


def receive(sock: socket.socket, port: int, end: float):
    while (left := end - time.monotonic()) > 0:
        sock.settimeout(left)
        try:
            pkt, addr = sock.recvfrom(65535)
        except TimeoutError:
            break
        if addr[2] == PACKET_OUTGOING:
            continue
        if addr[1] == ETH_P_IP and len(pkt) >= 20 and pkt[9] == socket.IPPROTO_UDP:
            ihl = (pkt[0] & 0x0F) * 4
            if len(pkt) >= ihl + 8 and struct.unpack_from("!H", pkt, ihl + 2)[0] == port:
                return 4, socket.inet_ntop(socket.AF_INET, pkt[12:16]), pkt
        if addr[1] == ETH_P_IPV6 and len(pkt) >= 48 and pkt[6] == socket.IPPROTO_UDP:
            if struct.unpack_from("!H", pkt, 42)[0] == port:
                return 6, socket.inet_ntop(socket.AF_INET6, pkt[8:24]), pkt
    return None


def forge(family: int, mtu: int, quoted: bytes) -> bytes:
    if family == 4:  # type 3 code 4, unused, next-hop MTU
        head = struct.pack("!BBHHH", 3, 4, 0, 0, mtu)
        return head[:2] + struct.pack("!H", checksum(head + quoted)) + head[4:] + quoted
    return struct.pack("!BBHI", 2, 0, 0, mtu) + quoted  # the kernel fills in the ICMPv6 checksum


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iface", required=True)
    ap.add_argument("--port", type=int, default=6881)
    ap.add_argument("--duration", type=float, default=3)
    ap.add_argument("--interval", type=float, default=0.05)
    args = ap.parse_args()

    raw = {
        4: socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_ICMP),
        6: socket.socket(socket.AF_INET6, socket.SOCK_RAW, socket.IPPROTO_ICMPV6),
    }
    sent = {}
    end = time.monotonic() + args.duration
    i = 0
    while got := sniff(args.iface, args.port, end):
        family, src, pkt = got
        mtu = MTUS[family][i % len(MTUS[family])]
        raw[family].sendto(forge(family, mtu, pkt[: QUOTE[family]]), (src, 0))
        sent[(src, mtu)] = sent.get((src, mtu), 0) + 1
        i += 1
        time.sleep(args.interval)
    if not sent:
        sys.exit("icmpforge: nothing sent")
    print("icmpforge:", ", ".join(f"{n} to {src} with MTU {mtu}" for (src, mtu), n in sent.items()))


if __name__ == "__main__":
    main()
