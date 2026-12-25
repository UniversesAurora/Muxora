// SPDX-License-Identifier: MIT
#pragma once

#include <QPoint>
#include <functional>
#include <memory>

QT_BEGIN_NAMESPACE
class QQuickWindow;
class QRhiTexture;
QT_END_NAMESPACE

namespace glass_ui {

// Follows what the screen shows behind a window. The pictures stay on the
// graphics card.
class ScreenCapture {
public:
    // Whether this system can leave a window out of a picture of the screen.
    static bool supported();

    // For the render thread. `changed` is called on some other thread when what
    // lies behind the area last copied is no longer the same, and with false
    // when the system refuses to tell. The window has to be on the screen; when
    // it is still blank there, the first picture comes sooner. Null if it is
    // drawn in a way this cannot be used with.
    static std::shared_ptr<ScreenCapture> start(QQuickWindow* window, bool blank, std::function<void(bool there)> changed);
    // Ends it, which can be done on any thread and takes no time there.
    ~ScreenCapture();
    void stop();

    // Whether the window is still on the screen that is followed.
    bool followsWindow() const;

    // For the render thread. Fills `target` with what is behind the area of its
    // size that begins at `origin`, in pixels from the corner of the window.
    // False until there is a first picture.
    bool copy(QRhiTexture* target, const QPoint& origin);

private:
    class Private;
    explicit ScreenCapture(std::shared_ptr<Private> d);
    std::shared_ptr<Private> d_;
};

} // namespace glass_ui
