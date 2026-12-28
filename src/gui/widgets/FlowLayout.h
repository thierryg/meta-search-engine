/// @file FlowLayout.h
#pragma once

#include <QLayout>
#include <QWidget>

namespace mse {

/// Places the widgets from left to right, on as many lines as the width requires.
class FlowLayout final : public QLayout
{
public:
    explicit FlowLayout(int spacing = 8, QWidget* parent = nullptr) : QLayout(parent)
    {
        setContentsMargins(0, 0, 0, 0);
        setSpacing(spacing);
    }
    ~FlowLayout() override { qDeleteAll(m_items); }

    void addItem(QLayoutItem* item) override { m_items.append(item); }
    [[nodiscard]] int count() const override { return int(m_items.size()); }
    [[nodiscard]] QLayoutItem* itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem* takeAt(int index) override { return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr; }
    [[nodiscard]] Qt::Orientations expandingDirections() const override { return {}; }
    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int width) const override { return arrange({0, 0, width, 0}, false); }
    [[nodiscard]] QSize sizeHint() const override { return minimumSize(); }
    [[nodiscard]] QSize minimumSize() const override
    {
        QSize size;
        for (const auto* item : m_items) {
            size = size.expandedTo(item->minimumSize());
        }
        return size;
    }
    void setGeometry(const QRect& area) override
    {
        QLayout::setGeometry(area);
        arrange(area, true);
    }

private:
    /// Returns the height of the lines.
    int arrange(const QRect& area, bool apply) const
    {
        int x = area.x();
        int y = area.y();
        int line = 0;
        for (auto* item : m_items) {
            if (item->isEmpty()) { // Hidden widget.
                continue;
            }
            const QSize size = item->sizeHint();
            if (x > area.x() && x + size.width() > area.right() + 1) {
                x = area.x();
                y += line + spacing();
                line = 0;
            }
            if (apply) {
                item->setGeometry({QPoint(x, y), size});
            }
            x += size.width() + spacing();
            line = std::max(line, size.height());
        }
        return y + line - area.y();
    }

    QList<QLayoutItem*> m_items;
};

} // namespace mse
