#include "core/ResultAggregator.h"

#include <QRegularExpression>
#include <QUrlQuery>

#include <algorithm>

namespace mse {
namespace {

/// The usual value, 60, is made for long lists. With short ones it lets a single source with a
/// higher priority fill the first page.
constexpr double kRankConstant = 10;
constexpr double kTitleBonus = 1.25;

/// Extension of the file that the address designates, when it is a known one.
QString extensionOf(const QUrl& url)
{
    const QString suffix = url.fileName().section(u'.', -1).toLower();
    return categoryOfExtension(suffix) ? suffix : QString();
}

} // namespace

bool ResultAggregator::accepts(const SearchResult& result, const SearchQuery& query, const RankingOptions& options)
{
    for (const auto& word : options.excludedWords) {
        if (result.title.contains(word, Qt::CaseInsensitive)) {
            return false;
        }
    }
    for (const auto& word : query.excluded) {
        if (result.title.contains(word, Qt::CaseInsensitive) || result.summary.contains(word, Qt::CaseInsensitive)) {
            return false;
        }
    }
    if (result.opensSearch) { // The website applies its own filters.
        return true;
    }
    if (result.seeders >= 0 && result.seeders < std::max(options.minSeeders, query.minSources)) {
        return false;
    }
    const bool unknown = !options.strict;
    if (query.categories && !(result.category ? query.categories.testFlag(*result.category) : unknown)) {
        return false;
    }
    if (query.minSize > 0 && !(result.size >= 0 ? result.size >= query.minSize : unknown)) {
        return false;
    }
    if (query.maxSize > 0 && !(result.size >= 0 ? result.size <= query.maxSize : unknown)) {
        return false;
    }
    const QDate date = result.date.date();
    if (query.after.isValid() && !(date.isValid() ? date >= query.after : unknown)) {
        return false;
    }
    if (query.before.isValid() && !(date.isValid() ? date <= query.before : unknown)) {
        return false;
    }
    if (!query.extensions.isEmpty()) {
        QStringList formats = result.formats;
        if (const QString extension = extensionOf(result.url); !extension.isEmpty()) {
            formats.append(extension);
        }
        const bool found = std::ranges::any_of(formats, [&query](const QString& format) {
            return query.extensions.contains(format, Qt::CaseInsensitive);
        });
        if (!(formats.isEmpty() ? unknown : found)) {
            return false;
        }
    }
    return true;
}

QString ResultAggregator::identity(const SearchResult& result)
{
    if (!result.hash.isEmpty()) {
        return QStringLiteral("hash:") + result.hash;
    }
    if (result.url.scheme() == QLatin1String("magnet")) {
        static const QRegularExpression hash(QStringLiteral("xt=urn:btih:([0-9a-zA-Z]{32,40})"));
        if (const auto match = hash.match(result.url.toString()); match.hasMatch()) {
            return QStringLiteral("hash:") + match.captured(1).toLower();
        }
    }
    if (!result.url.scheme().startsWith(QLatin1String("http"))) {
        return result.url.toString();
    }
    QUrlQuery query(result.url);
    for (const auto& [name, value] : query.queryItems()) {
        if (name.startsWith(QLatin1String("utm_")) || name == QLatin1String("fbclid") || name == QLatin1String("gclid")) {
            query.removeQueryItem(name);
        }
    }
    QString host = result.url.host().toLower();
    host = host.startsWith(QLatin1String("www.")) ? host.mid(4) : host;
    QString path = result.url.path();
    path = path.endsWith(u'/') ? path.chopped(1) : path;
    return host + path + u'?' + query.toString();
}

int ResultAggregator::add(const QList<SearchResult>& results, int priority)
{
    int accepted = 0;
    const QStringList words = m_query.text.split(u' ', Qt::SkipEmptyParts);
    for (auto result : results) {
        if (!accepts(result, m_query, m_options)) {
            continue;
        }
        ++accepted;
        double score = result.opensSearch ? 0 : priority / 50.0 / (kRankConstant + result.position);
        const bool complete = std::ranges::all_of(words, [&result](const QString& word) {
            return result.title.contains(word, Qt::CaseInsensitive) || result.author.contains(word, Qt::CaseInsensitive);
        });
        score *= m_options.boostTitles && complete ? kTitleBonus : 1;
        const QString key = identity(result) + (m_options.merge ? QString() : u'#' + result.sourceId);
        if (const auto it = m_index.constFind(key); it != m_index.cend()) {
            SearchResult& known = m_results[*it];
            if (known.sourceId == result.sourceId) {
                continue; // The same source repeated itself.
            }
            const bool sameSite = !result.site.isEmpty() && known.site == result.site;
            known.score = sameSite ? std::max(known.score, score) : known.score + score;
            known.alsoIn.append(result.sourceName);
            known.file = known.file.isEmpty() ? result.file : known.file;
            known.size = known.size < 0 ? result.size : known.size;
            known.seeders = std::max(known.seeders, result.seeders);
            known.date = known.date.isValid() ? known.date : result.date;
            known.summary = known.summary.isEmpty() ? result.summary : known.summary;
            known.author = known.author.isEmpty() ? result.author : known.author;
            known.language = known.language.isEmpty() ? result.language : known.language;
            known.category = known.category ? known.category : result.category;
            for (const auto& format : result.formats) {
                if (!known.formats.contains(format, Qt::CaseInsensitive)) {
                    known.formats.append(format);
                }
            }
            continue;
        }
        result.score = score;
        m_index.insert(key, m_results.size());
        m_results.append(std::move(result));
    }
    return accepted;
}

void sortResults(QList<SearchResult>& results, const QString& order)
{
    std::ranges::stable_sort(results, [&order](const SearchResult& a, const SearchResult& b) {
        if (a.opensSearch != b.opensSearch) {
            return b.opensSearch;
        }
        if (order == QLatin1String("date") && a.date != b.date) {
            return !b.date.isValid() || (a.date.isValid() && a.date > b.date);
        }
        if (order == QLatin1String("size") && a.size != b.size) {
            return a.size > b.size;
        }
        if (order == QLatin1String("seeders") && a.seeders != b.seeders) {
            return a.seeders > b.seeders;
        }
        return a.score > b.score;
    });
}

QList<SearchResult> ResultAggregator::ranked() const
{
    QList<SearchResult> results = m_results;
    sortResults(results, m_options.sortBy);
    return results;
}

} // namespace mse
