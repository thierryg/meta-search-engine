#include "gui/ResultModel.h"

#include "gui/Texts.h"
#include "gui/Theme.h"

#include <QLocale>

#include <algorithm>

namespace mse {

void ResultModel::setResults(QList<SearchResult> results)
{
    beginResetModel();
    m_results = std::move(results);
    endResetModel();
}

bool ResultModel::contains(const QString& scheme) const
{
    return std::ranges::any_of(m_results, [&scheme](const auto& result) { return result.url.scheme() == scheme; });
}

const SearchResult* ResultModel::result(const QModelIndex& index) const
{
    return index.isValid() && index.row() < m_results.size() ? &m_results[index.row()] : nullptr;
}

int ResultModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_results.size());
}

int ResultModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant ResultModel::data(const QModelIndex& index, int role) const
{
    const SearchResult* item = result(index);
    if (!item) {
        return {};
    }
    if (role == Qt::ToolTipRole && index.column() == Title) {
        return item->title.toHtmlEscaped();
    }
    if (role == Qt::DecorationRole) {
        if (index.column() == Type && item->category) {
            return Theme::icon(categoryId(*item->category), &Theme::Colors::muted);
        }
        if (index.column() == Title && (item->chosen || item->opensSearch)) {
            return Theme::icon(item->chosen ? QStringLiteral("assistant") : QStringLiteral("open"), item->chosen ? &Theme::Colors::accent : &Theme::Colors::muted);
        }
        return {};
    }
    if (role == Qt::TextAlignmentRole && (index.column() == Size || index.column() == Peers)) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role != Qt::DisplayRole) {
        return {};
    }
    switch (index.column()) {
    case Title: return item->opensSearch ? tr("Search on %1").arg(item->title) : item->title;
    case Type: return item->category ? Texts::category(*item->category) : QString();
    case Size: return formatSize(item->size);
    case Date: return item->date.isValid() ? QLocale().toString(item->date.date(), QLocale::ShortFormat) : QString();
    case Peers: return item->seeders >= 0 ? QVariant(item->seeders) : QVariant();
    case SourceName:
        return item->alsoIn.isEmpty() ? item->sourceName : QStringLiteral("%1 +%2").arg(item->sourceName).arg(item->alsoIn.size());
    case FileId: return item->hash.toUpper();
    default: return {};
    }
}

QVariant ResultModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
    case Title: return tr("Title");
    case Type: return tr("Type");
    case Size: return tr("Size");
    case Date: return tr("Date");
    case Peers: return tr("Peers");
    case SourceName: return tr("Source");
    case FileId: return tr("File ID");
    default: return {};
    }
}

} // namespace mse
