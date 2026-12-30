# netlab: libutp across a firewall

Runs real uTP transfers between two hosts on different networks, with a third host routing between them as a firewall. The three are network namespaces in one Docker container. Each scenario configures the path differently: a narrower link, ICMP blocked, fragments dropped, NAT, delay, loss. Needs Linux and Docker, no other tools; not run by ctest. Tested with rootful Docker on Linux only, not with rootless Docker, Podman or Docker Desktop. For the MTU search on a simulated clock, see `tests/mtusim`.

```
  sender ---- net-a ---- fw ---- net-b ---- receiver
  172.31.10.10          .2 | .2          172.31.20.10
  fd00:10::10                            fd00:20::10
```

The data goes from the sender to the receiver, so the firewall shapes its net-b side.

## Run

```sh
tests/netlab/run.sh                                     # every scenario, libutp at HEAD on both ends
tests/netlab/run.sh mtu1300 blackhole sizedrop          # some scenarios
tests/netlab/run.sh --sender my/branch --receiver main  # a changed sender, another receiver
tests/netlab/run.sh --list                              # the scenarios and what each is
tests/netlab/run.sh --help                              # every option
```

Each scenario runs over IPv4 and IPv6 (`--family 4` for one):

```
scenario         ip        MiB    MiB/s maxdgm  floor  icmp  result
mtu1300          ipv4    216.9     72.0   1472   1272     1  pass
```

`maxdgm` is the largest datagram the sender sent, `floor` the MTU search's last floor (0 for a libutp that does not report it), and `icmp` the ICMP "too big" errors the sender handed to libutp. The raw `utp-bench` lines go to `tests/netlab/out/results-*.txt`, the stderr of the last run of each case (an assert, a libutp error) to `out/stderr-SCENARIO-ipvN.txt`, and the output of the phases to `out/phases.log`.

To compare two libutp versions, run the lab once for each and compare the two tables.

## Results

A case passes when the receiver got the scenario's `min_mib`, and every byte the sender wrote arrived (a connection that stalls fails, even if it moved enough before), with no wrong byte and no libutp error.

| result | meaning | counts in the exit status |
|---|---|---|
| `pass` | | no |
| `xfail` | it did what `expect` says, `fail` or `crash` | no |
| `FAIL`, `CRASH` | a criterion was not met, or libutp asserted | yes |
| `XPASS` | it passed against `expect` | yes |
| `ERROR` | the case did not run as set up: a phase failed, or `utp-bench` did not finish. Never expected | yes |

## Scenarios (`scenarios.yml`)

To add a scenario, add an entry. The header of `scenarios.yml` has its fields. A scenario can change the path while the transfer runs:

```yaml
  shrink:
    seconds: 5
    phases:
      - at: 1.5
        fw:
          - ip link set dev $B mtu 1300
```

## How it is put together

- `Dockerfile`: the image, with the lab's tools and a compiler.
- `run.sh`: builds the image and starts the container. The container sees the checkout and its git directory, read-only, and writes to `out/`. It has no network. The lab runs in it as the invoking user, with `NET_ADMIN`, `NET_RAW` and `SYS_ADMIN`; the last is for opening sockets in other network namespaces.
- `lab.sh`: runs in the container. It builds libutp, then runs each case as one `utp-bench --udp --netns` with its two sockets in the sender's and the receiver's namespaces. The container's own namespace is the firewall. Each case gets new sender and receiver namespaces and links, so nothing a kernel learned in one case, such as a path MTU, carries over. The links are veth pairs, which take 9000-byte frames when a scenario raises their MTU.
- `scenarios.yml`, `scenarios.py`: the scenarios, and the helper that checks them, turns one into shell commands and judges a case.
- `icmpforge.py`: runs on the fw in the `icmpforge` scenarios. It sniffs the flow's datagrams on net-a and answers each one it takes with a forged too-big error that quotes it, so the sender's kernel hands it to the socket and libutp finds the connection. libutp ignores a report on a datagram that is already acked, so these scenarios have a delay. Over IPv4 a forged MTU also lowers the MTU of the sender's route, to 552 at the lowest. The kernel then fragments the datagrams that have no DF, and refuses those that have it (`icmpforge-dfall`).
