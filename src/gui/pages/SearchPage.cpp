#include "gui/pages/SearchPage.h"

#include "core/AddressPolicy.h"
#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/dialogs/NetworkReader.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/RecentSearches.h"
#include "gui/widgets/StatusPanel.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QClipboard>
#include <QCompleter>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QMenu>
#include <QSettings>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QStringListModel>
#include <QStyle>

#include <algorithm>

namespace mse {

SearchPage::SearchPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    layout->setSpacing(12);
    m_hero = new QLabel(tr("What are you looking for?"));
    m_hero->setObjectName(QStringLiteral("hero"));
    layout->addWidget(m_hero);
    layout->addWidget(createSearchBox());

    auto* types = new QHBoxLayout;
    types->setSpacing(8);
    auto* chips = new FlowLayout(8); // On two lines in a small window.
    for (const auto category : allCategories()) {
        auto* chip = new QPushButton(Theme::icon(categoryId(category)), Texts::category(category));
        chip->setCheckable(true);
        chip->setProperty("chip", true);
        chip->setToolTip(tr("Without a selection, every type is searched."));
        m_categories.append(chip);
        chips->addWidget(chip);
    }
    types->addLayout(chips, 1);
    m_topic = new QComboBox;
    m_topic->setObjectName(QStringLiteral("topic"));
    m_topic->addItem(tr("Every subject"), QString());
    for (const auto& topic : allTopics()) {
        m_topic->addItem(Texts::topic(topic), topic);
    }
    m_topic->setToolTip(tr("A subject uses all its sources, even those that are not enabled."));
    m_topic->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_topic->setMinimumContentsLength(14);
    m_topic->setMaxVisibleItems(20);
    types->addWidget(m_topic);
    m_toggle = new QPushButton(Theme::icon(QStringLiteral("filter")), tr("Filters"));
    m_toggle->setObjectName(QStringLiteral("filtersButton"));
    m_toggle->setCheckable(true);
    types->addWidget(m_toggle);
    layout->addLayout(types);

    m_families = new FamilyBar(services);
    connect(m_families, &FamilyBar::manageRequested, this, &SearchPage::sourcesRequested);
    layout->addWidget(m_families);

    m_filters = createFilters();
    m_filters->hide();
    connect(m_toggle, &QPushButton::toggled, m_filters, &QWidget::setVisible);
    layout->addWidget(m_filters);
    m_chips = new QWidget;
    m_chips->setObjectName(QStringLiteral("activeFilters"));
    new FlowLayout(6, m_chips);
    layout->addWidget(m_chips);

    m_stack = new QStackedWidget;
    auto* status = new StatusPanel(services);
    connect(status, &StatusPanel::familyRequested, this, &SearchPage::sourcesRequested);
    connect(status, &StatusPanel::settingsRequested, this, &SearchPage::settingsRequested);
    connect(status, &StatusPanel::ed2kRequested, this, &SearchPage::ed2kRequested);
    connect(status, &StatusPanel::torRequested, this, &SearchPage::torRequested);
    connect(status, &StatusPanel::checkRequested, this, &SearchPage::checkRequested);
    auto* recent = new RecentSearches(services);
    connect(recent, &RecentSearches::chosen, this, &SearchPage::run);
    connect(this, &SearchPage::historyChanged, recent, &RecentSearches::refresh);
    auto* home = new QWidget;
    home->setObjectName(QStringLiteral("pageContent"));
    auto* column = new QVBoxLayout(home);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(recent);
    column->addWidget(status, 1);
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setWidget(home);
    m_stack->addWidget(area);
    m_stack->addWidget(createResults());
    layout->addWidget(m_stack, 1);

    // The sources answer in bursts: the table is refreshed a few times per second at most.
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(200);
    connect(&m_refresh, &QTimer::timeout, this, &SearchPage::updateResults);
    auto& engine = m_services.engine();
    connect(&engine, &SearchEngine::resultsChanged, this, [this] {
        if (!m_refresh.isActive()) {
            m_refresh.start();
        }
    });
    connect(&engine, &SearchEngine::sourceFinished, this, &SearchPage::updateStatus);
    connect(&engine, &SearchEngine::finished, this, [this] {
        updateResults();
        const auto& finished = m_services.engine();
        if (m_services.settings().keepHistory && m_services.database() && finished.total() > 0) {
            if (const auto saved = m_services.database()->addSearch(m_current, int(finished.results().size())); saved) {
                emit historyChanged();
            }
        }
        if (m_services.settings().keepTorrents && m_services.database()) {
            QList<TorrentLink> torrents;
            for (const auto& result : finished.results()) {
                if (const auto torrent = Downloads::torrentOf(result)) {
                    torrents.append(*torrent);
                }
            }
            if (const auto kept = m_services.database()->addTorrents(torrents); !kept) {
                qWarning("%s", qPrintable(kept.error().message));
            }
        }
        rank();
    });
    if (m_services.settings().rememberFilters) {
        auto saved = SearchQuery::fromJson(QJsonDocument::fromJson(QSettings().value(QStringLiteral("filters")).toByteArray()).object());
        saved.text.clear();
        setQuery(saved);
    } else {
        setQuery({});
    }
    // Each change of a filter updates the buttons that display them.
    for (auto* edit : {m_extensions, m_excluded}) {
        connect(edit, &QLineEdit::editingFinished, this, &SearchPage::updateChips);
    }
    for (auto* box : {m_language, m_network, m_topic}) {
        connect(box, &QComboBox::currentIndexChanged, this, &SearchPage::updateChips);
    }
    for (auto* box : {m_useAfter, m_useBefore}) {
        connect(box, &QCheckBox::toggled, this, &SearchPage::updateChips);
    }
    connect(m_toggle, &QPushButton::toggled, this, &SearchPage::updateChips);
    m_plain->setChecked(m_services.settings().assistantStart);
    applySettings();
    updateMode();
    updateChips();
    updateStatus();
    updateDetails();
}

QWidget* SearchPage::createSearchBox()
{
    m_box = new QFrame;
    m_box->setObjectName(QStringLiteral("searchBox"));
    auto* line = new QHBoxLayout(m_box);
    line->setContentsMargins(8, 6, 6, 6);
    m_plain = new QPushButton(Theme::icon(QStringLiteral("assistant"), &Theme::Colors::accent), tr("Plain words"));
    m_plain->setObjectName(QStringLiteral("plainWords"));
    m_plain->setCheckable(true);
    m_plain->setToolTip(tr("Write a sentence. The assistant finds the words, the types, the formats, the sizes, the dates and the sources in it."));
    connect(m_plain, &QPushButton::toggled, this, &SearchPage::updateMode);
    m_text = new QLineEdit;
    m_text->setObjectName(QStringLiteral("searchText"));
    m_text->setClearButtonEnabled(true);
    m_text->installEventFilter(this);
    auto* completer = new QCompleter(new QStringListModel(this), this);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setMaxVisibleItems(8);
    m_text->setCompleter(completer);
    connect(m_text, &QLineEdit::returnPressed, this, &SearchPage::start);
    m_search = new QPushButton;
    m_search->setObjectName(QStringLiteral("searchButton"));
    m_search->setProperty("primary", true);
    connect(m_search, &QPushButton::clicked, this, [this] { isBusy() ? stop() : start(); });
    line->addWidget(m_plain);
    line->addWidget(m_text, 1);
    line->addWidget(m_search);
    return m_box;
}

bool SearchPage::eventFilter(QObject* object, QEvent* event)
{
    if (object == m_text && (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
        m_box->setProperty("active", event->type() == QEvent::FocusIn);
        m_box->style()->unpolish(m_box);
        m_box->style()->polish(m_box);
        if (event->type() == QEvent::FocusIn && m_services.database()) { // The previous searches are proposed.
            QStringList texts;
            for (const auto& entry : m_services.database()->history().value_or(QList<HistoryEntry>())) {
                texts.append(entry.query.request.isEmpty() ? entry.query.text : entry.query.request);
            }
            texts.removeDuplicates();
            static_cast<QStringListModel*>(m_text->completer()->model())->setStringList(texts);
        }
    }
    return QWidget::eventFilter(object, event);
}

QWidget* SearchPage::createResults()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto* tools = new QHBoxLayout;
    m_status = mutedLabel();
    m_status->setObjectName(QStringLiteral("muted"));
    m_progress = new QProgressBar;
    m_progress->setTextVisible(false);
    m_progress->setFixedWidth(120);
    m_within = new QLineEdit;
    m_within->setObjectName(QStringLiteral("within"));
    m_within->setPlaceholderText(tr("Filter the results"));
    m_within->setClearButtonEnabled(true);
    m_within->setMaximumWidth(200);
    connect(m_within, &QLineEdit::textChanged, this, &SearchPage::updateResults);
    m_sort = new QComboBox;
    m_sort->setObjectName(QStringLiteral("sort"));
    for (const auto& [value, label] : findSetting(QStringLiteral("sortBy"))->choices) {
        m_sort->addItem(Texts::setting(label), value);
    }
    connect(m_sort, &QComboBox::currentIndexChanged, this, &SearchPage::updateResults);
    tools->addWidget(m_status, 1);
    tools->addWidget(m_progress);
    tools->addWidget(m_within);
    tools->addWidget(m_sort);
    layout->addLayout(tools);

    m_results = new QTreeView;
    m_results->setObjectName(QStringLiteral("results"));
    m_results->setModel(&m_model);
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    m_results->header()->setStretchLastSection(false);
    m_results->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(ResultModel::Title, QHeaderView::Stretch);
    m_results->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_results, &QTreeView::activated, this, &SearchPage::openSelected);
    connect(m_results, &QTreeView::customContextMenuRequested, this, [this](const QPoint& position) {
        if (!selected()) {
            return;
        }
        QMenu menu;
        for (auto* button : std::as_const(m_actions)) {
            if (button->isEnabled()) {
                menu.addAction(button->icon(), button->text(), button, &QPushButton::click);
            }
        }
        menu.exec(m_results->viewport()->mapToGlobal(position));
    });
    auto* splitter = new QSplitter(Qt::Vertical);
    splitter->setHandleWidth(10);
    splitter->addWidget(m_results);
    splitter->addWidget(createDetails());
    splitter->setStretchFactor(0, 1);
    splitter->setChildrenCollapsible(false);
    splitter->setSizes({700, 150}); // The results come first; the details only need a few lines.
    layout->addWidget(splitter, 1);

    auto* bottom = new QHBoxLayout;
    m_more = new QPushButton(tr("More results"));
    m_more->setObjectName(QStringLiteral("moreButton"));
    m_more->setToolTip(tr("Asks each source for a longer list, and other computers of the Kad network."));
    connect(m_more, &QPushButton::clicked, this, [this] {
        SearchQuery more = m_current;
        ++more.more;
        launch(more);
    });
    m_clear = new QPushButton(tr("Clear the results"));
    m_clear->setObjectName(QStringLiteral("clearButton"));
    connect(m_clear, &QPushButton::clicked, this, [this] {
        stop();
        m_services.engine().clear();
        m_ranked.clear();
        m_within->clear();
        updateResults();
    });
    m_outcomes = new QPushButton(tr("Details of the sources"));
    connect(m_outcomes, &QPushButton::clicked, this, &SearchPage::showOutcomes);
    bottom->addWidget(selectionButtons(m_results));
    bottom->addStretch();
    bottom->addWidget(m_more);
    bottom->addWidget(m_clear);
    bottom->addWidget(m_outcomes);
    layout->addLayout(bottom);
    connect(m_results->selectionModel(), &QItemSelectionModel::selectionChanged, this, &SearchPage::updateDetails);
    return page;
}

QWidget* SearchPage::createFilters()
{
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("card"));
    auto* grid = new QGridLayout(card);
    grid->setHorizontalSpacing(12);
    grid->setContentsMargins(16, 14, 16, 14);
    m_extensions = new QLineEdit;
    m_extensions->setPlaceholderText(QStringLiteral("pdf, epub"));
    m_minSize = new SizeField;
    m_minSize->setObjectName(QStringLiteral("minSize"));
    m_maxSize = new SizeField;
    m_maxSize->setObjectName(QStringLiteral("maxSize"));
    m_minSources = new QSpinBox;
    m_minSources->setObjectName(QStringLiteral("minSources"));
    m_minSources->setRange(0, 100000);
    m_minSources->setSpecialValueText(QStringLiteral("—"));
    m_minSources->setToolTip(tr("Minimum number of computers that have the file, for the torrents and the eD2k and Kad networks."));
    m_network = new QComboBox;
    m_network->setObjectName(QStringLiteral("network"));
    m_network->addItem(tr("As in the settings"), QString());
    m_network->addItem(tr("Every network"), QStringLiteral("all"));
    m_network->addItem(tr("Local (connected server)"), QStringLiteral("local"));
    m_network->addItem(tr("Global (every server)"), QStringLiteral("global"));
    m_network->addItem(QStringLiteral("Kad"), QStringLiteral("kad"));
    auto* clear = new QPushButton(tr("Clear the fields"));
    clear->setObjectName(QStringLiteral("clearFields"));
    connect(clear, &QPushButton::clicked, this, [this] { setQuery({}); });
    m_excluded = new QLineEdit;
    m_excluded->setObjectName(QStringLiteral("excluded"));
    m_excluded->setPlaceholderText(tr("Words separated by commas"));
    m_useAfter = new QCheckBox(tr("After"));
    m_useBefore = new QCheckBox(tr("Before"));
    m_after = new QDateEdit(QDate::currentDate().addYears(-1));
    m_before = new QDateEdit(QDate::currentDate());
    for (const auto& [box, date] : {std::pair{m_useAfter, m_after}, std::pair{m_useBefore, m_before}}) {
        date->setCalendarPopup(true);
        date->setEnabled(false);
        connect(box, &QCheckBox::toggled, date, &QWidget::setEnabled);
    }
    m_language = new QComboBox;
    m_language->addItem(tr("Every language"), QString());
    for (const char* code : {"en", "fr", "de", "nl", "es", "it", "pt", "id", "zh", "ja", "ru", "ko"}) {
        const QString id = QString::fromLatin1(code);
        const QString name = QLocale(id).nativeLanguageName();
        m_language->addItem(name.isEmpty() ? id : name.at(0).toUpper() + name.mid(1), id);
    }
    const auto label = [](const QString& text) { return new QLabel(text); };
    grid->addWidget(label(tr("File extensions")), 0, 0);
    grid->addWidget(m_extensions, 0, 1);
    grid->addWidget(label(tr("Minimum size")), 0, 2);
    grid->addWidget(m_minSize, 0, 3);
    grid->addWidget(label(tr("Maximum size")), 0, 4);
    grid->addWidget(m_maxSize, 0, 5);
    grid->addWidget(label(tr("Language")), 1, 0);
    grid->addWidget(m_language, 1, 1);
    grid->addWidget(m_useAfter, 1, 2);
    grid->addWidget(m_after, 1, 3);
    grid->addWidget(m_useBefore, 1, 4);
    grid->addWidget(m_before, 1, 5);
    grid->addWidget(label(tr("eD2k and Kad")), 2, 0);
    grid->addWidget(m_network, 2, 1);
    grid->addWidget(label(tr("Availability")), 2, 2);
    grid->addWidget(m_minSources, 2, 3);
    grid->addWidget(label(tr("Without these words")), 2, 4);
    grid->addWidget(m_excluded, 2, 5);
    grid->addWidget(clear, 3, 5);
    for (const int column : {1, 3, 5}) {
        grid->setColumnStretch(column, 1);
    }
    return card;
}

QWidget* SearchPage::createDetails()
{
    m_details = new QFrame;
    m_details->setObjectName(QStringLiteral("card"));
    m_details->setMinimumHeight(150); // Else the layout reserves the height of a very narrow window.
    auto* layout = new QVBoxLayout(m_details);
    m_detailTitle = textLabel();
    m_detailTitle->setObjectName(QStringLiteral("cardTitle"));
    m_detailInfo = mutedLabel();
    m_detailText = textLabel();
    m_detailTorrent = textLabel();
    m_detailTorrent->setObjectName(QStringLiteral("torrentLink"));
    layout->addWidget(m_detailTitle);
    layout->addWidget(m_detailInfo);
    layout->addWidget(m_detailTorrent);
    layout->addWidget(m_detailText);
    layout->addStretch();
    auto* row = new QHBoxLayout;
    auto* buttons = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(buttons, 1);
    m_download = iconButton(QStringLiteral("download"), tr("Download"), this, [this] { downloadSelected(); });
    m_actions = {iconButton(QStringLiteral("open"), tr("Open"), this, [this] { openSelected(); }), m_download,
                 iconButton(QStringLiteral("copy"), tr("Copy the link"), this, [this] { copySelected(); }),
                 iconButton(QStringLiteral("star"), tr("Add to favorites"), this, [this] { addFavorite(); })};
    m_copyTorrent = iconButton(QStringLiteral("copy"), tr("Copy the torrent link"), this, [this] {
        QStringList links;
        for (const auto& result : selection()) {
            if (const auto torrent = Downloads::torrentOf(result)) {
                links.append((torrent->magnet.isEmpty() ? torrent->link : torrent->magnet).toString(QUrl::FullyEncoded));
            }
        }
        QApplication::clipboard()->setText(links.join(u'\n'));
        m_status->setText(tr("Link copied."));
    });
    m_copyTorrent->setObjectName(QStringLiteral("copyTorrent"));
    m_actions.append(m_copyTorrent);
    for (auto* button : std::as_const(m_actions)) {
        buttons->addWidget(button);
    }
    layout->addLayout(row);
    return m_details;
}

void SearchPage::focusSearch()
{
    m_text->setFocus();
    m_text->selectAll();
}

void SearchPage::applySettings()
{
    m_details->setVisible(m_services.settings().showSummaries);
    m_families->refresh();
    updateMode();
}

void SearchPage::updateMode()
{
    m_text->setPlaceholderText(m_plain->isChecked() ? tr("For example: free novels by Jules Verne in epub, less than 5 MB")
                                                    : tr("Search audio, video, archives, applications and documents"));
}

bool SearchPage::isBusy() const
{
    return m_understanding || m_choosing || m_services.engine().isRunning();
}

SearchQuery SearchPage::query() const
{
    static const QRegularExpression separators(QStringLiteral("[\\s,;.*]+"));
    SearchQuery query;
    query.text = m_text->text().simplified();
    for (int i = 0; i < m_categories.size(); ++i) {
        query.categories.setFlag(allCategories()[i], m_categories[i]->isChecked());
    }
    query.groups = m_families->selected();
    query.topic = m_topic->currentData().toString();
    query.extensions = m_extensions->text().toLower().split(separators, Qt::SkipEmptyParts);
    query.minSize = m_minSize->bytes();
    query.maxSize = m_maxSize->bytes();
    if (query.maxSize && query.minSize > query.maxSize) {
        std::swap(query.minSize, query.maxSize);
    }
    query.minSources = m_minSources->value();
    query.network = m_network->currentData().toString();
    query.after = m_useAfter->isChecked() ? m_after->date() : QDate();
    query.before = m_useBefore->isChecked() ? m_before->date() : QDate();
    query.language = m_language->currentData().toString();
    for (const auto& word : m_excluded->text().split(u',', Qt::SkipEmptyParts)) {
        if (!word.trimmed().isEmpty()) {
            query.excluded.append(word.trimmed());
        }
    }
    query.sortBy = m_sort->currentData().toString();
    return query;
}

void SearchPage::setQuery(const SearchQuery& query)
{
    m_text->setText(query.request.isEmpty() ? query.text : query.request);
    for (int i = 0; i < m_categories.size(); ++i) {
        m_categories[i]->setChecked(query.categories.testFlag(allCategories()[i]));
    }
    m_families->setSelected(query.groups);
    m_topic->setCurrentIndex(std::max(0, m_topic->findData(query.topic)));
    m_extensions->setText(query.extensions.join(QLatin1String(", ")));
    m_minSize->setBytes(query.minSize);
    m_maxSize->setBytes(query.maxSize);
    m_minSources->setValue(query.minSources);
    m_network->setCurrentIndex(std::max(0, m_network->findData(query.network)));
    m_useAfter->setChecked(query.after.isValid());
    m_useBefore->setChecked(query.before.isValid());
    if (query.after.isValid()) {
        m_after->setDate(query.after);
    }
    if (query.before.isValid()) {
        m_before->setDate(query.before);
    }
    m_language->setCurrentIndex(std::max(0, m_language->findData(query.language)));
    m_excluded->setText(query.excluded.join(QLatin1String(", ")));
    m_sort->setCurrentIndex(std::max(0, m_sort->findData(query.sortBy.isEmpty() ? m_services.settings().sortBy : query.sortBy)));
    updateChips();
}

void SearchPage::updateChips()
{
    while (auto* item = m_chips->layout()->takeAt(0)) {
        item->widget()->deleteLater(); // It can be the sender of the signal.
        delete item;
    }
    const auto add = [this](const QString& text, std::function<void()> remove) {
        auto* chip = new QPushButton(Theme::icon(QStringLiteral("close"), &Theme::Colors::accent), text);
        chip->setProperty("chip", QStringLiteral("active"));
        chip->setToolTip(tr("Remove this filter"));
        chip->setIconSize({12, 12});
        connect(chip, &QPushButton::clicked, this, [this, remove = std::move(remove)] {
            remove();
            updateChips();
        });
        m_chips->layout()->addWidget(chip);
    };
    const SearchQuery now = query();
    const QLocale locale;
    if (!now.topic.isEmpty()) {
        add(m_topic->currentText(), [this] { m_topic->setCurrentIndex(0); });
    }
    if (!now.extensions.isEmpty()) {
        add(now.extensions.join(QLatin1String(", ")).toUpper(), [this] { m_extensions->clear(); });
    }
    if (now.minSize > 0) {
        add(QStringLiteral("≥ ") + formatSize(now.minSize), [this] { m_minSize->setBytes(0); });
    }
    if (now.maxSize > 0) {
        add(QStringLiteral("≤ ") + formatSize(now.maxSize), [this] { m_maxSize->setBytes(0); });
    }
    if (now.after.isValid()) {
        add(tr("After") + u' ' + locale.toString(now.after, QLocale::ShortFormat), [this] { m_useAfter->setChecked(false); });
    }
    if (now.before.isValid()) {
        add(tr("Before") + u' ' + locale.toString(now.before, QLocale::ShortFormat), [this] { m_useBefore->setChecked(false); });
    }
    if (!now.language.isEmpty()) {
        add(m_language->currentText(), [this] { m_language->setCurrentIndex(0); });
    }
    if (!now.network.isEmpty()) {
        add(m_network->currentText(), [this] { m_network->setCurrentIndex(0); });
    }
    if (now.minSources > 0) {
        add(tr("Availability") + QStringLiteral(" ≥ %1").arg(now.minSources), [this] { m_minSources->setValue(0); });
    }
    if (!now.excluded.isEmpty()) {
        add(QStringLiteral("− ") + now.excluded.join(QLatin1String(", ")), [this] { m_excluded->clear(); });
    }
    const int count = m_chips->layout()->count();
    m_toggle->setText(count > 0 ? tr("Filters") + QStringLiteral(" (%1)").arg(count) : tr("Filters"));
    m_chips->setVisible(count > 0 && !m_toggle->isChecked()); // The open form already shows them.
}

void SearchPage::saveFilters() const
{
    auto filters = query();
    filters.text.clear();
    QSettings().setValue(QStringLiteral("filters"), QJsonDocument(filters.toJson()).toJson(QJsonDocument::Compact));
}

void SearchPage::run(const SearchQuery& query)
{
    m_plain->setChecked(!query.request.isEmpty());
    setQuery(query);
    // The criteria of a sentence of the history are already known.
    query.request.isEmpty() ? start() : launch(query);
}

void SearchPage::start()
{
    if (m_text->text().simplified().isEmpty() || !m_families->allowSelected()) {
        return;
    }
    if (m_plain->isChecked()) {
        understand();
    } else {
        m_byModel = false;
        launch(query());
    }
}

void SearchPage::stop()
{
    m_thinking.request_stop();
    m_understanding = m_choosing = false;
    m_services.engine().cancel();
    updateStatus();
}

void SearchPage::understand()
{
    stop();
    m_thinking = std::stop_source();
    m_understanding = true;
    m_stack->setCurrentIndex(1);
    updateStatus();
    const QString sentence = m_text->text().simplified();
    runAsync(this, [assistant = m_services.assistant(), sentence, token = m_thinking.get_token()] { return assistant.understand(sentence, token); },
             [this, token = m_thinking.get_token()](const SearchPlan& plan) {
                 if (token.stop_requested()) {
                     return;
                 }
                 m_understanding = false;
                 SearchQuery wanted = plan.query;
                 // The families that the user chose before the sentence stay.
                 if (const auto chosen = m_families->selected(); wanted.groups.isEmpty() && chosen != m_plannedGroups) {
                     wanted.groups = chosen;
                 } else {
                     m_plannedGroups = wanted.groups;
                 }
                 setQuery(wanted);
                 if (!m_families->allowSelected()) {
                     updateStatus();
                     return;
                 }
                 m_byModel = plan.byModel;
                 launch(wanted);
             });
}

void SearchPage::rank()
{
    const auto& engine = m_services.engine();
    const auto assistant = m_services.assistant();
    if (m_current.request.isEmpty() || !m_byModel || !m_services.settings().assistantRank || !assistant.canRank() || engine.isRunning() ||
        m_model.rowCount() < 2) {
        return;
    }
    m_thinking = std::stop_source();
    m_choosing = true;
    updateStatus();
    runAsync(this, [assistant, query = m_current, results = engine.results(), token = m_thinking.get_token()] { return assistant.rank(query, results, token); },
             [this, token = m_thinking.get_token()](const Result<QList<SearchResult>>& ranked) {
                 if (token.stop_requested()) {
                     return;
                 }
                 m_choosing = false;
                 if (ranked) {
                     m_ranked = *ranked;
                 }
                 updateResults();
             });
}

void SearchPage::launch(const SearchQuery& query)
{
    m_thinking.request_stop();
    m_understanding = m_choosing = false;
    m_ranked.clear();
    m_services.search(query); // Ends the previous search, which still uses m_current.
    m_current = query;
    m_stack->setCurrentIndex(1);
    m_hero->hide();
    updateChips();
    updateStatus();
}

const SearchResult* SearchPage::selected() const
{
    const auto* selection = m_results->selectionModel();
    if (!selection->hasSelection()) {
        return nullptr;
    }
    // After "Select all" on a new list, no row is the current one.
    const QModelIndex current = m_results->currentIndex();
    return m_model.result(selection->isSelected(current) ? current : selection->selectedRows().first());
}

QList<SearchResult> SearchPage::selection() const
{
    auto rows = m_results->selectionModel()->selectedRows();
    std::ranges::sort(rows, {}, &QModelIndex::row);
    QList<SearchResult> results;
    for (const auto& row : std::as_const(rows)) {
        results.append(*m_model.result(row));
    }
    return results;
}

void SearchPage::updateResults()
{
    const QUrl current = selected() ? selected()->url : QUrl();
    QSet<QUrl> chosen;
    for (const auto& result : selection()) {
        chosen.insert(result.url);
    }
    const int scroll = m_results->verticalScrollBar()->value();
    auto results = m_ranked.isEmpty() ? m_services.engine().results() : m_ranked;
    const QString order = m_sort->currentData().toString();
    if (m_ranked.isEmpty() || order != QLatin1String("relevance")) { // Else the order of the assistant.
        sortResults(results, order);
    }
    if (const QString text = m_within->text().trimmed(); !text.isEmpty()) {
        results.removeIf([&text](const SearchResult& result) {
            return !(result.title + u' ' + result.author + u' ' + result.sourceName + u' ' + result.formats.join(u' ')).contains(text, Qt::CaseInsensitive);
        });
    }
    m_model.setResults(std::move(results));
    // The identifier only helps on the networks where the names are not reliable.
    m_results->setColumnHidden(ResultModel::FileId, !m_model.contains(QStringLiteral("ed2k")));
    // The model was replaced: the selection is found again by the addresses.
    auto* selecting = m_results->selectionModel();
    for (int row = 0; !chosen.isEmpty() && row < m_model.rowCount(); ++row) {
        const QModelIndex index = m_model.index(row, 0);
        const QUrl& url = m_model.result(index)->url;
        if (url == current) {
            selecting->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
        }
        if (chosen.contains(url)) {
            selecting->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }
    m_results->verticalScrollBar()->setValue(scroll);
    updateDetails();
    updateStatus();
}

void SearchPage::updateStatus()
{
    const auto& engine = m_services.engine();
    const auto& outcomes = engine.outcomes();
    const auto failures = std::ranges::count_if(outcomes, [](const auto& outcome) { return outcome.error.has_value(); });
    const bool idle = engine.total() == 0 && !isBusy();
    m_stack->setCurrentIndex(idle && m_text->text().isEmpty() ? 0 : m_stack->currentIndex());
    m_hero->setVisible(m_stack->currentIndex() == 0);
    m_search->setText(isBusy() ? tr("Stop") : tr("Find"));
    m_progress->setVisible(engine.isRunning());
    m_progress->setMaximum(std::max(1, engine.total()));
    m_progress->setValue(int(outcomes.size()));
    m_outcomes->setVisible(!outcomes.isEmpty());
    m_more->setVisible(!engine.isRunning() && m_model.rowCount() > 0 && m_current.more < 5);
    m_clear->setVisible(!engine.isRunning() && !outcomes.isEmpty());
    QString text;
    if (m_understanding) {
        text = tr("The assistant reads your sentence…");
    } else if (engine.total() > 0) {
        text = tr("%1 results. Sources: %2 of %3.").arg(m_model.rowCount()).arg(outcomes.size()).arg(engine.total());
        if (failures > 0) {
            text += u' ' + tr("Failures: %1.").arg(failures);
        }
    } else if (!m_text->text().isEmpty() && !engine.isRunning()) {
        text = tr("No enabled source matches these filters.");
    }
    if (m_choosing) {
        text += u' ' + tr("The assistant chooses the best results…");
    } else if (!m_current.request.isEmpty() && engine.total() > 0) {
        text += u' ' + (m_byModel ? tr("Words: %1.") : tr("Words: %1 (simple rules, without a model).")).arg(m_current.text);
    }
    m_status->setText(text);
}

void SearchPage::updateDetails()
{
    const auto* result = selected();
    for (auto* button : std::as_const(m_actions)) {
        button->setEnabled(result);
    }
    const auto torrent = result ? Downloads::torrentOf(*result) : std::nullopt;
    QStringList links;
    if (torrent) {
        links.append(torrent->link.toString(QUrl::FullyEncoded).left(300));
        if (!torrent->magnet.isEmpty() && torrent->magnet != torrent->link) {
            links.append(torrent->magnet.toString(QUrl::FullyEncoded).left(300));
        }
        if (torrent->link == result->url) {
            links.removeFirst(); // Already displayed above.
        }
    }
    m_detailTorrent->setText(links.isEmpty() ? QString() : tr("Torrent: %1").arg(links.join(u'\n')));
    m_detailTorrent->setVisible(!links.isEmpty());
    m_copyTorrent->setVisible(torrent.has_value());
    if (!result) {
        m_detailTitle->setText(tr("Select a result to see its description."));
        m_detailInfo->clear();
        m_detailText->clear();
        return;
    }
    const Source* source = m_services.sources().find(result->sourceId);
    QStringList info{QStringList(result->sourceName) + result->alsoIn};
    info = {info.join(QLatin1String(", "))};
    for (const auto& part : {result->author, formatSize(result->size), result->formats.join(QLatin1String(", ")).toUpper(),
                             source ? Texts::rights(source->rights) : QString(),
                             result->reason.isEmpty() ? QString() : tr("Chosen by the assistant: %1").arg(result->reason)}) {
        if (!part.isEmpty()) {
            info.append(part);
        }
    }
    m_detailTitle->setText(result->title);
    m_detailInfo->setText(info.join(QStringLiteral("  ·  ")) + u'\n' + (result->url.scheme() == QLatin1String("ed2k") ? linkText(result->url) : result->url.toDisplayString()).left(300));
    m_detailText->setText(result->summary.left(400));
    const QString scheme = result->url.scheme();
    const auto chosen = selection();
    m_actions[0]->setEnabled(chosen.size() == 1 && (scheme.startsWith(QLatin1String("http")) || isCapsule(result->url)));
    m_download->setEnabled(std::ranges::any_of(chosen, [](const SearchResult& each) { return !Downloads::linkOf(each).isEmpty(); }));
}

void SearchPage::openSelected()
{
    const auto* result = selected();
    if (!result) {
        return;
    }
    if (NetworkReader::open(this, m_services, result->url)) {
        return;
    }
    if (!result->url.scheme().startsWith(QLatin1String("http"))) { // A magnet or eD2k link has no page.
        downloadSelected();
        return;
    }
    const QUrl url = result->url;
    const Settings settings = m_services.settings();
    const Source* source = m_services.sources().find(result->sourceId);
    QStringList warnings;
    if (settings.confirmUnverified && source && source->rights == QLatin1String("unverified")) {
        warnings.append(tr("Nobody verified that this source has the right to distribute its content."));
    }
    if (settings.confirmUnencrypted && url.scheme() == QLatin1String("http")) {
        warnings.append(tr("The connection to this site is not encrypted."));
    }
    if (!warnings.isEmpty() && !confirm(this, tr("Open %1?").arg(url.host()), warnings.join(u'\n'))) {
        return;
    }
    if (!QDesktopServices::openUrl(url)) {
        showError(this, tr("No program can open this link."));
    }
}

void SearchPage::downloadSelected()
{
    QList<DownloadRequest> requests;
    for (const auto& result : selection()) {
        if (const QUrl link = Downloads::linkOf(result); !link.isEmpty()) {
            requests.append({link, result.title});
        }
    }
    if (requests.isEmpty()) {
        return;
    }
    m_status->setText(tr("Adding the download…"));
    startDownloads(this, m_services, requests, [this](const Status& status) {
        if (status) {
            m_status->setText(tr("The download has started. Follow it on the page Transfers."));
        } else {
            m_status->clear();
            showError(this, Texts::error(status.error()));
        }
    });
}

void SearchPage::copySelected()
{
    QStringList links;
    for (const auto& result : selection()) {
        links.append(linkText(result.url));
    }
    if (!links.isEmpty()) {
        QApplication::clipboard()->setText(links.join(u'\n'));
        m_status->setText(tr("Link copied."));
    }
}

void SearchPage::addFavorite()
{
    if (!m_services.database()) {
        return;
    }
    for (const auto& result : selection()) {
        if (const auto added = m_services.database()->addFavorite(result); !added) {
            showError(this, Texts::error(added.error()));
            return;
        }
    }
    m_status->setText(tr("Added to the favorites."));
    emit favoritesChanged();
}

void SearchPage::showOutcomes()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Details of the sources"));
    dialog.resize(760, 420);
    auto* layout = new QVBoxLayout(&dialog);
    auto* list = columnList({tr("Source"), tr("Results"), tr("Time"), tr("Problem")});
    for (const auto& outcome : m_services.engine().outcomes()) {
        const QString problem = outcome.error ? Texts::error(*outcome.error) : QString();
        addRow(list, {outcome.name, QString::number(outcome.results), QStringLiteral("%1 ms").arg(outcome.milliseconds), problem})
            ->setToolTip(3, problem.toHtmlEscaped());
    }
    list->header()->setSectionResizeMode(3, QHeaderView::Interactive);
    list->setColumnWidth(3, 340);
    layout->addWidget(list);
    auto* row = new QHBoxLayout;
    auto* actions = new FlowLayout(8); // On two lines in a small window.
    row->addLayout(actions, 1);
    actions->addWidget(iconButton(QStringLiteral("copy"), tr("Copy the selection"), &dialog, [list] {
        QStringList lines;
        for (const auto* item : list->selectedItems()) {
            lines.append(QStringList{item->text(0), item->text(1), item->text(2), item->text(3)}.join(u'\t'));
        }
        QApplication::clipboard()->setText(lines.join(u'\n'));
    }));
    row->addWidget(selectionButtons(list));
    layout->addLayout(row);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace mse
