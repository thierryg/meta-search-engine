#include "gui/MainWindow.h"

#include "gui/Async.h"
#include "gui/Theme.h"
#include "gui/dialogs/AboutDialog.h"
#include "gui/dialogs/CheckDialog.h"
#include "gui/pages/LibraryPage.h"
#include "gui/pages/SearchPage.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/SourcesPage.h"
#include "gui/pages/TrafficPage.h"
#include "gui/pages/TransfersPage.h"
#include "gui/widgets/NetworkBar.h"
#include "gui/widgets/Widgets.h"

#include <QCloseEvent>
#include <QSettings>
#include <QShortcut>
#include <QTimer>

namespace mse {
namespace {

constexpr const char* kPages[]{"search", "sources", "transfers", "library", "traffic", "settings"};
constexpr int kTransfers = 2;

} // namespace

MainWindow::MainWindow(Services& services, QWidget* parent) : QMainWindow(parent), m_services(services)
{
    setWindowTitle(QStringLiteral("Meta Search Engine"));
    resize(1120, 740);
    setMinimumSize(780, 520);
    m_search = new SearchPage(services);
    m_sources = new SourcesPage(services);
    m_transfers = new TransfersPage(services);
    m_library = new LibraryPage(services);
    m_traffic = new TrafficPage(services);
    m_settings = new SettingsPage(services);

    auto* sidebar = new QFrame;
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(208);
    auto* side = new QVBoxLayout(sidebar);
    side->setContentsMargins(0, 18, 0, 12);
    side->setSpacing(14);
    auto* brand = new QHBoxLayout;
    brand->setContentsMargins(20, 0, 10, 0);
    brand->setSpacing(10);
    auto* logo = new QLabel;
    logo->setPixmap(QIcon(QStringLiteral(":/meta-search-engine/icons/meta-search-engine.svg")).pixmap(28, 28));
    auto* title = new QLabel(QStringLiteral("Meta Search"));
    title->setObjectName(QStringLiteral("brand"));
    brand->addWidget(logo);
    brand->addWidget(title, 1);
    side->addLayout(brand);
    m_navigation = new QListWidget;
    m_navigation->setObjectName(QStringLiteral("navigation"));
    m_navigation->setIconSize({20, 20});
    m_pages = new QStackedWidget;
    const QStringList names{tr("Search"), tr("Sources"), tr("Transfers"), tr("History"), tr("Traffic"), tr("Settings")};
    QWidget* const pages[]{m_search, m_sources, m_transfers, m_library, m_traffic, m_settings};
    for (int i = 0; i < names.size(); ++i) {
        auto* item = new QListWidgetItem(Theme::icon(QLatin1String(kPages[i])), names[i], m_navigation);
        item->setSizeHint({0, fontMetrics().height() + 22}); // The view ignores the padding of the style.
        m_pages->addWidget(pages[i]);
        auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), this);
        connect(shortcut, &QShortcut::activated, this, [this, i] { m_navigation->setCurrentRow(i); });
    }
    connect(m_navigation, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);
    side->addWidget(m_navigation, 1);
    auto* about = iconButton(QStringLiteral("about"), tr("About"), this, [this] { showAbout(); });
    about->setObjectName(QStringLiteral("aboutButton"));
    auto* line = new QHBoxLayout;
    line->setContentsMargins(10, 0, 10, 0);
    line->addWidget(about);
    side->addLayout(line);

    auto* right = new QWidget;
    auto* column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(m_pages, 1);
    auto* networks = new NetworkBar(services);
    connect(networks, &NetworkBar::activeChanged, this, [this, name = names[kTransfers]](int count) {
        m_navigation->item(kTransfers)->setText(count > 0 ? QStringLiteral("%1 (%2)").arg(name).arg(count) : name);
    });
    column->addWidget(networks);

    auto* content = new QWidget;
    auto* layout = new QHBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(sidebar);
    layout->addWidget(right, 1);
    setCentralWidget(content);

    connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this] {
        showPage(QStringLiteral("search"));
        m_search->focusSearch();
    });
    connect(new QShortcut(QKeySequence::Quit, this), &QShortcut::activated, this, &QWidget::close);
    connect(m_search, &SearchPage::historyChanged, m_library, &LibraryPage::refresh);
    connect(m_search, &SearchPage::favoritesChanged, m_library, &LibraryPage::refresh);
    connect(m_settings, &SettingsPage::historyCleared, m_search, &SearchPage::historyChanged);
    connect(m_library, &LibraryPage::searchRequested, this, [this](const SearchQuery& query) {
        showPage(QStringLiteral("search"));
        m_search->run(query);
    });
    connect(m_search, &SearchPage::sourcesRequested, this, [this](SourceGroup group) {
        showPage(QStringLiteral("sources"));
        m_sources->showGroup(group);
    });
    connect(m_search, &SearchPage::settingsRequested, this, [this](SettingSection section) {
        showPage(QStringLiteral("settings"));
        m_settings->showSection(section);
    });
    connect(m_search, &SearchPage::checkRequested, this, &MainWindow::showCheck);
    connect(m_search, &SearchPage::ed2kRequested, m_transfers, &TransfersPage::connectEd2k);
    connect(m_sources, &SourcesPage::ed2kRequested, m_transfers, &TransfersPage::connectEd2k);
    connect(m_search, &SearchPage::torRequested, this, &MainWindow::connectNetworks);
    connect(m_sources, &SourcesPage::torRequested, this, &MainWindow::connectNetworks);
    connect(m_sources, &SourcesPage::changed, m_search, &SearchPage::applySettings);
    connect(m_settings, &SettingsPage::changed, this, &MainWindow::onSettingChanged);
    connect(m_settings, &SettingsPage::historyCleared, m_library, &LibraryPage::refresh);
    connect(m_settings, &SettingsPage::replaced, this, [this] {
        emit appearanceChanged();
        emit languageChanged();
    });

    const Settings settings = services.settings();
    if (settings.restoreWindow) {
        restoreGeometry(QSettings().value(QStringLiteral("window")).toByteArray());
    }
    showPage(settings.startPage);
    m_search->focusSearch();
    if (settings.checkAtStart) {
        QTimer::singleShot(0, this, settings.showCheck ? &MainWindow::showCheck : &MainWindow::connectNetworks);
    }
    m_idle.setInterval(60000);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        m_services.applySchedule();
        if (m_services.isWatchDue()) {
            m_services.watcher().check(m_services.watchedSites(true) + m_services.watchedServerLists(true));
        }
        m_services.models().unloadIdle(std::chrono::minutes(m_services.settings().llmUnloadMinutes));
    });
    m_idle.start();
    if (services.isSyncDue()) {
        QTimer::singleShot(3000, m_sources, &SourcesPage::synchronize);
    }
}

void MainWindow::connectNetworks()
{
    const Settings settings = m_services.settings();
    if (settings.torEnabled || settings.torForEverything) {
        runAsync(this, [this] { return m_services.tor().start(); }, [](const Status& started) {
            if (!started) {
                qWarning("Tor: %s", qPrintable(started.error().message));
            }
        });
    }
    if (m_services.isAllowed(SourceGroup::I2p)) {
        runAsync(this, [this] { return m_services.i2p().start(); }, [](const Status& started) {
            if (!started) {
                qWarning("I2P: %s", qPrintable(started.error().message));
            }
        });
    }
    if (m_services.isAllowed(SourceGroup::Hyphanet) && m_services.usesHyphanetNode()) {
        runAsync(this, [this] { return m_services.hyphanet().start(); }, [](const Status& started) {
            if (!started) {
                qWarning("Hyphanet: %s", qPrintable(started.error().message));
            }
        });
    }
    if (settings.ed2kEnabled) {
        m_transfers->connectEd2k();
    }
    QList<Source> agents;
    for (const auto& source : m_services.sources().sources()) {
        if (source.kind == SourceKind::Agent && source.enabled && (settings.agentsEnabled || source.isLocal())) {
            agents.append(source);
        }
    }
    m_services.agentMonitor().check(agents);
}

void MainWindow::showCheck()
{
    if (!m_check) {
        m_check = new CheckDialog(m_services, this);
        connect(m_check, &CheckDialog::choiceChanged, this, [this] {
            m_search->applySettings();
            m_transfers->applySettings();
        });
    }
    m_check->show();
    m_check->raise();
    if (!m_check->check().isRunning()) {
        m_check->start();
    }
}

void MainWindow::showPage(const QString& name)
{
    for (int i = 0; i < m_pages->count(); ++i) {
        if (name == QLatin1String(kPages[i])) {
            m_navigation->setCurrentRow(i);
        }
    }
}

void MainWindow::showAbout()
{
    AboutDialog(this).exec();
}

void MainWindow::present()
{
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

void MainWindow::onSettingChanged(const QString& key)
{
    if (key == QLatin1String("language")) {
        emit languageChanged();
    } else if (key == QLatin1String("theme") || key == QLatin1String("textSize") || key == QLatin1String("compactRows")) {
        emit appearanceChanged();
    } else {
        m_search->applySettings();
        m_transfers->applySettings();
        if (key.startsWith(QLatin1String("ed2k")) && m_services.settings().ed2kEnabled) {
            m_transfers->connectEd2k();
        }
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_check) {
        m_check->check().close();
    }
    m_services.engine().cancel(); // First, because the end of a search is written to the history.
    const Settings settings = m_services.settings();
    if (settings.restoreWindow) {
        QSettings().setValue(QStringLiteral("window"), saveGeometry());
    }
    if (settings.rememberFilters) {
        m_search->saveFilters();
    } else {
        QSettings().remove(QStringLiteral("filters"));
    }
    if (settings.clearHistoryOnExit && m_services.database()) {
        if (const auto done = m_services.database()->clearHistory(); !done) {
            qWarning("%s", qPrintable(done.error().message));
        }
    }
    event->accept();
}

} // namespace mse
