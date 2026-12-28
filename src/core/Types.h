/// @file Types.h
/// Value types of the search domain.
#pragma once

#include <QDateTime>
#include <QFlags>
#include <QJsonObject>
#include <QList>
#include <QStringList>
#include <QUrl>

#include <optional>

namespace mse {

/// Kind of content that the user is looking for.
enum class Category { Audio = 1, Video = 2, Archive = 4, Application = 8, Document = 16 };
Q_DECLARE_FLAGS(Categories, Category)
Q_DECLARE_OPERATORS_FOR_FLAGS(Categories)

/// Every category, in display order.
[[nodiscard]] const QList<Category>& allCategories();
/// Stable identifier, such as "audio". It is used in files and on the command line.
[[nodiscard]] QString categoryId(Category category);
[[nodiscard]] std::optional<Category> categoryFromId(const QString& id);
/// Usual file extensions of a category, in lower case and without the dot.
[[nodiscard]] const QStringList& extensionsOf(Category category);
/// Deduces the category from an extension.
[[nodiscard]] std::optional<Category> categoryOfExtension(const QString& extension);

/// Criteria of one search. An empty or null member means "no restriction".
struct SearchQuery
{
    QString text;
    Categories categories;
    QStringList extensions; ///< Lower case, without the dot.
    qint64 minSize{0};      ///< Bytes; 0 for no limit.
    qint64 maxSize{0};      ///< Bytes; 0 for no limit.
    QDate after;
    QDate before;
    QString language; ///< ISO 639-1 code.
    QStringList groups; ///< Identifiers of SourceGroup, to use only these sources. Empty for all.
    QString topic;    ///< Subject: uses every source of this subject, even the disabled ones.
    QString network;  ///< Part of the eD2k and Kad networks: local, global, kad or all. Empty for the setting.
    QStringList excluded; ///< Words that a result must not contain.
    QString sortBy;    ///< relevance, date, size or seeders. Empty for the setting.
    QString request;   ///< Sentence of the user, when the assistant wrote the criteria.
    int minSources{0}; ///< Minimum number of peers that have the file.
    int more{0};       ///< How many times the user asked for more results.
    int limit{40};    ///< Results requested from each source.
    int safeSearch{1}; ///< 0 off, 1 moderate, 2 strict.

    [[nodiscard]] QJsonObject toJson() const;
    [[nodiscard]] static SearchQuery fromJson(const QJsonObject& object);
};

/// One result. Unknown numbers are negative, unknown texts are empty.
struct SearchResult
{
    QString title;
    QUrl url;
    QString summary;
    QString author;
    QString sourceId;
    QString sourceName;
    QString site; ///< Host of the source. Two sources of one site do not confirm each other.
    std::optional<Category> category;
    QStringList formats; ///< Known file formats, in lower case.
    qint64 size{-1};
    QDateTime date;
    QString language;
    QString hash; ///< Info hash of BitTorrent or file hash of eD2k, in lower case.
    QUrl file;    ///< Address of the file itself, when `url` is a page that describes it.
    int seeders{-1};
    int position{0};       ///< Rank given by the source, from 0.
    double score{0};       ///< Computed by ResultAggregator.
    QStringList alsoIn;    ///< Names of the other sources that returned the same item.
    bool opensSearch{false}; ///< The link opens the search page of a website.
    bool chosen{false};      ///< The assistant put this result first.
    QString reason;          ///< Criteria that a chosen result matches.
};

/// Human readable size, such as "1.4 GiB". Empty when unknown.
[[nodiscard]] QString formatSize(qint64 bytes);
/// Reads "700M", "1.5 GiB" or "1024". Returns -1 when the text is invalid.
[[nodiscard]] qint64 parseSize(const QString& text);
/// Link that a BitTorrent client accepts, built from an info hash.
[[nodiscard]] QUrl magnetLink(const QString& hash, const QString& name);
/// Link to a file of the eD2k and Kad networks.
[[nodiscard]] QUrl ed2kLink(const QString& hash, const QString& name, qint64 size);
/// Reads a link typed by the user. The form "ed2k://|file|...", which is not a valid URL, is
/// kept as an opaque address "ed2k:|file|...". Returns an empty address for an invalid link.
[[nodiscard]] QUrl parseLink(const QString& text);
/// Text of a link for the clipboard and for the other programs.
[[nodiscard]] QString linkText(const QUrl& link);

} // namespace mse
