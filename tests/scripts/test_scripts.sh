#!/usr/bin/env bash
# Tests of the installation scripts. Nothing is installed: the system is simulated with
# files, functions and a temporary home directory.
set -uo pipefail

ROOT="$1"
WORK="$(mktemp -d)"
trap 'rm -rf -- "$WORK"' EXIT
export HOME="$WORK/home"
mkdir -p "$HOME"
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_STATE_HOME
FAILURES=0

check() { # check DESCRIPTION COMMAND...
    local description="$1"
    shift
    if "$@" >"$WORK/output" 2>&1; then
        printf 'ok   %s\n' "$description"
    else
        printf 'FAIL %s\n' "$description"
        sed 's/^/     /' "$WORK/output"
        FAILURES=$((FAILURES + 1))
    fi
}
refute() {
    local description="$1"
    shift
    check "$description" bash -c '! "$@"' _ "$@"
}
equals() { [[ "$1" == "$2" ]] || { printf 'expected "%s", got "%s"\n' "$2" "$1"; return 1; }; }

for script in install.sh uninstall.sh lib/common.sh; do
    check "syntax of $script" bash -n "$ROOT/scripts/$script"
done
if command -v shellcheck >/dev/null; then
    check "shellcheck" bash -c 'cd "$1" && shellcheck -x -S warning scripts/install.sh scripts/uninstall.sh tests/scripts/*.sh' _ "$ROOT"
fi

# ---- Detection ----------------------------------------------------------------
family() { # family OS_RELEASE_CONTENT
    printf '%b' "$1" >"$WORK/os-release"
    OS_RELEASE_FILE="$WORK/os-release" bash -c \
        'source "$1/scripts/lib/common.sh"; detect_distribution; echo "$DISTRO_FAMILY"' _ "$ROOT"
}
while IFS='#' read -r expected content; do
    check "family of ${content%%\\n*}" equals "$(family "$content")" "$expected"
done <<'CASES'
debian#ID=debian\n
debian#ID=ubuntu\nID_LIKE=debian\n
debian#ID=linuxmint\nID_LIKE="ubuntu debian"\n
fedora#ID=fedora\n
fedora#ID="rhel"\nID_LIKE="fedora"\n
fedora#ID="rocky"\nID_LIKE="rhel centos fedora"\n
gentoo#ID=gentoo\n
unknown#ID=arch\n
CASES
check "os-release is never executed" bash -c '
    printf "ID=debian\nX=\$(touch %s/executed)\n" "$2" >"$2/os-release"
    export OS_RELEASE_FILE="$2/os-release"
    source "$1/scripts/lib/common.sh"; detect_distribution; [[ ! -e "$2/executed" ]]' _ "$ROOT" "$WORK"

desktop() { env -u DESKTOP_SESSION XDG_CURRENT_DESKTOP="$1" bash -c \
    'source "$1/scripts/lib/common.sh"; detect_desktop; echo "$DESKTOP_NAME"' _ "$ROOT"; }
for pair in ubuntu:GNOME=GNOME KDE=KDE X-Cinnamon=Cinnamon XFCE=XFCE MATE=MATE LXQt=LXQt; do
    check "desktop ${pair%%=*}" equals "$(desktop "${pair%%=*}")" "${pair##*=}"
done

library() { bash -c 'source "$1/scripts/lib/common.sh"; shift; "$@"' _ "$ROOT" "$@"; }
check "version 3.22.1 is enough" library version_at_least 3.22.1 3.22
refute "version 3.9 is older than 3.22" bash -c \
    'source "$1/scripts/lib/common.sh"; version_at_least 3.9 3.22' _ "$ROOT"

for name in debian fedora gentoo; do
    check "package groups of $name" bash -c '
        source "$1/scripts/lib/common.sh"
        DISTRO_FAMILY="$2" DISTRO_ID="$2" DISTRO_VERSION=1
        for group in build runtime java tests; do
            [[ -n "$(package_list "$group")" ]] || exit 1
        done
        [[ "$(package_list build)" == *torrent*crypto*boost*libevent* ]]' _ "$ROOT" "$name"
done
check "alternatives and installed packages are resolved" bash -c '
    source "$1/scripts/lib/common.sh"
    package_list() { printf "%s\n" "new|old" present "none|nothing"; }
    package_installed() { [[ "$1" == present ]]; }
    package_available() { [[ "$1" == old ]]; }
    resolve_packages any
    [[ "${PACKAGES_MISSING[*]}" == old && "${PACKAGES_UNAVAILABLE[*]}" == "none|nothing" ]]' _ "$ROOT"
check "no other compiler is installed when one is suitable" bash -c '
    source "$1/scripts/lib/common.sh"
    package_list() { echo "g++-14>g++-13"; }
    package_installed() { false; }
    package_available() { true; }
    CXX_COMPILER=/usr/bin/g++; resolve_packages any; ((${#PACKAGES_MISSING[@]} == 0)) || exit 1
    CXX_COMPILER=""; resolve_packages any; [[ "${PACKAGES_MISSING[*]}" == g++-14 ]]' _ "$ROOT"

# A new computer has neither CMake, nor Qt, nor a compiler.
mkdir "$WORK/bin"
for tool in bash env uname nproc awk sort head mktemp rm id dirname cat; do
    ln -s "$(command -v "$tool")" "$WORK/bin/$tool"
done
check "detection without any build tool" env PATH="$WORK/bin" "$ROOT/scripts/install.sh" --detect
cp "$WORK/output" "$WORK/detected"
check "the missing tools are reported" grep -q "CMake *: not installed" "$WORK/detected"

# ---- Options --------------------------------------------------------------------
check "install.sh --help" "$ROOT/scripts/install.sh" --help
check "uninstall.sh --help" "$ROOT/scripts/uninstall.sh" --help
refute "unknown option" "$ROOT/scripts/install.sh" --unknown
refute "relative prefix" "$ROOT/scripts/install.sh" --prefix relative
refute "prefix with a space" "$ROOT/scripts/install.sh" --prefix "/opt/my apps"
check "dry run changes nothing" bash -c '
    "$1/scripts/install.sh" --user --no-deps --dry-run --yes </dev/null &&
    [[ -z "$(find "$HOME" -type f)" ]]' _ "$ROOT"

if ((EUID == 0)); then
    printf 'skip the simulated installations: they need a regular user\n%s failures\n' "$FAILURES"
    exit $((FAILURES > 0))
fi

# ---- Installations with a simulated build and a simulated sudo ----------------------
mkdir "$WORK/fake"
cat >"$WORK/fake/sudo" <<FAKE
#!/usr/bin/env bash
# Runs only what stays in the temporary directory. The rest is written in a log.
case "\$*" in *"$ROOT"* | cmake*) echo "root cannot read: \$*" >&2; exit 1 ;; esac
case "\$1" in
    install | rm | rmdir | tee | chmod) for argument in "\$@"; do
            [[ "\$argument" != /* || "\$argument" == "$WORK"/* || "\$argument" == /tmp/* || "\$argument" == "\${TMPDIR:-/tmp}"/* ]] || {
                echo "\$*" >>"$WORK/privileged"; exit 0; }
        done
        exec "\$@" ;;
    *) echo "\$*" >>"$WORK/privileged" ;;
esac
FAKE
cat >"$WORK/fake/cmake" <<'FAKE'
#!/usr/bin/env bash
case "$1" in
    --version) echo "cmake version 3.22.1" ;;
    --build) ;;
    --install)
        printf '#!/bin/sh\necho "$@" >>"%s"\n' "$CLI_LOG" >"$2/cli"
        install -Dm755 /dev/null "$DESTDIR$TEST_PREFIX/bin/meta-search-engine"
        install -Dm755 "$2/cli" "$DESTDIR$TEST_PREFIX/bin/meta-search-engine-cli" ;;
esac
FAKE
for tool in update-desktop-database gtk-update-icon-cache; do
    printf '#!/bin/sh\n' >"$WORK/fake/$tool"
done
chmod +x "$WORK"/fake/*
fake() {
    env PATH="$WORK/fake:$PATH" MSE_INSTALL_STATE="$WORK/state" CLI_LOG="$WORK/cli.log" \
        TEST_PREFIX="${TEST_PREFIX:-$WORK/prefix}" "$@"
}
user_data() {
    mkdir -p "$HOME/.config/meta-search-engine" "$HOME/.local/share/meta-search-engine/catalogs" "$HOME/Downloads"
    touch "$HOME/.config/meta-search-engine/settings.json" "$HOME/.local/share/meta-search-engine/history.db" \
        "$HOME/Downloads/finished.epub"
}

check "installation without reading the sources as root" fake "$ROOT/scripts/install.sh" \
    --prefix "$WORK/prefix" --no-deps --yes
check "the program is installed" test -x "$WORK/prefix/bin/meta-search-engine"
user_data
check "removal from the installed script" fake "$WORK/prefix/share/meta-search-engine/uninstall.sh" --yes
check "nothing remains" bash -c '[[ -z "$(find "$1/prefix" "$1/state" -type f 2>/dev/null)" ]]' _ "$WORK"
check "the stored passwords are deleted" grep -qx forget "$WORK/cli.log"
check "the settings and the history are deleted" test ! -e "$HOME/.config/meta-search-engine" -a \
    ! -e "$HOME/.local/share/meta-search-engine"
check "the downloaded files are kept" test -e "$HOME/Downloads/finished.epub"
refute "a second removal is refused" fake "$ROOT/scripts/uninstall.sh" --yes

export TEST_PREFIX="$HOME/.local"
: >"$WORK/privileged"
check "installation for one user" fake "$ROOT/scripts/install.sh" --user --no-deps --yes
user_data
check "removal that keeps the data" fake "$HOME/.local/share/meta-search-engine/uninstall.sh" --yes --keep-data
check "the data is kept" test -e "$HOME/.local/share/meta-search-engine/history.db" -a \
    -e "$HOME/.config/meta-search-engine/settings.json"
check "the program is removed" test ! -e "$HOME/.local/bin/meta-search-engine" -a \
    ! -e "$HOME/.local/share/meta-search-engine/uninstall.sh"
check "second installation for one user" fake "$ROOT/scripts/install.sh" --user --no-deps --yes
check "complete removal" fake "$HOME/.local/share/meta-search-engine/uninstall.sh" --yes
check "only the downloads remain" equals "$(cd "$HOME" && find . -type f)" ./Downloads/finished.epub
check "no administrator right is used with --user" test ! -s "$WORK/privileged"
unset TEST_PREFIX

# ---- Removal with a corrupted journal ----------------------------------------------
simulate() { # simulate: writes a journal with expected and unexpected paths
    mkdir -p "$WORK/state" "$WORK/prefix/bin" "$WORK/prefix/share/meta-search-engine/lib"
    touch "$WORK/prefix/bin/meta-search-engine" "$WORK/prefix/bin/other" "$WORK/precious" \
        "$WORK/prefix/share/meta-search-engine/lib/common.sh"
    cat >"$WORK/state/journal" <<JOURNAL
prefix $WORK/prefix
file $WORK/prefix/bin/meta-search-engine
file $WORK/prefix/share/meta-search-engine/lib/common.sh
file $WORK/prefix/bin/../../precious
file $WORK/precious
file /etc/passwd
root-file /etc/shadow
JOURNAL
    : >"$WORK/privileged"
}
simulate
check "removal with unexpected paths" fake "$ROOT/scripts/uninstall.sh" --yes --keep-data
check "installed files are deleted" test ! -e "$WORK/prefix/bin/meta-search-engine"
check "own directories are deleted" test ! -e "$WORK/prefix/share/meta-search-engine"
check "the journal is deleted" test ! -e "$WORK/state"
check "other programs are kept" test -e "$WORK/prefix/bin/other"
check "paths outside the prefix are kept" test -e "$WORK/precious"
refute "system files are kept" grep -q "/etc/" "$WORK/privileged"
simulate
check "dry run of the removal" fake "$ROOT/scripts/uninstall.sh" --yes --dry-run
check "the dry run deletes nothing" test -e "$WORK/prefix/bin/meta-search-engine" -a -e "$WORK/state/journal"

printf '%s failures\n' "$FAILURES"
((FAILURES == 0))
