#include "gui/dialogs/ModelDialog.h"

#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/widgets/Widgets.h"

#include <QDialogButtonBox>

namespace mse {

ModelDialog::ModelDialog(LocalModels& models, QWidget* parent) : QDialog(parent), m_models(models)
{
    setWindowTitle(tr("Download another model"));
    resize(640, 420);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(mutedLabel(tr("Paste the address of a model of huggingface.co that contains files GGUF. Nobody of this project has tested these models: "
                                    "read their license, and prefer a file named Q4_K_M.")));
    auto* line = new QHBoxLayout;
    m_address = new QLineEdit;
    m_address->setObjectName(QStringLiteral("modelAddress"));
    m_address->setPlaceholderText(QStringLiteral("https://huggingface.co/ggml-org/Qwen3-1.7B-GGUF"));
    line->addWidget(m_address, 1);
    m_search = iconButton(QStringLiteral("search"), tr("Find the files"), this, [this] { search(); });
    m_search->setObjectName(QStringLiteral("findModel"));
    m_search->setDefault(true); // The key Enter searches first.
    line->addWidget(m_search);
    layout->addLayout(line);
    m_files = columnList({tr("File"), tr("Download"), tr("Memory"), tr("State")});
    m_files->setObjectName(QStringLiteral("modelFiles"));
    m_files->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(m_files, &QTreeWidget::itemSelectionChanged, this, &ModelDialog::updateButton);
    layout->addWidget(m_files, 1);
    m_status = mutedLabel();
    layout->addWidget(m_status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_download = buttons->addButton(tr("Download"), QDialogButtonBox::AcceptRole);
    m_download->setAutoDefault(false);
    m_download->setEnabled(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

ModelDialog::~ModelDialog()
{
    m_cancel.request_stop();
}

LocalModel ModelDialog::model() const
{
    const auto selected = m_files->selectedItems();
    return selected.isEmpty() ? LocalModel{} : m_found.value(selected.first()->data(0, Qt::UserRole).toInt());
}

void ModelDialog::search()
{
    if (m_address->text().trimmed().isEmpty()) {
        return;
    }
    m_search->setEnabled(false);
    m_found.clear();
    m_files->clear();
    m_status->setText(tr("Searching…"));
    runAsync(this, [&models = m_models, address = m_address->text(), stop = m_cancel.get_token()] { return models.find(address, stop); },
             [this](const Result<QList<LocalModel>>& found) { display(found); });
}

void ModelDialog::display(const Result<QList<LocalModel>>& found)
{
    m_search->setEnabled(true);
    if (!found) {
        m_status->setText(Texts::error(found.error()));
        return;
    }
    m_found = *found;
    const QString license = m_found.first().license;
    m_status->setText(license.isEmpty() ? tr("The author does not give the license.") : tr("License: %1").arg(license));
    int chosen = 0;
    for (int index = 0; index < m_found.size(); ++index) {
        const auto& model = m_found[index];
        addRow(m_files, {model.name, formatSize(model.size), formatSize(qint64{model.memoryMiB} * 1048576), m_models.isInstalled(model.id) ? tr("Installed") : QString()}, index);
        if (model.url.path().contains(QLatin1String("Q4_K_M"), Qt::CaseInsensitive)) { // The usual compromise.
            chosen = index;
        }
    }
    m_files->topLevelItem(chosen)->setSelected(true);
}

void ModelDialog::updateButton()
{
    const auto chosen = model();
    m_download->setEnabled(!chosen.id.isEmpty() && !m_models.isInstalled(chosen.id));
}

} // namespace mse
