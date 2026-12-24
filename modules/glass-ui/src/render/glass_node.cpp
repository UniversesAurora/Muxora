// SPDX-License-Identifier: MIT
#include "glass_node.hpp"

#include "glass_material.hpp"

#include <algorithm>
#include <cmath>

namespace glass_ui {
namespace {

// The matrices that the renderer works out only after preprocess().
QMatrix4x4 pathToRoot(const QSGNode* node)
{
    QMatrix4x4 matrix;
    for (; node; node = node->parent()) {
        if (node->type() == QSGNode::TransformNodeType)
            matrix = static_cast<const QSGTransformNode*>(node)->matrix() * matrix;
    }
    return matrix;
}

// How circular a corner is along a side too short for the full curve, see
// shapeField() in glass.frag.
float circular(double side, double radius)
{
    constexpr double expansion = 1.516390;
    return float(std::clamp((expansion - side / (2 * radius)) / (expansion - 1), 0.0, 1.0));
}

} // namespace

QMatrix4x4 Anchor::toWindow() const
{
    return pathToRoot(node);
}

AnchorNode::AnchorNode(std::shared_ptr<Anchor> anchor)
    : anchor_(std::move(anchor))
{
    anchor_->node = this;
}

AnchorNode::~AnchorNode()
{
    if (anchor_->node == this) // not already replaced
        anchor_->node = nullptr;
}

GlassNode::GlassNode()
    : geometry_(QSGGeometry::defaultAttributes_Point2D(), 4)
    , material_(std::make_unique<GlassSurfaceMaterial>())
{
    setFlag(UsePreprocess);
    surface_.setFlag(OwnedByParent, false);
    surface_.setGeometry(&geometry_);
    surface_.setMaterial(material_.get());
}

GlassNode::~GlassNode()
{
    QObject::disconnect(changed_);
}

void GlassNode::setBackdrop(const std::shared_ptr<BackdropTexture>& texture, const std::shared_ptr<Anchor>& anchor)
{
    backdropAnchor_ = anchor;
    if (texture == texture_)
        return;
    QObject::disconnect(changed_);
    texture_ = texture;
    // Tells a layer around this glass that it has to be drawn again.
    changed_ = QObject::connect(texture.get(), &BackdropTexture::changed, texture.get(),
                                [this] { surface_.markDirty(DirtyMaterial); }, Qt::DirectConnection);
}

void GlassNode::setLook(const GlassLook& look, double pixelRatio)
{
    material_->setLook(look, pixelRatio);
    margin_ = look.recipe.margin() + 1;
    surface_.markDirty(DirtyMaterial);
}

void GlassNode::setShapes(std::vector<GlassShape> shapes)
{
    Q_ASSERT(shapes.size() <= mostShapes);
    shapes_ = std::move(shapes);
    surface_.markDirty(DirtyMaterial);
}

void GlassNode::preprocess()
{
    auto& surface = *material_;
    texture_->update();
    surface.source = texture_->source();
    surface.levels = texture_->levels();

    const QMatrix4x4 toItem = pathToRoot(this).inverted();
    QRectF bounds;
    int count = 0;
    const PressMotion::Light* light = nullptr;
    QPointF lightPosition;
    if (surface.source && surface.levels && backdropAnchor_->node) {
        for (const auto& shape : shapes_) {
            QRectF rect(QPointF(), shape.size);
            QPointF glare = shape.light.position;
            if (shape.anchor) {
                if (!shape.anchor->node)
                    continue;
                const QMatrix4x4 matrix = toItem * shape.anchor->toWindow();
                rect = matrix.mapRect(rect);
                glare = matrix.map(glare);
            }
            if (rect.isEmpty())
                continue;
            if (!light || shape.light.wide + shape.light.narrow > light->wide + light->narrow) {
                light = &shape.light;
                lightPosition = glare;
            }
            const double radius = std::clamp(shape.radius, 0.01, std::min(rect.width(), rect.height()) / 2);
            surface.uniforms.shapes[2 * count] = {float(rect.center().x()), float(rect.center().y()), float(rect.width() / 2), float(rect.height() / 2)};
            surface.uniforms.shapes[2 * count + 1] = {float(radius), circular(rect.width(), radius), circular(rect.height(), radius), 0};
            ++count;
            bounds |= rect;
            surface.uniforms.arrow = {};
            if (shape.arrowTip) {
                const QPointF tip = *shape.arrowTip;
                const float x = tip.x() < rect.left() ? -1 : tip.x() > rect.right() ? 1 : 0;
                const float y = x != 0 ? 0 : tip.y() < rect.top() ? -1 : 1;
                surface.uniforms.arrow = {float(tip.x()), float(tip.y()), x, y};
                bounds |= QRectF(tip, QSizeF(1e-3, 1e-3));
            }
        }
    }
    if (count > 0) {
        const QMatrix4x4 toSource = backdropAnchor_->toWindow().inverted() * pathToRoot(this);
        const QSizeF size = texture_->size();
        const auto row = [&](int index, double length) {
            return QVector4D(toSource(index, 0), toSource(index, 1), toSource(index, 3), 0) / float(length);
        };
        surface.uniforms.sourceX = row(0, size.width());
        surface.uniforms.sourceY = row(1, size.height());
        surface.uniforms.effects.setW(float(count));
        surface.uniforms.lightStyle.setW(float(texture_->sourceDetail()));
        surface.setLight(lightPosition, *light);
        bounds.adjust(-margin_, -margin_, margin_, margin_);
    }
    if (bounds == bounds_)
        return;
    bounds_ = bounds;
    QSGGeometry::updateRectGeometry(&geometry_, bounds);
    surface_.markDirty(DirtyGeometry);
    if (count == 0)
        removeChildNode(&surface_);
    else if (!surface_.parent())
        appendChildNode(&surface_);
}

} // namespace glass_ui
