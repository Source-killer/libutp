#!/bin/sh
# runs.sh MTUSIM LABEL: mtusim over 300 seeds per case, the numbers of the MTU lossy-path PR.
#
#   search: 200 s per run; host MTU 1472 over a 1500 and a 1400 path, and 8972 over 1500
#     with ICMP; 1%, 5% and 5% in bursts of 3 loss. One line per run: LABEL|case|loss|seed|stats.
#     Sum up with: python3 sum.py FILE...
#   30min (with -l): 1950 s at 5% loss, host 1472, path 1400, the sender writing 50 kB each
#     second. One line per run: the seconds spent more than 16 bytes below the path (timeline.py).
#
# Compare two builds by running each one's mtusim; the case lines carry LABEL.
sim=$1 label=$2
here=$(dirname "$0")
if [ "${3:-}" = -l ]; then
  for seed in $(seq 1 300); do
    "$sim" -q -b 1000000 -w 1000:50000 -W 1000 -t 1950000 -L 0.05 -s "$seed" -u 1472 -p 1400 /dev/null |
      python3 "$here/timeline.py" 1372 1950 -a
  done
  exit
fi
for sc in "-u 1472 -p 1500" "-u 1472 -p 1400" "-u 8972 -p 1500 -i"; do
  for loss in 0.01 0.05 0.05:3; do
    for seed in $(seq 1 300); do
      line=$("$sim" -q -b 4000000 -t 200000 -w 150000:1000000 -L "$loss" -s "$seed" $sc /dev/null | grep '^stats:')
      echo "$label|$sc|$loss|$seed|$line"
    done
  done
done
