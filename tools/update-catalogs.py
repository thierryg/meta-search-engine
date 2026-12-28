#!/usr/bin/env python3
"""Maintains the catalogs of data/catalog.

    update-catalogs.py update    regenerates search-engines.json from tools/engines.txt; with
                                 --tor, also from tools/onions.txt and searx.space (onion
                                 instances). Without --tor the onion entries are kept as they are
    update-catalogs.py check     requests every address of both catalogs, and prints the ones
                                 that do not answer

Only the standard library is used. The answers of the network are data: they are validated,
and the program validates the catalogs again when it loads them.
"""

import argparse
import collections
import concurrent.futures
import datetime
import http.client
import json
import pathlib
import re
import socket
import subprocess
import sys
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent / "data" / "catalog"
AGENT = {"User-Agent": "meta-search-engine"}
LIMIT = 16 * 1024 * 1024
TIMEOUT = 15
WORKERS = 24  # Sites asked at the same time. Each site only gets one request at a time.
PAUSE = 1.0   # Seconds between two requests to the same site.

# Onion instances of SearXNG that answer to automated requests, best first. Each subject of
# onions.txt uses two of them, so that one can disappear.
INSTANCES = ["ls67zxncmcqgn2vg74ckcwxgu5p3e5mf2khues3egkumhcqtbsg4kqyd",
             "searxokthnxmo7ndis35jpts2tawcwvbovuy47qtavwo7oq4jgcm5gqd"]
# Rules that read a page of SearXNG. The images have their own layout.
SEARXNG = {"item": "<article class=\"result.*?</article>",
           "title": "(?|<h3>\\s*<a[^>]*>(.*?)</a>|<span class=\"title\">(.*?)</span>)",
           "link": "(?|<h3>\\s*<a href=\"([^\"]+)\"|<a\\s+rel=\"noreferrer\"\\s+href=\"([^\"]+)\")",
           "summary": "<p class=\"content\">(.*?)</p>", "languageDefault": "all"}


def fetch(url, data=None):
    request = urllib.request.Request(url, headers=AGENT, data=data)
    with urllib.request.urlopen(request, timeout=60) as answer:
        content = answer.read(LIMIT + 1)
    if len(content) > LIMIT:
        raise ValueError(f"{url}: the answer is too large")
    return content


def identifier(prefix, name):
    plain = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode()
    slug = re.sub(r"[^a-z0-9]+", "-", plain.lower()).strip("-")
    return f"{prefix}-{slug}"[:80] if slug else ""


def entry(ident, name, url, **others):
    return {"id": ident, "name": name[:200], "group": "web", "kind": "link", "url": url,
            "rights": "mixed", "enabled": False, "priority": 20, **others}


def host(url):
    name = urllib.parse.urlsplit(url).hostname or ""
    return name.removeprefix("www.")


def lines(name):
    """Yields (subject, fields) for each line of a list of tools/."""
    topic = ""
    for line in (pathlib.Path(__file__).resolve().parent / name).read_text(encoding="utf-8").splitlines():
        if line.startswith("["):
            topic = line.strip("[]")
        elif line and not line.startswith("#"):
            yield topic, [field.strip() for field in line.split(" | ")]


def onion_instances():
    data = json.loads(fetch("https://searx.space/data/instances.json"))["instances"]
    for url, details in sorted(data.items()):
        if details.get("network_type") == "tor" and re.fullmatch(r"https?://[a-z2-7.]+\.onion/", url):
            yield url


def answers(url):
    """True when the site exists. A refusal of automated requests is an existing site."""
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers=AGENT), timeout=TIMEOUT):
            return ""
    except urllib.error.HTTPError as error:
        return "" if error.code in (401, 402, 403, 405, 406, 418, 429, 500, 503) else f"HTTP {error.code}"
    except (OSError, socket.timeout, ValueError, http.client.HTTPException) as error:
        return str(getattr(error, "reason", error))[:80] or "no answer"


def ask_politely(addresses):
    """Returns {identifier: problem} for {identifier: address}, one request at a time per site."""
    sites = collections.defaultdict(list)
    for key, url in addresses.items():
        sites[".".join(host(url).split(".")[-2:])].append((key, url))

    def ask(site):
        found = {}
        for number, (key, url) in enumerate(site):
            if number:
                time.sleep(PAUSE)
            found[key] = answers(url)
        return found

    with concurrent.futures.ThreadPoolExecutor(WORKERS) as pool:
        return {key: text for found in pool.map(ask, sites.values()) for key, text in found.items()}


def onion_answers(url, proxy):
    """Asks through Tor with curl, because the standard library has no SOCKS client."""
    run = subprocess.run(["curl", "-gsSL", "-m", "60", "-o", "/dev/null", "-w", "%{http_code}", "--proxy", f"socks5h://{proxy}", url],
                         capture_output=True, text=True, check=False)
    return "" if run.stdout[:1] == "2" else run.stderr.strip()[:80] or f"HTTP {run.stdout}"


def verify(entries, proxy=None):
    """Returns {identifier: problem}. The onion services are only verified with the proxy of Tor."""
    regular, onion = {}, {}
    for item in entries:
        url = item.get("url", "")
        for name, value in (("limit", "10"), ("language", "en"), ("safesearch", "1")):
            url = url.replace("{" + name + "}", value)
        url = re.sub(r"\{[a-z]+\}", "water", url)  # A word that the dictionaries know.
        if url and not item.get("options", {}).get("local") and not item.get("auth"):
            (onion if host(url).endswith(".onion") else regular)[item["id"]] = url
    problems = ask_politely(regular)
    problems.update(ask_politely({key: regular[key] for key, text in problems.items() if text}))  # A slow answer is not a dead site.
    if proxy:
        with concurrent.futures.ThreadPoolExecutor(6) as slow:
            problems.update(zip(onion, slow.map(lambda url: onion_answers(url, proxy), onion.values())))
    return {key: text for key, text in problems.items() if text}


def regular_engines(today):
    known = {item["name"].lower() for item in json.loads((ROOT / "sources.json").read_text(encoding="utf-8"))["sources"]}
    for topic, (name, url, *languages) in lines("engines.txt"):
        if name.lower() in known:  # The program reads it directly.
            continue
        item = entry(identifier("web", name), name, url, topic=topic, verified=today)
        if languages:
            item["languages"] = [languages[0]]
        if "{query}" not in url:
            item["description"] = "Website only: its search page has no direct address."
        yield item


def onion_engines(today):
    for topic, (name, url, *others) in lines("onions.txt"):
        item = entry(identifier("onion", name), name, url, topic=topic, verified=today, group="onion", timeout=60)
        if url != "searxng":
            if others:
                item["languages"] = [others[0]]
            yield item
            continue
        for number, instance in enumerate(INSTANCES, 1):
            engines = urllib.parse.quote(others[0], safe=",")
            yield {**item, "id": f"onion-{topic}-{identifier('x', name)[2:20].strip('-')}-{number}", "kind": "html", "priority": 45,
                   "name": f"{name} ({number})", "options": SEARXNG,
                   "url": f"http://{instance}.onion/search?q={{query}}&language={{language}}&safesearch={{safesearch}}&engines={engines}",
                   "description": "Read through a public SearXNG onion instance."}
    for url in onion_instances():
        yield {**entry(identifier("onion-searxng", host(url)[:16]), f"SearXNG {host(url)[:16]}…", url + "search?q={query}&language={language}"),
               "group": "onion", "kind": "html", "topic": "general", "priority": 40, "timeout": 60, "verified": today,
               "description": "Public SearXNG instance listed by searx.space.", "options": SEARXNG}


def update(proxy, prune):
    today = datetime.date.today().isoformat()
    path = ROOT / "search-engines.json"
    before = {item["id"]: item for item in json.loads(path.read_text(encoding="utf-8"))["sources"]} if path.exists() else {}
    entries = list(regular_engines(today))
    if proxy:
        entries += onion_engines(today)
    problems = verify(entries, proxy)
    kept = []
    for item in entries:
        if item["id"] not in problems:
            kept.append(item)
        elif item["id"] in before and not prune:  # The choices of the users refer to it: --prune removes it.
            kept.append({**item, "verified": before[item["id"]].get("verified", today)})
            problems[item["id"]] += " (kept)"
    if not proxy:
        kept += [item for item in before.values() if item["group"] == "onion"]
    for key, text in problems.items():
        print(f"  {key}: {text}")
    document = {"format": 1, "revision": today, "sources": kept}
    path.write_text(json.dumps(document, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"{len(kept)} engines, {len(problems)} did not answer")
    return 0


def check(proxy):
    failed = 0
    for name in ("sources.json", "search-engines.json"):
        entries = json.loads((ROOT / name).read_text(encoding="utf-8"))["sources"]
        problems = verify(entries, proxy)
        failed += len(problems)
        print(f"{name}: {len(entries)} sources, {len(problems)} without an answer")
        for key, text in problems.items():
            print(f"  {key}: {text}")
    return 1 if failed else 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=["update", "check"])
    parser.add_argument("--tor", metavar="HOST:PORT", help="SOCKS proxy of Tor, to verify the onion services too")
    parser.add_argument("--prune", action="store_true", help="with update: also remove the engines of the catalog that no longer answer")
    options = parser.parse_args()
    sys.exit(update(options.tor, options.prune) if options.action == "update" else check(options.tor))
