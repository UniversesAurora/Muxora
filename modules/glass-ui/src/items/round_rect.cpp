// SPDX-License-Identifier: MIT
#include "round_rect.hpp"

#include "../render/corner.hpp"

#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <algorithm>
#include <array>
#include <cstring>

namespace glass_ui {
namespace {

// Everything about the shape is in its vertices, so that any number of them
// is drawn at once.
struct Vertex {
    float x, y;
    std::array<float, 4> place;
    std::array<float, 4> corner;
    std::array<uchar, 4> fill;
    std::array<uchar, 4> border;
};

const QSGGeometry::AttributeSet& attributes()
{
    static const std::array list{
        QSGGeometry::Attribute::createWithAttributeType(0, 2, QSGGeometry::FloatType, QSGGeometry::PositionAttribute),
        QSGGeometry::Attribute::createWithAttributeType(1, 4, QSGGeometry::FloatType, QSGGeometry::UnknownAttribute),
        QSGGeometry::Attribute::createWithAttributeType(2, 4, QSGGeometry::FloatType, QSGGeometry::UnknownAttribute),
        QSGGeometry::Attribute::createWithAttributeType(3, 4, QSGGeometry::UnsignedByteType, QSGGeometry::ColorAttribute),
        QSGGeometry::Attribute::createWithAttributeType(4, 4, QSGGeometry::UnsignedByteType, QSGGeometry::ColorAttribute)};
    static const QSGGeometry::AttributeSet set{int(list.size()), sizeof(Vertex), list.data()};
    return set;
}

class Shader final : public QSGMaterialShader {
public:
    Shader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/glass-ui/shaders/round_rect.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/glass-ui/shaders/round_rect.frag.qsb"));
    }

    bool updateUniformData(RenderState& state, QSGMaterial*, QSGMaterial*) override
    {
        constexpr int matrixSize = 64;
        char* data = state.uniformData()->data();
        if (state.isMatrixDirty())
            std::memcpy(data, state.combinedMatrix().constData(), matrixSize);
        const float opacity = state.opacity();
        if (state.isOpacityDirty())
            std::memcpy(data + matrixSize, &opacity, sizeof(opacity));
        return state.isMatrixDirty() || state.isOpacityDirty();
    }
};

class Material final : public QSGMaterial {
public:
    Material() { setFlag(Blending); }
    QSGMaterialType* type() const override
    {
        static QSGMaterialType type;
        return &type;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new Shader; }
    int compare(const QSGMaterial*) const override { return 0; }
};

class Node final : public QSGGeometryNode {
public:
    Node()
        : geometry_(attributes(), 4)
    {
        geometry_.setDrawingMode(QSGGeometry::DrawTriangleStrip);
        setGeometry(&geometry_);
        setMaterial(&material_);
    }

private:
    QSGGeometry geometry_;
    Material material_;
};

std::array<uchar, 4> premultiplied(const QColor& color)
{
    const QRgb value = qPremultiply(color.rgba());
    return {uchar(qRed(value)), uchar(qGreen(value)), uchar(qBlue(value)), uchar(qAlpha(value))};
}

} // namespace

RoundRect::RoundRect(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void RoundRect::setRadius(double radius)
{
    if (radius_ == radius)
        return;
    radius_ = radius;
    emit radiusChanged();
    update();
}

void RoundRect::setColor(const QColor& color)
{
    if (color_ == color)
        return;
    color_ = color;
    emit colorChanged();
    update();
}

void RoundRect::setFarColor(const QColor& color)
{
    if (farColor_ == color)
        return;
    farColor_ = color;
    emit farColorChanged();
    update();
}

void RoundRect::setAdditive(bool additive)
{
    if (additive_ == additive)
        return;
    additive_ = additive;
    emit additiveChanged();
    update();
}

void RoundRect::setBorderWidth(double width)
{
    if (borderWidth_ == width)
        return;
    borderWidth_ = width;
    emit borderWidthChanged();
    update();
}

void RoundRect::setBorderColor(const QColor& color)
{
    if (borderColor_ == color)
        return;
    borderColor_ = color;
    emit borderColorChanged();
    update();
}

QSGNode* RoundRect::updatePaintNode(QSGNode* old, UpdatePaintNodeData*)
{
    const QColor far = farColor_.isValid() ? farColor_ : color_;
    const bool bordered = borderWidth_ > 0 && borderColor_.alpha() > 0;
    if (width() <= 0 || height() <= 0 || (color_.alpha() == 0 && far.alpha() == 0 && !bordered)) {
        delete old;
        return nullptr;
    }
    auto* node = old ? static_cast<Node*>(old) : new Node;
    const float halfWidth = float(width() / 2);
    const float halfHeight = float(height() / 2);
    // A corner without any radius would divide by it.
    const double radius = std::min(std::max(radius_, 0.01), std::min(width(), height()) / 2);
    const std::array corner{float(radius), circular(width(), radius), circular(height(), radius),
                            bordered ? float(borderWidth_) : 0};
    std::array fills{premultiplied(color_), premultiplied(far)};
    if (additive_)
        fills[0][3] = fills[1][3] = 0;
    const auto border = premultiplied(borderColor_);
    // The edge is soft over a pixel, which may lie half outside.
    constexpr float room = 1;
    auto* vertices = static_cast<Vertex*>(node->geometry()->vertexData());
    for (int index = 0; index < 4; ++index) {
        const float x = (index & 1 ? 1 : -1) * (halfWidth + room);
        const float y = (index & 2 ? 1 : -1) * (halfHeight + room);
        vertices[index] = {halfWidth + x, halfHeight + y, {x, y, halfWidth, halfHeight}, corner, fills[index & 1], border};
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

} // namespace glass_ui
