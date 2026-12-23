// SPDX-License-Identifier: MIT
#pragma once

#include <QtGlobal>
#include <QPointF>
#include <QRect>
#include <QSize>
#include "window_menu.hpp"
#include <functional>

class QObject;
class QWindow;

namespace window_system {

// A window adapter supplies its real maximize/restore control and bridges
// native hover/press/click to the same accessible control used by client input.
// An empty callback uses QWindow's own size constraints. Platform code never
// inspects a widget or a scene-graph item tree.
struct NativeFrameClient {
    std::function<QSize()> minimumSize;
    std::function<QSize()> maximumSize;
    std::function<QObject*(QPointF)> captionButtonAt;
    std::function<void(QObject*, bool, QPointF)> setCaptionHovered;
    std::function<void(QObject*, bool)> setCaptionPressed;
    std::function<void(QObject*)> activateCaption;
    std::function<void()> frameMarginsChanged;
};

void setNativeFrameClient(QWindow* window, NativeFrameClient client);
// Call once while the window is still hidden. Preparing its HWND before the
// first show lets DWM own native window transitions; later calls do not start
// an animation. Other platforms keep their ordinary Qt behavior.
void applyNativeFrame(QWindow* window);
bool handleNativeFrame(QWindow* window, void* message, qintptr* result);
// Native state can change before Qt delivers its queued state/geometry events.
[[nodiscard]] bool hasNormalNativePlacement(const QWindow* window);
// The rectangle the system restores a maximized or minimized window to, as
// QWindow::geometry() would give it; invalid before the window is created.
[[nodiscard]] QRect nativeNormalGeometry(const QWindow* window);

// Until released, requestUpdate() does nothing, for changes that an expose event
// about to come draws anyway. Returns false when nothing was held: a request
// was already under way, or the platform sends no such event.
[[nodiscard]] bool holdUpdateRequests(QWindow* window);
void releaseUpdateRequests(QWindow* window);

// Diagnostics describe the attributes actually written for this HWND. A cached
// repeated preparation has the same revision; composition changes refresh it.
struct NativeFrameConfiguration {
    bool attempted = false;
    bool nonClientEnabled = false;
    qint32 nonClientResult = 0;
    qint32 marginsResult = 0;
    quint64 revision = 0;
    bool expanded = false;
    bool fullscreen = false;
    quint32 cornerPreference = 2;
    qint32 cornerResult = 0;
    quint32 borderColor = 0xffffffff;
    qint32 borderResult = 0;
};
[[nodiscard]] NativeFrameConfiguration nativeFrameConfiguration(QWindow* window);

// Counts the custom-frame paint guards reached by real native messages.
struct NativePaintGuardActivity {
    quint64 paintsSuppressed = 0;
    quint64 activationsSuppressed = 0;
    quint64 themedPaintsSuppressed = 0;
    quint64 clientRecalculations = 0;
};
[[nodiscard]] NativePaintGuardActivity nativePaintGuardActivity(QWindow* window);

} // namespace window_system
