/// @file ResultModel.h
/// Table of the results.
#pragma once

#include "core/Types.h"

#include <QAbstractTableModel>

namespace mse {

class ResultModel final : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { Title, Type, Size, Date, Peers, SourceName, FileId, ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setResults(QList<SearchResult> results);
    /// True when a result has a link of this scheme.
    [[nodiscard]] bool contains(const QString& scheme) const;
    [[nodiscard]] const SearchResult* result(const QModelIndex& index) const;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QList<SearchResult> m_results;
};

} // namespace mse
