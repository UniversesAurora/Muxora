// SPDX-License-Identifier: MIT
#pragma once

#include "../platform/screen_capture.hpp"

#include <QQuickItem>
#include <QSGTextureProvider>
#include <QTimer>

namespace glass_ui {

// Has the texture of what the screen shows behind this item, which is in a
// window with a transparent background. See WindowBackdrop.qml.
class BehindWindow : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    // Follows the screen only then.
    Q_PROPERTY(bool active MEMBER active_ NOTIFY activeChanged FINAL)
    // Whether the system can do this.
    Q_PROPERTY(bool available READ available CONSTANT FINAL)
    // Whether there is a first picture, or none came in time. It takes a few
    // frames, in which a window had better show nothing yet.
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged FINAL)
public:
    explicit BehindWindow(QQuickItem* parent = nullptr);
    ~BehindWindow() override;

    static bool available() { return ScreenCapture::supported(); }
    bool ready() const { return ready_; }
    bool isTextureProvider() const override { return true; }
    QSGTextureProvider* textureProvider() const override;

signals:
    void activeChanged();
    void readyChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    void releaseResources() override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;

private slots:
    void invalidateSceneGraph(); // called by Qt on the render thread

private:
    class Texture;
    class Provider;

    void begin();
    void endCapture();
    void showNew();
    void setReady(bool ready);

    bool active_ = false;
    bool ready_ = false;
    QTimer patience_;
    QMetaObject::Connection moved_[2];
    std::shared_ptr<ScreenCapture> capture_;
    // Lives on the render thread.
    mutable Provider* provider_ = nullptr;
};

} // namespace glass_ui
