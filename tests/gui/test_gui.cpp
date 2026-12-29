#include "Demo.h"
#include "gui/Languages.h"
#include "gui/MainWindow.h"
#include "gui/ResultModel.h"
#include "gui/SingleInstance.h"
#include "gui/Texts.h"
#include "gui/Theme.h"
#include "gui/dialogs/AboutDialog.h"
#include "gui/dialogs/BookWindow.h"
#include "gui/dialogs/CheckDialog.h"
#include "gui/dialogs/ModelDialog.h"
#include "gui/dialogs/NetworkReader.h"
#include "gui/dialogs/SourceDialogs.h"
#include "gui/Downloading.h"
#include "gui/pages/LibraryPage.h"
#include "gui/pages/SearchPage.h"
#include "gui/pages/AccountsPanel.h"
#include "gui/pages/AgentsPanel.h"
#include "gui/pages/ModelsPanel.h"
#include "gui/pages/SettingsPage.h"
#include "gui/pages/SourcesPage.h"
#include "gui/pages/TrafficPage.h"
#include "gui/pages/TransfersPage.h"
#include "gui/widgets/RecentSearches.h"
#include "gui/widgets/SourceTree.h"
#include "gui/widgets/StatusPanel.h"
#include "gui/widgets/Switch.h"
#include "gui/widgets/Widgets.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidgetItemIterator>

#include <cmath>

using namespace ::testing;
using namespace mse;
using namespace mse::testing_support;

namespace {

/// Receives the addresses instead of the browser of the user.
class UrlCatcher : public QObject
{
    Q_OBJECT

public:
    UrlCatcher()
    {
        for (const char* scheme : {"http", "https"}) {
            QDesktopServices::setUrlHandler(QLatin1String(scheme), this, "open");
        }
    }
    ~UrlCatcher() override
    {
        for (const char* scheme : {"http", "https"}) {
            QDesktopServices::unsetUrlHandler(QLatin1String(scheme));
        }
    }
    QList<QUrl> urls;

public slots:
    void open(const QUrl& url) { urls.append(url); }
};

class GuiTest : public Test
{
protected:
    void SetUp() override
    {
        Languages::apply(QStringLiteral("en"));
        QSettings().clear();
    }
    template <typename T> static T* child(QWidget& parent, const char* name)
    {
        T* widget = parent.findChild<T*>(QLatin1String(name));
        EXPECT_NE(widget, nullptr) << name;
        return widget;
    }
    static QPushButton* button(QWidget& parent, const char* text)
    {
        for (auto* candidate : parent.findChildren<QPushButton*>()) {
            if (candidate->text() == QLatin1String(text)) {
                return candidate;
            }
        }
        ADD_FAILURE() << "no button " << text;
        return nullptr;
    }
    /// Answers the next message box.
    static void answer(QMessageBox::StandardButton choice, QString* text = nullptr)
    {
        QTimer::singleShot(0, qApp, [choice, text] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(box, nullptr) << "no message is displayed";
            if (text) {
                *text = box->text() + u'\n' + box->informativeText();
            }
            box->button(choice)->click();
        });
    }
    void search(SearchPage& page, const char* text = "jules verne")
    {
        SearchQuery query;
        query.text = QLatin1String(text);
        QSignalSpy finished(&demo.services->engine(), &SearchEngine::finished);
        page.run(query);
        ASSERT_TRUE(finished.wait(5000));
    }
    static void select(SearchPage& page, const char* title)
    {
        auto* table = child<QTreeView>(page, "results");
        for (int row = 0; row < table->model()->rowCount(); ++row) {
            const auto index = table->model()->index(row, 0);
            if (index.data().toString() == QLatin1String(title)) {
                table->setCurrentIndex(index);
                return;
            }
        }
        ADD_FAILURE() << "no result " << title;
    }

    Demo demo;
};

} // namespace

// ---- Theme and languages ------------------------------------------------------------------------------------

TEST(ThemeTest, EveryIconHasADrawing)
{
    for (const char* name : {"search", "sources", "transfers", "library", "settings", "about", "refresh", "add", "remove", "edit",
                             "key", "download", "folder", "open", "copy", "star", "filter", "domain", "pause", "play", "network",
                             "assistant", "agent", "torrent", "emule", "onion", "shield", "close", "stop", "audio", "video", "archive", "application", "document"}) {
        const auto image = Theme::icon(QLatin1String(name)).pixmap(24, 24).toImage();
        bool drawn = false;
        for (int x = 0; x < image.width(); ++x) {
            for (int y = 0; y < image.height(); ++y) {
                drawn = drawn || image.pixelColor(x, y).alpha() > 0;
            }
        }
        EXPECT_TRUE(drawn) << name;
    }
}

/// WCAG contrast of the texts on the cards.
TEST(ThemeTest, TheColorsAreReadable)
{
    const auto luminance = [](const QColor& color) {
        const auto channel = [](double value) { return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4); };
        return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
    };
    const auto contrast = [&](const QColor& a, const QColor& b) {
        const auto [low, high] = std::minmax({luminance(a), luminance(b)});
        return (high + 0.05) / (low + 0.05);
    };
    for (const char* mode : {"dark", "light"}) {
        Theme::apply(*qApp, QLatin1String(mode), 100, false);
        const auto& colors = Theme::colors();
        for (const auto& color : {colors.text, colors.muted, colors.error}) {
            EXPECT_GE(contrast(color, colors.surface), 4.5) << color.name().toStdString();
            EXPECT_GE(contrast(color, colors.window), 4.5) << color.name().toStdString();
        }
        EXPECT_GE(contrast(colors.accentText, colors.accent), 4.5);
    }
}

TEST(ThemeTest, TheTextSizeIsNotCumulative)
{
    Theme::apply(*qApp, QStringLiteral("light"), 100, false);
    const double normal = QApplication::font().pointSizeF();
    for (int i = 0; i < 2; ++i) {
        Theme::apply(*qApp, QStringLiteral("light"), 150, true);
        EXPECT_NEAR(QApplication::font().pointSizeF(), normal * 1.5, 0.1);
    }
    Theme::apply(*qApp, QStringLiteral("light"), 100, false);
    EXPECT_NEAR(QApplication::font().pointSizeF(), normal, 0.1);
}

TEST(LanguagesTest, TheSettingAndTheTranslationsAgree)
{
    ASSERT_EQ(Languages::all().size(), 12);
    const auto& choices = findSetting(QStringLiteral("language"))->choices;
    for (qsizetype i = 0; i < choices.size(); ++i) {
        EXPECT_EQ(choices[i].first, Languages::all()[i].code);
    }
    Languages::apply(QStringLiteral("xx"));
    EXPECT_EQ(Languages::current(), QStringLiteral("en"));
}

class LanguageTest : public TestWithParam<int>
{
protected:
    void TearDown() override { Languages::apply(QStringLiteral("en")); }
};

TEST_P(LanguageTest, TheInterfaceIsTranslated)
{
    const auto texts = [] {
        QStringList list{Texts::group(SourceGroup::Web), Texts::group(SourceGroup::Ebook), Texts::rights(QStringLiteral("open"))};
        for (const auto& descriptor : settingDescriptors()) {
            if (*descriptor.help) {
                list.append(Texts::setting(descriptor.help));
            }
        }
        return list;
    };
    const auto english = texts();
    Languages::apply(Languages::all().at(GetParam()).code);
    const auto translated = texts();
    for (int i = 0; i < english.size(); ++i) {
        EXPECT_NE(english[i], translated[i]);
        EXPECT_FALSE(translated[i].isEmpty());
    }
}

TEST_P(LanguageTest, TheWindowFitsInASmallScreen)
{
    Languages::apply(Languages::all().at(GetParam()).code);
    Demo demo;
    MainWindow window(*demo.services);
    window.resize(1024, 700);
    window.show();
    for (const char* page : {"search", "sources", "transfers", "library", "traffic", "settings"}) {
        window.showPage(QLatin1String(page));
        QTest::qWait(10);
        EXPECT_LE(window.width(), 1024) << page;
        EXPECT_LE(window.minimumSizeHint().width(), 1024) << page;
    }
}
INSTANTIATE_TEST_SUITE_P(All, LanguageTest, Range(1, 12), [](const TestParamInfo<int>& item) {
    return Languages::all().at(item.param).code.toStdString();
});

// ---- Main window and About ----------------------------------------------------------------------------------

TEST_F(GuiTest, TheAboutButtonShowsTheProject)
{
    MainWindow window(*demo.services);
    window.show();
    QStringList texts;
    UrlCatcher browser;
    QTimer::singleShot(50, qApp, [&] {
        auto* dialog = qobject_cast<AboutDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        for (const auto* label : dialog->findChildren<QLabel*>()) {
            texts.append(label->text());
        }
        child<QPushButton>(*dialog, "projectButton")->click();
        dialog->close();
    });
    child<QPushButton>(window, "aboutButton")->click();
    const QString address = QStringLiteral("https://github.com/thierryg/meta-search-engine");
    EXPECT_TRUE(texts.join(u'\n').contains(address));
    EXPECT_TRUE(texts.join(u'\n').contains(QStringLiteral(MSE_VERSION)));
    EXPECT_EQ(browser.urls, QList<QUrl>{QUrl(address)});
}

TEST_F(GuiTest, ShortcutsAndStartPage)
{
    demo.change([](Settings& s) { s.startPage = QStringLiteral("sources"); });
    MainWindow window(*demo.services);
    window.show();
    auto* navigation = child<QListWidget>(window, "navigation");
    EXPECT_EQ(navigation->currentRow(), 1);
    QApplication::setActiveWindow(&window); // The offscreen platform has no window manager.
    QTest::keyClick(&window, Qt::Key_5, Qt::ControlModifier);
    EXPECT_EQ(navigation->currentRow(), 4);
    QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
    EXPECT_EQ(navigation->currentRow(), 0);
}

TEST_F(GuiTest, ClosingHonorsThePrivacySettings)
{
    demo.change([](Settings& s) {
        s.clearHistoryOnExit = true;
        s.rememberFilters = false;
    });
    MainWindow window(*demo.services);
    window.show();
    search(window.searchPage());
    EXPECT_EQ(demo.services->database()->history()->size(), 1);
    window.close();
    EXPECT_TRUE(demo.services->database()->history()->isEmpty());
    EXPECT_FALSE(QSettings().contains(QStringLiteral("filters")));
}

// ---- Search -------------------------------------------------------------------------------------------------

TEST_F(GuiTest, ASearchShowsMergedResults)
{
    SearchPage page(*demo.services);
    page.resize(1000, 700);
    page.show();
    QSignalSpy history(&page, &SearchPage::historyChanged);
    search(page);
    EXPECT_EQ(child<QTreeView>(page, "results")->model()->rowCount(), 7); // Eight answers, one of them twice.
    EXPECT_EQ(history.count(), 1);
    EXPECT_EQ(demo.services->database()->history()->first().results, 7);
    QStringList texts;
    for (const auto* label : page.findChildren<QLabel*>()) {
        texts.append(label->text());
    }
    EXPECT_TRUE(texts.contains(QStringLiteral("7 results. Sources: 5 of 5. Failures: 1.")));
}

TEST_F(GuiTest, TheHistoryIsOptional)
{
    demo.change([](Settings& s) { s.keepHistory = false; });
    SearchPage page(*demo.services);
    search(page);
    EXPECT_TRUE(demo.services->database()->history()->isEmpty());
}

TEST_F(GuiTest, TheFormBuildsTheQuery)
{
    SearchPage page(*demo.services);
    child<QLineEdit>(page, "searchText")->setText(QStringLiteral("  a   b "));
    button(page, "Audio")->click();
    button(page, "Documents")->click();
    const auto fields = page.findChildren<QLineEdit*>();
    const auto field = [&fields](const char* hint) {
        return *std::ranges::find(fields, QLatin1String(hint), &QLineEdit::placeholderText);
    };
    field("pdf, epub")->setText(QStringLiteral(".PDF; *.epub"));
    child<SizeField>(page, "minSize")->setBytes(1024);
    const auto query = page.query();
    EXPECT_EQ(query.text, QStringLiteral("a b"));
    EXPECT_EQ(query.categories, Category::Audio | Category::Document);
    EXPECT_EQ(query.extensions, QStringList({QStringLiteral("pdf"), QStringLiteral("epub")}));
    EXPECT_EQ(query.minSize, 1024);
    EXPECT_FALSE(query.after.isValid());
    page.saveFilters();
    SearchPage again(*demo.services);
    EXPECT_EQ(again.query().categories, query.categories);
    EXPECT_EQ(again.query().minSize, 1024);
    EXPECT_EQ(again.query().text, QString()); // The words are not remembered.
    child<SizeField>(page, "maxSize")->setBytes(100); // Reversed by mistake.
    EXPECT_EQ(page.query().minSize, 100);
    EXPECT_EQ(page.query().maxSize, 1024);
}

TEST_F(GuiTest, ASubjectUsesItsDisabledSources)
{
    Source engine = *demo.services->sources().find(QStringLiteral("demo-library"));
    engine.id = QStringLiteral("demo-medicine");
    engine.name = QStringLiteral("Medical search");
    engine.kind = SourceKind::Link;
    engine.url = QStringLiteral("https://medicine.example.org/?q={query}");
    engine.topic = QStringLiteral("medicine");
    engine.enabled = false;
    ASSERT_TRUE(demo.services->sources().save(engine));
    SearchPage page(*demo.services);
    page.show();
    child<QLineEdit>(page, "searchText")->setText(QStringLiteral("aspirin"));
    auto* topic = child<QComboBox>(page, "topic");
    EXPECT_EQ(topic->count(), allTopics().size() + 1);
    topic->setCurrentIndex(topic->findData(QStringLiteral("medicine")));
    QSignalSpy finished(&demo.services->engine(), &SearchEngine::finished);
    child<QPushButton>(page, "searchButton")->click();
    ASSERT_TRUE(finished.wait(5000));
    QStringList names;
    for (const auto& result : demo.services->engine().results()) {
        names.append(result.sourceName);
    }
    EXPECT_TRUE(names.contains(QStringLiteral("Medical search"))) << names.join(u',').toStdString();
    EXPECT_FALSE(names.contains(QStringLiteral("Demo library")));
}

TEST_F(GuiTest, OpeningARiskyLinkNeedsAConfirmation)
{
    SearchPage page(*demo.services);
    page.show();
    search(page);
    UrlCatcher browser;
    select(page, "Journey to the Center of the Earth");
    button(page, "Open")->click();
    ASSERT_EQ(browser.urls.size(), 1);
    select(page, "nautilus-simulator"); // Unverified rights and no encryption.
    QString message;
    answer(QMessageBox::Cancel, &message);
    button(page, "Open")->click();
    EXPECT_EQ(browser.urls.size(), 1);
    EXPECT_TRUE(message.contains(QLatin1String("not encrypted")));
    EXPECT_TRUE(message.contains(QLatin1String("right to distribute")));
    demo.change([](Settings& s) { s.confirmUnverified = s.confirmUnencrypted = false; });
    button(page, "Open")->click();
    EXPECT_EQ(browser.urls.size(), 2);
}

TEST_F(GuiTest, AnOnionPageIsReadInTheProgram)
{
    const QByteArray url = QByteArray("http://") + kOnion + "/page";
    demo.network->answers[QStringLiteral("https://demo-library.example.org/")].body = R"([{"t": "Hidden", "u": ")" + url + "\"}]";
    demo.network->answers[QString::fromLatin1(url)] = {200, {}, {}, "<script>bad()</script><img src='http://x.org/t.png'><h1>Welcome</h1><a href='/next'>Next</a>"};
    demo.network->answers[QStringLiteral("http://%1/next").arg(QLatin1String(kOnion))] = {200, {}, {}, "<p>Second page</p>"};
    SearchPage page(*demo.services);
    page.show();
    search(page);
    select(page, "Hidden");
    UrlCatcher browser;
    answer(QMessageBox::Cancel);
    button(page, "Open")->click(); // Tor is refused.
    EXPECT_FALSE(demo.services->settings().torEnabled);
    EXPECT_EQ(page.findChild<NetworkReader*>(), nullptr);
    answer(QMessageBox::Yes);
    button(page, "Open")->click();
    EXPECT_TRUE(demo.services->settings().torEnabled);
    auto* reader = page.findChild<NetworkReader*>();
    ASSERT_NE(reader, nullptr);
    auto* text = child<QTextBrowser>(*reader, "page");
    ASSERT_TRUE(QTest::qWaitFor([text] { return text->toPlainText().contains(QLatin1String("Welcome")); }, 20000));
    EXPECT_FALSE(text->toPlainText().contains(QLatin1String("bad")));
    EXPECT_TRUE(demo.network->requests.last().viaTor);
    emit text->anchorClicked(QUrl(QStringLiteral("/next")));
    ASSERT_TRUE(QTest::qWaitFor([text] { return text->toPlainText().contains(QLatin1String("Second")); }, 20000));
    button(*reader, "Back")->click();
    ASSERT_TRUE(QTest::qWaitFor([text] { return text->toPlainText().contains(QLatin1String("Welcome")); }, 20000));
    EXPECT_FALSE(button(*reader, "Back")->isEnabled());
    EXPECT_TRUE(browser.urls.isEmpty());
}

TEST(NetworkReaderTest, PagesLoseEverythingButTheText)
{
    EXPECT_EQ(readableHtml(QStringLiteral("<SCRIPT src=x>a</script ><style>b</style><p onclick=\"c\" style='d'>Text<!-- e --><iframe src=f></iframe><input value=g></p>")),
              QStringLiteral("<p>Text</p>"));
}

TEST_F(GuiTest, OnlyFilesCanBeDownloaded)
{
    demo.network->answers[QStringLiteral("https://demo-library.example.org/")].body =
        R"([{"t": "A page", "u": "https://library.example.org/1"}, {"t": "A file", "u": "https://library.example.org/2.epub"}])";
    demo.network->answers[QStringLiteral("https://library.example.org/2.epub")] = {200, {}, {}, "book"};
    SearchPage page(*demo.services);
    page.show();
    search(page);
    select(page, "A page");
    EXPECT_FALSE(button(page, "Download")->isEnabled());
    select(page, "A file");
    button(page, "Download")->click();
    EXPECT_TRUE(QTest::qWaitFor([this] { return demo.services->downloads().transfers().value(0).isComplete(); }, 20000));
    QString message;
    select(page, "Corpus of French novels, 19th century");
    answer(QMessageBox::Cancel, &message);
    button(page, "Download")->click(); // A torrent shows the address of the computer: refused.
    EXPECT_TRUE(message.contains(QLatin1String("IP address")));
    EXPECT_EQ(demo.services->downloads().transfers().size(), 1);
}

TEST_F(GuiTest, TheNetworkOfAFamilyNeedsAnAgreement)
{
    SearchPage page(*demo.services);
    page.show();
    child<QLineEdit>(page, "searchText")->setText(QStringLiteral("verne"));
    auto* family = child<QToolButton>(page, "family-emule");
    answer(QMessageBox::Cancel);
    family->click();
    EXPECT_FALSE(family->isChecked());
    EXPECT_FALSE(demo.services->settings().ed2kEnabled);
    auto file = makeResult("Vingt mille lieues.epub", "");
    file.hash = QString(32, u'a');
    file.size = 5000;
    file.seeders = 12;
    demo.ed2k->results = {file};
    ASSERT_TRUE(demo.services->sources().setEnabled({QStringLiteral("ed2k-kad")}, true));
    child<QSpinBox>(page, "minSources")->setValue(3);
    auto* network = child<QComboBox>(page, "network");
    network->setCurrentIndex(network->findData(QStringLiteral("local")));
    demo.change([](Settings& s) {
        s.ed2kEnabled = true;
        s.serverLists.clear();
    });
    demo.ed2k->status.servers = 1;
    family->click();
    EXPECT_EQ(page.query().groups, QStringList(QStringLiteral("emule")));
    QSignalSpy finished(&demo.services->engine(), &SearchEngine::finished);
    child<QPushButton>(page, "searchButton")->click();
    ASSERT_TRUE(finished.wait(5000));
    auto* table = child<QTreeView>(page, "results");
    ASSERT_EQ(table->model()->rowCount(), 1);
    EXPECT_FALSE(table->isColumnHidden(ResultModel::FileId));
    EXPECT_EQ(table->model()->index(0, ResultModel::FileId).data().toString(), QString(32, u'A'));
    EXPECT_EQ(demo.ed2k->query.minSources, 3);
    EXPECT_EQ(demo.ed2k->query.network, QStringLiteral("local"));
    child<QPushButton>(page, "moreButton")->click();
    ASSERT_TRUE(finished.wait(5000));
    EXPECT_EQ(demo.ed2k->more, 1);
    table->setCurrentIndex(table->model()->index(0, 0));
    button(page, "Copy the link")->click();
    EXPECT_TRUE(QApplication::clipboard()->text().startsWith(QLatin1String("ed2k://|file|Vingt mille lieues.epub|5000|")));
    child<QPushButton>(page, "clearButton")->click();
    EXPECT_EQ(table->model()->rowCount(), 0);
    child<QPushButton>(page, "clearFields")->click();
    EXPECT_EQ(page.query().minSources, 0);
    EXPECT_TRUE(page.query().text.isEmpty());
}

TEST_F(GuiTest, FavoritesAndHistoryAreListed)
{
    MainWindow window(*demo.services);
    window.show();
    search(window.searchPage());
    select(window.searchPage(), "Journey to the Center of the Earth");
    button(window.searchPage(), "Add to favorites")->click();
    EXPECT_EQ(demo.services->database()->favorites()->size(), 1);
    auto* history = child<QTreeWidget>(window, "history");
    ASSERT_EQ(history->topLevelItemCount(), 1);
    QSignalSpy finished(&demo.services->engine(), &SearchEngine::finished);
    emit history->itemActivated(history->topLevelItem(0), 0); // Runs the search again.
    EXPECT_TRUE(finished.wait(3000));
    EXPECT_EQ(child<QListWidget>(window, "navigation")->currentRow(), 0);
}

// ---- Search zone --------------------------------------------------------------------------------------------

TEST_F(GuiTest, TheFamiliesAreCumulative)
{
    SearchPage page(*demo.services);
    page.show();
    auto* everywhere = child<QToolButton>(page, "everywhere");
    EXPECT_TRUE(everywhere->isChecked());
    child<QToolButton>(page, "family-web")->click();
    child<QToolButton>(page, "family-ebook")->click();
    EXPECT_FALSE(everywhere->isChecked());
    EXPECT_EQ(page.query().groups, QStringList({QStringLiteral("web"), QStringLiteral("ebook")}));
    everywhere->click();
    EXPECT_TRUE(page.query().groups.isEmpty());
    EXPECT_FALSE(child<QToolButton>(page, "family-web")->isChecked());
}

TEST_F(GuiTest, ThePickerChoosesTheSourcesOfItsFamily)
{
    SearchPage page(*demo.services);
    page.show();
    auto* button = child<QToolButton>(page, "family-abandonware");
    emit button->menu()->aboutToShow();
    auto* tree = button->menu()->findChild<SourceTree*>();
    ASSERT_NE(tree, nullptr);
    const auto total = std::ranges::count(demo.services->sources().sources(), SourceGroup::Abandonware, &Source::group);
    EXPECT_EQ(demo.services->enabledIn(SourceGroup::Abandonware), 0);
    tree->setDisplayedEnabled(true);
    EXPECT_EQ(demo.services->enabledIn(SourceGroup::Abandonware), total);
    EXPECT_TRUE(button->text().contains(QString::number(total)));
    tree->setDisplayedEnabled(false);
    EXPECT_EQ(demo.services->enabledIn(SourceGroup::Abandonware), 0);
    EXPECT_EQ(demo.services->enabledIn(SourceGroup::Web), 1); // The others do not change.
}

TEST_F(GuiTest, TheActiveFiltersAreShownAndRemoved)
{
    SearchPage page(*demo.services);
    page.show();
    SearchQuery query;
    query.maxSize = 5 << 20;
    query.after = QDate(2020, 1, 1);
    query.language = QStringLiteral("fr");
    query.excluded = {QStringLiteral("demo"), QStringLiteral("trailer")};
    page.setQuery(query);
    const auto chips = [&page] { return child<QWidget>(page, "activeFilters")->layout()->count(); };
    EXPECT_EQ(chips(), 4);
    EXPECT_EQ(page.query().excluded, query.excluded);
    while (chips() > 0) {
        static_cast<QPushButton*>(child<QWidget>(page, "activeFilters")->layout()->itemAt(0)->widget())->click();
    }
    const auto now = page.query();
    EXPECT_TRUE(now.maxSize == 0 && !now.after.isValid() && now.language.isEmpty() && now.excluded.isEmpty());
}

TEST_F(GuiTest, TheResultsAreFilteredAndSortedOnTheScreen)
{
    SearchPage page(*demo.services);
    page.show();
    search(page);
    auto* model = child<QTreeView>(page, "results")->model();
    const int all = model->rowCount();
    child<QLineEdit>(page, "within")->setText(QStringLiteral("NAUTILUS"));
    EXPECT_EQ(model->rowCount(), 1);
    child<QLineEdit>(page, "within")->clear();
    EXPECT_EQ(model->rowCount(), all);
    auto* sort = child<QComboBox>(page, "sort");
    sort->setCurrentIndex(sort->findData(QStringLiteral("size")));
    EXPECT_EQ(model->index(0, 0).data().toString(), QStringLiteral("Corpus of French novels, 19th century"));
}

TEST_F(GuiTest, ASentenceFillsTheForm)
{
    SearchPage page(*demo.services);
    page.show();
    child<QPushButton>(page, "plainWords")->setChecked(true);
    child<QLineEdit>(page, "searchText")->setText(QStringLiteral("verne epub, moins de 5 Mo"));
    QSignalSpy finished(&demo.services->engine(), &SearchEngine::finished);
    child<QPushButton>(page, "searchButton")->click();
    ASSERT_TRUE(finished.wait(5000));
    const auto query = page.query();
    EXPECT_EQ(query.extensions, QStringList(QStringLiteral("epub")));
    EXPECT_EQ(query.maxSize, 5 << 20);
    EXPECT_EQ(child<QLineEdit>(page, "searchText")->text(), QStringLiteral("verne epub, moins de 5 Mo")); // The sentence stays.
    EXPECT_GT(demo.services->engine().results().size(), 0);
    EXPECT_EQ(demo.services->database()->history()->first().query.request, QStringLiteral("verne epub, moins de 5 Mo"));
}

TEST_F(GuiTest, TheAssistantPutsTheBestResultFirst)
{
    const auto large = std::ranges::find(modelCatalog(), true, &LocalModel::ranks);
    QDir().mkpath(demo.services->models().directory());
    ASSERT_TRUE(writeFile(demo.services->models().directory() + u'/' + large->id + QStringLiteral(".gguf"), "x"));
    demo.llm->answers = {QStringLiteral(R"({"words": "verne"})"), QStringLiteral(R"({"best": [4]})")};
    SearchPage page(*demo.services);
    page.show();
    child<QPushButton>(page, "plainWords")->setChecked(true);
    child<QLineEdit>(page, "searchText")->setText(QStringLiteral("something by verne"));
    child<QPushButton>(page, "searchButton")->click();
    auto* model = child<QTreeView>(page, "results")->model();
    ASSERT_TRUE(QTest::qWaitFor([&] { return demo.llm->requests.size() == 2 && child<QPushButton>(page, "searchButton")->text() == QLatin1String("Find"); }, 20000));
    EXPECT_EQ(model->rowCount(), 7);
    EXPECT_EQ(model->index(0, 0).data().toString(), demo.services->engine().results().at(3).title);
}

// ---- What works, agents and models --------------------------------------------------------------------------

TEST_F(GuiTest, TheHomeShowsWhatWorks)
{
    demo.ed2k->status.servers = 1;
    demo.change([](Settings& settings) { settings.ed2kEnabled = true; });
    MainWindow window(*demo.services);
    window.show();
    const auto texts = [&window] {
        QString all;
        for (const auto* label : window.findChild<StatusPanel*>()->findChildren<QLabel*>()) {
            all += label->text() + u'\n';
        }
        return all;
    };
    EXPECT_TRUE(QTest::qWaitFor([&] { return texts().contains(QLatin1String("Search: eD2k")) && texts().contains(QLatin1String("Download: eD2k")); }, 20000));
    EXPECT_TRUE(texts().contains(QLatin1String("Download: ready, encrypted"))); // BitTorrent has another network for the files.
    EXPECT_TRUE(texts().contains(QLatin1String("Network: not connected")));     // Tor.
    EXPECT_TRUE(texts().contains(QLatin1String("No agent is chosen")));
}

TEST_F(GuiTest, TheChosenAgentsAreVerifiedAtTheStart)
{
    demo.network->answers[QStringLiteral("https://learn.microsoft.com/")] = {401, {}, {}, {}};
    ASSERT_TRUE(demo.services->sources().setEnabled({QStringLiteral("agent-microsoft-learn")}, true));
    demo.change([](Settings& settings) { settings.agentsEnabled = true; });
    MainWindow window(*demo.services);
    window.show();
    EXPECT_TRUE(QTest::qWaitFor([this] { return demo.services->agentMonitor().state(QStringLiteral("agent-microsoft-learn")).phase == AgentMonitor::Phase::NeedsKey; }, 20000));
    demo.network->requests.clear();
    demo.services->agentMonitor().forget(QStringLiteral("agent-microsoft-learn"));
    demo.change([](Settings& settings) { settings.checkAtStart = false; });
    MainWindow quiet(*demo.services);
    quiet.show();
    QTest::qWait(100);
    EXPECT_EQ(demo.services->agentMonitor().state(QStringLiteral("agent-microsoft-learn")).phase, AgentMonitor::Phase::Unknown);
}

TEST_F(GuiTest, AnAgentIsEnabledAfterAnAgreement)
{
    AgentsPanel panel(*demo.services);
    panel.show();
    const auto enabled = [this] { return demo.services->enabledIn(SourceGroup::Ai); };
    QString message;
    answer(QMessageBox::Cancel, &message);
    button(panel, "Select all")->click();
    EXPECT_TRUE(message.contains(QLatin1String("receive the text")));
    EXPECT_EQ(enabled(), 0);
    answer(QMessageBox::Yes);
    button(panel, "Select all")->click();
    EXPECT_TRUE(demo.services->settings().agentsEnabled);
    EXPECT_GE(enabled(), 8);
    button(panel, "Deselect all")->click();
    EXPECT_EQ(enabled(), 0);
}

TEST_F(GuiTest, TheKeyOfAnAgentIsStored)
{
    demo.change([](Settings& settings) { settings.agentsEnabled = true; });
    AgentsPanel panel(*demo.services);
    panel.show();
    auto* list = child<QTreeWidget>(panel, "agents");
    const auto rows = list->findItems(QStringLiteral("Claude"), Qt::MatchExactly);
    ASSERT_EQ(rows.size(), 1);
    rows.first()->setSelected(true);
    QTimer::singleShot(0, &panel, [&panel] {
        auto* dialog = panel.findChild<AgentDialog*>();
        ASSERT_NE(dialog, nullptr);
        EXPECT_FALSE(child<QLineEdit>(*dialog, "agentUrl")->isEnabled()); // The key belongs to this address.
        child<QLineEdit>(*dialog, "agentKey")->setText(QStringLiteral(" s3cret "));
        dialog->accept();
    });
    button(panel, "Key and model")->click();
    const Source claude = *demo.services->sources().find(QStringLiteral("agent-claude"));
    EXPECT_EQ(demo.services->secrets().read(SecretStore::keyFor(claude))->password, QStringLiteral("s3cret"));
    EXPECT_FALSE(readFile(demo.directory.filePath(QStringLiteral("config/settings.json"))).value_or(QByteArray()).contains("s3cret"));
    answer(QMessageBox::Yes);
    list->clearSelection();
    list->findItems(QStringLiteral("Claude"), Qt::MatchExactly).first()->setSelected(true);
    button(panel, "Forget the key")->click();
    EXPECT_TRUE(demo.services->secrets().read(SecretStore::keyFor(claude))->isEmpty());
}

TEST_F(GuiTest, AnAgentOfTheUserIsVerified)
{
    AgentDialog dialog(nullptr, {}, {}, true);
    dialog.show();
    child<QLineEdit>(dialog, "agentName")->setText(QStringLiteral("Mine"));
    child<QLineEdit>(dialog, "agentUrl")->setText(QStringLiteral("ftp://example.org"));
    dialog.accept();
    EXPECT_TRUE(dialog.isVisible());
    child<QLineEdit>(dialog, "agentUrl")->setText(QStringLiteral("https://example.org/mcp"));
    child<QLineEdit>(dialog, "agentKey")->setText(QStringLiteral("k"));
    dialog.accept();
    EXPECT_FALSE(dialog.isVisible());
    EXPECT_EQ(dialog.agent().auth, QStringLiteral("bearer"));
    EXPECT_FALSE(dialog.agent().toJson().contains(QStringLiteral("key")));
}

TEST_F(GuiTest, TheModelsAreListedAndDeleted)
{
    const auto& model = modelCatalog().first();
    const QString file = demo.services->models().directory() + u'/' + model.id + QStringLiteral(".gguf");
    QDir().mkpath(demo.services->models().directory());
    ASSERT_TRUE(writeFile(file, "x"));
    ModelsPanel panel(*demo.services);
    panel.show();
    auto* list = child<QTreeWidget>(panel, "models");
    EXPECT_EQ(list->topLevelItemCount(), modelCatalog().size());
    EXPECT_FALSE(button(panel, "Delete")->isEnabled());
    list->topLevelItem(0)->setSelected(true);
    EXPECT_FALSE(button(panel, "Download")->isEnabled()); // Already there.
    answer(QMessageBox::Yes);
    button(panel, "Delete")->click();
    EXPECT_FALSE(QFile::exists(file));
}

TEST_F(GuiTest, AnotherModelIsChosenFromItsAddress)
{
    StubHttpClient site;
    const QByteArray hash(64, 'b');
    const auto file = [&hash](const char* name) { return QByteArray(R"({"rfilename": ")") + name + R"(", "lfs": {"sha256": ")" + hash + R"(", "size": 5000000}})"; };
    site.answer("https://huggingface.co/api/models/me/Small", R"({"sha": ")" + QByteArray(40, 'a') + R"(", "siblings": [)" + file("Small-Q2_K.gguf") + ',' + file("Small-Q4_K_M.gguf") + "]}");
    LocalModels models(nullptr, site, demo.services->models().directory(), {});
    ModelDialog dialog(models);
    dialog.show();
    auto* files = child<QTreeWidget>(dialog, "modelFiles");
    child<QLineEdit>(dialog, "modelAddress")->setText(QStringLiteral("me/Small"));
    EXPECT_FALSE(button(dialog, "Download")->isEnabled());
    child<QPushButton>(dialog, "findModel")->click();
    ASSERT_TRUE(QTest::qWaitFor([&] { return files->topLevelItemCount() == 2; }, 4000));
    EXPECT_EQ(dialog.model().id, QStringLiteral("Small-Q4_K_M")); // The usual choice.
    EXPECT_TRUE(button(dialog, "Download")->isEnabled());
    child<QLineEdit>(dialog, "modelAddress")->setText(QStringLiteral("https://example.org/a"));
    child<QPushButton>(dialog, "findModel")->click();
    ASSERT_TRUE(QTest::qWaitFor([&] { return child<QPushButton>(dialog, "findModel")->isEnabled(); }, 4000));
    EXPECT_EQ(files->topLevelItemCount(), 0);
    EXPECT_FALSE(button(dialog, "Download")->isEnabled());
}

TEST_F(GuiTest, AFamilyHasItsOwnPage)
{
    SourcesPage page(*demo.services);
    page.show();
    page.showGroup(SourceGroup::Torrent);
    auto* tree = child<QTreeWidget>(page, "sources");
    int sources = 0;
    for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        ++sources;
    }
    EXPECT_EQ(sources, std::ranges::count(demo.services->sources().sources(), SourceGroup::Torrent, &Source::group));
    child<QCheckBox>(page, "onlyEnabled")->setChecked(true);
    int visible = 0;
    for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        visible += !(*it)->isHidden();
    }
    EXPECT_EQ(visible, 1);
    EXPECT_FALSE(child<QPushButton>(page, "connectFamily")->isVisible());
    page.showGroup(SourceGroup::Onion);
    QSignalSpy requested(&page, &SourcesPage::torRequested);
    answer(QMessageBox::Yes);
    child<QPushButton>(page, "connectFamily")->click();
    EXPECT_TRUE(demo.services->settings().torEnabled);
    EXPECT_EQ(requested.count(), 1);
    EXPECT_FALSE(child<QPushButton>(page, "connectFamily")->isVisible());
}

// ---- Sources ------------------------------------------------------------------------------------------------

TEST_F(GuiTest, SourcesAreChosenAndFiltered)
{
    SourcesPage page(*demo.services);
    page.show();
    auto* tree = child<QTreeWidget>(page, "sources");
    EXPECT_EQ(tree->topLevelItemCount(), allGroups().size());
    child<QLineEdit>(page, "filter")->setText(QStringLiteral("software FORGE"));
    int visible = 0;
    QTreeWidgetItem* found = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        for (int j = 0; j < tree->topLevelItem(i)->childCount(); ++j) {
            if (!tree->topLevelItem(i)->child(j)->isHidden()) {
                ++visible;
                found = tree->topLevelItem(i)->child(j);
            }
        }
    }
    ASSERT_EQ(visible, 1);
    found->setCheckState(0, Qt::Unchecked);
    EXPECT_FALSE(demo.services->sources().find(QStringLiteral("demo-software"))->enabled);
    found->parent()->setCheckState(0, Qt::Checked); // The whole family.
    EXPECT_TRUE(demo.services->sources().find(QStringLiteral("demo-software"))->enabled);
    EXPECT_TRUE(demo.services->sources().find(QStringLiteral("github"))->enabled);
}

TEST_F(GuiTest, EverySourceDisplayedIsSelectedAtOnce)
{
    SourcesPage page(*demo.services);
    page.show();
    const auto enabled = [this] { return std::ranges::count(demo.services->sources().sources(), true, &Source::enabled); };
    const auto total = demo.services->sources().sources().size();
    const auto before = enabled();
    ASSERT_GT(before, 1);

    auto* filter = child<QLineEdit>(page, "filter"); // The hidden sources do not change.
    filter->setText(QStringLiteral("software FORGE"));
    button(page, "Deselect all")->click();
    EXPECT_EQ(enabled(), before - 1);
    button(page, "Select all")->click();
    EXPECT_EQ(enabled(), before);

    filter->clear();
    button(page, "Select all")->click();
    EXPECT_EQ(enabled(), total);
    button(page, "Deselect all")->click();
    EXPECT_EQ(enabled(), 0);
    auto* tree = child<QTreeWidget>(page, "sources");
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        EXPECT_EQ(tree->topLevelItem(i)->checkState(0), Qt::Unchecked); // The families follow.
    }
}

TEST_F(GuiTest, ASubjectIsEnabledAtOnce)
{
    SourcesPage page(*demo.services);
    page.show();
    auto* tree = page.findChild<QTreeWidget*>();
    const auto items = tree->findItems(Texts::topic(QStringLiteral("medicine")), Qt::MatchStartsWith | Qt::MatchRecursive);
    ASSERT_FALSE(items.isEmpty());
    items.first()->setCheckState(0, Qt::Checked);
    int enabled = 0;
    for (const auto& source : demo.services->sources().sources()) {
        enabled += source.enabled && source.topic == QLatin1String("medicine");
        EXPECT_FALSE(source.enabled && source.topic == QLatin1String("law"));
    }
    EXPECT_EQ(enabled, items.first()->childCount());
    EXPECT_GT(enabled, 5);
}

TEST_F(GuiTest, ASiteIsAddedWithItsAccount)
{
    AccountsPanel panel(*demo.services);
    panel.show();
    auto* list = child<QTreeWidget>(panel, "accounts");
    const int before = list->topLevelItemCount(); // The sources of the catalog that need a key.
    QTimer::singleShot(0, [] {
        auto* dialog = qobject_cast<SiteDialog*>(QApplication::activeModalWidget());
        ASSERT_TRUE(dialog);
        child<QLineEdit>(*dialog, "siteName")->setText(QStringLiteral("My index"));
        child<QLineEdit>(*dialog, "siteUrl")->setText(QStringLiteral("https://index.example.org/find"));
        dialog->accept();
        EXPECT_FALSE(child<QLabel>(*dialog, "errorText")->text().isEmpty()); // Without {query}.
        child<QLineEdit>(*dialog, "siteUrl")->setText(QStringLiteral("https://index.example.org/find?q={query}"));
        child<QLineEdit>(*dialog, "sitePage")->setText(QStringLiteral("https://index.example.org/login"));
        child<QLineEdit>(*dialog, "siteUser")->setText(QStringLiteral("alice"));
        child<QLineEdit>(*dialog, "sitePassword")->setText(QStringLiteral("secret"));
        dialog->accept();
    });
    panel.findChildren<QPushButton*>().first()->click();
    ASSERT_EQ(list->topLevelItemCount(), before + 1);
    const auto rows = list->findItems(QStringLiteral("My index"), Qt::MatchExactly);
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(rows.first()->text(1), QStringLiteral("index.example.org"));
    EXPECT_EQ(rows.first()->text(2), QStringLiteral("alice"));
    const Source* source = demo.services->sources().find(rows.first()->data(0, Qt::UserRole).toString());
    ASSERT_TRUE(source);
    EXPECT_EQ(source->auth, QStringLiteral("form"));
    EXPECT_EQ(source->group, SourceGroup::Torrent);
    EXPECT_EQ(demo.services->secrets().read(SecretStore::keyFor(*source))->password, QStringLiteral("secret"));
    for (int column = 0; column < list->columnCount(); ++column) {
        EXPECT_FALSE(rows.first()->text(column).contains(QStringLiteral("secret")));
    }
}

TEST_F(GuiTest, ASourceCanBeCreated)
{
    SourceDialog dialog(nullptr);
    dialog.accept();
    EXPECT_NE(dialog.result(), QDialog::Accepted); // Nothing was typed.
    child<QLineEdit>(dialog, "name")->setText(QStringLiteral("My Indexer"));
    child<QLineEdit>(dialog, "url")->setText(QStringLiteral("https://indexer.example.org/api?q={query}"));
    child<QPlainTextEdit>(dialog, "options")->setPlainText(QStringLiteral("{broken"));
    dialog.accept();
    EXPECT_NE(dialog.result(), QDialog::Accepted);
    child<QPlainTextEdit>(dialog, "options")->setPlainText(QStringLiteral("{\"items\": \"a\"}"));
    dialog.accept();
    EXPECT_EQ(dialog.result(), QDialog::Accepted);
    const auto source = dialog.source();
    EXPECT_TRUE(source.id.startsWith(QLatin1String("user-my-indexer-")));
    EXPECT_EQ(source.rights, QStringLiteral("unverified"));
    EXPECT_TRUE(demo.services->sources().save(source));
}

TEST_F(GuiTest, EditingKeepsTheIdentifier)
{
    const Source original = *demo.services->sources().find(QStringLiteral("demo-library"));
    SourceDialog dialog(&original);
    EXPECT_EQ(dialog.source().toJson(), original.toJson());
}

TEST_F(GuiTest, AMovedDomainIsProposed)
{
    demo.network->answers[QStringLiteral("https://demo-library.example.org/")] = {200, QUrl(QStringLiteral("https://moved.example.net/")), {}, {}};
    SourcesPage page(*demo.services);
    page.show();
    auto* tree = child<QTreeWidget>(page, "sources");
    tree->setCurrentItem(tree->findItems(QStringLiteral("Digital Library"), Qt::MatchExactly | Qt::MatchRecursive).first());
    demo.change([](Settings& s) { s.torForEverything = true; }); // No request to the real DNS.
    auto* verify = button(page, "Verify the domain");
    verify->click();
    QTimer watcher;
    QString message;
    QObject::connect(&watcher, &QTimer::timeout, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            message = box->text();
            box->button(QMessageBox::Yes)->click();
        }
    });
    watcher.start(20);
    EXPECT_TRUE(QTest::qWaitFor([this] {
        return demo.services->sources().find(QStringLiteral("demo-library"))->host() == QLatin1String("moved.example.net");
    }, 20000));
    EXPECT_TRUE(message.contains(QLatin1String("moved.example.net")));
}

TEST_F(GuiTest, AnAccountIsTyped)
{
    AccountDialog dialog(QStringLiteral("x"), true, {QStringLiteral("bob"), QStringLiteral("old")}, true);
    EXPECT_EQ(child<QLineEdit>(dialog, "password")->echoMode(), QLineEdit::Password);
    child<QLineEdit>(dialog, "password")->setText(QStringLiteral("new"));
    EXPECT_EQ(dialog.credentials().user, QStringLiteral("bob"));
    EXPECT_EQ(dialog.credentials().password, QStringLiteral("new"));
}

// ---- Transfers ----------------------------------------------------------------------------------------------

TEST_F(GuiTest, FinishedFilesOpenInTheChosenFileManager)
{
    const QString trace = demo.directory.filePath(QStringLiteral("trace"));
    const QString manager = demo.directory.filePath(QStringLiteral("manager"));
    ASSERT_TRUE(writeFile(manager, "#!/bin/sh\nprintf '%s' \"$1\" > '" + trace.toUtf8() + ".new'\nmv '" + trace.toUtf8() + ".new' '" + trace.toUtf8() + "'\n"));
    QFile::setPermissions(manager, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    demo.change([&manager](Settings& s) { s.fileManager = manager; });
    const QString folder = demo.services->settings().downloadFolder;
    ASSERT_TRUE(writeFile(folder + QStringLiteral("/book.pdf"), "x"));
    TransfersPage page(*demo.services);
    page.show();
    child<QTabWidget>(page, "tabs")->setCurrentIndex(1);
    child<QPushButton>(page, "openFolder")->click();
    ASSERT_TRUE(QTest::qWaitFor([&trace] { return QFile::exists(trace); }, 20000));
    EXPECT_EQ(readFile(trace), folder.toUtf8());
    auto* files = child<QTreeView>(page, "files");
    EXPECT_TRUE(QTest::qWaitFor([files] { return files->model()->rowCount(files->rootIndex()) == 1; }, 20000));
}

TEST_F(GuiTest, TransfersShowTheirProgressAndAreControlled)
{
    demo.change([](Settings& s) {
        s.ed2kEnabled = true;
        s.serverLists.clear();
    });
    ASSERT_TRUE(demo.services->downloads().connectEd2k());
    Transfer transfer;
    transfer.id = QString(32, u'a');
    transfer.protocol = Protocol::Ed2k;
    transfer.name = QStringLiteral("Conference.ogv");
    transfer.size = 1000;
    transfer.done = 625;
    transfer.state = TransferState::Downloading;
    transfer.downloadSpeed = 2048;
    Transfer complete = transfer;
    complete.id = QString(32, u'b');
    complete.name = QStringLiteral("Book.pdf");
    complete.state = TransferState::Finished;
    demo.ed2k->transfers = {complete, transfer};
    TransfersPage page(*demo.services);
    page.show();
    auto* list = child<QTreeWidget>(page, "transfers");
    ASSERT_TRUE(QTest::qWaitFor([list] { return list->topLevelItemCount() == 2; }, 20000));
    auto* item = list->topLevelItem(0); // The unfinished one first.
    EXPECT_EQ(item->text(0), QStringLiteral("Conference.ogv"));
    EXPECT_TRUE(item->text(1).startsWith(QLatin1String("62"))) << item->text(1).toStdString();
    EXPECT_EQ(item->data(1, Qt::UserRole).toDouble(), 0.625);
    EXPECT_EQ(item->text(2), QStringLiteral("Downloading"));
    EXPECT_EQ(list->topLevelItem(1)->data(1, Qt::UserRole).toDouble(), 1.0);
    EXPECT_EQ(child<QTabWidget>(page, "tabs")->tabText(0), QStringLiteral("In progress (1)"));
    EXPECT_FALSE(child<QPushButton>(page, "pauseButton")->isEnabled());
    item->setSelected(true);
    child<QPushButton>(page, "pauseButton")->click();
    EXPECT_TRUE(QTest::qWaitFor([this] { return demo.ed2k->actions.contains(QStringLiteral("pause ") + QString(32, u'a')); }, 20000));
    demo.ed2k->transfers[1].state = TransferState::Paused;
    ASSERT_TRUE(QTest::qWaitFor([&page] { return page.findChild<QPushButton*>(QStringLiteral("resumeButton"))->isEnabled(); }, 20000)); // Still selected.
    answer(QMessageBox::Yes);
    child<QPushButton>(page, "removeButton")->click();
    EXPECT_TRUE(QTest::qWaitFor([this] { return demo.ed2k->actions.contains(QStringLiteral("remove ") + QString(32, u'a')); }, 20000));
    child<QPushButton>(page, "cleanButton")->click();
    EXPECT_TRUE(QTest::qWaitFor([this] { return demo.ed2k->actions.contains(QStringLiteral("remove ") + QString(32, u'b')); }, 20000));
    demo.ed2k->transfers.clear();
    EXPECT_TRUE(QTest::qWaitFor([list] { return list->topLevelItemCount() == 0; }, 20000));
}

TEST_F(GuiTest, TheNetworksAreConnectedWithAnAgreement)
{
    demo.change([](Settings& s) { s.serverLists.clear(); });
    MainWindow window(*demo.services);
    window.show();
    window.showPage(QStringLiteral("transfers"));
    auto* connection = child<QPushButton>(window, "connectButton");
    QString message;
    answer(QMessageBox::Yes, &message);
    connection->click();
    EXPECT_TRUE(message.contains(QLatin1String("IP address")));
    EXPECT_TRUE(demo.services->settings().ed2kEnabled);
    auto* kad = child<QLabel>(window, "kadState");
    ASSERT_TRUE(QTest::qWaitFor([kad] { return kad->text() == QLatin1String("Kad: connected"); }, 20000)) << kad->text().toStdString();
    connection->click();
    EXPECT_FALSE(demo.services->settings().ed2kEnabled);
    ASSERT_TRUE(QTest::qWaitFor([kad] { return kad->text() == QLatin1String("Kad: disconnected"); }, 20000));
}

TEST_F(GuiTest, ServerListsAreChosenAndDownloaded)
{
    TransfersPage page(*demo.services);
    page.show();
    auto* lists = child<QTreeWidget>(page, "serverLists");
    ASSERT_EQ(lists->topLevelItemCount(), demo.services->settings().serverLists.size());
    for (int i = 1; i < lists->topLevelItemCount(); ++i) {
        lists->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
    }
    EXPECT_EQ(std::ranges::count_if(demo.services->settings().serverLists, &ServerListSource::enabled), 1);
    demo.network->answers[demo.services->settings().serverLists.first().url] = {200, {}, {}, serverMet({{0x08080808, 4661, {}, {}}})};
    button(page, "Download the lists")->click();
    EXPECT_TRUE(QTest::qWaitFor([&page] { return button(page, "Add these servers")->isEnabled(); }, 20000));
    EXPECT_EQ(lists->topLevelItem(0)->text(2), QStringLiteral("1 servers"));
}

// ---- Settings -----------------------------------------------------------------------------------------------

TEST_F(GuiTest, EverySettingHasAnEditor)
{
    SettingsPage page(*demo.services);
    for (const auto& descriptor : settingDescriptors()) {
        EXPECT_NE(page.findChild<QWidget*>(QLatin1String(descriptor.key)), nullptr) << descriptor.key;
    }
}

TEST_F(GuiTest, AChangeIsSavedAtOnceAndAWrongValueIsRefused)
{
    SettingsPage page(*demo.services);
    page.show();
    QSignalSpy changed(&page, &SettingsPage::changed);
    child<QCheckBox>(page, "torEnabled")->click();
    child<QSpinBox>(page, "ed2kPort")->setValue(5000);
    auto* folder = child<QLineEdit>(page, "incompleteFolder");
    folder->setText(QStringLiteral("not/absolute"));
    emit folder->editingFinished();
    EXPECT_TRUE(folder->property("invalid").toBool());
    folder->setText(QStringLiteral("/srv/progress"));
    emit folder->editingFinished();
    EXPECT_FALSE(folder->property("invalid").toBool());
    child<QComboBox>(page, "theme")->setCurrentIndex(2);
    child<QComboBox>(page, "fileManager")->setCurrentText(QStringLiteral("thunar"));
    EXPECT_EQ(changed.count(), 5);
    const auto saved = Settings::load(demo.services->paths().config);
    EXPECT_TRUE(saved.torEnabled);
    EXPECT_EQ(saved.ed2kPort, 5000);
    EXPECT_EQ(saved.incompleteFolder, QStringLiteral("/srv/progress"));
    EXPECT_EQ(saved.theme, QStringLiteral("dark"));
    EXPECT_EQ(saved.fileManager, QStringLiteral("thunar"));
}


TEST_F(GuiTest, SettingsAreFoundByTheirText)
{
    SettingsPage page(*demo.services);
    page.show();
    child<QLineEdit>(page, "settingsFilter")->setText(QStringLiteral("nickname"));
    auto* sections = child<QListWidget>(page, "sections");
    QStringList visible;
    for (int i = 0; i < sections->count(); ++i) {
        if (!sections->item(i)->isHidden()) {
            visible.append(sections->item(i)->text());
        }
    }
    EXPECT_EQ(visible, (QStringList{QStringLiteral("DOWNLOADS"), Texts::section(SettingSection::Ed2k)})); // With the title of the group.
    EXPECT_TRUE(child<QLineEdit>(page, "ed2kNick")->isVisibleTo(&page));
    EXPECT_FALSE(child<QCheckBox>(page, "torEnabled")->parentWidget()->isVisibleTo(&page));
}

TEST_F(GuiTest, TheLanguageChangesWithoutARestart)
{
    MainWindow window(*demo.services);
    window.show();
    QSignalSpy language(&window, &MainWindow::languageChanged);
    QSignalSpy appearance(&window, &MainWindow::appearanceChanged);
    auto* box = child<QComboBox>(window, "language");
    box->setCurrentIndex(box->findData(QStringLiteral("fr")));
    EXPECT_EQ(language.count(), 1);
    child<QSpinBox>(window, "textSize")->setValue(120);
    EXPECT_EQ(appearance.count(), 1);
}

TEST_F(GuiTest, TheSettingsAreGroupedByTheme)
{
    SettingsPage page(*demo.services);
    page.show();
    auto* sections = child<QListWidget>(page, "sections");
    auto* pages = page.findChild<QStackedWidget*>();
    QStringList titles;
    int reached = 0;
    for (int i = 0; i < sections->count(); ++i) {
        const auto* item = sections->item(i);
        if (item->flags().testFlag(Qt::ItemIsEnabled)) {
            sections->setCurrentRow(i);
            EXPECT_EQ(pages->currentIndex(), reached++) << item->text().toStdString();
        } else {
            titles.append(item->text());
        }
    }
    EXPECT_EQ(reached, pages->count());
    EXPECT_EQ(titles.size(), 5);
    page.showSection(SettingSection::I2p);
    EXPECT_TRUE(child<QCheckBox>(page, "i2pEnabled")->isVisible());
    page.showSection(SettingSection::Downloads);
    EXPECT_TRUE(child<QCheckBox>(page, "smoothDownload")->isVisible());
    EXPECT_FALSE(child<QCheckBox>(page, "smoothDownload")->isChecked()); // Disabled until the user asks for it.
}

TEST_F(GuiTest, TheVerificationShowsEveryConnection)
{
    demo.change([](Settings& settings) {
        settings.ed2kEnabled = settings.torEnabled = settings.i2pEnabled = true;
        settings.serverLists.clear();
    });
    CheckDialog dialog(*demo.services);
    dialog.show();
    dialog.check().setPatience(std::chrono::seconds(1));
    QSignalSpy finished(&dialog.check(), &SystemCheck::finished);
    dialog.start();
    EXPECT_TRUE(finished.count() > 0 || finished.wait(8000));
    EXPECT_EQ(child<QProgressBar>(dialog, "checkProgress")->value(), 100);
    auto* list = child<QTreeWidget>(dialog, "checks");
    EXPECT_EQ(list->topLevelItemCount(), 3); // Networks, intelligence, sources.
    QMap<QString, QString> states;
    for (QTreeWidgetItemIterator it(list, QTreeWidgetItemIterator::HasChildren); *it; ++it) {
        for (int i = 0; i < (*it)->childCount(); ++i) {
            states.insert((*it)->child(i)->text(0), (*it)->child(i)->text(2));
        }
    }
    EXPECT_TRUE(states.value(QStringLiteral("I2P")).contains(QStringLiteral("1240")));
    EXPECT_TRUE(states.value(QStringLiteral("Tor, dark web")).contains(QStringLiteral("connected")));
    EXPECT_TRUE(states.value(QStringLiteral("Hyphanet (Freenet)")).contains(QStringLiteral("not enabled")));
    const int rows = list->topLevelItem(0)->childCount();
    dialog.start(); // The lines are not added twice.
    EXPECT_EQ(list->topLevelItem(0)->childCount(), rows);
}

class SwitchTest : public GuiTest
{
protected:
    void SetUp() override
    {
        GuiTest::SetUp();
        demo.change([](Settings& settings) {
            settings.ed2kEnabled = settings.torEnabled = settings.i2pEnabled = settings.agentsEnabled = false;
            settings.serverLists.clear();
        });
        dialog = std::make_unique<CheckDialog>(*demo.services);
        dialog->check().setPatience(std::chrono::seconds(1));
        dialog->show();
        QSignalSpy finished(&dialog->check(), &SystemCheck::finished);
        dialog->start();
        ASSERT_TRUE(finished.count() > 0 || finished.wait(20000));
    }
    Switch* toggle(SystemCheck::Subject subject) { return child<Switch>(*dialog, qPrintable(QStringLiteral("switch-%1").arg(int(subject)))); }
    /// State that the badge of a line shows.
    SystemCheck::State shown(const char* name)
    {
        const auto lines = child<QTreeWidget>(*dialog, "checks")->findItems(QLatin1String(name), Qt::MatchExactly | Qt::MatchRecursive);
        EXPECT_EQ(lines.size(), 1) << name;
        EXPECT_TRUE(lines.isEmpty() || !lines.first()->icon(2).isNull());
        return lines.isEmpty() ? SystemCheck::State::Failed : SystemCheck::State(lines.first()->data(2, Qt::UserRole).toInt());
    }
    std::unique_ptr<CheckDialog> dialog;
};

TEST_F(SwitchTest, StartsANetworkAfterTheAgreement)
{
    using Subject = SystemCheck::Subject;
    using State = SystemCheck::State;
    auto* i2p = toggle(Subject::I2p);
    EXPECT_FALSE(i2p->isChecked());
    EXPECT_GE(i2p->height(), i2p->sizeHint().height()); // Not cut by the line.
    EXPECT_EQ(shown("I2P"), State::Skipped);
    QSignalSpy changed(dialog.get(), &CheckDialog::choiceChanged);
    answer(QMessageBox::Cancel);
    i2p->click();
    EXPECT_FALSE(i2p->isChecked()); // Refused.
    EXPECT_FALSE(demo.services->settings().i2pEnabled);
    EXPECT_EQ(changed.count(), 0);

    demo.change([](Settings& settings) { settings.checkAtStart = false; });
    answer(QMessageBox::Yes);
    i2p->click();
    EXPECT_TRUE(i2p->isChecked());
    EXPECT_TRUE(demo.services->settings().i2pEnabled);
    EXPECT_TRUE(demo.services->settings().checkAtStart); // Else it would not start the next time.
    EXPECT_EQ(changed.count(), 1);
    EXPECT_TRUE(QTest::qWaitFor([&] { return shown("I2P") == State::Ok; }, 20000));
    i2p->click(); // No question to stop.
    EXPECT_FALSE(demo.services->settings().i2pEnabled);
    EXPECT_EQ(shown("I2P"), State::Skipped);
    EXPECT_TRUE(QTest::qWaitFor([&] { return demo.i2p->stops == 1; }, 20000));
}

TEST_F(SwitchTest, KadAndTheServersAreIndependent)
{
    using Subject = SystemCheck::Subject;
    auto* kad = toggle(Subject::Kad);
    auto* servers = toggle(Subject::Ed2k);
    answer(QMessageBox::Cancel);
    kad->click();
    EXPECT_FALSE(demo.services->settings().ed2kEnabled);
    EXPECT_TRUE(demo.services->settings().ed2kServers); // As before the question.
    answer(QMessageBox::Yes);
    kad->click();
    auto settings = demo.services->settings();
    EXPECT_TRUE(settings.ed2kEnabled && settings.ed2kKad);
    EXPECT_FALSE(settings.ed2kServers);
    EXPECT_FALSE(servers->isChecked());
    servers->click(); // The same agreement.
    settings = demo.services->settings();
    EXPECT_TRUE(settings.ed2kKad && settings.ed2kServers);
    kad->click();
    EXPECT_TRUE(demo.services->settings().ed2kEnabled);
    servers->click();
    EXPECT_FALSE(demo.services->settings().ed2kEnabled);
}

TEST_F(SwitchTest, OnlyTheChosenAgentIsUsed)
{
    QString used, other;
    for (const auto& source : demo.services->sources().sources()) {
        if (source.kind == SourceKind::Agent && !source.isLocal() && dialog->findChild<Switch*>(QStringLiteral("switch-") + source.id)) {
            (used.isEmpty() ? used : other) = source.id;
        }
    }
    ASSERT_FALSE(other.isEmpty());
    ASSERT_TRUE(demo.services->sources().setEnabled({other}, true)); // Ticked, but without the agreement.
    answer(QMessageBox::Yes);
    dialog->findChild<Switch*>(QStringLiteral("switch-") + used)->click();
    EXPECT_TRUE(demo.services->settings().agentsEnabled);
    EXPECT_TRUE(demo.services->sources().find(used)->enabled);
    EXPECT_FALSE(demo.services->sources().find(other)->enabled);
}

TEST_F(SwitchTest, TheBadgesFollowTheConnection)
{
    using State = SystemCheck::State;
    EXPECT_EQ(shown("Download of files"), State::Ok);
    EXPECT_EQ(shown("Hyphanet (Freenet)"), State::Skipped);
    answer(QMessageBox::Yes);
    toggle(SystemCheck::Subject::I2p)->click();
    ASSERT_TRUE(QTest::qWaitFor([&] { return shown("I2P") == State::Ok; }, 20000));
    const auto picture = [&] { return child<QTreeWidget>(*dialog, "checks")->findItems(QStringLiteral("I2P"), Qt::MatchExactly | Qt::MatchRecursive).first()->icon(2).pixmap(16).toImage(); };
    const QImage good = picture();
    {
        const QMutexLocker lock(&demo.i2p->mutex);
        demo.i2p->state.ready = false;
    }
    EXPECT_TRUE(QTest::qWaitFor([&] { return shown("I2P") == State::Failed; }, 20000));
    EXPECT_NE(picture(), good);
}

TEST_F(SwitchTest, StartsTheIntegratedNodeOfHyphanet)
{
    auto* hyphanet = toggle(SystemCheck::Subject::Hyphanet);
    QString text;
    answer(QMessageBox::Cancel, &text);
    hyphanet->click();
    EXPECT_TRUE(text.contains(QStringLiteral("512 MiB")));
    EXPECT_FALSE(hyphanet->isChecked());
    EXPECT_EQ(demo.hyphanet->starts, 0);
    answer(QMessageBox::Yes);
    hyphanet->click();
    EXPECT_TRUE(demo.services->settings().hyphanetEnabled);
    EXPECT_TRUE(QTest::qWaitFor([&] { return demo.services->hyphanet().state().isReady(); }, 20000));
    hyphanet->click();
    EXPECT_TRUE(QTest::qWaitFor([&] { return demo.hyphanet->stops == 1; }, 20000));
}

TEST_F(SwitchTest, TheNodeOfTheUserIsOnlyOfferedWhenItIsStarted)
{
    demo.change([](Settings& settings) { settings.hyphanetIntegrated = false; });
    auto* hyphanet = toggle(SystemCheck::Subject::Hyphanet);
    {
        QString address;
        {
            LocalServer closed([](const QByteArray&) { return QByteArray(); });
            address = closed.url(QStringLiteral("/")).toString();
        }
        demo.change([&](Settings& settings) { settings.hyphanetUrl = address; });
    }
    QString text;
    answer(QMessageBox::Close, &text);
    hyphanet->click();
    EXPECT_TRUE(text.contains(QStringLiteral("not started")));
    EXPECT_FALSE(hyphanet->isChecked());
    EXPECT_FALSE(demo.services->settings().hyphanetEnabled);

    LocalServer node([](const QByteArray&) { return LocalServer::reply("<title>Hyphanet</title>"); });
    demo.change([&](Settings& settings) { settings.hyphanetUrl = node.url(QStringLiteral("/")).toString(); });
    answer(QMessageBox::Yes, &text);
    hyphanet->click();
    EXPECT_TRUE(text.contains(QStringLiteral("Use the Hyphanet node")));
    EXPECT_TRUE(demo.services->settings().hyphanetEnabled);
}

TEST_F(SwitchTest, WorksWithTheKeyboard)
{
    Switch toggle(QStringLiteral("Tor"));
    toggle.show();
    QTest::keyClick(&toggle, Qt::Key_Space);
    EXPECT_TRUE(toggle.isChecked());
    EXPECT_EQ(toggle.accessibleName(), QStringLiteral("Tor"));
}

TEST_F(GuiTest, TheSettingsShowAChoiceMadeElsewhere)
{
    SettingsPage page(*demo.services);
    auto* box = child<QCheckBox>(page, "torEnabled");
    demo.change([](Settings& settings) { settings.torEnabled = false; });
    page.show();
    EXPECT_FALSE(box->isChecked());
    page.hide();
    demo.change([](Settings& settings) { settings.torEnabled = true; });
    page.show();
    EXPECT_TRUE(box->isChecked());
}

TEST_F(GuiTest, TheTrafficIsShownByProtocol)
{
    TrafficPage page(*demo.services);
    auto& meter = demo.services->traffic();
    meter.set(Channel::Https, {.received = 5 * 1024 * 1024, .sent = 1024, .packetsIn = 4000, .packetsOut = 900, .packets = true});
    meter.add({QDateTime::currentDateTime(), Channel::Https, QStringLiteral("one.org"), QStringLiteral("200"), 100, 10, 20, false});
    meter.add({QDateTime::currentDateTime(), Channel::Gemini, QStringLiteral("two.org"), QStringLiteral("OK"), 100, 10, 20, false});
    page.show();
    auto* journal = child<QTreeWidget>(page, "journal");
    ASSERT_TRUE(QTest::qWaitFor([journal] { return journal->topLevelItemCount() == 2; }, 20000));
    auto* protocols = child<QTreeWidget>(page, "protocols");
    EXPECT_EQ(protocols->topLevelItemCount(), kChannels);
    EXPECT_TRUE(protocols->topLevelItem(int(Channel::Https))->text(1).contains(u'5'));
    auto* filter = child<QComboBox>(page, "protocolFilter");
    filter->setCurrentIndex(filter->findData(int(Channel::Gemini)));
    ASSERT_EQ(journal->topLevelItemCount(), 1);
    EXPECT_EQ(journal->topLevelItem(0)->text(0), QStringLiteral("two.org"));
}

TEST_F(GuiTest, ASearchOfTheHistoryIsResumed)
{
    SearchQuery query;
    query.text = QStringLiteral("jules & verne");
    query.groups = {QStringLiteral("ebook")};
    query.language = QStringLiteral("fr");
    ASSERT_TRUE(demo.services->database()->addSearch(query, 12));
    RecentSearches recent(*demo.services);
    SearchQuery chosen;
    QObject::connect(&recent, &RecentSearches::chosen, &recent, [&chosen](const SearchQuery& each) { chosen = each; });
    const auto buttons = recent.findChildren<QPushButton*>();
    ASSERT_EQ(buttons.size(), 1);
    EXPECT_EQ(buttons.first()->text(), QStringLiteral("jules && verne"));
    buttons.first()->click();
    EXPECT_EQ(chosen.text, query.text);
    EXPECT_EQ(chosen.groups, query.groups);
    EXPECT_EQ(chosen.language, query.language);

    LibraryPage library(*demo.services);
    library.show();
    QSignalSpy requested(&library, &LibraryPage::searchRequested);
    auto* history = child<QTreeWidget>(library, "history");
    history->setCurrentItem(history->topLevelItem(0));
    child<QPushButton>(library, "againButton")->click();
    EXPECT_EQ(requested.count(), 1);
}

TEST_F(GuiTest, TheLinksOfTheTorrentsAreShownAndKept)
{
    SearchPage page(*demo.services);
    page.show();
    search(page, "novels");
    select(page, "Corpus of French novels, 19th century");
    const QString magnet = QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567");
    EXPECT_TRUE(child<QLabel>(page, "torrentLink")->text().contains(magnet));
    auto* copy = child<QPushButton>(page, "copyTorrent");
    EXPECT_TRUE(copy->isVisibleTo(&page));
    copy->click();
    EXPECT_TRUE(QApplication::clipboard()->text().startsWith(magnet));
    select(page, "Around the World in Eighty Days"); // Not a torrent.
    EXPECT_FALSE(copy->isVisibleTo(&page));
    EXPECT_FALSE(child<QLabel>(page, "torrentLink")->isVisibleTo(&page));

    LibraryPage library(*demo.services);
    library.show();
    auto* kept = child<QTreeWidget>(library, "torrents");
    ASSERT_EQ(kept->topLevelItemCount(), 1);
    EXPECT_TRUE(kept->topLevelItem(0)->text(1).startsWith(magnet));
    EXPECT_EQ(kept->topLevelItem(0)->text(4), QStringLiteral("Found"));
    kept->topLevelItem(0)->setSelected(true);
    QApplication::clipboard()->clear();
    child<QPushButton>(library, "copyLinks")->click();
    EXPECT_TRUE(QApplication::clipboard()->text().startsWith(magnet));

    demo.change([](Settings& settings) { settings.confirmPeers = false; });
    bool added = false;
    startDownloads(&page, *demo.services, {{QUrl(magnet), QString()}}, [&added](const Status&) { added = true; });
    EXPECT_TRUE(QTest::qWaitFor([&added] { return added; }, 20000));
    library.refresh();
    ASSERT_EQ(kept->topLevelItemCount(), 1); // The same torrent, by another link.
    EXPECT_EQ(kept->topLevelItem(0)->text(4), QStringLiteral("Downloaded"));

    demo.change([](Settings& settings) { settings.keepTorrents = false; });
    ASSERT_TRUE(demo.services->database()->clearHistory());
    search(page, "novels");
    EXPECT_TRUE(demo.services->database()->torrents()->isEmpty());
}

TEST_F(GuiTest, APageOfGeminiIsReadInTheProgram)
{
    QWidget parent;
    EXPECT_FALSE(NetworkReader::open(&parent, *demo.services, QUrl(QStringLiteral("https://example.org/"))));
    ASSERT_TRUE(NetworkReader::open(&parent, *demo.services, QUrl(QStringLiteral("gemini://small.org/"))));
    auto* reader = parent.findChild<NetworkReader*>();
    ASSERT_TRUE(reader);
    auto* page = child<QTextBrowser>(*reader, "page");
    ASSERT_TRUE(QTest::qWaitFor([page] { return page->toPlainText().contains(QStringLiteral("without advertising")); }, 20000));
}

TEST_F(GuiTest, APageOfI2pNeverLeavesTheNetwork)
{
    demo.change([](Settings& settings) { settings.i2pEnabled = true; });
    demo.network->answers[QStringLiteral("http://site.i2p/")] = {200, {}, {}, "<p>Hidden page</p>"};
    demo.network->answers[QStringLiteral("https://web.org/")] = {200, {}, {}, "<p>Regular page</p>"};
    NetworkReader reader(*demo.services, QUrl(QStringLiteral("http://site.i2p/")));
    auto* page = child<QTextBrowser>(reader, "page");
    ASSERT_TRUE(QTest::qWaitFor([page] { return page->toPlainText().contains(QStringLiteral("Hidden page")); }, 20000));
    EXPECT_FALSE(demo.network->requests.last().viaTor);
    reader.load(QUrl(QStringLiteral("https://web.org/")));
    QTest::qWait(100);
    EXPECT_FALSE(page->toPlainText().contains(QStringLiteral("Regular page")));
    EXPECT_EQ(demo.network->requests.last().url.host(), QStringLiteral("site.i2p"));
}

TEST_F(GuiTest, TheStateOfTheSitesIsShown)
{
    SourcesPage page(*demo.services);
    page.show();
    child<QPushButton>(page, "checkSites")->click();
    QSignalSpy finished(&demo.services->watcher(), &SourceWatcher::finished);
    ASSERT_TRUE(finished.wait(4000));
    QTest::qWait(20);
    QMap<QString, QString> states;
    for (QTreeWidgetItemIterator it(child<QTreeWidget>(page, "sources"), QTreeWidgetItemIterator::NoChildren); *it; ++it) {
        states.insert((*it)->text(SourceTree::Name), (*it)->text(SourceTree::State));
    }
    EXPECT_EQ(states.value(QStringLiteral("Digital Library")), QStringLiteral("Active"));
    EXPECT_EQ(states.value(QStringLiteral("Silent Server")), QStringLiteral("No answer"));
}

TEST_F(GuiTest, ABookIsReadAndSearched)
{
    Book book;
    book.title = QStringLiteral("A book");
    book.chapters = {{QStringLiteral("One"), QStringLiteral("<h1>One</h1><p>First words</p>")}, {QStringLiteral("Two"), QStringLiteral("<h1>Two</h1><p>The submarine</p>")}};
    const QString path = demo.directory.filePath(QStringLiteral("a.epub"));
    ASSERT_TRUE(saveBook(book, path));
    BookWindow window(path);
    QSignalSpy loaded(&window, &BookWindow::loaded);
    window.setVisible(true);
    ASSERT_TRUE(loaded.count() > 0 || loaded.wait(4000));
    EXPECT_GE(window.count(), 2);
    window.go(0);
    EXPECT_EQ(window.current(), 0);
    EXPECT_TRUE(window.find(QStringLiteral("submarine")));
    EXPECT_GT(window.current(), 0);
    EXPECT_FALSE(window.find(QStringLiteral("airplane")));
    EXPECT_EQ(freeName(path, QStringLiteral("epub")), demo.directory.filePath(QStringLiteral("a (2).epub")));
}

TEST_F(GuiTest, EveryKindOfNetworkHasItsPlaceInTheHome)
{
    StatusPanel panel(*demo.services);
    QStringList titles;
    for (const auto* label : panel.findChildren<QLabel*>()) {
        titles.append(label->text());
    }
    for (const auto group : {SourceGroup::I2p, SourceGroup::Hyphanet, SourceGroup::Capsule}) {
        EXPECT_TRUE(titles.contains(Texts::family(group))) << Texts::family(group).toStdString();
        EXPECT_FALSE(Texts::explanation(group).isEmpty());
    }
}

// ---- Others -------------------------------------------------------------------------------------------------

TEST(ResultModelTest, DescribesTheResults)
{
    Languages::apply(QStringLiteral("en"));
    ResultModel model;
    auto result = makeResult("<b>x</b>", "https://a.org/");
    result.alsoIn = {QStringLiteral("b"), QStringLiteral("c")};
    auto link = makeResult("Site", "https://b.org/");
    link.opensSearch = true;
    model.setResults({result, link});
    EXPECT_EQ(model.index(0, ResultModel::SourceName).data().toString(), QStringLiteral("s +2"));
    EXPECT_EQ(model.index(0, ResultModel::Title).data(Qt::ToolTipRole).toString(), QStringLiteral("&lt;b&gt;x&lt;/b&gt;"));
    EXPECT_EQ(model.index(1, ResultModel::Title).data().toString(), QStringLiteral("Search on Site"));
    EXPECT_FALSE(model.index(0, ResultModel::Peers).data().isValid());
    EXPECT_EQ(model.result({}), nullptr);
}

TEST(SingleInstanceTest, TheSecondOneActivatesTheFirst)
{
    const QString name = QStringLiteral("mse-test-%1").arg(QCoreApplication::applicationPid());
    SingleInstance first(name);
    ASSERT_TRUE(first.acquire(true));
    QSignalSpy activated(&first, &SingleInstance::activationRequested);
    SingleInstance second(name);
    EXPECT_FALSE(second.acquire(true));
    EXPECT_TRUE(activated.count() > 0 || activated.wait(2000));
}

#include "test_gui.moc"
