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
    // It takes a few frames until there is a first picture, in which a window
    // had better show nothing yet. Missing when none came in time.
    Q_PROPERTY(glass_ui::BehindWindow::Picture picture READ picture NOTIFY pictureChanged FINAL)
public:
    enum Picture { Awaited, Present, Missing };
    Q_ENUM(Picture)

    explicit BehindWindow(QQuickItem* parent = nullptr);
    ~BehindWindow() override;

    static bool available() { return ScreenCapture::supported(); }
    Picture picture() const { return picture_; }
    bool isTextureProvider() const override { return true; }
    QSGTextureProvider* textureProvider() const override;

signals:
    void activeChanged();
    void pictureChanged();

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
    void setPicture(Picture picture);

    bool active_ = false;
    Picture picture_ = Awaited;
    QTimer patience_;
    QMetaObject::Connection moved_[2];
    std::shared_ptr<ScreenCapture> capture_;
    int captures_ = 0; // begun or ended so far
    // Lives on the render thread.
    mutable Provider* provider_ = nullptr;
};

} // namespace glass_ui
