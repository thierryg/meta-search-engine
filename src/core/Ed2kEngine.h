/// @file Ed2kEngine.h
/// Client of the eD2k and Kad networks, built on the core of aMule.
#pragma once

#include "core/DownloadEngine.h"
#include "core/Http.h"
#include "core/ServerMet.h"
#include "core/Types.h"

#include <QMutex>

#include <memory>

namespace mse {

struct Ed2kOptions
{
    bool enabled{false}; ///< The user accepted the connection to these networks.
    bool allowed{true};  ///< False when everything must go through Tor, which cannot carry this traffic.
    bool servers{true};  ///< Uses the eD2k servers.
    bool kad{true};      ///< Uses the Kad network, which has no server.
    QString folder;      ///< Finished downloads. The engine shares this folder with the others.
    QString incomplete;  ///< Downloads in progress.
    QString nick;
    int port{4662};
    int udpPort{4672};
    int maxDownload{0}; ///< KiB per second; 0 for no limit.
    int maxUpload{0};   ///< KiB per second; 0 for no limit.
    QString ipFilter;   ///< File of the refused addresses.
    /// Options of the file amule.conf: "Name", or "Section/Name" outside of the main one.
    QList<QPair<QString, QString>> native;
};

struct Ed2kStatus
{
    bool running{false}; ///< The engine is loaded. It can still be disconnected.
    bool connected{false};
    bool connecting{false};
    bool lowId{false}; ///< The others cannot open a connection to this computer.
    bool kadRunning{false};
    bool kadConnected{false};
    bool kadFirewalled{false};
    int servers{0};
    int kadUsers{0};
    qint64 downloadSpeed{0};
    qint64 uploadSpeed{0};
    QString server;
    quint64 received{0}; ///< Bytes of the files since the start.
    quint64 sent{0};
};

/// Access to the engine itself (Adapter pattern), replaced by a mock in the tests.
class Ed2kBackend
{
public:
    Ed2kBackend() = default;
    Ed2kBackend(const Ed2kBackend&) = delete;
    Ed2kBackend& operator=(const Ed2kBackend&) = delete;
    virtual ~Ed2kBackend() = default;

    /// Can only succeed once in a process.
    [[nodiscard]] virtual Status start(const QString& directory) = 0;
    virtual void stop() = 0;
    [[nodiscard]] virtual Ed2kStatus status() = 0;
    virtual void setNetworks(bool servers, bool kad) = 0;
    virtual void setLimits(int download, int upload) = 0;
    /// Returns true when the server was not known.
    [[nodiscard]] virtual bool addServer(const Ed2kServer& server) = 0;
    [[nodiscard]] virtual Result<quint32> search(const SearchQuery& query) = 0;
    struct Answer
    {
        bool running{false};
        QList<SearchResult> results;
    };
    [[nodiscard]] virtual Answer results(quint32 id) = 0;
    virtual void more(quint32 id) = 0;
    virtual void closeSearch(quint32 id) = 0;
    [[nodiscard]] virtual QList<Transfer> transfers() = 0;
    [[nodiscard]] virtual bool addLink(const QString& link) = 0;
    /// The hashes have 32 hexadecimal digits. Return false for an unknown one.
    [[nodiscard]] virtual bool pause(const QString& hash) = 0;
    [[nodiscard]] virtual bool resume(const QString& hash) = 0;
    [[nodiscard]] virtual bool remove(const QString& hash) = 0;
};

/// Backend of the integrated engine. Null when the program was compiled without it.
[[nodiscard]] std::unique_ptr<Ed2kBackend> createEd2kBackend();

/// Searches and downloads. The engine only starts when it is needed and accepted by the user:
/// these networks show the address of the computer to the others.
class Ed2kEngine final : public DownloadEngine
{
public:
    using OptionsProvider = std::function<Ed2kOptions()>;
    /// Downloads the lists of servers, when the engine knows none.
    using ServerProvider = std::function<QList<Ed2kServer>(std::stop_token)>;

    /// `directory` contains the state of the engine.
    Ed2kEngine(std::unique_ptr<Ed2kBackend> backend, HttpClient& http, OptionsProvider options, ServerProvider servers, QString directory);
    ~Ed2kEngine() override;

    [[nodiscard]] Status resumeSession() override;
    [[nodiscard]] Status add(const QUrl& link, const QString& name) override;
    [[nodiscard]] QList<Transfer> transfers() override;
    [[nodiscard]] Status pause(const QString& id) override;
    [[nodiscard]] Status resume(const QString& id) override;
    [[nodiscard]] Status remove(const QString& id) override;
    void close() override;

    /// Starts the engine and opens the networks. Slow.
    [[nodiscard]] Status connect(std::stop_token stop = {});
    /// Leaves the networks. The engine keeps its downloads.
    void disconnect();
    /// Applies the options to a running engine. The folders and the ports are read at the start.
    /// Changes the speeds without the other options. Bytes per second; 0 for no limit.
    void setSpeeds(qint64 download, qint64 upload);
    void applyOptions();
    [[nodiscard]] Ed2kStatus status();
    /// Waits for the end of the search, or for the limit of time.
    [[nodiscard]] Result<QList<SearchResult>> search(const SearchQuery& query, std::chrono::seconds timeout, std::stop_token stop);
    /// Returns the number of new servers.
    [[nodiscard]] Result<int> addServers(const QList<Ed2kServer>& servers);
    /// True after the first start: aMule cannot be unloaded, see main().
    [[nodiscard]] bool wasStarted() const { return m_started; }

    /// Pause between two reads. The tests set it to zero.
    void setPollInterval(std::chrono::milliseconds interval) { m_interval = interval; }

private:
    [[nodiscard]] Status start(const std::stop_token& stop);
    /// Downloads the first contacts of Kad when the engine has none. Returns true when they are new.
    [[nodiscard]] bool fetchContacts(const std::stop_token& stop) const;
    [[nodiscard]] Status writeConfiguration(const Ed2kOptions& options) const;
    [[nodiscard]] Status onTransfer(const QString& id, bool (Ed2kBackend::*action)(const QString&));

    std::unique_ptr<Ed2kBackend> m_backend;
    HttpClient& m_http;
    OptionsProvider m_options;
    ServerProvider m_servers;
    QString m_directory;
    std::chrono::milliseconds m_interval{500};
    QMutex m_startMutex;
    QMutex m_searchMutex; ///< The engine runs one search on the servers at a time.
    std::atomic<bool> m_started{false};
    std::atomic<bool> m_closed{false};
    QString m_incoming; ///< Folder used since the start.
};

} // namespace mse
