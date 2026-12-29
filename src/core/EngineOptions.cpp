#include "core/EngineOptions.h"

#include <QRegularExpression>
#include <QUrl>

namespace mse {
namespace {

QString number(int value)
{
    return QString::number(value);
}

QString flag(bool value)
{
    return value ? QStringLiteral("1") : QStringLiteral("0");
}

QString word(bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

/// "fr, DE" becomes "{fr},{de}", the notation of Tor.
QString countries(const QString& text)
{
    static const QRegularExpression code(QStringLiteral("\\b[A-Za-z]{2}\\b"));
    QStringList list;
    for (auto it = code.globalMatch(text); it.hasNext();) {
        list.append(u'{' + it.next().captured().toLower() + u'}');
    }
    return list.join(u',');
}

/// Options that the program needs with its own value, for each engine. In lower case.
const QRegularExpression& reserved(SettingSection engine)
{
    static const QRegularExpression tor(QStringLiteral("^(datadirectory|socksport|controlport|controlsocket|cookieauth.*|hashedcontrol.*|disablenetwork|clientonly|log|runasdaemon|pidfile|user|orport|dirport|exitrelay|hiddenservice.*|geoip.*|__.*|%include)$"));
    static const QRegularExpression i2p(QStringLiteral("^(datadir|certsdir|conf|tun.*|pidfile|log.*|daemon|service|httpproxy\\.(enabled|address|port|keys)|(http|sam|bob|i2cp|i2pcontrol|socksproxy|upnp)\\..*|reseed\\.verify|help|version|floodfill)$"));
    static const QRegularExpression ed2k(QStringLiteral("^(tempdir|incomingdir|nick|port|udpport|connectto.*|autoconnect|osdirectory|(externalconnect|webserver|amuleapi|userevents|browser|mediametadata)/(?!ipfilter|usesecident).*|firstrunwizarddone|newversioncheck|videoplayer)$"));
    static const QRegularExpression torrent(QStringLiteral("^(user_agent|alert_mask|peer_fingerprint)$"));
    switch (engine) {
    case SettingSection::Tor: return tor;
    case SettingSection::I2p: return i2p;
    case SettingSection::Ed2k: return ed2k;
    default: return torrent;
    }
}

} // namespace

NativeOptions extraOptions(SettingSection engine, const QStringList& lines, QStringList* refused)
{
    static const QRegularExpression pattern(QStringLiteral("^([A-Za-z_][\\w./]*)\\s*[= ]\\s*([^\\x00-\\x1f]*)$"));
    NativeOptions options;
    for (const auto& line : lines) {
        if (line.trimmed().isEmpty() || line.trimmed().startsWith(u'#')) {
            continue;
        }
        const auto match = pattern.match(line.trimmed());
        if (match.hasMatch() && !reserved(engine).match(match.captured(1).toLower()).hasMatch()) {
            options.append({match.captured(1), match.captured(2).trimmed()});
        } else if (refused) {
            refused->append(line.trimmed());
        }
    }
    return options;
}

bool isReduced(const Settings& settings, const QDateTime& now)
{
    if (settings.reducedSpeed != QLatin1String("schedule")) {
        return settings.reducedSpeed == QLatin1String("always");
    }
    const bool weekend = now.date().dayOfWeek() >= 6;
    if ((settings.reducedDays == QLatin1String("weekdays") && weekend) || (settings.reducedDays == QLatin1String("weekend") && !weekend)) {
        return false;
    }
    const int hour = now.time().hour();
    const int from = settings.reducedFrom;
    const int to = settings.reducedTo;
    return from <= to ? hour >= from && hour < to : hour >= from || hour < to; // From 22 to 6 crosses midnight.
}

TorrentOptions torrentOptions(const Settings& s, const QDateTime& now)
{
    const bool reduced = isReduced(s, now);
    TorrentOptions options;
    options.allowed = !s.torForEverything;
    options.folder = s.finishedFolder();
    options.incomplete = s.partialFolder();
    options.port = s.torrentPort;
    options.maxDownload = reduced ? s.reducedDownload : s.torrentMaxDownload;
    options.maxUpload = reduced ? s.reducedUpload : s.torrentMaxUpload;
    options.parallel = s.parallelDownloads;
    options.seedPercent = s.torrentSeedPercent;
    options.seedMinutes = s.torrentSeedMinutes;
    options.dht = s.torrentDiscover;
    options.pex = s.torrentPex;
    options.lsd = s.torrentLsd;
    options.openPort = s.torrentOpenPort;
    options.encrypt = s.torrentEncrypt;
    options.startPaused = s.torrentPaused;
    options.sequential = s.torrentSequential;
    options.preallocate = s.torrentPreallocate;
    options.peersPerTorrent = s.torrentPeersEach;
    options.uploadsPerTorrent = s.torrentSlotsEach;
    options.trackers = s.torrentTrackers;
    options.ipFilter = s.ipFilterFile;
    const bool tcp = s.torrentTransport != QLatin1String("utp");
    const bool utp = s.torrentTransport != QLatin1String("tcp");
    options.native = {{QStringLiteral("connections_limit"), number(s.torrentConnections)},
                      {QStringLiteral("unchoke_slots_limit"), number(s.torrentSlots == 0 ? -1 : s.torrentSlots)},
                      {QStringLiteral("active_seeds"), number(s.torrentActiveSeeds)},
                      {QStringLiteral("active_limit"), number(s.torrentActiveSeeds + s.parallelDownloads)},
                      {QStringLiteral("dont_count_slow_torrents"), flag(s.torrentIgnoreSlow)},
                      {QStringLiteral("rate_limit_ip_overhead"), flag(s.torrentCountOverhead)},
                      {QStringLiteral("anonymous_mode"), flag(s.torrentAnonymous)},
                      {QStringLiteral("allow_multiple_connections_per_ip"), flag(s.torrentSameAddress)},
                      {QStringLiteral("announce_to_all_trackers"), flag(s.torrentAllTrackers)},
                      {QStringLiteral("aio_threads"), number(s.torrentDiskThreads)},
                      {QStringLiteral("enable_outgoing_tcp"), flag(tcp)},
                      {QStringLiteral("enable_incoming_tcp"), flag(tcp)},
                      {QStringLiteral("enable_outgoing_utp"), flag(utp)},
                      {QStringLiteral("enable_incoming_utp"), flag(utp)}};
    if (!s.torrentInterface.isEmpty()) {
        const QString port = u':' + number(s.torrentPort);
        options.native.append({QStringLiteral("outgoing_interfaces"), s.torrentInterface});
        options.native.append({QStringLiteral("listen_interfaces"), s.torrentInterface + port});
    }
    const QUrl proxy(s.proxy);
    if (s.torrentProxy && !proxy.host().isEmpty()) {
        const bool socks = proxy.scheme().startsWith(QLatin1String("socks"));
        const bool account = !proxy.userName().isEmpty();
        // Values of lt::settings_pack::proxy_type_t.
        options.native.append({QStringLiteral("proxy_type"), number(socks ? (account ? 3 : 2) : (account ? 5 : 4))});
        options.native.append({QStringLiteral("proxy_hostname"), proxy.host()});
        options.native.append({QStringLiteral("proxy_port"), number(proxy.port(socks ? 1080 : 8080))});
        options.native.append({QStringLiteral("proxy_username"), proxy.userName(QUrl::FullyDecoded)});
        options.native.append({QStringLiteral("proxy_password"), proxy.password(QUrl::FullyDecoded)});
        options.native.append({QStringLiteral("proxy_peer_connections"), flag(true)});
        options.native.append({QStringLiteral("proxy_tracker_connections"), flag(true)});
        options.native.append({QStringLiteral("proxy_hostnames"), flag(true)});
    }
    options.native += extraOptions(SettingSection::Torrent, s.torrentExtra);
    return options;
}

Ed2kOptions ed2kOptions(const Settings& s, const QDateTime& now)
{
    const bool reduced = isReduced(s, now);
    Ed2kOptions options;
    options.enabled = s.ed2kEnabled;
    options.allowed = !s.torForEverything;
    options.servers = s.ed2kServers;
    options.kad = s.ed2kKad;
    // The engine offers this folder to the others: the rest of the downloads stays private.
    options.folder = s.finishedFolder() + QStringLiteral("/eMule");
    options.incomplete = s.partialFolder() + QStringLiteral("/eMule");
    options.nick = s.ed2kNick;
    options.port = s.ed2kPort;
    options.udpPort = s.ed2kUdpPort;
    options.maxDownload = reduced ? s.reducedDownload : s.ed2kMaxDownload;
    options.maxUpload = reduced ? s.reducedUpload : s.ed2kMaxUpload;
    options.ipFilter = s.ipFilterFile;
    const auto add = [&options](const char* name, const QString& value) { options.native.append({QLatin1String(name), value}); };
    add("MaxConnections", number(s.ed2kConnections));
    add("MaxConnectionsPerFiveSeconds", number(s.ed2kConnectionRate));
    add("MaxSourcesPerFile", number(s.ed2kSources));
    add("SlotAllocation", number(s.ed2kSlot));
    add("QueueSizePref", number(s.ed2kQueue / 100)); // In hundreds.
    add("Reconnect", flag(s.ed2kReconnect));
    add("SafeServerConnect", flag(s.ed2kSafeConnect));
    add("SmartIdCheck", flag(s.ed2kSmartId));
    add("Scoresystem", flag(s.ed2kServerPriorities));
    add("RemoveDeadServer", flag(s.ed2kDeadServers > 0));
    add("DeadServerRetry", number(std::max(1, s.ed2kDeadServers)));
    add("ServerKeepAliveTimeout", number(s.ed2kKeepAlive));
    add("AddServerListFromServer", flag(s.ed2kServersFromServer));
    add("AddServerListFromClient", flag(s.ed2kServersFromClients));
    add("AddNewFilesPaused", flag(s.ed2kPaused));
    add("StartNextFile", flag(s.ed2kStartNext));
    add("PreviewPrio", flag(s.ed2kPreview));
    add("DAPPref", flag(s.ed2kAutoDownload));
    add("UAPPref", flag(s.ed2kAutoUpload));
    add("DropSlowSources", flag(s.ed2kDropSlow));
    add("Endgame", flag(s.ed2kEndgame));
    add("ICH", flag(s.ed2kRepair));
    add("AICHTrust", flag(s.ed2kTrustHashes));
    add("AllocateFullFile", flag(s.ed2kAllocate));
    add("CheckDiskspace", flag(s.ed2kMinDisk > 0));
    add("MinFreeDiskSpace", number(s.ed2kMinDisk));
    add("FileBufferSizePref", number(s.ed2kBuffer));
    add("SeeShare", s.ed2kSharesVisible == QLatin1String("everybody") ? QStringLiteral("0") : s.ed2kSharesVisible == QLatin1String("friends") ? QStringLiteral("1") : QStringLiteral("2"));
    add("FilterLanIPs", flag(s.ed2kFilterLan));
    add("ParanoidFiltering", flag(s.ed2kParanoid));
    add("FilterLevel", number(s.ed2kFilterLevel));
    if (!s.ed2kAddress.isEmpty()) {
        add("Address", s.ed2kAddress);
    }
    const bool encrypted = s.ed2kObfuscation != QLatin1String("off");
    add("Obfuscation/IsClientCryptLayerSupported", flag(encrypted));
    add("Obfuscation/IsCryptLayerRequested", flag(encrypted));
    add("Obfuscation/IsClientCryptLayerRequired", flag(s.ed2kObfuscation == QLatin1String("required")));
    add("ExternalConnect/UseSecIdent", flag(s.ed2kIdentity));
    add("ExternalConnect/IpFilterClients", flag(!s.ipFilterFile.isEmpty()));
    add("ExternalConnect/IpFilterServers", flag(!s.ipFilterFile.isEmpty()));
    if (const QUrl proxy(s.proxy); s.ed2kProxy && !proxy.host().isEmpty()) {
        const bool socks = proxy.scheme().startsWith(QLatin1String("socks"));
        add("Proxy/ProxyEnableProxy", flag(true));
        add("Proxy/ProxyType", socks ? QStringLiteral("0") : QStringLiteral("2"));
        add("Proxy/ProxyName", proxy.host());
        add("Proxy/ProxyPort", number(proxy.port(socks ? 1080 : 8080)));
        add("Proxy/ProxyEnablePassword", flag(!proxy.userName().isEmpty()));
        add("Proxy/ProxyUser", proxy.userName(QUrl::FullyDecoded));
        add("Proxy/ProxyPassword", proxy.password(QUrl::FullyDecoded));
    }
    options.native += extraOptions(SettingSection::Ed2k, s.ed2kExtra);
    return options;
}

QStringList torOptions(const Settings& s)
{
    QStringList lines;
    const auto add = [&lines](const char* name, const QString& value) {
        if (!value.isEmpty()) {
            lines.append(QLatin1String(name) + u' ' + value);
        }
    };
    static const QRegularExpression bridge(QStringLiteral("^[\\x21-\\x7e][\\x20-\\x7e]*$"));
    QStringList bridges;
    for (QString line : s.torBridges) {
        if (line.startsWith(QLatin1String("Bridge "), Qt::CaseInsensitive)) {
            line = line.mid(7).trimmed();
        }
        if (bridge.match(line).hasMatch()) {
            bridges.append(line);
        }
    }
    if (!bridges.isEmpty()) {
        add("UseBridges", flag(true));
        for (const auto& line : bridges) {
            add("Bridge", line);
        }
        if (!s.torTransport.isEmpty()) {
            add("ClientTransportPlugin", QStringLiteral("obfs2,obfs3,obfs4,scramblesuit,meek_lite,webtunnel,snowflake exec ") + s.torTransport);
        }
    }
    add("EntryNodes", bridges.isEmpty() ? countries(s.torEntry) : QString()); // Tor refuses both.
    add("ExitNodes", countries(s.torExit));
    add("ExcludeNodes", countries(s.torExclude));
    add("StrictNodes", flag(s.torStrict));
    add("FascistFirewall", flag(s.torWebPorts));
    add("ClientUseIPv6", flag(s.torIpv6));
    add("MaxCircuitDirtiness", number(s.torCircuitMinutes * 60));
    add("ConnectionPadding", s.torPadding == QLatin1String("auto") ? QStringLiteral("auto") : flag(s.torPadding == QLatin1String("always")));
    if (s.torMaxSpeed > 0) { // Tor refuses less than 75 KiB per second.
        const QString speed = number(std::max(75, s.torMaxSpeed)) + QStringLiteral(" KBytes");
        add("BandwidthRate", speed);
        add("BandwidthBurst", speed);
    }
    if (const QUrl proxy(s.proxy); s.torProxy && !proxy.host().isEmpty()) {
        const bool socks = proxy.scheme().startsWith(QLatin1String("socks"));
        add(socks ? "Socks5Proxy" : "HTTPSProxy", proxy.host() + u':' + number(proxy.port(socks ? 1080 : 8080)));
        if (!proxy.userName().isEmpty()) {
            const QString user = proxy.userName(QUrl::FullyDecoded).simplified();
            const QString password = proxy.password(QUrl::FullyDecoded).simplified();
            add(socks ? "Socks5ProxyUsername" : "HTTPSProxyAuthenticator", socks ? user : user + u':' + password);
            add("Socks5ProxyPassword", socks ? password : QString());
        }
    }
    for (const auto& [name, value] : extraOptions(SettingSection::Tor, s.torExtra)) {
        lines.append(name + u' ' + value);
    }
    return lines;
}

QStringList hyphanetOptions(const Settings& s)
{
    return {QStringLiteral("node.outputBandwidthLimit=%1K").arg(s.hyphanetUpload), QStringLiteral("node.storeType=salt-hash"),
            QStringLiteral("node.storeSize=%1M").arg(s.hyphanetStoreMiB)};
}

QStringList i2pOptions(const Settings& s)
{
    QStringList lines;
    QSet<QString> replaced;
    const auto extra = extraOptions(SettingSection::I2p, s.i2pExtra);
    for (const auto& [name, value] : extra) {
        replaced.insert(name.toLower());
    }
    // i2pd refuses an option that is given twice.
    const auto add = [&](const char* name, const QString& value) {
        if (!value.isEmpty() && !replaced.contains(QLatin1String(name))) {
            lines.append(QLatin1String(name) + u'=' + value);
        }
    };
    add("notransit", word(!s.i2pTransit));
    add("bandwidth", number(s.i2pBandwidth));
    add("share", number(s.i2pShare));
    add("port", s.i2pPort > 0 ? number(s.i2pPort) : QString());
    add("ipv6", word(s.i2pIpv6));
    add("ntcp2.enabled", word(s.i2pTransport != QLatin1String("ssu2")));
    add("ssu2.enabled", word(s.i2pTransport != QLatin1String("ntcp2")));
    add("trust.hidden", word(s.i2pHidden));
    for (const char* direction : {"inbound", "outbound"}) {
        add(qPrintable(QStringLiteral("httpproxy.%1.length").arg(QLatin1String(direction))), number(s.i2pTunnelLength));
        add(qPrintable(QStringLiteral("httpproxy.%1.quantity").arg(QLatin1String(direction))), number(s.i2pTunnels));
    }
    add("addressbook.subscriptions", s.i2pSubscriptions.join(u','));
    if (const QUrl proxy(s.proxy); s.i2pProxy && !proxy.host().isEmpty()) {
        const bool socks = proxy.scheme().startsWith(QLatin1String("socks"));
        const QString address = (socks ? QStringLiteral("socks://") : QStringLiteral("http://")) + proxy.authority();
        add("reseed.proxy", address);
        add("ntcp2.proxy", address);
        add("ssu2.proxy", socks ? address : QString());
    }
    for (const auto& [name, value] : extra) {
        lines.append(name + u'=' + value);
    }
    return lines;
}

} // namespace mse
