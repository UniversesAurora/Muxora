// SPDX-License-Identifier: MIT
#pragma once

#include <QFile>
#include <QQuickWindow>
#include <QSGTexture>
#include <memory>
#include <rhi/qrhi.h>

// What drawing into textures of one's own takes, besides QRhi itself.
namespace glass_ui {

// Commands of the current frame may still use what is let go of.
struct ReleaseResource {
    void operator()(QRhiResource* resource) const { resource->deleteLater(); }
};
template <typename T>
using Resource = std::unique_ptr<T, ReleaseResource>;

inline QShader loadShader(const QString& name)
{
    QFile file(QStringLiteral(":/glass-ui/shaders/") + name);
    const bool opened = file.open(QIODevice::ReadOnly);
    Q_ASSERT(opened);
    return QShader::fromSerialized(file.readAll());
}

inline QRhiCommandBuffer* currentCommands(QQuickWindow* window)
{
    // A window drawn by a QQuickRenderControl has no swap chain.
    if (auto* swapChain = window->swapChain())
        return swapChain->currentFrameCommandBuffer();
    return static_cast<QRhiCommandBuffer*>(
        window->rendererInterface()->getResource(window, QSGRendererInterface::RhiRedirectCommandBuffer));
}

// Draws the one triangle of soften.vert over the whole target.
inline void drawOver(QRhiCommandBuffer* commands, QRhiTextureRenderTarget* target, QRhiGraphicsPipeline* pipeline,
                     QRhiShaderResourceBindings* bindings, QRhiResourceUpdateBatch* updates = nullptr)
{
    const QSize pixels = target->pixelSize();
    commands->beginPass(target, Qt::transparent, {1, 0}, updates);
    commands->setGraphicsPipeline(pipeline);
    commands->setViewport({0, 0, float(pixels.width()), float(pixels.height())});
    commands->setShaderResources(bindings);
    commands->draw(3);
    commands->endPass();
}

// Lets the scene graph use such a texture.
class DrawnTexture final : public QSGTexture {
public:
    explicit DrawnTexture(QRhiTexture* texture)
        : texture_(texture)
    {
        setFiltering(Linear);
        if (hasMipmaps())
            setMipmapFiltering(Linear);
        setHorizontalWrapMode(ClampToEdge);
        setVerticalWrapMode(ClampToEdge);
    }

    qint64 comparisonKey() const override { return qint64(texture_->globalResourceId()); }
    QRhiTexture* rhiTexture() const override { return texture_.get(); }
    QSize textureSize() const override { return texture_->pixelSize(); }
    bool hasAlphaChannel() const override { return true; }
    bool hasMipmaps() const override { return texture_->flags().testFlag(QRhiTexture::MipMapped); }

private:
    Resource<QRhiTexture> texture_;
};

} // namespace glass_ui
