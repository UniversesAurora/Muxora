// SPDX-License-Identifier: MIT
#pragma once

#include "../material/glass_recipe.hpp"
#include "../motion/press_motion.hpp"
#include "backdrop_texture.hpp"

#include <QMatrix4x4>
#include <QSGGeometryNode>
#include <QVarLengthArray>
#include <memory>
#include <optional>

namespace glass_ui {

// Marks where an item is in the scene graph, for others to find it while a
// frame is prepared. `node` is null once the item has left the scene.
struct Anchor {
    QSGNode* node = nullptr;
    QMatrix4x4 toWindow() const;
};

class AnchorNode final : public QSGNode {
public:
    explicit AnchorNode(std::shared_ptr<Anchor> anchor);
    ~AnchorNode() override;

private:
    std::shared_ptr<Anchor> anchor_;
};

// One rounded rectangle, from the origin of its item.
struct GlassShape {
    std::shared_ptr<Anchor> anchor; // null for the item that draws
    QSizeF size;
    double radius = 0;
    double brightness = 0;
    PressMotion::Light light;
    // For popovers: a pointer from the edge to this place outside. Only on a
    // shape that is drawn alone.
    std::optional<QPointF> arrowTip;
};

inline constexpr qsizetype mostGlassShapes = 8; // as in glass.glsl
using GlassShapes = QVarLengthArray<GlassShape, mostGlassShapes>;

class GlassSurfaceMaterial;

struct GlassLook {
    GlassRecipe recipe;
    QColor tint = Qt::transparent;
    QColor veil = Qt::transparent;
    QColor ground = Qt::transparent;
    double merge = 0; // how far apart shapes start to flow together
    bool dark = false;
};

// Draws one or more shapes of glass over a background as a single surface.
class GlassNode final : public QSGNode {
public:
    GlassNode();
    ~GlassNode() override;

    void setBackdrop(const std::shared_ptr<BackdropTexture>& texture, const std::shared_ptr<Anchor>& anchor);
    void setLook(const GlassLook& look, double pixelRatio);
    void setShapes(GlassShapes shapes);

    void preprocess() override;

private:
    std::shared_ptr<BackdropTexture> texture_;
    std::shared_ptr<Anchor> backdropAnchor_;
    QMetaObject::Connection changed_;
    GlassShapes shapes_;
    double margin_ = 0;
    QRectF bounds_; // of everything it draws
    QSGGeometry geometry_;
    std::unique_ptr<GlassSurfaceMaterial> material_;
    QSGGeometryNode surface_; // a child while there is something to draw
};

} // namespace glass_ui
