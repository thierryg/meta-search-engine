# Changelog

## 2.1.0

- Search in plain words, with a language model that runs inside the program (llama.cpp) or with simple rules. The larger models also choose the best results.
- AI agents as sources: Anthropic, OpenAI, Google, Mistral, Perplexity, local servers such as Ollama, and MCP servers. Keys in the password manager, monthly limit, agreement before the first request. The command `mcp` offers the search to other agents.
- I2P with the integrated router i2pd, Hyphanet (Freenet), Gemini and Gopher. Text reader for their pages.
- Catalogs: 1,174 sources and 3,177 search engines, by subject and language; 13 new audio and video sources and the official channels of 55 broadcasters and publishers.
- Audio and video pages are downloaded by the separate program generic-video-downloader, when it is installed.
- Reader of EPUB, MOBI and PDF, and conversion between EPUB, MOBI, PDF, HTML and text.
- Verification of every connection at the start, with a progress bar. The home page shows what works.
- *Settings > Assistant* and the command `models download` accept any model in the format GGUF of huggingface.co, besides those of the catalog.
- The window stays responsive during the verification of many sites.
- In this window, a switch for each network and each agent chooses what the program uses now and at each start. A badge shows the state: green with a check mark, red with a cross. It follows the connection.
- I2P leaves the network when it is disabled. To enable it again, restart the program.
- Torrents: the details of a result show its link, with a button that copies it. The page *History* keeps the links found and downloaded, to copy them or to download them again.
- Kad connects when it is enabled after the eD2k servers, and downloads its first contacts again after a failure.
- Hyphanet: its official node is installed with the program, which starts it, follows its connection and stops it. It needs Java. The node of the user can still be used.
- New document about the networks: protocols, architecture and workflows.
- Watcher of the sites and of the lists of servers: availability, certificate, new address, export in CSV, JSON or YAML. A new address is never used without an agreement.
- Page *Traffic*: data, packets and requests by protocol.
- Previous searches can be resumed from the home page and from the history.
- Optional smoothing of the incoming and outgoing bandwidth, and reduced speeds at chosen hours.
- Settings organized by network, with the options of the original programs: 176 settings, and a free field for the others.
- Encrypted DNS, `https` first, TLS 1.2 or later.
- *Select all* and *Deselect all* in every list. New home page, page of the sources by family.

## 2.0.0

The program is self-contained: it no longer starts or needs aMule, qBittorrent or Tor.

- eD2k and Kad with the integrated core of aMule 3.2.0: search fields of aMule, downloads, servers.
- Integrated BitTorrent client (libtorrent) and direct downloads of files, which continue after a restart.
- Integrated Tor, a text reader for the onion pages, and an option to send every search through Tor.
- Page *Transfers* with the percentage, the speed and the state of each download; state of the networks at the bottom of the window.
- 47 subjects. More than 760 web search engines and 80 onion sources sorted by subject; option `--topic` of the command line.
- New sources: publications, manuals, official documents, alternative Android and iOS repositories, free torrents by genre.
- *Settings > Accounts of the sites*: user name and password for each search engine of torrents, login page of the site filled in automatically, test of the account, and a window that adds a site in a few fields.
- HTML sources without reading rules: the rows of the page that contain the words become the results.
- Command `account`, which tests a stored account. Command `download`. The command `status` tests the integrated networks.
- Two processes of the program can use Tor at the same time.
- The settings of the external clients are removed. The previous settings are kept for everything else.
- The compiled program is now under the GPL, because it contains aMule. The source code stays under the MIT license.

## 1.0.0

First version.

- One search over the web, digital libraries, software archives, torrent indexes, eD2k, Kad and onion services.
- Filters on the type, format, size, date and language; merged results with a common ranking.
- Catalogs of sources that can be synchronized, and sources added by the user (JSON, RSS, Torznab, HTML or link). Buttons to select or deselect every displayed source.
- Synchronization of the lists of eD2k servers, with verification, for aMule.
- Downloads through qBittorrent and aMule, with the folders of the downloads in progress and of the finished downloads.
- Page of the finished files, which opens the file manager chosen in the settings.
- Verification of a domain with the DNS and its registry, and detection of a change of address.
- Accounts stored in the password manager of the desktop.
- Command line, history, favorites, light and dark themes, twelve languages.
- Installation and removal on Debian, Ubuntu, Linux Mint, Fedora, RHEL, Rocky Linux, AlmaLinux and Gentoo.
