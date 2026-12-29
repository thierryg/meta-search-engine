# Security policy

## Report a vulnerability

Please use the private report form: <https://github.com/thierryg/meta-search-engine/security/advisories/new>. Do not
open a public issue. Describe the version, the distribution, the effect and how to reproduce it. Remove your passwords
and your API keys from the logs and from the configuration files.

## Scope

Important examples: a source that makes the program contact the local network, a password sent to another server or
written in a file, a search that leaves the computer without Tor when Tor is required, a downloaded file that is
executed, a key of an AI agent sent to another server, a page of an I2P or onion site that reaches the regular web, a catalog that starts a program, or a request of BitTorrent,
eD2k or Kad while every search must go through Tor.

The program contains aMule, Tor, i2pd and llama.cpp, and installs the node of Hyphanet. Report a problem of their code to these projects, and tell us so that we update
the version in `engines/CMakeLists.txt`.

Known limits, which are not vulnerabilities, are listed in [docs/architecture.md](docs/architecture.md#19-limits).

## Supported versions

The last released version receives the corrections.
