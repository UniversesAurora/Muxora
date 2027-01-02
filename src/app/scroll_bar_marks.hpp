#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickItem>

namespace terminal_view {
class TerminalView;
}

namespace muxora {

// Lines on a terminal's scroll bar: where commands are, and where a search has
// found something. A click on one goes there. They show together with the bar,
// and as long as a search goes on.
class ScrollBarMarks final : public QQuickItem {
    Q_OBJECT

public:
    ScrollBarMarks(terminal_view::TerminalView& view, QQuickItem& bar);

    void setWanted(bool wanted);
    [[nodiscard]] bool contains(const QPointF& point) const override;

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void updatePolish() override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    struct Mark {
        qint64 row = 0;
        QColor color;
        bool match = false; // Else a command.
    };

    void updateVisibility();
    [[nodiscard]] qreal inset() const;
    [[nodiscard]] QRectF rectangle(const Mark& mark) const;
    // The nearest one there.
    [[nodiscard]] const Mark* markAt(const QPointF& point) const;

    terminal_view::TerminalView& view_;
    QQuickItem& bar_;
    QQuickItem* knob_;
    QList<Mark> marks_;
    qint64 totalRows_ = 0;
    bool wanted_ = false;
};

} // namespace muxora
