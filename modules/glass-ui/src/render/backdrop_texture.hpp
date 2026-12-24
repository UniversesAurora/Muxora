// SPDX-License-Identifier: MIT
#pragma once

#include <QPointer>
#include <QSGTexture>
#include <QSGTextureProvider>
#include <QSizeF>
#include <memory>
#include <vector>

QT_BEGIN_NAMESPACE
class QQuickWindow;
class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiResource;
class QRhiResourceUpdateBatch;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;
class QRhiTextureRenderTarget;
QT_END_NAMESPACE

namespace glass_ui {

// What lies behind glass, as it is and in ever softer copies: level 0 has one
// pixel per device independent pixel, each further one is blurred and half as
// large. Every glass over the same background shares it. Lives and dies on
// the render thread.
class BackdropTexture final : public QObject {
    Q_OBJECT
public:
    explicit BackdropTexture(QQuickWindow* window);
    ~BackdropTexture() override;

    // `size` in device independent pixels.
    void setSource(QSGTextureProvider* provider, const QSizeF& size);

    // Brings the levels up to date with the source. For QSGNode::preprocess().
    void update();

    // Null until there is something to show.
    QSGTexture* source() const { return source_; }
    QSGTexture* levels() const;
    // By how many levels the source is more detailed than level 0.
    double sourceDetail() const { return sourceDetail_; }
    QSizeF size() const { return size_; }

signals:
    void changed();

private:
    // Commands of the current frame may still use what is let go of.
    struct Release {
        void operator()(QRhiResource* resource) const;
    };
    template <typename T>
    using Resource = std::unique_ptr<T, Release>;
    struct Level {
        Resource<QRhiTexture> texture;
        Resource<QRhiTextureRenderTarget> target;
        Resource<QRhiBuffer> uniforms;
        Resource<QRhiShaderResourceBindings> bindings;
    };
    class Levels;

    void rebuild(QRhi* rhi, QRhiTexture* source, const QSize& size, QRhiResourceUpdateBatch* updates);
    void render(QRhiCommandBuffer* commands, QRhiResourceUpdateBatch* updates);

    QQuickWindow* window_;
    QPointer<QSGTextureProvider> provider_;
    QMetaObject::Connection providerChanged_;
    QSizeF size_;
    QSGTexture* source_ = nullptr;
    double sourceDetail_ = 0;
    bool dirty_ = true;
    quint64 boundSourceId_ = 0;
    Resource<QRhiSampler> sampler_;
    Resource<QRhiRenderPassDescriptor> pass_;
    Resource<QRhiGraphicsPipeline> pipeline_;
    std::vector<Level> steps_;
    std::unique_ptr<Levels> levels_;
};

} // namespace glass_ui
