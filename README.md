# Meta Search Engine

Meta Search Engine searches many places at once from one Linux window: web search engines, digital libraries, audio and video platforms, software archives, torrent indexes, the eD2k and Kad networks, Tor, I2P, Hyphanet, Gemini, Gopher and AI agents. It downloads the results too. Tor, the I2P router i2pd, the core of aMule, a BitTorrent client and a small language model are inside the program. It is written in C++23 with Qt 6.

![Search](docs/images/search.png)

## What it does

- **One search, many sources**: more than 4,300 entries in the catalogs, sorted by subject. 1,170 of them answer programs, or can be opened with your words. Identical results are merged and ranked together.
- **Plain words**: write "free novels by Jules Verne in epub, less than 5 MB". A language model of your computer, or simple rules, fill in the search form.
- **AI agents**: Claude, ChatGPT, Gemini, Mistral, Perplexity, Ollama and others, or any MCP server, search the web next to the other sources. They are off by default, need your own key, and have a monthly limit.
- **47 subjects**: medicine, law, patents, space, maps, music, source code... Choose one, and the program uses all its engines, on the web and on the onion services.
- **Filters**: audio, video, archives, applications or documents, then the format, size, date and language.
- **Ebooks and publications**: Project Gutenberg, Internet Archive, Open Library, arXiv, DOAJ, Wikisource and others, with direct links to the PDF and EPUB files when they exist.
- **Reader**: EPUB, MOBI and PDF open inside the program, which also converts them (EPUB, MOBI, PDF, HTML, text).
- **Audio and video**: YouTube and 66 official channels, ARTE, Odysee, Dailymotion, PeerTube, Mixcloud, Audius, radios... The program [generic-video-downloader](docs/installation.md#audio-and-video-pages), if you installed it, downloads their pages.
- **Abandonware**: the software collections of the Internet Archive, and links to the search pages of specialized sites.
- **Android and iOS**: F-Droid, IzzyOnDroid, Guardian Project, microG, AltStore, SideStore and others, with direct links to the APK and IPA files when they exist.
- **eD2k and Kad**, with the engine of [aMule](https://github.com/amule-org/amule): the same search fields, downloads, and synchronization of the server lists from several sites.
- **Torrents**, with [libtorrent](https://www.libtorrent.org/): free and public domain films, series, animation, documentaries and music by genre, and any Torznab server (Jackett, Prowlarr) with your own accounts.
- **Onion services**, with [Tor](https://www.torproject.org/): 80 onion sources in 25 subjects, without any leak to the regular DNS, and a text reader for the onion pages.
- **Other networks**: I2P with the router i2pd, Hyphanet (Freenet) with its official node, which needs Java, Gemini and Gopher.
- **What works, at a glance**: each start verifies the networks, the agents, the sites and the lists of servers, with a progress bar and the reason of each failure.
- **Traffic**: received and sent data, packets and requests of each protocol.
- **Steady bandwidth**: an optional smoothing of the incoming and outgoing traffic, and reduced speeds at chosen hours.
- **History**: resume a previous search with all its filters. The links of the torrents found and downloaded are kept: copy them, or download them again.
- **Accounts**: a user name and a password for each site, in *Settings > Accounts of the sites*. The program fills in the login page by itself, searches, and downloads the torrents with the same account.
- **Your own sources**: JSON, RSS/Atom, Torznab, HTML or a simple link, with a user name, a password or an API key.
- **Changed domain?** The program asks the DNS and the registry of a domain, follows its redirections and proposes the new address.
- **Downloads**: percentage, speed and state of each file, pause and resume, one folder for the files in progress, one for the finished files, and a page to inspect them and open your file manager.
- **Twelve languages**: English, French, German, Dutch, Spanish, Italian, Portuguese, Indonesian, Traditional Chinese, Japanese, Russian and Korean.

> [!IMPORTANT]
> A search engine does not know whether you may download a file. Each source has a label: free content, mixed rights or unverified rights. Sites whose purpose is to distribute works without permission are not in the catalogs.

## Install

```bash
git clone https://github.com/thierryg/meta-search-engine.git
cd meta-search-engine
scripts/install.sh
```

Run the script as a regular user: it calls `sudo` when needed. It detects the distribution and the desktop, installs the libraries, builds the engines and the program, and installs them. The first build takes several minutes, because it compiles aMule, Tor, i2pd and llama.cpp from their verified source code.

| Family | Distributions |
|---|---|
| Debian | Debian 12+, Ubuntu 22.04+, Linux Mint 21+ |
| Fedora | Fedora, RHEL, Rocky Linux, AlmaLinux 9+ |
| Gentoo | OpenRC or systemd |

`scripts/install.sh --help` lists the options, such as `--user` for an installation in `~/.local`. [docs/installation.md](docs/installation.md) explains the networks, the ports and SearXNG.

To remove everything that was added:

```bash
/usr/local/share/meta-search-engine/uninstall.sh
```

## Use

Type words, choose a type if you want one, and press Enter. The results arrive while the sources answer.

| | |
|---|---|
| ![Filters](docs/images/filters.png) | ![Sources](docs/images/sources.png) |
| **Filters.** Extensions, sizes, dates, language and family of sources. | **Sources.** Enable, edit, add an account, verify the domain. |
| ![Finished files](docs/images/finished-files.png) | ![eD2k servers](docs/images/servers.png) |
| **Finished files.** Inspect them, then open the file manager. | **eD2k and Kad.** Verified and merged lists of servers. |
| ![Transfers](docs/images/transfers.png) | ![BitTorrent settings](docs/images/settings-torrent.png) |
| **Transfers.** Percentage, speed and state of every download. | **BitTorrent.** Speeds, sharing, port and encryption. |
| ![Links of the torrents](docs/images/torrents.png) | ![History](docs/images/library.png) |
| **Torrents.** The links found and downloaded are kept. | **History.** Resume a search with its filters. |
| ![Settings](docs/images/settings-downloads.png) | ![Dark theme](docs/images/search-dark.png) |
| **Settings.** Every option has a search box and an explanation. | **Dark theme.** Follows the desktop, or your choice. |
| ![Home](docs/images/home.png) | ![Verification](docs/images/check.png) |
| **Home.** The state of each network, and the last searches. | **Verification.** Each connection, at the start or on demand, with its state and a switch. |
| ![Traffic](docs/images/traffic.png) | ![Reader](docs/images/book.png) |
| **Traffic.** Data, packets and requests by protocol. | **Reader.** EPUB, MOBI and PDF, with their conversion. |
| ![AI agents](docs/images/settings-agents.png) | ![I2P settings](docs/images/settings-i2p.png) |
| **AI agents.** Your keys, the models and the use of the month. | **I2P.** As many options as the original router. |

Only the sources that answer programs are enabled at the first start. The general web engines refuse them, so they appear as links that open in the browser. For real web results in the list, [run your own SearXNG](docs/installation.md#searxng) and enable the source *SearXNG (own instance)*.

### Command line

```bash
meta-search-engine-cli search --category document --ext pdf,epub jules verne
meta-search-engine-cli search --topic medicine --group onion aspirin
meta-search-engine-cli download LINK      # file, torrent, magnet or ed2k link
meta-search-engine-cli servers            # download and verify the lists of eD2k servers
meta-search-engine-cli ask "free novels by Jules Verne in epub"
meta-search-engine-cli convert book.epub book.mobi
meta-search-engine-cli watch              # which sites still answer
meta-search-engine-cli mcp                # server for the AI agents (Model Context Protocol)
meta-search-engine-cli domain example.org # DNS, registry, redirections
meta-search-engine-cli --help
```

## Security

- A source cannot reach your local network: the address is verified when the connection opens, after the DNS answer.
- The passwords are in the password manager of the desktop (GNOME Keyring, KWallet, KeePassXC), never in a file.
- The onion searches only use Tor, and the I2P searches only use I2P. If the network stops, they fail instead of using the regular one.
- Every address is first tried with `https`. The names of the sites are asked with an encrypted DNS, which does not use the DNS of your network; one setting goes back to it.
- The AI agents receive the text of your searches, on the servers of their company. The local model does not send anything.
- Tor, I2P, eD2k, Kad and the AI agents stay off until you accept them. BitTorrent, eD2k and Kad show your IP address to the other users: the program says so first.
- A downloaded file is displayed, never opened by the program.

The details and the limits are in [docs/architecture.md](docs/architecture.md). To report a problem, see [SECURITY.md](SECURITY.md).

## Documentation

| Document | Content |
|---|---|
| [Architecture](docs/architecture.md) ([PDF](docs/architecture.pdf)) | Components, classes, sequences, patterns, security |
| [Networks](docs/networks.md) | eD2k, Kad, BitTorrent, Hyphanet, Tor, I2P: protocols and workflows |
| [Installation](docs/installation.md) | Options, networks, ports, problems |
| [Sources](docs/sources.md) | Catalogs, format of a source, examples |
| [Development](docs/development.md) | Build, tests, translations, tools |

## License

The source code of this project has the [MIT license](LICENSE).

The program that you build contains aMule, which is under the GNU GPL. **If you distribute the compiled program, you must distribute it as a whole under the GPL, with its source code.** `scripts/install.sh --without-ed2k` builds it without aMule and without this obligation. The licenses of the other components are in [THIRD_PARTY.md](THIRD_PARTY.md). This project is not affiliated with them.
