/// @file Services.h
/// Composition of the application (Facade pattern), shared by the interface and the command line.
#pragma once

#include "core/AgentMonitor.h"
#include "core/AgentProvider.h"
#include "core/Assistant.h"
#include "core/Capsule.h"
#include "core/Database.h"
#include "core/DomainInspector.h"
#include "core/Downloads.h"
#include "core/Files.h"
#include "core/Hyphanet.h"
#include "core/HyphanetNode.h"
#include "core/I2pService.h"
#include "core/LocalModels.h"
#include "core/SearchEngine.h"
#include "core/SecretStore.h"
#include "core/ServerMet.h"
#include "core/Settings.h"
#include "core/SourceWatcher.h"
#include "core/SourceRepository.h"
#include "core/TorService.h"
#include "core/TrafficMeter.h"

namespace mse {

/// Creates every service and connects them to the settings. The dependencies with an effect
/// outside of the program can be replaced, which the tests do.
class Services
{
public:
    struct Dependencies
    {
        std::unique_ptr<HttpClient> http;
        std::unique_ptr<SecretStore> secrets;
        std::unique_ptr<Ed2kBackend> ed2k;
        std::unique_ptr<TorBackend> tor;
        std::unique_ptr<LlmBackend> llm;
        std::unique_ptr<I2pBackend> i2p;
        CapsuleTransport capsules;
        std::unique_ptr<HyphanetBackend> hyphanet{};
    };

    /// Uses the real network, engines and password storage.
    explicit Services(const Paths& paths);
    Services(const Paths& paths, Dependencies dependencies);

    /// Copy of the settings. Thread-safe, because the workers read them.
    [[nodiscard]] Settings settings() const;
    /// Applies the settings, then saves them.
    [[nodiscard]] Status setSettings(const Settings& settings);

    /// Sources that take part in a search, according to the settings and the filters.
    [[nodiscard]] QList<Source> sourcesFor(const SearchQuery& query) const;
    /// The user accepted the network that this family needs.
    [[nodiscard]] bool isAllowed(SourceGroup group) const;
    /// Number of enabled sources of a family.
    [[nodiscard]] int enabledIn(SourceGroup group) const;
    /// Completes the query with the settings and starts the engine.
    void search(SearchQuery query);

    struct DownloadedCatalog
    {
        QString name;
        QString url;
        Result<QByteArray> content;
    };
    /// Downloads the catalogs. Slow, thread-safe.
    [[nodiscard]] QList<DownloadedCatalog> downloadCatalogs(std::stop_token stop = {});
    /// Stores them. Returns one line for each catalog. Must run in the main thread.
    [[nodiscard]] QStringList storeCatalogs(const QList<DownloadedCatalog>& catalogs);
    [[nodiscard]] bool isSyncDue() const;

    /// Asks the Tor Project whether the connection uses Tor. Returns the exit address.
    [[nodiscard]] Result<QString> checkTor(std::stop_token stop = {});

    /// Signs in with the stored account of a source, or sends it a search. Slow, thread-safe.
    [[nodiscard]] Status checkAccount(const Source& source, std::stop_token stop = {});
    /// Stores the account of a source. Empty credentials delete it.
    [[nodiscard]] Status setAccount(const Source& source, const Credentials& credentials);

    /// Verifies the connection and the key of an agent, without a paid request. Slow, thread-safe.
    [[nodiscard]] Result<AgentClient::Check> checkAgent(const Source& agent, std::stop_token stop = {});
    /// Agents that can write the criteria: those that follow instructions.
    [[nodiscard]] QList<Source> assistantAgents() const;
    /// Name of the model that the assistant uses. Empty when only the simple rules are available.
    [[nodiscard]] QString assistantModel() const;
    /// Search in plain words, with the chosen model. It is slow: use it in a worker thread.
    [[nodiscard]] Assistant assistant();
    [[nodiscard]] AgentMonitor& agentMonitor() { return m_monitor; }
    [[nodiscard]] SourceWatcher& watcher() { return m_watcher; }
    /// Sites of the sources, without repetition. The agents and eD2k have their own verification.
    [[nodiscard]] QList<WatchTarget> watchedSites(bool onlyEnabled, std::optional<SourceGroup> group = {}) const;
    [[nodiscard]] QList<WatchTarget> watchedServerLists(bool onlyEnabled) const;
    [[nodiscard]] bool isWatchDue() const;
    [[nodiscard]] LocalModels& models() { return m_models; }
    [[nodiscard]] const AgentLedger& agentUsage() const { return m_ledger; }

    [[nodiscard]] const Paths& paths() const { return m_paths; }
    [[nodiscard]] SourceRepository& sources() { return m_sources; }
    [[nodiscard]] SearchEngine& engine() { return m_engine; }
    [[nodiscard]] SecretStore& secrets() { return *m_secrets; }
    [[nodiscard]] HttpClient& http() { return m_http; }
    [[nodiscard]] Downloads& downloads() { return *m_downloads; }
    [[nodiscard]] TorService& tor() { return m_tor; }
    [[nodiscard]] I2pService& i2p() { return m_i2p; }
    /// Pages of Gemini and Gopher.
    [[nodiscard]] CapsuleClient& capsules() { return m_capsules; }
    [[nodiscard]] TrafficMeter& traffic() { return m_traffic; }
    /// Reads the counters of the engines. Slow, thread-safe.
    void readTraffic();
    [[nodiscard]] HyphanetNode& hyphanet() { return m_hyphanetNode; }
    /// The node of this program is used, and not one that the user installed.
    [[nodiscard]] bool usesHyphanetNode() const { return settings().hyphanetIntegrated && m_hyphanetNode.isAvailable(); }
    /// Waits for the connection of the node of Hyphanet, and gives its name. Slow, thread-safe.
    [[nodiscard]] Result<QString> checkHyphanet(std::stop_token stop = {});
    /// Applies the limits that depend on the hour.
    void applySchedule();
    /// Null when the file cannot be opened; the program works without it.
    [[nodiscard]] Database* database() { return m_database.get(); }
    void clearCache() { m_http.clear(); }
    /// Verifies a domain, without the regular DNS when everything goes through Tor. Thread-safe.
    [[nodiscard]] Result<DomainReport> inspectDomain(const QUrl& site);
    /// Interrupts the network operations before the end of the program, and saves the downloads.
    void close();

private:
    void apply();
    /// Agent chosen for the assistant, when it can be used.
    [[nodiscard]] std::optional<Source> assistantAgent() const;
    [[nodiscard]] std::unique_ptr<Downloads> createDownloads(std::unique_ptr<Ed2kBackend> backend);

    Paths m_paths;
    bool m_realEngines; ///< False in the tests, which must not touch the network.
    mutable QMutex m_mutex; ///< Protects m_settings.
    Settings m_settings;
    TrafficMeter m_traffic;
    TorService m_tor;
    I2pService m_i2p;
    HyphanetNode m_hyphanetNode;
    std::unique_ptr<HttpClient> m_network;
    std::unique_ptr<SecretStore> m_secrets;
    CachingHttpClient m_http;
    SiteSessions m_sessions;
    std::unique_ptr<Downloads> m_downloads;
    AgentLedger m_ledger;
    AgentAccess m_agents;
    CapsuleClient m_capsules;
    HyphanetClient m_hyphanet;
    bool m_reduced{false};
    LocalModels m_models;
    DefaultProviderFactory m_factory;
    SourceRepository m_sources;
    std::unique_ptr<Database> m_database;
    SearchEngine m_engine;
    AgentMonitor m_monitor;
    SourceWatcher m_watcher;
};

} // namespace mse
