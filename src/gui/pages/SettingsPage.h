/// @file SettingsPage.h
#pragma once

#include "core/Services.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QStackedWidget>

namespace mse {

/// Every preference. The editors are created from settingDescriptors(), so a new entry of
/// the table appears here without any other change. Each change is applied and saved at once.
class SettingsPage final : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsPage(Services& services, QWidget* parent = nullptr);

    void showSection(SettingSection section);

signals:
    /// Emitted after a change was saved, with the key of the setting.
    void changed(const QString& key);
    /// Every setting was replaced (import or reset).
    void replaced();
    void historyCleared();

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct Row
    {
        int section;
        QString text; ///< Content for the search field, in lower case.
        QWidget* label;
        QWidget* editor;
    };

    [[nodiscard]] QWidget* createSection(SettingSection section);
    [[nodiscard]] QWidget* createEditor(const SettingDescriptor& descriptor);
    [[nodiscard]] QWidget* createModelEditor(const SettingDescriptor& descriptor);
    /// Lists the installed models and the agents that can be the assistant.
    void fillModels();
    [[nodiscard]] QWidget* createPathEditor(const SettingDescriptor& descriptor);
    void addExtras(SettingSection section, QFormLayout* form);
    void addAction(QFormLayout* form, const QString& icon, const QString& text, std::function<void()> action);
    /// Button that runs a slow test and displays its outcome next to it.
    void addTest(QFormLayout* form, const QString& text, std::function<Result<QString>()> test);
    /// Returns false when the value was refused.
    bool store(const SettingDescriptor& descriptor, const QJsonValue& value);
    void replaceAll(const Settings& settings);
    void applyFilter(const QString& text);
    /// Line of a section in the list, which also contains titles.
    [[nodiscard]] QListWidgetItem* itemOf(int section) const;
    void addNote(QFormLayout* form, const QString& text);

    Services& m_services;
    QListWidget* m_sections;
    QStackedWidget* m_pages;
    QList<SettingSection> m_index; ///< Section of each page.
    QLabel* m_status;
    QComboBox* m_model{nullptr};
    QList<Row> m_rows;
    QList<Row> m_headings; ///< Hidden while a word is searched.
};

} // namespace mse
