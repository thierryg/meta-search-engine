#!/usr/bin/env bash
# Installs Meta Search Engine: detects the distribution and the desktop, installs the
# dependencies, builds the program and installs it. Every action is recorded in a journal
# that uninstall.sh uses to undo it.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(dirname -- "$SCRIPT_DIR")"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: scripts/install.sh [options]

Options:
  --user            Install in ~/.local instead of /usr/local
  --prefix DIR      Install in another directory
  --no-deps         Do not install any package
  --without-ed2k    Build without the code of aMule: the program is then not under the GPL
  --without-i2p     Build without the I2P router
  --without-hyphanet  Install without the node of Hyphanet, which needs Java
  --without-llm     Build without the local language models
  --deps-only       Install the packages, then exit (to develop the program)
  --with-tests      Build and run the tests before installing
  --yes             Accept the default answer to every question
  --dry-run         Show the commands without running them
  --detect          Show the detected system, then exit
  --help            Show this help
TEXT
}

PREFIX=/usr/local
SCOPE=system
WITH_DEPS=1
WITH_ED2K=ON
WITH_I2P=ON
WITH_HYPHANET=ON
WITH_LLM=ON
WITH_TESTS=0
DETECT_ONLY=0
DEPS_ONLY=0
BUILD_DIR=""

parse_arguments() {
    while (($#)); do
        case "$1" in
            --user) PREFIX="$HOME/.local" SCOPE=user ;;
            --prefix)
                [[ "${2:-}" == /?* && "$2" != *[[:space:]]* ]] ||
                    die "--prefix needs an absolute path without spaces."
                PREFIX="${2%/}"
                shift ;;
            --no-deps) WITH_DEPS=0 ;;
            --without-ed2k) WITH_ED2K=OFF ;;
            --without-i2p) WITH_I2P=OFF ;;
            --without-hyphanet) WITH_HYPHANET=OFF ;;
            --without-llm) WITH_LLM=OFF ;;
            --deps-only) DEPS_ONLY=1 ;;
            --with-tests) WITH_TESTS=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --detect) DETECT_ONLY=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

cleanup() { [[ -z "$BUILD_DIR" ]] || rm -rf -- "$BUILD_DIR"; }

on_error() {
    printf 'Error: the installation stopped (%s, line %s).\n' "$1" "$2" >&2
    printf 'Run scripts/uninstall.sh to undo the steps already done.\n' >&2
}

# RHEL, Rocky Linux and AlmaLinux provide the Qt 6 headers in optional repositories.
enable_enterprise_repositories() {
    is_enterprise_linux || return 0
    if ! dnf -q repolist --enabled | grep -E '^(crb|codeready-builder)' >/dev/null; then
        info "Enabling the CodeReady Builder repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            as_root subscription-manager repos --enable \
                "codeready-builder-for-rhel-${DISTRO_VERSION%%.*}-$(uname -m)-rpms"
        else
            package_installed dnf-plugins-core || install_packages dnf-plugins-core
            as_root dnf config-manager --set-enabled crb
            record repository crb
        fi
    fi
    if ! package_installed epel-release; then
        info "Enabling the EPEL repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            install_packages "https://dl.fedoraproject.org/pub/epel/epel-release-latest-${DISTRO_VERSION%%.*}.noarch.rpm"
        else
            install_packages epel-release
        fi
    fi
}

# These USE flags are needed. The desktop profiles already enable most of them.
configure_portage() {
    [[ "$DISTRO_FAMILY" == gentoo ]] || return 0
    local directory=/etc/portage/package.use flags
    flags="dev-qt/qtbase concurrent dbus gui network widgets"$'\n'"dev-qt/qttools linguist"
    [[ -e "$directory/$APP_ID" ]] && return 0
    if [[ -f "$directory" ]]; then
        warn "$directory is a file, so it was not modified. Check that it contains: $flags"
        return 0
    fi
    info "Setting USE flags in $directory/$APP_ID"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] $flags"
        return 0
    fi
    record root-file "$directory/$APP_ID"
    "${SUDO[@]}" mkdir -p "$directory"
    printf '%s\n' "$flags" | "${SUDO[@]}" tee "$directory/$APP_ID" >/dev/null
}

install_dependencies() {
    if [[ "$WITH_DEPS" == 0 ]]; then
        info "Skipping the packages (--no-deps)"
        return 0
    fi
    if [[ "$DISTRO_FAMILY" == unknown ]]; then
        warn "This distribution is not supported by the automatic installation of packages."
        detail "Install a C++23 compiler, CMake 3.22, pkg-config, Qt 6.2 (Widgets, Network, Svg, Linguist),"
        detail "libcurl, zlib, SQLite, libsecret, libtorrent-rasterbar 2.0, Crypto++, Boost, libevent and"
        detail "OpenSSL with their headers, make and patch. Then run this script again with --no-deps."
        exit 1
    fi

    local -a groups=(build runtime)
    [[ "$WITH_HYPHANET" == OFF ]] || groups+=(java)
    [[ "$WITH_TESTS" == 0 && "$DEPS_ONLY" == 0 ]] || groups+=(tests)

    local before after entry
    before="$(list_installed_packages)"
    info "Searching for packages"
    enable_enterprise_repositories
    configure_portage
    refresh_packages
    resolve_packages "${groups[@]}"
    for entry in "${PACKAGES_UNAVAILABLE[@]}"; do
        warn "Not available in the repositories: $entry"
    done
    if ((${#PACKAGES_MISSING[@]} == 0)); then
        detail "Every available dependency is already installed."
    else
        detail "To install: ${PACKAGES_MISSING[*]}"
        ask "Install these ${#PACKAGES_MISSING[@]} packages?" y || die "Cancelled."
        local -a kept
        mapfile -t kept < <(list_kept_configurations)
        record configuration "${kept[@]}"
        # A failure can leave some packages: they are recorded before stopping.
        local status=0
        install_packages "${PACKAGES_MISSING[@]}" || status=$?
        if [[ "$DRY_RUN" == 0 ]]; then
            after="$(list_installed_packages)"
            local -a added
            mapfile -t added < <(LC_ALL=C comm -13 <(printf '%s\n' "$before") <(printf '%s\n' "$after"))
            record package "${added[@]}"
        fi
        ((status == 0)) || die "The packages could not be installed. Run scripts/uninstall.sh to undo this step."
    fi
}

check_build_requirements() {
    detect_build_environment
    [[ "$DRY_RUN" == 1 ]] && return 0
    [[ -n "$CXX_COMPILER" ]] || die "No compiler supports C++23. GCC 12 or later is required."
    version_at_least "$CMAKE_VERSION" 3.22 ||
        die "CMake 3.22 or later is required (found: ${CMAKE_VERSION:-none})."
    version_at_least "$QT_VERSION" 6.2 ||
        die "Qt 6.2 or later is required (found: ${QT_VERSION:-none})."
    local free
    free="$(df -Pm "${TMPDIR:-/tmp}" | awk 'NR == 2 { print $4 }')"
    ((free > 2500)) || die "The build needs 2500 MB in ${TMPDIR:-/tmp} (available: $free MB)."
}

build_and_install() {
    info "Building with ${CXX_COMPILER:-the default compiler}, $BUILD_JOBS jobs"
    detail "The source code of the engines is downloaded and verified. This takes several minutes."
    BUILD_DIR="$(mktemp -d)"
    local tests=OFF
    [[ "$WITH_TESTS" == 1 ]] && tests=ON
    run cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -G "$BUILD_GENERATOR" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        ${CXX_COMPILER:+-DCMAKE_CXX_COMPILER="$CXX_COMPILER"} -DMSE_BUILD_TESTS="$tests" \
        -DMSE_WITH_ED2K="$WITH_ED2K" -DMSE_WITH_I2P="$WITH_I2P" -DMSE_WITH_HYPHANET="$WITH_HYPHANET" -DMSE_WITH_LLM="$WITH_LLM" -DMSE_ENGINE_JOBS="$BUILD_JOBS"
    run cmake --build "$BUILD_DIR" --parallel "$BUILD_JOBS"
    if [[ "$WITH_TESTS" == 1 ]]; then
        run ctest --test-dir "$BUILD_DIR" --parallel "$BUILD_JOBS" --output-on-failure
    fi

    info "Installing in $PREFIX"
    # The sources can be on a file system that root cannot read, such as sshfs or NFS.
    # The user therefore prepares every file in the build directory, and administrator
    # rights are only used to copy from there.
    local stage="$BUILD_DIR/stage" share="$PREFIX/share/$APP_ID" file
    run env DESTDIR="$stage" cmake --install "$BUILD_DIR"
    run install -Dm755 "$SCRIPT_DIR/uninstall.sh" "$stage$share/uninstall.sh"
    run install -Dm644 "$SCRIPT_DIR/lib/common.sh" "$stage$share/lib/common.sh"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] copy the prepared files to $PREFIX"
    else
        local -a files
        mapfile -t files < <(cd "$stage" && find . -type f | sed 's/^\.//')
        # Record before copying: an interrupted copy can then be undone too.
        record prefix "$PREFIX"
        record file "${files[@]}"
        for file in "${files[@]}"; do
            "${FILE_SUDO[@]}" install -D -m "$(stat -c %a "$stage$file")" "$stage$file" "$file"
        done
    fi
    if command -v update-desktop-database >/dev/null; then
        as_owner update-desktop-database -q "$PREFIX/share/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null && [[ -e "$PREFIX/share/icons/hicolor/index.theme" ]]; then
        as_owner gtk-update-icon-cache -qtf "$PREFIX/share/icons/hicolor" || true
    fi
}

# The commands that depend on the desktop are only advice: nothing is changed there.
desktop_advice() {
    if [[ "$DESKTOP_NAME" == none ]]; then
        detail "No desktop session was found. The command line works without one."
    elif ! command -v gnome-keyring-daemon >/dev/null && ! command -v kwalletd6 >/dev/null &&
        ! command -v kwalletd5 >/dev/null && ! command -v keepassxc >/dev/null; then
        warn "No password manager was found (GNOME Keyring, KWallet or KeePassXC)."
        detail "The program will forget the passwords of your accounts when it closes."
    fi
    if [[ "$SCOPE" == user && ":$PATH:" != *":$PREFIX/bin:"* ]]; then
        detail "$PREFIX/bin is not in PATH: open a new session, or use the full path."
    fi
}

main() {
    parse_arguments "$@"
    trap cleanup EXIT
    detect_distribution
    detect_desktop
    detect_build_environment
    print_detection
    [[ "$DETECT_ONLY" == 1 ]] && return 0

    trap 'on_error "${BASH_SOURCE[0]##*/}" "$LINENO"' ERR
    setup_privileges
    set_journal "$SCOPE"
    install_dependencies
    [[ "$DEPS_ONLY" == 1 ]] && return 0
    check_build_requirements
    build_and_install
    info "Meta Search Engine is installed"
    detail "Start it from the application menu, or run: $PREFIX/bin/meta-search-engine"
    desktop_advice
    detail "To remove it, run: $PREFIX/share/$APP_ID/uninstall.sh"
}

main "$@"
