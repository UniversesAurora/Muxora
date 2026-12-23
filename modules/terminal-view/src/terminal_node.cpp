#include "terminal_node.hpp"

#include <QMatrix4x4>
#include <algorithm>
#include <cstring>
#include <utility>

namespace terminal_view::detail {

using terminal_core::CursorShape;
using terminal_core::Rgb;
using terminal_core::Row;

TerminalNode::Layer::Layer(CellMaterial* material)
    : geometry_(cellAttributes(), 0, 0, QSGGeometry::UnsignedShortType)
{
    // Members die with this node; the parent must not delete them again.
    setFlag(OwnedByParent, false);
    node_.setFlag(OwnedByParent, false);
    geometry_.setDrawingMode(QSGGeometry::DrawTriangles);
    node_.setGeometry(&geometry_);
    node_.setMaterial(material);
    appendChildNode(&node_);
}

void TerminalNode::Layer::setVertices(const QList<CellVertex>& vertices)
{
    const auto quads = int(vertices.size() / 4);
    geometry_.allocate(quads * 4, quads * 6);
    std::memcpy(geometry_.vertexData(), vertices.constData(), size_t(vertices.size()) * sizeof(CellVertex));
    quint16* index = geometry_.indexDataAsUShort();
    for (int quad = 0; quad < quads; ++quad) {
        const auto first = quint16(quad * 4);
        for (const int corner : {0, 1, 2, 2, 1, 3})
            *index++ = quint16(first + corner);
    }
    node_.markDirty(DirtyGeometry);
}

void TerminalNode::Layer::moveTo(const QPointF& position)
{
    if (position_ == position)
        return;
    position_ = position;
    QMatrix4x4 matrix;
    matrix.translate(float(position.x()), float(position.y()));
    setMatrix(matrix);
}

TerminalNode::TerminalNode(std::shared_ptr<GlyphAtlas> atlas)
    : atlas_(std::move(atlas))
    , material_(atlas_)
    , background_(std::make_unique<Layer>(&material_))
    , link_(std::make_unique<Layer>(&material_))
    , cursor_(std::make_unique<Layer>(&material_))
    , composition_(std::make_unique<Layer>(&material_))
{
    appendChildNode(background_.get());
    appendChildNode(link_.get());
    appendChildNode(cursor_.get());
    appendChildNode(composition_.get());
}

void TerminalNode::update(const Picture& picture)
{
    const GlyphAtlas::Face face = atlas_->face(picture.font, picture.devicePixelRatio, picture.glyphOptions);
    const bool all = face.id != face_.id || !(picture.colors == colors_);
    for (const auto& layer : rows_) {
        if (all || (picture.blinkOn != blinkOn_ && layer->row && layer->row->blinks))
            layer->row.reset();
    }
    face_ = face;
    colors_ = picture.colors;
    blinkOn_ = picture.blinkOn;

    updateRows(picture);
    updateLink(picture);
    updateCursor(picture);

    RowBuilder background(*atlas_, face_, colors_);
    const qreal ratio = picture.devicePixelRatio;
    background.addRectangle({0, 0, qCeil(picture.size.width() * ratio), qCeil(picture.size.height() * ratio)},
                            colors_.background);
    background_->setVertices(background.vertices());
}

void TerminalNode::updateRows(const Picture& picture)
{
    const auto& wanted = picture.frame.rows;
    std::vector<std::unique_ptr<Layer>> previous = std::exchange(rows_, {});
    rows_.resize(size_t(wanted.size()));
    // Keep the nodes of rows that are still shown, wherever they moved to.
    // They keep their order, so one pass over the old ones finds them all.
    size_t next = 0;
    for (size_t y = 0; y < rows_.size(); ++y) {
        const Row* row = wanted.at(qsizetype(y)).get();
        for (size_t old = next; old < previous.size(); ++old) {
            if (previous[old] && previous[old]->row.get() == row) {
                rows_[y] = std::move(previous[old]);
                next = old + 1;
                break;
            }
        }
    }
    auto spare = previous.begin();
    const qreal rowHeight = face_.metrics.height / face_.devicePixelRatio;
    const terminal_core::Cursor& cursor = picture.frame.cursor;
    for (size_t y = 0; y < rows_.size(); ++y) {
        const bool breaks = face_.options.ligatures && cursor.visible && size_t(cursor.row) == y;
        const int cursorColumn = breaks ? cursor.column : -1;
        if (!rows_[y] || rows_[y]->cursorColumn != cursorColumn) {
            spare = std::find_if(spare, previous.end(), [](const auto& layer) { return layer != nullptr; });
            if (rows_[y]) {
                // Only the cursor moved in it.
            } else if (spare != previous.end()) {
                rows_[y] = std::move(*spare);
            } else {
                rows_[y] = std::make_unique<Layer>(&material_);
                insertChildNodeBefore(rows_[y].get(), link_.get());
            }
            RowBuilder builder(*atlas_, face_, colors_);
            builder.addRow(*wanted.at(qsizetype(y)), blinkOn_, cursorColumn);
            rows_[y]->setVertices(builder.vertices());
            rows_[y]->row = wanted.at(qsizetype(y));
            rows_[y]->cursorColumn = cursorColumn;
        }
        rows_[y]->moveTo(picture.origin + QPointF(0, qreal(y) * rowHeight));
    }
}

void TerminalNode::updateLink(const Picture& picture)
{
    const CellMetrics& metrics = face_.metrics;
    RowBuilder builder(*atlas_, face_, colors_);
    for (const Link::Cells& part : picture.link) {
        const Row& row = *picture.frame.rows.at(part.row);
        for (int column = part.first; column <= part.last; ++column)
            builder.addRectangle({column * metrics.width, part.row * metrics.height + metrics.underline, metrics.width,
                                  metrics.lineWidth},
                                 shownColors(row.cells.at(column), Highlight::None, colors_).foreground);
    }
    link_->setVertices(builder.vertices());
    link_->moveTo(picture.origin);
}

void TerminalNode::updateCursor(const Picture& picture)
{
    const CellMetrics& metrics = face_.metrics;
    const terminal_core::Cursor& cursor = picture.frame.cursor;
    const QPointF position =
        picture.origin + QPointF(0, cursor.row * metrics.height / face_.devicePixelRatio);

    RowBuilder builder(*atlas_, face_, colors_);
    const Row* row = cursor.row < picture.frame.rows.size() ? picture.frame.rows.at(cursor.row).get() : nullptr;
    if (picture.cursorShown && row && cursor.column < row->cells.size()) {
        const ShownColors cell = shownColors(row->cells.at(cursor.column), Highlight::None, colors_);
        const Rgb color = picture.cursorColor ? picture.cursorColor : cell.foreground;
        const int line = std::max(metrics.lineWidth, qRound(face_.devicePixelRatio));
        const QRect area(cursor.column * metrics.width, 0, (cursor.wide ? 2 : 1) * metrics.width, metrics.height);
        switch (picture.cursorShape) {
        case CursorShape::Block:
            builder.addCell(*row, cursor.column, {cell.background ? cell.background : colors_.background, color});
            break;
        case CursorShape::HollowBlock:
            builder.addRectangle({area.x(), 0, area.width(), line}, color);
            builder.addRectangle({area.x(), area.height() - line, area.width(), line}, color);
            builder.addRectangle({area.x(), line, line, area.height() - 2 * line}, color);
            builder.addRectangle({area.x() + area.width() - line, line, line, area.height() - 2 * line}, color);
            break;
        case CursorShape::Bar:
            builder.addRectangle({area.x(), 0, line, area.height()}, color);
            break;
        case CursorShape::Underline:
            builder.addRectangle({area.x(), area.height() - line, area.width(), line}, color);
            break;
        }
    }
    cursor_->setVertices(builder.vertices());
    cursor_->moveTo(position);

    RowBuilder composition(*atlas_, face_, colors_);
    if (picture.composition)
        composition.addRow(*picture.composition);
    composition_->setVertices(composition.vertices());
    composition_->moveTo(position + QPointF(picture.compositionColumn * metrics.width / face_.devicePixelRatio, 0));
}

} // namespace terminal_view::detail
