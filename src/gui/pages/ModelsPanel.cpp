#include "gui/pages/ModelsPanel.h"

#include "core/Folders.h"
#include "gui/Async.h"
#include "gui/Texts.h"
#include "gui/dialogs/ModelDialog.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QDir>

namespace mse {

ModelsPanel::ModelsPanel(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mutedLabel(m_services.models().isAvailable()
                                     ? tr("A model runs inside this program, on the processor. Your sentences stay on this computer. The program downloads the model once, "
                                          "from huggingface.co, and verifies it.")
                                     : tr("This program was compiled without the local models. An AI agent can still be the assistant.")));
    m_list = columnList({tr("Model"), tr("State"), tr("Download"), tr("Memory"), tr("Best results")});
    m_list->setObjectName(QStringLiteral("models"));
    m_list->setMinimumHeight(290);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &ModelsPanel::updateButtons);
    layout->addWidget(m_list);
    auto* actions = new FlowLayout(8);
    m_download = iconButton(QStringLiteral("download"), tr("Download"), this, [this] { download(); });
    m_download->setObjectName(QStringLiteral("downloadModel"));
    m_add = iconButton(QStringLiteral("add"), tr("Another model"), this, [this] { add(); });
    m_add->setObjectName(QStringLiteral("addModel"));
    m_add->setToolTip(tr("Download any model in the format GGUF from huggingface.co."));
    m_stop = iconButton(QStringLiteral("stop"), tr("Stop"), this, [this] { m_cancel.request_stop(); });
    m_remove = iconButton(QStringLiteral("remove"), tr("Delete"), this, [this] { removeSelected(); });
    auto* folder = iconButton(QStringLiteral("folder"), tr("Folder of the models"), this, [this] {
        QDir().mkpath(m_services.models().directory());
        if (const auto shown = revealInFileManager(m_services.settings().fileManager, m_services.models().directory()); !shown) {
            showError(this, Texts::error(shown.error()));
        }
    });
    folder->setToolTip(tr("Other models in the format GGUF can be copied there."));
    for (auto* button : {m_download, m_add, m_stop, m_remove, folder}) {
        actions->addWidget(button);
    }
    actions->addWidget(selectionButtons(m_list));
    layout->addLayout(actions);
    m_status = mutedLabel();
    layout->addWidget(m_status);
    refresh();
}

ModelsPanel::~ModelsPanel()
{
    m_cancel.request_stop();
}

QStringList ModelsPanel::selected() const
{
    QStringList ids;
    for (const auto* item : m_list->selectedItems()) {
        ids.append(item->data(0, Qt::UserRole).toString());
    }
    return ids;
}

void ModelsPanel::refresh()
{
    const QStringList ids = selected();
    m_list->clear();
    const auto& models = m_services.models();
    auto list = models.models();
    for (const auto& model : std::as_const(m_added)) {
        if (std::ranges::find(list, model.id, &LocalModel::id) == list.end()) {
            list.append(model);
        }
    }
    for (const auto& model : std::as_const(list)) {
        const bool installed = models.isInstalled(model.id);
        const QString state = m_progress.contains(model.id) ? QStringLiteral("%1 %").arg(m_progress[model.id]) : installed ? tr("Installed") : QString();
        auto* item = addRow(m_list, {model.recommended ? tr("%1 (recommended)").arg(model.name) : model.name, state, formatSize(model.size),
                                     formatSize(qint64{model.memoryMiB} * 1048576), model.ranks ? tr("Yes") : tr("No")}, model.id);
        item->setToolTip(0, (model.description + u'\n' + model.license).trimmed().toHtmlEscaped());
        item->setToolTip(4, tr("Only the largest models compare the results well enough to choose the best ones."));
        item->setSelected(ids.contains(model.id));
    }
    updateButtons();
}

void ModelsPanel::updateButtons()
{
    const auto ids = selected();
    const auto& models = m_services.models();
    const auto installed = [&models](const QString& id) { return models.isInstalled(id); };
    m_download->setEnabled(models.isAvailable() && m_progress.isEmpty() && !std::ranges::all_of(ids, installed));
    m_add->setEnabled(models.isAvailable() && m_progress.isEmpty());
    m_remove->setEnabled(m_progress.isEmpty() && std::ranges::any_of(ids, installed));
    m_stop->setEnabled(!m_progress.isEmpty());
}

void ModelsPanel::setProgress(const QString& id, int percent)
{
    m_progress[id] = percent;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        if (auto* item = m_list->topLevelItem(i); item->data(0, Qt::UserRole).toString() == id) {
            item->setText(1, QStringLiteral("%1 %").arg(percent));
        }
    }
}

void ModelsPanel::download()
{
    QList<LocalModel> wanted;
    qint64 size = 0;
    for (const auto& model : modelCatalog() + m_added) {
        if (selected().contains(model.id) && !m_services.models().isInstalled(model.id)) {
            wanted.append(model);
            size += model.size;
        }
    }
    if (wanted.isEmpty() || !confirm(this, tr("Download %1?").arg(formatSize(size)), tr("From huggingface.co. An interrupted download continues later."))) {
        return;
    }
    start(wanted);
}

void ModelsPanel::add()
{
    ModelDialog dialog(m_services.models(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto model = dialog.model();
    if (std::ranges::find(modelCatalog(), model.id, &LocalModel::id) == modelCatalog().end()) {
        m_added.removeIf([&model](const LocalModel& other) { return other.id == model.id; });
        m_added.append(model); // Stays in the list after an interruption, to continue.
    }
    start({model});
}

void ModelsPanel::start(const QList<LocalModel>& wanted)
{
    m_cancel = std::stop_source();
    m_status->clear();
    for (const auto& model : wanted) {
        m_progress[model.id] = 0;
    }
    refresh();
    runAsync(this,
             [wanted, stop = m_cancel.get_token(), panel = QPointer<ModelsPanel>(this), &models = m_services.models()] {
                 Status first;
                 for (const auto& model : wanted) {
                     const QString id = model.id;
                     int shown = -1;
                     const auto done = models.download(model, [&](qint64 now, qint64 total) {
                         if (const int percent = int(now * 100 / total); percent != shown) {
                             shown = percent;
                             QMetaObject::invokeMethod(qApp, [panel, id, percent] {
                                 if (panel) {
                                     panel->setProgress(id, percent);
                                 }
                             }, Qt::QueuedConnection);
                         }
                     }, stop);
                     first = first ? done : first;
                 }
                 return first;
             },
             [this](const Status& done) {
                 m_progress.clear();
                 m_status->setText(done ? tr("The model is ready.") : Texts::error(done.error()));
                 refresh();
                 emit changed();
             });
}

void ModelsPanel::removeSelected()
{
    if (!confirm(this, tr("Delete the selected models?"))) {
        return;
    }
    for (const auto& id : selected()) {
        if (const auto removed = m_services.models().remove(id); !removed) {
            showError(this, Texts::error(removed.error()));
        }
    }
    refresh();
    emit changed();
}

} // namespace mse
