// SPDX-License-Identifier: MIT
#include "behind_window.hpp"

#include <QQuickWindow>
#include <QRunnable>
#include <QSGTexture>
#include <atomic>
#include <cmath>
#include <utility>
#include <rhi/qrhi.h>

namespace glass_ui {

class BehindWindow::Texture final : public QSGDynamicTexture {
public:
    // What it needs may be deleted while a frame that uses it is on its way.
    struct Release {
        void operator()(QRhiTexture* texture) const { texture->deleteLater(); }
    };

    void resize(QRhi* rhi, const QSize& pixels)
    {
        if (const auto& latest = next_ ? next_ : texture_; latest && latest->pixelSize() == pixels)
            return;
        next_.reset(rhi->newTexture(QRhiTexture::BGRA8, pixels));
        next_->create();
    }

    bool updateTexture() override
    {
        // What was there stays until there is something new: on another screen
        // the capture begins again, and its first picture takes a while.
        if (!capture || !capture->copy(next_ ? next_.get() : texture_.get(), origin))
            return false;
        if (next_)
            texture_ = std::move(next_);
        return true;
    }

    qint64 comparisonKey() const override { return texture_ ? qint64(texture_->globalResourceId()) : 0; }
    QRhiTexture* rhiTexture() const override { return texture_.get(); }
    QSize textureSize() const override { return texture_ ? texture_->pixelSize() : QSize(); }
    bool hasAlphaChannel() const override { return true; }
    bool hasMipmaps() const override { return false; }

    std::shared_ptr<ScreenCapture> capture;
    QPoint origin; // in the window, in pixels

private:
    std::unique_ptr<QRhiTexture, Release> texture_;
    std::unique_ptr<QRhiTexture, Release> next_; // of another size, until it is filled
};

class BehindWindow::Provider final : public QSGTextureProvider {
public:
    QSGTexture* texture() const override { return content.capture ? const_cast<Texture*>(&content) : nullptr; }

    Texture content;
    // Set once the item was told of a change that it has not drawn yet.
    std::shared_ptr<std::atomic_bool> told = std::make_shared<std::atomic_bool>(false);
};

BehindWindow::BehindWindow(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    connect(this, &BehindWindow::activeChanged, this, &BehindWindow::begin);
    // Should the system refuse, the window must not stay invisible.
    patience_.setSingleShot(true);
    patience_.setInterval(250);
    connect(&patience_, &QTimer::timeout, this, [this] { setPicture(Missing); });
}

BehindWindow::~BehindWindow()
{
    releaseResources();
}

void BehindWindow::begin()
{
    setPicture(Awaited);
    if (active_) {
        patience_.start();
    } else {
        patience_.stop();
        endCapture();
    }
    update();
}

void BehindWindow::endCapture()
{
    // At once: a window that is hidden may not be drawn again for long, and
    // until then the texture keeps what it has.
    if (capture_)
        capture_->stop();
    capture_.reset();
    ++captures_;
}

void BehindWindow::setPicture(Picture picture)
{
    if (picture != Awaited)
        patience_.stop();
    if (std::exchange(picture_, picture) == picture)
        return;
    emit pictureChanged();
    update();
}

QSGTextureProvider* BehindWindow::textureProvider() const
{
    if (!provider_)
        provider_ = new Provider;
    return provider_;
}

void BehindWindow::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    update();
}

void BehindWindow::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change != ItemSceneChange)
        return;
    for (auto& connection : moved_)
        disconnect(connection);
    if (data.window) {
        moved_[0] = connect(data.window, &QWindow::xChanged, this, &QQuickItem::update);
        moved_[1] = connect(data.window, &QWindow::yChanged, this, &QQuickItem::update);
    }
}

void BehindWindow::releaseResources()
{
    endCapture();
    if (!provider_)
        return;
    struct Job final : QRunnable {
        explicit Job(Provider* provider) : provider(provider) {}
        void run() override { delete provider; }
        Provider* provider;
    };
    window()->scheduleRenderJob(new Job(provider_), QQuickWindow::AfterSynchronizingStage);
    provider_ = nullptr;
}

void BehindWindow::invalidateSceneGraph()
{
    // Perhaps the graphics card is gone, and with it all that it had.
    endCapture();
    delete provider_;
    provider_ = nullptr;
}

QSGNode* BehindWindow::updatePaintNode(QSGNode*, UpdatePaintNodeData*)
{
    auto* provider = static_cast<Provider*>(textureProvider());
    Texture& content = provider->content;
    provider->told->store(false);
    // The software renderer has no graphics card to keep the pictures on.
    const bool follow = active_ && available() && !size().isEmpty() && window()->rhi();
    if (!follow || (capture_ && !capture_->followsWindow()))
        endCapture();
    if (follow) {
        const double ratio = window()->effectiveDevicePixelRatio();
        content.origin = (mapToScene({0, 0}) * ratio).toPoint();
        content.resize(window()->rhi(), QSize(int(std::ceil(width() * ratio)), int(std::ceil(height() * ratio))));
        if (!capture_) {
            // Comes from the thread of the capture.
            capture_ = ScreenCapture::start(window(), picture_ == Awaited, [item = QPointer(this), told = provider->told, number = captures_](bool there) {
                if (there && told->exchange(true))
                    return;
                QMetaObject::invokeMethod(qApp, [item, number, there] {
                    if (!item || number != item->captures_)
                        return;
                    item->setPicture(there ? Present : Missing);
                    item->update();
                }, Qt::QueuedConnection);
            });
        }
    }
    // Without a new one, an old picture is not shown either.
    content.capture = picture_ == Missing ? nullptr : capture_;
    emit provider->textureChanged();
    return nullptr;
}

} // namespace glass_ui
