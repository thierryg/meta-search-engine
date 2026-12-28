/// @file SearchPage.h
#pragma once

#include "core/Services.h"
#include "gui/ResultModel.h"
#include "gui/widgets/FamilyBar.h"
#include "gui/widgets/SizeField.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeView>

#include <stop_token>

class QStackedWidget;

namespace mse {

/// Search form, results and details of the selected result. Before the first search, shows what
/// works. The words can be a sentence: the assistant then fills the visible form, which the user
/// can correct, and chooses the best results.
class SearchPage final : public QWidget
{
    Q_OBJECT

public:
    explicit SearchPage(Services& services, QWidget* parent = nullptr);

    /// Fills the form with a query and starts it.
    void run(const SearchQuery& query);
    [[nodiscard]] SearchQuery query() const;
    /// Fills the form.
    void setQuery(const SearchQuery& query);
    /// Remembers the filters, when the settings ask for it.
    void saveFilters() const;
    /// Applies the settings that concern this page.
    void applySettings();
    void focusSearch();

signals:
    void favoritesChanged();
    void historyChanged();
    void sourcesRequested(mse::SourceGroup group);
    void settingsRequested(mse::SettingSection section);
    /// The user accepted a network, which must now be connected.
    void ed2kRequested();
    void torRequested();
    /// Verification of every connection.
    void checkRequested();

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    [[nodiscard]] QWidget* createSearchBox();
    [[nodiscard]] QWidget* createFilters();
    [[nodiscard]] QWidget* createResults();
    [[nodiscard]] QWidget* createDetails();
    void start();
    void launch(const SearchQuery& query);
    void stop();
    /// Reads the sentence with the assistant, then starts the search.
    void understand();
    /// Asks the assistant for the best results.
    void rank();
    /// Displays the active filters as buttons that remove them.
    void updateChips();
    void updateMode();
    [[nodiscard]] bool isBusy() const;
    void updateResults();
    void updateStatus();
    void updateDetails();
    void showOutcomes();
    void openSelected();
    void downloadSelected();
    void copySelected();
    void addFavorite();
    [[nodiscard]] const SearchResult* selected() const;
    /// Every selected result, in the order of the list.
    [[nodiscard]] QList<SearchResult> selection() const;

    Services& m_services;
    ResultModel m_model;
    SearchQuery m_current; ///< Query of the displayed results; the form may differ.
    QTimer m_refresh;
    std::stop_source m_thinking;
    bool m_understanding{false};
    bool m_choosing{false};
    bool m_byModel{false};       ///< The assistant wrote m_current with a model.
    QStringList m_plannedGroups; ///< Families chosen by the last sentence.
    QList<SearchResult> m_ranked; ///< Results in the order of the assistant.
    QLineEdit* m_text;
    QPushButton* m_search;
    QList<QPushButton*> m_categories;
    FamilyBar* m_families;
    QComboBox* m_topic;
    QFrame* m_box;
    QLabel* m_hero;
    QPushButton* m_plain; ///< Search in plain words.
    QPushButton* m_toggle;
    QWidget* m_chips;
    QStackedWidget* m_stack; ///< What works, or the results.
    QWidget* m_filters;
    QLineEdit* m_excluded;
    QLineEdit* m_within;
    QComboBox* m_sort;
    QLineEdit* m_extensions;
    SizeField* m_minSize;
    SizeField* m_maxSize;
    QSpinBox* m_minSources;
    QComboBox* m_network;
    QCheckBox* m_useAfter;
    QDateEdit* m_after;
    QCheckBox* m_useBefore;
    QDateEdit* m_before;
    QComboBox* m_language;
    QTreeView* m_results;
    QProgressBar* m_progress;
    QLabel* m_status;
    QPushButton* m_more;
    QPushButton* m_clear;
    QPushButton* m_outcomes;
    QWidget* m_details;
    QLabel* m_detailTitle;
    QLabel* m_detailText;
    QLabel* m_detailInfo;
    QPushButton* m_download;
    QPushButton* m_copyTorrent; ///< Only visible for the torrents.
    QLabel* m_detailTorrent;
    QList<QPushButton*> m_actions;
};

} // namespace mse
