# Development

## Dependencies

| | Minimum | Debian and Ubuntu | Fedora | Gentoo |
|---|---|---|---|---|
| Compiler | GCC 12 | `g++-12` or later | `gcc-c++` | `sys-devel/gcc` |
| CMake, Ninja | 3.22 | `cmake ninja-build` | `cmake ninja-build` | `dev-build/cmake dev-build/ninja` |
| Qt | 6.2 | `qt6-base-dev qt6-svg-dev qt6-tools-dev qt6-l10n-tools` | `qt6-qtbase-devel qt6-qtsvg-devel qt6-qttools-devel` | `dev-qt/qtbase dev-qt/qtsvg dev-qt/qttools` |
| libcurl | 7.76 | `libcurl4-openssl-dev` | `libcurl-devel` | `net-misc/curl` |
| SQLite, zlib, libsecret | | `libsqlite3-dev zlib1g-dev libsecret-1-dev` | `sqlite-devel zlib-devel libsecret-devel` | `dev-db/sqlite virtual/zlib app-crypt/libsecret` |
| libtorrent-rasterbar | 2.0 | `libtorrent-rasterbar-dev` | `rb_libtorrent-devel` | `net-libs/libtorrent-rasterbar` |
| For aMule | | `libcrypto++-dev libboost-dev patch` | `cryptopp-devel boost-devel patch` | `dev-libs/crypto++ dev-libs/boost` |
| For Tor | | `libevent-dev libssl-dev make` | `libevent-devel openssl-devel make` | `dev-libs/libevent dev-libs/openssl` |
| For i2pd | | `libboost-filesystem-dev libboost-program-options-dev` | `boost-devel` | `dev-libs/boost` |
| Qt PDF (optional) | | `qt6-pdf-dev` | `qt6-qtpdf-devel` | `dev-qt/qtwebengine` |
| GoogleTest | 1.11 | `libgtest-dev libgmock-dev` | `gtest-devel gmock-devel` | `dev-cpp/gtest` |

`scripts/install.sh --deps-only` installs them. On Ubuntu 22.04, the package of the SVG module is `libqt6svg6-dev`.

## Commands

```bash
make            # build in ./build
make test       # every test
make sanitize   # the same with AddressSanitizer and UBSan
make coverage   # with lcov
make lint       # shellcheck
make help       # the others
```

| CMake option | Effect |
|---|---|
| `MSE_BUILD_TESTS` | Tests (enabled by default) |
| `MSE_WARNINGS_AS_ERRORS` | `-Werror` |
| `MSE_SANITIZERS` | AddressSanitizer and UndefinedBehaviorSanitizer |
| `MSE_COVERAGE` | Data for gcov |
| `MSE_WITH_ED2K` | Engine of aMule. `OFF` gives a program without GPL code |
| `MSE_WITH_TOR` | Integrated Tor |
| `MSE_WITH_I2P` | Integrated I2P router |
| `MSE_WITH_HYPHANET` | Installation of the node of Hyphanet, which needs Java when it runs |
| `MSE_WITH_LLM` | Local language models (llama.cpp) |
| `MSE_LLM_NATIVE` | Uses every instruction of this processor. Use `OFF` for a package that other computers install |
| `MSE_ARCHIVES` | Directory with the archives of the engines, for a build without network |
| `MSE_ENGINE_JOBS` | Parallel compilations of the engines |

### Update an engine

Change the version and the SHA-256 in `engines/CMakeLists.txt`. For Tor, compare the archive with the signature of the project. For aMule, verify that the patch still applies, then run `ctest -R ed2k`.

## Tests

| Test | Content |
|---|---|
| `test_domain` | Types, addresses, catalogs, ranking, settings |
| `test_network` | libcurl with a local HTTP server and a local SOCKS proxy, cache, domains |
| `test_providers` | Providers |
| `test_accounts` | Login forms, cookies and accounts, with a local site |
| `test_downloads` | Files, torrents between two local sessions, eD2k engine, Tor |
| `test_storage` | Files, repository of the sources, `server.met`, folders, database |
| `test_services` | Engine, passwords, complete application |
| `test_hidden` | I2P, Hyphanet, Gemini, Gopher, options of the engines, bandwidth, traffic |
| `test_startup` | Watcher of the sites, verification of the connections |
| `test_books` | Formats and conversions of the books |
| `test_agents`, `test_assistant` | AI agents with recorded answers, MCP, sentences, local models |
| `test_searches` | Every shipped source receives the words, and every kind of media is recognized |
| `test_gui` | Pages and translations, without screen |
| `cli`, `scripts` | Shell tests of the program and of the installation |
| `ed2k_transfer` | Real transfer between two eD2k clients in isolated network namespaces; skipped when the system forbids them |
| `translations`, `tools` | Files of the languages, Python tools |

No test uses the Internet, the password manager or the configuration of the developer.

### What the tests do not cover

The public eD2k, Kad and BitTorrent networks are not used by the tests, because they would show the address of the developer to the other users. Try them by hand before a release:

```bash
tests/scripts/test_networks.sh build/src/meta-search-engine-cli
```

This script connects to Tor, eD2k, Kad, I2P, Hyphanet, the agents without a key, Gemini, Gopher, the libraries and the lists of servers, all at the same time, with a temporary profile. It takes from one to three minutes. **The peer-to-peer networks see the address of the computer.** Hyphanet is skipped without Java or without its node.

### Installation in a container

```bash
make container IMAGE=debian:12
```

It installs the program with its packages, starts it in three languages, removes it, then compares the files and the packages with the initial state. The images used are `debian:12`, `ubuntu:22.04`, `ubuntu:24.04`, `fedora:latest`, `rockylinux:9` and `gentoo/stage3`.

## Conventions

- C++23, four spaces, `clang-format` (`make format`). Comments in US English that explain *why*.
- An operation that can fail returns `Result` or `Status`. No exception for an expected failure.
- The header of a class says whether it is thread-safe.
- An external program, the network and the password manager are always behind an interface.
- A new behavior has a test. A fixed defect has a test that failed before.

## Translations

The source texts are in the code, in US English.

```bash
tools/translations.py update              # extract the new texts
tools/translations.py export fr texts.json
tools/translations.py import fr texts.json
tools/translations.py check               # arguments, ellipses, missing texts
```

## Catalogs

`tools/engines.txt` contains the web engines, one on each line, below its `[subject]`: `Name | address with {query} | language`. `tools/onions.txt` does the same for the onion services.

```bash
tools/update-catalogs.py update --tor 127.0.0.1:9050   # request every engine and rebuild search-engines.json
tools/update-catalogs.py check                         # request every address of the catalogs
```

`update --prune` also removes the engines that no longer answer. Without this option they stay, because the choices of the users refer to them.

Without `--tor`, the onion services are kept without a request. Some sites answer slowly or refuse automated requests: verify them in a browser before you remove them.

## Documentation

```bash
make screenshots   # docs/images, with invented results
make pdf           # docs/architecture.pdf
```

`tools/build-architecture-pdf.py` needs Python 3, pandoc, Node.js (for Mermaid) and Chrome or Chromium.
