---
title: Meta Search Engine
subtitle: Architecture
---

# 1. Purpose

Meta Search Engine sends one query to many sources and shows one list. The sources are very different: web interfaces that answer in JSON, feeds, result pages, the eD2k and Kad networks, the hidden networks Tor, I2P and Hyphanet, and AI agents. It also downloads the results. Tor, the I2P router i2pd, the core of aMule, a BitTorrent client and a language model run inside its process. The node of Hyphanet is installed with the program, but it is written in Java and runs in its own process. One program stays outside, because the user chooses to install it: generic-video-downloader, for the audio and video pages. The architecture has one central idea:

> A source is **data**, not code. A small number of generic providers read a catalog that describes every source.

Adding a source is therefore an entry in a JSON file, which the program validates, synchronizes and can edit in its interface. New code is only needed for a new *way* of answering.

## 1.1 Requirements that shape the design

| Requirement | Consequence |
|---|---|
| Hundreds of sources that change often | Catalogs separated from the code, synchronized, validated before use |
| Slow or broken sources are normal | Parallel queries, a time limit for each source, pause after repeated failures |
| The sources are not trusted | Limits on sizes, addresses, link schemes; no HTML is ever displayed as HTML |
| Passwords and API keys | Password manager of the desktop, linked to the host of the source |
| eD2k, Kad, BitTorrent and Tor without another program | The code of aMule and of Tor is compiled into private libraries, libtorrent is linked; each one is behind an interface |
| Networks that show the address of the user | Off until the user accepts them |
| Onion services | A single path to the network that can only use the proxy, without any DNS request |
| Everything must be testable | Every external dependency is behind an interface that a test can replace |

## 1.2 What the program does not do

It does not index the web, does not write a P2P protocol again, does not bypass a CAPTCHA or an access restriction, and does not open a downloaded file. Its catalogs contain no site whose purpose is to distribute works without permission. A user can add any source, with its own account.

# 2. Overview

```mermaid
flowchart TB
    subgraph process["One process: meta-search-engine or meta-search-engine-cli"]
        UI["Qt Widgets, or command line"]
        subgraph core["mse_core (static library, no graphical dependency)"]
            S["Services<br/>(facade)"]
            E["SearchEngine<br/>and ResultAggregator"]
            P["Providers"]
            R["SourceRepository<br/>Database, SecretStore"]
            H["HTTP client<br/>(cache + libcurl)"]
            D["Downloads<br/>(facade)"]
            F["HttpDownloader"]
            T["TorrentEngine"]
            K["Ed2kEngine"]
            TS["TorService<br/>I2pService"]
            ME["MediaEngine"]
            AS["Assistant<br/>LanguageModel"]
            WA["SourceWatcher<br/>SystemCheck"]
        end
        LT["libtorrent"]
        AM["libmse-ed2k.so<br/>core of aMule"]
        TO["libmse-tor.so<br/>libmse-i2p.so"]
        LL["libmse-llm.so<br/>llama.cpp"]
    end
    subgraph outside["Networks"]
        WEB["Web sources"]
        BT["BitTorrent"]
        ED["eD2k and Kad"]
        ON["Tor and I2P"]
        AG["AI agents<br/>MCP servers"]
        GV["generic-video-<br/>downloader"]
    end
    UI --> S
    S --> E & R & D & TS & AS & WA
    AS --> LL
    P --> AG
    D --> ME --> GV --> WEB
    WA --> H
    E --> P
    P --> H & K
    D --> F & T & K
    F --> H
    H --> WEB
    H -- "SOCKS5" --> TO
    TS --> TO --> ON
    T --> LT --> BT
    K --> AM --> ED
```

The graphical program and the command line share the same library and the same `Services` object. A behavior that exists in one exists in the other.

## 2.1 Directories

| Directory | Content |
|---|---|
| `src/core` | Domain, network, providers, download engines, persistence |
| `engines` | Construction of the private libraries: aMule with its patch and its bridge, Tor, i2pd, llama.cpp. Installation of the node of Hyphanet |
| `src/books` | Files of the electronic books: opening, saving, PDF |
| `src/gui` | Window, pages, dialogs, theme, translations |
| `src/app`, `src/cli` | The two `main()` functions |
| `data/catalog` | Built-in catalogs: sources, web search engines, lists of eD2k servers |
| `translations` | Eleven files of Qt Linguist; English is in the code |
| `tests` | Unit tests, interface tests, shell tests |
| `scripts` | Installation and removal |
| `tools` | Lists of engines by subject, catalogs, translations, PDF |

## 2.2 Technologies

| Choice | Reason |
|---|---|
| C++23, GCC 12 or later | `std::expected` for the errors, `std::stop_token` for the cancellation |
| Qt 6.2 or later | Interface, translations, JSON, thread pool. 6.2 is the version of Ubuntu 22.04 |
| libcurl | Gives a callback **before** each connection with the resolved address, which the security rules need |
| SQLite | History, links of the torrents and favorites in one file |
| libsecret | One interface for GNOME Keyring, KWallet and KeePassXC |
| zlib | Compressed server lists |
| libtorrent-rasterbar 2 | BitTorrent client with DHT, PEX and web seeds, in every distribution |
| aMule 3.2.0 | The only maintained eD2k and Kad client for Linux |
| i2pd 3 | The I2P router in C++, which works as a library; the Java router would need another process |
| llama.cpp | Runs the language models on the processor, without any service |
| Tor 0.4.9 | Its official interface for the applications (`tor_api.h`) |
| GoogleTest and GoogleMock | Tests with replaced dependencies |

# 3. Domain model

```mermaid
classDiagram
    class SearchQuery {
        +QString text
        +Categories categories
        +QStringList extensions
        +qint64 minSize, maxSize
        +QDate after, before
        +QString language
        +QString group, topic
        +int limit
        +int safeSearch
        +toJson() QJsonObject
        +fromJson(object)$ SearchQuery
    }
    class SearchResult {
        +QString title, summary, author
        +QUrl url, file
        +QString sourceId, sourceName
        +optional~Category~ category
        +QStringList formats
        +qint64 size
        +QDateTime date
        +QString hash
        +int seeders
        +int position
        +double score
        +QStringList alsoIn
        +bool opensSearch
    }
    class Source {
        +QString id, name, url
        +SourceGroup group
        +QString topic
        +SourceKind kind
        +Categories categories
        +QString rights
        +bool enabled
        +int priority, timeout
        +QString auth
        +QJsonObject options
        +SourceOrigin origin
        +host() QString
        +isOnion() bool
        +isLocal() bool
        +accepts(query) bool
    }
    class SourceGroup {
        <<enumeration>>
        Web
        Media
        Software
        Ebook
        Abandonware
        Torrent
        Emule
        Onion
    }
    class SourceKind {
        <<enumeration>>
        Json
        Feed
        Html
        Link
        Ed2k
    }
    class SourceOrigin {
        <<enumeration>>
        Builtin
        Synchronized
        User
    }
    class Error {
        +ErrorCode code
        +QString message
    }
    Source --> SourceGroup
    Source --> SourceKind
    Source --> SourceOrigin
    SearchResult ..> Source : sourceId
```

These types are plain values. They are copied between the threads, so no lock protects them.

**Unknown is not empty.** Many sources give no size or no date. An unknown number is negative and an unknown date is invalid. The filters accept these results by default, because hiding them silently would be misleading; the setting *Hide results with unknown information* reverses this choice.

## 3.1 Errors

Every operation that can fail returns `Result<T>`, an alias of `std::expected<T, Error>`, and is marked `[[nodiscard]]`. The project throws no exception for an expected failure. The family of the error (`ErrorCode`) lets the caller react, for example by proposing the settings after `Auth`. The message is for the user.

| Code | Example |
|---|---|
| `InvalidArgument` | A size that cannot be read |
| `NotFound` | A download that no longer exists |
| `Io` | A folder without write permission |
| `Network`, `Timeout` | A source that is down or too slow |
| `Cancelled` | A new search replaced this one |
| `Blocked` | A public source that resolves to a private address |
| `Auth` | A missing or refused password |
| `Format` | A page that is not the expected document |
| `Unavailable` | A network that the user did not accept |

# 4. Search

## 4.1 Classes

```mermaid
classDiagram
    class SearchEngine {
        <<QObject>>
        -QThreadPool m_pool
        -stop_source m_stop
        -optional~ResultAggregator~ m_aggregator
        -QHash~QString,Breaker~ m_breakers
        -quint64 m_generation
        +start(query, ranking, sources)
        +cancel()
        +results() QList~SearchResult~
        +outcomes() QList~SourceOutcome~
        +isPaused(sourceId) bool
        +sourceFinished(outcome)*
        +resultsChanged()*
        +finished()*
    }
    class ResultAggregator {
        -QList~SearchResult~ m_results
        -QHash~QString,qsizetype~ m_index
        +add(results, priority) int
        +ranked() QList~SearchResult~
        +accepts(result, query, options)$ bool
        +identity(result)$ QString
    }
    class ProviderFactory {
        <<interface>>
        +create(kind) unique_ptr~SearchProvider~
    }
    class DefaultProviderFactory
    class SearchProvider {
        <<interface>>
        +search(context) Result~QList~SearchResult~~
    }
    class WebProvider {
        <<abstract>>
        +search(context) final
        #prepare(context, request) Status
        #parse(context, response)*
    }
    class JsonProvider
    class FeedProvider
    class HtmlProvider
    class LinkProvider
    class Ed2kProvider
    class SecretStore {
        <<interface>>
    }
    SearchEngine --> ProviderFactory
    SearchEngine --> SecretStore
    SearchEngine *-- ResultAggregator
    ProviderFactory <|.. DefaultProviderFactory
    ProviderFactory ..> SearchProvider : creates
    SearchProvider <|.. WebProvider
    SearchProvider <|.. LinkProvider
    SearchProvider <|.. Ed2kProvider
    WebProvider <|-- JsonProvider
    WebProvider <|-- FeedProvider
    WebProvider <|-- HtmlProvider
```

`SearchContext` is the only parameter of a provider: the source, the query, the credentials and a stop token. A provider keeps no state, so the engine creates one for each task.

## 4.2 Sequence of a search

```mermaid
sequenceDiagram
    actor U as User
    participant SP as SearchPage
    participant S as Services
    participant E as SearchEngine
    participant P as Provider (worker thread)
    participant A as ResultAggregator
    U->>SP: words, filters, Enter
    SP->>S: search(query)
    S->>S: sourcesFor(query): enabled, or every source of the subject
    S->>E: start(query, ranking, sources)
    E->>E: cancel() the previous search, new generation
    par for each source
        E->>P: task: search(context)
        P->>P: send the request, read the answer
        P-->>E: collect(generation, results), queued to the main thread
        E->>A: add(results, priority)
        E-->>SP: sourceFinished, resultsChanged
        SP->>E: results()
        E->>A: ranked()
        SP->>U: updated list
    end
    E-->>SP: finished
    SP->>S: record the search in the history
```

The list is updated while the sources answer. The interface groups the updates that arrive together, and keeps the selected result.

### Subjects

Each source has a *topic*, such as `medicine`, `law` or `images`. There are 47 of them, common to the regular web and to the onion services. Without a subject, a search uses the enabled sources. With a subject, it uses **all** the sources of this subject, even the disabled ones: choosing *Medicine* is already an explicit choice, and nobody has to enable a hundred engines one by one. The other rules still apply: rights, language, Tor accepted or not.

## 4.3 Cancellation

A new search, the button *Stop* and the end of the program all call `cancel()`:

1. the stop token is triggered: libcurl reads it several times each second and ends the transfer;
2. the tasks that did not start are removed from the pool;
3. the generation number increases: an answer that arrives later carries an old number and is ignored.

The third point removes a class of errors where the results of an old search appear in the new one.

## 4.4 Sources that fail

```mermaid
flowchart LR
    A(["Active"]) --> Q["Request"]
    Q -- "success: counter = 0" --> A
    Q -- "failure: counter + 1" --> C{"Third failure<br/>in a row?"}
    C -- no --> A
    C -- yes --> P(["Paused: not requested,<br/>the user sees the reason"])
    P -- "after five minutes" --> A
```

This is the *Circuit Breaker* pattern. The two numbers are settings. Missing credentials are not counted, because the source works. Some interfaces answer *404* when nothing matches: the catalog declares it with `emptyStatus`, and it is then an empty list, not a failure. A site that answers *429* or *503* is asked again once, after the delay that it gives, up to five seconds.

## 4.5 Merging and ranking

The sources give no comparable score. The program uses **Reciprocal Rank Fusion**, which only needs the position:

$$score(d) = \sum_{s \in sources} \frac{priority_s / 50}{10 + rank_s(d)} \times bonus(d)$$

- The constant 10 replaces the usual 60, which is made for long lists: here it would let one source with a higher priority fill the first page.
- `priority` goes from 1 to 100 and comes from the catalog. The user can change it.
- `bonus` is 1.25 when the title or the author contains every word of the query. This is a setting.
- An item found by three sources is naturally above an item found by one. Two sources of the same site, such as the audio and the torrents of the Internet Archive, do not confirm each other: the best score is kept.

Two results are the same item when they have the same *identity*:

| Result | Identity |
|---|---|
| Torrent, magnet link | The info hash |
| Web address | Host without `www.`, path without the final `/`, query without tracking parameters (`utm_*`, `fbclid`, `gclid`) |
| eD2k link | The hash of the file |

The first copy is kept. Its missing size, date and description are completed by the others, and the column *Source* shows how many sources returned it.

The search pages of websites (*link* sources) always come after the real results.

# 5. Providers

| Kind | Answer | What the catalog describes |
|---|---|---|
| `json` | JSON | Path of the list, path of each field |
| `feed` | RSS, Atom, OPDS, Torznab | Optional filter and rewriting of the links |
| `html` | HTML page | Regular expressions for one result and its fields |
| `link` | None | Address of the search page |
| `ed2k` | eD2k and Kad | Nothing |
| `capsule` | Gemini and Gopher pages | Optionally, only the links of the site itself |
| `hyphanet` | Index freesites, read through the local node | Address of the index |
| `agent` | AI agent or MCP server | Protocol, model, address |

## 5.1 Common part: Template Method

```mermaid
sequenceDiagram
    participant E as Task of the engine
    participant W as WebProvider
    participant C as Concrete provider
    participant H as HttpClient
    E->>W: search(context)
    W->>W: buildUrl(): encoded placeholders
    W->>W: credentials (basic, bearer or in the address)
    W->>C: prepare(request)
    Note over C: HtmlProvider reads the hidden<br/>fields of the form here
    W->>H: send(request, stop)
    H-->>W: answer
    W->>C: parse(answer)
    C-->>W: raw results
    loop each result
        W->>W: finish(): text without tags, absolute link,<br/>allowed scheme, category, format
    end
    W-->>E: results with their position
```

`search()` is `final`. A concrete provider cannot forget the time limit, the authentication or the cleaning of the results.

`buildUrl()` replaces `{query}`, `{limit}`, `{language}`, `{category}`, `{safesearch}` and `{key}` in one pass and encodes each value. A word such as `{key}` typed by the user is therefore never replaced by the API key.

`finish()` refuses every link that is not `http`, `https` or `magnet`. A source cannot return `javascript:` or `file:`.

## 5.2 Regular expressions of the catalogs

The HTML provider is only used where no interface exists, which is the case of the onion search engines. The page has a limited size, the number of results is bounded, and PCRE2, used by Qt, has its own limit of steps. When a page changes, the result is an empty list and not a wrong one.

# 6. Catalogs of sources

## 6.1 Three layers

```mermaid
flowchart LR
    B["1. Built-in catalogs<br/>(compiled into the program)"] --> M["Merged by identifier"]
    Y["2. Synchronized catalogs<br/>~/.local/share/.../catalogs"] --> M
    U["3. Sources and choices of the user<br/>~/.config/.../sources.json"] --> M
    M --> L["List of the interface<br/>and of the searches"]
```

A layer replaces the entries of the previous one with the same identifier. A synchronization never changes what the user added, edited, enabled or disabled. Deleting an edited built-in source gives its original definition back.

The program works at the first start without network, because the first layer is always present.

## 6.2 Rules for a downloaded catalog

A catalog decides where the words of the user are sent, so it is validated like any untrusted input.

| Rule | Built-in | Synchronized | User |
|---|:---:|:---:|:---:|
| Must come from an `https` address | – | yes | – |
| `https` for every source that is requested | yes | yes | yes |
| No placeholder and no account in the host name | yes | yes | yes |
| Onion address with a correct checksum | yes | yes | yes |
| Can use the local network | yes | **no** | yes |
| Can use the eD2k engine | yes | **no** | yes |
| Can replace a source that uses one of them | – | **no** | yes |

An invalid entry is skipped and reported; the others are kept. The previous catalog stays when the new one cannot be read.

## 6.3 Synchronization

```mermaid
sequenceDiagram
    participant UI as SourcesPage or CLI
    participant S as Services
    participant W as Worker thread
    participant R as SourceRepository
    UI->>S: automatic (every 7 days) or on request
    S->>W: downloadCatalogs()
    W->>W: https only, limited size
    W-->>S: contents or errors
    S->>R: storeCatalog(name, content) in the main thread
    R->>R: parseCatalog(): format, limits, each entry
    R->>R: atomic replacement of the file, then load()
    R-->>UI: number of sources, or the reason of the refusal
```

The download is slow and thread-safe. The storage is fast and belongs to the main thread. This division avoids a lock on the repository.

## 6.4 Origin of the entries

Two lists are written by hand and sorted by subject: `tools/engines.txt` for the web, `tools/onions.txt` for the onion services. `tools/update-catalogs.py update` requests each address and only keeps those that answer. The onion services are requested through Tor. `sources.json` is also written by hand, because each interface has its own fields.

Few onion sites search a precise subject. The catalog therefore also uses two onion instances of SearXNG with a chosen list of engines for each subject, for example PubMed and Europe PMC for medicine. The answers come through Tor and appear as real results.

No list of this kind can be exhaustive forever. This is why the catalogs are synchronized, why each source shows the date of its last verification, and why a source can be added in the interface.

# 7. Network

## 7.1 Classes

```mermaid
classDiagram
    class HttpClient {
        <<interface>>
        +send(request, stop)* Result~HttpResponse~
        +fetch(request, stop) Result~HttpResponse~
    }
    class CurlHttpClient {
        -NetworkOptionsProvider m_options
        +send(request, stop)
        -sendOnce(request, stop)
    }
    class CachingHttpClient {
        -HttpClient& m_next
        -QMap m_entries
        +send(request, stop)
        +clear()
        +close()
    }
    class HttpRequest {
        +QByteArray method
        +QUrl url
        +headers, body
        +user, password
        +timeout, maxBytes
        +bool viaTor
        +bool allowPrivate
        +cacheFor
    }
    class NetworkOptions {
        +torPort (function)
        +bool torForEverything
        +proxy, userAgent
        +ipVersion, tls13Only
        +timeoutPercent, maxBytes
    }
    HttpClient <|.. CurlHttpClient
    HttpClient <|.. CachingHttpClient
    CachingHttpClient --> HttpClient : decorates
    HttpClient ..> HttpRequest
    CurlHttpClient ..> NetworkOptions
```

`CachingHttpClient` is a *Decorator*. It is used for the large lists that are read again at each search, such as the feed of Academic Torrents, and for the list of registries. The options are read through a function at each request, so that a change of the settings is effective immediately.

## 7.2 Which path to the network

```mermaid
flowchart TD
    R["Request"] --> O{"Host ends<br/>with .onion?"}
    O -- yes --> V{"Valid v3<br/>checksum?"}
    V -- no --> X["Refused"]
    V -- yes --> T["SOCKS5 port of the integrated Tor,<br/>which resolves the name"]
    O -- no --> L{"Declared local<br/>by the user?"}
    L -- yes --> D1["Direct connection,<br/>private address accepted"]
    L -- no --> ALL{"Everything<br/>through Tor?"}
    ALL -- yes --> T
    ALL -- no --> PX{"Proxy in<br/>the settings?"}
    PX -- yes --> P["Proxy, which resolves the name:<br/>the address cannot be verified"]
    PX -- no --> D2["Direct connection,<br/>public address only"]
```

There is no path from *Tor* to *direct*: when Tor stops, the request fails. When *Send every search and file through Tor* is set, BitTorrent, eD2k and Kad are blocked, because Tor cannot carry their traffic and they would show the address. Each host uses its own Tor circuit (SOCKS authentication with a different name), so that two sources cannot link the searches by their exit address.

## 7.3 Protection of the local network

A malicious source could answer with a redirection to `http://192.168.1.1/`, or have a domain name that points to `127.0.0.1` (SSRF). Checking the name before the request is not enough: a second DNS answer can be different (*DNS rebinding*).

```mermaid
sequenceDiagram
    participant C as CurlHttpClient
    participant L as libcurl
    participant D as DNS
    participant K as Kernel
    C->>L: request (callback onOpenSocket)
    L->>D: address of the source?
    D-->>L: 10.0.0.5
    L->>C: onOpenSocket(10.0.0.5)
    C->>C: isPublicAddress() = false
    C-->>L: refused, no socket
    L-->>C: error
    Note over C,K: No packet was sent to the private address.<br/>The verified address and the used address are the same object.
```

`isPublicAddress()` refuses loopback, private, link-local, shared, documentation, multicast and reserved ranges in IPv4 and IPv6, and the IPv4 addresses embedded in IPv6 ones.

Redirections are followed by the program and not by libcurl: at most five, never from `https` to `http` on the regular web, never from a direct request to an onion service, and without the credentials when the host changes. A request that started through Tor stays in Tor.

## 7.4 Integrated Tor

`TorService` starts Tor with the first request that needs it, in a thread of the process. The port of the proxy is chosen by the system, only listens on `127.0.0.1`, and is read through the control socket, which is a pair of connected sockets and not a network port.

```mermaid
sequenceDiagram
    participant H as CurlHttpClient
    participant T as TorService
    participant L as Tor (thread)
    H->>T: port(stop)
    alt first request
        T->>T: lock of the data directory, torrc
        T->>L: tor_run_main() with a control socket
    end
    loop until 100 %, or the time limit
        T->>L: GETINFO status/bootstrap-phase
        L-->>T: PROGRESS=45
    end
    T->>L: GETINFO net/listeners/socks
    L-->>T: 127.0.0.1:random port
    T-->>H: port
```

Two processes of the program, such as the window and the command line, cannot share the data of Tor: the second one uses another directory. *Change the exit address* sends `SIGNAL NEWNYM`.

The window *Onion page* displays an onion page as text: no script, no image, no form, and no request that does not go through Tor. A regular browser would send the onion name to the DNS.

### I2P, Hyphanet, Gemini and Gopher

`I2pService` does the same with i2pd and its HTTP proxy: a host that ends with `.i2p` only goes there, and fails when the router stops. The router answers itself while it builds its tunnels, so the first request is repeated until the limit. The router does not carry the traffic of the others unless the user accepts it.

`HyphanetNode` starts the official node, a Java program, in a separate process. It follows its state through FCP, the control protocol of the node, and stops it with the program. `HyphanetClient` reads the pages through the HTTP interface of the node, on `127.0.0.1`. A link of a freesite never becomes a request to the web. The user can choose another node.

[networks.md](networks.md) explains the protocols and the workflows of eD2k, Kad, BitTorrent, Hyphanet, Tor and I2P in detail.

`Capsule` contains the clients of Gemini and Gopher. Gemini has no certificate authority: the fingerprint of the first visit is kept, and a change is refused (*trust on first use*). The addresses follow the rule of section 7.3.

`NetworkReader` shows the pages of these four networks as text, and refuses a link that leaves the network.

### Names and encryption

The names of the sites are asked with DNS over HTTPS by default. The DNS of the local network, and its filters, are then not used; the setting *Encryption of the names of the sites* goes back to them. An `http` address is first tried with `https`; the setting *Refuse the sites without encryption* removes the second attempt.

## 7.5 Accounts of the sites

`SiteSessions` is a decorator of the HTTP client, used by the providers and by the download engines. It signs in to the sites whose source has `auth: form`, and adds their cookies to the requests.

```mermaid
sequenceDiagram
    participant P as WebProvider
    participant S as SiteSessions
    participant W as Site
    participant D as TorrentEngine
    P->>S: signIn(source, credentials)
    alt no session for this account
        S->>W: GET login page
        W-->>S: form, cookies
        S->>S: same origin? POST? no CAPTCHA?
        S->>W: POST hidden fields, user name, password
        W-->>S: session cookies
    end
    P->>S: search page
    S->>W: request with the cookies
    W-->>P: results
    Note over P,W: signed out: one new attempt, then an error
    D->>S: torrent file
    S->>W: request with the same cookies
```

The session belongs to an origin (scheme, host, port) and stays in memory. The login does not follow a redirection to another origin. A refused password is remembered, so that a series of searches does not block the account. The change of the option *Send every search and file through Tor* closes the sessions, because a cookie would link both addresses.

# 8. Verification of a domain

Sites change their address. The program answers two questions: *does this domain still belong to the site?* and *where did it go?*

```mermaid
sequenceDiagram
    actor U as User
    participant I as DomainInspector
    participant DNS as DNS
    participant IANA as IANA (RDAP list)
    participant REG as Registry of the domain
    participant W as Website
    U->>I: Verify the domain
    I->>DNS: addresses
    I->>IANA: which server knows this top-level domain? (cached)
    I->>REG: RDAP: domain
    REG-->>I: registrar, status, dates, name servers
    I->>W: request, redirections observed
    W-->>I: status, final address
    I-->>U: report
    alt the final address has another domain
        U->>U: "Use this address for the source?"
    end
```

RDAP (RFC 9082) is the successor of WHOIS and answers in JSON. The server is found with the official list of the IANA (RFC 9224). Some registries have no RDAP server: the report then says so, and the DNS and the website are still verified.

A name that expired, that has the status *client hold*, or that was registered a few days ago is suspicious: the site may have been replaced. The program shows these facts and **never changes an address alone**. An imitation of a site can also buy a similar name, and only a human can judge this.

When every search goes through Tor, the regular DNS is not used.

# 9. eD2k and Kad

## 9.1 The core of aMule in the process

There is no library for these networks. The program compiles aMule 3.2.0 into `libmse-ed2k.so`:

| Part | Role |
|---|---|
| `amule-3.2.0-embedded.patch` | Small changes: the daemon becomes a library, no fork, no signal, no control port |
| `bridge.cpp`, `mse_ed2k.h` | A C interface of about twenty functions; nothing else is exported |
| wxBase, Crypto++ | Dependencies of aMule. wxBase is compiled inside, so its version cannot conflict |

```mermaid
classDiagram
    class Ed2kEngine {
        -Ed2kBackend m_backend
        -OptionsProvider m_options
        +connect(stop) Status
        +disconnect()
        +search(query, timeout, stop)
        +addServers(servers) Result~int~
        +status() Ed2kStatus
        -writeConfiguration(options)
    }
    class Ed2kBackend {
        <<interface>>
        +start(directory)* Status
        +search(query)*
        +results(id)*
        +transfers()*
    }
    class LibraryBackend {
        libmse-ed2k.so
    }
    class ServerMet {
        +parse(data)$
        +parseAny(data)$
    }
    DownloadEngine <|.. Ed2kEngine
    Ed2kEngine --> Ed2kBackend
    Ed2kBackend <|.. LibraryBackend
    Ed2kEngine ..> ServerMet : lists of servers
```

aMule is a program with global objects and one event loop. The bridge runs this loop in its own thread, and each call is executed there. This code cannot be unloaded or started twice, so `main()` saves everything and ends the process without the static destructors.

The engine has its own directory. The configuration of an aMule that the user already has is never read or changed.

## 9.2 Search

The fields are the ones of the search window of aMule: network (Kad, connected server, every server), type, extension, minimum and maximum size, availability. *More results* asks the other servers and other computers of Kad.

```mermaid
sequenceDiagram
    participant P as Ed2kProvider
    participant K as Ed2kEngine
    participant B as aMule (own thread)
    participant N as eD2k / Kad
    P->>K: search(query, timeout)
    K->>K: lock: one search on the servers at a time
    K->>B: search(words, type, sizes, network)
    B->>N: request
    loop until the end of the search, or the time limit
        K->>B: results(id)
        B-->>K: name, size, hash, sources
    end
    K-->>P: ed2k links, most sources first
```

## 9.3 Lists of servers

At the first connection, or on request, the program downloads the enabled lists (`server.met`, gzip, or page with ed2k links), verifies them and gives the servers to the engine. A list can be damaged or hostile: the parser reads a bounded number of servers, checks each length before reading, and ignores the private addresses. A list that fails does not prevent the others from being used.

Anyone can run a server, and a server sees the address and the searches of its users. The program says so before the first connection.

# 10. Torrents

`TorrentEngine` uses libtorrent-rasterbar. The session starts with the first torrent and not before, because it announces the address of the computer. Each torrent has a small file with its state, so that a download continues after a restart, even after a crash.

There are two ways to find torrents: the sources of the catalog, sorted by genre (films, series, animation, documentaries, concerts, audiobooks, Linux distributions...) and limited to collections that are free or in the public domain; and any server that speaks Torznab, such as Jackett or Prowlarr, or any site that the user adds.

The two steps are separate: a source finds the torrents, on the web, on an onion site or with Torznab; the engine downloads them from the peers. eD2k and Kad do both in one network.

# 11. Downloads and folders

```mermaid
classDiagram
    class Downloads {
        <<facade>>
        +add(link, name) Status
        +transfers() QList~Transfer~
        +pause(id) / resume(id) / remove(id)
        +linkOf(result)$ QUrl
        +isPeerToPeer(link)$ bool
    }
    class DownloadEngine {
        <<interface>>
        +resumeSession()*
        +add(link, name)*
        +transfers()*
        +pause(id)* / resume(id)* / remove(id)*
        +close()*
    }
    class Transfer {
        +QString id, name, path, error
        +Protocol protocol
        +TransferState state
        +qint64 size, done
        +qint64 downloadSpeed, uploadSpeed
        +progress() double
    }
    Downloads *-- HttpDownloader
    Downloads *-- TorrentEngine
    Downloads *-- Ed2kEngine
    DownloadEngine <|.. HttpDownloader
    DownloadEngine <|.. TorrentEngine
    DownloadEngine <|.. Ed2kEngine
    DownloadEngine <|.. MediaEngine
    Downloads *-- MediaEngine
    Downloads *-- Smoother
    DownloadEngine ..> Transfer
```

```mermaid
sequenceDiagram
    actor U as User
    participant G as Interface
    participant D as Downloads
    participant X as Engine of the protocol
    U->>G: Download
    alt BitTorrent, eD2k or Kad, first time
        G->>U: "The other users see your address. Continue?"
    end
    G->>D: add(link)
    D->>D: lock: only one process downloads
    D->>X: add(link, name)
    X->>X: writes in the folder of the downloads in progress
    loop each second, while the page is visible
        G->>D: transfers()
        D-->>G: percentage, size, speed, peers
    end
    X->>X: complete: moves the file to the final folder
```

The three engines share two settings: the folder of the downloads in progress and the folder of the finished ones. eD2k uses the subfolder `eMule`, because this network shares the whole folder of its finished files with the others. A direct download continues where it stopped when the server allows it, and its size, its redirections and its certificate follow the same rules as the searches.

`MediaEngine` is an *Adapter* around a separate program, generic-video-downloader, for the pages that play audio or video. It accepts a fixed list of page addresses, runs one page after the other in a private folder, without a shell and without an input, and then moves the complete files. The program would ask before it installs a component: without an input, it cannot. It is refused when everything must go through Tor.

`Smoother` gives each engine a part of a steady speed: it measures the need of each one, moves the total slowly, and shares it. It is off by default, and nothing changes the limits of the user then. The process of `MediaEngine` is not included.

The page *Finished files* shows the content of the final folder. *Open the folder* and *Show in the file manager* start the file manager of the settings:

```mermaid
flowchart LR
    P["Selected file"] --> F{"File manager<br/>in the settings?"}
    F -- "Nautilus, Nemo, Dolphin..." --> S["Selects the file<br/>in its folder"]
    F -- "Thunar, PCManFM..." --> O["Opens the folder"]
    F -- "Default" --> X["xdg-open on the folder"]
```

The file manager and the web browser are the only programs that are started, and only by a button. The program never gives a downloaded file to another program: it can be a program itself, and a double click must not start it.

The reader is the exception for the books, and it runs inside the process. `Ebook` reads EPUB, MOBI, HTML and text into one `Book` object, and writes them again. The scripts, the forms, the external images and the external styles are removed. A book protected by DRM is refused.

# 12. Persistence

| Data | Place | Format |
|---|---|---|
| Settings | `~/.config/meta-search-engine/settings.json` | JSON; an unreadable or missing value gets its default |
| Sources and choices of the user | `~/.config/meta-search-engine/sources.json` | JSON |
| Synchronized catalogs | `~/.local/share/meta-search-engine/catalogs/` | JSON |
| Language models | `~/.local/share/meta-search-engine/models/` | GGUF |
| History, links of the torrents and favorites | `~/.local/share/meta-search-engine/library.sqlite` | SQLite |
| State of the engines | `~/.local/share/meta-search-engine/{tor,torrents,ed2k}/`, `files.json` | Formats of Tor, libtorrent and aMule |
| Passwords and keys | Password manager of the desktop | Secret Service |

Every file is written in a temporary file and then renamed, with the mode 0600. A power failure leaves the old version or the new one, never a half.

```mermaid
classDiagram
    class SecretStore {
        <<interface>>
        +read(key) Result~Credentials~
        +write(key, credentials) Status
        +clear() Status
        +isPersistent() bool
        +keyFor(source)$ QString
        +create()$ unique_ptr~SecretStore~
    }
    class DesktopSecretStore {
        libsecret
    }
    class MemorySecretStore
    class Database {
        +open(path)$ Result~unique_ptr~Database~~
        +addSearch(query, results)
        +history(limit)
        +addFavorite(result)
        +deleteHistoryBefore(date)
    }
    class SourceRepository {
        -QList~Source~ m_base
        -QList~Source~ m_user
        -QMap~QString,bool~ m_choices
        +load()
        +save(source)
        +remove(id)
        +setEnabled(ids, enabled)
        +storeCatalog(name, json)
    }
    class Settings {
        +load(directory)$ Settings
        +save(directory) Status
        +networkOptions() NetworkOptions
    }
    SecretStore <|.. DesktopSecretStore
    SecretStore <|.. MemorySecretStore
```

Without a password manager, the secrets stay in memory until the program ends. They are never written in a file.

The key of a secret contains the **host** of the source. If a synchronized catalog changes the address of a source, the new server does not receive the password of the old one: the program asks for it again.

## 12.1 Settings

The settings are described by one table: identifier, section, member of the structure, text, help, limits and allowed values. The page of the settings, its search box, the command `config`, the file, the validation and the export all read this table. A new setting is one line, and it cannot be forgotten in one of these places.

# 13. Graphical interface

```mermaid
classDiagram
    class MainWindow {
        +showPage(name)
        +showAbout()
        +present()
        +appearanceChanged()*
        +languageChanged()*
    }
    class SearchPage {
        +run(query)
        +start()
    }
    class SourcesPage
    class TransfersPage
    class LibraryPage
    class SettingsPage {
        +showSection(section)
        +changed(key)*
    }
    class AboutDialog {
        link to the project
    }
    class SourceDialog
    class AccountDialog
    class ResultModel {
        <<QAbstractTableModel>>
    }
    class Services {
        <<facade>>
    }
    MainWindow *-- SearchPage
    MainWindow *-- SourcesPage
    MainWindow *-- TransfersPage
    MainWindow *-- LibraryPage
    MainWindow *-- SettingsPage
    MainWindow ..> AboutDialog
    SourcesPage ..> SourceDialog
    SourcesPage ..> AccountDialog
    SearchPage *-- ResultModel
    SearchPage --> Services
    SourcesPage --> Services
    TransfersPage --> Services
    LibraryPage --> Services
    SettingsPage --> Services
```

| Page | Content |
|---|---|
| Search | Text, subject, types, family of sources, filters of aMule, results, details, report of each source |
| Sources | Tree by family and by subject, activation, edition, account, verification of the domain, synchronization |
| Transfers | Downloads in progress with their percentage, finished files, eD2k and Kad networks |
| History and favorites | Previous searches with their filters, links of the torrents, saved results |
| Traffic | Data, packets and speeds by protocol, requests of the session |
| Settings | Fifteen sections in five chapters, accounts of the sites, search box, export, import |
| Bar at the bottom | State of Tor, eD2k and Kad, total speeds |

A change of language creates the window again, because the texts are chosen by the constructors. The state of the services is not affected.

All the text that comes from a source is displayed as plain text. A label never interprets HTML.

# 14. Assistant, agents and verification

`Assistant` transforms a sentence into a `SearchQuery`. The language model must follow a grammar, so that its answer is always a valid form. The program then verifies the values: a word that the user did not write is not added. Without a model, `parseSentence` applies simple rules. The larger models can also compare the first results; they choose identifiers and cannot invent a result.

`AgentProvider` sends the words to an agent with a tool of web search, and keeps the pages that the agent cites. `AgentLedger` counts the questions of each month. The answers are data: no text of an agent or of a page can start an action. In the other direction, `McpServer` offers the search to the agents of the user, without the downloads and without the passwords.

```mermaid
sequenceDiagram
    actor U as User
    participant A as Assistant
    participant M as Language model
    participant S as SearchEngine
    participant G as Agents
    U->>A: "free novels by Verne in epub"
    A->>M: sentence and grammar
    M-->>A: words, type, format, size
    A->>A: verification of the values
    A->>S: SearchQuery
    par every source
        S->>G: words, if the user accepted
        G-->>S: cited pages
    end
    S-->>U: merged results
```

`SourceWatcher` asks each site if it still answers, a few at a time, and records the certificate, the duration and the redirections. `SystemCheck` gathers the state of the networks, of the agents, of the sites and of the lists at the start of the program, in parallel; each line has its own limit, and the user can search without waiting. A `Switch` on the line of a network or of an agent enables it, after the agreement that it needs, and only this line is verified again. While the window is open, `refresh()` reads the state of the networks every three seconds: a badge becomes red when a connection is lost, and green when a late one succeeds.

# 15. Composition

`Services` is a *Facade*. It creates the objects in the right order, connects them to the settings, and is the only object that the programs know.

```mermaid
classDiagram
    class Services {
        +settings() Settings
        +setSettings(settings) Status
        +sourcesFor(query) QList~Source~
        +search(query)
        +downloadCatalogs() / storeCatalogs()
        +downloads() Downloads
        +tor() TorService
        +inspectDomain(site)
        +checkTor()
        +close()
    }
    class Dependencies {
        +unique_ptr~HttpClient~ http
        +unique_ptr~SecretStore~ secrets
        +unique_ptr~Ed2kBackend~ ed2k
        +unique_ptr~TorBackend~ tor
        +unique_ptr~LlmBackend~ llm
        +unique_ptr~I2pBackend~ i2p
        +CapsuleTransport capsules
    }
    Services ..> Dependencies : tests replace them
    Services *-- SearchEngine
    Services *-- SourceRepository
    Services *-- CachingHttpClient
    Services *-- Downloads
    Services *-- TorService
    Services *-- Database
```

The dependencies with an effect outside of the program (network, passwords, eD2k, Tor) are given to the constructor. The tests of the whole application therefore run without network and without a password manager.

## 15.1 Design patterns

| Pattern | Where | Benefit |
|---|---|---|
| Strategy | `SearchProvider`, `DownloadEngine`, `HttpClient`, `SecretStore` | A new kind of source or of storage changes nothing else |
| Template Method | `WebProvider::search` | The security steps cannot be skipped |
| Factory | `ProviderFactory`, `SecretStore::create` | The engine does not know the concrete classes |
| Decorator | `CachingHttpClient`, `SiteSessions` | The cache and the accounts are optional and tested alone |
| Adapter | `Ed2kBackend`, `TorBackend`, `TorrentEngine` | The code of other projects behind a small interface |
| Facade | `Services`, `Downloads` | The interface and the command line stay simple |
| Repository | `SourceRepository`, `Database` | The callers do not know the files |
| Observer | Signals of `SearchEngine` and of the pages | The results are displayed while they arrive |
| Circuit Breaker | `SearchEngine` | A broken source does not slow the searches |
| Dependency injection | `Services::Dependencies`, option functions | Complete tests without network |

# 16. Threads

| Thread | Work |
|---|---|
| Main | Interface, `SearchEngine`, `SourceRepository`, `Database` |
| Pool of the engine (8 by default) | Providers |
| Global pool | Slow actions of the pages: synchronization, transfers, tests of connection |
| `HttpDownloader` | A few threads, one for each file in progress |
| `MediaEngine` | One thread, which waits for the separate program |
| `LanguageModel` | One question at a time |
| `SourceWatcher`, `SystemCheck` | A few threads, during a verification |
| libtorrent, aMule, Tor, i2pd | Their own threads; they never call the interface |
| `HyphanetNode` | One thread, which runs the Java process and asks for its state every two seconds |

Rules:

- A class is either thread-safe or limited to one thread, and its header says which.
- A worker never touches a widget. Its result is sent to the main thread with a queued call, and is dropped when the page no longer exists (`runAsync`).
- The settings are copied under a lock. A worker uses one coherent copy.
- At the end, the network is interrupted first, then the pools are joined, then the objects are destroyed.

# 17. Security

| Threat | Protection | Tested by |
|---|---|---|
| A source targets the local network (SSRF, DNS rebinding) | Address verified when the socket opens | `test_network`, `test_domain` |
| A catalog redirects the searches or the passwords | `https`, validation, secret linked to the host, restricted rights | `test_storage`, `test_services` |
| A result contains a dangerous link | List of allowed schemes | `test_providers`, `cli` |
| A very large or compressed answer (bomb) | Limits before and after decompression | `test_network`, `test_storage` |
| Leak of an onion name to the DNS | Refused outside of the proxy | `test_network` |
| A login form or a redirection that sends the password elsewhere | Same origin only, no form in `GET`, cookies in memory | `test_accounts` |
| Leak of the address when everything must use Tor | BitTorrent, eD2k and Kad blocked | `test_downloads` |
| Name of a file that leaves the folder (`../`) | Reduced to a file name | `test_downloads` |
| Injection in the configuration of an engine | Values on one line, escaped | `test_downloads` |
| Download that starts a program | Files are shown, never opened | `test_storage`, `test_gui` |
| Key of an agent sent elsewhere, or a page that gives orders to an agent | Secret linked to the host, answers used as data only | `test_agents` |
| A hidden page that leads to the regular web | Refused by the reader | `test_hidden`, `test_gui` |
| A book with scripts or external images | Removed; nothing is loaded from the disk or the network | `test_books` |
| Injection in the command of the media program | No shell, address of a known site, always the last argument | `test_downloads` |
| HTML in the interface | Plain text everywhere | `test_providers`, `test_gui` |
| Program started as root | Refused by the graphical program | `main.cpp` |

The onion links open in the text window of the program (section 7.4), never in the regular browser.

The code of aMule, Tor, i2pd and llama.cpp runs in the same process as the interface, without isolation. A vulnerability in one of them therefore reaches the whole program. The versions and the SHA-256 of the archives are fixed in `engines/CMakeLists.txt`: follow the security announcements of these projects and update them.

The compiler options are `-Wall -Wextra -Wpedantic -Wshadow -Wconversion`, stack protection, full RELRO, and `_FORTIFY_SOURCE=2` in release builds.

# 18. Quality

| Level | Content |
|---|---|
| Unit tests | Domain, network (with a local HTTP server and a local SOCKS proxy), providers, storage, services |
| Interface tests | Every page, twelve languages, window that fits in 1024 pixels |
| Command line | The real program, with a local web server |
| Scripts | Detection, dry run, simulated installation and removal, damaged journal |
| Containers | Real installation and removal, comparison of the files and of the packages |
| Real transfers | Two eD2k clients in two isolated network namespaces, two local torrent sessions |
| Sanitizers | AddressSanitizer and UndefinedBehaviorSanitizer |

The tests found real defects, for example an onion address of Wikidata with a wrong checksum, a result without address that became the address of the request, and LibriVox, which answers *404* when nothing matches.

# 19. Limits

- **General web engines.** Google, Bing and others refuse automated requests. They are links, unless the user runs a SearXNG instance. The public instances of SearXNG refuse the JSON format.
- **Exhaustive lists.** A complete and permanent list of the search engines, onion services or eD2k servers does not exist. The catalogs are a verified starting point that can be updated.
- **Rights.** The label of a source is an indication and not legal advice.
- **Domain names.** The registry tells who sold a name and when, not whether the site is honest.
- **Anonymity.** Tor hides the address of the searches of this program. It does not carry BitTorrent, eD2k and Kad, and does not protect the browser.
- **Hidden networks.** I2P needs some minutes for its first connection, and few of its sites have a search. Hyphanet needs Java, some minutes for its first connection, and a recent version of its node.
- **Agents.** They are paid with the account of the user, and an answer can be wrong. The results are pages, never the text of the agent.
- **Books.** DjVu and the files protected by DRM are not supported.
- **Dates and sizes.** They are the ones that the source declares.
- **Onion subjects.** They depend on two onion instances of SearXNG, run by volunteers who can limit or stop them.
- **Two programs.** Only one process of the program downloads at a time; the command line can still search.

# 20. Extension

| To add | Do |
|---|---|
| A source | An entry in `data/catalog/sources.json`, or the button *Add a source*. See the guide of the sources |
| A way of answering | A `SourceKind`, a class derived from `WebProvider` or `SearchProvider`, one line in `DefaultProviderFactory` |
| A setting | One member and one line in `settingDescriptors()` |
| A language | A code in `Languages.cpp` and in `tools/translations.py`, then a translated file |
| A subject | An identifier in `allTopics()`, its name in `Texts::topic`, its engines in `tools/engines.txt` |
| A download protocol | A class derived from `DownloadEngine`, created by `Services` and used by `Downloads` |

# 21. Licenses

| Part | License |
|---|---|
| Source code of this project | MIT |
| aMule 3.2.0 | GPL, version 2 or later |
| i2pd 3.0 | BSD, 3 clauses |
| Node of Hyphanet, build 1507 | GPL, version 2 or later; a separate program |
| llama.cpp | MIT |
| wxWidgets 3.2 | wxWindows Library License |
| Tor | BSD, 3 clauses |
| libtorrent-rasterbar | BSD, 3 clauses |
| Crypto++ | Boost Software License |
| Qt 6 | LGPL, version 3 |

The program that contains aMule must be distributed as a whole under the GNU GPL, with its source code. `MSE_WITH_ED2K=OFF` builds a program without this obligation and without eD2k and Kad.
