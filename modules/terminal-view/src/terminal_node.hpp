#pragma once

#include "background_node.hpp"
#include "link_finder.hpp"
#include "row_builder.hpp"

#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGOpacityNode>
#include <QSGTransformNode>
#include <array>
#include <memory>
#include <vector>

namespace terminal_view::detail {

// What the view wants to have on screen.
struct Picture {
    terminal_core::Frame frame;
    QFont font;
    qreal devicePixelRatio = 1;
    GlyphOptions glyphOptions;
    BackgroundPicture background;
    qreal transparency = 0; // Of the background.
    QRectF area; // That the background fills, in item units.
    QPointF origin; // Of the first cell, in item units.
    // Where cells show, while they stand between two rows; else empty.
    QRectF cells;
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
    TerminalNode(QQuickWindow* window, std::shared_ptr<GlyphAtlas> atlas);

    void update(const Picture& picture);
    [[nodiscard]] const std::shared_ptr<GlyphAtlas>& atlas() const { return atlas_; }

private:
    class Layer final : public QSGTransformNode {
    public:
        explicit Layer(CellMaterial* material);
        void setVertices(const QList<CellVertex>& vertices);
        void moveTo(const QPointF& position);

        std::shared_ptr<const terminal_core::Row> row;
        int cursorColumn = -1; // Where it leaves out ligatures.

    private:
        QSGGeometry geometry_;
        QSGGeometryNode node_;
        QPointF position_;
    };

    // Pictures of one layer, clipped to the cells.
    class Images final : public QSGNode {
    public:
        void clear();
    };
    struct Texture {
        std::shared_ptr<const terminal_core::Image> image;
        std::unique_ptr<QSGTexture> texture;
    };

    void updateImages(const Picture& picture);
    void updateRows(const Picture& picture);
    void updateCursor(const Picture& picture);
    void updateLink(const Picture& picture);

    QQuickWindow* window_;
    std::shared_ptr<GlyphAtlas> atlas_;
    CellMaterial material_;
    CellMaterial fadeMaterial_;
    GlyphAtlas::Face face_;
    RowColors colors_;
    bool blinkOn_ = true;
    std::unique_ptr<Layer> background_;
    BackgroundNode backgroundPicture_;
    QSGOpacityNode fade_; // Takes as much of both of these away.
    std::unique_ptr<Layer> faded_;
    QSGClipNode shown_; // All that follows lies in it.
    QSGGeometry shownGeometry_;
    std::vector<Texture> textures_;
    std::array<Images, 3> images_; // By ImageLayer.
    // Only while a picture lies between them and the text: otherwise each row
    // draws its own.
    std::vector<std::unique_ptr<Layer>> backgrounds_;
    std::vector<std::unique_ptr<Layer>> rows_;
    std::unique_ptr<Layer> link_;
    std::unique_ptr<Layer> cursor_;
    std::unique_ptr<Layer> composition_;
};

} // namespace terminal_view::detail
