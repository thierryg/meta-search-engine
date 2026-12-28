#include "gui/widgets/RecentSearches.h"

#include "gui/Theme.h"
#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/Widgets.h"

#include <QVBoxLayout>

namespace mse {

RecentSearches::RecentSearches(Services& services, QWidget* parent) : QWidget(parent), m_services(services)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 6);
    auto* title = new QLabel(tr("Resume a search"));
    title->setObjectName(QStringLiteral("cardTitle"));
    layout->addWidget(title);
    m_buttons = new QWidget;
    new FlowLayout(8, m_buttons);
    layout->addWidget(m_buttons);
    refresh();
}

void RecentSearches::refresh()
{
    constexpr int kCount = 8;
    constexpr int kLongest = 40;
    qDeleteAll(m_buttons->findChildren<QPushButton*>(QString(), Qt::FindDirectChildrenOnly));
    const auto entries = m_services.database() ? m_services.database()->history(kCount).value_or(QList<HistoryEntry>()) : QList<HistoryEntry>();
    for (const auto& entry : entries) {
        const QString text = entry.query.text;
        // An ampersand would underline the next letter.
        auto* button = new QPushButton(Theme::icon(QStringLiteral("library")), QString(text.size() > kLongest ? text.left(kLongest) + u'…' : text).replace(u'&', QLatin1String("&&")));
        button->setProperty("chip", true);
        button->setToolTip(tr("%1 results, %2").arg(entry.results).arg(QLocale().toString(entry.date, QLocale::ShortFormat)));
        connect(button, &QPushButton::clicked, this, [this, query = entry.query] { emit chosen(query); });
        m_buttons->layout()->addWidget(button);
    }
    setVisible(!entries.isEmpty());
}

} // namespace mse
