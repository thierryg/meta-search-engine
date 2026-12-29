# Networks: architecture and workflows

This document explains how each network works, and how Meta Search Engine drives it: components, protocols, sequences, states, files, threads and limits. [architecture.md](architecture.md) describes the rest of the program.

The protocol constants come from the versions that `engines/CMakeLists.txt` fixes: aMule 3.2.0, fred build 1507, i2pd 3.0.0 and Tor 0.4.9. libtorrent comes from the distribution.

# 1. Overview

## 1.1 Five ways to run an engine

| Network | Engine | Where it runs | How the program speaks to it |
|---|---|---|---|
| eD2k, Kad | aMule, patched into `libmse-ed2k.so` | One thread of the process | C interface, tasks sent to the event loop of aMule |
| BitTorrent | libtorrent-rasterbar | Threads of the process | C++ interface, queue of alerts |
| Tor | `libmse-tor.so` | One thread of the process | Control protocol on a pair of sockets; SOCKS5 for the requests |
| I2P | i2pd, `libmse-i2p.so` | Threads of the process | C interface; HTTP proxy for the requests |
| Hyphanet | fred, a Java program | **A separate process** | FCP for the control; HTTP (FProxy) for the pages |

Hyphanet is the exception because its only complete node is written in Java. There is no C++ node to link.

```mermaid
flowchart LR
    subgraph process["Process of Meta Search Engine"]
        UI["Interface or<br/>command line"] --> S["Services"]
        S --> SE["SearchEngine"]
        S --> D["Downloads"]
        SE --> EP["Ed2kProvider"] --> K["Ed2kEngine"]
        SE --> HP["HyphanetProvider"] --> HC["HyphanetClient"]
        SE --> WP["WebProvider"] --> C["CurlHttpClient"]
        D --> K
        D --> T["TorrentEngine"]
        D --> F["HttpDownloader"] --> C
        K --> AM["aMule<br/>(thread)"]
        T --> LT["libtorrent<br/>(threads)"]
        C --> TS["TorService"] --> TOR["Tor<br/>(thread)"]
        C --> IS["I2pService"] --> I2["i2pd<br/>(threads)"]
        HC --> HN["HyphanetNode"]
    end
    subgraph java["Java process"]
        FR["fred"]
    end
    HN -- "starts, FCP" --> FR
    HC -- "HTTP, 127.0.0.1" --> FR
    AM --> N1(("eD2k<br/>and Kad"))
    LT --> N2(("BitTorrent"))
    TOR --> N3(("Tor"))
    I2 --> N4(("I2P"))
    FR --> N5(("Hyphanet"))
```

## 1.2 Common rules

- **Agreement.** No peer-to-peer engine starts before the user accepts it (`allowFamily()`), because the other computers see the IP address.
- **Adapter.** Each engine is behind an interface (`Ed2kBackend`, `TorBackend`, `I2pBackend`, `HyphanetBackend`). The tests replace it with a fake, so they never join a network.
- **Late start.** An engine starts with the first action that needs it, or at the start of the program when the verification is enabled.
- **Everything through Tor.** This setting blocks eD2k, Kad, BitTorrent, I2P and the integrated node of Hyphanet: none of them can be carried by Tor, and they would show the address.
- **One process.** A lock file protects the data of each engine. Tor is the only one that gives another directory to a second process.
- **Local interfaces.** Every proxy and control port listens on `127.0.0.1` only.

## 1.3 Comparison

| | eD2k | Kad | BitTorrent | Hyphanet |
|---|---|---|---|---|
| Finds a file by | Words, on a server | Words, in a distributed table | Nothing: a site gives the torrent | Nothing: an index lists the sites |
| Identity of a file | MD4 | MD4 | SHA-1 (v1) or SHA-256 (v2) | Key: CHK, SSK, USK or KSK |
| Finds the sources with | Servers, other clients | Distributed table | Trackers, DHT, PEX, LSD | Routing by key; there is no list of sources |
| Unit of verification | Part of 9,728,000 bytes | The same | Piece, chosen by the author | Block of 32 KiB |
| Who stores the data | Those who share the file | The same | Those who share the file | Every node, encrypted, without knowing what |
| Reward for sharing | Credits in the queue | The same | Reciprocal exchange | None |
| Hides the reader | No | No | No | Partly |

# 2. eD2k and Kad

## 2.1 Two networks, one client

**eD2k** (2000) has servers. A server is an index: it knows which client shares which file, and never holds a file. **Kad** has no server: the clients share the index in a distributed hash table (Kademlia). Both only answer *who has this file?* The transfer itself is the same: directly between the clients.

```mermaid
flowchart TB
    subgraph index["Index"]
        S1["eD2k server"] --- S2["eD2k server"]
        KD["Kad: each client<br/>holds a part of the index"]
    end
    A["This program"] -- "TCP: login, search, sources" --> S1
    A -- "UDP: global search" --> S2
    A -- "UDP: words, sources" --> KD
    A <-- "TCP: queue, then blocks" --> B["Client"]
    A <-- "TCP: queue, then blocks" --> C["Client"]
    B -- "source exchange" --> A
```

## 2.2 Identity of a file

The name does not matter: two files with the same content are the same file.

1. The file is cut in **parts of 9,728,000 bytes** (`PARTSIZE`).
2. Each part has an MD4 hash.
3. The hash of the file is the MD4 of these hashes together. When there is a single part, it is the hash of this part.

A link contains all of it: `ed2k://|file|NAME|SIZE|HASH|/`.

A part is only shared after its hash was verified. When a part is damaged, **AICH** avoids downloading it all again: this tree of SHA-1 hashes covers blocks of 184,320 bytes (`EMBLOCKSIZE`), so only the wrong blocks are replaced (setting `ed2kRepair`).

MD4 is broken: someone can build two files with the same hash. A verified download proves that the content is the one the network announced, not that it is honest.

## 2.3 High ID and low ID

At the login, the server tries to open a connection to the port of the client (TCP 4662 by default).

| Result | Identifier | Consequence |
|---|---|---|
| It works | *High ID*, made from the IP address | Everybody can contact this client |
| It fails | *Low ID*, less than 16,777,216 | The others must ask through the server: `OP_CALLBACKREQUEST` |

Two clients with a low ID cannot exchange through a server. Kad has the same notion, *firewalled*, and another client then relays the first contact. The program shows both states; the remedy is to open the ports.

```mermaid
sequenceDiagram
    participant A as This program
    participant S as Server
    participant L as Client with a low ID
    A->>S: OP_LOGINREQUEST (hash, port, options)
    S->>A: test of the TCP port 4662
    S-->>A: OP_IDCHANGE (identifier)
    A->>S: OP_OFFERFILES (shared files)
    Note over A,L: Later, L has a file but nobody can contact it
    A->>S: OP_CALLBACKREQUEST (low ID of L)
    S->>L: this client wants to speak to you
    L->>A: opens the connection itself
```

## 2.4 Kad

Each client has a random identifier of 128 bits. The distance between two identifiers is their exclusive or (XOR). An information is stored by the clients whose identifier is the closest to its key.

| Element | Value in aMule |
|---|---|
| Transport | UDP, port 4672 by default |
| Contacts in each zone of the routing table | 10 (`K`) |
| Questions sent at the same time | 5 (`ALPHA_QUERY`) |
| Key of a word | MD4 of the word |
| Key of a source | Hash of the file |
| End of a search of words | 45 seconds or 300 answers |

The first contacts come from the file `nodes.dat`. Without it, Kad has nobody to ask.

```mermaid
sequenceDiagram
    participant A as This program
    participant N as Known contacts
    participant C as Closest clients
    A->>A: key = MD4("word")
    loop until no closer client is found
        A->>N: KADEMLIA2_REQ (key)
        N-->>A: KADEMLIA2_RES (closer contacts)
    end
    A->>C: KADEMLIA2_SEARCH_KEY_REQ (key, other criteria)
    C-->>A: KADEMLIA2_SEARCH_RES (files: hash, name, size)
    Note over A,C: Then, to download one of them
    A->>C: KADEMLIA2_SEARCH_SOURCE_REQ (hash of the file)
    C-->>A: KADEMLIA2_SEARCH_RES (addresses of the sources)
```

A search on Kad starts from one word. The clients that hold this word apply the other criteria.

## 2.5 Integration

```mermaid
flowchart TB
    subgraph workers["Any thread"]
        E["Ed2kEngine"] --> B["LibraryBackend<br/>(Ed2kBackend)"]
    end
    subgraph lib["libmse-ed2k.so (GPL)"]
        I["mse_ed2k.h<br/>C interface"] --> Q["inEngine(): task + future"]
        Q -- "CallAfter()" --> L["Event loop of aMule<br/>(one thread)"]
        L --> O["serverconnect, serverlist,<br/>searchlist, downloadqueue"]
    end
    B --> I
    E -- "writes" --> CONF["amule.conf, nodes.dat,<br/>ipfilter.dat"]
    CONF -. "read at the start" .-> L
```

aMule is not thread-safe. `inEngine()` puts each call in a `packaged_task`, sends it to the loop of aMule, and waits for its `future`. If the engine stops first, the waiting tasks are destroyed, their promises are broken, and the caller receives an error instead of waiting forever.

The states of the bridge are `New → Starting → Running → Stopping → Stopped`. There is no way back: aMule cannot start twice in a process.

`Ed2kEngine` always writes these options, whatever the user adds: no external connection, no web server, no automatic connection. `connect()` opens the networks itself, once the servers are known.

## 2.6 Workflow: connection

```mermaid
flowchart TD
    A["connect()"] --> B{"Accepted, and not<br/>everything through Tor?"}
    B -- no --> X["Clear error"]
    B -- yes --> C{"Engine started?"}
    C -- no --> D["Write amule.conf<br/>and the address filter"]
    D --> E["Kad enabled: download nodes.dat<br/>if it is missing"]
    E --> F["Start the thread of aMule"]
    F --> G
    C -- yes --> G{"No known server?"}
    G -- yes --> H["Download the lists server.met,<br/>verify them, add the servers"]
    G -- no --> I
    H --> I["Apply the speed limits"]
    I --> J{"New contacts, and<br/>Kad already runs?"}
    J -- yes --> K["Stop Kad: it only reads<br/>nodes.dat when it starts"] --> L
    J -- no --> L["Open the chosen networks"]
```

`connect()` can be called again at any time: it only does what is missing.

## 2.7 Workflow: search

1. `connect()`, then a wait until one of the wanted networks is connected.
2. `m_searchMutex`: aMule runs one search on the servers at a time.
3. `mse_ed2k_search()` with the scope: connected server (TCP), every server (UDP), Kad, or all.
4. The results are read regularly until the end of the search or the time limit. *More results* asks again.
5. The files with the same hash are merged, the most available first, and each one becomes an `ed2k://` link.

## 2.8 Workflow: download

```mermaid
sequenceDiagram
    participant A as This program
    participant I as Server or Kad
    participant S as Source
    A->>I: who has this hash?
    I-->>A: addresses
    A->>S: OP_HELLO (identity, options)
    A->>S: OP_REQUESTFILENAME, OP_SETREQFILEID
    S-->>A: name, parts that it has
    A->>S: OP_HASHSETREQUEST
    S-->>A: hashes of the parts
    A->>S: OP_STARTUPLOADREQ
    S-->>A: rank in the queue
    Note over A,S: Wait. The question is repeated about every ten minutes at the earliest
    S-->>A: OP_ACCEPTUPLOADREQ
    loop up to three blocks at a time
        A->>S: OP_REQUESTPARTS (3 ranges)
        S-->>A: OP_SENDINGPART (data)
    end
    A->>A: complete part: MD4, then shared
    A->>S: OP_REQUESTSOURCES
    S-->>A: other sources of this file
```

**The queue explains the slow starts.** A source serves a few clients and the others wait. The rank depends on the waiting time, the priority of the file, and the **credits**: a client that gave data to the source advances faster. Its factor is the smallest of `2 × received / given` and `√(received in MiB + 2)`, between 1 and 10, and stays 1 below one megabyte. The credits are linked to an RSA key (setting `ed2kIdentity`), so that nobody can use those of another client.

A download in progress is a file `.part` with its description `.part.met`. When it is complete, it moves to the subfolder `eMule` of the finished downloads, **which is shared with the others**.

## 2.9 Files

| File in `~/.local/share/meta-search-engine/ed2k` | Content |
|---|---|
| `amule.conf` | Written again at each start from the settings |
| `server.met` | Known servers |
| `nodes.dat` | Contacts of Kad |
| `ipfilter.dat` | Copy of the refused addresses |
| `logfile` | Journal of aMule, the first place to look after a failure |

# 3. BitTorrent

## 3.1 Principle

A torrent describes files, cut in pieces, with a hash for each piece. The computers that exchange them form a *swarm*. BitTorrent has **no search**: that is why the program has two separate steps. A source finds the torrent on the web, then `TorrentEngine` downloads the content from the peers.

| Entry | Content |
|---|---|
| File `.torrent` | Names, sizes, hashes of the pieces, trackers |
| Link `magnet:` | Only the *info-hash*, sometimes a name and trackers. The rest is asked to the peers |

The **info-hash** identifies the swarm: SHA-1 of the description for version 1, SHA-256 for version 2. A hybrid torrent has both; the program then uses the one of version 1 as its identifier.

## 3.2 Finding the peers

```mermaid
flowchart LR
    T["Torrent"] --> TR["Trackers<br/>HTTP or UDP"]
    T --> DHT["DHT<br/>Kademlia on UDP"]
    T --> PEX["PEX<br/>the peers give others"]
    T --> LSD["LSD<br/>local network"]
    TR & DHT & PEX & LSD --> P["List of peers"]
    P --> F{"In the filter<br/>of addresses?"}
    F -- yes --> X["Refused"]
    F -- no --> C["Connection<br/>TCP or uTP"]
```

| Method | Setting | Note |
|---|---|---|
| Trackers | `torrentTrackers` adds some | Never added to a private torrent file. A magnet link does not say whether it is private |
| DHT | `torrentDiscover` | The table is saved, so the next start is faster |
| PEX | `torrentPex` | |
| LSD | `torrentLsd` | |

The DHT of BitTorrent and Kad both use Kademlia, but they are two different networks.

## 3.3 Exchange between two peers

```mermaid
sequenceDiagram
    participant A as This program
    participant B as Peer
    A->>B: encrypted handshake (MSE)
    A->>B: BitTorrent handshake (info-hash, extensions)
    B-->>A: handshake
    opt magnet link: the description is unknown
        A->>B: ut_metadata request
        B-->>A: pieces of the description
        A->>A: hash = info-hash?
    end
    A->>B: bitfield (pieces that I have)
    B-->>A: bitfield
    A->>B: interested
    B-->>A: unchoke
    loop blocks of 16 KiB
        A->>B: request (piece, offset, length)
        B-->>A: piece (data)
    end
    A->>A: complete piece: hash, then "have" to every peer
```

- **Rarest first.** libtorrent asks the pieces that the fewest peers have, so that none disappears. The setting `torrentSequential` replaces this order.
- **Choke.** A peer only serves a few others at a time (`torrentSlots`, `torrentSlotsEach`), and prefers those that give something back.
- **Encryption.** With `torrentEncrypt`, the default, the program requires RC4 for the whole connection. It hides the protocol from simple filters. It does not hide the address, and is not a serious protection of the content.

## 3.4 Integration

```mermaid
flowchart TB
    G["Interface"] -- "add, pause, transfers()" --> E["TorrentEngine<br/>m_mutex: life of the session"]
    E --> S["Session<br/>m_mutex: records"]
    S --> LT["lt::session"]
    R["Thread run()"] -- "every 500 ms:<br/>alerts, statistics" --> LT
    R -- "every 30 s" --> SAVE["*.resume"]
    R --> M["moveAndRetire()"]
    LT --> NET(("Swarm"))
```

libtorrent works in its own threads and never calls the program. It puts *alerts* in a queue that the thread `run()` reads: resume data ready, description received, files moved, statistics.

The session starts with the first torrent, not before: it announces the address of the computer.

## 3.5 Workflow: life of a torrent

```mermaid
stateDiagram-v2
    [*] --> Metadata: magnet link
    [*] --> Checking: torrent file
    Metadata --> Downloading: description received
    Checking --> Downloading
    Downloading --> Waiting: no peer, or too many downloads
    Waiting --> Downloading
    Downloading --> Paused: user
    Paused --> Downloading: user
    Downloading --> Completing: every piece is verified
    Completing --> Seeding: moved to the final folder
    Seeding --> Finished: ratio or time reached
    Downloading --> Failed: disk error
    Finished --> [*]
```

1. `add()` accepts a magnet link, or downloads the `.torrent` file (16 MiB at most, through Tor for an onion address). Jackett and Prowlarr often answer with a redirection to a magnet link, which is followed.
2. The data is written in the folder of the downloads in progress.
3. When it is complete, `move_storage()` moves it. A file of the user is never replaced: when the name exists, the torrent receives its own folder.
4. The torrent is shared until `torrentSeedPercent` (100 % by default) or `torrentSeedMinutes`. It then leaves the session and stays in the list as *finished*.

**After a restart**, each `.resume` file gives its torrent back to the session. If the user deleted the finished files meanwhile, the torrent is forgotten instead of being downloaded again.

## 3.6 Files

| File in `~/.local/share/meta-search-engine/torrents` | Content |
|---|---|
| `HASH.resume` | State of one torrent: pieces, description, folder |
| `torrents.json` | What libtorrent does not store: moved, finished, final path |
| `session` | Table of the DHT |

# 4. Hyphanet (Freenet)

## 4.1 Principle

Hyphanet, named Freenet until 2023, is a **distributed storage**, not a network of file sharing. Someone *inserts* a content; it is cut, encrypted and spread on the nodes. Its author can then disconnect. Each node gives some disk space and does not know what it holds, because it does not have the keys.

There is no server, no list of sources and no search. A content is reached by its key.

| Key | Use | How it is made |
|---|---|---|
| **CHK** | Fixed content | Hash of the encrypted block, plus the key that decrypts it |
| **SSK** | Content signed by an author | Hash of a public key, plus a name |
| **USK** | Site with editions | An SSK with a number; the node looks for a more recent one |
| **KSK** | Simple word | Everything comes from the word: anybody can replace it |

A complete key has three parts, such as `USK@routing,decryption,options/name/edition/`. The nodes on the way only receive the routing part.

A CHK block holds 32 KiB and an SSK block 1 KiB. A large file becomes many CHK blocks, with **redundant blocks** (at most 256 blocks in a segment): the file can be rebuilt when some of them are lost.

## 4.2 Routing

Each node has a **location**, a number between 0 and 1 on a circle. Each key has one too. A request goes from node to node, each time to the neighbor whose location is the closest to the key.

```mermaid
sequenceDiagram
    participant A as This node
    participant B as Neighbor
    participant C as Next node
    participant D as Node that has the block
    A->>A: is the block in the local store?
    A->>B: request (routing key, HTL 18)
    B->>B: not here
    B->>C: request, to the closest location
    C->>D: request
    D-->>C: encrypted block
    C-->>B: block, kept in the cache
    B-->>A: block
    A->>A: verification, then decryption
```

- **HTL** (*hops to live*) starts at 18 and decreases. It limits the path, and prevents a request from running forever.
- **Each node on the way can keep the block.** What is often asked becomes faster; what nobody asks disappears in the end.
- **A node does not know** whether its neighbor asks for itself or for another. This is the protection of the reader, and it is statistical: someone who runs many nodes around the user can guess.

| Mode | Neighbors | Used here |
|---|---|---|
| *Opennet* | Strangers, found with the seed nodes | Yes: the user has nothing to configure |
| *Darknet* | Friends, exchanged by hand | No, but possible in the pages of the node |

## 4.3 Integration

```mermaid
classDiagram
    class HyphanetNode {
        -HyphanetBackend m_backend
        -QLockFile m_lock
        +start() Status
        +port(stop) Result~quint16~
        +state() State
        +pause()
        +close()
        -prepare(webPort, controlPort) Status
    }
    class HyphanetBackend {
        <<interface>>
        +start(directory, controlPort)* Status
        +state()* State
        +stop()*
    }
    class ProcessBackend {
        -jthread m_thread
        -State m_state
        -run()
    }
    class FcpClient {
        -int m_socket
        +open(port, stop) Result~QString~
        +state(stop) Result~FcpNodeState~
        +close()
    }
    class FcpMessage {
        +name, fields, data
        +toBytes() QByteArray
        +take(buffer)$ Result~FcpMessage~
    }
    class HyphanetClient {
        +version(stop)
        +fetch(key, stop)
    }
    class HyphanetProvider {
        +search(context)
    }
    HyphanetNode --> HyphanetBackend
    HyphanetBackend <|.. ProcessBackend
    ProcessBackend --> FcpClient
    FcpClient ..> FcpMessage
    HyphanetProvider --> HyphanetClient
    HyphanetClient ..> HyphanetNode : address of the node
```

The node has two local interfaces, and the program uses each one for what it does best:

| Interface | Port | Use |
|---|---|---|
| **FCP 2**, text on TCP | 9481, or another free one | Is the node ready? How many nodes are connected? Traffic |
| **FProxy**, HTTP | 8888, or another free one | Pages. It follows the editions of a USK and removes the dangerous content of the pages |

The usual port 8888 is kept when it is free, so that a link found yesterday still opens today.

### FCP

A message is a name, lines `Field=value`, and an end. The greeting must be the first one.

```text
ClientHello                         NodeHello
Name=meta-search-engine-4242        FCPVersion=2.0
ExpectedVersion=2.0                 Node=Fred
EndMessage                          Version=...
                                    EndMessage
```

Every two seconds, the program sends `ListPeers` and `GetNode`. A neighbor counts when its state is `CONNECTED` or `BACKED OFF` (connected, but busy for a moment) **and it is not a seed node**: the seed nodes introduce the others, and do not carry the requests. The node is *ready* with one such neighbor.

`FcpMessage::take()` limits the size of a message, and refuses a program that does not speak FCP. Insertion (`ClientPut`) and direct downloads (`ClientGet`) are not used: the program does not publish, and FProxy gives the pages.

## 4.4 Workflow: start

```mermaid
sequenceDiagram
    participant H as HyphanetClient
    participant N as HyphanetNode
    participant T as ProcessBackend (thread)
    participant J as fred (Java)
    participant S as Seed nodes
    H->>N: port(stop)
    N->>N: lock, two free ports
    N->>N: merge freenet.ini
    N->>T: start(directory, control port)
    T->>T: files of the node? Java?
    T->>J: java -cp ... freenet.node.NodeStarter
    T-->>N: started
    J->>J: identity, disk store, interfaces
    J->>S: announcement
    S-->>J: first neighbors
    loop every 2 s
        T->>J: ListPeers, GetNode (FCP)
        J-->>T: state, kept in memory
    end
    loop every 200 ms, 3 minutes at most
        N->>T: state()
    end
    N-->>H: port of FProxy
```

**`freenet.ini` is merged, not replaced.** The node writes its own lines there, such as the UDP port that belongs to its identity. The program replaces only the lines that it controls: the ports, the address `127.0.0.1`, the bandwidth, the store, *opennet*, and the automatic update, which is disabled.

**The state never blocks the interface.** The thread asks the node, and `state()` returns the last answer.

**The first start is slow**: Java, the disk store, the announcement, and the neighbors that accept a new node. The next ones are faster, because the node knows some of them.

## 4.5 Workflow: stop

```mermaid
stateDiagram-v2
    [*] --> Stopped
    Stopped --> Connecting: start()
    Connecting --> Ready: one neighbor
    Ready --> Connecting: no neighbor left
    Connecting --> Stopped: the process ends
    Ready --> Saving: pause() or close()
    Connecting --> Saving: pause() or close()
    Saving --> Stopped: saved, or killed after 20 s
```

The node receives `SIGTERM` and saves its data. Unlike i2pd, it can start again without a restart of the program, because it has its own process. If the program crashes, the kernel sends the same signal (`PR_SET_PDEATHSIG`): no Java process is left behind.

## 4.6 Workflow: search

```mermaid
flowchart TD
    A["Search: words"] --> B["Key of an index of freesites<br/>(source of the catalog)"]
    B --> C{"Integrated node?"}
    C -- yes --> D["port(): starts it and waits"]
    C -- no --> E["Address of the settings"]
    D & E --> F["GET /USK@.../ on 127.0.0.1"]
    F --> G["Links of the page"]
    G --> H{"Link to a key of<br/>the same node?"}
    H -- no --> X["Ignored: never a request to the web"]
    H -- yes --> I{"Title, name and description<br/>contain every word?"}
    I -- yes --> J["Result"]
    I -- no --> X
```

The search is therefore limited to what the index describes. It does not read the content of the sites.

## 4.7 Files and settings

| File in `~/.local/share/meta-search-engine/hyphanet` | Content |
|---|---|
| `freenet.ini` | Configuration, shared by the program and the node |
| `node.log` | Output of the last start, the first place to look after a failure |
| `seednodes.fref` | Seed nodes, copied at each start |
| `datastore/` | Encrypted blocks, `hyphanetStoreMiB` (512 MiB by default) |

| Setting | Effect |
|---|---|
| `hyphanetIntegrated` | Off: uses the node at `hyphanetUrl`, that the user installed |
| `hyphanetUpload` | Limit of the output, 10 KiB/s at least. The node accepts four times more in input |
| `hyphanetMinutes`, `hyphanetMaxMiB` | Waiting time and size of a page |

**The version matters.** The network refuses the nodes that are too old. The automatic update of the node is disabled, because the program verifies the SHA-256 of what it installs. Update the version in `engines/CMakeLists.txt` with each release.

# 5. Tor

Tor hides the address of the reader. The client builds a **circuit** of three relays, and encrypts the data once for each of them: a relay only knows the previous one and the next one. For an onion service, both sides build a circuit to a meeting point, so there is no exit and neither side knows the address of the other. An onion name of version 3 contains the public key of the service, so the name itself proves the identity.

```mermaid
sequenceDiagram
    participant C as CurlHttpClient
    participant T as TorService
    participant L as Tor (thread)
    participant N as Tor network
    C->>T: port(stop)
    T->>L: torrc, tor_run_main()
    loop until 100 %
        T->>L: GETINFO status/bootstrap-phase
    end
    L->>N: directory, circuits
    T-->>C: SOCKS port chosen by the system
    C->>L: SOCKS5, name not resolved, one identity for each host
    L->>N: circuit of this host
```

| State | Cause |
|---|---|
| `running`, less than 100 % | The network is being reached |
| 100 % | Ready |
| Paused | `DisableNetwork=1` when Tor is disabled. `DisableNetwork=0` starts it again without a restart |

The control channel is a pair of connected sockets, not a port: no other program can use it. There is no path from Tor to a direct connection. See [architecture.md](architecture.md), sections 7.2 and 7.4.

# 6. I2P

I2P is a network of hidden services, `.i2p`. The routers exchange messages through **tunnels in one direction**: a request and its answer do not follow the same path. The list of the routers and of the services is a distributed table, the *netDb*. The first routers come from a signed list (*reseed*).

```mermaid
sequenceDiagram
    participant C as CurlHttpClient
    participant S as I2pService
    participant R as i2pd (threads)
    participant N as I2P network
    C->>S: port(stop)
    S->>R: mse_i2p_start(directory, options, port)
    R->>N: reseed over https, signature verified
    R->>N: NTCP2 (TCP) and SSU2 (UDP)
    R->>N: inbound and outbound tunnels
    loop every 200 ms, 2 minutes at most
        S->>R: tunnels ready?
    end
    S-->>C: port of the HTTP proxy
    C->>R: GET http://site.i2p/
    R->>N: outbound tunnel, then inbound tunnel of the site
```

| Choice | Reason |
|---|---|
| Only the HTTP proxy is open | No console, no SAM, no I2CP: less to attack |
| No transit by default | The traffic of the others is only carried with an agreement |
| No second start in a process | i2pd does not support it: the program asks for a restart |

# 7. Downloads, shared by the networks

```mermaid
flowchart TD
    A["add(link)"] --> L{"Lock of the downloads"}
    L -- "another process" --> X["Refused"]
    L -- free --> B{"Kind of link"}
    B -- "ed2k://" --> K["Ed2kEngine"]
    B -- "page of a media site" --> M["MediaEngine"]
    B -- "magnet: or .torrent" --> T["TorrentEngine"]
    B -- "http(s)://" --> F["HttpDownloader"]
    K & M & T & F --> P["Folder of the downloads in progress"]
    P --> V["Verification"] --> E["Folder of the finished downloads"]
```

The identifier of a transfer starts with its protocol (`torrent:`, `ed2k:`...), so that `Downloads` knows which engine must receive a pause or a removal. Each second, `Smoother` can share one steady speed between the engines (see section 11 of [architecture.md](architecture.md)).

# 8. Verification of the connections

`SystemCheck` tests every network at the same time, each one in its thread, and the window follows the progress.

| Network | Ready when |
|---|---|
| eD2k | A server accepted the login |
| Kad | A contact answered |
| Tor | The bootstrap is at 100 % |
| I2P | The proxy has its tunnels |
| Hyphanet | One neighbor that is not a seed node, then an answer of FProxy |

While the window is open, `refresh()` reads the states again every three seconds, and shows a lost connection.

# 9. What the others see

| Network | Your address is visible to | Your searches are visible to | Your files are visible to |
|---|---|---|---|
| eD2k | Servers and clients | The servers that you use | Everybody: the folder `eMule` is shared |
| Kad | The clients contacted | The clients that hold the words | The same |
| BitTorrent | Trackers, DHT, peers | Nobody: the search is on a site | The swarm of each torrent |
| Hyphanet | The neighbors | Nobody directly; a guess is possible | Nobody: the blocks are encrypted |
| Tor | The first relay and your provider | The site, without your address | Nobody |
| I2P | The other routers | The site, without your address | Nobody |

# 10. Problems

| Symptom | Cause | Remedy |
|---|---|---|
| *Low ID* or *firewalled* | Closed ports | Open TCP 4662 and UDP 4672 |
| Kad does not connect | `nodes.dat` is missing or too old | Delete it: it is downloaded again |
| A file eD2k stays *waiting* | Queue of the sources | Normal; it can take hours |
| A torrent stays on *Metadata* | No peer has the description | Add trackers, or use the `.torrent` file |
| *Hyphanet needs Java* | No program `java` in the `PATH` | Install a Java runtime |
| *Hyphanet stopped* | Error at the start | Read `node.log` |
| Hyphanet does not connect | First start, UDP blocked, or version too old | Wait some minutes, then check the firewall and the version |
| *Another process already uses...* | The window and the command line together | Close one of them |
| *I2P was stopped* | i2pd cannot start twice | Restart the program |

`meta-search-engine-cli status` tests each network from a terminal.

# 11. References

- eD2k and Kad: [source code of aMule](https://github.com/amule-org/amule), `src/include/protocol` and `src/kademlia`
- BitTorrent: [BEP 3](https://www.bittorrent.org/beps/bep_0003.html) (protocol), [5](https://www.bittorrent.org/beps/bep_0005.html) (DHT), [9](https://www.bittorrent.org/beps/bep_0009.html) (magnet), [11](https://www.bittorrent.org/beps/bep_0011.html) (PEX), [52](https://www.bittorrent.org/beps/bep_0052.html) (version 2); [libtorrent](https://www.libtorrent.org/)
- Hyphanet: [source code of fred](https://github.com/hyphanet/fred), `src/freenet/clients/fcp` and `src/freenet/node`
- [Tor specifications](https://spec.torproject.org/), [I2P documentation](https://geti2p.net/en/docs)
