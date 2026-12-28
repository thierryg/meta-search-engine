#!/usr/bin/env bash
# Tests of the command line with a temporary home directory and a local web server. No
# request leaves the computer and the password manager of the desktop is not used.
set -uo pipefail

CLI="$1"
WORK="$(mktemp -d)"
SERVER=""
cleanup() {
    [[ -z "$SERVER" ]] || kill "$SERVER" 2>/dev/null
    rm -rf -- "$WORK"
}
trap cleanup EXIT
export HOME="$WORK/home" DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent"
export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share"
mkdir -p "$XDG_CONFIG_HOME/meta-search-engine" "$WORK/www"
FAILURES=0

expect() { # expect DESCRIPTION STATUS PATTERN COMMAND...
    local description="$1" expected="$2" pattern="$3" status=0
    shift 3
    timeout 30 "$@" >"$WORK/output" 2>&1 </dev/null || status=$?
    if [[ "$status" == "$expected" ]] && { [[ -z "$pattern" ]] || grep -Eq -- "$pattern" "$WORK/output"; }; then
        printf 'ok   %s\n' "$description"
    else
        printf 'FAIL %s (status %s, expected %s)\n' "$description" "$status" "$expected"
        head -n 20 "$WORK/output" | sed 's/^/     /'
        FAILURES=$((FAILURES + 1))
    fi
}

expect "version" 0 "^meta-search-engine [0-9]" "$CLI" --version
expect "help" 0 "Usage:" "$CLI" --help
expect "unknown command" 1 "Usage:" "$CLI" unknown
expect "help of the search" 0 "min-size" "$CLI" search --help
expect "list of the sources" 0 "internet-archive|gutenberg" "$CLI" sources
expect "every setting is listed" 0 "^downloadFolder = " "$CLI" config
expect "a setting is changed" 0 "" "$CLI" config resultsPerSource 25
expect "the change is saved" 0 "^resultsPerSource = 25$" "$CLI" config
expect "a value out of range is refused" 1 "Error" "$CLI" config resultsPerSource 100000
expect "a wrong type is refused" 1 "Error" "$CLI" config torEnabled maybe
expect "an unknown setting is refused" 1 "unknown setting" "$CLI" config nothing 1
expect "an unknown source is refused" 1 "unknown source" "$CLI" sources enable nothing
expect "an unknown category is refused" 1 "unknown category" "$CLI" search --category music test
expect "an invalid size is refused" 1 "invalid size" "$CLI" search --min-size big test
expect "an invalid date is refused" 1 "invalid date" "$CLI" search --after yesterday test
expect "a search needs words" 1 "no words" "$CLI" search
expect "the subjects are listed" 0 "medicine" "$CLI" topics
expect "an unknown subject is refused" 1 "subject|topic" "$CLI" search --topic nothing test
expect "a password is never written in a file" 1 "no password storage" "$CLI" password gutenberg
expect "forget without any storage" 0 "" "$CLI" forget
expect "a wrong link is refused" 1 "Error" "$CLI" download "file:///etc/passwd"
expect "eD2k needs the agreement of the user" 1 "Connect to the eD2k" "$CLI" download "ed2k://|file|a.pdf|5|0123456789abcdef0123456789abcdef|/"

expect "the models are listed" 0 "GB|GiB|MiB" "$CLI" models
expect "an unknown model is refused" 1 "Error|unknown" "$CLI" models download nothing
expect "a sentence is understood without a model" 0 "epub" "$CLI" ask --plan "free novels by Jules Verne in epub, less than 5 MB"
expect "help of the watcher" 0 "Usage|--" "$CLI" watch --help
expect "a book that does not exist" 1 "Error" "$CLI" convert "$WORK/none.epub" "$WORK/none.txt"
printf '<h1>One</h1><p>The Nautilus dives.</p>' >"$WORK/book.html"
expect "a book is converted to EPUB" 0 "" "$CLI" convert "$WORK/book.html" "$WORK/book.epub"
expect "and to MOBI" 0 "" "$CLI" convert "$WORK/book.epub" "$WORK/book.mobi"
expect "and back to text" 0 "" "$CLI" convert "$WORK/book.mobi" "$WORK/book.txt"
expect "the text is complete" 0 "The Nautilus dives" cat "$WORK/book.txt"
expect "the bandwidth is not smoothed by default" 0 "^smoothDownload = (false|off|no)$" "$CLI" config
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}}}' \
    '{"jsonrpc":"2.0","id":2,"method":"tools/list"}' >"$WORK/mcp"
if timeout 30 "$CLI" mcp <"$WORK/mcp" 2>/dev/null | grep -q '"tools"'; then
    printf 'ok   server for the agents\n'
else
    printf 'FAIL server for the agents\n'; FAILURES=$((FAILURES + 1))
fi

if command -v python3 >/dev/null; then
    cat >"$WORK/www/results.json" <<'JSON'
{"items": [
  {"name": "Around the World in Eighty Days", "link": "https://library.example.org/1.epub", "bytes": 734003, "year": "1873-01-30"},
  {"name": "Dangerous", "link": "javascript:alert(1)", "bytes": 1},
  {"name": "The Mysterious Island", "link": "https://library.example.org/2.pdf", "bytes": 5242880, "year": "1875-01-01"}]}
JSON
    python3 -I - "$WORK/www" "$WORK/port" <<'PYTHON' &
import functools, http.server, sys
class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *arguments): pass
with http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=sys.argv[1])) as server:
    open(sys.argv[2] + ".new", "w").write(str(server.server_address[1]))
    __import__("os").rename(sys.argv[2] + ".new", sys.argv[2])
    server.serve_forever()
PYTHON
    SERVER=$!
    for _ in {1..100}; do [[ -s "$WORK/port" ]] && break; sleep 0.05; done
    sources="$XDG_CONFIG_HOME/meta-search-engine/sources.json"
    cat >"$sources" <<JSON
{"format": 1, "sources": [{"id": "local-library", "name": "Local library", "group": "ebook", "kind": "json",
  "enabled": true, "categories": ["document"], "url": "http://127.0.0.1:$(cat "$WORK/port")/results.json?q={query}",
  "options": {"local": true, "items": "items", "fields": {"title": "name", "url": "link", "size": "bytes", "date": "year"}}}]}
JSON
    expect "a user source is found" 0 "local-library" "$CLI" sources
    expect "search in a real server" 0 "The Mysterious Island" "$CLI" search --source local-library jules verne
    expect "filter on the size" 0 "Around the World" "$CLI" search --source local-library --max-size 1M jules verne
    if grep -q Mysterious "$WORK/output"; then
        printf 'FAIL the size filter\n'; FAILURES=$((FAILURES + 1))
    fi
    expect "JSON output" 0 '"url": "https://library.example.org/1.epub"' "$CLI" search --json --source local-library verne
    if grep -q javascript "$WORK/output"; then
        printf 'FAIL a dangerous address was accepted\n'; FAILURES=$((FAILURES + 1))
    fi
fi
printf '%s failures\n' "$FAILURES"
((FAILURES == 0))
