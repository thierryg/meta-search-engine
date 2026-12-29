# Installation

## Automatic installation

```bash
scripts/install.sh
```

Run it as a regular user. The script:

1. detects the distribution, the desktop, the compiler, CMake and Qt (`--detect` stops here);
2. installs the missing packages after your confirmation;
3. downloads the source code of aMule, wxWidgets, Tor, i2pd and llama.cpp, and the node of Hyphanet, and verifies their SHA-256;
4. builds the engines and the program, then copies them to `/usr/local`;
5. writes each action in a journal, `/var/lib/meta-search-engine-install/journal`.

| Option | Effect |
|---|---|
| `--user` | Installs in `~/.local`. Administrator rights are only used for the packages |
| `--prefix DIR` | Installs in another directory |
| `--no-deps` | Installs no package |
| `--without-ed2k` | Builds without the code of aMule: no eD2k, no Kad, no GPL |
| `--without-i2p` | Builds without the I2P router |
| `--without-hyphanet` | Does not install the node of Hyphanet, nor Java |
| `--without-llm` | Builds without the local language models |
| `--deps-only` | Installs the packages only, with those of the tests |
| `--with-tests` | Runs the tests before the installation |
| `--yes` | Accepts the default answers |
| `--dry-run` | Shows the commands |

### Particular cases

- **RHEL, Rocky Linux, AlmaLinux**: the script enables CodeReady Builder and EPEL, which contain the Qt 6 headers, and installs a newer compiler next to the one of the system.
- **Gentoo**: the USE flags are written in `/etc/portage/package.use/meta-search-engine`. Packages that are not marked as stable are not installed.
- **Another distribution**: install the dependencies listed in [development.md](development.md#dependencies), then use `--no-deps`.
- **Computer without Internet access**: put the archives named in `engines/CMakeLists.txt` in a directory, then build with `cmake -DMSE_ARCHIVES=DIRECTORY`.
- **Memory**: the script limits the number of compilers to the available memory. The build uses about 2.5 GB of temporary space.

## Removal

```bash
/usr/local/share/meta-search-engine/uninstall.sh
```

It reads the journal and removes the files, the packages that the installation added (except those that other software now uses), the repositories that it enabled, the settings, the history and the stored passwords. Your downloaded files are kept.

`--keep-data` keeps the settings, the history and the passwords. `--keep-packages` keeps the packages. After an installation with `--user`, the script is in `~/.local/share/meta-search-engine`.

The settings of the other users of the computer are not modified.

## Networks

Nothing has to be installed next to the program, except Java for Hyphanet: the script does it. Each network starts when you accept it. [networks.md](networks.md) explains how they work.

| Network | Start | Who sees your IP address |
|---|---|---|
| Tor | *Settings > Tor*, or the first search in the family *Onion services* | Your Internet provider sees that you use Tor. The sites do not see you |
| I2P | *Settings > I2P*, or the first search in this family. The first connection takes some minutes | The other routers of the network. The sites do not see you |
| Hyphanet | *Settings > Hyphanet*, or the first search in this family. The first connection takes some minutes | The other nodes of the network |
| Gemini, Gopher | The first search in this family | The sites. Gopher is not encrypted |
| BitTorrent | The first torrent | The trackers and the other users of the torrent |
| eD2k and Kad | *Transfers > eD2k and Kad > Connect* | The servers and the other users |

`meta-search-engine-cli status` tests them, and `status tor`, `ed2k`, `i2p`, `hyphanet` or `agents` tests one part.

### Ports

BitTorrent, eD2k and Kad work better when the other users can open a connection to your computer. BitTorrent asks the router to open its port (UPnP or NAT-PMP). For eD2k and Kad, open the TCP port 4662 and the UDP port 4672 in the router and in the firewall, or choose others in *Settings > eD2k and Kad*. A *low ID* or a *firewalled* state means that these ports are closed: the downloads work, but more slowly.

### What you share

eD2k offers the folder `eMule` of your finished downloads to the other users. Your other downloads stay private. A torrent is sent to the others until the percentage of *Share after the download*, 100 % by default.

### An aMule or a qBittorrent that you already use

They are not modified and can stay installed. To use the same ports, do not run them at the same time.

### Hyphanet (Freenet)

The node of Hyphanet is installed with the program, and needs a Java runtime. It starts with the first search that needs it, or with the program when Hyphanet is enabled, and stops with it. It keeps up to 512 MiB of encrypted pieces of the files of all the users; *Settings > Hyphanet* changes this size and the upload speed.

To use a node that you installed yourself, disable *Use the node of this program*, and verify the address, `http://127.0.0.1:8888` by default.

If it does not connect, read `~/.local/share/meta-search-engine/hyphanet/node.log`.

### Audio and video pages

The sites such as YouTube, ARTE or Mixcloud only give a page. To download its content, install the separate program `generic-video-downloader` (Python); this program finds it in the `PATH` or in `~/.local/bin`, or you choose its path in *Settings > Downloads*. Without it, the page opens in the browser. Three rules apply:

- a content protected by DRM is never downloaded;
- this program does not go through Tor, so it is refused when everything must go through Tor;
- some sites forbid the downloads in their conditions of use: read them.

### AI agents

*Settings > AI agents* contains the agents, the keys and the limit of questions for each month. The key of a company is billed to your account with it. The searches leave your computer: read the conditions of the company about the storage of the requests. Claude Opus 5.6, the default model of the agent *Claude*, needs a retention of 30 days.

### Language model of this computer

*Settings > Assistant* downloads a model from huggingface.co, from 0.8 to 5 GB, and verifies its SHA-256. The small ones understand a sentence. Only the models of 4 billion parameters or more choose the best results well enough. Without a model, simple rules read the sentence.

The button *Another model* downloads any public model in the format GGUF: paste its address on huggingface.co, then choose a file. The program verifies it with the SHA-256 that the site announces, but nobody of this project has tested these models. A model that needs an account, or that is cut in several files, must be downloaded with the browser and copied to the folder of the models. In a terminal: `meta-search-engine-cli models download ADDRESS`.

### SearXNG

The general web engines refuse automated requests, and the public instances of SearXNG refuse the JSON format. Your own instance gives web results in the list:

```bash
mkdir -p ~/searxng && cat > ~/searxng/settings.yml <<'YAML'
use_default_settings: true
server:
  secret_key: "change-this-text"
  limiter: false
search:
  formats: [html, json]
YAML
docker run -d --name searxng -p 127.0.0.1:8888:8080 -v ~/searxng:/etc/searxng docker.io/searxng/searxng
```

Replace the value of `secret_key`, then enable the source *SearXNG (own instance)* on the page *Sources*. Keep the address `127.0.0.1`: the instance must not be reachable from other computers.

### Jackett or Prowlarr (Torznab)

Edit the source *Torznab (Jackett or Prowlarr)*: replace the address by the one that the program displays, and enter its API key with the button *Account*. Your private trackers, with their user names and passwords, are configured in Jackett or Prowlarr.

## Folders

*Settings > Downloads* contains the folder of the finished downloads, the folder of the downloads in progress and the file manager. The three engines use them. A change applies to the next downloads; eD2k reads it at the next start.

## Problems

| Message or symptom | Solution |
|---|---|
| *No password manager is available* | Install GNOME Keyring, KWallet (with its Secret Service) or KeePassXC, then open a new session |
| *Another window or command of this program manages the downloads* | Only one process can download. Close the window or stop the command line |
| *eD2k: disconnected* after several minutes | The servers are full or stopped. Try again, or use Kad only |
| A download stays in *Waiting* | Nobody who has the file is connected. Leave it in the list |
| A source is *paused after repeated failures* | Wait five minutes, or look at *Details of the sources* for the reason |
| *redirects to an unencrypted page* | The site is badly configured. The program refuses to continue without TLS |
| *Tor is not connected yet* | The network may block Tor. Read `~/.local/share/meta-search-engine/tor/log` |
| The synchronization of the catalogs fails with *404* | The address of the catalog is wrong, or the repository does not exist yet |
| No onion result | Onion services are slow and often stopped. Increase *Waiting time* in *Settings > Network* |
