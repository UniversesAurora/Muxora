#include "scroll_bar_marks.hpp"

#include <terminal_core/shared_terminal.hpp>
#include <terminal_view/terminal_view.hpp>

#include <QMouseEvent>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <algorithm>
#include <cmath>
#include <utility>

using terminal_core::Command;
using terminal_core::Terminal;
using terminal_view::TerminalView;

namespace muxora {

ScrollBarMarks::ScrollBarMarks(TerminalView& view, QQuickItem& bar)
    : QQuickItem(&bar)
    , view_(view)
    , bar_(bar)
    , knob_(bar.property("contentItem").value<QQuickItem*>())
{
    setObjectName(QStringLiteral("TerminalScrollBarMarks"));
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::LeftButton);
    setCursor(Qt::ArrowCursor);
    setZ(1); // Over the knob.
    setSize(bar.size());
    connect(&bar, &QQuickItem::widthChanged, this, [this] { setWidth(bar_.width()); });
    connect(&bar, &QQuickItem::heightChanged, this, [this] { setHeight(bar_.height()); });
    connect(knob_, &QQuickItem::opacityChanged, this, &ScrollBarMarks::updateVisibility);
    connect(&view, &TerminalView::searchChanged, this, [this] {
        updateVisibility();
        polish();
    });
    // Once for each frame.
    connect(view.terminal().get(), &terminal_core::SharedTerminal::changed, this, [this] { polish(); });
    updateVisibility();
}

void ScrollBarMarks::setWanted(bool wanted)
{
    wanted_ = wanted;
    updateVisibility();
}

void ScrollBarMarks::updateVisibility()
{
    setOpacity(view_.searchProgress().found > 0 ? 1 : knob_->opacity());
    setVisible(wanted_ && opacity() > 0);
    if (isVisible())
        polish();
}

qreal ScrollBarMarks::inset() const
{
    return bar_.property("topPadding").toReal(); // Above and below the knob's track, and beside it.
}

QRectF ScrollBarMarks::rectangle(const Mark& mark) const
{
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    const auto whole = [ratio](qreal value) { return std::round(value * ratio) / ratio; };
    const qreal height = std::max(1 / ratio, whole(inset() * 2 / 3)), middle = whole(width() / 2);
    const qreal y = inset() + (this->height() - 2 * inset() - height) * qreal(mark.row) / qreal(std::max<qint64>(totalRows_ - 1, 1));
    const qreal left = whole(inset()), right = whole(width() - inset());
    return mark.match ? QRectF(middle, whole(y), right - middle, height) : QRectF(left, whole(y), middle - left, height);
}

const ScrollBarMarks::Mark* ScrollBarMarks::markAt(const QPointF& point) const
{
    if (!QQuickItem::contains(point) || knob_->contains(mapToItem(knob_, point)))
        return nullptr;
    const Mark* nearest = nullptr;
    std::pair distance(true, inset()); // They are thin. In the same column first.
    for (const Mark& mark : marks_) {
        const QRectF line = rectangle(mark);
        const qreal away = std::abs(line.center().y() - point.y());
        const std::pair to(point.x() < line.left() || point.x() > line.right(), away);
        if (away <= inset() && to <= distance) {
            nearest = &mark;
            distance = to;
        }
    }
    return nearest;
}

bool ScrollBarMarks::contains(const QPointF& point) const
{
    return markAt(point);
}

void ScrollBarMarks::mousePressEvent(QMouseEvent* event)
{
    const Mark* mark = markAt(event->position());
    if (!mark)
        return event->ignore();
    // Something found shows with what is around it, a command with its output.
    const qreal above = mark->match ? view_.scrollSize() / 2 : 0;
    view_.scrollTo(std::max(0.0, qreal(mark->row) / qreal(totalRows_) - above));
}

void ScrollBarMarks::updatePolish()
{
    if (!isVisible())
        return;
    marks_.clear();
    view_.terminal()->access([this](const Terminal& terminal) {
        const terminal_core::Colors colors = terminal.colors();
        const terminal_core::BufferSize size = terminal.bufferSize();
        totalRows_ = size.historyRows + size.rows;
        for (const Command& command : terminal.commands()) {
            using enum Command::State;
            const terminal_core::Rgb color = command.state == Failed ? colors.palette[1]
                : command.state == Succeeded                         ? colors.palette[2]
                : command.state == Running                           ? colors.palette[4]
                                                                     : colors.foreground;
            marks_.append({command.row, QColor::fromRgba(color)});
        }
        // Of more than one on a line of pixels only one shows.
        for (const qint64 row : terminal.matchRows(std::max<qint64>(1, totalRows_ / std::max(1, int(height())))))
            marks_.append({row, QColor::fromRgba(colors.palette[3]), true});
    });
    update();
}

QSGNode* ScrollBarMarks::updatePaintNode(QSGNode* node, UpdatePaintNodeData*)
{
    // Most of a great many lie on each other.
    QList<std::pair<QRectF, QColor>> lines;
    for (const Mark& mark : marks_) {
        const QRectF line = rectangle(mark);
        if (!lines.isEmpty() && lines.constLast().first == line)
            lines.last().second = mark.color;
        else
            lines.append({line, mark.color});
    }
    auto* marks = static_cast<QSGGeometryNode*>(node);
    if (!marks) {
        marks = new QSGGeometryNode;
        marks->setMaterial(new QSGVertexColorMaterial);
        marks->setFlag(QSGNode::OwnsMaterial);
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        marks->setGeometry(geometry);
        marks->setFlag(QSGNode::OwnsGeometry);
    }
    marks->geometry()->allocate(int(lines.size()) * 6);
    QSGGeometry::ColoredPoint2D* vertex = marks->geometry()->vertexDataAsColoredPoint2D();
    for (const auto& [line, color] : std::as_const(lines)) {
        for (const QPointF& corner : {line.topLeft(), line.topRight(), line.bottomLeft(), line.topRight(), line.bottomRight(), line.bottomLeft()})
            vertex++->set(float(corner.x()), float(corner.y()), uchar(color.red()), uchar(color.green()), uchar(color.blue()), 255);
    }
    marks->markDirty(QSGNode::DirtyGeometry);
    return marks;
}

void ScrollBarMarks::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    update();
}

} // namespace muxora
