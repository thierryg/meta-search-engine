/// @file ModelsPanel.h
#pragma once

#include "core/Services.h"

#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

namespace mse {

/// Language models of this computer: download, removal, and choice of the one that is used.
class ModelsPanel final : public QWidget
{
    Q_OBJECT

public:
    explicit ModelsPanel(Services& services, QWidget* parent = nullptr);
    ~ModelsPanel() override;

    void refresh();

signals:
    /// A model was added or removed.
    void changed();

private:
    [[nodiscard]] QStringList selected() const;
    void download();
    void add();
    void start(const QList<LocalModel>& wanted);
    void removeSelected();
    void updateButtons();
    void setProgress(const QString& id, int percent);

    Services& m_services;
    QTreeWidget* m_list;
    QPushButton* m_download;
    QPushButton* m_add;
    QPushButton* m_stop;
    QPushButton* m_remove;
    QLabel* m_status;
    std::stop_source m_cancel;
    QList<LocalModel> m_added; ///< Models out of the catalog, until their file is complete.
    QHash<QString, int> m_progress; ///< Percentage of the running downloads.
};

} // namespace mse
