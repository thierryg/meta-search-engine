/// @file screenshots.cpp
/// Renders the images of the documentation with invented sources.
#include "Demo.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/Theme.h"
#include "gui/dialogs/AboutDialog.h"
#include "gui/dialogs/BookWindow.h"
#include "gui/dialogs/CheckDialog.h"
#include "gui/dialogs/SourceDialogs.h"
#include "gui/pages/SearchPage.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/SourcesPage.h"

#include <QApplication>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTreeView>
#include <QTreeWidget>

using namespace mse;
using namespace mse::testing_support;

namespace {

QString g_output;

void save(QWidget& widget, const QString& name)
{
    QTest::qWait(150);
    if (!widget.grab().save(QStringLiteral("%1/%2.png").arg(g_output, name))) {
        qFatal("Cannot write the image %s", qPrintable(name));
    }
}

void showTraffic(Services& services)
{
    auto& meter = services.traffic();
    meter.set(Channel::Https, {.received = 24117248, .sent = 911360, .packetsIn = 17260, .packetsOut = 6120, .packets = true});
    meter.set(Channel::I2p, {.received = 1887436, .sent = 1258291});
    meter.set(Channel::Gemini, {.received = 12083, .sent = 1290, .packetsIn = 21, .packetsOut = 19, .packets = true});
    const auto now = QDateTime::currentDateTime();
    struct Line
    {
        Channel channel;
        const char* host;
        const char* detail;
        quint64 received;
    };
    for (const auto& [channel, host, detail, received] : std::initializer_list<Line>{
             {Channel::Https, "library.example.org", "200", 48211}, {Channel::Https, "archive.example.org", "200", 151730}, {Channel::Gemini, "small.example.org", "20", 2310},
             {Channel::Tor, "example.onion", "200", 9120}, {Channel::I2p, "example.i2p", "200", 11872}, {Channel::Https, "silent.example.org", "No answer", 0}}) {
        meter.add({now, channel, QLatin1String(host), QLatin1String(detail), received, 640, 184, received == 0});
    }
}

} // namespace

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("XDG_CURRENT_DESKTOP", "demo"); // Not the settings of the real desktop.
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
    QStandardPaths::setTestModeEnabled(true);
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("meta-search-engine-demo"));
    QApplication::setApplicationName(QStringLiteral("demo"));
    g_output = QString::fromLocal8Bit(argc > 1 ? argv[1] : "docs/images");
    QDir().mkpath(g_output);
    Theme::apply(application, QStringLiteral("light"), 100, false);
    Languages::apply(QStringLiteral("en"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/meta-search-engine/icons/meta-search-engine.svg")));

    Demo demo;
    demo.change([](Settings& settings) {
        settings.ed2kEnabled = true;
        settings.torEnabled = true;
        settings.i2pEnabled = true;
        settings.serverLists.clear();
    });
    demo.showTransfers();
    Source index = makeSource("demo-index", SourceKind::Html, "https://index.example.org/search?q={query}");
    index.name = QStringLiteral("Members index");
    index.auth = QStringLiteral("form");
    index.enabled = false;
    static_cast<void>(demo.services->sources().save(index));
    static_cast<void>(demo.services->setAccount(index, {QStringLiteral("alice"), QStringLiteral("demo")}));
    for (const char* file : {"Jules Verne/Around the World in Eighty Days.epub", "Jules Verne/The Mysterious Island.pdf", "debian-13.0.0-amd64-netinst.iso"}) {
        static_cast<void>(writeFile(demo.services->settings().downloadFolder + u'/' + QLatin1String(file), QByteArray(150000, 'x')));
    }
    SearchQuery query;
    query.text = QStringLiteral("jules verne");
    const auto search = [&](MainWindow& window) {
        window.resize(1180, 760);
        window.show();
        window.searchPage().run(query);
        QTest::qWait(500);
        auto* table = window.findChild<QTreeView*>(QStringLiteral("results"));
        table->setCurrentIndex(table->model()->index(0, 0));
    };
    {
        MainWindow window(*demo.services);
        window.resize(1180, 760);
        window.show();
        QTest::qWait(600);
        save(window, QStringLiteral("home"));
        search(window);
        save(window, QStringLiteral("search"));
        window.findChild<QPushButton*>(QStringLiteral("filtersButton"))->click();
        save(window, QStringLiteral("filters"));
        showTraffic(*demo.services);
        {
            const QSignalSpy checked(&demo.services->watcher(), &SourceWatcher::finished);
            demo.services->watcher().check(demo.services->watchedSites(true));
            static_cast<void>(QTest::qWaitFor([&checked] { return !checked.isEmpty(); }, 5000));
        }
        window.findChild<SourcesPage*>()->showGroup(SourceGroup::Media);
        for (const char* page : {"sources", "transfers", "library", "traffic", "settings"}) {
            window.showPage(QLatin1String(page));
            QTest::qWait(300);
            save(window, QLatin1String(page));
        }
        {
            auto* links = window.findChild<QTreeWidget*>(QStringLiteral("torrents"));
            window.showPage(QStringLiteral("library"));
            for (auto* parent = links->parentWidget(); parent; parent = parent->parentWidget()) {
                if (auto* pages = qobject_cast<QTabWidget*>(parent)) {
                    pages->setCurrentIndex(1);
                    break;
                }
            }
            QTest::qWait(300);
            save(window, QStringLiteral("torrents"));
        }
        window.showPage(QStringLiteral("transfers"));
        auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("tabs"));
        tabs->setCurrentIndex(1);
        QTest::qWait(400);
        save(window, QStringLiteral("finished-files"));
        tabs->setCurrentIndex(2);
        save(window, QStringLiteral("servers"));
        window.showPage(QStringLiteral("settings"));
        auto* settings = window.findChild<SettingsPage*>();
        const QList<QPair<SettingSection, const char*>> sections{
            {SettingSection::Assistant, "assistant"}, {SettingSection::Agents, "agents"}, {SettingSection::Search, "search"}, {SettingSection::Downloads, "downloads"}, {SettingSection::Tor, "tor"}, {SettingSection::I2p, "i2p"}, {SettingSection::Hyphanet, "hyphanet"},
            {SettingSection::Torrent, "torrent"}, {SettingSection::Ed2k, "ed2k"}, {SettingSection::Accounts, "accounts"}, {SettingSection::Privacy, "privacy"}};
        for (const auto& [section, name] : sections) {
            settings->showSection(section);
            save(window, QStringLiteral("settings-") + QLatin1String(name));
        }
        demo.change([](Settings& now) { now.hyphanetEnabled = true; }); // No node: a red cross.
        CheckDialog check(*demo.services);
        check.check().setPatience(std::chrono::seconds(1));
        QSignalSpy finished(&check.check(), &SystemCheck::finished);
        check.show();
        check.start();
        static_cast<void>(finished.wait(8000));
        save(check, QStringLiteral("check"));
        Book book;
        book.title = QStringLiteral("Around the World in Eighty Days");
        book.authors = {QStringLiteral("Jules Verne")};
        book.chapters = {{QStringLiteral("Chapter I"),
                          QStringLiteral("<h1>Chapter I</h1><p>Mr. Phileas Fogg lived, in 1872, at No. 7, Saville Row, Burlington Gardens, the house in which Sheridan died in 1814.</p>"
                                         "<p>He was one of the most noticeable members of the Reform Club, though he seemed always to avoid attracting attention.</p>")},
                         {QStringLiteral("Chapter II"), QStringLiteral("<h1>Chapter II</h1><p>Passepartout is convinced that he has at last found his ideal.</p>")}};
        const QString file = demo.directory.filePath(QStringLiteral("Around the World in Eighty Days.epub"));
        static_cast<void>(saveBook(book, file));
        BookWindow reader(file);
        QSignalSpy loaded(&reader, &BookWindow::loaded);
        reader.resize(900, 600);
        reader.setVisible(true);
        static_cast<void>(loaded.wait(4000));
        save(reader, QStringLiteral("book"));
        AboutDialog about;
        about.show();
        save(about, QStringLiteral("about"));
        SourceDialog source(demo.services->sources().find(QStringLiteral("demo-library")));
        source.show();
        save(source, QStringLiteral("source"));
    }
    for (const auto& language : Languages::all()) {
        demo.change([&](Settings& settings) { settings.language = language.code; });
        Languages::apply(language.code);
        MainWindow window(*demo.services);
        search(window);
        save(window, QStringLiteral("search-") + language.code);
        window.showPage(QStringLiteral("settings"));
        save(window, QStringLiteral("settings-") + language.code);
    }
    Languages::apply(QStringLiteral("en"));
    Theme::apply(application, QStringLiteral("dark"), 100, false);
    MainWindow dark(*demo.services);
    search(dark);
    save(dark, QStringLiteral("search-dark"));
    return 0;
}
