# Sources

## Families

| Family | Identifier | Content |
|---|---|---|
| Web search engines | `web` | SearXNG, Wikipedia in several languages, more than 660 databases, and 3,177 engines as links, by subject |
| Audio and video | `media` | YouTube and official channels, ARTE, Dailymotion, Odysee, PeerTube, Mixcloud, Audius, radios, Internet Archive, Openverse, LibriVox |
| Software | `software` | GitHub, Codeberg, Flathub, F-Droid, IzzyOnDroid, AltStore, SideStore |
| Ebooks and publications | `ebook` | Project Gutenberg, Open Library, arXiv, HAL, Zenodo, Europe PMC, NASA, IETF, World Bank, manuals |
| Abandonware | `abandonware` | Software of the Internet Archive, and specialized sites as links |
| Torrents | `torrent` | Films, series, animation, documentaries, concerts and audiobooks that are free or in the public domain, Academic Torrents, Linux distributions, Torznab |
| eD2k and Kad | `emule` | Integrated engine of aMule |
| Onion services | `onion` | Ahmia, DuckDuckGo, Brave Search, SearXNG instances, and engines in 25 subjects |
| I2P | `i2p` | Search engines of the I2P network |
| Hyphanet | `hyphanet` | Index of the freesites, through the node of the user |
| Gemini and Gopher | `capsule` | Kennedy, TLGS, Veronica-2 |
| AI agents | `ai` | Agents of companies, local servers, MCP servers |

## Subjects

Each source also has a subject. When a subject is chosen in the search, **all** its sources are used, even the disabled ones, in every family. `meta-search-engine-cli topics` lists the identifiers.

| Domain | Identifiers |
|---|---|
| General | `general` `country` `kids` `ai` `reference` `dictionaries` `news` `factcheck` `social` |
| Knowledge | `science` `medicine` `mathematics` `space` `nature` `engineering` `hardware` `patents` `education` `books` `archives` `genealogy` |
| Society | `law` `government` `statistics` `business` `finance` `jobs` `housing` `shopping` `cars` `sports` `travel` `food` `maps` |
| Culture | `images` `art` `video` `movies` `animation` `documentaries` `music` `podcasts` `games` |
| Computers | `code` `software` `mobile` `security` |

Most web engines refuse automated requests: they are links that open in the browser, already filled with the words. The sources that answer programs give their results in the list.

### Onion services

A few onion sites have their own search. For the precise subjects, the catalog uses onion instances of SearXNG with a selection of engines, such as PubMed and Europe PMC for medicine. The results then appear in the list, and the request never leaves Tor.

## Rights

| Value | Meaning |
|---|---|
| `open` | The content is free or in the public domain, according to the site |
| `mixed` | The content has various licenses: read the page of the result |
| `unverified` | Nobody verified the rights. The program asks for a confirmation before it opens a link |

**Abandonware is not a legal category.** An old program that is no longer sold is still protected by copyright, unless its author published it freely. This is why most of these sites are `unverified`.

*Settings > Privacy and security* can exclude every unverified source.

## What is not in the catalogs

Sites whose purpose is to distribute works without permission are not included, even when they are well known. This includes the well-known torrent sites of recent films and series, the libraries of unauthorized copies, the markets of the onion services, and the onion engines that do not remove the abuse of children. If you have the right to use another site, add it yourself: it then belongs to your configuration, and no synchronization changes it.

## Enable the sources

On the page *Sources*, the box of a family or of a subject changes the whole branch. *Select all* and *Deselect all* change every source that the search box displays: type `archive` first to change only the sources whose name contains this word.

## Add a source

*Sources > Add a source*, or an entry in `~/.config/meta-search-engine/sources.json`:

```json
{
  "format": 1,
  "sources": [
    {
      "id": "my-library",
      "name": "My library",
      "group": "ebook",
      "kind": "json",
      "url": "https://library.example.org/api?q={query}&n={limit}",
      "categories": ["document"],
      "rights": "open",
      "priority": 60,
      "options": {
        "items": "response.books",
        "fields": {"title": "name", "url": "links.0.href", "size": "bytes", "date": "published"}
      }
    }
  ]
}
```

| Field | Value |
|---|---|
| `id` | Lower case letters, digits, `.`, `_`, `-`. The identifier of an existing source replaces it |
| `group` | One of the identifiers of the first table |
| `topic` | One of the subjects, or empty |
| `kind` | `json`, `feed`, `html`, `link`, or `capsule` for a `gemini` or `gopher` address |
| `url` | Address with the placeholders below. `https` is required, except for a link, an onion service or a local service |
| `categories` | `audio`, `video`, `archive`, `application`, `document`. Empty for every type |
| `languages` | Codes such as `fr`. Empty for every language |
| `priority` | 1 to 100. The weight in the ranking |
| `timeout` | Seconds, 1 to 180 |
| `auth` | Empty, `form` (user name and password on the login page of the site), `basic` (user name and password of HTTP), `bearer` (key in a header) or `key` (key in the address) |
| `enabled` | `true` or `false` |

| Placeholder | Replaced by |
|---|---|
| `{query}` | Words of the search |
| `{limit}` | Number of results |
| `{language}` | Code of the language, or `languageDefault` |
| `{category}` | Value of `categoryValues` for the chosen types, or `categoryDefault` |
| `{safesearch}` | 0, 1 or 2 |
| `{key}` | Key of the account |

### Reading rules (`options`)

| Kind | Option | Content |
|---|---|---|
| All | `local` | `true` when the service is on this computer or on the local network |
| All | `filterLocally` | `true` to keep only the results that contain every word |
| All | `cacheMinutes` | Time during which the same answer is used again |
| All | `emptyStatus` | HTTP status that means "nothing found", such as 404 |
| All | `categoryValues`, `categoryDefault`, `categoryJoin`, `languageDefault` | Values of the placeholders |
| `json` | `items` | Path of the list, such as `response.docs` |
| `json` | `fields` | Path of `title`, `url`, `summary`, `author`, `size`, `date`, `language`, `formats`, `hash`, `seeders`, `category`, and `file`, the address of the file itself |
| `json` | `itemsNamed` | Name of the objects that are results, wherever they are in the answer |
| `json` | `body` | JSON object sent with `POST`. A text equal to `{query}`, `{limit}` or `{language}` is replaced |
| `json` | `categoryMap` | Translation of the category given by the source |
| `json` | `error` | Path of an error message |
| `feed` | `linkFilter`, `linkPattern`, `linkReplacement` | Regular expressions that choose and rewrite the links |
| `html` | `item`, `title`, `link`, `summary`, `file` | Regular expressions. The first group is the value |
| All | `login.page` | Address of the login page, for `form`. By default, the first page of the site |
| `html` | `baseUrl` | Address that completes the relative links, when the page declares another one |
| `html` | `linkParameter` | Parameter of the link that contains the real address |
| `html` | `formUrl` | Page of the form, when it contains hidden fields that must be sent |

A path uses dots and positions, such as `authors.0.name`. In `fields.url`, the text `{...}` inserts a value: `https://example.org/item/{id}`.

### Accounts

Choose the type of account in the source, then press *Account*. The password goes to the password manager of the desktop. It is linked to the host: a change of address asks for it again.

### Add a search engine of torrents with your account

*Settings > Accounts of the sites > Add a site*:

1. Search a word on the site with your browser and copy the address of the page, such as `https://example.org/search?q=linux`. Replace the word by `{query}`.
2. Choose the access: login page, HTTP authentication, or key of a Torznab server or RSS feed.
3. Enter the address of the login page, the user name and the password.
4. Select the site in the list and press *Test*.

The program opens the login page, copies its hidden fields, sends the form and keeps the cookies in memory. They are never written to the disk. When the session expires, it signs in again. A refused password is not sent a second time until you change it or press *Test*, because some sites block an account after several attempts. The password and the cookies only go to the address of the site (same scheme, host and port), and a form that sends them elsewhere is refused.

Without reading rules, each row of the page whose link contains every word of the search becomes a result, with its size, its seeders, and its magnet link or torrent file when the row has one. If the site only shows this link on the page of the torrent, open the result in the browser, or write the rules of the kind `html`.

The command line does the same with `password SOURCE USER`, then `account SOURCE`.

A site that asks for a CAPTCHA or a second factor cannot be used this way. Jackett and Prowlarr support many of them, through the source *Torznab*.

## A site changed its address

Select it on the page *Sources* and press *Verify the domain*. The report shows the DNS, the registrar, the dates and the status, and whether the site redirects to another domain. The command line gives the same report:

```bash
meta-search-engine-cli domain example.org
```

Verify a new address with an official channel of the site before you accept it: imitations often use a similar name.

The program also watches the sites by itself: *Check the sites* on the page *Sources*, the verification at the start, or `meta-search-engine-cli watch`. It records the availability, the duration, the end of the certificate and the redirections, and exports them. **It never replaces an address**: a redirection to another domain is only reported.

## Synchronization

The catalogs are read again every seven days from the addresses of *Settings > Synchronization*, by default the directory `data/catalog` of the project. You can add the address of a team or of a friend. A synchronized catalog cannot use your local network and cannot replace your own sources.

To publish a catalog, serve a JSON file with the format above over `https`.

## Lists of eD2k servers

*Transfers > eD2k and Kad* contains the lists. State on 2026-12-27:

| List | State |
|---|---|
| emule-security.org, shortypower.org, gruk.org, emuling.gitlab.io, aMule-tools | Enabled; 54 different servers together |
| emule-qt.org | Page that recommends the list of eMule Security |
| server-met.de | Disabled: its HTTP and HTTPS addresses redirect to each other |
| electronika.fr | Disabled: the site did not answer |
| 2z4u.de, emule-inside.net | Disabled: the domains are for sale |

Use few servers and only from lists that you trust. Kad works without any server.
