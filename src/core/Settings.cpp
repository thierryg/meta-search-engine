#include "core/Settings.h"

#include "core/EngineOptions.h"
#include "core/Files.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

static void registerCatalog()
{
    Q_INIT_RESOURCE(catalog);
}

namespace mse {
namespace {

QString fileIn(const QString& directory)
{
    return directory + QStringLiteral("/settings.json");
}

QList<ServerListSource> parseLists(const QJsonArray& array)
{
    QList<ServerListSource> lists;
    for (const auto& item : array) {
        ServerListSource list{item[QStringLiteral("name")].toString(), item[QStringLiteral("url")].toString(),
                              item[QStringLiteral("enabled")].toBool(true), item[QStringLiteral("note")].toString()};
        if (!list.url.isEmpty()) {
            lists.append(std::move(list));
        }
    }
    return lists;
}

QList<SettingDescriptor> buildDescriptors()
{
    using S = Settings;
    using enum SettingSection;
    const auto id = [](const char* text) { return QString::fromLatin1(text); };
    return {
        {"language", General, &S::language, QT_TRANSLATE_NOOP("Settings", "Language"), "", 0, 0, "",
         {{id("en"), "English"}, {id("fr"), "Français"}, {id("de"), "Deutsch"}, {id("nl"), "Nederlands"},
          {id("es"), "Español"}, {id("it"), "Italiano"}, {id("pt"), "Português"}, {id("id"), "Bahasa Indonesia"},
          {id("zh_TW"), "繁體中文"}, {id("ja"), "日本語"}, {id("ru"), "Русский"}, {id("ko"), "한국어"}}},
        {"startPage", General, &S::startPage, QT_TRANSLATE_NOOP("Settings", "Page shown at startup"), "", 0, 0, "",
         {{id("search"), QT_TRANSLATE_NOOP("Settings", "Search")}, {id("sources"), QT_TRANSLATE_NOOP("Settings", "Sources")}, {id("transfers"), QT_TRANSLATE_NOOP("Settings", "Transfers")},
          {id("library"), QT_TRANSLATE_NOOP("Settings", "History and favorites")}}},
        {"restoreWindow", General, &S::restoreWindow, QT_TRANSLATE_NOOP("Settings", "Remember the size of the window"), ""},
        {"rememberFilters", General, &S::rememberFilters, QT_TRANSLATE_NOOP("Settings", "Remember the search filters"), ""},
        {"checkAtStart", General, &S::checkAtStart, QT_TRANSLATE_NOOP("Settings", "Connect the enabled networks and agents at startup"),
         QT_TRANSLATE_NOOP("Settings", "The search page then shows what works.")},

        {"showCheck", General, &S::showCheck, QT_TRANSLATE_NOOP("Settings", "Show the verification of the connections at startup"), ""},

        {"theme", Appearance, &S::theme, QT_TRANSLATE_NOOP("Settings", "Theme"), "", 0, 0, "",
         {{id("system"), QT_TRANSLATE_NOOP("Settings", "Like the desktop")}, {id("light"), QT_TRANSLATE_NOOP("Settings", "Light")}, {id("dark"), QT_TRANSLATE_NOOP("Settings", "Dark")}}},
        {"textSize", Appearance, &S::textSize, QT_TRANSLATE_NOOP("Settings", "Text size"), "", 80, 160, "%"},
        {"compactRows", Appearance, &S::compactRows, QT_TRANSLATE_NOOP("Settings", "Compact lists"), ""},
        {"showSummaries", Appearance, &S::showSummaries, QT_TRANSLATE_NOOP("Settings", "Show the description of the selected result"), ""},

        {"resultsPerSource", Search, &S::resultsPerSource, QT_TRANSLATE_NOOP("Settings", "Results requested from each source"), "", 5, 200},
        {"parallelSearches", Search, &S::parallelSearches, QT_TRANSLATE_NOOP("Settings", "Sources queried at the same time"), "", 1, 32},
        {"sortBy", Search, &S::sortBy, QT_TRANSLATE_NOOP("Settings", "Order of the results"), "", 0, 0, "",
         {{id("relevance"), QT_TRANSLATE_NOOP("Settings", "Relevance")}, {id("date"), QT_TRANSLATE_NOOP("Settings", "Most recent first")},
          {id("size"), QT_TRANSLATE_NOOP("Settings", "Largest first")}, {id("seeders"), QT_TRANSLATE_NOOP("Settings", "Most sources first")}}},
        {"mergeDuplicates", Search, &S::mergeDuplicates, QT_TRANSLATE_NOOP("Settings", "Merge identical results"),
         QT_TRANSLATE_NOOP("Settings", "Results with the same address or the same torrent identifier appear once.")},
        {"boostTitles", Search, &S::boostTitles, QT_TRANSLATE_NOOP("Settings", "Prefer titles that contain every word"), ""},
        {"strictFilters", Search, &S::strictFilters, QT_TRANSLATE_NOOP("Settings", "Hide results with unknown information"),
         QT_TRANSLATE_NOOP("Settings", "When a filter is set, results without a known size, date or format are removed.")},
        {"showLinks", Search, &S::showLinks, QT_TRANSLATE_NOOP("Settings", "Offer the search pages of websites"),
         QT_TRANSLATE_NOOP("Settings", "Sites without a programming interface appear as links that open in the browser.")},
        {"minSeeders", Search, &S::minSeeders, QT_TRANSLATE_NOOP("Settings", "Minimum number of peers for torrents"), "", 0, 1000},
        {"excludedWords", Search, &S::excludedWords, QT_TRANSLATE_NOOP("Settings", "Excluded words"),
         QT_TRANSLATE_NOOP("Settings", "One per line. Results whose title contains one of them are removed.")},
        {"safeSearch", Search, &S::safeSearch, QT_TRANSLATE_NOOP("Settings", "Safe search"),
         QT_TRANSLATE_NOOP("Settings", "Sent to the sources that support it, such as SearXNG."), 0, 0, "",
         {{id("off"), QT_TRANSLATE_NOOP("Settings", "Off")}, {id("moderate"), QT_TRANSLATE_NOOP("Settings", "Moderate")}, {id("strict"), QT_TRANSLATE_NOOP("Settings", "Strict")}}},

        {"catalogUrls", Sources, &S::catalogUrls, QT_TRANSLATE_NOOP("Settings", "Addresses of the catalogs"),
         QT_TRANSLATE_NOOP("Settings", "One HTTPS address per line. Your own sources are never replaced.")},
        {"syncDays", Sources, &S::syncDays, QT_TRANSLATE_NOOP("Settings", "Automatic synchronization"), QT_TRANSLATE_NOOP("Settings", "0 disables it."), 0, 365, QT_TRANSLATE_NOOP("Settings", "days")},
        {"syncServers", Sources, &S::syncServers, QT_TRANSLATE_NOOP("Settings", "Also synchronize the eD2k servers"), ""},
        {"watchDays", Sources, &S::watchDays, QT_TRANSLATE_NOOP("Settings", "Verify the addresses of the sources"),
         QT_TRANSLATE_NOOP("Settings", "Asks the enabled sites and the lists of eD2k servers if they still answer. 0 disables it."), 0, 365, QT_TRANSLATE_NOOP("Settings", "days")},
        {"pauseAfterFailures", Sources, &S::pauseAfterFailures, QT_TRANSLATE_NOOP("Settings", "Failures before a source is paused"), "", 1, 20},
        {"pauseMinutes", Sources, &S::pauseMinutes, QT_TRANSLATE_NOOP("Settings", "Duration of the pause"), "", 1, 240, QT_TRANSLATE_NOOP("Settings", "minutes")},

        {"timeoutPercent", Network, &S::timeoutPercent, QT_TRANSLATE_NOOP("Settings", "Waiting time"),
         QT_TRANSLATE_NOOP("Settings", "Applied to the limit of each source. Increase it on a slow connection."), 25, 500, "%"},
        {"maxAnswerMiB", Network, &S::maxAnswerMiB, QT_TRANSLATE_NOOP("Settings", "Largest accepted answer"), "", 1, 128, "MiB"},
        {"proxy", Network, &S::proxy, QT_TRANSLATE_NOOP("Settings", "Proxy"),
         QT_TRANSLATE_NOOP("Settings", "For example http://proxy:3128 or socks5h://host:1080. The proxy then resolves the names, so private "
              "addresses can no longer be detected.")},
        {"userAgent", Network, &S::userAgent, QT_TRANSLATE_NOOP("Settings", "Program identification (User-Agent)"),
         QT_TRANSLATE_NOOP("Settings", "Leave empty for the default value.")},
        {"ipVersion", Network, &S::ipVersion, QT_TRANSLATE_NOOP("Settings", "IP version"), "", 0, 0, "",
         {{id("any"), QT_TRANSLATE_NOOP("Settings", "Automatic")}, {id("4"), "IPv4"}, {id("6"), "IPv6"}}},
        {"tls13Only", Network, &S::tls13Only, QT_TRANSLATE_NOOP("Settings", "Require TLS 1.3"), QT_TRANSLATE_NOOP("Settings", "Some older sites then stop working.")},
        {"httpsOnly", Network, &S::httpsOnly, QT_TRANSLATE_NOOP("Settings", "Refuse the sites without encryption"),
         QT_TRANSLATE_NOOP("Settings", "Every address is first tried with https. Without this option, a file that only exists without encryption can still be downloaded.")},
        {"dns", Network, &S::dns, QT_TRANSLATE_NOOP("Settings", "Encryption of the names of the sites (DNS over HTTPS)"),
         QT_TRANSLATE_NOOP("Settings", "Else the network provider sees the name of each site. The chosen service sees them instead. Tor and the proxy do not use it."), 0, 0, "",
         {{id("auto"), QT_TRANSLATE_NOOP("Settings", "Automatic")}, {id("dns4eu"), "DNS4EU"}, {id("cloudflare"), "Cloudflare"}, {id("fdn"), "FDN"}, {id("system"), QT_TRANSLATE_NOOP("Settings", "No, use the DNS of the system")}}},
        {"cacheAnswers", Network, &S::cacheAnswers, QT_TRANSLATE_NOOP("Settings", "Keep large catalogs in memory"), ""},

        {"keepHistory", Privacy, &S::keepHistory, QT_TRANSLATE_NOOP("Settings", "Keep the search history"), QT_TRANSLATE_NOOP("Settings", "It stays on this computer.")},
        {"historyDays", Privacy, &S::historyDays, QT_TRANSLATE_NOOP("Settings", "Delete the history after"), QT_TRANSLATE_NOOP("Settings", "0 keeps it forever."), 0, 3650, QT_TRANSLATE_NOOP("Settings", "days")},
        {"clearHistoryOnExit", Privacy, &S::clearHistoryOnExit, QT_TRANSLATE_NOOP("Settings", "Delete the history when the program closes"), ""},
        {"keepTorrents", Privacy, &S::keepTorrents, QT_TRANSLATE_NOOP("Settings", "Keep the links of the torrents"),
         QT_TRANSLATE_NOOP("Settings", "Found by the searches or downloaded: see History, Torrents. They are deleted with the history; the age limit spares the downloaded ones.")},
        {"confirmUnverified", Privacy, &S::confirmUnverified, QT_TRANSLATE_NOOP("Settings", "Confirm links from sources with unverified rights"), ""},
        {"confirmUnencrypted", Privacy, &S::confirmUnencrypted, QT_TRANSLATE_NOOP("Settings", "Confirm links without encryption"), ""},
        {"hideUnverified", Privacy, &S::hideUnverified, QT_TRANSLATE_NOOP("Settings", "Never query sources with unverified rights"), ""},

        {"downloadFolder", Downloads, &S::downloadFolder, QT_TRANSLATE_NOOP("Settings", "Folder of the finished downloads"), "",
         0, 0, "", {}, SettingEditor::Folder},
        {"incompleteFolder", Downloads, &S::incompleteFolder, QT_TRANSLATE_NOOP("Settings", "Folder of the downloads in progress"),
         QT_TRANSLATE_NOOP("Settings", "Leave empty for the folder Incomplete inside the previous one."), 0, 0, "", {}, SettingEditor::Folder},
        {"parallelDownloads", Downloads, &S::parallelDownloads, QT_TRANSLATE_NOOP("Settings", "Downloads at the same time"),
         QT_TRANSLATE_NOOP("Settings", "Applied separately to the files and to the torrents."), 1, 8},
        {"fileMaxDownload", Downloads, &S::fileMaxDownload, QT_TRANSLATE_NOOP("Settings", "Maximum speed of each file"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 1000000, "KiB/s"},
        {"confirmPeers", Downloads, &S::confirmPeers, QT_TRANSLATE_NOOP("Settings", "Confirm the use of the peer-to-peer networks"),
         QT_TRANSLATE_NOOP("Settings", "The other users of BitTorrent, eD2k and Kad see the IP address of this computer.")},
        {"fileManager", Downloads, &S::fileManager, QT_TRANSLATE_NOOP("Settings", "File manager"),
         QT_TRANSLATE_NOOP("Settings", "Leave empty for the default one of the desktop."), 0, 0, "", {}, SettingEditor::FileManager},
        {"ipFilterFile", Downloads, &S::ipFilterFile, QT_TRANSLATE_NOOP("Settings", "File of the filter of IP addresses"), QT_TRANSLATE_NOOP("Settings", "Formats DAT and P2P. The refused addresses apply to BitTorrent and eD2k."), 0, 0, "", {}, SettingEditor::File},
        {"mediaProgram", Downloads, &S::mediaProgram, QT_TRANSLATE_NOOP("Settings", "Program generic-video-downloader"),
         QT_TRANSLATE_NOOP("Settings", "It downloads the audio and video pages (YouTube, ARTE, PeerTube, Mixcloud…). Leave empty to look for it. A protected content is never downloaded."), 0, 0, "", {}, SettingEditor::File},
        {"mediaContent", Downloads, &S::mediaContent, QT_TRANSLATE_NOOP("Settings", "Content of the audio and video pages"), "", 0, 0, "",
         {{id("auto"), QT_TRANSLATE_NOOP("Settings", "Automatic")}, {id("audio"), QT_TRANSLATE_NOOP("Settings", "Sound only")}, {id("video"), QT_TRANSLATE_NOOP("Settings", "Video")}}},
        {"mediaAudioFormat", Downloads, &S::mediaAudioFormat, QT_TRANSLATE_NOOP("Settings", "Format of the sound"), "", 0, 0, "",
         {{id("mp3"), "MP3"}, {id("m4a"), "M4A"}, {id("opus"), "Opus"}, {id("ogg"), "Ogg"}, {id("flac"), "FLAC"}, {id("wav"), "WAV"}}},
        {"mediaVideoFormat", Downloads, &S::mediaVideoFormat, QT_TRANSLATE_NOOP("Settings", "Format of the video"), "", 0, 0, "", {{id("mp4"), "MP4"}, {id("mkv"), "MKV"}, {id("webm"), "WebM"}}},
        {"mediaQuality", Downloads, &S::mediaQuality, QT_TRANSLATE_NOOP("Settings", "Highest quality of the video"), "", 0, 0, "",
         {{id("best"), QT_TRANSLATE_NOOP("Settings", "The best")}, {id("2160"), "2160p"}, {id("1440"), "1440p"}, {id("1080"), "1080p"}, {id("720"), "720p"}, {id("480"), "480p"}, {id("360"), "360p"}}},
        {"smoothDownload", Downloads, &S::smoothDownload, QT_TRANSLATE_NOOP("Settings", "Smooth the incoming traffic"),
         QT_TRANSLATE_NOOP("Settings", "The files, BitTorrent and eD2k share a steady speed, without peaks. The other programs of the network keep a fluid connection.")},
        {"smoothDownloadSpeed", Downloads, &S::smoothDownloadSpeed, QT_TRANSLATE_NOOP("Settings", "Steady incoming speed"),
         QT_TRANSLATE_NOOP("Settings", "For the whole program. 0 follows the average speed."), 0, 10000000, "KiB/s"},
        {"smoothUpload", Downloads, &S::smoothUpload, QT_TRANSLATE_NOOP("Settings", "Smooth the outgoing traffic"), ""},
        {"smoothUploadSpeed", Downloads, &S::smoothUploadSpeed, QT_TRANSLATE_NOOP("Settings", "Steady outgoing speed"),
         QT_TRANSLATE_NOOP("Settings", "For the whole program. 0 follows the average speed."), 0, 10000000, "KiB/s"},
        {"smoothReaction", Downloads, &S::smoothReaction, QT_TRANSLATE_NOOP("Settings", "Reaction time of the smoothing"),
         QT_TRANSLATE_NOOP("Settings", "A longer time gives a steadier speed that grows more slowly."), 1, 60, QT_TRANSLATE_NOOP("Settings", "seconds")},
        {"reducedSpeed", Downloads, &S::reducedSpeed, QT_TRANSLATE_NOOP("Settings", "Reduced speeds"), QT_TRANSLATE_NOOP("Settings", "They apply to BitTorrent and eD2k."), 0, 0, "",
         {{id("never"), QT_TRANSLATE_NOOP("Settings", "Never")}, {id("always"), QT_TRANSLATE_NOOP("Settings", "Always")}, {id("schedule"), QT_TRANSLATE_NOOP("Settings", "At chosen hours")}}},
        {"reducedDownload", Downloads, &S::reducedDownload, QT_TRANSLATE_NOOP("Settings", "Reduced download speed"), "", 1, 1000000, "KiB/s"},
        {"reducedUpload", Downloads, &S::reducedUpload, QT_TRANSLATE_NOOP("Settings", "Reduced upload speed"), "", 1, 1000000, "KiB/s"},
        {"reducedFrom", Downloads, &S::reducedFrom, QT_TRANSLATE_NOOP("Settings", "From"), "", 0, 23, "h"},
        {"reducedTo", Downloads, &S::reducedTo, QT_TRANSLATE_NOOP("Settings", "To"), "", 0, 23, "h"},
        {"reducedDays", Downloads, &S::reducedDays, QT_TRANSLATE_NOOP("Settings", "Days"), "", 0, 0, "",
         {{id("all"), QT_TRANSLATE_NOOP("Settings", "Every day")}, {id("weekdays"), QT_TRANSLATE_NOOP("Settings", "Monday to Friday")}, {id("weekend"), QT_TRANSLATE_NOOP("Settings", "Saturday and Sunday")}}},

        {"torrentPort", Torrent, &S::torrentPort, QT_TRANSLATE_NOOP("Settings", "Port"), QT_TRANSLATE_NOOP("Settings", "0 for an automatic choice."), 0, 65535},
        {"torrentOpenPort", Torrent, &S::torrentOpenPort, QT_TRANSLATE_NOOP("Settings", "Ask the router to open the port"), QT_TRANSLATE_NOOP("Settings", "With UPnP or NAT-PMP.")},
        {"torrentTransport", Torrent, &S::torrentTransport, QT_TRANSLATE_NOOP("Settings", "Transport"), "", 0, 0, "",
         {{id("all"), QT_TRANSLATE_NOOP("Settings", "TCP and µTP")}, {id("tcp"), "TCP"}, {id("utp"), "µTP"}}},
        {"torrentInterface", Torrent, &S::torrentInterface, QT_TRANSLATE_NOOP("Settings", "Network interface or address"), QT_TRANSLATE_NOOP("Settings", "For example tun0 for a VPN: nothing then leaves through another one. Leave empty for every interface.")},
        {"torrentConnections", Torrent, &S::torrentConnections, QT_TRANSLATE_NOOP("Settings", "Maximum number of connections"), "", 2, 10000},
        {"torrentPeersEach", Torrent, &S::torrentPeersEach, QT_TRANSLATE_NOOP("Settings", "Maximum number of connections for each torrent"), "", 2, 2000},
        {"torrentSlots", Torrent, &S::torrentSlots, QT_TRANSLATE_NOOP("Settings", "Files sent at the same time"), QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 1000},
        {"torrentSlotsEach", Torrent, &S::torrentSlotsEach, QT_TRANSLATE_NOOP("Settings", "Files sent at the same time for each torrent"), "", 1, 100},
        {"torrentSameAddress", Torrent, &S::torrentSameAddress, QT_TRANSLATE_NOOP("Settings", "Accept several connections from the same address"), ""},
        {"torrentProxy", Torrent, &S::torrentProxy, QT_TRANSLATE_NOOP("Settings", "Use the proxy of the page Network"), ""},
        {"torrentMaxDownload", Torrent, &S::torrentMaxDownload, QT_TRANSLATE_NOOP("Settings", "Maximum download speed"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 1000000, "KiB/s"},
        {"torrentMaxUpload", Torrent, &S::torrentMaxUpload, QT_TRANSLATE_NOOP("Settings", "Maximum upload speed"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 1000000, "KiB/s"},
        {"torrentCountOverhead", Torrent, &S::torrentCountOverhead, QT_TRANSLATE_NOOP("Settings", "Count the packets of the network in the limits"), ""},
        {"torrentDiscover", Torrent, &S::torrentDiscover, QT_TRANSLATE_NOOP("Settings", "Find peers with DHT"), QT_TRANSLATE_NOOP("Settings", "A network without a server. Most magnet links need it.")},
        {"torrentPex", Torrent, &S::torrentPex, QT_TRANSLATE_NOOP("Settings", "Exchange peers with the other users (PEX)"), ""},
        {"torrentLsd", Torrent, &S::torrentLsd, QT_TRANSLATE_NOOP("Settings", "Find peers on the local network (LSD)"), ""},
        {"torrentEncrypt", Torrent, &S::torrentEncrypt, QT_TRANSLATE_NOOP("Settings", "Refuse the connections without encryption"),
         QT_TRANSLATE_NOOP("Settings", "The encryption hides the content from the network provider, not your address from the other users.")},
        {"torrentAnonymous", Torrent, &S::torrentAnonymous, QT_TRANSLATE_NOOP("Settings", "Anonymous mode"), QT_TRANSLATE_NOOP("Settings", "Hides the name of the program. Your address stays visible, except behind a proxy or a VPN.")},
        {"torrentPaused", Torrent, &S::torrentPaused, QT_TRANSLATE_NOOP("Settings", "Add the torrents without starting them"), ""},
        {"torrentActiveSeeds", Torrent, &S::torrentActiveSeeds, QT_TRANSLATE_NOOP("Settings", "Complete torrents shared at the same time"), "", 0, 1000},
        {"torrentIgnoreSlow", Torrent, &S::torrentIgnoreSlow, QT_TRANSLATE_NOOP("Settings", "Do not count the slow torrents"), ""},
        {"torrentSeedPercent", Torrent, &S::torrentSeedPercent, QT_TRANSLATE_NOOP("Settings", "Share after the download"),
         QT_TRANSLATE_NOOP("Settings", "Part of the size that is sent to the others before the torrent stops. 0 stops it immediately."), 0, 10000, "%"},
        {"torrentSeedMinutes", Torrent, &S::torrentSeedMinutes, QT_TRANSLATE_NOOP("Settings", "Stop to share after"), QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 525600, QT_TRANSLATE_NOOP("Settings", "minutes")},
        {"torrentSequential", Torrent, &S::torrentSequential, QT_TRANSLATE_NOOP("Settings", "Download the parts in order"), QT_TRANSLATE_NOOP("Settings", "To watch a video before the end. The other users receive less.")},
        {"torrentPreallocate", Torrent, &S::torrentPreallocate, QT_TRANSLATE_NOOP("Settings", "Reserve the space on the disk"), ""},
        {"torrentDiskThreads", Torrent, &S::torrentDiskThreads, QT_TRANSLATE_NOOP("Settings", "Threads for the disk"), "", 1, 64},
        {"torrentAllTrackers", Torrent, &S::torrentAllTrackers, QT_TRANSLATE_NOOP("Settings", "Announce to every tracker"), ""},
        {"torrentTrackers", Torrent, &S::torrentTrackers, QT_TRANSLATE_NOOP("Settings", "Trackers added to each new torrent"), QT_TRANSLATE_NOOP("Settings", "One address per line. The private torrents never receive them.")},
        {"torrentExtra", Torrent, &S::torrentExtra, QT_TRANSLATE_NOOP("Settings", "Other options of libtorrent"), QT_TRANSLATE_NOOP("Settings", "One option per line, with the names of libtorrent. They replace the settings above. For example: peer_timeout=60")},

        {"ed2kEnabled", Ed2k, &S::ed2kEnabled, QT_TRANSLATE_NOOP("Settings", "Connect to the eD2k and Kad networks"),
         QT_TRANSLATE_NOOP("Settings", "The servers and the other users see the IP address of this computer and the searches.")},
        {"ed2kServers", Ed2k, &S::ed2kServers, QT_TRANSLATE_NOOP("Settings", "Use the eD2k servers"), ""},
        {"ed2kKad", Ed2k, &S::ed2kKad, QT_TRANSLATE_NOOP("Settings", "Use the Kad network"), QT_TRANSLATE_NOOP("Settings", "This network has no server.")},
        {"ed2kNetwork", Ed2k, &S::ed2kNetwork, QT_TRANSLATE_NOOP("Settings", "Network of the searches"), "", 0, 0, "",
         {{id("all"), QT_TRANSLATE_NOOP("Settings", "Every network")}, {id("kad"), "Kad"}, {id("global"), QT_TRANSLATE_NOOP("Settings", "Every eD2k server")}, {id("local"), QT_TRANSLATE_NOOP("Settings", "Connected eD2k server")}}},
        {"ed2kNick", Ed2k, &S::ed2kNick, QT_TRANSLATE_NOOP("Settings", "Nickname"), QT_TRANSLATE_NOOP("Settings", "Shown to the other users.")},
        {"ed2kPort", Ed2k, &S::ed2kPort, QT_TRANSLATE_NOOP("Settings", "TCP port"), QT_TRANSLATE_NOOP("Settings", "Effective at the next start."), 1, 65535},
        {"ed2kUdpPort", Ed2k, &S::ed2kUdpPort, QT_TRANSLATE_NOOP("Settings", "UDP port"), QT_TRANSLATE_NOOP("Settings", "Effective at the next start."), 1, 65535},
        {"ed2kAddress", Ed2k, &S::ed2kAddress, QT_TRANSLATE_NOOP("Settings", "Address of the network interface"), QT_TRANSLATE_NOOP("Settings", "Leave empty for every interface.")},
        {"ed2kConnections", Ed2k, &S::ed2kConnections, QT_TRANSLATE_NOOP("Settings", "Maximum number of connections"), "", 10, 10000},
        {"ed2kConnectionRate", Ed2k, &S::ed2kConnectionRate, QT_TRANSLATE_NOOP("Settings", "New connections in five seconds"), "", 5, 500},
        {"ed2kProxy", Ed2k, &S::ed2kProxy, QT_TRANSLATE_NOOP("Settings", "Use the proxy of the page Network"), ""},
        {"ed2kMaxDownload", Ed2k, &S::ed2kMaxDownload, QT_TRANSLATE_NOOP("Settings", "Maximum download speed"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 1000000, "KiB/s"},
        {"ed2kMaxUpload", Ed2k, &S::ed2kMaxUpload, QT_TRANSLATE_NOOP("Settings", "Maximum upload speed"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit. The network slows down the downloads of those who share little."), 0, 1000000, "KiB/s"},
        {"ed2kSlot", Ed2k, &S::ed2kSlot, QT_TRANSLATE_NOOP("Settings", "Speed for each user who receives"), "", 1, 1000, "KiB/s"},
        {"ed2kReconnect", Ed2k, &S::ed2kReconnect, QT_TRANSLATE_NOOP("Settings", "Connect again after a loss"), ""},
        {"ed2kSafeConnect", Ed2k, &S::ed2kSafeConnect, QT_TRANSLATE_NOOP("Settings", "Try one server at a time"), ""},
        {"ed2kSmartId", Ed2k, &S::ed2kSmartId, QT_TRANSLATE_NOOP("Settings", "Look for another server after a low ID"), ""},
        {"ed2kServerPriorities", Ed2k, &S::ed2kServerPriorities, QT_TRANSLATE_NOOP("Settings", "Use the priorities of the servers"), ""},
        {"ed2kDeadServers", Ed2k, &S::ed2kDeadServers, QT_TRANSLATE_NOOP("Settings", "Remove a server after"), QT_TRANSLATE_NOOP("Settings", "0 keeps the servers that do not answer."), 0, 10, QT_TRANSLATE_NOOP("Settings", "failures")},
        {"ed2kKeepAlive", Ed2k, &S::ed2kKeepAlive, QT_TRANSLATE_NOOP("Settings", "Keep the connection to the server alive"), QT_TRANSLATE_NOOP("Settings", "0 disables it."), 0, 120, QT_TRANSLATE_NOOP("Settings", "minutes")},
        {"ed2kServersFromServer", Ed2k, &S::ed2kServersFromServer, QT_TRANSLATE_NOOP("Settings", "Accept the servers sent by the server"), QT_TRANSLATE_NOOP("Settings", "A dishonest server could send you to others. The chosen lists are safer.")},
        {"ed2kServersFromClients", Ed2k, &S::ed2kServersFromClients, QT_TRANSLATE_NOOP("Settings", "Accept the servers sent by the other users"), QT_TRANSLATE_NOOP("Settings", "Not recommended, for the same reason.")},
        {"ed2kSources", Ed2k, &S::ed2kSources, QT_TRANSLATE_NOOP("Settings", "Maximum number of sources for each file"), "", 10, 5000},
        {"ed2kQueue", Ed2k, &S::ed2kQueue, QT_TRANSLATE_NOOP("Settings", "Length of the waiting list"), "", 500, 10000},
        {"ed2kPaused", Ed2k, &S::ed2kPaused, QT_TRANSLATE_NOOP("Settings", "Add the files without starting them"), ""},
        {"ed2kStartNext", Ed2k, &S::ed2kStartNext, QT_TRANSLATE_NOOP("Settings", "Start the next paused file after a download"), ""},
        {"ed2kPreview", Ed2k, &S::ed2kPreview, QT_TRANSLATE_NOOP("Settings", "Download the first and the last parts first"), ""},
        {"ed2kAutoDownload", Ed2k, &S::ed2kAutoDownload, QT_TRANSLATE_NOOP("Settings", "Automatic priority of the new downloads"), ""},
        {"ed2kAutoUpload", Ed2k, &S::ed2kAutoUpload, QT_TRANSLATE_NOOP("Settings", "Automatic priority of the shared files"), ""},
        {"ed2kDropSlow", Ed2k, &S::ed2kDropSlow, QT_TRANSLATE_NOOP("Settings", "Leave the slow sources"), ""},
        {"ed2kEndgame", Ed2k, &S::ed2kEndgame, QT_TRANSLATE_NOOP("Settings", "Ask several sources for the last blocks"), ""},
        {"ed2kRepair", Ed2k, &S::ed2kRepair, QT_TRANSLATE_NOOP("Settings", "Repair the damaged parts (ICH)"), ""},
        {"ed2kTrustHashes", Ed2k, &S::ed2kTrustHashes, QT_TRANSLATE_NOOP("Settings", "Trust every AICH hash"), QT_TRANSLATE_NOOP("Settings", "Not recommended.")},
        {"ed2kAllocate", Ed2k, &S::ed2kAllocate, QT_TRANSLATE_NOOP("Settings", "Reserve the space on the disk"), ""},
        {"ed2kMinDisk", Ed2k, &S::ed2kMinDisk, QT_TRANSLATE_NOOP("Settings", "Stop when the free space is less than"), QT_TRANSLATE_NOOP("Settings", "0 disables it."), 0, 1000000, "MiB"},
        {"ed2kBuffer", Ed2k, &S::ed2kBuffer, QT_TRANSLATE_NOOP("Settings", "Memory for each file"), QT_TRANSLATE_NOOP("Settings", "In units of 15 KiB."), 1, 100},
        {"ed2kObfuscation", Ed2k, &S::ed2kObfuscation, QT_TRANSLATE_NOOP("Settings", "Protocol obfuscation"), QT_TRANSLATE_NOOP("Settings", "It hides the protocol from the network provider. It is not a strong encryption."), 0, 0, "",
         {{id("off"), QT_TRANSLATE_NOOP("Settings", "Off")}, {id("preferred"), QT_TRANSLATE_NOOP("Settings", "When it is possible")}, {id("required"), QT_TRANSLATE_NOOP("Settings", "Always, refuse the others")}}},
        {"ed2kIdentity", Ed2k, &S::ed2kIdentity, QT_TRANSLATE_NOOP("Settings", "Secure identification"), QT_TRANSLATE_NOOP("Settings", "Protects your credits with the other users.")},
        {"ed2kSharesVisible", Ed2k, &S::ed2kSharesVisible, QT_TRANSLATE_NOOP("Settings", "Who can see the list of the shared files"), "", 0, 0, "",
         {{id("nobody"), QT_TRANSLATE_NOOP("Settings", "Nobody")}, {id("friends"), QT_TRANSLATE_NOOP("Settings", "Friends")}, {id("everybody"), QT_TRANSLATE_NOOP("Settings", "Everybody")}}},
        {"ed2kFilterLan", Ed2k, &S::ed2kFilterLan, QT_TRANSLATE_NOOP("Settings", "Refuse the private addresses"), ""},
        {"ed2kParanoid", Ed2k, &S::ed2kParanoid, QT_TRANSLATE_NOOP("Settings", "Refuse the users with an inconsistent address"), ""},
        {"ed2kFilterLevel", Ed2k, &S::ed2kFilterLevel, QT_TRANSLATE_NOOP("Settings", "Level of the filter of addresses"), QT_TRANSLATE_NOOP("Settings", "The entries of the filter below this level are refused."), 0, 255},
        {"ed2kExtra", Ed2k, &S::ed2kExtra, QT_TRANSLATE_NOOP("Settings", "Other options of aMule"), QT_TRANSLATE_NOOP("Settings", "One option per line, with the names of amule.conf. They replace the settings above. For example: KadMaxSourceSearches=20")},

        {"torEnabled", Tor, &S::torEnabled, QT_TRANSLATE_NOOP("Settings", "Search onion services"),
         QT_TRANSLATE_NOOP("Settings", "Tor is a part of this program. It starts with the first search that needs it.")},
        {"torForEverything", Tor, &S::torForEverything, QT_TRANSLATE_NOOP("Settings", "Send every search and file through Tor"),
         QT_TRANSLATE_NOOP("Settings", "Slower, and some sites refuse Tor. BitTorrent, eD2k and Kad are then disabled, because they would show your address.")},
        {"torBridges", Tor, &S::torBridges, QT_TRANSLATE_NOOP("Settings", "Bridges"), QT_TRANSLATE_NOOP("Settings", "One per line, from bridges.torproject.org. They help when the network blocks Tor.")},
        {"torTransport", Tor, &S::torTransport, QT_TRANSLATE_NOOP("Settings", "Program of the transports"), QT_TRANSLATE_NOOP("Settings", "For the bridges obfs4, webtunnel or snowflake, for example /usr/bin/obfs4proxy or lyrebird."), 0, 0, "", {}, SettingEditor::File},
        {"torWebPorts", Tor, &S::torWebPorts, QT_TRANSLATE_NOOP("Settings", "Only use the ports 80 and 443"), QT_TRANSLATE_NOOP("Settings", "For a firewall that blocks the others.")},
        {"torIpv6", Tor, &S::torIpv6, QT_TRANSLATE_NOOP("Settings", "Use IPv6"), ""},
        {"torProxy", Tor, &S::torProxy, QT_TRANSLATE_NOOP("Settings", "Use the proxy of the page Network"), ""},
        {"torCircuitMinutes", Tor, &S::torCircuitMinutes, QT_TRANSLATE_NOOP("Settings", "Use a circuit during"), "", 1, 1440, QT_TRANSLATE_NOOP("Settings", "minutes")},
        {"torEntry", Tor, &S::torEntry, QT_TRANSLATE_NOOP("Settings", "Countries of the first relay"), QT_TRANSLATE_NOOP("Settings", "Codes of two letters, for example: fr, de, ch. A choice makes you easier to recognize.")},
        {"torExit", Tor, &S::torExit, QT_TRANSLATE_NOOP("Settings", "Countries of the exit"), QT_TRANSLATE_NOOP("Settings", "Codes of two letters, for example: fr, de, ch.")},
        {"torExclude", Tor, &S::torExclude, QT_TRANSLATE_NOOP("Settings", "Countries to avoid"), QT_TRANSLATE_NOOP("Settings", "Codes of two letters, for example: fr, de, ch.")},
        {"torStrict", Tor, &S::torStrict, QT_TRANSLATE_NOOP("Settings", "Never use the avoided countries"), QT_TRANSLATE_NOOP("Settings", "Some sites can then become unreachable.")},
        {"torPadding", Tor, &S::torPadding, QT_TRANSLATE_NOOP("Settings", "Hide the volume of the traffic"), "", 0, 0, "",
         {{id("auto"), QT_TRANSLATE_NOOP("Settings", "Automatic")}, {id("always"), QT_TRANSLATE_NOOP("Settings", "Always")}, {id("never"), QT_TRANSLATE_NOOP("Settings", "Never")}}},
        {"torMaxSpeed", Tor, &S::torMaxSpeed, QT_TRANSLATE_NOOP("Settings", "Maximum speed"), QT_TRANSLATE_NOOP("Settings", "0 for no limit. Tor does not accept less than 75."), 0, 1000000, "KiB/s"},
        {"torExtra", Tor, &S::torExtra, QT_TRANSLATE_NOOP("Settings", "Other options of Tor"), QT_TRANSLATE_NOOP("Settings", "One option per line, like in the file torrc. For example: NumEntryGuards 2")},

        {"i2pEnabled", I2p, &S::i2pEnabled, QT_TRANSLATE_NOOP("Settings", "Search the sites of the I2P network"), QT_TRANSLATE_NOOP("Settings", "The router i2pd is a part of this program. It starts with the first search that needs it. The first connection takes some minutes.")},
        {"i2pPort", I2p, &S::i2pPort, QT_TRANSLATE_NOOP("Settings", "Port"), QT_TRANSLATE_NOOP("Settings", "0 for an automatic choice."), 0, 65535},
        {"i2pTransport", I2p, &S::i2pTransport, QT_TRANSLATE_NOOP("Settings", "Transport"), "", 0, 0, "",
         {{id("all"), QT_TRANSLATE_NOOP("Settings", "NTCP2 and SSU2")}, {id("ntcp2"), "NTCP2 (TCP)"}, {id("ssu2"), "SSU2 (UDP)"}}},
        {"i2pIpv6", I2p, &S::i2pIpv6, QT_TRANSLATE_NOOP("Settings", "Use IPv6"), ""},
        {"i2pProxy", I2p, &S::i2pProxy, QT_TRANSLATE_NOOP("Settings", "Use the proxy of the page Network"), ""},
        {"i2pHidden", I2p, &S::i2pHidden, QT_TRANSLATE_NOOP("Settings", "Do not publish the address of this computer"), QT_TRANSLATE_NOOP("Settings", "The connection is slower.")},
        {"i2pTransit", I2p, &S::i2pTransit, QT_TRANSLATE_NOOP("Settings", "Carry the traffic of the other users"), QT_TRANSLATE_NOOP("Settings", "The network depends on it, and your own traffic is better hidden. The content is encrypted, and it never leaves to the Internet from here.")},
        {"i2pBandwidth", I2p, &S::i2pBandwidth, QT_TRANSLATE_NOOP("Settings", "Bandwidth"), "", 16, 1000000, "KiB/s"},
        {"i2pShare", I2p, &S::i2pShare, QT_TRANSLATE_NOOP("Settings", "Part of the bandwidth for the others"), "", 0, 100, "%"},
        {"i2pTunnelLength", I2p, &S::i2pTunnelLength, QT_TRANSLATE_NOOP("Settings", "Computers in each tunnel"), QT_TRANSLATE_NOOP("Settings", "Less is faster but protects less."), 1, 7},
        {"i2pTunnels", I2p, &S::i2pTunnels, QT_TRANSLATE_NOOP("Settings", "Number of tunnels"), "", 1, 16},
        {"i2pSubscriptions", I2p, &S::i2pSubscriptions, QT_TRANSLATE_NOOP("Settings", "Address books"), QT_TRANSLATE_NOOP("Settings", "One address per line. They translate the names of the sites.")},
        {"i2pExtra", I2p, &S::i2pExtra, QT_TRANSLATE_NOOP("Settings", "Other options of i2pd"), QT_TRANSLATE_NOOP("Settings", "One option per line, with the names of the command line of i2pd. For example: ssu2.mtu4=1400")},

        {"hyphanetEnabled", Hyphanet, &S::hyphanetEnabled, QT_TRANSLATE_NOOP("Settings", "Search the freesites of Hyphanet (Freenet)"), QT_TRANSLATE_NOOP("Settings", "The node of Hyphanet is a part of this program, but it needs Java. It starts with the first search that needs it. The first connection takes some minutes.")},
        {"hyphanetIntegrated", Hyphanet, &S::hyphanetIntegrated, QT_TRANSLATE_NOOP("Settings", "Use the node of this program"), QT_TRANSLATE_NOOP("Settings", "Disable this option to use a node that you installed yourself, at the address below.")},
        {"hyphanetUpload", Hyphanet, &S::hyphanetUpload, QT_TRANSLATE_NOOP("Settings", "Maximum upload speed"), "", 10, 1000000, "KiB/s"},
        {"hyphanetStoreMiB", Hyphanet, &S::hyphanetStoreMiB, QT_TRANSLATE_NOOP("Settings", "Disk space for the network"), QT_TRANSLATE_NOOP("Settings", "The node keeps encrypted pieces of the files of all the users."), 64, 1000000, "MiB"},
        {"hyphanetUrl", Hyphanet, &S::hyphanetUrl, QT_TRANSLATE_NOOP("Settings", "Address of the local node"), ""},
        {"hyphanetMinutes", Hyphanet, &S::hyphanetMinutes, QT_TRANSLATE_NOOP("Settings", "Waiting time for a page"), QT_TRANSLATE_NOOP("Settings", "A page that nobody asked recently takes long."), 1, 30, QT_TRANSLATE_NOOP("Settings", "minutes")},
        {"hyphanetMaxMiB", Hyphanet, &S::hyphanetMaxMiB, QT_TRANSLATE_NOOP("Settings", "Largest accepted page"), "", 1, 128, "MiB"},

        {"assistantModel", Assistant, &S::assistantModel, QT_TRANSLATE_NOOP("Settings", "Model"), "", 0, 0, "", {}, SettingEditor::Model},
        {"assistantRank", Assistant, &S::assistantRank, QT_TRANSLATE_NOOP("Settings", "Choose the best results after the search"),
         QT_TRANSLATE_NOOP("Settings", "The model reads the first results and explains its choice. This takes some seconds more.")},
        {"assistantStart", Assistant, &S::assistantStart, QT_TRANSLATE_NOOP("Settings", "Search in plain words by default"), ""},
        {"llmThreads", Assistant, &S::llmThreads, QT_TRANSLATE_NOOP("Settings", "Processor cores for the model"), QT_TRANSLATE_NOOP("Settings", "0 for an automatic choice."), 0, 64},
        {"llmUnloadMinutes", Assistant, &S::llmUnloadMinutes, QT_TRANSLATE_NOOP("Settings", "Free the memory of the model after"), "", 1, 240, QT_TRANSLATE_NOOP("Settings", "minutes")},

        {"agentsEnabled", Agents, &S::agentsEnabled, QT_TRANSLATE_NOOP("Settings", "Use the AI agents of the Internet"),
         QT_TRANSLATE_NOOP("Settings", "The chosen agents receive the text of the searches. Those that need a key are paid with your account.")},
        {"agentMonthlyLimit", Agents, &S::agentMonthlyLimit, QT_TRANSLATE_NOOP("Settings", "Maximum number of questions per month and agent"),
         QT_TRANSLATE_NOOP("Settings", "0 for no limit."), 0, 100000},
    };
}

} // namespace

QList<ServerListSource> defaultServerLists()
{
    registerCatalog();
    const auto content = readFile(QStringLiteral(":/catalog/emule-servers.json"));
    return parseLists(QJsonDocument::fromJson(content.value_or(QByteArray())).object()[QStringLiteral("lists")].toArray());
}

const QList<SettingDescriptor>& settingDescriptors()
{
    static const QList<SettingDescriptor> descriptors = buildDescriptors();
    return descriptors;
}

const char* settingHeading(const SettingDescriptor& descriptor)
{
    static const QHash<QString, const char*> headings{
        {QStringLiteral("torrentPort"), QT_TRANSLATE_NOOP("Settings", "Connection")},
        {QStringLiteral("torrentMaxDownload"), QT_TRANSLATE_NOOP("Settings", "Speed")},
        {QStringLiteral("torrentDiscover"), QT_TRANSLATE_NOOP("Settings", "Discovery and privacy")},
        {QStringLiteral("torrentPaused"), QT_TRANSLATE_NOOP("Settings", "Queue and sharing")},
        {QStringLiteral("torrentSequential"), QT_TRANSLATE_NOOP("Settings", "Files and trackers")},
        {QStringLiteral("torrentExtra"), QT_TRANSLATE_NOOP("Settings", "Advanced")},
        {QStringLiteral("ed2kEnabled"), QT_TRANSLATE_NOOP("Settings", "Networks")},
        {QStringLiteral("ed2kPort"), QT_TRANSLATE_NOOP("Settings", "Connection")},
        {QStringLiteral("ed2kMaxDownload"), QT_TRANSLATE_NOOP("Settings", "Speed")},
        {QStringLiteral("ed2kReconnect"), QT_TRANSLATE_NOOP("Settings", "Servers")},
        {QStringLiteral("ed2kSources"), QT_TRANSLATE_NOOP("Settings", "Files")},
        {QStringLiteral("ed2kObfuscation"), QT_TRANSLATE_NOOP("Settings", "Security")},
        {QStringLiteral("ed2kExtra"), QT_TRANSLATE_NOOP("Settings", "Advanced")},
        {QStringLiteral("torEnabled"), QT_TRANSLATE_NOOP("Settings", "Use")},
        {QStringLiteral("torBridges"), QT_TRANSLATE_NOOP("Settings", "Connection")},
        {QStringLiteral("torCircuitMinutes"), QT_TRANSLATE_NOOP("Settings", "Circuits")},
        {QStringLiteral("torPadding"), QT_TRANSLATE_NOOP("Settings", "Traffic")},
        {QStringLiteral("torExtra"), QT_TRANSLATE_NOOP("Settings", "Advanced")},
        {QStringLiteral("i2pEnabled"), QT_TRANSLATE_NOOP("Settings", "Use")},
        {QStringLiteral("i2pPort"), QT_TRANSLATE_NOOP("Settings", "Connection")},
        {QStringLiteral("i2pTransit"), QT_TRANSLATE_NOOP("Settings", "Sharing")},
        {QStringLiteral("i2pTunnelLength"), QT_TRANSLATE_NOOP("Settings", "Tunnels")},
        {QStringLiteral("i2pSubscriptions"), QT_TRANSLATE_NOOP("Settings", "Names")},
        {QStringLiteral("i2pExtra"), QT_TRANSLATE_NOOP("Settings", "Advanced")},
        {QStringLiteral("mediaProgram"), QT_TRANSLATE_NOOP("Settings", "Audio and video pages")},
        {QStringLiteral("smoothDownload"), QT_TRANSLATE_NOOP("Settings", "Smoothing of the bandwidth")},
        {QStringLiteral("reducedSpeed"), QT_TRANSLATE_NOOP("Settings", "Reduced speeds")}};
    return headings.value(QLatin1String(descriptor.key));
}

const SettingDescriptor* findSetting(const QString& key)
{
    for (const auto& descriptor : settingDescriptors()) {
        if (key == QLatin1String(descriptor.key)) {
            return &descriptor;
        }
    }
    return nullptr;
}

QJsonValue readSetting(const Settings& settings, const SettingDescriptor& descriptor)
{
    return std::visit(
        [&settings](auto member) -> QJsonValue {
            const auto& value = settings.*member;
            if constexpr (std::is_same_v<decltype(member), QStringList Settings::*>) {
                return QJsonArray::fromStringList(value);
            } else {
                return value;
            }
        },
        descriptor.member);
}

Status writeSetting(Settings& settings, const SettingDescriptor& descriptor, const QJsonValue& value)
{
    const auto invalid = [&descriptor](const QString& reason) {
        return fail(ErrorCode::InvalidArgument, QStringLiteral("%1: %2").arg(QLatin1String(descriptor.key), reason));
    };
    if (const auto* flag = std::get_if<bool Settings::*>(&descriptor.member)) {
        if (!value.isBool()) {
            return invalid(QStringLiteral("true or false is expected"));
        }
        settings.*(*flag) = value.toBool();
    } else if (const auto* number = std::get_if<int Settings::*>(&descriptor.member)) {
        const int candidate = value.toInt(descriptor.minimum - 1);
        if (candidate < descriptor.minimum || candidate > descriptor.maximum) {
            return invalid(QStringLiteral("a number from %1 to %2 is expected").arg(descriptor.minimum).arg(descriptor.maximum));
        }
        settings.*(*number) = candidate;
    } else if (const auto* text = std::get_if<QString Settings::*>(&descriptor.member)) {
        const QString candidate = value.toString().trimmed();
        const bool known = std::ranges::any_of(descriptor.choices, [&candidate](const auto& c) { return c.first == candidate; });
        if (!value.isString() || (!descriptor.choices.isEmpty() && !known)) {
            return invalid(QStringLiteral("this value is not allowed"));
        }
        if ((descriptor.editor == SettingEditor::Folder || descriptor.editor == SettingEditor::File) && !candidate.isEmpty() && !QDir::isAbsolutePath(candidate)) {
            return invalid(QStringLiteral("an absolute path is expected"));
        }
        if (candidate.contains(QRegularExpression(QStringLiteral("[\\x00-\\x1f]")))) { // It would add lines to the files of the engines.
            return invalid(QStringLiteral("a single line is expected"));
        }
        settings.*(*text) = candidate;
    } else if (const auto* list = std::get_if<QStringList Settings::*>(&descriptor.member)) {
        if (!value.isArray()) {
            return invalid(QStringLiteral("a list is expected"));
        }
        QStringList items;
        for (const auto& item : value.toArray()) {
            if (const QString line = item.toString().trimmed(); !line.isEmpty()) {
                items.append(line);
            }
        }
        if (QStringList refused; QLatin1String(descriptor.key).endsWith(QLatin1String("Extra"))) {
            static_cast<void>(extraOptions(descriptor.section, items, &refused));
            if (!refused.isEmpty()) {
                return invalid(QStringLiteral("this option is invalid, or reserved for the program: %1").arg(refused.first()));
            }
        }
        settings.*(*list) = items;
    }
    return {};
}

Settings Settings::defaults()
{
    Settings settings;
    const QString repository =
        QStringLiteral("https://raw.githubusercontent.com/thierryg/meta-search-engine/main/data/catalog/");
    settings.catalogUrls = {repository + QStringLiteral("sources.json"),
                            repository + QStringLiteral("search-engines.json")};
    settings.downloadFolder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    settings.serverLists = defaultServerLists();
    return settings;
}

QJsonObject Settings::toJson() const
{
    QJsonObject object;
    for (const auto& descriptor : settingDescriptors()) {
        object[QLatin1String(descriptor.key)] = readSetting(*this, descriptor);
    }
    QJsonArray lists;
    for (const auto& list : serverLists) {
        lists.append(QJsonObject{{QStringLiteral("name"), list.name}, {QStringLiteral("url"), list.url},
                                 {QStringLiteral("enabled"), list.enabled}, {QStringLiteral("note"), list.note}});
    }
    object[QStringLiteral("serverLists")] = lists;
    object[QStringLiteral("lastSync")] = lastSync.toString(Qt::ISODate);
    return object;
}

Settings Settings::fromJson(const QJsonObject& object)
{
    Settings settings = defaults();
    for (const auto& descriptor : settingDescriptors()) {
        const auto value = object[QLatin1String(descriptor.key)];
        if (!value.isUndefined()) {
            if (const auto written = writeSetting(settings, descriptor, value); !written) {
                qWarning("Settings: %s", qPrintable(written.error().message)); // The default value stays.
            }
        }
    }
    // One option controlled the three ways to find peers before the version 2.1.
    if (!settings.torrentDiscover && !object.contains(QStringLiteral("torrentPex"))) {
        settings.torrentPex = settings.torrentLsd = false;
    }
    if (object[QStringLiteral("serverLists")].isArray()) {
        settings.serverLists = parseLists(object[QStringLiteral("serverLists")].toArray());
    }
    settings.lastSync = QDateTime::fromString(object[QStringLiteral("lastSync")].toString(), Qt::ISODate);
    return settings;
}

Settings Settings::load(const QString& directory)
{
    const auto content = readFile(fileIn(directory));
    return fromJson(QJsonDocument::fromJson(content.value_or(QByteArray())).object());
}

Status Settings::save(const QString& directory) const
{
    return writeFile(fileIn(directory), QJsonDocument(toJson()).toJson());
}

QString Settings::finishedFolder() const
{
    return downloadFolder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : downloadFolder;
}

QString Settings::partialFolder() const
{
    return incompleteFolder.isEmpty() ? finishedFolder() + QStringLiteral("/Incomplete") : incompleteFolder;
}

NetworkOptions Settings::networkOptions() const
{
    NetworkOptions options;
    options.torForEverything = torForEverything;
    options.proxy = proxy;
    options.userAgent = userAgent;
    options.ipVersion = ipVersion.toInt();
    options.tls13Only = tls13Only;
    options.httpsOnly = httpsOnly;
    options.dns = dns;
    options.cache = cacheAnswers;
    options.timeoutPercent = timeoutPercent;
    options.maxBytes = qint64{maxAnswerMiB} * 1024 * 1024;
    return options;
}

} // namespace mse
