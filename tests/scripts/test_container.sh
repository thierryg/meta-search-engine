#!/usr/bin/env bash
# Installs, uses and removes Meta Search Engine as root in a disposable container, then
# verifies that the files and the packages are the same as before.
#
# Usage: tests/scripts/test_container.sh IMAGE [install.sh options...]
# The variable CPUS limits the processors, for example CPUS=0-3.
set -Eeuo pipefail

if [[ "${1:-}" != --inside ]]; then
    IMAGE="${1:?Usage: $0 IMAGE [install.sh options]}"
    shift
    cd "$(dirname "$0")/../.."
    # The sources are sent through a pipe: the Docker service cannot always read the file
    # system of the user (sshfs, NFS).
    tar -c --exclude=.git --exclude='./build*' --exclude=./docs --exclude=__pycache__ . |
        docker run --rm -i ${CPUS:+--cpuset-cpus "$CPUS"} "$IMAGE" bash -c '
            command -v tar >/dev/null || dnf install -y -q tar >/dev/null
            mkdir /work && tar -x -C /work && cd /work &&
            exec bash tests/scripts/test_container.sh --inside "$@"' _ "$@"
    exit
fi
shift
# shellcheck source=scripts/lib/common.sh
source scripts/lib/common.sh
trap 'printf "FAIL line %s\n" "$LINENO"; tail -n 40 /tmp/install.log 2>/dev/null' ERR

ok() { printf 'ok   %s\n' "$*"; }
inventory() { # Files outside of the package manager.
    find / -xdev \( -path /proc -o -path /sys -o -path /work -o -path /tmp \) -prune -o \
        -iname '*meta-search-engine*' -print 2>/dev/null | sort
    find /usr/local -type f 2>/dev/null | sort
    find /root -type f 2>/dev/null | sort # Not the usual empty directories, such as ~/.config.
}

detect_distribution
if [[ "$DISTRO_FAMILY" == gentoo ]]; then
    # The images have no package tree. Binary packages avoid hours of compilation.
    [[ -d /var/db/repos/gentoo/dev-vcs ]] || emerge-webrsync -q >/dev/null 2>&1
    getuto >/dev/null 2>&1 || true
    # Portage cannot create its namespaces in a container.
    export FEATURES="getbinpkg -ipc-sandbox -network-sandbox -pid-sandbox -mount-sandbox -sandbox -usersandbox"
fi
FILES_BEFORE="$(inventory)"
PACKAGES_BEFORE="$(list_installed_packages)"
scripts/install.sh --yes "$@" >/tmp/install.log 2>&1 </dev/null
grep '^Warning' /tmp/install.log || true
ok "installation on $DISTRO_NAME"
for library in tor ed2k i2p llm; do
    [[ -n "$(find /usr/local/lib* -name "libmse-$library.so")" ]]
done
[[ -n "$(find /usr/local/lib* -path "*/hyphanet/freenet.jar")" ]]
java -version >/dev/null 2>&1
ok "the engines are installed"

CLI=/usr/local/bin/meta-search-engine-cli
"$CLI" --version
[[ "$("$CLI" sources | wc -l)" -gt 4000 ]]
ok "the catalogs are loaded"
"$CLI" config parallelSearches 4
"$CLI" config | grep -qx "parallelSearches = 4"
ok "the settings are saved"
useradd -m alice
for language in en fr ja; do
    status=0
    # The program refuses to run as root, and some images do not have su.
    chroot --userspec=alice:alice / env HOME=/home/alice QT_QPA_PLATFORM=offscreen bash -c "
        '$CLI' config language $language && timeout 4 /usr/local/bin/meta-search-engine" >/tmp/gui.log 2>&1 || status=$?
    [[ "$status" == 124 ]] || { cat /tmp/gui.log; exit 1; }
done
ok "the interface starts"
userdel -r alice 2>/dev/null || true

/usr/local/share/meta-search-engine/uninstall.sh --yes >/tmp/uninstall.log 2>&1 </dev/null ||
    { cat /tmp/uninstall.log; exit 1; }
grep '^Warning' /tmp/uninstall.log || true
# The package fontconfig of Ubuntu 22.04 creates .uuid files and does not remove them.
DIFFERENCE="$(LC_ALL=C comm -3 <(LC_ALL=C sort -u <<<"$FILES_BEFORE") <(inventory | LC_ALL=C sort -u) |
    grep -v '/fonts/\.uuid$' || true)"
[[ -z "$DIFFERENCE" ]] || { printf 'Files that differ:\n%s\n' "$DIFFERENCE"; exit 1; }
ok "no file remains after the removal"
DIFFERENCE="$(LC_ALL=C comm -3 <(printf '%s\n' "$PACKAGES_BEFORE") <(list_installed_packages))"
[[ -z "$DIFFERENCE" ]] || { printf 'Packages that differ:\n%s\n' "$DIFFERENCE"; exit 1; }
ok "the packages are the same as before"
