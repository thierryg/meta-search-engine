/// @file ModelDialog.h
#pragma once

#include "core/LocalModels.h"

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace mse {

/// Finds a language model on huggingface.co from its address, and chooses one of its files.
class ModelDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit ModelDialog(LocalModels& models, QWidget* parent = nullptr);
    ~ModelDialog() override;

    /// The chosen file, after the dialog was accepted.
    [[nodiscard]] LocalModel model() const;

private:
    void search();
    void display(const Result<QList<LocalModel>>& found);
    void updateButton();

    LocalModels& m_models;
    QList<LocalModel> m_found;
    QLineEdit* m_address;
    QPushButton* m_search;
    QTreeWidget* m_files;
    QLabel* m_status;
    QPushButton* m_download;
    std::stop_source m_cancel;
};

} // namespace mse
