#!/usr/bin/env bash
# Connects to the real networks, and tells which ones answer. This test is not a part of ctest:
# it needs the Internet, shows the address of this computer to the peer-to-peer networks, and its
# result depends on the others. It uses a temporary profile: the one of the user is not touched.
#
#     tests/scripts/test_networks.sh [PROGRAM]
#
# The first connection to I2P can take some minutes (LIMIT, in seconds).
set -uo pipefail

CLI="$(realpath -- "$(command -v -- "${1:-meta-search-engine-cli}")")" || exit 2
LIMIT="${LIMIT:-180}"
WORK="$(mktemp -d)"
trap 'rm -rf -- "$WORK"' EXIT
export HOME="$WORK/home" DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent"
export XDG_CONFIG_HOME="$HOME/.config"

for setting in ed2kEnabled torEnabled i2pEnabled hyphanetEnabled agentsEnabled; do
    XDG_DATA_HOME="$WORK/data-config" "$CLI" config "$setting" true >/dev/null || exit 2
done

# check NAME PATTERN ARGUMENTS... - each check has its own data, so they run at the same time.
check() {
    local name="$1" pattern="$2" output="$WORK/$1.out" begin="$SECONDS" result=FAIL
    shift 2
    XDG_DATA_HOME="$WORK/data-$name" timeout "$LIMIT" "$CLI" "$@" >"$output" 2>&1 </dev/null
    grep -Eq -- "$pattern" "$output" && result=ok
    if [[ "$name" == hyphanet && "$result" == FAIL ]]; then
        result=skip # The node is a separate program.
    fi
    printf '%-4s %-12s %3s s  %s\n' "$result" "$name" "$((SECONDS - begin))" "$(grep -E -m1 -- "$pattern" "$output" || tail -n 1 "$output")" | tee "$WORK/$name.result"
}

check tor "^Tor: connected" status tor &
check servers "^eD2k and Kad: server .+, Kad connected" status ed2k &
check i2p "^I2P: connected" status i2p &
check hyphanet "^Hyphanet: connected" status hyphanet &
check agents ": connected" status agents &
check capsules "gemini://" search --source kennedy-gemini linux &
check web "^active" watch --group ebook &
check lists "^active" watch --lists &
wait
if grep -q '^FAIL' "$WORK"/*.result; then
    exit 1
fi
