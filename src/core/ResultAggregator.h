/// @file ResultAggregator.h
/// Filtering, merging and ranking of the results of every source.
#pragma once

#include "core/Types.h"

#include <QHash>

namespace mse {

/// Rules applied to the results, taken from the settings.
struct RankingOptions
{
    bool merge{true};
    bool boostTitles{true};
    bool strict{false}; ///< Removes the results whose filtered property is unknown.
    int minSeeders{0};
    QStringList excludedWords;
    QString sortBy{QStringLiteral("relevance")}; ///< relevance, date, size or seeders.
};

/// Orders the results: relevance, date, size or seeders. The links to search pages come last.
void sortResults(QList<SearchResult>& results, const QString& order);

/// Combines the lists with Reciprocal Rank Fusion: a result earns `weight / (10 + rank)` in
/// each source that returns it. This needs no comparable score between the sources.
class ResultAggregator
{
public:
    ResultAggregator(SearchQuery query, RankingOptions options)
        : m_query(std::move(query)), m_options(std::move(options)) {}

    /// Adds the results of one source. `priority` goes from 1 to 100. Returns the number of
    /// results that pass the filters.
    int add(const QList<SearchResult>& results, int priority);
    /// Every accepted result, in the requested order.
    [[nodiscard]] QList<SearchResult> ranked() const;

    /// Verifies the filters. An unknown property is accepted, unless `strict` is set.
    [[nodiscard]] static bool accepts(const SearchResult& result, const SearchQuery& query, const RankingOptions& options);
    /// Text that is identical for two copies of the same item.
    [[nodiscard]] static QString identity(const SearchResult& result);

private:
    SearchQuery m_query;
    RankingOptions m_options;
    QList<SearchResult> m_results;
    QHash<QString, qsizetype> m_index;
};

} // namespace mse
