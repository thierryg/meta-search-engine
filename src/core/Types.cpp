#include "core/Types.h"

#include <QHash>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QUrlQuery>

namespace mse {

const QList<Category>& allCategories()
{
    static const QList<Category> list{Category::Audio, Category::Video, Category::Archive,
                                      Category::Application, Category::Document};
    return list;
}

QString categoryId(Category category)
{
    switch (category) {
    case Category::Audio: return QStringLiteral("audio");
    case Category::Video: return QStringLiteral("video");
    case Category::Archive: return QStringLiteral("archive");
    case Category::Application: return QStringLiteral("application");
    case Category::Document: return QStringLiteral("document");
    }
    return {};
}

std::optional<Category> categoryFromId(const QString& id)
{
    for (const auto category : allCategories()) {
        if (categoryId(category) == id) {
            return category;
        }
    }
    return std::nullopt;
}

const QStringList& extensionsOf(Category category)
{
    static const QHash<int, QStringList> table{
        {int(Category::Audio),
         QStringLiteral("mp3 flac ogg oga opus wav m4a aac wma aiff ape mid").split(u' ')},
        {int(Category::Video),
         QStringLiteral("mp4 mkv avi webm mov mpg mpeg ogv wmv m4v ts flv").split(u' ')},
        {int(Category::Archive),
         QStringLiteral("zip 7z rar tar gz tgz bz2 xz zst lz4 iso img lha arj cab").split(u' ')},
        {int(Category::Application),
         QStringLiteral("deb rpm appimage flatpak snap exe msi apk ipa dmg pkg jar run").split(u' ')},
        {int(Category::Document),
         QStringLiteral("pdf epub mobi azw3 djvu txt odt ods odp doc docx rtf html ps cbz cbr fb2").split(u' ')},
    };
    static const QStringList none;
    const auto it = table.constFind(int(category));
    return it == table.cend() ? none : *it;
}

std::optional<Category> categoryOfExtension(const QString& extension)
{
    for (const auto category : allCategories()) {
        if (extensionsOf(category).contains(extension, Qt::CaseInsensitive)) {
            return category;
        }
    }
    return std::nullopt;
}

QJsonObject SearchQuery::toJson() const
{
    QJsonArray names;
    for (const auto category : allCategories()) {
        if (categories.testFlag(category)) {
            names.append(categoryId(category));
        }
    }
    return {{QStringLiteral("text"), text},
            {QStringLiteral("categories"), names},
            {QStringLiteral("extensions"), QJsonArray::fromStringList(extensions)},
            {QStringLiteral("minSize"), minSize},
            {QStringLiteral("maxSize"), maxSize},
            {QStringLiteral("after"), after.toString(Qt::ISODate)},
            {QStringLiteral("before"), before.toString(Qt::ISODate)},
            {QStringLiteral("language"), language},
            {QStringLiteral("groups"), QJsonArray::fromStringList(groups)},
            {QStringLiteral("excluded"), QJsonArray::fromStringList(excluded)},
            {QStringLiteral("sortBy"), sortBy},
            {QStringLiteral("request"), request},
            {QStringLiteral("topic"), topic},
            {QStringLiteral("network"), network},
            {QStringLiteral("minSources"), minSources}};
}

SearchQuery SearchQuery::fromJson(const QJsonObject& object)
{
    SearchQuery query;
    query.text = object[QStringLiteral("text")].toString();
    for (const auto& value : object[QStringLiteral("categories")].toArray()) {
        if (const auto category = categoryFromId(value.toString())) {
            query.categories |= *category;
        }
    }
    for (const auto& [name, list] : {std::pair{"extensions", &query.extensions}, std::pair{"groups", &query.groups}, std::pair{"excluded", &query.excluded}}) {
        for (const auto& value : object[QLatin1String(name)].toArray()) {
            list->append(value.toString());
        }
    }
    if (const QString group = object[QStringLiteral("group")].toString(); !group.isEmpty()) {
        query.groups.append(group); // Written by the version 2.0.
    }
    query.sortBy = object[QStringLiteral("sortBy")].toString();
    query.request = object[QStringLiteral("request")].toString();
    query.minSize = object[QStringLiteral("minSize")].toInteger();
    query.maxSize = object[QStringLiteral("maxSize")].toInteger();
    query.after = QDate::fromString(object[QStringLiteral("after")].toString(), Qt::ISODate);
    query.before = QDate::fromString(object[QStringLiteral("before")].toString(), Qt::ISODate);
    query.language = object[QStringLiteral("language")].toString();
    query.topic = object[QStringLiteral("topic")].toString();
    query.network = object[QStringLiteral("network")].toString();
    query.minSources = object[QStringLiteral("minSources")].toInt();
    return query;
}

QString formatSize(qint64 bytes)
{
    return bytes < 0 ? QString() : QLocale().formattedDataSize(bytes, 1);
}

qint64 parseSize(const QString& text)
{
    static const QRegularExpression pattern(
        QStringLiteral("^\\s*(\\d+(?:[.,]\\d+)?)\\s*([kmgt]?)(?:i?b|o)?\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text);
    if (!match.hasMatch()) {
        return -1;
    }
    double value = match.captured(1).replace(u',', u'.').toDouble();
    const QString unit = match.captured(2).toLower();
    for (qsizetype i = unit.isEmpty() ? 0 : QStringLiteral("kmgt").indexOf(unit) + 1; i > 0; --i) {
        value *= 1024;
    }
    return value < 9e18 ? static_cast<qint64>(value) : -1;
}

QUrl magnetLink(const QString& hash, const QString& name)
{
    static const QRegularExpression valid(QStringLiteral("^([0-9a-fA-F]{40}|[0-9a-fA-F]{64})$"));
    if (!valid.match(hash).hasMatch()) {
        return {};
    }
    const QString prefix = hash.size() == 64 ? QStringLiteral("urn:btmh:1220") : QStringLiteral("urn:btih:");
    return QUrl(QStringLiteral("magnet:?xt=") + prefix + hash.toLower() + QStringLiteral("&dn=") +
                QString::fromLatin1(QUrl::toPercentEncoding(name)));
}

QUrl ed2kLink(const QString& hash, const QString& name, qint64 size)
{
    static const QRegularExpression valid(QStringLiteral("^[0-9a-fA-F]{32}$"));
    if (!valid.match(hash).hasMatch() || size <= 0) {
        return {};
    }
    QString file = name;
    file.replace(u'|', u'_').replace(u'/', u'_'); // The separators of the format.
    QUrl link;
    link.setScheme(QStringLiteral("ed2k"));
    link.setPath(QStringLiteral("|file|%1|%2|%3|/").arg(file, QString::number(size), hash.toLower()), QUrl::DecodedMode);
    return link;
}

QUrl parseLink(const QString& text)
{
    const QString link = text.trimmed();
    if (!link.startsWith(QLatin1String("ed2k:"), Qt::CaseInsensitive)) {
        return QUrl(link, QUrl::TolerantMode);
    }
    static const QRegularExpression file(
        QStringLiteral("^ed2k:(?://)?\\|file\\|([^|]+)\\|(\\d{1,15})\\|([0-9a-f]{32})\\|"), QRegularExpression::CaseInsensitiveOption);
    const auto match = file.match(QUrl::fromPercentEncoding(link.toUtf8()));
    return match.hasMatch() ? ed2kLink(match.captured(3), match.captured(1), match.captured(2).toLongLong()) : QUrl();
}

QString linkText(const QUrl& link)
{
    if (link.scheme() != QLatin1String("ed2k")) {
        return link.toString(QUrl::FullyEncoded);
    }
    return QStringLiteral("ed2k://") + link.path(QUrl::FullyDecoded).replace(u'%', QLatin1String("%25"));
}

} // namespace mse
