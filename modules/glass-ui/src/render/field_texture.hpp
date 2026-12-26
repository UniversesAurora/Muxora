// SPDX-License-Identifier: MIT
#pragma once

#include "offscreen.hpp"

#include <QSGTextureProvider>
#include <QSizeF>
#include <QVector4D>
#include <array>
#include <span>

namespace glass_ui {

inline constexpr qsizetype mostGlassShapes = 8; // as in glass.glsl

// The blurred shapes of glass, see field.frag, over the item that draws them.
// Lives and dies on the render thread.
class FieldTexture final : public QSGTextureProvider {
    Q_OBJECT
public:
    explicit FieldTexture(QQuickWindow* window);

    // `shapes` as in glass.glsl and like `spread` in lengths of the item, whose
    // size is `extent`. For QSGNode::preprocess().
    void draw(std::span<const QVector4D> shapes, const QSizeF& extent, double spread, double roundness);

    // Null until it has been drawn.
    QSGTexture* texture() const override { return drawn_.get(); }

private:
    struct Pass {
        Resource<QRhiTextureRenderTarget> target;
        Resource<QRhiBuffer> uniforms;
        Resource<QRhiShaderResourceBindings> bindings;
    };
    void rebuild(QRhi* rhi, const QSize& pixels);

    QQuickWindow* window_;
    // Drawn into in turns, the last time into the one that is shown.
    std::unique_ptr<DrawnTexture> drawn_;
    Resource<QRhiTexture> other_;
    std::array<Pass, 3> passes_; // the shape, blurred along x, along y
    Resource<QRhiSampler> sampler_;
    Resource<QRhiRenderPassDescriptor> pass_;
    Resource<QRhiGraphicsPipeline> pipeline_;
};

} // namespace glass_ui
