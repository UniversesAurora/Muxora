// SPDX-License-Identifier: MIT
#include "platform/click_through.hpp"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QWindow>

#include <qt_windows.h>
#include <windowsx.h>

namespace window_system {
namespace {

class ClickThrough final : public QObject, public QAbstractNativeEventFilter {
public:
    ClickThrough(QWindow* window, std::function<bool(QPointF)> solid)
        : QObject(window), window_(window), solid_(std::move(solid))
    {
        qApp->installNativeEventFilter(this);
    }

    bool nativeEventFilter(const QByteArray&, void* message, qintptr* result) override
    {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message != WM_NCHITTEST || !window_->handle() || msg->hwnd != HWND(window_->winId())) return false;
        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        if (!ScreenToClient(msg->hwnd, &point) || solid_(QPointF(point.x, point.y) / window_->devicePixelRatio())) return false;
        // Windows goes on with the windows of this thread that lie below.
        *result = HTTRANSPARENT;
        return true;
    }

private:
    QWindow* window_;
    std::function<bool(QPointF)> solid_;
};

} // namespace

void letClicksThrough(QWindow* window, std::function<bool(QPointF)> solid)
{
    new ClickThrough(window, std::move(solid));
}

} // namespace window_system
