// SPDX-License-Identifier: MIT
// The native frame of the Quick workbench and floating windows on Windows:
// prepared before the first show, the custom system menu, system commands,
// the client without a native caption, Qt flag and state changes, expanded
// modes, size limits, placement requests and the paint guards. These verify
// the compositor's frame and real state transitions, not the pixels of DWM's
// animations.
#include "platform/windows/window_frame.hpp"
#include "platform/windows/window_menu.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAbstractNativeEventFilter>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QOperatingSystemVersion>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QTest>
#include <QTimer>
#include <cmath>
#include <iterator>

#include <qt_windows.h>
#include <dwmapi.h>

using namespace window_system;

namespace {

void windowKinds()
{
    QTest::addColumn<bool>("floating");
    QTest::newRow("workbench") << false;
    QTest::newRow("floating") << true;
}

HWND nativeHandle(QWindow* window) { return reinterpret_cast<HWND>(window->winId()); }

// The style every prepared window has: overlapped without WS_SYSMENU, whose
// removal brings back the Windows 11 Snap flyout on the custom maximize
// button; a separately owned menu keeps the system commands.
constexpr DWORD framedStyle = DWORD(WS_OVERLAPPEDWINDOW) & ~DWORD(WS_SYSMENU);

void verifyNativeStyle(QWindow* window)
{
    const auto handle = nativeHandle(window);
    QVERIFY(IsWindow(handle));
    for (const auto flag : {Qt::WindowMinimizeButtonHint, Qt::WindowMaximizeButtonHint,
                            Qt::WindowSystemMenuHint, Qt::WindowCloseButtonHint})
        QVERIFY(window->flags().testFlag(flag));
    // Qt keeps its framed-window bookkeeping, so geometry() is the client
    // that WM_NCCALCSIZE leaves inside Windows' sizing border.
    QVERIFY(!window->flags().testFlag(Qt::FramelessWindowHint));
    const auto style = DWORD(GetWindowLongPtrW(handle, GWL_STYLE));
    QCOMPARE(style & DWORD(WS_OVERLAPPEDWINDOW), framedStyle);
    QCOMPARE(style & DWORD(WS_POPUP), DWORD(0));
    QCOMPARE(DWORD(GetWindowLongPtrW(handle, GWL_EXSTYLE)) & DWORD(WS_EX_LAYERED), DWORD(0));
    QCOMPARE(window->opacity(), qreal(1.0));
    // This attribute is documented for Set, not Get; its getter returns
    // E_INVALIDARG. Verify the actual write's HRESULT and argument instead.
    const auto transitions = nativeTransitionConfiguration(window);
    QVERIFY(transitions.attempted);
    QCOMPARE(transitions.result, qint32(S_OK));
    QVERIFY(!transitions.forcedDisabled);
    BOOL nonClientEnabled = FALSE;
    QCOMPARE(DwmGetWindowAttribute(handle, DWMWA_NCRENDERING_ENABLED, &nonClientEnabled, sizeof(nonClientEnabled)), S_OK);
    QVERIFY(nonClientEnabled);
}

void verifyMaximizedWorkArea(QWindow* window)
{
    const auto handle = nativeHandle(window);
    RECT outer{}, client{};
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    QVERIFY(GetWindowRect(handle, &outer));
    QVERIFY(GetClientRect(handle, &client));
    POINT origin{};
    QVERIFY(ClientToScreen(handle, &origin));
    // A standard overlapped HWND keeps invisible resize borders beyond the
    // work area; the visible frame and the whole client match the work area.
    RECT visible{};
    QCOMPARE(DwmGetWindowAttribute(handle, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)), S_OK);
    QCOMPARE(visible.left, monitor.rcWork.left); QCOMPARE(visible.top, monitor.rcWork.top);
    QCOMPARE(visible.right, monitor.rcWork.right); QCOMPARE(visible.bottom, monitor.rcWork.bottom);
    QVERIFY(outer.left <= visible.left && outer.top <= visible.top);
    QVERIFY(outer.right >= visible.right && outer.bottom >= visible.bottom);
    QCOMPARE(origin.x, monitor.rcWork.left); QCOMPARE(origin.y, monitor.rcWork.top);
    QCOMPARE(client.right - client.left, monitor.rcWork.right - monitor.rcWork.left);
    QCOMPARE(client.bottom - client.top, monitor.rcWork.bottom - monitor.rcWork.top);
}

// A workbench, or a floating window over one, with a tab; shown at a fixed
// size unless a case shows it itself.
struct Fixture {
    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId id;
    TabId tab;
    QPointer<QQuickWindow> view;

    explicit Fixture(bool floating)
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const WindowOptions options{QStringLiteral("Native frame"), QSize(740, 520)};
        const auto owner = manager.createWindow(WindowKind::Workbench, options);
        id = floating ? manager.createWindow(WindowKind::Floating, options, owner) : owner;
        tab = manager.addTab(id, {QStringLiteral("Content")});
    }
    void show()
    {
        QTRY_VERIFY(workspace.window(id));
        view = workspace.window(id);
        QVERIFY(QTest::qWaitForWindowExposed(view));
    }
    QQuickItem* content() const { return workspace.content(manager.model().tab(tab)->activePane); }
    bool maximized() const { return view->windowStates() & Qt::WindowMaximized; }
    bool minimized() const { return view->windowStates() & Qt::WindowMinimized; }
};

// Records the frame of every window of this process as Windows shows it.
class FirstShowProbe final : public QAbstractNativeEventFilter {
public:
    struct Sample { HWND handle; HRESULT result; bool enabled; DWORD style; };
    FirstShowProbe() { qApp->installNativeEventFilter(this); }
    ~FirstShowProbe() override { qApp->removeNativeEventFilter(this); }
    QVector<Sample> samples;
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
    {
        const auto* event = static_cast<const MSG*>(message);
        if (!event) return false;
        const bool showing = event->message == WM_SHOWWINDOW && event->wParam;
        const bool positioning = event->message == WM_WINDOWPOSCHANGING && event->lParam
            && (reinterpret_cast<const WINDOWPOS*>(event->lParam)->flags & SWP_SHOWWINDOW);
        if (showing || positioning) {
            BOOL enabled = FALSE;
            const HRESULT result = DwmGetWindowAttribute(event->hwnd, DWMWA_NCRENDERING_ENABLED, &enabled, sizeof(enabled));
            samples.append({event->hwnd, result, enabled != FALSE, DWORD(GetWindowLongPtrW(event->hwnd, GWL_STYLE))});
        }
        return false;
    }
};

bool readScreenPixels(QWindow* window, const QVector<QPoint>& positions, QVector<COLORREF>& pixels)
{
    const auto dc = GetDC(nullptr);
    if (!dc) return false;
    const auto release = qScopeGuard([dc] { ReleaseDC(nullptr, dc); });
    const auto handle = nativeHandle(window);
    const qreal ratio = window->devicePixelRatio();
    pixels.clear();
    for (const auto logical : positions) {
        POINT native{qRound(logical.x() * ratio), qRound(logical.y() * ratio)};
        if (!ClientToScreen(handle, &native) || GetAncestor(WindowFromPoint(native), GA_ROOT) != handle) return false;
        const auto color = GetPixel(dc, native.x, native.y);
        if (color == CLR_INVALID) return false;
        pixels.append(color);
    }
    return true;
}

} // namespace

class NativeFrameTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void removingSysMenuMakesTheNativeMenuUnavailable_data();
    void removingSysMenuMakesTheNativeMenuUnavailable();
    void frameIsPreparedBeforeTheFirstShow_data() { windowKinds(); }
    void frameIsPreparedBeforeTheFirstShow();
    void repeatedPreparationKeepsTheNativeFrame_data() { windowKinds(); }
    void repeatedPreparationKeepsTheNativeFrame();
    void customSystemMenuPreservesStandardCommandsAndStates_data();
    void customSystemMenuPreservesStandardCommandsAndStates();
    void customSystemMenuHonorsFixedResizeAxes_data();
    void customSystemMenuHonorsFixedResizeAxes();
    void nativeSystemCommandsKeepWindowTransitionsAndCloseGuard_data() { windowKinds(); }
    void nativeSystemCommandsKeepWindowTransitionsAndCloseGuard();
    void nativeCaptionDoesNotConsumeClientSpace_data() { windowKinds(); }
    void nativeCaptionDoesNotConsumeClientSpace();
    void qtFlagChangesKeepTheNativeFrameAndMenu_data() { windowKinds(); }
    void qtFlagChangesKeepTheNativeFrameAndMenu();
    void qtStateChangesKeepNativeStylesAndRestoreGeometry_data() { windowKinds(); }
    void qtStateChangesKeepNativeStylesAndRestoreGeometry();
    void restoredMaximizedWindowFillsTheWorkAreaAndKeepsItsNormalPlace_data() { windowKinds(); }
    void restoredMaximizedWindowFillsTheWorkAreaAndKeepsItsNormalPlace();
    void expandedModesFillNativeClientWithoutFrameOrRoundCorners_data();
    void expandedModesFillNativeClientWithoutFrameOrRoundCorners();
    void detachedWindowKeepsItsFrameAndContentWhileMoving();
    void publicSizeLimitsRemainEffective_data() { windowKinds(); }
    void publicSizeLimitsRemainEffective();
    void nativeCorrectionPreservesOtherPlacementRequests_data();
    void nativeCorrectionPreservesOtherPlacementRequests();
    void nativePaintMessagesCannotReplaceTheCustomClient_data() { windowKinds(); }
    void nativePaintMessagesCannotReplaceTheCustomClient();
};

void NativeFrameTest::removingSysMenuMakesTheNativeMenuUnavailable_data()
{
    QTest::addColumn<bool>("absentAtCreation");
    QTest::addColumn<bool>("cachedBeforeRemoval");
    QTest::newRow("removed-after-creation") << false << true;
    QTest::newRow("removed-before-first-menu-read") << false << false;
    QTest::newRow("absent-at-creation") << true << false;
}

// This fixture calls only Win32. A system-menu copy obtained before removing
// the style survives; a window without that copy cannot rely on the API to
// supply a menu after removal. Hence the frame's separately owned menu.
void NativeFrameTest::removingSysMenuMakesTheNativeMenuUnavailable()
{
    QFETCH(bool, absentAtCreation);
    QFETCH(bool, cachedBeforeRemoval);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{}; type.lpfnWndProc = DefWindowProcW; type.hInstance = instance;
    type.lpszClassName = L"MuxoraIndependentSystemMenuFixture";
    QVERIFY(RegisterClassW(&type));
    const auto unregister = qScopeGuard([instance] { UnregisterClassW(L"MuxoraIndependentSystemMenuFixture", instance); });
    const DWORD normalStyle = DWORD(WS_OVERLAPPEDWINDOW);
    const auto handle = CreateWindowExW(0, type.lpszClassName, L"Independent menu",
                                      absentAtCreation ? framedStyle : normalStyle,
                                      100, 100, 600, 400, nullptr, nullptr, instance, nullptr);
    QVERIFY(handle);
    const auto destroy = qScopeGuard([handle] { DestroyWindow(handle); });
    HMENU originalMenu = nullptr;
    if (!absentAtCreation) {
        if (cachedBeforeRemoval) {
            originalMenu = GetSystemMenu(handle, FALSE); QVERIFY(originalMenu);
            QCOMPARE(GetMenuItemCount(originalMenu), 7);
            for (const auto command : {SC_RESTORE, SC_MOVE, SC_SIZE, SC_MINIMIZE, SC_MAXIMIZE, SC_CLOSE})
                QVERIFY(GetMenuState(originalMenu, UINT(command), MF_BYCOMMAND) != UINT(-1));
        }
        SetWindowLongPtrW(handle, GWL_STYLE, framedStyle);
        QVERIFY(SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
    }
    QCOMPARE(DWORD(GetWindowLongPtrW(handle, GWL_STYLE)) & normalStyle, framedStyle);
    const auto removedMenu = GetSystemMenu(handle, FALSE);
    if (cachedBeforeRemoval) {
        QCOMPARE(removedMenu, originalMenu); QVERIFY(IsMenu(removedMenu));
        QCOMPARE(GetMenuItemCount(removedMenu), 7);
        for (const auto command : {SC_RESTORE, SC_MOVE, SC_SIZE, SC_MINIMIZE, SC_MAXIMIZE, SC_CLOSE})
            QVERIFY(GetMenuState(removedMenu, UINT(command), MF_BYCOMMAND) != UINT(-1));
    } else QVERIFY(!removedMenu);
    SetWindowLongPtrW(handle, GWL_STYLE, normalStyle);
    QVERIFY(SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
    const auto restoredMenu = GetSystemMenu(handle, FALSE); QVERIFY(restoredMenu);
    QCOMPARE(GetMenuItemCount(restoredMenu), 7);
    if (cachedBeforeRemoval) QCOMPARE(restoredMenu, originalMenu);
}

// Every time Windows shows the new window, from the first time on, it
// already has the prepared frame: DWM then owns the opening transition.
void NativeFrameTest::frameIsPreparedBeforeTheFirstShow()
{
    QFETCH(bool, floating);
    FirstShowProbe probe;
    Fixture f(floating);
    f.show();
    const auto handle = nativeHandle(f.view);
    QVector<FirstShowProbe::Sample> shown;
    for (const auto& sample : probe.samples) if (sample.handle == handle) shown.append(sample);
    QVERIFY(!shown.isEmpty());
    for (const auto& sample : shown) {
        QCOMPARE(sample.result, S_OK); QVERIFY(sample.enabled);
        QCOMPARE(sample.style & DWORD(WS_OVERLAPPEDWINDOW), framedStyle);
    }
    verifyNativeStyle(f.view);
}

// Preparing again changes nothing: the same handle, place and attributes,
// no new client calculation and no change to the system's animation
// settings. A composition change writes the attributes again.
void NativeFrameTest::repeatedPreparationKeepsTheNativeFrame()
{
    QFETCH(bool, floating);
    ANIMATIONINFO originalAnimation{sizeof(ANIMATIONINFO), 0};
    BOOL originalClientAnimations = FALSE;
    QVERIFY(SystemParametersInfoW(SPI_GETANIMATION, sizeof(originalAnimation), &originalAnimation, 0));
    QVERIFY(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &originalClientAnimations, 0));
    Fixture f(floating);
    f.show();
    const auto handle = nativeHandle(f.view);
    const auto geometry = f.view->geometry();
    const auto before = nativeFrameConfiguration(f.view);
    QVERIFY(before.attempted); QVERIFY(!before.compact);
    const auto recalculations = nativePaintGuardActivity(f.view).clientRecalculations;
    for (int index = 0; index < 4; ++index) {
        applyNativeFrame(f.view);
        QCOMPARE(nativeFrameConfiguration(f.view).revision, before.revision);
        QCOMPARE(nativePaintGuardActivity(f.view).clientRecalculations, recalculations);
        QCOMPARE(nativeHandle(f.view), handle);
        QCOMPARE(f.view->geometry(), geometry);
        verifyNativeStyle(f.view);
    }
    ANIMATIONINFO animation{sizeof(ANIMATIONINFO), 0};
    BOOL clientAnimations = FALSE;
    QVERIFY(SystemParametersInfoW(SPI_GETANIMATION, sizeof(animation), &animation, 0));
    QVERIFY(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &clientAnimations, 0));
    QCOMPARE(animation.iMinAnimate, originalAnimation.iMinAnimate);
    QCOMPARE(clientAnimations, originalClientAnimations);
    SendMessageW(handle, WM_DWMCOMPOSITIONCHANGED, 0, 0);
    const auto refreshed = nativeFrameConfiguration(f.view);
    QVERIFY(refreshed.revision > before.revision); QVERIFY(!refreshed.compact);
    QCOMPARE(refreshed.nonClientResult, qint32(S_OK)); QCOMPARE(refreshed.marginsResult, qint32(S_OK));
    verifyNativeStyle(f.view); QCOMPARE(nativeHandle(f.view), handle);
}

void NativeFrameTest::customSystemMenuPreservesStandardCommandsAndStates_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<int>("state");
    for (const bool floating : {false, true}) for (const int state : {0, 1, 2})
        QTest::newRow(qPrintable(QString("%1-%2").arg(floating ? "floating" : "workbench")
            .arg(state == 0 ? "restored" : state == 1 ? "maximized" : "minimized"))) << floating << state;
}

// The window's own system menu has the standard commands in their order,
// enabled as the window's state allows. Reading it changes nothing.
void NativeFrameTest::customSystemMenuPreservesStandardCommandsAndStates()
{
    QFETCH(bool, floating); QFETCH(int, state);
    Fixture f(floating);
    f.show();
    if (state == 1) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    if (state == 2) { f.view->showMinimized(); QTRY_VERIFY(f.minimized()); }
    const auto handle = nativeHandle(f.view);
    const auto geometry = f.view->geometry();
    verifyNativeStyle(f.view);
    QVERIFY(!GetSystemMenu(handle, FALSE));
    const auto menu = reinterpret_cast<HMENU>(nativeSystemMenuHandle(f.view.data()));
    QVERIFY(menu && IsMenu(menu));
    QCOMPARE(GetMenuItemCount(menu), 7);
    const UINT expectedCommands[]{SC_RESTORE, SC_MOVE, SC_SIZE, SC_MINIMIZE, SC_MAXIMIZE, SC_CLOSE};
    size_t nextCommand = 0;
    for (int position = 0; position < GetMenuItemCount(menu); ++position) {
        MENUITEMINFOW item{}; item.cbSize = sizeof(item); item.fMask = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU;
        QVERIFY(GetMenuItemInfoW(menu, UINT(position), TRUE, &item));
        QVERIFY(!item.hSubMenu);
        if (position == 5) { QCOMPARE(item.fType, UINT(MFT_SEPARATOR)); continue; }
        QCOMPARE(item.fType, UINT(MFT_STRING));
        QVERIFY(nextCommand < std::size(expectedCommands));
        QCOMPARE(item.wID, expectedCommands[nextCommand++]);
        wchar_t label[128]{};
        QVERIFY(GetMenuStringW(menu, item.wID, label, int(std::size(label)), MF_BYCOMMAND) > 0);
    }
    QCOMPARE(nextCommand, std::size(expectedCommands));
    const auto enabled = [menu](UINT command) {
        return !(GetMenuState(menu, command, MF_BYCOMMAND) & (MF_DISABLED | MF_GRAYED));
    };
    QCOMPARE(enabled(SC_RESTORE), state != 0);
    QCOMPARE(enabled(SC_MOVE), state == 0);
    QCOMPARE(enabled(SC_SIZE), state == 0);
    QCOMPARE(enabled(SC_MINIMIZE), state != 2);
    QCOMPARE(enabled(SC_MAXIMIZE), state != 1);
    QVERIFY(enabled(SC_CLOSE));
    QCOMPARE(nativeHandle(f.view), handle);
    QCOMPARE(f.view->geometry(), geometry);
    QCOMPARE(f.maximized(), state == 1); QCOMPARE(f.minimized(), state == 2);
    QCOMPARE(DWORD(GetWindowLongPtrW(handle, GWL_STYLE)) & DWORD(WS_SYSMENU), DWORD(0));
}

void NativeFrameTest::customSystemMenuHonorsFixedResizeAxes_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<int>("fixedAxes");
    for (const bool floating : {false, true}) for (const int axes : {1, 2, 3})
        QTest::newRow(qPrintable(QString("%1-fixed-%2").arg(floating ? "floating" : "workbench")
            .arg(axes == 1 ? "width" : axes == 2 ? "height" : "both"))) << floating << axes;
}

// Size is offered while one axis can still change; moving always is.
void NativeFrameTest::customSystemMenuHonorsFixedResizeAxes()
{
    QFETCH(bool, floating); QFETCH(int, fixedAxes);
    Fixture f(floating);
    f.show();
    if (fixedAxes & 1) { f.view->setMinimumWidth(f.view->width()); f.view->setMaximumWidth(f.view->width()); }
    if (fixedAxes & 2) { f.view->setMinimumHeight(f.view->height()); f.view->setMaximumHeight(f.view->height()); }
    const auto menu = reinterpret_cast<HMENU>(nativeSystemMenuHandle(f.view.data())); QVERIFY(menu && IsMenu(menu));
    const auto sizeState = GetMenuState(menu, SC_SIZE, MF_BYCOMMAND);
    QVERIFY(sizeState != UINT(-1));
    QCOMPARE(bool(sizeState & (MF_DISABLED | MF_GRAYED)), fixedAxes == 3);
    const auto moveState = GetMenuState(menu, SC_MOVE, MF_BYCOMMAND);
    QVERIFY(moveState != UINT(-1)); QVERIFY(!(moveState & (MF_DISABLED | MF_GRAYED)));
    QCOMPARE(DWORD(GetWindowLongPtrW(nativeHandle(f.view), GWL_STYLE)) & DWORD(WS_SYSMENU), DWORD(0));
}

// The system commands maximize, restore and minimize the same window with
// its frame; closing asks the close guard. The menu ends with the window.
void NativeFrameTest::nativeSystemCommandsKeepWindowTransitionsAndCloseGuard()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    const QPointer<QQuickItem> content = f.content(); QVERIFY(content);
    const auto handle = nativeHandle(f.view);
    const auto normalGeometry = f.view->geometry();
    const auto menu = reinterpret_cast<HMENU>(nativeSystemMenuHandle(f.view.data())); QVERIFY(menu && IsMenu(menu));
    SendMessageW(handle, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    QTRY_VERIFY(f.maximized()); QVERIFY(IsZoomed(handle));
    verifyNativeStyle(f.view); verifyMaximizedWorkArea(f.view);
    SendMessageW(handle, WM_SYSCOMMAND, SC_RESTORE, 0);
    QTRY_VERIFY(!f.maximized()); QTRY_COMPARE(f.view->geometry(), normalGeometry);
    SendMessageW(handle, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    QTRY_VERIFY(f.minimized()); QVERIFY(IsIconic(handle));
    SendMessageW(handle, WM_SYSCOMMAND, SC_RESTORE, 0);
    QTRY_VERIFY(!f.minimized()); QTRY_COMPARE(f.view->geometry(), normalGeometry);
    QCOMPARE(nativeHandle(f.view), handle); verifyNativeStyle(f.view);
    QCOMPARE(f.content(), content.data());
    QVector<TabId> requested;
    f.manager.setCloseGuard([&requested](const QVector<TabId>& tabs) { requested = tabs; return false; });
    SendMessageW(handle, WM_SYSCOMMAND, SC_CLOSE, 0);
    // WM_CLOSE enters Qt's queue; the native call returns before the guard runs.
    QTRY_COMPARE(requested, QVector<TabId>{f.tab});
    QVERIFY(f.manager.model().window(f.id)); QVERIFY(f.manager.model().tab(f.tab)); QVERIFY(f.view->isVisible());
    QVERIFY(IsWindow(handle)); QVERIFY(IsMenu(menu));
    f.manager.setCloseGuard([](const QVector<TabId>&) { return true; });
    SendMessageW(handle, WM_SYSCOMMAND, SC_CLOSE, 0);
    QTRY_VERIFY(!f.manager.model().window(f.id)); QVERIFY(!f.manager.model().tab(f.tab));
    QTRY_VERIFY(!f.view);
    QVERIFY(!IsWindow(handle)); QVERIFY(!IsMenu(menu));
}

// No caption above the client: Windows' sizing border stays outside the
// left, right and bottom, as in every Win32 window, and Qt's geometry is
// that client, so placement and size apply to it.
void NativeFrameTest::nativeCaptionDoesNotConsumeClientSpace()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    const auto handle = nativeHandle(f.view);
    RECT outer{}, client{};
    QVERIFY(GetWindowRect(handle, &outer));
    QVERIFY(GetClientRect(handle, &client));
    POINT origin{};
    QVERIFY(ClientToScreen(handle, &origin));
    const UINT dpi = GetDpiForWindow(handle); QVERIFY(dpi != 0);
    const int border = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    QCOMPARE(origin.x, outer.left + border);
    QCOMPARE(origin.y, outer.top);
    QCOMPARE(client.right - client.left, outer.right - outer.left - 2 * border);
    QCOMPARE(client.bottom - client.top, outer.bottom - outer.top - border);
    const qreal ratio = f.view->devicePixelRatio();
    QCOMPARE(f.view->geometry().size(), QSize(qRound(client.right / ratio), qRound(client.bottom / ratio)));
    verifyNativeStyle(f.view);
}

// Changing a Qt flag may replace the native window; the replacement gets
// the frame and a system menu of its own.
void NativeFrameTest::qtFlagChangesKeepTheNativeFrameAndMenu()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    for (const bool onTop : {true, false}) {
        f.view->setFlag(Qt::WindowStaysOnTopHint, onTop);
        QVERIFY(f.view->isVisible());
        verifyNativeStyle(f.view);
        const auto handle = nativeHandle(f.view);
        QVERIFY(!GetSystemMenu(handle, FALSE));
        const auto menu = reinterpret_cast<HMENU>(nativeSystemMenuHandle(f.view.data()));
        QVERIFY(menu && IsMenu(menu));
        QCOMPARE(GetMenuItemCount(menu), 7);
    }
}

// Minimizing, maximizing and restoring keep the native styles; the window
// comes back to its normal geometry and, maximized, fills the work area.
void NativeFrameTest::qtStateChangesKeepNativeStylesAndRestoreGeometry()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    f.view->setPosition(160, 160);
    QTRY_COMPARE(f.view->position(), QPoint(160, 160));
    const auto normal = f.view->geometry();
    const auto handle = nativeHandle(f.view);
    f.view->showMinimized(); QTRY_VERIFY(f.minimized());
    QVERIFY(IsIconic(handle)); verifyNativeStyle(f.view);
    f.view->showNormal(); QTRY_VERIFY(!f.minimized());
    QVERIFY(!IsIconic(handle)); QTRY_COMPARE(f.view->geometry(), normal);
    f.view->showMaximized(); QTRY_VERIFY(f.maximized());
    QVERIFY(IsZoomed(handle));
    verifyMaximizedWorkArea(f.view); verifyNativeStyle(f.view);
    f.view->showNormal(); QTRY_VERIFY(!f.maximized());
    QVERIFY(!IsZoomed(handle)); QTRY_COMPARE(f.view->geometry(), normal);
    verifyNativeStyle(f.view);
    QVERIFY(f.manager.requestCloseWindow(f.id));
    QVERIFY(!f.manager.model().window(f.id));
    QTRY_VERIFY(!f.view);
    QVERIFY(!IsWindowVisible(handle));
}

// A window restored maximized is maximized at its first show: it fills the
// work area with the frame and comes back to its saved normal place.
void NativeFrameTest::restoredMaximizedWindowFillsTheWorkAreaAndKeepsItsNormalPlace()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    const auto available = f.view->screen()->availableGeometry();
    const QRect normal(available.topLeft() + QPoint(60, 50),
                       QSize(qMin(900, available.width() - 120), qMin(650, available.height() - 100)));
    f.view->setGeometry(normal);
    QTRY_COMPARE(f.view->geometry(), normal);
    auto snapshot = f.manager.saveLayout();
    auto windows = snapshot.value("windows").toArray();
    for (qsizetype index = 0; index < windows.size(); ++index) {
        auto record = windows.at(index).toObject();
        if (WindowId(record.value("id").toString()) != f.id) continue;
        record.insert("maximized", true); windows[index] = record;
    }
    snapshot.insert("windows", windows);
    f.view->hide();
    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(manager.restoreLayout(snapshot));
    QTRY_VERIFY(workspace.window(f.id));
    QPointer<QQuickWindow> window = workspace.window(f.id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_VERIFY(window->windowStates().testFlag(Qt::WindowMaximized));
    verifyMaximizedWorkArea(window); verifyNativeStyle(window);
    QVERIFY(nativeFrameConfiguration(window).expanded);
    window->showNormal();
    QTRY_COMPARE(window->geometry(), normal);
    QVERIFY(!nativeFrameConfiguration(window).expanded);
}

void NativeFrameTest::expandedModesFillNativeClientWithoutFrameOrRoundCorners_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<int>("mode");
    for (const bool floating : {false, true})
        for (const auto mode : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen})
            QTest::newRow(qPrintable(QStringLiteral("%1-mode-%2").arg(floating ? "floating" : "workbench").arg(int(mode))))
                << floating << int(mode);
}

// Maximized or in a full-screen view the window has square corners and no
// border color, and full screen covers the monitor; back to normal it has
// round corners and the default border again, with the same content.
void NativeFrameTest::expandedModesFillNativeClientWithoutFrameOrRoundCorners()
{
    QFETCH(bool, floating); QFETCH(int, mode);
    Fixture f(floating);
    f.show();
    const QPointer<QQuickItem> content = f.content(); QVERIFY(content);
    const auto handle = nativeHandle(f.view);
    const auto normal = f.view->geometry();
    const auto verifyExpandedFrame = [&] {
        const auto configuration = nativeFrameConfiguration(f.view);
        QVERIFY(configuration.attempted); QVERIFY(configuration.expanded);
        QCOMPARE(configuration.cornerPreference, quint32(1));
        QCOMPARE(configuration.borderColor, quint32(0xfffffffe));
        // Microsoft documents these attributes for Set, not Get: check the
        // writes against the documented Windows build requirement.
        const bool supported = QOperatingSystemVersion::current().microVersion() >= 22000;
        QCOMPARE(configuration.cornerResult, qint32(supported ? S_OK : E_INVALIDARG));
        QCOMPARE(configuration.borderResult, qint32(supported ? S_OK : E_INVALIDARG));
    };
    f.view->showMaximized(); QTRY_VERIFY(f.maximized());
    verifyExpandedFrame(); verifyMaximizedWorkArea(f.view);
    f.view->showNormal(); QTRY_COMPARE(f.view->geometry(), normal);
    QVERIFY(f.manager.setViewMode(f.id, ViewMode(mode)));
    QTRY_VERIFY(f.view->windowStates().testFlag(Qt::WindowFullScreen));
    QVERIFY(!IsZoomed(handle));
    verifyExpandedFrame(); QVERIFY(nativeFrameConfiguration(f.view).fullscreen);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    RECT native{}, client{}; QVERIFY(GetWindowRect(handle, &native)); QVERIFY(GetClientRect(handle, &client));
    QCOMPARE(native.left, monitor.rcMonitor.left); QCOMPARE(native.top, monitor.rcMonitor.top);
    QCOMPARE(native.right, monitor.rcMonitor.right); QCOMPARE(native.bottom, monitor.rcMonitor.bottom);
    QCOMPARE(client.right - client.left, monitor.rcMonitor.right - monitor.rcMonitor.left);
    QCOMPARE(client.bottom - client.top, monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    QCOMPARE(nativeHandle(f.view), handle); QCOMPARE(f.content(), content.data());
    QVERIFY(f.manager.setViewMode(f.id, ViewMode::Normal)); QTRY_COMPARE(f.view->geometry(), normal);
    const auto restored = nativeFrameConfiguration(f.view);
    QVERIFY(!restored.expanded); QVERIFY(!restored.fullscreen);
    QCOMPARE(restored.cornerPreference, quint32(2));
    QCOMPARE(restored.borderColor, quint32(0xffffffff));
    QCOMPARE(f.content(), content.data()); QVERIFY(f.manager.model().validate().ok);
}

// A tab detached into its own window gets the frame and keeps its handle
// and content while the window moves.
void NativeFrameTest::detachedWindowKeepsItsFrameAndContentWhileMoving()
{
    Fixture f(false);
    f.show();
    const QPointer<QQuickItem> content = f.content(); QVERIFY(content);
    const auto floating = f.manager.detachTab(f.tab);
    QVERIFY(!floating.isNull());
    QTRY_VERIFY(f.workspace.window(floating));
    QPointer<QQuickWindow> window = f.workspace.window(floating);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto handle = nativeHandle(window);
    for (int index = 0; index < 4; ++index) {
        window->setPosition(160 + 20 * index, 160 + 10 * index);
        QCoreApplication::processEvents();
        QCOMPARE(nativeHandle(window), handle);
        QCOMPARE(f.content(), content.data());
        verifyNativeStyle(window);
    }
}

// The window's own minimum and maximum size hold for the user's sizing, for
// maximizing by Qt and by the system menu, and after restoring.
void NativeFrameTest::publicSizeLimitsRemainEffective()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    f.view->setMinimumSize(QSize(650, 480)); f.view->setMaximumSize(QSize(900, 680));
    QTRY_VERIFY(f.view->width() >= 650 && f.view->height() >= 480);
    const auto handle = nativeHandle(f.view);
    const qreal ratio = f.view->devicePixelRatio();
    // Tracking sizes are outer sizes; the client limits hold inside the
    // invisible sizing border.
    RECT outer{}, inner{}; QVERIFY(GetWindowRect(handle, &outer)); QVERIFY(GetClientRect(handle, &inner));
    const LONG frameX = (outer.right - outer.left) - inner.right, frameY = (outer.bottom - outer.top) - inner.bottom;
    QVERIFY(frameX > 0); QVERIFY(frameY > 0);
    MINMAXINFO hints{};
    const auto verifyTracking = [&] {
        hints = {};
        SendMessageW(handle, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&hints));
        QCOMPARE(hints.ptMinTrackSize.x, LONG(std::ceil(650 * ratio)) + frameX);
        QCOMPARE(hints.ptMinTrackSize.y, LONG(std::ceil(480 * ratio)) + frameY);
        QCOMPARE(hints.ptMaxTrackSize.x, LONG(std::floor(900 * ratio)) + frameX);
        QCOMPARE(hints.ptMaxTrackSize.y, LONG(std::floor(680 * ratio)) + frameY);
    };
    verifyTracking();
    if (QTest::currentTestFailed()) return;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    // Maximizing is bounded by the work area as well as the size limit.
    const LONG maximumWidth = std::min(LONG(std::floor(900 * ratio)), monitor.rcWork.right - monitor.rcWork.left);
    const LONG maximumHeight = std::min(LONG(std::floor(680 * ratio)), monitor.rcWork.bottom - monitor.rcWork.top);
    const UINT dpi = GetDpiForWindow(handle); QVERIFY(dpi != 0);
    RECT maximumOuter{0, 0, maximumWidth, maximumHeight};
    // Without WS_DLGFRAME the style has no caption, so the insets describe
    // only the maximized resize frame.
    QVERIFY(AdjustWindowRectExForDpi(&maximumOuter, WS_THICKFRAME | WS_BORDER, FALSE, 0, dpi));
    QCOMPARE(hints.ptMaxSize.x, maximumOuter.right - maximumOuter.left);
    QCOMPARE(hints.ptMaxSize.y, maximumOuter.bottom - maximumOuter.top);
    const auto normal = f.view->geometry();
    const auto verifyMaximizedClient = [&] {
        RECT client{}; QVERIFY(GetClientRect(handle, &client));
        QCOMPARE(client.right - client.left, maximumWidth);
        QCOMPARE(client.bottom - client.top, maximumHeight);
    };
    f.view->showMaximized(); QTRY_VERIFY(f.maximized());
    verifyMaximizedClient();
    f.view->showNormal(); QTRY_COMPARE(f.view->geometry(), normal);
    verifyTracking();
    SendMessageW(handle, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    QTRY_VERIFY(f.maximized()); QVERIFY(IsZoomed(handle));
    verifyMaximizedClient();
    QCOMPARE(nativeHandle(f.view), handle);
    SendMessageW(handle, WM_SYSCOMMAND, SC_RESTORE, 0);
    QTRY_VERIFY(!f.maximized()); QVERIFY(!IsZoomed(handle));
    QTRY_COMPARE(f.view->geometry(), normal);
    verifyTracking();
    QCOMPARE(nativeHandle(f.view), handle);
}

void NativeFrameTest::nativeCorrectionPreservesOtherPlacementRequests_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("maximized");
    for (const bool floating : {false, true})
        for (const bool maximized : {false, true})
            QTest::newRow(qPrintable(QString("%1-%2").arg(floating ? "floating" : "workbench")
                .arg(maximized ? "maximized" : "normal"))) << floating << maximized;
}

// The frame leaves placement requests for another screen, another size or
// without a move or size untouched. Direct dispatches check the message
// fields; they do not move the window.
void NativeFrameTest::nativeCorrectionPreservesOtherPlacementRequests()
{
    QFETCH(bool, floating); QFETCH(bool, maximized);
    Fixture f(floating);
    f.show();
    f.view->setMinimumSize(QSize(650, 480)); f.view->setMaximumSize(QSize(900, 680));
    const auto handle = nativeHandle(f.view);
    if (maximized) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    QCOMPARE(bool(IsZoomed(handle)), maximized);
    const auto geometry = f.view->geometry();
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    WINDOWPOS workRequest{};
    workRequest.hwnd = handle; workRequest.hwndInsertAfter = HWND_BOTTOM;
    workRequest.x = int(monitor.rcMonitor.left); workRequest.y = int(monitor.rcMonitor.top);
    workRequest.cx = int(monitor.rcWork.right - monitor.rcWork.left);
    workRequest.cy = int(monitor.rcWork.bottom - monitor.rcWork.top);
    workRequest.flags = SWP_NOZORDER | SWP_NOACTIVATE;
    QVector<WINDOWPOS> requests;
    auto rightScreen = workRequest; rightScreen.x += int(monitor.rcMonitor.right - monitor.rcMonitor.left); requests.push_back(rightScreen);
    auto lowerScreen = workRequest; lowerScreen.y += int(monitor.rcMonitor.bottom - monitor.rcMonitor.top); requests.push_back(lowerScreen);
    auto otherWidth = workRequest; --otherWidth.cx; requests.push_back(otherWidth);
    auto otherHeight = workRequest; --otherHeight.cy; requests.push_back(otherHeight);
    auto noMove = workRequest; noMove.flags |= SWP_NOMOVE; requests.push_back(noMove);
    auto noSize = workRequest; noSize.flags |= SWP_NOSIZE; requests.push_back(noSize);
    auto neither = workRequest; neither.flags |= SWP_NOMOVE | SWP_NOSIZE; requests.push_back(neither);
    if (!maximized) requests.push_back(workRequest);
    for (auto position : requests) {
        const auto expected = position;
        MSG message{}; message.hwnd = handle; message.message = WM_WINDOWPOSCHANGING;
        message.lParam = reinterpret_cast<LPARAM>(&position);
        qintptr result = 123;
        QVERIFY(!handleNativeFrame(f.view.data(), &message, &result));
        QCOMPARE(result, qintptr(123));
        QCOMPARE(position.hwnd, expected.hwnd);
        QCOMPARE(position.hwndInsertAfter, expected.hwndInsertAfter);
        QCOMPARE(position.x, expected.x); QCOMPARE(position.y, expected.y);
        QCOMPARE(position.cx, expected.cx); QCOMPARE(position.cy, expected.cy);
        QCOMPARE(position.flags, expected.flags);
    }
    QCOMPARE(nativeHandle(f.view), handle);
    QCOMPARE(f.view->geometry(), geometry);
    QCOMPARE(bool(IsZoomed(handle)), maximized);
}

// Activation and themed caption messages cannot paint Windows' stock caption
// or buttons over the custom client: the screen keeps the window's own
// pixels, including the upper-right corner where the stock buttons would be.
void NativeFrameTest::nativePaintMessagesCannotReplaceTheCustomClient()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    QTRY_VERIFY(f.workspace.window(f.id));
    f.view = f.workspace.window(f.id);
    // Screen pixels must come from this window, never an unrelated
    // foreground application.
    f.view->setFlag(Qt::WindowStaysOnTopHint, true);
    const auto available = f.view->screen()->availableGeometry();
    f.view->setGeometry(QRect(available.topLeft() + QPoint(24, 24),
        QSize(qMin(740, available.width() - 48), qMin(520, available.height() - 48))));
    QVERIFY(QTest::qWaitForWindowExposed(f.view));
    QTRY_VERIFY(available.contains(f.view->geometry()));
    QCursor::setPos(available.bottomRight() - QPoint(16, 16));
    const auto handle = nativeHandle(f.view);
    const int width = f.view->width(), height = f.view->height();
    QVector<QPoint> samples;
    for (const int y : {6, 16, 26}) for (const int x : {width - 110, width - 70, width - 25}) samples.append(QPoint(x, y));
    for (const auto point : {QPoint(8, height / 2), QPoint(width / 2, height / 2), QPoint(width - 8, height - 8)}) samples.append(point);
    // Exposed does not mean DWM's opening transition has finished: wait for
    // three equal readings in a row.
    QVector<COLORREF> before, reading;
    int stable = 0;
    QTimer sampler;
    sampler.setInterval(50);
    QObject::connect(&sampler, &QTimer::timeout, &sampler, [&] {
        const bool read = readScreenPixels(f.view, samples, reading);
        stable = read && reading == before ? stable + 1 : 0;
        before = reading;
        if (stable == 3) sampler.stop();
    });
    sampler.start();
    QTRY_COMPARE(stable, 3);
    const auto guards = nativePaintGuardActivity(f.view);
    QCOMPARE(SendMessageW(handle, WM_NCPAINT, WPARAM(1), 0), LRESULT(0));
    // A normal window stays eligible for DWM's own frame.
    QCOMPARE(nativePaintGuardActivity(f.view).paintsSuppressed, guards.paintsSuppressed);
    QCOMPARE(SendMessageW(handle, WM_NCACTIVATE, FALSE, 0), LRESULT(TRUE));
    SendMessageW(handle, WM_NCACTIVATE, TRUE, 0);
    QCOMPARE(nativePaintGuardActivity(f.view).activationsSuppressed, guards.activationsSuppressed + 2);
    // The undocumented themed caption paints, 0x00AE and 0x00AF.
    QCOMPARE(SendMessageW(handle, 0x00ae, 0, 0), LRESULT(0));
    QCOMPARE(SendMessageW(handle, 0x00af, 0, 0), LRESULT(0));
    QCOMPARE(nativePaintGuardActivity(f.view).themedPaintsSuppressed, guards.themedPaintsSuppressed + 2);
    QCOMPARE(DwmFlush(), S_OK);
    QVector<COLORREF> after;
    QVERIFY(readScreenPixels(f.view, samples, after)); QCOMPARE(after, before);
    QCOMPARE(nativeHandle(f.view), handle); verifyNativeStyle(f.view);
    const auto configuration = nativeFrameConfiguration(f.view);
    QVERIFY(configuration.nonClientEnabled); QCOMPARE(configuration.nonClientResult, qint32(S_OK));
}

QTEST_MAIN(NativeFrameTest)
#include "native_frame_test.moc"
