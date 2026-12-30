#!/bin/bash
# libutp across a firewall: runs lab.sh in a container of its own. See README.md.
#
#   tests/netlab/run.sh [--sender REF] [--receiver REF] [--seconds S] [--family '4 6']
#                       [--default-mtu] [--pcap] [--log-mtu] [SCENARIO...]
#   tests/netlab/run.sh --list
#
# REF is a ref, or REF+REF... for a ref with others merged onto it (bench/build.sh), default HEAD
# for both ends, built with libutp's asserts on. UTP_GET_UDP_MTU answers the 1500-byte links' UDP
# payload; --default-mtu keeps libutp's own. --pcap writes each case's packets on the fw's sender
# side to out/pcap-SCENARIO-ipvN.pcap; --log-mtu adds the timestamped MTU log lines to
# out/stderr-SCENARIO-ipvN.txt.
# A row's result is pass, xfail (a failure that scenarios.yml expects), or one that counts: FAIL,
# CRASH (an assert), XPASS, or ERROR (the case did not run as set up).
# Exit status: the number of results that count, at most 124; 126 when the lab itself fails.
set -euo pipefail
trap 'echo "netlab: line $LINENO failed" >&2; exit 126' ERR
here=$(cd "$(dirname "$0")" && pwd)
case " $* " in
*' -h '* | *' --help '*) sed -n '2,/^set -euo/{/^#/s/^# \{0,1\}//p}' "$0"; exit 0 ;;
esac
top=$(git -C "$here" rev-parse --show-toplevel)
# outside the checkout when that is a linked worktree
git_dir=$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)
mkdir -p "$here/out"
docker build -q -t utp-netlab - < "$here/Dockerfile" > /dev/null
# lab.sh runs as the invoking user with three capabilities:
#   NET_ADMIN  ip, tc, nft and conntrack
#   NET_RAW    tcpdump and icmpforge.py
#   SYS_ADMIN  unshare, nsenter and utp-bench --netns
caps=-all,+net_admin,+net_raw,+sys_admin
# accept_dad: the fw forwards nothing over IPv6 before it has a link-local address, which duplicate
# address detection holds back for up to 2 s on each new link.
status=0
docker run --rm --init -e TINI_KILL_PROCESS_GROUP=1 --network none \
	--cap-drop ALL --cap-add NET_ADMIN --cap-add NET_RAW --cap-add SYS_ADMIN \
	--cap-add SETUID --cap-add SETGID \
	--sysctl net.ipv4.ip_forward=1 --sysctl net.ipv6.conf.all.forwarding=1 \
	--sysctl net.ipv6.conf.all.disable_ipv6=0 --sysctl net.ipv6.conf.default.disable_ipv6=0 \
	--sysctl net.ipv6.conf.default.accept_dad=0 \
	-v "$top:$top:ro" -v "$git_dir:$git_dir:ro" -v "$here/out:$here/out" -e HOME=/tmp \
	utp-netlab setpriv --reuid "$(id -u)" --regid "$(id -g)" --clear-groups \
	--inh-caps=$caps --ambient-caps=$caps "$here/lab.sh" "$@" || status=$?
[ $status -le 124 ] || status=126 # docker's own failures are 125 and 127, a signal's is over 128
exit $status
