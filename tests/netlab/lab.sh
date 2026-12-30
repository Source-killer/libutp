#!/bin/bash
# Runs in the container that run.sh starts, with run.sh's arguments: builds the two libutps, then
# runs each scenario of scenarios.yml over IPv4 and IPv6.
#
#   sender 172.31.10.10      fw 172.31.10.2 | 172.31.20.2      receiver 172.31.20.10
#          fd00:10::10          fd00:10::2  | fd00:20::2                fd00:20::10
#   ------------- net-a -------------------   ------------------- net-b ------------
#
# The container's network namespace is the fw. The sender and the receiver are two more, each joined
# to the fw by a veth pair. Each case is one utp-bench (bench/utp-bench.cc) with a socket in each of
# these two.
set -Eeuo pipefail # -E: the trap also fires in functions and subshells
trap 'echo "netlab: line $LINENO failed" >&2; exit 126' ERR
here=$(cd "$(dirname "$0")" && pwd)
top=$(git -C "$here" rev-parse --show-toplevel)
out=$here/out
scenarios_py=$here/scenarios.py
sender_ref=HEAD
receiver_ref=
seconds=3
default_mtu=false
pcap=false
log_mtu=()
scenarios=()
families='4 6'
while [ $# -gt 0 ]; do
	case $1 in
	--sender | --receiver | --seconds | --family)
		[ $# -ge 2 ] || { echo "$1 needs a value" >&2; exit 2; } ;;
	esac
	case $1 in
	--sender) sender_ref=$2; shift 2 ;;
	--receiver) receiver_ref=$2; shift 2 ;;
	--seconds) seconds=$2; shift 2 ;;
	--default-mtu) default_mtu=true; shift ;;
	--pcap) pcap=true; shift ;;
	--log-mtu) log_mtu=(--log-mtu); shift ;;
	--family) families=$2; shift 2 ;;
	--list) "$scenarios_py" about; exit 0 ;;
	-*) echo "unknown option $1" >&2; exit 2 ;;
	*) scenarios+=("$1"); shift ;;
	esac
done
[[ $seconds =~ ^[1-9][0-9]*$ ]] || { echo "--seconds takes a whole number above 0" >&2; exit 2; }
[[ $families =~ ^[46]( [46])?$ ]] || { echo "--family takes 4, 6 or '4 6'" >&2; exit 2; }
all=$("$scenarios_py" list) # checks all of scenarios.yml
for s in "${scenarios[@]}"; do
	[[ " $all " = *" $s "* ]] || { echo "scenarios.yml has no scenario $s" >&2; exit 2; }
done
[ ${#scenarios[@]} != 0 ] || read -r -a scenarios <<< "$all"
receiver_ref=${receiver_ref:-$sender_ref}

# bench/build.sh adds worktrees, and the checkout is read-only: build from a clone that borrows its
# objects. A clone does not have the checkout's branch names, so it gets commit IDs.
commits() {
	local ref id ids=
	for ref in ${1//+/ }; do
		id=$(git -C "$top" rev-parse --verify "$ref^{commit}") || return
		ids+=+$id
	done
	echo "${ids#+}"
}
git clone -q --shared --no-checkout "$top" /tmp/libutp
mkdir /tmp/libutp/bench
cp "$top/bench/build.sh" "$top/bench/utp-bench.cc" /tmp/libutp/bench/
build() {
	OUT=/tmp/build EXTRA_FLAGS=-UNDEBUG /tmp/libutp/bench/build.sh "$@" > "$out/build.log" 2>&1 ||
		{ cat "$out/build.log"; exit 126; }
}
libs=()
snd=$(commits "$sender_ref")
rcv=$(commits "$receiver_ref")
if [ "$rcv" = "$snd" ]; then
	build snd="$snd"
else
	build --shared snd="$snd" rcv="$rcv"
	libs=(--receiver-lib /tmp/build/rcv/libutp.so)
fi
bench=/tmp/build/snd/utp-bench

export A=net-a B=net-b IF=eth0 NETLAB=$here # for the commands of scenarios.yml

# Makes network N of the fw, on its interface DEV, with a new network namespace at the other end.
# Adds the PID of a process in that namespace to ends.
new_end() {
	local n=$1 dev=$2 pid
	read -r pid < <(exec unshare -n sh -c 'echo $$; exec sleep infinity')
	ip link add "$dev" mtu 1500 type veth peer name $IF mtu 1500 netns "$pid"
	ip addr add "172.31.$n.2/24" dev "$dev"
	ip addr add "fd00:$n::2/64" dev "$dev"
	ip link set "$dev" up
	nsenter --net="/proc/$pid/ns/net" sh -euc "
		ip addr add 172.31.$n.10/24 dev $IF
		ip addr add fd00:$n::10/64 dev $IF nodad
		ip link set $IF up
		ip route add default via 172.31.$n.2
		ip -6 route add default via fd00:$n::2"
	ends+=("$pid")
}

# A path with no state of the case before it: link MTUs, qdiscs, the path MTU a kernel learned, nft
# rules, tracked connections.
ends=()
new_path() {
	if [ ${#ends[@]} != 0 ]; then
		ip link del $A
		ip link del $B
		kill "${ends[@]}"
	fi
	nft flush ruleset
	flushed=$(conntrack -F 2>&1) || { echo "$flushed" >&2; exit 126; } # stderr has success too
	ends=() # the sender's, the receiver's
	new_end 10 $A
	new_end 20 $B
}

results=$out/results-$(date +%Y%m%d-%H%M%S).txt
about="$seconds s"
$default_mtu && about+=", libutp's default UDP MTU"
echo "# sender $sender_ref $snd, receiver $receiver_ref $rcv, $about" > "$results"
: > "$out/phases.log"
# all UDP and the too-big errors
pcap_filter='udp or (icmp and icmp[0] == 3) or (icmp6 and ip6[40] == 2)'
printf '%-16s %-4s %8s %8s %6s %6s %5s  %s\n' scenario ip MiB MiB/s maxdgm floor icmp result
failed=0
for s in "${scenarios[@]}"; do
	secs=$("$scenarios_py" get "$s" seconds)
	secs=${secs:-$seconds}
	flows=$("$scenarios_py" get "$s" flows)
	setup=$("$scenarios_py" setup "$s")
	hosts=$("$scenarios_py" hosts "$s")
	phases=$("$scenarios_py" phases "$s")
	sender_args=$("$scenarios_py" get "$s" sender_args)
	read -r -a extra <<< "$sender_args"
	for fam in $families; do
		if [ "$fam" = 4 ]; then
			ips=172.31.10.10,172.31.20.10 mtu=1472
		else
			ips=fd00:10::10,fd00:20::10 mtu=1452
		fi
		mtu_arg=()
		$default_mtu || mtu_arg=(--udp-mtu "$mtu")
		new_path
		sh -euc "$setup"
		for pid in "${ends[@]}"; do nsenter --net="/proc/$pid/ns/net" sh -euc "$hosts"; done
		cap_pid=
		if $pcap; then
			# net-a: what the sender sends before the fw drops or shrinks it, and the fw's ICMP.
			# Headers only
			: > "$out/tcpdump.log"
			tcpdump -i $A -U -s 128 -w "$out/pcap-$s-ipv$fam.pcap" "$pcap_filter" \
				2> "$out/tcpdump.log" &
			cap_pid=$!
			until grep -q 'listening on' "$out/tcpdump.log"; do
				kill -0 "$cap_pid" 2> /dev/null || { cat "$out/tcpdump.log" >&2; exit 126; }
				sleep 0.05
			done
		fi
		# the phases' clock starts with the senders
		phase_pid=
		if [ -n "$phases" ]; then
			echo "== $s ipv$fam" >> "$out/phases.log"
			sh -euc "$phases" >> "$out/phases.log" 2>&1 &
			phase_pid=$!
		fi
		# one utp-bench per flow, all at once
		pids=()
		for ((i = 1; i <= flows; i++)); do
			tag=$s-ipv$fam
			[ "$flows" = 1 ] || tag+=-$i
			timeout $((secs + 30)) "$bench" --udp \
				--netns "/proc/${ends[0]}/ns/net,/proc/${ends[1]}/ns/net" --ips "$ips" \
				--port $((6879 + 2 * i)) --seconds "$secs" --grace-ms 3000 --verify --icmp \
				"${mtu_arg[@]}" "${log_mtu[@]}" "${libs[@]}" "${extra[@]}" \
				> "$out/line-$i.txt" 2> "$out/stderr-$tag.txt" &
			pids+=($!)
		done
		statuses=()
		for pid in "${pids[@]}"; do
			status=0
			wait "$pid" || status=$?
			statuses+=("$status")
		done
		phase_ok=true
		[ -z "$phase_pid" ] || wait "$phase_pid" || phase_ok=false
		if [ -n "$cap_pid" ]; then
			kill "$cap_pid"
			wait "$cap_pid"
		fi
		for ((i = 1; i <= flows; i++)); do
			label=$s tag=$s-ipv$fam
			[ "$flows" = 1 ] || { label+="#$i" tag+=-$i; }
			status=${statuses[i - 1]}
			$phase_ok || status=phase
			echo "$label ipv$fam $(cat "$out/line-$i.txt")" >> "$results"
			"$scenarios_py" judge "$s" "ipv$fam" "$label" "$status" \
				"$out/line-$i.txt" "$out/stderr-$tag.txt" ||
				failed=$((failed + 1))
		done
	done
done
echo "raw lines: $results"
exit $((failed > 124 ? 124 : failed))
