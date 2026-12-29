# Third-party software

The archives of the first six are downloaded and verified by `engines/CMakeLists.txt`. The others come from the distribution.

| Component | Version | License | Use |
|---|---|---|---|
| [aMule](https://github.com/amule-org/amule) | 3.2.0, modified | GPL-2.0-or-later | `libmse-ed2k.so` |
| [wxWidgets](https://www.wxwidgets.org/) | 3.2.12 | wxWindows Library License 3.1 | Inside `libmse-ed2k.so` |
| [Tor](https://www.torproject.org/) | 0.4.9.18 | BSD-3-Clause | `libmse-tor.so` |
| [i2pd](https://github.com/PurpleI2P/i2pd) | 3.0.0 | BSD-3-Clause | `libmse-i2p.so` |
| [llama.cpp](https://github.com/ggml-org/llama.cpp) | 1.2.0 | MIT | `libmse-llm.so` |
| [Hyphanet](https://github.com/hyphanet/fred) | build 1507 | GPL-2.0-or-later | Node, a separate Java program that is not modified |
| [libtorrent-rasterbar](https://www.libtorrent.org/) | 2.0 or later | BSD-3-Clause | BitTorrent |
| [Crypto++](https://www.cryptopp.com/) | | BSL-1.0 | Used by aMule |
| [Boost](https://www.boost.org/) | | BSL-1.0 | Used by aMule, i2pd and libtorrent |
| [Qt](https://www.qt.io/) | 6.2 or later | LGPL-3.0 | Interface |
| [Qt PDF](https://doc.qt.io/qt-6/qtpdf-index.html) | 6.2 or later, optional | LGPL-3.0, contains PDFium (BSD-3-Clause) | Pages of the PDF files |
| [OpenSSL](https://www.openssl.org/) | | Apache-2.0 | TLS, Tor |
| [libevent](https://libevent.org/) | | BSD-3-Clause | Tor |
| [libcurl](https://curl.se/) | 7.76 or later | curl | Requests |
| [SQLite](https://sqlite.org/) | | Public domain | History |
| [libsecret](https://gitlab.gnome.org/GNOME/libsecret) | | LGPL-2.1-or-later | Passwords |

The countries of the Tor relays come from the files `geoip` of Tor, made with the IPFire Location database (CC BY-SA 4.0).

The language models are not distributed with the program: the user downloads them, and each one has its own license, which the
program displays (Apache-2.0 for those of the catalog). The program generic-video-downloader is not included
either: it runs separately when the user installed it.

The node of Hyphanet comes from its official package, with the Java libraries that it needs. Their licenses are in the file
`copyright`, installed next to them. It runs in its own process, and the program only speaks to it through local connections.

## Consequence of the GPL

The changes made to aMule are in `engines/ed2k`, which is under the GPL, version 2 or later. A program compiled with
`MSE_WITH_ED2K=ON`, the default value, contains aMule. OpenSSL 3 and Qt are compatible with version 3 of the GPL, so the
whole program is distributed under the GPL, version 3. With `MSE_WITH_ED2K=OFF`, it contains no code under the GPL.
