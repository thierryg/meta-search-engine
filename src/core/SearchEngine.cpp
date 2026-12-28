#include "core/SearchEngine.h"

namespace mse {

SearchEngine::SearchEngine(ProviderFactory& factory, SecretStore& secrets, QObject* parent)
    : QObject(parent), m_factory(factory), m_secrets(secrets)
{
    setOptions({});
}

SearchEngine::~SearchEngine()
{
    cancel();
    m_pool.waitForDone(); // The workers use the members of this object.
}

void SearchEngine::setOptions(const EngineOptions& options)
{
    m_options = options;
    m_pool.setMaxThreadCount(options.parallelSearches);
}

void SearchEngine::cancel()
{
    m_stop.request_stop();
    ++m_generation; // The late answers are ignored.
    m_pool.clear();
    if (std::exchange(m_pending, 0) > 0) {
        emit finished();
    }
}

void SearchEngine::clear()
{
    cancel();
    m_aggregator.reset();
    m_outcomes.clear();
    m_total = 0;
}

bool SearchEngine::isPaused(const QString& sourceId) const
{
    return m_breakers.value(sourceId).pausedUntil > std::chrono::steady_clock::now();
}

QList<SearchResult> SearchEngine::results() const
{
    return m_aggregator ? m_aggregator->ranked() : QList<SearchResult>();
}

void SearchEngine::start(const SearchQuery& query, const RankingOptions& ranking, const QList<Source>& sources)
{
    cancel();
    m_stop = std::stop_source();
    m_aggregator.emplace(query, ranking);
    m_outcomes.clear();
    m_total = int(sources.size());
    m_pending = m_total;
    emit resultsChanged();
    const quint64 generation = m_generation;
    // Queued, so that a caller always receives finished() after this method returned.
    if (sources.isEmpty()) {
        QMetaObject::invokeMethod(this, &SearchEngine::finished, Qt::QueuedConnection);
        return;
    }
    for (const auto& source : sources) {
        if (isPaused(source.id)) {
            QMetaObject::invokeMethod(this, [this, generation, source] {
                collect(generation, source, fail(ErrorCode::Unavailable,
                        QStringLiteral("%1 is paused after repeated failures").arg(source.name)), 0);
            }, Qt::QueuedConnection);
            continue;
        }
        m_pool.start([this, generation, source, query, stop = m_stop.get_token()] {
            QElapsedTimer timer;
            timer.start();
            auto results = [&]() -> Result<QList<SearchResult>> {
                SearchContext context{source, query, {}, stop};
                if (!source.auth.isEmpty()) {
                    auto credentials = m_secrets.read(SecretStore::keyFor(source));
                    if (!credentials) {
                        return std::unexpected(credentials.error());
                    }
                    context.credentials = std::move(*credentials);
                }
                const auto provider = m_factory.create(source.kind);
                return provider ? provider->search(context)
                                : fail(ErrorCode::Unavailable, QStringLiteral("Unsupported source"));
            }();
            QMetaObject::invokeMethod(this, [this, generation, source, results = std::move(results),
                                             elapsed = timer.elapsed()] {
                collect(generation, source, results, elapsed);
            }, Qt::QueuedConnection);
        });
    }
}

void SearchEngine::collect(quint64 generation, const Source& source, const Result<QList<SearchResult>>& results,
                           qint64 elapsed)
{
    if (generation != m_generation) {
        return; // Answer of a search that was replaced or cancelled.
    }
    SourceOutcome outcome{source.id, source.name, 0, elapsed, std::nullopt};
    if (results) {
        m_breakers.remove(source.id);
        outcome.results = m_aggregator->add(*results, source.priority);
    } else {
        outcome.error = results.error();
        // Missing credentials are not a failure of the source.
        if (!isPaused(source.id) && results.error().code != ErrorCode::Auth) {
            Breaker& breaker = m_breakers[source.id];
            if (++breaker.failures >= m_options.pauseAfterFailures) {
                breaker = {0, std::chrono::steady_clock::now() + m_options.pause};
            }
        }
    }
    complete(outcome);
}

void SearchEngine::complete(const SourceOutcome& outcome)
{
    m_outcomes.append(outcome);
    --m_pending;
    emit sourceFinished(outcome);
    if (outcome.results > 0) {
        emit resultsChanged();
    }
    if (m_pending == 0) {
        emit finished();
    }
}

} // namespace mse
