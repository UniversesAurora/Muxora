#include "terminal_node.hpp"

#include <QMatrix4x4>
#include <algorithm>
#include <cstring>
#include <utility>

namespace terminal_view::detail {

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

void TerminalNode::Layer::moveTo(const QPointF& position, double height, double middle)
{
    if (position_ == position && height_ == height)
        return;
    position_ = position;
    height_ = height;
    QMatrix4x4 matrix;
    matrix.translate(float(position.x()), float(position.y() + middle * (1 - height)));
    matrix.scale(1, float(height));
    setMatrix(matrix);
}

void TerminalNode::Images::clear()
{
    while (QSGNode* child = firstChild()) {
        removeChildNode(child);
        delete child;
    }
}

TerminalNode::TerminalNode(QQuickWindow* window, std::shared_ptr<GlyphAtlas> atlas)
    : window_(window)
    , atlas_(std::move(atlas))
    , material_(atlas_)
    , fadeMaterial_(atlas_, CellMaterial::Use::Fade)
    , background_(std::make_unique<Layer>(&material_))
    , faded_(std::make_unique<Layer>(&fadeMaterial_))
    , shownGeometry_(QSGGeometry::defaultAttributes_Point2D(), 4)
    , link_(std::make_unique<Layer>(&material_))
    , trail_(std::make_unique<Layer>(&material_))
    , cursor_(std::make_unique<Layer>(&material_))
    , composition_(std::make_unique<Layer>(&material_))
{
    for (Images& images : images_)
        images.setFlag(OwnedByParent, false);
    appendChildNode(background_.get());
    appendChildNode(&backgroundPicture_);
    fade_.setFlag(OwnedByParent, false);
    fade_.appendChildNode(faded_.get());
    appendChildNode(&fade_);
    shown_.setFlag(OwnedByParent, false);
    shown_.setIsRectangular(true);
    shown_.setGeometry(&shownGeometry_);
    dimmed_.setFlag(OwnedByParent, false);
    dimmed_.appendChildNode(&shown_);
    appendChildNode(&dimmed_);
    for (Images& images : images_)
        shown_.appendChildNode(&images);
    shown_.appendChildNode(link_.get());
    cursorFade_.setFlag(OwnedByParent, false);
    cursorFade_.appendChildNode(trail_.get());
    cursorFade_.appendChildNode(cursor_.get());
    shown_.appendChildNode(&cursorFade_);
    shown_.appendChildNode(composition_.get());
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

    const QRectF shown = picture.cells.isEmpty() ? picture.area : picture.cells;
    if (shown_.clipRect() != shown) {
        shown_.setClipRect(shown);
        QSGGeometry::updateRectGeometry(&shownGeometry_, shown);
        shown_.markDirty(DirtyGeometry);
    }
    updateImages(picture);
    updateRows(picture);
    updateLink(picture);
    updateCursor(picture);

    const qreal ratio = picture.devicePixelRatio;
    const QRect area = QRectF(picture.area.topLeft() * ratio, picture.area.size() * ratio).toAlignedRect();
    RowBuilder background(*atlas_, face_, colors_);
    background.addRectangle(area, colors_.background);
    background_->setVertices(background.vertices());
    faded_->setVertices(background.vertices());
    fade_.setOpacity(picture.transparency);
    dimmed_.setOpacity(1 - picture.dimming);
    backgroundPicture_.update(window_, picture.background, picture.area, ratio);
}

void TerminalNode::updateImages(const Picture& picture)
{
    for (Images& images : images_)
        images.clear();
    std::vector<Texture> previous = std::exchange(textures_, {});
    const CellMetrics& metrics = face_.metrics;
    const qreal ratio = face_.devicePixelRatio;
    const qsizetype rows = picture.frame.rowCount();
    const QRectF cells(0, 0, picture.frame.columns * metrics.width, rows * metrics.height);
    for (const terminal_core::PlacedImage& placed : picture.frame.images) {
        const QRectF shown = placed.target & cells;
        if (shown.isEmpty())
            continue;
        const auto of = [&placed](const Texture& texture) { return texture.image == placed.image; };
        auto texture = std::ranges::find_if(textures_, of);
        if (texture == textures_.end()) {
            if (const auto old = std::ranges::find_if(previous, of); old != previous.end()) {
                textures_.push_back(std::move(*old));
                previous.erase(old);
            } else {
                const terminal_core::Image& image = *placed.image;
                const QImage pixels(reinterpret_cast<const uchar*>(image.pixels.constData()), image.size.width(), image.size.height(),
                                    qsizetype(image.size.width()) * (image.alpha ? 4 : 3),
                                    image.alpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
                textures_.push_back({placed.image, std::unique_ptr<QSGTexture>(window_->createTextureFromImage(pixels, QQuickWindow::TextureHasMipmaps))});
            }
            texture = std::prev(textures_.end());
        }
        const qreal across = placed.source.width() / placed.target.width();
        const qreal down = placed.source.height() / placed.target.height();
        QSGImageNode* node = window_->createImageNode();
        node->setTexture(texture->texture.get());
        node->setFiltering(QSGTexture::Linear);
        node->setMipmapFiltering(QSGTexture::Linear); // Photos are often shown much smaller.
        node->setRect(QRectF(picture.origin + shown.topLeft() / ratio, shown.size() / ratio));
        node->setSourceRect(QRectF(placed.source.x() + (shown.x() - placed.target.x()) * across,
                                   placed.source.y() + (shown.y() - placed.target.y()) * down,
                                   shown.width() * across, shown.height() * down));
        images_[size_t(placed.layer)].appendChildNode(node);
    }
}

void TerminalNode::updateRows(const Picture& picture)
{
    constexpr auto belowText = size_t(terminal_core::ImageLayer::BelowText);
    const bool apart = images_[belowText].firstChild() != nullptr;
    if (apart != !backgrounds_.empty()) {
        for (const auto& layer : rows_)
            layer->row.reset();
        backgrounds_.clear();
    }
    QList<std::shared_ptr<const Row>> wanted = picture.frame.rows;
    if (picture.frame.rowBelow)
        wanted.append(picture.frame.rowBelow);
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
                shown_.insertChildNodeBefore(rows_[y].get(), &images_[size_t(terminal_core::ImageLayer::AboveText)]);
            }
            RowBuilder builder(*atlas_, face_, colors_);
            if (apart)
                builder.addTexts(*wanted.at(qsizetype(y)), blinkOn_, cursorColumn);
            else
                builder.addRow(*wanted.at(qsizetype(y)), blinkOn_, cursorColumn);
            rows_[y]->setVertices(builder.vertices());
            rows_[y]->row = wanted.at(qsizetype(y));
            rows_[y]->cursorColumn = cursorColumn;
        }
        rows_[y]->moveTo(picture.origin + QPointF(0, qreal(y) * rowHeight));
    }
    if (!apart)
        return;
    backgrounds_.resize(rows_.size());
    for (size_t y = 0; y < rows_.size(); ++y) {
        if (!backgrounds_[y]) {
            backgrounds_[y] = std::make_unique<Layer>(&material_);
            shown_.insertChildNodeBefore(backgrounds_[y].get(), &images_[belowText]);
        }
        RowBuilder builder(*atlas_, face_, colors_);
        builder.addBackgrounds(*wanted.at(qsizetype(y)));
        backgrounds_[y]->setVertices(builder.vertices());
        backgrounds_[y]->moveTo(picture.origin + QPointF(0, qreal(y) * rowHeight));
    }
}

void TerminalNode::updateLink(const Picture& picture)
{
    const CellMetrics& metrics = face_.metrics;
    RowBuilder builder(*atlas_, face_, colors_);
    for (const Link::Cells& part : picture.link) {
        const Row& row = *picture.frame.row(part.row);
        for (int column = part.first; column <= part.last; ++column)
            builder.addRectangle({column * metrics.width, part.row * metrics.height + metrics.underline, metrics.width,
                                  metrics.lineWidth},
                                 shownColors(row.cells.at(column), Highlight::None, colors_).foreground);
    }
    link_->setVertices(builder.vertices());
    link_->moveTo(picture.origin);
}

QRect cursorArea(CursorStyle style, const QSize& cell, int thickness, int lowBlockPercent)
{
    const auto below = [&](int height) {
        const int shown = std::clamp(height, 1, cell.height());
        return QRect(0, cell.height() - shown, cell.width(), shown);
    };
    switch (style) {
    case CursorStyle::None: return {};
    case CursorStyle::Block:
    case CursorStyle::Outline: return {QPoint(0, 0), cell};
    case CursorStyle::LowBlock: return below(cell.height() * lowBlockPercent / 100);
    case CursorStyle::Bar: return {0, 0, std::min(thickness, cell.width()), cell.height()};
    case CursorStyle::Underline: return below(thickness);
    case CursorStyle::DoubleUnderline: return below(3 * thickness);
    }
    Q_UNREACHABLE_RETURN({});
}

void TerminalNode::animateCursor(const CursorLook& look)
{
    cursorFade_.setOpacity(look.opacity);
    cursor_->moveTo(cursorPosition_ + look.offset, look.height, face_.metrics.height / face_.devicePixelRatio / 2);
    RowBuilder trail(*atlas_, face_, colors_);
    if (look.trail && cursorColor_)
        trail.addShape(*look.trail, cursorColor_);
    trail_->setVertices(trail.vertices());
}

void TerminalNode::updateCursor(const Picture& picture)
{
    const CellMetrics& metrics = face_.metrics;
    const terminal_core::Cursor& cursor = picture.frame.cursor;
    const QPointF position =
        picture.origin + QPointF(0, cursor.row * metrics.height / face_.devicePixelRatio);

    RowBuilder builder(*atlas_, face_, colors_);
    const Row* row = cursor.row < picture.frame.rowCount() ? picture.frame.row(cursor.row).get() : nullptr;
    cursorColor_ = 0;
    if (picture.cursorStyle != CursorStyle::None && row && cursor.column < row->cells.size()) {
        const ShownColors cell = shownColors(row->cells.at(cursor.column), Highlight::None, colors_);
        const Rgb color = picture.cursorColor ? picture.cursorColor : cell.foreground;
        const int line = picture.cursorThickness;
        const QRect area = picture.cursorArea.translated(cursor.column * metrics.width, 0);
        const auto across = [&](int y) { builder.addRectangle({area.x(), y, area.width(), line}, color); };
        switch (picture.cursorStyle) {
        case CursorStyle::None:
            break;
        case CursorStyle::Block:
            builder.addCell(*row, cursor.column, {cell.background ? cell.background : colors_.background, color});
            break;
        case CursorStyle::Outline:
            across(area.y());
            across(area.y() + area.height() - line);
            builder.addRectangle({area.x(), line, line, area.height() - 2 * line}, color);
            builder.addRectangle({area.x() + area.width() - line, line, line, area.height() - 2 * line}, color);
            break;
        case CursorStyle::DoubleUnderline:
            across(area.y());
            across(area.y() + area.height() - line);
            break;
        case CursorStyle::LowBlock:
        case CursorStyle::Bar:
        case CursorStyle::Underline:
            builder.addRectangle(area, color);
            break;
        }
        cursorColor_ = color;
    }
    cursor_->setVertices(builder.vertices());
    cursorPosition_ = position;

    RowBuilder composition(*atlas_, face_, colors_);
    if (picture.composition)
        composition.addRow(*picture.composition);
    composition_->setVertices(composition.vertices());
    composition_->moveTo(position + QPointF(picture.compositionColumn * metrics.width / face_.devicePixelRatio, 0));
}

} // namespace terminal_view::detail
