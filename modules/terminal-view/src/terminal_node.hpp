#pragma once

#include "link_finder.hpp"
#include "row_builder.hpp"

#include <QSGGeometryNode>
#include <QSGTransformNode>
#include <memory>
#include <vector>

namespace terminal_view::detail {

// What the view wants to have on screen.
struct Picture {
    terminal_core::Frame frame;
    QFont font;
    qreal devicePixelRatio = 1;
    bool builtinGlyphs = true;
    QSizeF size;   // Of the item.
    QPointF origin; // Of the first cell, in item units.
    RowColors colors;
    terminal_core::Rgb cursorColor = 0;
    terminal_core::CursorShape cursorShape = terminal_core::CursorShape::Block;
    bool cursorShown = false;
    bool blinkOn = true; // Blinking text shows.
    // Text an input method is composing, shown over the cursor's place.
    std::shared_ptr<const terminal_core::Row> composition;
    int compositionColumn = 0;
    QList<Link::Cells> link; // Underlined.
};

// The drawn terminal: one node for each row, which moves when the terminal
// scrolls and is rebuilt only when the row changed.
class TerminalNode final : public QSGNode {
public:
    explicit TerminalNode(std::shared_ptr<GlyphAtlas> atlas);

    void update(const Picture& picture);
    [[nodiscard]] const std::shared_ptr<GlyphAtlas>& atlas() const { return atlas_; }
    // Rows built since the node exists. For tests and benchmarks.
    [[nodiscard]] qint64 builtRows() const { return builtRows_; }

private:
    class Layer final : public QSGTransformNode {
    public:
        explicit Layer(CellMaterial* material);
        void setVertices(const QList<CellVertex>& vertices);
        void moveTo(const QPointF& position);

        std::shared_ptr<const terminal_core::Row> row;

    private:
        QSGGeometry geometry_;
        QSGGeometryNode node_;
        QPointF position_;
    };

    void updateRows(const Picture& picture);
    void updateCursor(const Picture& picture);
    void updateLink(const Picture& picture);

    std::shared_ptr<GlyphAtlas> atlas_;
    CellMaterial material_;
    GlyphAtlas::Face face_;
    RowColors colors_;
    bool blinkOn_ = true;
    qint64 builtRows_ = 0;
    std::unique_ptr<Layer> background_;
    std::vector<std::unique_ptr<Layer>> rows_;
    std::unique_ptr<Layer> link_;
    std::unique_ptr<Layer> cursor_;
    std::unique_ptr<Layer> composition_;
};

} // namespace terminal_view::detail
