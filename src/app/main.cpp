/// @file main.cpp
/// Entry point of the graphical application.
#include "core/Services.h"
#include "gui/Async.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/SingleInstance.h"
#include "gui/Theme.h"
#include "gui/pages/SearchPage.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QThreadPool>

#include <cstdio>
#include <functional>
#include <memory>

#include <unistd.h>

using namespace mse;

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("meta-search-engine"));
    QApplication::setApplicationDisplayName(QStringLiteral("Meta Search Engine"));
    QApplication::setOrganizationName(QStringLiteral("meta-search-engine"));
    QApplication::setApplicationVersion(QStringLiteral(MSE_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("meta-search-engine"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Federated search over web, ebook, archive, torrent, eD2k and onion sources."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption page(QStringLiteral("page"),
                                  QStringLiteral("Open a page: search, sources, transfers, library or settings."),
                                  QStringLiteral("name"));
    parser.addOption(page);
    parser.addPositionalArgument(QStringLiteral("words"), QStringLiteral("Search these words immediately."), QStringLiteral("[words...]"));
    parser.process(application);

    if (::geteuid() == 0) {
        qCritical("This program must not run as root: it reads data from unknown servers.");
        return 1;
    }
    SingleInstance instance(QStringLiteral("meta-search-engine-%1").arg(::getuid()));
    if (!instance.acquire(true)) {
        return 0;
    }

    Services services(Paths::standard());
    const auto applyTheme = [&] {
        const Settings settings = services.settings();
        Theme::apply(application, settings.theme, settings.textSize, settings.compactRows);
    };
    applyTheme();
    Languages::apply(services.settings().language);
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/meta-search-engine/icons/meta-search-engine.svg")));

    std::unique_ptr<MainWindow> window;
    const std::function<void()> createWindow = [&] {
        window = std::make_unique<MainWindow>(services);
        QObject::connect(window.get(), &MainWindow::appearanceChanged, &application, applyTheme);
        QObject::connect(
            window.get(), &MainWindow::languageChanged, &application,
            [&] {
                const QByteArray geometry = window->saveGeometry();
                Languages::apply(services.settings().language);
                createWindow();
                window->restoreGeometry(geometry);
                window->showPage(QStringLiteral("settings"));
                window->present();
            },
            Qt::QueuedConnection); // The previous window must not be on the stack.
    };
    createWindow();
    QObject::connect(&instance, &SingleInstance::activationRequested, &application, [&] { window->present(); });
    if (parser.isSet(page)) {
        window->showPage(parser.value(page));
    }
    window->present();
    runAsync(&application, [&services] { return services.downloads().resumeSession(); }, [](const Status& status) {
        if (!status) {
            qWarning("%s", qPrintable(status.error().message));
        }
    });
    if (const QString words = parser.positionalArguments().join(u' '); !words.isEmpty()) {
        SearchQuery query;
        query.text = words;
        window->searchPage().run(query);
    }
    const int code = QApplication::exec();
    window.reset();
    services.close();
    QThreadPool::globalInstance()->waitForDone(); // The tasks use the services.
    if (services.downloads().ed2k().wasStarted()) {
        // The thread of aMule still exists, and the end of main() would destroy what it uses.
        std::fflush(nullptr);
        ::_exit(code);
    }
    return code;
}
