// SPDX-License-Identifier: MIT
#include "field_texture.hpp"

#include <algorithm>
#include <utility>

namespace glass_ui {
namespace {

// Distances change evenly, so that a pixel for every other point is enough
// between which they are interpolated.
constexpr double density = 0.5;

struct Uniforms {
    QVector4D target;
    QVector4D way;
    std::array<QVector4D, 2 * mostGlassShapes> shapes;
};

} // namespace

FieldTexture::FieldTexture(QQuickWindow* window)
    : window_(window)
{
}

void FieldTexture::rebuild(QRhi* rhi, const QSize& pixels)
{
    const auto newTexture = [&] {
        auto* texture = rhi->newTexture(QRhiTexture::RGBA16F, pixels, 1, QRhiTexture::RenderTarget);
        texture->create();
        return texture;
    };
    drawn_ = std::make_unique<DrawnTexture>(newTexture());
    other_.reset(newTexture());
    if (!sampler_) {
        sampler_.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                       QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        sampler_->create();
    }
    QRhiTexture* target = drawn_->rhiTexture();
    QRhiTexture* source = other_.get();
    for (auto& pass : passes_) {
        pass.target.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(target)}));
        if (!pass_)
            pass_.reset(pass.target->newCompatibleRenderPassDescriptor());
        pass.target->setRenderPassDescriptor(pass_.get());
        pass.target->create();
        if (!pass.uniforms) {
            pass.uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms)));
            pass.uniforms->create();
        }
        pass.bindings.reset(rhi->newShaderResourceBindings());
        pass.bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, pass.uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, source, sampler_.get()),
        });
        pass.bindings->create();
        std::swap(target, source);
    }
    if (!pipeline_) {
        pipeline_.reset(rhi->newGraphicsPipeline());
        pipeline_->setShaderStages({
            {QRhiShaderStage::Vertex, loadShader(QStringLiteral("soften.vert.qsb"))},
            {QRhiShaderStage::Fragment, loadShader(QStringLiteral("field.frag.qsb"))},
        });
        pipeline_->setShaderResourceBindings(passes_.front().bindings.get());
        pipeline_->setRenderPassDescriptor(pass_.get());
        pipeline_->create();
    }
}

void FieldTexture::draw(std::span<const QVector4D> shapes, const QSizeF& extent, double spread, double roundness)
{
    QRhi* rhi = window_->rhi();
    QRhiCommandBuffer* commands = currentCommands(window_);
    const QSize pixels = (extent * density).toSize().expandedTo({1, 1});
    if (!commands)
        return;
    const bool isNew = !drawn_ || drawn_->textureSize() != pixels;
    if (isNew)
        rebuild(rhi, pixels);

    const qsizetype count = shapes.size() / 2;
    Uniforms uniforms;
    uniforms.target = {float(pixels.width() / extent.width()), float(pixels.height() / extent.height()), float(count), float(roundness)};
    std::ranges::copy(shapes, uniforms.shapes.begin());
    auto* updates = rhi->nextResourceUpdateBatch();
    updates->updateDynamicBuffer(passes_[0].uniforms.get(), 0, sizeof(uniforms), &uniforms);
    const float blur = float(spread * density);
    uniforms.target.setZ(0);
    uniforms.way = {1.0f / float(pixels.width()), 0, blur, 0};
    updates->updateDynamicBuffer(passes_[1].uniforms.get(), 0, sizeof(uniforms), &uniforms);
    uniforms.way = {0, 1.0f / float(pixels.height()), blur, 1};
    updates->updateDynamicBuffer(passes_[2].uniforms.get(), 0, sizeof(uniforms), &uniforms);
    for (const auto& pass : passes_)
        drawOver(commands, pass.target.get(), pipeline_.get(), pass.bindings.get(), std::exchange(updates, nullptr));
    if (isNew)
        emit textureChanged();
}

} // namespace glass_ui
