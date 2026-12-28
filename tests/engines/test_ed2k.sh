#!/usr/bin/env bash
# Real transfer between two eD2k clients and a small server, in a network without any exit.
#   test_ed2k.sh ED2K_PEER
# Exit code 77 (skipped) when this system does not allow isolated networks.
set -euo pipefail

if [[ "${2:-}" != isolated ]]; then
    unshare -rn true 2>/dev/null || { echo "isolated networks are not allowed here"; exit 77; }
    command -v ip >/dev/null || { echo "the command ip is missing"; exit 77; }
    exec unshare -rn --kill-child -pf "$0" "$1" isolated
fi

peer="$1"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf -- "${work:?}"' EXIT
# Two networks joined by a cable: the server and the client that shares, then the other client.
# Public addresses, because the engine refuses the private ones. They only exist here.
mkfifo "$work/ready"
unshare -n bash -c 'read -r _ <"$1"; ip link set lo up; ip address add 45.9.9.2/24 dev cable2; ip link set cable2 up; exec "$2" get "$3"' \
    _ "$work/ready" "$peer" "$work/b" &
second=$!
sleep 0.3 # The new network exists.
ip link set lo up
ip link add cable1 type veth peer name cable2 netns "$second"
ip address add 45.9.9.1/24 dev cable1
ip address add 45.9.9.9/24 dev cable1
ip link set cable1 up

read -r hash size name < <("$peer" link)
timeout 58 python3 -u "$here/ed2k_server.py" 45.9.9.9 4661 "$hash" "$size" "$name" 45.9.9.1 14662 >"$work/server.log" 2>&1 &
"$peer" seed "$work/a" >"$work/a.log" 2>&1 &
sleep 5
echo go >"$work/ready"
if ! wait "$second"; then
    tail -n 20 "$work/server.log" "$work/a.log"
    exit 1
fi
