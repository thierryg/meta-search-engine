// One eD2k client of the isolated transfer test: see test_ed2k.sh.
//   ed2k_peer link             prints "HASH SIZE NAME" of the test file
//   ed2k_peer seed DIRECTORY   shares the file until it is killed
//   ed2k_peer get DIRECTORY    searches for the file and downloads it
#include "core/Http.h"
#include "core/Ed2kEngine.h"
#include "core/Files.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QTextStream>
#include <QThread>

#include <unistd.h>

using namespace mse;
using namespace std::chrono_literals;

namespace {

constexpr qsizetype kPart = 9728000;
constexpr qsizetype kSize = 12000000; // Two parts.
const QString kName = QStringLiteral("tést file.pdf");

QByteArray content()
{
    QByteArray data(kSize, Qt::Uninitialized);
    quint32 value = 2026;
    for (char& byte : data) {
        value = value * 1103515245 + 12345;
        byte = char(value >> 16);
    }
    return data;
}

QString hashOf(const QByteArray& data)
{
    QByteArray parts;
    for (qsizetype at = 0; at < data.size(); at += kPart) {
        parts += QCryptographicHash::hash(data.mid(at, kPart), QCryptographicHash::Md4);
    }
    return QString::fromLatin1(QCryptographicHash::hash(parts, QCryptographicHash::Md4).toHex());
}

void say(const QString& text)
{
    QTextStream(stdout) << text << Qt::endl;
}

int transfer(Ed2kEngine& engine, const QString& folder)
{
    SearchQuery query;
    query.text = QStringLiteral("file");
    query.network = QStringLiteral("local");
    const auto results = engine.search(query, 10s, {});
    if (!results || results->isEmpty()) {
        say(QStringLiteral("no result: ") + (results ? QString() : results.error().message));
        return 1;
    }
    say(QStringLiteral("found ") + linkText(results->first().url));
    if (const auto added = engine.add(results->first().url, {}); !added) {
        say(added.error().message);
        return 1;
    }
    for (int second = 0; second < 50; ++second) {
        QThread::sleep(1);
        const auto transfers = engine.transfers();
        if (transfers.isEmpty()) {
            continue;
        }
        say(QStringLiteral("%1 %").arg(transfers[0].progress() * 100, 0, 'f', 1));
        if (transfers[0].isComplete()) {
            const bool same = readFile(folder + u'/' + kName) == content();
            say(same ? QStringLiteral("identical") : QStringLiteral("different"));
            return same ? 0 : 1;
        }
    }
    say(QStringLiteral("too slow"));
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    const QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.value(1) == QLatin1String("link")) {
        say(QStringLiteral("%1 %2 %3").arg(hashOf(content())).arg(kSize).arg(kName));
        return 0;
    }
    const bool seeds = arguments.value(1) == QLatin1String("seed");
    const QString directory = arguments.value(2);
    if (directory.isEmpty()) {
        return 2;
    }
    Ed2kOptions options;
    options.enabled = true;
    options.kad = false;
    options.folder = directory + QStringLiteral("/Terminés");
    options.incomplete = directory + QStringLiteral("/En cours");
    options.port = seeds ? 14662 : 24662;
    options.udpPort = seeds ? 14672 : 24672;
    if (seeds && !writeFile(options.folder + u'/' + kName, content())) {
        return 2;
    }
    CurlHttpClient http;
    Ed2kEngine engine(createEd2kBackend(), http, [&options] { return options; },
                      [](std::stop_token) { return QList<Ed2kServer>{{0x2D090909, 4661, QStringLiteral("Test"), {}}}; },
                      directory + QStringLiteral("/engine"));
    if (const auto connected = engine.connect(); !connected) {
        say(connected.error().message);
        return 1;
    }
    for (int second = 0; second < 20 && !engine.status().connected; ++second) {
        QThread::sleep(1);
    }
    say(engine.status().connected ? QStringLiteral("connected") : QStringLiteral("not connected"));
    if (seeds) {
        QThread::sleep(55);
    }
    const int code = seeds ? 0 : transfer(engine, options.folder);
    engine.close();
    ::_exit(code); // aMule cannot be unloaded.
}
