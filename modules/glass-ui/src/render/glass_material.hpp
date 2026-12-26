// SPDX-License-Identifier: MIT
#pragma once

#include "glass_node.hpp"

#include <QSGMaterial>
#include <QVector4D>

namespace glass_ui {

// The uniforms of glass.glsl behind the matrix, in the same order.
struct GlassUniforms {
    QVector4D sourceX;
    QVector4D sourceY;
    QVector4D detail;
    QVector4D refraction;
    QVector4D outer;
    QVector4D blurDistances;
    QVector4D blurOpacities;
    QVector4D fill;
    ColorMatrix face;
    QVector4D faceStyle;
    ColorMatrix bleed;
    QVector4D bleedStyle;
    QVector4D ring;
    QVector4D shadow;
    QVector4D rim;
    QVector4D rimStyle;
    QVector4D highlight;
    ColorMatrix highlightMatrix;
    ColorMatrix tint;
    QVector4D effects;
    std::array<QVector4D, 2> glares;
    QVector4D lightStyle;
    QVector4D arrow;
    QVector4D blank;
    QVector4D veil;
    QVector4D ground;
    QVector4D extent;
    std::array<QVector4D, 2 * mostGlassShapes> shapes;
};

class GlassSurfaceMaterial final : public QSGMaterial {
public:
    GlassSurfaceMaterial();
    QSGMaterialType* type() const override;
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override;
    int compare(const QSGMaterial* other) const override;

    void setLook(const GlassLook& look, double pixelRatio);
    // `shape` is the index of the pressed glass, `toItem` leads out of it.
    void setLight(const PressMotion::Light& light, const QMatrix4x4& toItem, int shape);

    GlassUniforms uniforms;
    QSGTexture* source = nullptr;
    QSGTexture* levels = nullptr;
    QSGTexture* field = nullptr; // null where `uniforms.extent` is 0

private:
    bool dark_ = false;
};

} // namespace glass_ui
