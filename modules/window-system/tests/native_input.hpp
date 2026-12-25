// SPDX-License-Identifier: MIT
#pragma once

// A pointer for tests that need Windows' own routing of mouse messages:
// popup windows, capture and hover across windows. The messages go straight
// to the test's windows, so the user's pointer never moves and the test runs
// on a desktop nobody sees. They cannot drive the system's move loop or
// anything that asks where the pointer is, such as QCursor::pos(); such cases
// belong in native_pointer_test.cpp.

#include <QAbstractNativeEventFilter>
#include <QTest>
#include <QWindow>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace native_input {

#ifdef Q_OS_WIN
// Windows reports that the user's pointer is not in a window as soon as Qt
// asks to be told when it leaves. Only the leaves of this pointer count.
struct LeaveFilter final : QAbstractNativeEventFilter {
    static constexpr WPARAM own = 1;
    LeaveFilter() { QCoreApplication::instance()->installNativeEventFilter(this); }
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
    {
        const auto* msg = static_cast<const MSG*>(message);
        return msg->message == WM_MOUSELEAVE && msg->wParam != own;
    }
};
#endif

enum class Button { Untouched, Press, Release, Click };

// Moves the pointer to a point of the window and then uses the left button.
inline void mouse(QWindow* window, QPoint local, Button button)
{
    if (QTest::currentTestFailed()) return;
    static bool down = false;
#ifdef Q_OS_WIN
    static HWND hovered = nullptr;
    static LeaveFilter leaves;
    const qreal ratio = window->devicePixelRatio();
    POINT point{qRound(local.x() * ratio), qRound(local.y() * ratio)};
    QVERIFY(ClientToScreen(reinterpret_cast<HWND>(window->winId()), &point));
    // Windows picks the receiver of each message only once the ones before it
    // are handled: a press may close a popup or take the capture.
    const auto send = [&](UINT message, WPARAM buttons, int offset = 0) {
        const POINT at{point.x + offset, point.y};
        const HWND receiver = GetCapture() ? GetCapture() : WindowFromPoint(at);
        DWORD process = 0;
        QVERIFY2(receiver && GetWindowThreadProcessId(receiver, &process) && process == GetCurrentProcessId(),
            "No window of this test lies under the pointer");
        POINT client = at;
        QVERIFY(ScreenToClient(receiver, &client));
        QVERIFY2(GetCapture() || SendMessageW(receiver, WM_NCHITTEST, 0, MAKELPARAM(at.x, at.y)) == HTCLIENT,
            "The pointer is on a part of the window that the system handles");
        QVERIFY(PostMessageW(receiver, message, buttons, MAKELPARAM(client.x, client.y)));
        if (hovered && hovered != receiver && IsWindow(hovered)) QVERIFY(PostMessageW(hovered, WM_MOUSELEAVE, LeaveFilter::own, 0));
        hovered = receiver;
        QCoreApplication::processEvents();
    };
    // Qt takes the first move that brings the pointer into its windows only
    // as an entry and drops it, so the pointer arrives from the point beside.
    const WPARAM held = down ? MK_LBUTTON : 0;
    send(WM_MOUSEMOVE, held, -1);
    send(WM_MOUSEMOVE, held);
    if (button == Button::Press || button == Button::Click) send(WM_LBUTTONDOWN, MK_LBUTTON);
    if (button == Button::Release || button == Button::Click) send(WM_LBUTTONUP, 0);
#else
    QTest::mouseMove(window, local);
    if (button == Button::Press || button == Button::Click) QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, local);
    if (button == Button::Release || button == Button::Click) QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, local);
#endif
    if (button != Button::Untouched) down = button == Button::Press;
}
inline void mouse(QWindow* window, QPoint local, bool click = false)
{
    mouse(window, local, click ? Button::Click : Button::Untouched);
}

} // namespace native_input
