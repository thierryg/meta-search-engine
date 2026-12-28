#!/usr/bin/env bash
# Undoes the actions of install.sh, which are recorded in a journal: files, packages,
# repositories, stored passwords, configuration and history. The downloaded files are kept.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: uninstall.sh [options]

Options:
  --user            Undo the installation made with "install.sh --user"
  --keep-data       Keep the settings, the history, the favorites and the passwords
  --keep-packages   Keep the packages added by the installation
  --yes             Do not ask for a confirmation
  --dry-run         Show the commands without running them
  --help            Show this help
TEXT
}

KEEP_PACKAGES=0
KEEP_DATA=0
SCOPE=system
# The installed copy of this script knows its own scope.
[[ "$SCRIPT_DIR" != "$HOME/.local/share/$APP_ID" ]] || SCOPE=user

parse_arguments() {
    while (($#)); do
        case "$1" in
            --user) SCOPE=user ;;
            --keep-data) KEEP_DATA=1 ;;
            --keep-packages) KEEP_PACKAGES=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

# is_safe_path PATH PREFIX: a damaged journal must not lead outside of the prefix.
is_safe_path() { [[ "$1" == "$2"/* && "$1" != *"/../"* && "$1" != *"/.." ]]; }

stop_program() {
    local prefix="$1" pid
    while IFS= read -r pid; do
        # Only this installation is concerned, not a development build.
        if [[ "$(readlink "/proc/$pid/exe" 2>/dev/null)" == "$prefix/bin/meta-search-engine"* ]]; then
            info "Stopping Meta Search Engine"
            run kill "$pid" || true
        fi
    done < <(pgrep -u "$(id -u)" -f "^$prefix/bin/meta-search-engine" 2>/dev/null || true)
}

# The passwords are in the password manager of the desktop: only the program can find them.
remove_data() {
    local config="${XDG_CONFIG_HOME:-$HOME/.config}/$APP_ID" data="${XDG_DATA_HOME:-$HOME/.local/share}/$APP_ID"
    local cli="$1/bin/meta-search-engine-cli"
    if [[ "$KEEP_DATA" == 0 ]] &&
        ! ask "Delete the settings, the history, the favorites and the stored passwords?" y; then
        KEEP_DATA=1
    fi
    if [[ "$KEEP_DATA" == 1 ]]; then
        info "Keeping the settings and the history: a new installation will use them"
        return 0
    fi
    info "Deleting the settings, the history and the stored passwords"
    if [[ -x "$cli" ]]; then
        run timeout 60 "$cli" forget >/dev/null || warn "The stored passwords could not be deleted."
    fi
    run rm -rf -- "$config"
    if [[ "$SCOPE" == user && -d "$data" ]]; then
        # With --user, the installed scripts are in the same directory as the data.
        run find "$data" -mindepth 1 -maxdepth 1 ! -name uninstall.sh ! -name lib -exec rm -rf -- {} +
    else
        run rm -rf -- "$data"
    fi
    detail "The downloaded files are kept."
}

remove_files() {
    local prefix="$1" file directory
    info "Removing the files"
    while IFS= read -r file; do
        if ! is_safe_path "$file" "$prefix"; then
            warn "Ignoring an unexpected path: $file"
            continue
        fi
        if [[ -e "$file" || -L "$file" ]]; then
            as_owner rm -f -- "$file"
        fi
        # Only the directories named after the application are ours.
        directory="$(dirname -- "$file")"
        while [[ "$directory" == *"/$APP_ID"* ]]; do
            as_owner rmdir -- "$directory" 2>/dev/null || break
            directory="$(dirname -- "$directory")"
        done
    done < <(recorded file)
    if recorded root-file | grep -qx "/etc/portage/package.use/$APP_ID"; then
        as_root rm -f -- "/etc/portage/package.use/$APP_ID"
    fi
    if ! compgen -G "$prefix/share/applications/*.desktop" >/dev/null; then
        # The cache was created by the installation and nothing uses it anymore.
        as_owner rm -f -- "$prefix/share/applications/mimeinfo.cache"
    elif command -v update-desktop-database >/dev/null; then
        as_owner update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
    fi
}

remove_recorded_packages() {
    local -a packages=() installed=()
    local package
    mapfile -t packages < <(recorded package)
    ((${#packages[@]})) || return 0
    if [[ "$KEEP_PACKAGES" == 1 ]]; then
        info "Keeping the ${#packages[@]} packages added by the installation"
        return 0
    fi
    mapfile -t installed < <(LC_ALL=C comm -12 <(printf '%s\n' "${packages[@]}" | LC_ALL=C sort -u) \
        <(list_installed_packages))
    ((${#installed[@]})) || return 0
    info "Packages added by the installation:"
    for package in "${installed[@]}"; do
        detail "$package"
    done
    if ask "Remove these ${#installed[@]} packages?" y; then
        remove_packages "${installed[@]}" ||
            warn "The packages were kept, because other software uses them."
    fi
}

disable_repositories() {
    local repository
    while IFS= read -r repository; do
        info "Disabling the $repository repository"
        as_root dnf config-manager --set-disabled "$repository" || true
    done < <(recorded repository)
}

main() {
    parse_arguments "$@"
    detect_distribution
    setup_privileges
    set_journal "$SCOPE"
    if [[ ! -r "$JOURNAL" ]]; then
        [[ "$SCOPE" == user ]] || detail "For an installation made with --user, add the option --user."
        die "No installation was found (missing journal: $JOURNAL)."
    fi
    local prefix
    prefix="$(recorded prefix | tail -n 1)"
    if [[ -n "$prefix" ]]; then
        info "Removing Meta Search Engine from $prefix"
    else
        info "Undoing an incomplete installation"
        prefix=/nonexistent
    fi
    ask "Continue?" y || die "Cancelled."

    stop_program "$prefix"
    remove_data "$prefix"
    disable_repositories
    remove_recorded_packages
    remove_files "$prefix"
    as_owner rm -f -- "$JOURNAL"
    as_owner rmdir -- "$STATE_DIR" 2>/dev/null || true
    info "Meta Search Engine was removed"
}

main "$@"
exit 0
