/// @file Settings.h
/// Preferences of the user, and their description.
#pragma once

#include "core/Http.h"
#include "core/Result.h"
#include "core/Types.h"

#include <QJsonObject>
#include <QStringList>

#include <variant>

namespace mse {

/// Address from which a list of eD2k servers can be downloaded.
struct ServerListSource
{
    QString name;
    QString url;
    bool enabled{true};
    QString note;

    bool operator==(const ServerListSource&) const = default;
};

/// Default addresses, compiled into the program.
[[nodiscard]] QList<ServerListSource> defaultServerLists();

/// Every preference. Passwords are not here: see SecretStore.
struct Settings
{
    // General
    QString language{QStringLiteral("en")};
    QString startPage{QStringLiteral("search")};
    bool restoreWindow{true};
    bool rememberFilters{true};
    bool checkAtStart{true};
    bool showCheck{true};
    // Appearance
    QString theme{QStringLiteral("system")};
    int textSize{100};
    bool compactRows{false};
    bool showSummaries{true};
    // Search
    int resultsPerSource{40};
    int parallelSearches{8};
    QString sortBy{QStringLiteral("relevance")};
    bool mergeDuplicates{true};
    bool boostTitles{true};
    bool strictFilters{false};
    bool showLinks{true};
    int minSeeders{0};
    QStringList excludedWords;
    QString safeSearch{QStringLiteral("moderate")};
    // Sources
    QStringList catalogUrls;
    int syncDays{7};
    bool syncServers{false};
    int watchDays{7}; ///< Verification of the addresses. 0 disables it.
    int pauseAfterFailures{3};
    int pauseMinutes{5};
    // Network
    int timeoutPercent{100};
    int maxAnswerMiB{16};
    QString proxy;
    QString userAgent;
    QString ipVersion{QStringLiteral("any")};
    bool tls13Only{false};
    bool httpsOnly{false};
    QString dns{QStringLiteral("auto")};
    bool cacheAnswers{true};
    // Privacy
    bool keepHistory{true};
    int historyDays{90};
    bool clearHistoryOnExit{false};
    bool keepTorrents{true};
    bool confirmUnverified{true};
    bool confirmUnencrypted{true};
    bool hideUnverified{false};
    // Tor
    bool torEnabled{false};
    bool torForEverything{false};
    QStringList torBridges;
    QString torTransport; ///< Program of the pluggable transports.
    bool torWebPorts{false};
    bool torIpv6{true};
    bool torProxy{false};
    QString torEntry; ///< Countries, such as "fr, de".
    QString torExit;
    QString torExclude;
    bool torStrict{false};
    int torCircuitMinutes{10};
    QString torPadding{QStringLiteral("auto")};
    int torMaxSpeed{0};
    QStringList torExtra;
    // I2P
    bool i2pEnabled{false};
    int i2pPort{0};
    QString i2pTransport{QStringLiteral("all")};
    bool i2pIpv6{false};
    bool i2pProxy{false};
    bool i2pTransit{false};
    int i2pBandwidth{1024};
    int i2pShare{50};
    bool i2pHidden{false};
    int i2pTunnelLength{3};
    int i2pTunnels{5};
    QStringList i2pSubscriptions{QStringLiteral("http://reg.i2p/hosts.txt")};
    QStringList i2pExtra;
    // Hyphanet
    bool hyphanetEnabled{false};
    bool hyphanetIntegrated{true}; ///< Uses the node of this program instead of `hyphanetUrl`.
    int hyphanetUpload{64};
    int hyphanetStoreMiB{512};
    QString hyphanetUrl{QStringLiteral("http://127.0.0.1:8888")};
    int hyphanetMinutes{3};
    int hyphanetMaxMiB{4};
    // Assistant
    bool assistantStart{false}; ///< The search page starts with the search in plain words.
    bool assistantRank{true};
    QString assistantModel; ///< Empty for the best installed one, "local:ID", or the identifier of an agent.
    int llmThreads{0};
    int llmUnloadMinutes{10};
    // AI agents
    bool agentsEnabled{false}; ///< Agreement of the user: they receive the searches.
    int agentMonthlyLimit{200};
    // Downloads
    QString downloadFolder;   ///< Finished downloads.
    QString incompleteFolder; ///< Downloads in progress. Empty for a folder inside the previous one.
    int parallelDownloads{3};
    int fileMaxDownload{0}; ///< KiB per second, for each file.
    bool confirmPeers{true}; ///< Warns before the first connection to a peer-to-peer network.
    QString ipFilterFile;
    QString mediaProgram;    ///< Path of generic-video-downloader. Empty to look for it.
    QString mediaContent{QStringLiteral("auto")}; ///< auto, audio or video.
    QString mediaAudioFormat{QStringLiteral("mp3")};
    QString mediaVideoFormat{QStringLiteral("mp4")};
    QString mediaQuality{QStringLiteral("best")}; ///< Highest number of lines.
    bool smoothDownload{false};
    int smoothDownloadSpeed{0}; ///< KiB per second; 0 to follow the average.
    bool smoothUpload{false};
    int smoothUploadSpeed{0};
    int smoothReaction{5};
    QString reducedSpeed{QStringLiteral("never")}; ///< never, always or schedule.
    int reducedDownload{500};
    int reducedUpload{50};
    int reducedFrom{8};
    int reducedTo{20};
    QString reducedDays{QStringLiteral("all")}; ///< all, weekdays or weekend.
    QString fileManager;     ///< Program name. Empty for the default one of the desktop.
    // BitTorrent
    int torrentPort{0};
    bool torrentOpenPort{true};
    bool torrentDiscover{true};
    bool torrentEncrypt{true};
    int torrentMaxDownload{0};
    int torrentMaxUpload{0};
    int torrentSeedPercent{100};
    bool torrentPaused{false};
    bool torrentPex{true};
    bool torrentLsd{true};
    QString torrentTransport{QStringLiteral("all")};
    QString torrentInterface;
    int torrentConnections{500};
    int torrentPeersEach{100};
    int torrentSlots{20};
    int torrentSlotsEach{4};
    bool torrentProxy{false};
    bool torrentSameAddress{false};
    bool torrentAnonymous{false};
    bool torrentCountOverhead{true};
    int torrentActiveSeeds{10};
    bool torrentIgnoreSlow{true};
    int torrentSeedMinutes{0};
    bool torrentSequential{false};
    bool torrentPreallocate{false};
    bool torrentAllTrackers{false};
    QStringList torrentTrackers;
    int torrentDiskThreads{10};
    QStringList torrentExtra;
    // eD2k and Kad
    bool ed2kEnabled{false}; ///< Set by the button that connects to these networks.
    bool ed2kServers{true};
    bool ed2kKad{true};
    QString ed2kNetwork{QStringLiteral("all")};
    int ed2kPort{4662};
    int ed2kUdpPort{4672};
    int ed2kMaxDownload{0};
    int ed2kMaxUpload{0};
    QString ed2kNick;
    QString ed2kAddress;
    int ed2kConnections{500};
    int ed2kConnectionRate{50};
    bool ed2kProxy{false};
    bool ed2kReconnect{true};
    bool ed2kSafeConnect{false};
    bool ed2kSmartId{true};
    bool ed2kServerPriorities{true};
    int ed2kDeadServers{3};
    int ed2kKeepAlive{0};
    bool ed2kServersFromServer{false};
    bool ed2kServersFromClients{false};
    int ed2kSources{300};
    int ed2kSlot{10};
    int ed2kQueue{5000};
    bool ed2kPaused{false};
    bool ed2kStartNext{false};
    bool ed2kPreview{false};
    bool ed2kAutoDownload{true};
    bool ed2kAutoUpload{true};
    bool ed2kDropSlow{false};
    bool ed2kEndgame{true};
    bool ed2kRepair{true};
    bool ed2kTrustHashes{false};
    bool ed2kAllocate{false};
    int ed2kMinDisk{500};
    int ed2kBuffer{16};
    QString ed2kObfuscation{QStringLiteral("preferred")};
    bool ed2kIdentity{true};
    QString ed2kSharesVisible{QStringLiteral("nobody")};
    bool ed2kFilterLan{true};
    bool ed2kParanoid{true};
    int ed2kFilterLevel{127};
    QStringList ed2kExtra;

    // Not in the table of the descriptions, because they have their own interface.
    QList<ServerListSource> serverLists;
    QDateTime lastSync;

    /// Values of a new installation.
    [[nodiscard]] static Settings defaults();
    [[nodiscard]] QJsonObject toJson() const;
    /// Missing or invalid members keep their default value.
    [[nodiscard]] static Settings fromJson(const QJsonObject& object);
    [[nodiscard]] static Settings load(const QString& directory);
    [[nodiscard]] Status save(const QString& directory) const;

    [[nodiscard]] NetworkOptions networkOptions() const;
    /// Folders of the downloads, with the default values.
    [[nodiscard]] QString finishedFolder() const;
    [[nodiscard]] QString partialFolder() const;
};

/// Section of the settings page.
enum class SettingSection { General, Appearance, Search, Sources, Network, Privacy, Downloads, Torrent, Ed2k, Tor, I2p, Hyphanet, Assistant, Agents, Accounts };

/// Editor of a text preference.
enum class SettingEditor { Text, Folder, File, FileManager, Model };

/// Description of one preference. The JSON file, the validation, the settings page and the
/// command line are all derived from this table, so they cannot disagree.
struct SettingDescriptor
{
    using Member = std::variant<bool Settings::*, int Settings::*, QString Settings::*, QStringList Settings::*>;

    const char* key;
    SettingSection section;
    Member member;
    const char* label; ///< Source text of the translations, in the context "Settings".
    const char* help;
    int minimum{0};
    int maximum{0};
    const char* unit{""};
    QList<QPair<QString, const char*>> choices{}; ///< Allowed values and their labels.
    SettingEditor editor{SettingEditor::Text};
};

[[nodiscard]] const QList<SettingDescriptor>& settingDescriptors();
/// Title displayed before a setting, in the long sections. Null for most of them.
[[nodiscard]] const char* settingHeading(const SettingDescriptor& descriptor);
[[nodiscard]] const SettingDescriptor* findSetting(const QString& key);
[[nodiscard]] QJsonValue readSetting(const Settings& settings, const SettingDescriptor& descriptor);
/// Validates the value and stores it.
[[nodiscard]] Status writeSetting(Settings& settings, const SettingDescriptor& descriptor, const QJsonValue& value);

} // namespace mse
