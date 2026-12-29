#include "gui/pages/SettingsPage.h"

#include "core/Folders.h"
#include "gui/Async.h"
#include "gui/Downloading.h"
#include "gui/Texts.h"
#include "gui/pages/AccountsPanel.h"
#include "gui/pages/AgentsPanel.h"
#include "gui/pages/ModelsPanel.h"
#include "gui/widgets/Widgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QSpinBox>
#include <QStyle>

namespace mse {
namespace {

struct Chapter
{
    const char* title;
    QList<SettingSection> sections;
};

/// The networks and the engines have one section each, with the options of the usual program.
const QList<Chapter>& chapters()
{
    static const QList<Chapter> list{
        {QT_TRANSLATE_NOOP("mse::SettingsPage", "Program"), {SettingSection::General, SettingSection::Appearance, SettingSection::Privacy}},
        {QT_TRANSLATE_NOOP("mse::SettingsPage", "Searches"), {SettingSection::Search, SettingSection::Sources, SettingSection::Accounts}},
        {QT_TRANSLATE_NOOP("mse::SettingsPage", "Downloads"), {SettingSection::Downloads, SettingSection::Torrent, SettingSection::Ed2k}},
        {QT_TRANSLATE_NOOP("mse::SettingsPage", "Networks"), {SettingSection::Network, SettingSection::Tor, SettingSection::I2p, SettingSection::Hyphanet}},
        {QT_TRANSLATE_NOOP("mse::SettingsPage", "Artificial intelligence"), {SettingSection::Assistant, SettingSection::Agents}}};
    return list;
}

constexpr int kSection = Qt::UserRole; ///< Index of the page of a line. Without a value for a title.

void markInvalid(QWidget* editor, bool invalid)
{
    editor->setProperty("invalid", invalid);
    editor->style()->unpolish(editor);
    editor->style()->polish(editor);
}

/// Text field that saves when it loses the focus.
class ListEdit final : public QPlainTextEdit
{
public:
    explicit ListEdit(std::function<void(const QStringList&)> save) : m_save(std::move(save)) {}

protected:
    void focusOutEvent(QFocusEvent* event) override
    {
        QPlainTextEdit::focusOutEvent(event);
        m_save(toPlainText().split(u'\n', Qt::SkipEmptyParts));
    }

private:
    std::function<void(const QStringList&)> m_save;
};

/// The wheel must scroll the page, not change the value under the pointer.
class WheelGuard final : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        const auto* widget = qobject_cast<QWidget*>(object);
        if (event->type() == QEvent::Wheel && widget && !widget->hasFocus()) {
            event->ignore();
            return true;
        }
        return false;
    }
};

} // namespace

SettingsPage::SettingsPage(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    setObjectName(QStringLiteral("page"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 14);
    auto* top = new QHBoxLayout;
    top->addWidget(titleLabel(tr("Settings")), 1);
    auto* filter = new QLineEdit;
    filter->setObjectName(QStringLiteral("settingsFilter"));
    filter->setPlaceholderText(tr("Find a setting"));
    filter->setClearButtonEnabled(true);
    filter->setMaximumWidth(260);
    connect(filter, &QLineEdit::textChanged, this, &SettingsPage::applyFilter);
    top->addWidget(filter);
    layout->addLayout(top);
    auto* content = new QHBoxLayout;
    m_sections = new QListWidget;
    m_sections->setObjectName(QStringLiteral("sections"));
    m_sections->setMaximumWidth(210);
    m_pages = new QStackedWidget;
    for (const auto& chapter : chapters()) {
        auto* title = new QListWidgetItem(tr(chapter.title).toUpper(), m_sections);
        title->setFlags(Qt::NoItemFlags);
        title->setSizeHint({0, fontMetrics().height() + 16});
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.82);
        small.setBold(true);
        title->setFont(small);
        for (const auto section : chapter.sections) {
            auto* item = new QListWidgetItem(Texts::section(section), m_sections);
            item->setSizeHint({0, fontMetrics().height() + 14}); // The view ignores the padding of the style.
            item->setData(kSection, m_pages->count());
            m_pages->addWidget(createSection(section));
            m_index.append(section);
        }
    }
    connect(m_sections, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (item && item->data(kSection).isValid()) {
            m_pages->setCurrentIndex(item->data(kSection).toInt());
        }
    });
    m_sections->setCurrentItem(itemOf(0));
    content->addWidget(m_sections);
    content->addWidget(m_pages, 1);
    layout->addLayout(content, 1);
    m_status = mutedLabel(tr("The changes are applied and saved immediately."));
    layout->addWidget(m_status);
}

void SettingsPage::showSection(SettingSection section)
{
    m_sections->setCurrentItem(itemOf(int(m_index.indexOf(section))));
}

QListWidgetItem* SettingsPage::itemOf(int section) const
{
    for (int i = 0; i < m_sections->count(); ++i) {
        const QVariant index = m_sections->item(i)->data(kSection);
        if (index.isValid() && index.toInt() == section) {
            return m_sections->item(i);
        }
    }
    return nullptr;
}

QWidget* SettingsPage::createSection(SettingSection section)
{
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("pageContent"));
    auto* form = new QFormLayout(page);
    form->setVerticalSpacing(12);
    form->setHorizontalSpacing(18);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const int index = m_pages->count();
    for (const auto& descriptor : settingDescriptors()) {
        if (descriptor.section != section) {
            continue;
        }
        if (const char* title = settingHeading(descriptor)) {
            auto* heading = new QLabel(Texts::setting(title));
            heading->setObjectName(QStringLiteral("cardTitle"));
            heading->setContentsMargins(0, form->rowCount() > 0 ? 14 : 0, 0, 0);
            form->addRow(heading);
            m_headings.append({index, {}, heading, heading});
        }
        const QString help = Texts::setting(descriptor.help);
        auto* cell = new QWidget;
        auto* column = new QVBoxLayout(cell);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(3);
        auto* editor = createEditor(descriptor);
        column->addWidget(editor);
        if (!help.isEmpty()) {
            column->addWidget(mutedLabel(help));
        }
        const QString text = Texts::setting(descriptor.label);
        auto* label = new QLabel(qobject_cast<QCheckBox*>(editor) ? QString() : text);
        label->setWordWrap(true);
        label->setMinimumWidth(190);
        label->setMaximumWidth(260);
        form->addRow(label, cell);
        m_rows.append({index, (text + u' ' + help + u' ' + QLatin1String(descriptor.key)).toLower(), label, cell});
    }
    addExtras(section, form);
    area->setWidget(page);
    return area;
}

bool SettingsPage::store(const SettingDescriptor& descriptor, const QJsonValue& value)
{
    auto settings = m_services.settings();
    if (const auto valid = writeSetting(settings, descriptor, value); !valid) {
        m_status->setText(Texts::error(valid.error()));
        return false;
    }
    if (readSetting(settings, descriptor) == readSetting(m_services.settings(), descriptor)) {
        return true;
    }
    const auto saved = m_services.setSettings(settings);
    m_status->setText(saved ? tr("Saved.") : Texts::error(saved.error()));
    emit changed(QLatin1String(descriptor.key));
    return true;
}

QWidget* SettingsPage::createEditor(const SettingDescriptor& descriptor)
{
    const QJsonValue current = readSetting(m_services.settings(), descriptor);
    const QString name = QLatin1String(descriptor.key);
    if (std::holds_alternative<bool Settings::*>(descriptor.member)) {
        auto* box = new QCheckBox(Texts::setting(descriptor.label));
        box->setObjectName(name);
        box->setChecked(current.toBool());
        connect(box, &QCheckBox::toggled, this, [this, &descriptor](bool on) { store(descriptor, on); });
        return box;
    }
    if (std::holds_alternative<int Settings::*>(descriptor.member)) {
        auto* spin = new QSpinBox;
        spin->setObjectName(name);
        spin->setRange(descriptor.minimum, descriptor.maximum);
        spin->setValue(current.toInt());
        spin->setSuffix(*descriptor.unit ? u' ' + Texts::setting(descriptor.unit) : QString());
        spin->setMaximumWidth(180);
        spin->setFocusPolicy(Qt::StrongFocus);
        spin->installEventFilter(new WheelGuard(spin));
        spin->setKeyboardTracking(false); // Waits for the end of the input.
        connect(spin, &QSpinBox::valueChanged, this, [this, &descriptor](int value) { store(descriptor, value); });
        return spin;
    }
    if (std::holds_alternative<QStringList Settings::*>(descriptor.member)) {
        auto* edit = new ListEdit([this, &descriptor](const QStringList& lines) {
            store(descriptor, QJsonArray::fromStringList(lines));
        });
        edit->setObjectName(name);
        QStringList lines;
        for (const auto& line : current.toArray()) {
            lines.append(line.toString());
        }
        edit->setPlainText(lines.join(u'\n'));
        edit->setLineWrapMode(QPlainTextEdit::NoWrap);
        edit->setFixedHeight(90);
        edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return edit;
    }
    if (!descriptor.choices.isEmpty()) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        for (const auto& [value, label] : descriptor.choices) {
            box->addItem(Texts::setting(label), value);
        }
        box->setCurrentIndex(std::max(0, box->findData(current.toString())));
        box->setMaximumWidth(320);
        box->setFocusPolicy(Qt::StrongFocus);
        box->installEventFilter(new WheelGuard(box));
        connect(box, &QComboBox::currentIndexChanged, this,
                [this, box, &descriptor] { store(descriptor, box->currentData().toString()); });
        return box;
    }
    if (descriptor.editor == SettingEditor::Model) {
        return createModelEditor(descriptor);
    }
    if (descriptor.editor != SettingEditor::Text) {
        return createPathEditor(descriptor);
    }
    auto* edit = new QLineEdit(current.toString());
    edit->setObjectName(name);
    connect(edit, &QLineEdit::editingFinished, this,
            [this, edit, &descriptor] { markInvalid(edit, !store(descriptor, edit->text())); });
    return edit;
}

QWidget* SettingsPage::createModelEditor(const SettingDescriptor& descriptor)
{
    m_model = new QComboBox;
    m_model->setObjectName(QLatin1String(descriptor.key));
    m_model->setMaximumWidth(420);
    m_model->setFocusPolicy(Qt::StrongFocus);
    m_model->installEventFilter(new WheelGuard(m_model));
    fillModels();
    connect(m_model, &QComboBox::activated, this, [this, &descriptor] {
        const Source* agent = m_services.sources().find(m_model->currentData().toString());
        if (agent && !agent->isLocal() && !allowAgents(this, m_services)) {
            fillModels();
            return;
        }
        store(descriptor, m_model->currentData().toString());
    });
    return m_model;
}

void SettingsPage::fillModels()
{
    m_model->clear();
    m_model->addItem(tr("Automatic, on this computer"), QString());
    for (const auto& model : m_services.models().models()) {
        if (m_services.models().isInstalled(model.id)) {
            m_model->addItem(model.name, QStringLiteral("local:") + model.id);
        }
    }
    for (const auto& agent : m_services.assistantAgents()) {
        m_model->addItem(tr("Agent %1").arg(agent.name), agent.id);
    }
    m_model->setCurrentIndex(std::max(0, m_model->findData(m_services.settings().assistantModel)));
}

QWidget* SettingsPage::createPathEditor(const SettingDescriptor& descriptor)
{
    const QString current = readSetting(m_services.settings(), descriptor).toString();
    auto* cell = new QWidget;
    auto* line = new QHBoxLayout(cell);
    line->setContentsMargins(0, 0, 0, 0);
    if (descriptor.editor == SettingEditor::FileManager) {
        auto* box = new QComboBox;
        box->setObjectName(QLatin1String(descriptor.key));
        box->setEditable(true);
        box->addItem(QString());
        box->addItems(installedFileManagers());
        box->setCurrentText(current);
        box->lineEdit()->setPlaceholderText(tr("Default of the desktop"));
        connect(box, &QComboBox::currentTextChanged, this, [this, &descriptor](const QString& text) { store(descriptor, text); });
        line->addWidget(box, 1);
        return cell;
    }
    auto* edit = new QLineEdit(current);
    edit->setObjectName(QLatin1String(descriptor.key));
    const auto save = [this, edit, &descriptor] { markInvalid(edit, !store(descriptor, edit->text())); };
    connect(edit, &QLineEdit::editingFinished, this, save);
    line->addWidget(edit, 1);
    line->addWidget(iconButton(QStringLiteral("folder"), tr("Browse"), this, [this, edit, save, &descriptor] {
        const QString title = Texts::setting(descriptor.label);
        const QString path = descriptor.editor == SettingEditor::File ? QFileDialog::getOpenFileName(this, title, edit->text())
                                                                      : QFileDialog::getExistingDirectory(this, title, edit->text());
        if (!path.isEmpty()) {
            edit->setText(path);
            save();
        }
    }));
    return cell;
}

void SettingsPage::addAction(QFormLayout* form, const QString& icon, const QString& text, std::function<void()> action)
{
    auto* button = iconButton(icon, text, this, std::move(action));
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    auto* label = new QLabel;
    form->addRow(label, button);
    m_rows.append({m_pages->count(), text.toLower(), label, button});
}

void SettingsPage::addNote(QFormLayout* form, const QString& text)
{
    auto* note = mutedLabel(text);
    note->setWordWrap(true);
    form->addRow(note);
    m_headings.append({m_pages->count(), {}, note, note});
}

void SettingsPage::addTest(QFormLayout* form, const QString& text, std::function<Result<QString>()> test)
{
    auto* cell = new QWidget;
    auto* line = new QHBoxLayout(cell);
    line->setContentsMargins(0, 0, 0, 0);
    auto* outcome = mutedLabel();
    auto* button = new QPushButton(text);
    connect(button, &QPushButton::clicked, this, [this, button, outcome, test = std::move(test)] {
        button->setEnabled(false);
        outcome->setText(tr("Testing…"));
        runAsync(button, test, [button, outcome](const Result<QString>& result) {
            button->setEnabled(true);
            outcome->setText(result ? tr("It works: %1").arg(*result) : Texts::error(result.error()));
        });
    });
    line->addWidget(button);
    line->addWidget(outcome, 1);
    auto* label = new QLabel;
    form->addRow(label, cell);
    m_rows.append({m_pages->count(), text.toLower(), label, cell});
}

void SettingsPage::addExtras(SettingSection section, QFormLayout* form)
{
    switch (section) {
    case SettingSection::General:
        addAction(form, QStringLiteral("download"), tr("Export the settings"), [this] {
            const QString path = QFileDialog::getSaveFileName(this, tr("Export the settings"), QStringLiteral("meta-search-engine-settings.json"));
            if (!path.isEmpty()) {
                const auto saved = writeFile(path, QJsonDocument(m_services.settings().toJson()).toJson());
                m_status->setText(saved ? tr("Saved. The passwords are not in this file.") : Texts::error(saved.error()));
            }
        });
        addAction(form, QStringLiteral("open"), tr("Import settings"), [this] {
            const QString path = QFileDialog::getOpenFileName(this, tr("Import settings"), {}, QStringLiteral("JSON (*.json)"));
            if (path.isEmpty()) {
                return;
            }
            const auto content = readFile(path, 4 * 1024 * 1024);
            const auto document = QJsonDocument::fromJson(content.value_or(QByteArray()));
            if (!document.isObject()) {
                showError(this, tr("This file does not contain settings."));
            } else if (confirm(this, tr("Replace every setting by those of this file?"))) {
                replaceAll(Settings::fromJson(document.object()));
            }
        });
        addAction(form, QStringLiteral("refresh"), tr("Restore the default settings"), [this] {
            if (confirm(this, tr("Restore every setting to its default value?"), tr("Your sources and your passwords are kept."))) {
                replaceAll(Settings::defaults());
            }
        });
        addAction(form, QStringLiteral("folder"), tr("Open the configuration folder"), [this] {
            if (const auto shown = revealInFileManager(m_services.settings().fileManager, m_services.paths().config); !shown) {
                showError(this, Texts::error(shown.error()));
            }
        });
        break;
    case SettingSection::Accounts: {
        auto* panel = new AccountsPanel(m_services);
        form->addRow(panel);
        const QString words = Texts::section(section) + u' ' + tr("User name and password") + QStringLiteral(" login torrent");
        m_rows.append({m_pages->count(), words.toLower(), panel, panel});
        break;
    }
    case SettingSection::Assistant: {
        auto* panel = new ModelsPanel(m_services);
        connect(panel, &ModelsPanel::changed, this, [this] {
            fillModels();
            emit changed(QStringLiteral("assistantModel"));
        });
        form->addRow(panel);
        m_rows.append({m_pages->count(), (Texts::section(section) + QStringLiteral(" llm qwen gguf")).toLower(), panel, panel});
        break;
    }
    case SettingSection::Agents: {
        auto* panel = new AgentsPanel(m_services);
        form->addRow(panel);
        m_rows.append({m_pages->count(), (Texts::section(section) + QStringLiteral(" mcp api key claude chatgpt openai gemini mistral ollama")).toLower(), panel, panel});
        break;
    }
    case SettingSection::Network:
        addAction(form, QStringLiteral("remove"), tr("Empty the memory of the answers"), [this] {
            m_services.clearCache();
            m_status->setText(tr("Done."));
        });
        break;
    case SettingSection::Privacy:
        addAction(form, QStringLiteral("remove"), tr("Delete the history"), [this] {
            if (m_services.database() && confirm(this, tr("Delete the whole history?"), tr("The links of the torrents are deleted too."))) {
                const auto done = m_services.database()->clearHistory();
                m_status->setText(done ? tr("Done.") : Texts::error(done.error()));
                emit historyCleared();
            }
        });
        break;
    case SettingSection::Downloads:
        addAction(form, QStringLiteral("folder"), tr("Open the folder of the finished downloads"), [this] {
            const Settings settings = m_services.settings();
            if (const auto shown = revealInFileManager(settings.fileManager, settings.finishedFolder()); !shown) {
                showError(this, Texts::error(shown.error()));
            }
        });
        break;
    case SettingSection::Tor:
        addTest(form, tr("Test the connection"), [this] { return m_services.checkTor(); });
        addAction(form, QStringLiteral("refresh"), tr("Change the exit address"), [this] {
            const auto done = m_services.tor().renewCircuits();
            m_status->setText(done ? tr("Done.") : Texts::error(done.error()));
        });
        break;
    case SettingSection::Ed2k:
        addNote(form, tr("The speeds and the networks change at once. The other options of this page apply at the next start of the program."));
        break;
    case SettingSection::I2p:
        addTest(form, tr("Test the connection"), [this]() -> Result<QString> {
            const auto port = m_services.i2p().port();
            return port ? Result<QString>(tr("%1 known computers").arg(m_services.i2p().state().routers)) : std::unexpected(port.error());
        });
        addNote(form, tr("The options of this page apply at the next start of the program."));
        break;
    case SettingSection::Hyphanet:
        addTest(form, tr("Test the connection"), [this] { return m_services.checkHyphanet(); });
        addNote(form, tr("The options of this page apply at the next start of the program."));
        break;
    default:
        break;
    }
}

void SettingsPage::showEvent(QShowEvent* event)
{
    // The other pages and the window of the verification also switch the networks.
    const QJsonObject values = m_services.settings().toJson();
    for (auto* box : findChildren<QCheckBox*>()) {
        if (const auto value = values.constFind(box->objectName()); value != values.constEnd() && value->isBool()) {
            const QSignalBlocker blocker(box);
            box->setChecked(value->toBool());
        }
    }
    QWidget::showEvent(event);
}

void SettingsPage::replaceAll(const Settings& settings)
{
    if (const auto saved = m_services.setSettings(settings); !saved) {
        showError(this, Texts::error(saved.error()));
    }
    emit replaced();
}

void SettingsPage::applyFilter(const QString& text)
{
    const QString words = text.trimmed().toLower();
    QSet<int> matching;
    for (const auto& row : std::as_const(m_rows)) {
        const bool match = row.text.contains(words);
        row.label->setVisible(match);
        row.editor->setVisible(match);
        if (match) {
            matching.insert(row.section);
        }
    }
    for (const auto& heading : std::as_const(m_headings)) {
        heading.label->setVisible(words.isEmpty());
    }
    QListWidgetItem* title = nullptr;
    for (int i = 0; i < m_sections->count(); ++i) {
        auto* item = m_sections->item(i);
        const QVariant index = item->data(kSection);
        const bool match = index.isValid() && matching.contains(index.toInt());
        item->setHidden(!match);
        if (!index.isValid()) {
            title = item;
        } else if (match && title) {
            title->setHidden(false);
        }
    }
    if (!matching.isEmpty() && !matching.contains(m_pages->currentIndex())) {
        m_sections->setCurrentItem(itemOf(*std::ranges::min_element(matching)));
    }
}

} // namespace mse
