/// @file SearchEngine.h
/// Orchestration of a federated search.
#pragma once

#include "core/Provider.h"
#include "core/ResultAggregator.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QThreadPool>

#include <optional>

namespace mse {

/// Limits of the engine, taken from the settings.
struct EngineOptions
{
    int parallelSearches{8};
    int pauseAfterFailures{3};
    std::chrono::seconds pause{300};
};

/// Outcome of one source.
struct SourceOutcome
{
    QString sourceId;
    QString name;
    int results{0};
    qint64 milliseconds{0};
    std::optional<Error> error;
};

/// Queries the sources in parallel and publishes the merged results as they arrive
/// (Observer pattern, with the signals of Qt). A source that fails repeatedly is paused
/// (Circuit Breaker pattern). Used from one thread; only the providers run in others.
class SearchEngine final : public QObject
{
    Q_OBJECT

public:
    SearchEngine(ProviderFactory& factory, SecretStore& secrets, QObject* parent = nullptr);
    ~SearchEngine() override;

    void setOptions(const EngineOptions& options);
    /// Starts a search and cancels the previous one. `sources` is used as given.
    void start(const SearchQuery& query, const RankingOptions& ranking, const QList<Source>& sources);
    void cancel();
    /// Cancels the search and forgets its results.
    void clear();

    [[nodiscard]] bool isRunning() const { return m_pending > 0; }
    [[nodiscard]] QList<SearchResult> results() const;
    [[nodiscard]] const QList<SourceOutcome>& outcomes() const { return m_outcomes; }
    [[nodiscard]] int total() const { return m_total; }
    /// True while a source is paused after its failures.
    [[nodiscard]] bool isPaused(const QString& sourceId) const;

signals:
    void sourceFinished(const mse::SourceOutcome& outcome);
    /// Emitted when a source added results: read them with results().
    void resultsChanged();
    void finished();

private:
    struct Breaker
    {
        int failures{0};
        std::chrono::steady_clock::time_point pausedUntil;
    };

    void collect(quint64 generation, const Source& source, const Result<QList<SearchResult>>& results, qint64 elapsed);
    void complete(const SourceOutcome& outcome);

    ProviderFactory& m_factory;
    SecretStore& m_secrets;
    EngineOptions m_options;
    QThreadPool m_pool;
    std::stop_source m_stop;
    std::optional<ResultAggregator> m_aggregator;
    QList<SourceOutcome> m_outcomes;
    QHash<QString, Breaker> m_breakers;
    quint64 m_generation{0};
    int m_pending{0};
    int m_total{0};
};

} // namespace mse
