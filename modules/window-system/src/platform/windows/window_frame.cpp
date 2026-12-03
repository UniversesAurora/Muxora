// SPDX-License-Identifier: MIT
#include "window_frame.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QScopeGuard>
#include <QVariant>
#include <QWindow>
#include <QtGui/private/qhighdpiscaling_p.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif

namespace window_system {
#ifdef Q_OS_WIN
namespace {

constexpr auto frameStateName = "_windowSystemNativeFrameState";

WId existingWinId(const QWindow* window)
{
    return window && window->handle() ? window->winId() : WId(0);
}

// UxTheme's internal caption/frame paint notifications, also guarded by
// FramelessHelper's Windows backend. These are not public Win32 API contracts:
// https://github.com/wangwenx190/framelesshelper/blob/main/src/core/framelesshelper_win.cpp#L1247-L1285
constexpr UINT wmNcUahDrawCaption = 0x00ae;
// Marks an HWND whose frame applyNativeFrame() has switched over. Stored on the
// HWND itself: it survives Qt's style and flag changes and dies with the HWND,
// even when Windows recycles the numeric handle.
constexpr auto frameAppliedProperty = L"WindowSystemCustomFrame";
constexpr UINT wmNcUahDrawFrame = 0x00af;

// Qt emulates full screen with a captionless popup style. Our own frame style
// always keeps WS_THICKFRAME, so this style can only be Qt's full screen.
bool isFullScreenStyle(DWORD style)
{
    return (style & WS_POPUP) && !(style & WS_THICKFRAME);
}

bool fullScreenRequested(QWindow* window)
{
    if (window->windowStates().testFlag(Qt::WindowFullScreen)) return true;
    // Qt flushes queued state events in the middle of that transition, so
    // both can briefly report an earlier state. The native style cannot.
    const auto handle = reinterpret_cast<HWND>(existingWinId(window));
    return handle && isFullScreenStyle(DWORD(GetWindowLongPtrW(handle, GWL_STYLE)));
}

DWORD normalFrameStyle(DWORD style, bool compact = false)
{
    // Keep caption/resize/state styles for DWM, but omit the stock system-menu
    // caption buttons. Removing WS_SYSMENU restores the Win11 HTMAXBUTTON Snap
    // flyout in normal windows with a completely custom client frame.
    // Our separately owned popup still dispatches the normal system commands.
    // Compact shapes also remove the caption to avoid a stock Basic frame.
    // Without WS_DLGFRAME there is no caption. Keep the remaining style bits;
    // sizingFrame() and NCCALCSIZE remove the preview's non-client border,
    // while applyNativeFrame() preserves the client geometry.
    const auto framed = (style | DWORD(WS_OVERLAPPEDWINDOW)) & ~DWORD(WS_POPUP | WS_SYSMENU);
    return compact ? framed & ~DWORD(WS_DLGFRAME) : framed;
}

class NativeFrameState final : public QObject {
public:
    explicit NativeFrameState(QWindow* window) : QObject(window), window_(window)
    {
        setObjectName(QString::fromLatin1(frameStateName));
        window->installEventFilter(this);
    }

    void setHovered(QObject* button, const QPointF& position = {})
    {
        if (hovered == button) return;
        const QPointer<NativeFrameState> self(this);
        const QPointer<QObject> next(button);
        const QPointer<QObject> previous = hovered;
        hovered.clear();
        const auto callback = client.setCaptionHovered;
        if (previous && callback) callback(previous, false, {});
        if (!self || !next) return;
        hovered = next;
        if (callback) callback(next, true, position);
    }

    void cancelPress()
    {
        const QPointer<NativeFrameState> self(this);
        const auto connection = std::exchange(pressedDestroyed, QMetaObject::Connection{});
        const bool capturedPress = bool(connection);
        QObject::disconnect(connection);
        const QPointer<QObject> previous = pressed;
        pressed.clear();
        const auto callback = client.setCaptionPressed;
        if (capturedPress && window_) {
            const auto handle = reinterpret_cast<HWND>(existingWinId(window_));
            if (handle && GetCapture() == handle) ReleaseCapture();
        }
        if (!self) return;
        if (previous && callback) callback(previous, false);
    }

    NativeFrameClient client;
    QPointer<QObject> hovered;
    QPointer<QObject> pressed;
    QMetaObject::Connection pressedDestroyed;
    bool trackingNonClient = false;
    HWND configuredHandle = nullptr;
    HWND recalculatedHandle = nullptr;
    bool recalculatedCompact = false;
    NativeTransitionConfiguration transitions;
    NativeFrameConfiguration configuration;
    NativePaintGuardActivity paintGuards;
    bool attributesReady = false;
    bool configuring = false;
    bool extending = false;
    bool dropCommit = false;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        const QPointer<NativeFrameState> self(this);
        if (watched == window_ && event->type() == QEvent::PlatformSurface) {
            const auto kind = static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType();
            configuredHandle = nullptr;
            recalculatedHandle = nullptr;
            attributesReady = false;
            trackingNonClient = false;
            if (kind == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                cancelPress();
                if (self) setHovered(nullptr);
            }
            if (!self) return true;
            if (kind == QPlatformSurfaceEvent::SurfaceCreated && window_)
                applyNativeFrame(window_);
        }
        if (!self) return true;
        if (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::WindowStateChange) {
            cancelPress();
            if (self) setHovered(nullptr);
            if (self && window_ && event->type() == QEvent::WindowStateChange)
                applyNativeFrame(window_);
        }
        return self ? QObject::eventFilter(watched, event) : true;
    }

private:
    QPointer<QWindow> window_;
};

NativeFrameState* findFrameState(QWindow* window)
{
    for (auto* child : window->children()) {
        // Runs for every native message; compare without allocating.
        if (child->objectName() == QLatin1StringView(frameStateName)) {
            if (auto* state = dynamic_cast<NativeFrameState*>(child)) return state;
        }
    }
    return nullptr;
}

NativeFrameState* frameState(QWindow* window)
{
    if (auto* state = findFrameState(window)) return state;
    return new NativeFrameState(window);
}

UINT windowDpi(HWND handle, QWindow* window)
{
    // Resolve the per-window APIs so this source does not impose a newer SDK
    // import requirement. The fallback still uses this window's Qt screen.
    using DpiFunction = UINT(WINAPI*)(HWND);
    static const auto dpiForWindow = std::bit_cast<DpiFunction>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (dpiForWindow) {
        const UINT dpi = dpiForWindow(handle);
        if (dpi) return dpi;
    }
    return UINT(std::max(96, qRound(window->devicePixelRatio() * 96.0)));
}

int resizeBorder(HWND handle, QWindow* window)
{
    using MetricFunction = int(WINAPI*)(int, UINT);
    static const auto metricsForDpi = std::bit_cast<MetricFunction>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi"));
    const UINT dpi = windowDpi(handle, window);
    if (metricsForDpi) {
        return std::max(1, metricsForDpi(SM_CXSIZEFRAME, dpi) + metricsForDpi(SM_CXPADDEDBORDER, dpi));
    }
    return std::max(1, qRound(6.0 * window->devicePixelRatio()));
}

// The frame WM_NCCALCSIZE keeps outside a normal window's client: Windows'
// own left, right and bottom border for this style and DPI. The custom
// caption replaces the top.
RECT sizingFrame(HWND handle, QWindow* window)
{
    // A shaped preview has no usable sizing border. Its complete HWND is
    // client content, so the compositor cannot draw a rectangular frame
    // across the transparent part of its tab row.
    if (window->property("windowSystemDragPresentation").toBool()) return {};
    using AdjustFunction = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static const auto adjustForDpi = std::bit_cast<AdjustFunction>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    const auto style = DWORD(GetWindowLongPtrW(handle, GWL_STYLE));
    const auto extendedStyle = DWORD(GetWindowLongPtrW(handle, GWL_EXSTYLE));
    RECT frame{};
    const BOOL adjusted = adjustForDpi ? adjustForDpi(&frame, style, FALSE, extendedStyle, windowDpi(handle, window))
                                       : AdjustWindowRectEx(&frame, style, FALSE, extendedStyle);
    if (!adjusted) return {};
    return {-frame.left, 0, frame.right, frame.bottom};
}

bool clientScreenRect(HWND handle, RECT* client)
{
    if (!GetClientRect(handle, client)) return false;
    // A zero result is also a valid offset for a client at the screen origin.
    MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(client), 2);
    return true;
}

POINT screenPosition(LPARAM position)
{
    // LOWORD/HIWORD lose the sign on monitors left/above the primary monitor.
    return {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
}

QPointF logicalClientPosition(QWindow* window, HWND handle, POINT point, bool fromScreen)
{
    if (fromScreen) ScreenToClient(handle, &point);
    const qreal ratio = std::max<qreal>(1.0, window->devicePixelRatio());
    return {point.x / ratio, point.y / ratio};
}

QObject* nativeCaptionButtonAt(QWindow* window, const QPointF& position)
{
    if (fullScreenRequested(window) || window->property("windowSystemDragPresentation").toBool()) return nullptr;
    const auto callback = frameState(window)->client.captionButtonAt;
    return callback ? callback(position) : nullptr;
}

// Drops the axes a fixed window size cannot change from a native sizing hit.
// What remains of a corner is its other edge; nothing left is a plain border.
LRESULT allowedResizeHit(LRESULT hit, bool resizeX, bool resizeY)
{
    if (hit < HTLEFT || hit > HTBOTTOMRIGHT) return hit;
    const bool left = resizeX && (hit == HTLEFT || hit == HTTOPLEFT || hit == HTBOTTOMLEFT);
    const bool right = resizeX && (hit == HTRIGHT || hit == HTTOPRIGHT || hit == HTBOTTOMRIGHT);
    const bool top = resizeY && (hit == HTTOP || hit == HTTOPLEFT || hit == HTTOPRIGHT);
    const bool bottom = resizeY && (hit == HTBOTTOM || hit == HTBOTTOMLEFT || hit == HTBOTTOMRIGHT);
    if (!left && !right && !top && !bottom) return HTBORDER;
    return top ? (left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP) :
        bottom ? (left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM) :
        left ? HTLEFT : HTRIGHT;
}

bool isCaptionHit(WPARAM hit)
{
    return hit == HTMAXBUTTON || hit == HTMINBUTTON || hit == HTCLOSE;
}

void extendFrame(QWindow* window, HWND handle, bool force = false)
{
    auto* state = frameState(window);
    const bool compact = window->property("windowSystemDragPresentation").toBool();
    const bool fullscreen = fullScreenRequested(window);
    const bool expanded = fullscreen || IsZoomed(handle) || window->windowStates().testFlag(Qt::WindowMaximized);
    if (state->extending) return;
    if (!force && state->attributesReady && state->configuredHandle == handle && state->configuration.compact == compact
        && state->configuration.expanded == expanded && state->configuration.fullscreen == fullscreen) {
        BOOL enabled = FALSE;
        // A full-caption HWND with a region can lose its DWM NC surface. The
        // captionless transition used for compact previews retains composition;
        // do not treat a successful policy write alone as the actual NC state.
        if (SUCCEEDED(DwmGetWindowAttribute(handle, DWMWA_NCRENDERING_ENABLED, &enabled, sizeof(enabled)))
            && enabled) return;
    }
    const QPointer<NativeFrameState> retained(state);
    state->extending = true;
    const auto reset = qScopeGuard([retained] { if (retained) retained->extending = false; });
    const auto revision = state->configuration.revision + 1;
    // Retain DWM composition in every presentation. Switching it off invalidates
    // the extended frame and allows an intermediate basic non-client frame.
    // Compact previews change corners and border, never the compositor's policy.
    const DWMNCRENDERINGPOLICY policy = DWMNCRP_ENABLED;
    const HRESULT policyResult = DwmSetWindowAttribute(handle, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    if (!retained) return;
    // Ordinary windows follow the compositor's transitions. Only a carrier
    // being committed into a tab group suppresses its removal transition.
    // Windows' global animation/accessibility preferences are never changed.
    const BOOL forceDisableTransitions = state->dropCommit ? TRUE : FALSE;
    const HRESULT transitionResult = DwmSetWindowAttribute(handle, DWMWA_TRANSITIONS_FORCEDISABLED,
        &forceDisableTransitions, sizeof(forceDisableTransitions));
    if (!retained) return;
    // The real sizing frame gives the window its DWM shadow and border, so
    // nothing extends into the client.
    const MARGINS margins{};
    const HRESULT marginsResult = DwmExtendFrameIntoClientArea(handle, &margins);
    if (!retained) return;
    // DWMWA_WINDOW_CORNER_PREFERENCE / DWMWCP_ROUND. Older Windows returns
    // E_INVALIDARG; its normal square corners and resize behavior remain valid.
    constexpr DWORD cornerPreferenceAttribute = 33;
    const DWORD cornerPreference = compact || expanded ? 1 : 2;
    const HRESULT cornerResult = DwmSetWindowAttribute(handle, cornerPreferenceAttribute, &cornerPreference, sizeof(cornerPreference));
    constexpr DWORD borderColorAttribute = 34;
    const COLORREF borderColor = compact || expanded ? COLORREF(0xfffffffe) : COLORREF(0xffffffff);
    const HRESULT borderResult = DwmSetWindowAttribute(handle, borderColorAttribute, &borderColor, sizeof(borderColor));
    if (!retained) return;
    state->configuredHandle = handle;
    state->transitions = {true, qint32(transitionResult), forceDisableTransitions != FALSE};
    state->configuration = {true, compact, true, qint32(policyResult), qint32(marginsResult), revision,
        expanded, fullscreen, quint32(cornerPreference), qint32(cornerResult), quint32(borderColor), qint32(borderResult)};
    state->attributesReady = SUCCEEDED(policyResult) && SUCCEEDED(transitionResult) && SUCCEEDED(marginsResult);
}

bool finishCaptionClick(QWindow* window, MSG* message, NativeFrameState* state, qintptr* result, bool fromScreen)
{
    if (!state->pressed) return false;
    const QPointer<QObject> button = state->pressed;
    const QPointer<QWindow> retainedWindow(window);
    const QPointer<NativeFrameState> retainedState(state);
    const auto callback = state->client.activateCaption;
    const POINT nativePoint = screenPosition(message->lParam);
    const QPointF position = logicalClientPosition(window, message->hwnd, nativePoint, fromScreen);
    const bool activate = nativeCaptionButtonAt(window, position) == button;
    if (!retainedWindow || !retainedState) { *result = 0; return true; }
    state->cancelPress();
    *result = 0;
    // Call the real accessible Qt button once, rather than bypassing its slot
    // with a second native SC_MAXIMIZE/SC_RESTORE transition.
    if (retainedWindow && activate && button && callback) callback(button);
    return true;
}

} // namespace
#endif

void setNativeFrameClient(QWindow* window, NativeFrameClient client)
{
#ifdef Q_OS_WIN
    Q_ASSERT(window);
    const QPointer<NativeFrameState> state(frameState(window));
    state->cancelPress();
    if (!state) return;
    state->setHovered(nullptr);
    if (state) state->client = std::move(client);
#else
    Q_UNUSED(window)
    Q_UNUSED(client)
#endif
}

void setNativeFrameCompact(QWindow* window, bool compact)
{
    Q_ASSERT(window);
    if (window->property("windowSystemDragPresentation").toBool() == compact) return;
    const QPointer<QWindow> retained(window);
    window->setProperty("windowSystemDragPresentation", compact);
    if (retained && window->handle()) applyNativeFrame(window);
}

void applyNativeFrame(QWindow* window)
{
#ifdef Q_OS_WIN
    if (!window || !window->isTopLevel()) return;
    // Applying the frame opts the window in: handleNativeFrame() serves only
    // windows that have this state. Create it to observe HWND creation and
    // replacement before requesting the handle.
    auto* state = frameState(window);
    if (state->configuring) return;
    const QPointer<NativeFrameState> retained(state);
    const QPointer<QWindow> observed(window);
    state->configuring = true;
    const auto reset = qScopeGuard([retained] { if (retained) retained->configuring = false; });
    const auto handle = reinterpret_cast<HWND>(window->winId());
    if (!observed || !retained || !IsWindow(handle)) return;
    // Establish the compositor attributes before requesting the native frame
    // recalculation. A visible replacement must not paint the interim style.
    extendFrame(window, handle);
    if (!observed) return;
    if (!fullScreenRequested(window)) {
        const bool compact = window->property("windowSystemDragPresentation").toBool();
        const bool presentationChanged = state->recalculatedHandle != handle || state->recalculatedCompact != compact;
        const LONG_PTR original = GetWindowLongPtrW(handle, GWL_STYLE);
        const LONG_PTR desired = normalFrameStyle(DWORD(original), compact);
        if (desired != original) {
            SetWindowLongPtrW(handle, GWL_STYLE, desired);
            if (!observed) return;
            // Qt copies the window menu while a new HWND still has WS_SYSMENU.
            // Drop that copy: our own menu is the only system menu.
            if (original & WS_SYSMENU) GetSystemMenu(handle, TRUE);
        }
        if (desired != original || presentationChanged) {
            // Region removal does not change the style. Recalculate the
            // custom client when leaving a compact presentation as well, so
            // Windows cannot retain the shaped HWND's previous NC geometry.
            // The client never moves or resizes: a new HWND still has Qt's
            // standard caption frame, so place the outer rectangle around
            // the current client in the same call that removes it.
            RECT client{}, outer{};
            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOREDRAW;
            if (!IsZoomed(handle) && !IsIconic(handle) && clientScreenRect(handle, &client)) {
                const RECT frame = sizingFrame(handle, window);
                outer = {client.left - frame.left, client.top, client.right + frame.right, client.bottom + frame.bottom};
            } else flags |= SWP_NOMOVE | SWP_NOSIZE;
            SetPropW(handle, frameAppliedProperty, HANDLE(1));
            const BOOL recalculated = SetWindowPos(handle, nullptr, outer.left, outer.top,
                outer.right - outer.left, outer.bottom - outer.top, flags);
            if (!observed) return;
            if (recalculated) {
                const auto callback = state->client.frameMarginsChanged;
                if (callback) callback();
                if (!observed || !retained) return;
                state->recalculatedHandle = handle; state->recalculatedCompact = compact;
                ++state->paintGuards.clientRecalculations;
            } else state->recalculatedHandle = nullptr;
            window->requestUpdate();
        }
    }
#else
    Q_UNUSED(window)
#endif
}

void setNativeDropCommit(QWindow* window, bool committing)
{
#ifdef Q_OS_WIN
    if (!window || !window->isTopLevel()) return;
    const QPointer<NativeFrameState> state(frameState(window));
    state->dropCommit = committing;
    const auto handle = reinterpret_cast<HWND>(existingWinId(window));
    if (!handle) return;
    const BOOL disabled = committing ? TRUE : FALSE;
    const HRESULT result = DwmSetWindowAttribute(handle, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled));
    if (state) state->transitions = {true, qint32(result), committing};
#else
    Q_UNUSED(window)
    Q_UNUSED(committing)
#endif
}

NativeTransitionConfiguration nativeTransitionConfiguration(QWindow* window)
{
#ifdef Q_OS_WIN
    if (window) if (const auto* state = findFrameState(window))
        if (const auto handle = reinterpret_cast<HWND>(existingWinId(window)); handle && state->configuredHandle == handle)
            return state->transitions;
#else
    Q_UNUSED(window)
#endif
    return {};
}

NativeFrameConfiguration nativeFrameConfiguration(QWindow* window)
{
#ifdef Q_OS_WIN
    if (window) if (const auto* state = findFrameState(window))
        if (const auto handle = reinterpret_cast<HWND>(existingWinId(window)); handle && state->configuredHandle == handle)
            return state->configuration;
#else
    Q_UNUSED(window)
#endif
    return {};
}

NativePaintGuardActivity nativePaintGuardActivity(QWindow* window)
{
#ifdef Q_OS_WIN
    if (window) if (const auto* state = findFrameState(window)) return state->paintGuards;
#else
    Q_UNUSED(window)
#endif
    return {};
}

bool hasNormalNativePlacement(const QWindow* window)
{
#ifdef Q_OS_WIN
    const auto handle = window ? reinterpret_cast<HWND>(existingWinId(window)) : nullptr;
    return !handle || (!IsZoomed(handle) && !IsIconic(handle));
#else
    Q_UNUSED(window)
    return true;
#endif
}

QRect nativeNormalGeometry(const QWindow* window)
{
#ifdef Q_OS_WIN
    // The system's own record, which no queued move or resize event can
    // miss. Qt's QPlatformWindow::normalGeometry() subtracts the frame of
    // the current state; a normal window of ours keeps only sizingFrame().
    const auto handle = window ? reinterpret_cast<HWND>(existingWinId(window)) : nullptr;
    if (!handle || !GetPropW(handle, frameAppliedProperty)) return {};
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(handle, &placement)) return {};
    RECT frame = placement.rcNormalPosition;
    // Workspace coordinates, as in Qt's windowPlacementOffset().
    if (!(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST), &monitor))
            OffsetRect(&frame, monitor.rcWork.left - monitor.rcMonitor.left, monitor.rcWork.top - monitor.rcMonitor.top);
    }
    const RECT border = sizingFrame(handle, const_cast<QWindow*>(window));
    const QRect client(QPoint(frame.left + border.left, frame.top + border.top),
                       QPoint(frame.right - border.right - 1, frame.bottom - border.bottom - 1));
    return QHighDpi::fromNativePixels(client, window);
#else
    Q_UNUSED(window)
    return {};
#endif
}

bool handleNativeFrame(QWindow* window, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (!window || !message || !result || !window->isTopLevel() || !findFrameState(window)) return false;
    auto* msg = static_cast<MSG*>(message);
    switch (msg->message) {
    case WM_STYLECHANGING:
        if (msg->wParam == WPARAM(GWL_STYLE) && msg->lParam) {
            // Leave Qt's full-screen style alone. Its state may still be stale.
            auto* styles = reinterpret_cast<STYLESTRUCT*>(msg->lParam);
            if (!(styles->styleNew & WS_CHILD) && !isFullScreenStyle(styles->styleNew))
                styles->styleNew = normalFrameStyle(styles->styleNew, window->property("windowSystemDragPresentation").toBool());
        }
        // Keep Qt's window flags, state bookkeeping and style-change dispatch.
        return false;
    case WM_GETMINMAXINFO:
        if (msg->lParam && !fullScreenRequested(window)) {
            // Initialize the Win32 defaults, then apply the host's public Qt
            // limits to the client, without a native caption's height.
            DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(MONITORINFO);
            if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
                auto* sizes = reinterpret_cast<MINMAXINFO*>(msg->lParam);
                // Retain the standard invisible maximized resize borders:
                // Qt computes logical client geometry by subtracting them
                // from the outer rectangle. NCCALCSIZE clips the real client
                // to the exact work area, so the chrome reaches screen edges.
                const int border = resizeBorder(msg->hwnd, window);
                sizes->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left - border,
                                        monitor.rcWork.top - monitor.rcMonitor.top - border};
                const qreal ratio = window->devicePixelRatio();
                const auto nativeSize = [ratio](int logical, bool minimum) {
                    const double scaled = logical * ratio;
                    const double rounded = minimum ? std::ceil(scaled) : std::floor(scaled);
                    return LONG(std::clamp(rounded, 0.0, double(std::numeric_limits<LONG>::max())));
                };
                auto minimum = window->minimumSize();
                auto maximum = window->maximumSize();
                const QPointer<QWindow> retained(window);
                const auto minimumSize = frameState(window)->client.minimumSize;
                const auto maximumSize = frameState(window)->client.maximumSize;
                if (minimumSize) minimum = minimum.expandedTo(minimumSize());
                if (!retained) { *result = 0; return true; }
                if (maximumSize) maximum = maximum.boundedTo(maximumSize());
                if (!retained) { *result = 0; return true; }
                sizes->ptMinTrackSize = {nativeSize(minimum.width(), true), nativeSize(minimum.height(), true)};
                const LONG maximumClientWidth = std::max(sizes->ptMinTrackSize.x, nativeSize(maximum.width(), false));
                const LONG maximumClientHeight = std::max(sizes->ptMinTrackSize.y, nativeSize(maximum.height(), false));
                const bool maximized = IsZoomed(msg->hwnd) || window->windowStates().testFlag(Qt::WindowMaximized);
                const auto framed = [](LONG extent, int extra) {
                    return LONG(std::min<qint64>(std::numeric_limits<LONG>::max(), qint64(extent) + extra));
                };
                // Tracking sizes are outer sizes: add the invisible borders
                // outside the client. A maximized HWND has them on all sides.
                const RECT frame = sizingFrame(msg->hwnd, window);
                const int frameX = maximized ? 2 * border : int(frame.left + frame.right);
                const int frameY = maximized ? 2 * border : int(frame.bottom);
                sizes->ptMinTrackSize = {framed(sizes->ptMinTrackSize.x, frameX), framed(sizes->ptMinTrackSize.y, frameY)};
                sizes->ptMaxTrackSize = {framed(maximumClientWidth, frameX), framed(maximumClientHeight, frameY)};
                sizes->ptMaxSize = {
                    framed(std::min(monitor.rcWork.right - monitor.rcWork.left, maximumClientWidth), 2 * border),
                    framed(std::min(monitor.rcWork.bottom - monitor.rcWork.top, maximumClientHeight), 2 * border)};
                *result = 0;
                return true;
            }
        }
        // Unavailable monitors and full-screen transitions keep Qt's handler.
        // Normal cases use Qt's public size limits, scaled for this HWND's
        // associated Qt window; WM_DPICHANGED remains entirely with Qt.
        return false;
    case WM_WINDOWPOSCHANGING:
        if (msg->lParam && IsZoomed(msg->hwnd) && !IsIconic(msg->hwnd) && !fullScreenRequested(window)) {
            // Qt's frameless WM_SIZE handler tries to replace a bounded
            // maximized outer rectangle with the whole work area. Reapply
            // this HWND's size hints before that correction changes the real
            // client size. An unchanged rectangle produces no resize loop.
            auto* position = reinterpret_cast<WINDOWPOS*>(msg->lParam);
            MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
            if (!(position->flags & (SWP_NOSIZE | SWP_NOMOVE))
                && GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &monitor)
                && position->x == monitor.rcMonitor.left && position->y == monitor.rcMonitor.top
                && position->cx == monitor.rcWork.right - monitor.rcWork.left
                && position->cy == monitor.rcWork.bottom - monitor.rcWork.top) {
                // Only recognize Qt's exact corrective work-area request.
                // Preserve proposed moves to another monitor or DPI rectangle.
                const QPointer<QWindow> observed(window);
                MINMAXINFO hints{};
                SendMessageW(msg->hwnd, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&hints));
                if (!observed || !IsWindow(msg->hwnd)) { *result = 0; return true; }
                if (hints.ptMaxSize.x <= 0 || hints.ptMaxSize.y <= 0) return false;
                position->cx = hints.ptMaxSize.x; position->cy = hints.ptMaxSize.y;
                position->x = monitor.rcMonitor.left + hints.ptMaxPosition.x;
                position->y = monitor.rcMonitor.top + hints.ptMaxPosition.y;
            }
        }
        return false;
    case WM_NCPAINT:
        // The complete frame is a Qt client. A native window region can make
        // DWM NC rendering ineligible even with DWMNCRP_ENABLED, so letting
        // DefWindowProc paint here would expose a basic caption while dragging.
        if (!window->property("windowSystemDragPresentation").toBool()) {
            BOOL enabled = FALSE;
            if (SUCCEEDED(DwmGetWindowAttribute(msg->hwnd, DWMWA_NCRENDERING_ENABLED, &enabled, sizeof(enabled))) && enabled)
                return false; // Preserve DWM's normal border, shadow and maximized frame.
        }
        ++frameState(window)->paintGuards.paintsSuppressed;
        *result = 0;
        return true;
    case WM_NCACTIVATE:
        // Keep the native activation bookkeeping, without its NC repaint.
        // Minimized windows retain the documented default processing.
        if (IsIconic(msg->hwnd)) return false;
        ++frameState(window)->paintGuards.activationsSuppressed;
        *result = DefWindowProcW(msg->hwnd, msg->message, msg->wParam, LPARAM(-1));
        return true;
    case wmNcUahDrawCaption:
    case wmNcUahDrawFrame:
        // Our caption/control strips may live anywhere in the client, so a
        // theme's stock caption must never overwrite its upper-right pixels.
        // Unlike blocking all WM_NCPAINT, this leaves DWM's border path intact.
        ++frameState(window)->paintGuards.themedPaintsSuppressed;
        *result = 0;
        return true;
    case WM_NCCALCSIZE: {
        // Until applyNativeFrame() switches a new HWND over, keep the frame Qt
        // created it with, so Qt's creation geometry holds; the switch then
        // keeps the client in place.
        if (!msg->lParam || !GetPropW(msg->hwnd, frameAppliedProperty)) return false;
        auto* bounds = msg->wParam ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam)->rgrc[0]
                                  : reinterpret_cast<RECT*>(msg->lParam);
        // Qt applies the new style before it updates its window state, so the
        // style is what tells a full-screen frame apart, in both directions.
        if (isFullScreenStyle(DWORD(GetWindowLongPtrW(msg->hwnd, GWL_STYLE))) || IsIconic(msg->hwnd)
            || window->property("windowSystemDragPresentation").toBool()) {
            // The client covers the whole window.
        } else if (IsZoomed(msg->hwnd)) {
            MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(MonitorFromRect(bounds, MONITOR_DEFAULTTONEAREST), &monitor)) {
                // Windows retains invisible resize borders around a maximized
                // overlapped window. Its client area must exclude that frame,
                // so custom chrome is fully visible inside the work area.
                const int border = resizeBorder(msg->hwnd, window);
                bounds->left = std::max(bounds->left + border, monitor.rcWork.left);
                bounds->top = std::max(bounds->top + border, monitor.rcWork.top);
                bounds->right = std::min(bounds->right - border, monitor.rcWork.right);
                bounds->bottom = std::min(bounds->bottom - border, monitor.rcWork.bottom);
            }
        } else {
            // Keep Windows' sizing border outside the left, right and bottom
            // of the client, invisible like every Win32 window's, so the
            // client's edge pixels belong to its content. The custom caption
            // reaches the top. Compact previews use the full client above;
            // applyNativeFrame keeps that client fixed while changing borders.
            const RECT frame = sizingFrame(msg->hwnd, window);
            bounds->left += frame.left;
            bounds->right -= frame.right;
            bounds->bottom -= frame.bottom;
        }
        *result = 0; // No native caption.
        return true;
    }
    case WM_NCHITTEST: {
        if (window->property("windowSystemDragPresentation").toBool()) { *result = HTCLIENT; return true; }
        const POINT point = screenPosition(msg->lParam);
        RECT bounds{};
        if (!GetWindowRect(msg->hwnd, &bounds)) return false;
        const QPointF position = logicalClientPosition(window, msg->hwnd, point, true);
        // Caption controls sit against the top edge. Their visible rectangle
        // owns the hit before the resize rim, so its upper pixels also expose
        // the native Snap affordance in a restored window. The rest of every
        // edge/corner retains its ordinary resize hit.
        const QPointer<QWindow> retained(window);
        const auto* button = nativeCaptionButtonAt(window, position);
        if (!retained) { *result = 0; return true; }
        if (button) { *result = HTMAXBUTTON; return true; }
        if (!IsZoomed(msg->hwnd) && !fullScreenRequested(window)) {
            const bool resizeX = window->minimumWidth() < window->maximumWidth();
            const bool resizeY = window->minimumHeight() < window->maximumHeight();
            RECT client{};
            GetClientRect(msg->hwnd, &client);
            MapWindowPoints(msg->hwnd, nullptr, reinterpret_cast<POINT*>(&client), 2);
            if (!PtInRect(&client, point)) {
                // The invisible left, right and bottom border: Windows' own
                // edges and corners, less the axes a fixed size cannot change.
                *result = allowedResizeHit(DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam), resizeX, resizeY);
                return true;
            }
            // The top has no border outside the client. A thin band at the
            // top of the custom caption resizes instead.
            if (resizeY && point.y < bounds.top + resizeBorder(msg->hwnd, window)) { *result = HTTOP; return true; }
        }
        *result = HTCLIENT;
        // Keep title movement in Qt: a floating title carries the whole-window
        // docking payload; returning HTCAPTION would start a separate OS drag.
        return true;
    }
    case WM_NCMOUSEMOVE: {
        const QPointer<NativeFrameState> state(frameState(window));
        if (!isCaptionHit(msg->wParam)) {
            state->setHovered(nullptr);
            if (!state) { *result = 0; return true; }
            return false;
        }
        const auto position = logicalClientPosition(window, msg->hwnd, screenPosition(msg->lParam), true);
        const QPointer<QObject> button(nativeCaptionButtonAt(window, position));
        if (!state) { *result = 0; return true; }
        state->setHovered(button, position);
        if (!state) { *result = 0; return true; }
        if (!button) return false;
        if (!state->trackingNonClient) {
            TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_NONCLIENT | TME_LEAVE, msg->hwnd, 0};
            state->trackingNonClient = TrackMouseEvent(&tracking);
        }
        // Only maximize forwards native hover processing for the Win11 Snap
        // flyout. Minimize/close are painted by the actual accessible Qt button.
        *result = msg->wParam == HTMAXBUTTON
            ? DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam) : 0;
        return true;
    }
    case WM_NCMOUSELEAVE: {
        const QPointer<NativeFrameState> state(frameState(window));
        state->trackingNonClient = false;
        state->setHovered(nullptr);
        if (!state) { *result = 0; return true; }
        return false;
    }
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK: {
        if (!isCaptionHit(msg->wParam)) return false;
        const QPointer<NativeFrameState> state(frameState(window));
        const auto position = logicalClientPosition(window, msg->hwnd, screenPosition(msg->lParam), true);
        const QPointer<QObject> button(nativeCaptionButtonAt(window, position));
        if (!state) { *result = 0; return true; }
        if (button) {
            state->cancelPress();
            if (!state || !button) { *result = 0; return true; }
            state->pressed = button;
            state->pressedDestroyed = QObject::connect(button, &QObject::destroyed, state,
                [state] { if (state) state->cancelPress(); });
            const auto callback = state->client.setCaptionPressed;
            if (callback) callback(button, true);
            if (!state) { *result = 0; return true; }
            if (state->pressed) SetCapture(msg->hwnd);
            *result = 0;
            return true;
        }
        return false;
    }
    case WM_NCLBUTTONUP:
        return finishCaptionClick(window, msg, frameState(window), result, true);
    case WM_LBUTTONUP:
        return finishCaptionClick(window, msg, frameState(window), result, false);
    case WM_MOUSEMOVE: {
        const QPointer<NativeFrameState> state(frameState(window));
        if (!state->pressed) {
            state->setHovered(nullptr);
            if (!state) { *result = 0; return true; }
            return false;
        }
        const auto position = logicalClientPosition(window, msg->hwnd, screenPosition(msg->lParam), false);
        const QPointer<QObject> pressed = state->pressed;
        const auto callback = state->client.setCaptionPressed;
        const bool inside = nativeCaptionButtonAt(window, position) == pressed;
        if (!state) { *result = 0; return true; }
        if (pressed && callback) callback(pressed, inside);
        *result = 0;
        return true;
    }
    case WM_NCDESTROY:
        RemovePropW(msg->hwnd, frameAppliedProperty);
        return false;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED: {
        const QPointer<NativeFrameState> state(frameState(window));
        state->cancelPress();
        if (!state) { *result = 0; return true; }
        return false;
    }
    case WM_SYSKEYDOWN:
        if (msg->wParam == VK_SPACE) {
            showNativeSystemMenu(window, quintptr(msg->hwnd));
            *result = 0;
            return true;
        }
        return false;
    case WM_SYSCHAR:
        if (msg->wParam == VK_SPACE) {
            *result = 0;
            return true;
        }
        return false;
    case WM_ACTIVATE: {
        const QPointer<QWindow> retained(window);
        extendFrame(window, msg->hwnd);
        if (!retained) { *result = 0; return true; }
        return false;
    }
    case WM_DWMCOMPOSITIONCHANGED: {
        const QPointer<QWindow> retained(window);
        extendFrame(window, msg->hwnd, true);
        if (!retained) { *result = 0; return true; }
        return false;
    }
    default:
        // In particular, Qt retains WM_GETMINMAXINFO / WM_DPICHANGED handling
        // for live size constraints and per-monitor logical geometry changes.
        return false;
    }
#else
    Q_UNUSED(window)
    Q_UNUSED(message)
    Q_UNUSED(result)
    return false;
#endif
}

} // namespace window_system
