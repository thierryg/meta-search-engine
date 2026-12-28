#include "core/SourceWatcher.h"

#include "core/AddressPolicy.h"
#include "core/Files.h"
#include "core/ServerMet.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

namespace mse {
namespace {

constexpr int kThreads = 10;
constexpr qsizetype kMaxChanges = 20;
constexpr int kMaxListBytes = 4 << 20;

const QStringList& stateNames()
{
    static const QStringList names{QStringLiteral("unknown"), QStringLiteral("active"), QStringLiteral("moved"), QStringLiteral("insecure"), QStringLiteral("unavailable")};
    return names;
}

const QStringList& confidenceNames()
{
    static const QStringList names{QStringLiteral("low"), QStringLiteral("medium"), QStringLiteral("high")};
    return names;
}

/// "example.org" for "www.example.org", and "example.co.uk" for "www.example.co.uk".
QString registeredDomain(const QString& host)
{
    const auto labels = host.toLower().split(u'.', Qt::SkipEmptyParts);
    const bool national = labels.size() > 2 && labels.last().size() == 2 && labels[labels.size() - 2].size() <= 3;
    return QStringList(labels.mid(std::max<qsizetype>(0, labels.size() - (national ? 3 : 2)))).join(u'.');
}

QString csvCell(QString text)
{
    if (!text.isEmpty() && QStringLiteral("=+-@\t\r").contains(text.front())) {
        text.prepend(u'\''); // Else a spreadsheet would run it as a formula.
    }
    return u'"' + text.replace(u'"', QLatin1String("\"\"")) + u'"';
}

} // namespace

QString watchStateId(WatchState state)
{
    return stateNames()[qsizetype(state)];
}

QString watchConfidenceId(WatchConfidence confidence)
{
    return confidenceNames()[qsizetype(confidence)];
}

QJsonObject WatchRecord::toJson() const
{
    QJsonArray history;
    for (const auto& [date, value] : changes) {
        history.append(QJsonObject{{QStringLiteral("date"), date.toString(Qt::ISODate)}, {QStringLiteral("state"), watchStateId(value)}});
    }
    return {{QStringLiteral("state"), watchStateId(state)}, {QStringLiteral("confidence"), watchConfidenceId(confidence)},
            {QStringLiteral("checked"), checked.toString(Qt::ISODate)}, {QStringLiteral("httpStatus"), httpStatus}, {QStringLiteral("servers"), servers},
            {QStringLiteral("milliseconds"), milliseconds}, {QStringLiteral("certificateEnd"), certificateEnd.toString(Qt::ISODate)},
            {QStringLiteral("redirect"), redirect}, {QStringLiteral("detail"), detail}, {QStringLiteral("checks"), checks}, {QStringLiteral("successes"), successes},
            {QStringLiteral("changes"), history}};
}

WatchRecord WatchRecord::fromJson(const QJsonObject& object)
{
    const auto stateOf = [](const QJsonValue& value) { return static_cast<WatchState>(std::max<qsizetype>(0, stateNames().indexOf(value.toString()))); };
    const auto dateOf = [](const QJsonValue& value) { return QDateTime::fromString(value.toString(), Qt::ISODate); };
    WatchRecord record;
    record.state = stateOf(object[QStringLiteral("state")]);
    record.confidence = static_cast<WatchConfidence>(std::max<qsizetype>(0, confidenceNames().indexOf(object[QStringLiteral("confidence")].toString())));
    record.checked = dateOf(object[QStringLiteral("checked")]);
    record.httpStatus = object[QStringLiteral("httpStatus")].toInt();
    record.servers = object[QStringLiteral("servers")].toInt();
    record.milliseconds = object[QStringLiteral("milliseconds")].toInteger();
    record.certificateEnd = dateOf(object[QStringLiteral("certificateEnd")]);
    record.redirect = object[QStringLiteral("redirect")].toString();
    record.detail = object[QStringLiteral("detail")].toString();
    record.checks = object[QStringLiteral("checks")].toInt();
    record.successes = object[QStringLiteral("successes")].toInt();
    for (const auto& change : object[QStringLiteral("changes")].toArray()) {
        record.changes.append({dateOf(change[QStringLiteral("date")]), stateOf(change[QStringLiteral("state")])});
    }
    return record;
}

SourceWatcher::SourceWatcher(HttpClient& http, QString file, QObject* parent) : QObject(parent), m_http(http), m_file(std::move(file))
{
    m_pool.setMaxThreadCount(kThreads);
    const auto root = QJsonDocument::fromJson(readFile(m_file).value_or(QByteArray())).object();
    m_lastCheck = QDateTime::fromString(root[QStringLiteral("lastCheck")].toString(), Qt::ISODate);
    const auto records = root[QStringLiteral("addresses")].toObject();
    for (auto it = records.begin(); it != records.end(); ++it) {
        m_records.insert(it.key(), WatchRecord::fromJson(it->toObject()));
    }
}

SourceWatcher::~SourceWatcher()
{
    close();
}

void SourceWatcher::close()
{
    m_stop.request_stop();
    m_pool.clear();
    m_pool.waitForDone();
}

WatchRecord SourceWatcher::probe(HttpClient& http, const WatchTarget& target, const std::stop_token& stop)
{
    HttpRequest request;
    request.url = target.url;
    request.method = target.serverList ? "GET" : "HEAD"; // A site only has to answer.
    request.viaTor = isOnionHost(target.url.host());
    request.timeout = std::chrono::seconds(request.viaTor ? 45 : 12);
    request.maxBytes = kMaxListBytes;
    request.wantsCertificate = true;
    QElapsedTimer timer;
    timer.start();
    const auto answer = http.send(request, stop);
    WatchRecord record;
    record.checked = QDateTime::currentDateTime();
    record.milliseconds = timer.elapsed();
    if (!answer) {
        record.state = answer.error().code == ErrorCode::Certificate ? WatchState::Insecure : WatchState::Unavailable;
        record.detail = answer.error().message;
        return record;
    }
    record.httpStatus = answer->status;
    record.certificateEnd = answer->certificateEnd;
    const QString host = answer->url.host().toLower();
    const bool moved = registeredDomain(host) != registeredDomain(target.url.host());
    record.redirect = host == target.url.host().toLower() ? QString() : host;
    if (answer->status >= 500) {
        record.state = WatchState::Unavailable;
        record.detail = QStringLiteral("HTTP %1").arg(answer->status);
    } else if (target.serverList) {
        const auto servers = answer->status == 200 ? ServerMet::parseAny(answer->body) : fail(ErrorCode::Network, QStringLiteral("HTTP %1").arg(answer->status));
        record.servers = servers ? int(std::ranges::count_if(*servers, &Ed2kServer::isAcceptable)) : 0;
        record.state = record.servers == 0 ? WatchState::Unavailable : moved ? WatchState::Moved : WatchState::Active;
        record.detail = servers ? QString() : servers.error().message;
    } else {
        // A refusal such as 403 or 429 still proves that the site exists.
        record.state = moved ? WatchState::Moved : WatchState::Active;
    }
    if (record.state == WatchState::Active) {
        const bool authentic = answer->url.scheme() == QLatin1String("https") || request.viaTor; // An onion address contains its key.
        record.confidence = authentic && target.reviewed ? WatchConfidence::High : authentic || target.reviewed ? WatchConfidence::Medium : WatchConfidence::Low;
    }
    return record;
}

void SourceWatcher::check(const QList<WatchTarget>& targets)
{
    if (isRunning() || m_stop.stop_requested() || targets.isEmpty()) {
        return;
    }
    m_waiting = int(targets.size());
    for (const auto& target : targets) {
        m_pool.start([this, target, stop = m_stop.get_token()] {
            auto record = probe(m_http, target, stop);
            if (stop.stop_requested()) {
                return; // An interruption says nothing about the site.
            }
            QMetaObject::invokeMethod(this, [this, target, record = std::move(record)] { store(target, record); }, Qt::QueuedConnection);
        });
    }
    emit changed();
}

void SourceWatcher::store(const WatchTarget& target, WatchRecord record)
{
    const WatchRecord before = m_records.value(target.id);
    const bool works = record.state == WatchState::Active || record.state == WatchState::Moved;
    record.checks = before.checks + 1;
    record.successes = before.successes + (works ? 1 : 0);
    record.changes = before.changes;
    if (record.changes.isEmpty() || before.state != record.state) {
        record.changes.append({record.checked, record.state});
        record.changes = record.changes.mid(std::max<qsizetype>(0, record.changes.size() - kMaxChanges));
    }
    m_records.insert(target.id, std::move(record));
    --m_waiting;
    if (m_waiting == 0) {
        m_lastCheck = QDateTime::currentDateTime();
        save();
        emit finished();
    }
    emit changed();
}

void SourceWatcher::save() const
{
    QJsonObject records;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        records[it.key()] = it->toJson();
    }
    const QJsonObject root{{QStringLiteral("lastCheck"), m_lastCheck.toString(Qt::ISODate)}, {QStringLiteral("addresses"), records}};
    if (const auto saved = writeFile(m_file, QJsonDocument(root).toJson(QJsonDocument::Compact)); !saved) {
        qWarning("%s", qPrintable(saved.error().message));
    }
}

QByteArray SourceWatcher::report(const QList<WatchTarget>& targets, const QString& format) const
{
    static const QStringList columns{QStringLiteral("name"), QStringLiteral("url"), QStringLiteral("state"), QStringLiteral("confidence"), QStringLiteral("checked"), QStringLiteral("httpStatus"),
                                     QStringLiteral("servers"), QStringLiteral("milliseconds"), QStringLiteral("certificateEnd"), QStringLiteral("redirect"), QStringLiteral("availability"), QStringLiteral("detail")};
    QJsonArray items;
    for (const auto& target : targets) {
        const auto known = record(target.id);
        auto item = known.toJson();
        item[QStringLiteral("name")] = target.name;
        item[QStringLiteral("url")] = target.url.toString();
        item[QStringLiteral("availability")] = known.availability();
        items.append(item);
    }
    if (format == QLatin1String("json")) {
        return QJsonDocument(items).toJson();
    }
    const bool csv = format == QLatin1String("csv");
    QString text = csv ? columns.join(u',') + u'\n' : QString();
    for (const auto& value : items) {
        const auto item = value.toObject();
        QStringList cells;
        for (const auto& column : columns) {
            const auto cell = item[column];
            if (csv) {
                cells.append(cell.isDouble() ? QString::number(cell.toInteger()) : csvCell(cell.toString()));
            } else { // A text of JSON is also a text of YAML.
                const QByteArray one = QJsonDocument(QJsonArray{cell}).toJson(QJsonDocument::Compact);
                cells.append((cells.isEmpty() ? QStringLiteral("- ") : QStringLiteral("  ")) + column + QStringLiteral(": ") + QString::fromUtf8(one.mid(1, one.size() - 2)));
            }
        }
        text += cells.join(csv ? QStringLiteral(",") : QStringLiteral("\n")) + u'\n';
    }
    return text.toUtf8();
}

} // namespace mse
