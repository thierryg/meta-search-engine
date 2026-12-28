/// @file SourceWatcher.h
/// Availability of the sources and of the lists of eD2k servers.
#pragma once

#include "core/Http.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QThreadPool>

namespace mse {

/// Address to verify. The sources of one site share one target.
struct WatchTarget
{
    QString id;   ///< Host of the site, or address of the list.
    QString name;
    QUrl url;
    bool serverList{false}; ///< The content must be a list of eD2k servers.
    bool reviewed{false};   ///< The catalog gives the date of a human verification.
};

enum class WatchState {
    Unknown,
    Active,
    Moved,      ///< Redirects to another domain. It is reported, never followed for a search.
    Insecure,   ///< The certificate is wrong or expired.
    Unavailable ///< No answer, server error, or a list without any server.
};

/// Trust in the fact that this address is the right one, not in the content of the site.
enum class WatchConfidence { Low, Medium, High };

[[nodiscard]] QString watchStateId(WatchState state);
[[nodiscard]] QString watchConfidenceId(WatchConfidence confidence);

/// Last verification of a target, with its history.
struct WatchRecord
{
    WatchState state{WatchState::Unknown};
    WatchConfidence confidence{WatchConfidence::Low};
    QDateTime checked;
    int httpStatus{0};
    int servers{0};
    qint64 milliseconds{0};
    QDateTime certificateEnd;
    QString redirect; ///< Final host, when it is another one.
    QString detail;   ///< Reason of a failure.
    int checks{0};
    int successes{0};
    QList<QPair<QDateTime, WatchState>> changes; ///< The oldest first.

    /// Part of the verifications that succeeded, in percent.
    [[nodiscard]] int availability() const { return checks > 0 ? successes * 100 / checks : 0; }
    [[nodiscard]] QJsonObject toJson() const;
    [[nodiscard]] static WatchRecord fromJson(const QJsonObject& object);
};

/// Verifies the known addresses in other threads, and remembers the outcomes in a file. It only
/// follows addresses that a catalog or the user gave: it never searches for new ones.
/// Used from the main thread.
class SourceWatcher final : public QObject
{
    Q_OBJECT

public:
    SourceWatcher(HttpClient& http, QString file, QObject* parent = nullptr);
    ~SourceWatcher() override;

    /// One verification, without memory: DNS, TLS, HTTP and content. Slow.
    [[nodiscard]] static WatchRecord probe(HttpClient& http, const WatchTarget& target, const std::stop_token& stop = {});

    void check(const QList<WatchTarget>& targets);
    [[nodiscard]] bool isRunning() const { return m_waiting > 0; }
    [[nodiscard]] int remaining() const { return m_waiting; }
    [[nodiscard]] WatchRecord record(const QString& id) const { return m_records.value(id); }
    [[nodiscard]] QDateTime lastCheck() const { return m_lastCheck; }
    /// Interrupts the verifications and waits for their end.
    void close();

    /// Report in the format "json", "csv" or "yaml".
    [[nodiscard]] QByteArray report(const QList<WatchTarget>& targets, const QString& format) const;

signals:
    void changed();
    void finished();

private:
    void store(const WatchTarget& target, WatchRecord record);
    void save() const;

    HttpClient& m_http;
    QString m_file;
    QHash<QString, WatchRecord> m_records;
    QDateTime m_lastCheck;
    std::stop_source m_stop;
    QThreadPool m_pool;
    int m_waiting{0};
};

} // namespace mse
