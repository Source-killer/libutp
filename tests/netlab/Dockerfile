# The tools of the lab, and a compiler for bench/build.sh. run.sh builds it.
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
	conntrack g++ git iproute2 nftables python3 python3-yaml tcpdump \
	&& rm -rf /var/lib/apt/lists/*
