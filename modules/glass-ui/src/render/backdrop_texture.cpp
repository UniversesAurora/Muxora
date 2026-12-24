// SPDX-License-Identifier: MIT
#include "backdrop_texture.hpp"

#include <QFile>
#include <QQuickWindow>
#include <algorithm>
#include <cmath>
#include <rhi/qrhi.h>

namespace glass_ui {
namespace {

// The widest blur of any recipe reads level 7.
constexpr int mostLevels = 8;

QShader loadShader(const QString& name)
{
    QFile file(QStringLiteral(":/glass-ui/shaders/") + name);
    const bool opened = file.open(QIODevice::ReadOnly);
    Q_ASSERT(opened);
    return QShader::fromSerialized(file.readAll());
}

QRhiCommandBuffer* currentCommands(QQuickWindow* window)
{
    // A window drawn by a QQuickRenderControl has no swap chain.
    if (auto* swapChain = window->swapChain())
        return swapChain->currentFrameCommandBuffer();
    return static_cast<QRhiCommandBuffer*>(
        window->rendererInterface()->getResource(window, QSGRendererInterface::RhiRedirectCommandBuffer));
}

} // namespace

class BackdropTexture::Levels final : public QSGTexture {
public:
    explicit Levels(QRhiTexture* texture)
        : texture_(texture)
    {
        setFiltering(Linear);
        setMipmapFiltering(Linear);
        setHorizontalWrapMode(ClampToEdge);
        setVerticalWrapMode(ClampToEdge);
    }

    qint64 comparisonKey() const override { return qint64(texture_->globalResourceId()); }
    QRhiTexture* rhiTexture() const override { return texture_.get(); }
    QSize textureSize() const override { return texture_->pixelSize(); }
    bool hasAlphaChannel() const override { return true; }
    bool hasMipmaps() const override { return true; }

private:
    Resource<QRhiTexture> texture_;
};

void BackdropTexture::Release::operator()(QRhiResource* resource) const
{
    resource->deleteLater();
}

BackdropTexture::BackdropTexture(QQuickWindow* window)
    : window_(window)
{
}

BackdropTexture::~BackdropTexture() = default;

void BackdropTexture::setSource(QSGTextureProvider* provider, const QSizeF& size)
{
    if (provider != provider_) {
        disconnect(providerChanged_);
        provider_ = provider;
        dirty_ = true;
        if (provider) {
            providerChanged_ = connect(provider, &QSGTextureProvider::textureChanged, this, [this] {
                dirty_ = true;
                emit changed();
            }, Qt::DirectConnection);
        }
    }
    if (size != size_) {
        size_ = size;
        dirty_ = true;
    }
}

QSGTexture* BackdropTexture::levels() const
{
    return levels_.get();
}

void BackdropTexture::update()
{
    source_ = provider_ ? provider_->texture() : nullptr;
    if (!source_ || !dirty_)
        return;
    // Draws the items behind now if the scene has not come to them yet.
    if (auto* dynamic = qobject_cast<QSGDynamicTexture*>(source_))
        dynamic->updateTexture();
    QRhiTexture* texture = source_->rhiTexture();
    QRhiCommandBuffer* commands = currentCommands(window_);
    if (!texture || !commands || size_.isEmpty()) {
        source_ = nullptr; // still dirty, the next frame tries again
        return;
    }
    dirty_ = false;

    QRhi* rhi = window_->rhi();
    const QSize pixels = texture->pixelSize();
    const QSize size = QSize(qRound(size_.width()), qRound(size_.height())).expandedTo({1, 1}).boundedTo(pixels);
    sourceDetail_ = std::log2(double(pixels.width()) / size.width());
    auto* updates = rhi->nextResourceUpdateBatch();
    if (!levels_ || boundSourceId_ != texture->globalResourceId() || levels_->textureSize() != size)
        rebuild(rhi, texture, size, updates);
    render(commands, updates);
}

void BackdropTexture::rebuild(QRhi* rhi, QRhiTexture* source, const QSize& size, QRhiResourceUpdateBatch* updates)
{
    boundSourceId_ = source->globalResourceId();
    const int count = std::min(mostLevels, rhi->mipLevelsForSize(size));
    constexpr auto format = QRhiTexture::RGBA8;
    auto* chain = rhi->newTexture(format, size, 1, QRhiTexture::MipMapped);
    chain->create();
    levels_ = std::make_unique<Levels>(chain);
    if (!sampler_) {
        sampler_.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                       QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        sampler_->create();
    }

    // Every level is drawn on its own and then copied: a texture cannot be
    // read and written at the same time on every graphics API.
    steps_.clear();
    for (int index = 0; index < count; ++index) {
        Level level;
        const QSize pixels = rhi->sizeForMipLevel(index, size);
        level.texture.reset(rhi->newTexture(format, pixels, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        level.texture->create();
        level.target.reset(rhi->newTextureRenderTarget({QRhiColorAttachment(level.texture.get())}));
        if (!pass_)
            pass_.reset(level.target->newCompatibleRenderPassDescriptor());
        level.target->setRenderPassDescriptor(pass_.get());
        level.target->create();
        level.uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
        level.uniforms->create();
        const float ratio = float(source->pixelSize().width()) / float(size.width());
        const float uniforms[4] = {float(pixels.width()), float(pixels.height()), (ratio - 1) / 4, index == 0 ? 1.0f : 0.0f};
        updates->updateDynamicBuffer(level.uniforms.get(), 0, sizeof(uniforms), uniforms);
        level.bindings.reset(rhi->newShaderResourceBindings());
        level.bindings->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, level.uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                      index == 0 ? source : steps_.back().texture.get(), sampler_.get()),
        });
        level.bindings->create();
        steps_.push_back(std::move(level));
    }
    if (!pipeline_) {
        pipeline_.reset(rhi->newGraphicsPipeline());
        pipeline_->setShaderStages({
            {QRhiShaderStage::Vertex, loadShader(QStringLiteral("soften.vert.qsb"))},
            {QRhiShaderStage::Fragment, loadShader(QStringLiteral("soften.frag.qsb"))},
        });
        pipeline_->setShaderResourceBindings(steps_.front().bindings.get());
        pipeline_->setRenderPassDescriptor(pass_.get());
        pipeline_->create();
    }
}

void BackdropTexture::render(QRhiCommandBuffer* commands, QRhiResourceUpdateBatch* updates)
{
    for (const auto& level : steps_) {
        const QSize pixels = level.texture->pixelSize();
        commands->beginPass(level.target.get(), Qt::transparent, {1, 0}, updates);
        updates = nullptr;
        commands->setGraphicsPipeline(pipeline_.get());
        commands->setViewport({0, 0, float(pixels.width()), float(pixels.height())});
        commands->setShaderResources(level.bindings.get());
        commands->draw(3);
        commands->endPass();
    }
    auto* copies = window_->rhi()->nextResourceUpdateBatch();
    for (size_t index = 0; index < steps_.size(); ++index) {
        QRhiTextureCopyDescription copy;
        copy.setDestinationLevel(int(index));
        copies->copyTexture(levels_->rhiTexture(), steps_[index].texture.get(), copy);
    }
    commands->resourceUpdate(copies);
}

} // namespace glass_ui
