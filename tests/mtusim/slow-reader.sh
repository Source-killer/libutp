#!/bin/sh
# slow-reader.sh MTUSIM: a receiver whose application stops reading. 1 MB, 50 ms round trip.
#
#   one loss: the application reads nothing for 40 s, longer than a sender resends one packet
#     (31 s), and the link loses one DATA packet: each of the first 100 in turn. None may abort,
#     and the application never buffers more than UTP_RCVBUF.
#   loss: 1% and 5% random loss with a reader that keeps up, 50 seeds: the mean time. The
#     UTP_RCVBUF of 20000 is less than the link holds, so the advertised window sets the speed.
#     Reported only.
#   half open: the application's buffer is full for 60 s from the start, and A probes the window
#     of 0 with one new byte. Reported only: a receiver that drops data past its window ends it.
#
# Compare two builds by running each one's mtusim. Exit 1: one loss failed; 2: mtusim did not run.
[ $# -eq 1 ] || { sed -n '2,/^[^#]/s/^# \{0,1\}//p' "$0"; exit 2; }
sim=$1 bytes=1000000 rcvbuf=100000

# run OPTION...: sets `done_s`, the time B had all bytes (empty: never), and `peak`
run() {
	out=$("$sim" -q -r 25 -b $bytes "$@" /dev/null) || { echo "mtusim $*: exit $?" >&2; exit 2; }
	done_s=$(echo "$out" | awk '/B has all/ { print $1 }')
	peak=${out##*peak_unread:}
}

failed=0 max=0
for n in $(seq 1 100); do
	run -t 60000 -R $rcvbuf:40000 -d "$n"
	[ -n "$done_s" ] || { failed=$((failed + 1)); echo "  packet $n lost: not done"; }
	[ "$peak" -le "$max" ] || max=$peak
done
echo "one loss: $failed of 100 failed, at most $max bytes unread of $rcvbuf"

for rate in 0.01 0.05; do
	times=$(for seed in $(seq 1 50); do
		run -t 60000 -R 20000 -L $rate -s "$seed"
		echo "$done_s"
	done) || exit 2
	echo "$times" | awk -v r=$rate '$1 != "" { s += $1; n++ }
		END { printf "loss %s: %d of %d done, mean %.2f s\n", r, n, NR, n ? s / n : 0 }'
done

run -t 120000 -R $rcvbuf:60000:$rcvbuf
echo "half open: ${done_s:-not} done"

[ "$failed" -eq 0 ] && [ "$max" -le $rcvbuf ]
