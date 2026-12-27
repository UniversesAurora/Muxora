// SPDX-License-Identifier: MIT
// The buttons and the title of a window in the Quick presentation: where the
// buttons of each style are, their actions, the title's minimum, full name and
// double click, and on Windows the native hits of the caption, the
// resize rim and the screen edges of an expanded window.
#include "quick_toolbar_test_support.hpp"
#include "quick/caption_buttons.hpp"
#include "quick/window_chrome_item.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QTest>
#include "support/test_main.hpp"
#include <QtMath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

// Whether a button of either style looks as if the pointer is over it.
[[maybe_unused]] bool hovered(const QQuickItem* button)
{
    const auto* plain = qobject_cast<const quick::ButtonItem*>(button);
    return plain ? plain->hovered() : button->property("hovered").toBool();
}

// A shown workbench, or a floating window over one, with a tab.
struct Fixture {
    WindowManager manager;
    QuickWorkspace workspace{manager};
    WindowId id;
    TabId tab;
    QPointer<QQuickWindow> view;

    explicit Fixture(bool floating, const QString& title = {})
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        WindowOptions options;
        if (!title.isEmpty()) options.title = title;
        const auto root = manager.createWindow(WindowKind::Workbench, options);
        id = floating ? manager.createWindow(WindowKind::Floating, options, root) : root;
        tab = manager.addTab(id, {QStringLiteral("Content")});
    }
    // Waits for the window and its toolbars at the window's width.
    void show(QSize size = {1000, 600})
    {
        QTRY_VERIFY(workspace.window(id));
        view = workspace.window(id);
        view->resize(size);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        QTRY_COMPARE(qRound(toolbarsOf(view)->width()), view->width());
    }
    quick::WindowChromeItem* chrome() const { return view->contentItem()->findChild<quick::WindowChromeItem*>(); }
    quick::CaptionButtons* buttons() const { return view->contentItem()->findChild<quick::CaptionButtons*>(); }
    QQuickItem* button(const QString& role) const { return buttons()->findChild<QQuickItem*>(role); }
    void setStyle(WindowButtonStyle style)
    {
        auto behavior = manager.behavior(); behavior.windowButtonStyle = style; manager.setBehavior(behavior);
    }
    QString menuId() const
    {
        return manager.model().window(id)->kind == WindowKind::Floating ? QStringLiteral("floating-menu") : QStringLiteral("menu");
    }
    QJsonObject layout() const { return windowRecord(manager.saveLayout(), id).value("strips").toObject(); }
    QJsonObject settings(const QString& strip) const { return layout().value("strips").toObject().value(strip).toObject(); }
    bool maximized() const { return view->windowStates() & Qt::WindowMaximized; }
    void click(const QQuickItem* item) const
    {
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
    }
};

// A width in authored pixels, as the API takes it.
int authored(const QQuickItem* item) { return qRound(item->width() / uiPixelsF(1)); }

QRect sceneRect(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()).toRect(); }

#ifdef Q_OS_WIN
HWND nativeHandle(QWindow* window) { return reinterpret_cast<HWND>(window->winId()); }

// A point of an item in screen pixels, as Windows sends it with WM_NCHITTEST.
// Rounded up, since an edge may cross a pixel, which then starts outside.
LPARAM nativePoint(const QQuickItem* item, QPointF local)
{
    auto* window = item->window();
    const auto scene = item->mapToScene(local);
    const qreal ratio = window->devicePixelRatio();
    POINT point{qCeil(scene.x() * ratio), qCeil(scene.y() * ratio)};
    if (!ClientToScreen(nativeHandle(window), &point)) return 0;
    return MAKELPARAM(point.x, point.y);
}

LRESULT hitTest(QWindow* window, LPARAM point) { return SendMessageW(nativeHandle(window), WM_NCHITTEST, 0, point); }

QVector<QPair<LPARAM, LRESULT>> resizeHits(const RECT& bounds)
{
    const int midX = (bounds.left + bounds.right) / 2;
    const int midY = (bounds.top + bounds.bottom) / 2;
    return {{MAKELPARAM(bounds.left + 1, midY), HTLEFT},
            {MAKELPARAM(bounds.right - 2, midY), HTRIGHT},
            {MAKELPARAM(midX, bounds.top + 1), HTTOP},
            {MAKELPARAM(midX, bounds.bottom - 2), HTBOTTOM},
            {MAKELPARAM(bounds.left + 1, bounds.top + 1), HTTOPLEFT},
            {MAKELPARAM(bounds.right - 2, bounds.top + 1), HTTOPRIGHT},
            {MAKELPARAM(bounds.left + 1, bounds.bottom - 2), HTBOTTOMLEFT},
            {MAKELPARAM(bounds.right - 2, bounds.bottom - 2), HTBOTTOMRIGHT}};
}

// The client mouse messages of a left click, as Windows delivers them to the
// window procedure (no real input; Qt converts the physical position).
void sendClientClick(HWND handle, POINT client)
{
    const LPARAM position = MAKELPARAM(client.x, client.y);
    SendMessageW(handle, WM_MOUSEMOVE, 0, position);
    SendMessageW(handle, WM_LBUTTONDOWN, MK_LBUTTON, position);
    SendMessageW(handle, WM_LBUTTONUP, 0, position);
}

// Whether the window's client fills a screen rectangle, as Windows has placed it.
bool clientFills(HWND handle, const RECT& target)
{
    POINT origin{}; RECT client{};
    return ClientToScreen(handle, &origin) && GetClientRect(handle, &client)
        && origin.x == target.left && origin.y == target.top
        && client.right - client.left == target.right - target.left
        && client.bottom - client.top == target.bottom - target.top;
}

// Whether a screen pixel lies in an item, converted as Qt converts input.
bool containsScreenPixel(const QQuickItem* item, POINT pixel)
{
    if (!ScreenToClient(nativeHandle(item->window()), &pixel)) return false;
    const qreal ratio = item->window()->devicePixelRatio();
    return item->contains(item->mapFromScene(QPointF(pixel.x / ratio, pixel.y / ratio)));
}
#endif

} // namespace

class CaptionStripTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void captionButtonsStayAtTheirEndOfTheTopRow_data();
    void captionButtonsStayAtTheirEndOfTheTopRow();
    void captionButtonsAct_data();
    void captionButtonsAct();
    void theStyleChangesInAnOpenWindow();
    void titleKeepsItsMinimumFullNameAndDoubleClick();
#ifdef Q_OS_WIN
    void maximizeIsTheOnlyNativeCaptionHit_data();
    void maximizeIsTheOnlyNativeCaptionHit();
    void fullScreenHasNoNativeCaptionHit();
    void resizeRimFollowsTheWindowState();
    void maximizedControlsOwnTheTopEdge_data();
    void maximizedControlsOwnTheTopEdge();
    void expandedCloseReachesTheScreenCorner_data();
    void expandedCloseReachesTheScreenCorner();
#endif
};

void CaptionStripTest::captionButtonsStayAtTheirEndOfTheTopRow_data()
{
    QTest::addColumn<int>("style");
    QTest::newRow("windows") << int(WindowButtonStyle::Windows);
    QTest::newRow("macos") << int(WindowButtonStyle::MacOS);
}

// Whichever strips lie at the top, and with none there, all three buttons
// show at their end of the first row and no strip lies on them, also in the
// narrowest window.
void CaptionStripTest::captionButtonsStayAtTheirEndOfTheTopRow()
{
    QFETCH(int, style);
    Fixture f(false);
    f.setStyle(WindowButtonStyle(style));
    f.show();
    const bool left = WindowButtonStyle(style) == WindowButtonStyle::MacOS;
    const auto inPlace = [&] {
        const auto buttons = sceneRect(f.buttons());
        if ((left ? buttons.left() : f.view->width() - 1 - buttons.right()) != 0) return false;
        for (const auto* role : {"minimize", "maximize", "close"})
            if (const auto* button = f.button(role); !button->isVisible() || !buttons.contains(sceneRect(button))) return false;
        if (toolbarsOf(f.view)->mapToScene({}).y() != buttons.top()) return false;
        for (const auto* strip : f.view->contentItem()->findChildren<quick::CommandStripItem*>())
            if (strip->isVisible() && sceneRect(strip).intersects(buttons)) return false;
        return true;
    };
    QTRY_VERIFY(inPlace());
    QVERIFY(f.manager.moveToolbar(f.id, "workspace", ToolbarArea::Top, 0, 0));
    QTRY_VERIFY(inPlace());
    f.view->resize(toolbarsOf(f.view)->minimumWidth(), f.view->height());
    QTRY_COMPARE(qRound(toolbarsOf(f.view)->width()), f.view->width());
    QTRY_VERIFY(inPlace());
    int index = 0;
    for (const auto* strip : {"title", "menu", "workspace"}) QVERIFY(f.manager.moveToolbar(f.id, strip, ToolbarArea::Bottom, index++, 0));
    QTRY_VERIFY(inPlace());
}

void CaptionStripTest::captionButtonsAct_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("maximized"); QTest::addColumn<int>("style");
    QTest::newRow("workbench-restored") << false << false << int(WindowButtonStyle::Windows);
    QTest::newRow("floating-maximized") << true << true << int(WindowButtonStyle::Windows);
    QTest::newRow("macos") << false << false << int(WindowButtonStyle::MacOS);
}

// The buttons minimize, maximize, restore and close the window, asking the
// close guard.
void CaptionStripTest::captionButtonsAct()
{
    QFETCH(bool, floating); QFETCH(bool, maximized); QFETCH(int, style);
    Fixture f(floating);
    f.setStyle(WindowButtonStyle(style));
    f.show();
    if (maximized) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    auto* maximize = f.button("maximize");
    if (maximized) {
        f.click(maximize); QTRY_VERIFY(!f.maximized());
    } else {
        f.click(f.button("minimize")); QTRY_VERIFY(f.view->windowStates() & Qt::WindowMinimized);
        f.view->showNormal(); QTRY_VERIFY(!(f.view->windowStates() & Qt::WindowMinimized));
        QVERIFY(QTest::qWaitForWindowExposed(f.view));
        f.click(maximize); QTRY_VERIFY(f.maximized());
        f.click(maximize); QTRY_VERIFY(!f.maximized());
    }
    QVector<TabId> requested;
    f.manager.setCloseGuard([&requested](const QVector<TabId>& tabs) { requested = tabs; return false; });
    f.click(f.button("close"));
    QTRY_COMPARE(requested, QVector<TabId>{f.tab});
    QVERIFY(f.manager.model().window(f.id)); QVERIFY(f.view->isVisible());
    f.manager.setCloseGuard([](const QVector<TabId>&) { return true; });
    f.click(f.button("close"));
    QTRY_VERIFY(!f.manager.model().window(f.id));
    QVERIFY(!f.manager.model().tab(f.tab));
}

// The other buttons take the place of the ones before at once, know whether
// the window is maximized, and act.
void CaptionStripTest::theStyleChangesInAnOpenWindow()
{
    Fixture f(false);
    f.show();
    f.view->showMaximized(); QTRY_VERIFY(f.maximized());
    f.setStyle(WindowButtonStyle::MacOS);
    QTRY_VERIFY(f.buttons()->leading());
    QCOMPARE(f.view->contentItem()->findChildren<quick::CaptionButtons*>().size(), 1);
    QCOMPARE(QAccessible::queryAccessibleInterface(f.button("maximize"))->text(QAccessible::Name), QStringLiteral("Restore"));
    f.click(f.button("maximize"));
    QTRY_VERIFY(!f.maximized());
    f.setStyle(WindowButtonStyle::Windows);
    QTRY_VERIFY(!f.buttons()->leading());
    f.click(f.button("maximize"));
    QTRY_VERIFY(f.maximized());
}

// Double-clicking the title maximizes and restores the window with its
// content in place. The title stays elastic and keeps 96 pixels for its
// text, plus the handle while unlocked, whatever a saved width says; its
// full name stays readable to assistive tools however narrow it is.
void CaptionStripTest::titleKeepsItsMinimumFullNameAndDoubleClick()
{
    const auto title = QStringLiteral("Muxora — 远程工作空间 / Production servers / Complete caption");
    Fixture f(false, title);
    f.show(QSize(900, 500));
    const auto pane = f.manager.model().tab(f.tab)->activePane;
    const QPointer<QQuickItem> content = f.workspace.content(pane);
    QVERIFY(content);
    auto* chrome = f.chrome(); QVERIFY(chrome);
    const auto doubleClick = [&] {
        // Beside the tabs, which take most of the title bar.
        QTest::mouseDClick(f.view, Qt::LeftButton, Qt::NoModifier,
                           chrome->mapToScene(QPointF(chrome->width() - 16, chrome->height() / 2)).toPoint());
    };
    doubleClick(); QTRY_VERIFY(f.maximized());
    doubleClick(); QTRY_VERIFY(!f.maximized());
    QCOMPARE(f.workspace.content(pane), content.data());
    QCOMPARE(f.manager.model().group(f.manager.model().groupForTab(f.tab))->windowId, f.id);
    QPointer<quick::CommandStripItem> strip = stripItem(f.view, "title");
    QVERIFY(strip);
    QVERIFY(!f.manager.setToolbarElastic(f.id, "title", false));
    QVERIFY(!f.manager.setToolbarWidth(f.id, "title", 95));
    QVERIFY(f.manager.setToolbarWidth(f.id, "title", 96));
    // Squeeze the title with its neighbour's width.
    const auto squeeze = [&] {
        auto* menu = stripItem(f.view, f.menuId());
        return f.manager.setToolbarWidth(f.id, f.menuId(), authored(menu) + authored(strip));
    };
    QVERIFY(squeeze());
    QTRY_COMPARE(authored(strip), 96);
    QCOMPARE(QAccessible::queryAccessibleInterface(chrome)->text(QAccessible::Name), title);
    // Unlocked, the handle comes on top of the 96 pixels.
    QVERIFY(f.manager.setToolbarsLocked(f.id, false));
    const int handle = stripHandleWidth;
    QVERIFY(!f.manager.setToolbarWidth(f.id, "title", 96 + handle - 1));
    QVERIFY(f.manager.setToolbarWidth(f.id, "title", 96 + handle));
    QTRY_COMPARE(authored(strip), 96 + handle);
    auto layout = f.layout();
    auto settings = layout.value("strips").toObject();
    auto saved = settings.value("title").toObject();
    saved.insert("width", 36); settings.insert("title", saved); layout.insert("strips", settings);
    const auto restored = f.manager.restoreLayout(withStrips(f.manager.saveLayout(), f.id, layout));
    QVERIFY2(restored, qPrintable(restored.error));
    QTRY_VERIFY((strip = stripItem(f.view, "title")));
    QVERIFY(squeeze());
    QTRY_VERIFY(authored(strip) >= 96 + handle);
    f.view->resize(toolbarsOf(f.view)->minimumWidth(), f.view->height());
    QTRY_COMPARE(qRound(toolbarsOf(f.view)->width()), f.view->width());
    QVERIFY(authored(strip) >= 96 + handle);
    QCOMPARE(QAccessible::queryAccessibleInterface(f.chrome())->text(QAccessible::Name), title);
}

#ifdef Q_OS_WIN
void CaptionStripTest::maximizeIsTheOnlyNativeCaptionHit_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("maximized");
    QTest::addColumn<int>("style");
    QTest::newRow("workbench-windows") << false << false << int(WindowButtonStyle::Windows);
    QTest::newRow("workbench-maximized-windows") << false << true << int(WindowButtonStyle::Windows);
    QTest::newRow("workbench-macos") << false << false << int(WindowButtonStyle::MacOS);
    QTest::newRow("floating-maximized-macos") << true << true << int(WindowButtonStyle::MacOS);
}

// In both styles the whole maximize (restore) button is the native maximize hit, so Windows 11 offers its Snap flyout; hovering
// lights the button and pressing it maximizes or restores the window. The
// other buttons are Qt hits, so Windows shows no caption tooltip for them.
void CaptionStripTest::maximizeIsTheOnlyNativeCaptionHit()
{
    QFETCH(bool, floating); QFETCH(bool, maximized); QFETCH(int, style);
    Fixture f(floating);
    f.setStyle(WindowButtonStyle(style));
    f.show();
    if (maximized) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    auto* button = f.button("maximize"); QVERIFY(button && button->isVisible() && button->isEnabled());
    const auto handle = nativeHandle(f.view);
    const auto location = [button](qreal y = 0) { return nativePoint(button, QPointF(button->width() / 2, y)); };
    // Qt reports the state before the native layout settles.
    for (const qreal y : {qreal(0), button->height() / 2, button->height() - 1})
        QTRY_COMPARE(hitTest(f.view, location(y)), LRESULT(HTMAXBUTTON));
    for (const auto* role : {"minimize", "close"}) {
        auto* other = f.button(role);
        QCOMPARE(hitTest(f.view, nativePoint(other, other->boundingRect().center())), LRESULT(HTCLIENT));
    }
    const auto geometry = f.view->geometry();
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0); QVERIFY(!hovered(button));
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location());
    QVERIFY(hovered(button));
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
    QVERIFY(!hovered(button));
    QCOMPARE(f.view->geometry(), geometry); QCOMPARE(f.maximized(), maximized);
    SendMessageW(handle, WM_NCLBUTTONDOWN, HTMAXBUTTON, location());
    QCOMPARE(GetCapture(), handle);
    SendMessageW(handle, WM_NCLBUTTONUP, HTMAXBUTTON, location());
    QVERIFY(GetCapture() != handle);
    QTRY_COMPARE(f.maximized(), !maximized);
}

// In full screen no button is a native hit and takes no native hover; the rim does not resize in full
// screen. Back to normal the button is the native hit again.
void CaptionStripTest::fullScreenHasNoNativeCaptionHit()
{
    Fixture f(false);
    f.show();
    auto* button = f.button("maximize"); QVERIFY(button);
    const auto handle = nativeHandle(f.view);
    const auto location = [button] { return nativePoint(button, button->boundingRect().center()); };
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTMAXBUTTON));
    QVERIFY(f.manager.setViewMode(f.id, ViewMode::WindowFullscreen));
    QTRY_VERIFY(f.view->windowStates() & Qt::WindowFullScreen);
    QVERIFY(button->isVisible());
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTCLIENT));
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location()); QVERIFY(!hovered(button));
    RECT bounds{}; QVERIFY(GetWindowRect(handle, &bounds));
    for (const auto& hit : resizeHits(bounds)) QCOMPARE(hitTest(f.view, hit.first), LRESULT(HTCLIENT));
    QVERIFY(f.manager.setViewMode(f.id, ViewMode::Normal));
    QTRY_VERIFY(!(f.view->windowStates() & Qt::WindowFullScreen));
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTMAXBUTTON));
}

// A restored window resizes from Windows' invisible border outside its left,
// right and bottom edges, so the client's edge pixels belong to its content;
// only the top keeps a band inside.
// Maximized there is no rim. An axis the window cannot resize leaves a plain
// border, as on any fixed-size Win32 window.
void CaptionStripTest::resizeRimFollowsTheWindowState()
{
    Fixture f(false);
    f.show();
    const auto handle = nativeHandle(f.view);
    RECT bounds{};
    const auto rimResizes = [&] {
        if (!GetWindowRect(handle, &bounds)) return false;
        for (const auto& hit : resizeHits(bounds)) if (hitTest(f.view, hit.first) != hit.second) return false;
        return true;
    };
    QTRY_VERIFY(rimResizes());
    RECT client{}; QVERIFY(GetClientRect(handle, &client));
    MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(&client), 2);
    // The visible window adds only DWM's thin border on the left, right and
    // bottom, as on every Win32 window; the custom caption reaches the top.
    RECT visible{};
    QCOMPARE(DwmGetWindowAttribute(handle, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible)), S_OK);
    const int line = client.left - visible.left;
    QVERIFY(line > 0); QVERIFY(line <= qCeil(f.view->devicePixelRatio()));
    QCOMPARE(visible.top, client.top);
    QCOMPARE(visible.right - client.right, line); QCOMPARE(visible.bottom - client.bottom, line);
    int midX = (client.left + client.right) / 2, midY = (client.top + client.bottom) / 2;
    const auto hit = [&](int x, int y) { return hitTest(f.view, MAKELPARAM(x, y)); };
    QCOMPARE(hit(client.left, midY), LRESULT(HTCLIENT));
    QCOMPARE(hit(client.right - 1, midY), LRESULT(HTCLIENT));
    QCOMPARE(hit(midX, client.bottom - 1), LRESULT(HTCLIENT));
    QCOMPARE(hit(client.left - 1, midY), LRESULT(HTLEFT));
    QCOMPARE(hit(client.right, midY), LRESULT(HTRIGHT));
    QCOMPARE(hit(midX, client.bottom), LRESULT(HTBOTTOM));
    QCOMPARE(hit(midX, client.top), LRESULT(HTTOP));
    QCOMPARE(hit(client.left - 1, client.top), LRESULT(HTTOPLEFT));
    f.view->showMaximized(); QTRY_VERIFY(f.maximized()); QVERIFY(GetWindowRect(handle, &bounds));
    for (const auto& rim : resizeHits(bounds)) QCOMPARE(hitTest(f.view, rim.first), LRESULT(HTCLIENT));
    f.view->showNormal(); QTRY_VERIFY(!f.maximized());
    QTRY_VERIFY(rimResizes());
    f.view->setMinimumWidth(f.view->width()); f.view->setMaximumWidth(f.view->width());
    QVERIFY(GetWindowRect(handle, &bounds));
    midY = (bounds.top + bounds.bottom) / 2;
    QCOMPARE(hit(bounds.left + 1, midY), LRESULT(HTBORDER));
    QCOMPARE(hit(bounds.right - 2, midY), LRESULT(HTBORDER));
    QCOMPARE(hit(bounds.left + 1, bounds.top + 1), LRESULT(HTTOP));
    f.view->setMinimumHeight(f.view->height()); f.view->setMaximumHeight(f.view->height());
    QVERIFY(GetWindowRect(handle, &bounds));
    // Only the top band lies inside the client.
    for (const auto& rim : resizeHits(bounds))
        QCOMPARE(hitTest(f.view, rim.first), LRESULT(rim.second == HTTOP ? HTCLIENT : HTBORDER));
}

void CaptionStripTest::maximizedControlsOwnTheTopEdge_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<QString>("role"); QTest::addColumn<bool>("startsAtWorkArea");
    QTest::newRow("workbench-minimize") << false << QStringLiteral("minimize") << false;
    QTest::newRow("floating-maximize") << true << QStringLiteral("maximize") << false;
    QTest::newRow("workbench-maximize-already-fills-work-area") << false << QStringLiteral("maximize") << true;
}

// Maximized, the last physical row of the work area belongs to the caption
// buttons. Restore is the native hit there and
// minimize a Qt hit; each acts, keeping the window's handle and content.
void CaptionStripTest::maximizedControlsOwnTheTopEdge()
{
    QFETCH(bool, floating); QFETCH(QString, role); QFETCH(bool, startsAtWorkArea);
    Fixture f(floating);
    QTRY_VERIFY(f.workspace.window(f.id));
    if (startsAtWorkArea) f.workspace.window(f.id)->setGeometry(f.workspace.window(f.id)->screen()->availableGeometry());
    f.show(startsAtWorkArea ? f.workspace.window(f.id)->size() : QSize(1000, 600));
    const auto pane = f.manager.model().tab(f.tab)->activePane;
    const QPointer<QQuickItem> content = f.workspace.content(pane);
    f.view->showMaximized(); QTRY_VERIFY(f.maximized());
    auto* button = f.button(role); QVERIFY(button && button->isVisible() && button->isEnabled());
    const auto handle = nativeHandle(f.view);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    QTRY_VERIFY(clientFills(handle, monitor.rcWork));
    // The button's horizontal middle on the screen's top row: a button's last
    // physical column can round into its neighbour at fractional scales.
    const LPARAM centre = nativePoint(button, button->boundingRect().center());
    const POINT edge{GET_X_LPARAM(centre), monitor.rcWork.top};
    QTRY_VERIFY(containsScreenPixel(button, edge));
    QCOMPARE(qRound(button->mapToScene({}).y()), 0);
    auto* close = f.button("close");
    QCOMPARE(sceneRect(close).right() + 1, f.view->width());
    const LPARAM position = MAKELPARAM(edge.x, edge.y);
    int clicks = 0;
    connect(static_cast<quick::ButtonItem*>(button), &quick::ButtonItem::clicked, f.view, [&clicks] { ++clicks; });
    if (role == "maximize") {
        QCOMPARE(hitTest(f.view, position), LRESULT(HTMAXBUTTON));
        SendMessageW(handle, WM_NCMOUSEMOVE, WPARAM(HTMAXBUTTON), position);
        QVERIFY(hovered(button));
        SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
        QVERIFY(!hovered(button));
        SendMessageW(handle, WM_NCLBUTTONDOWN, WPARAM(HTMAXBUTTON), position);
        QCOMPARE(GetCapture(), handle);
        SendMessageW(handle, WM_NCLBUTTONUP, WPARAM(HTMAXBUTTON), position);
        QCOMPARE(clicks, 1); QVERIFY(GetCapture() != handle);
        QTRY_VERIFY(!f.maximized());
    } else {
        QCOMPARE(hitTest(f.view, position), LRESULT(HTCLIENT));
        POINT client = edge; QVERIFY(ScreenToClient(handle, &client));
        sendClientClick(handle, client);
        QTRY_COMPARE(clicks, 1);
        QTRY_VERIFY(f.view->windowStates() & Qt::WindowMinimized);
    }
    QCOMPARE(nativeHandle(f.view), handle); QCOMPARE(f.workspace.content(pane), content.data());
    QVERIFY(f.manager.model().validate().ok);
}

void CaptionStripTest::expandedCloseReachesTheScreenCorner_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("fullscreen");
    QTest::newRow("floating-maximized") << true << false;
    QTest::newRow("workbench-fullscreen") << false << true;
}

// Maximized or full screen, the last physical pixel of the upper right
// corner is in the close button, and clicking it asks the close guard.
void CaptionStripTest::expandedCloseReachesTheScreenCorner()
{
    QFETCH(bool, floating); QFETCH(bool, fullscreen);
    Fixture f(floating);
    f.show();
    if (fullscreen) {
        QVERIFY(f.manager.setViewMode(f.id, ViewMode::WindowFullscreen));
        QTRY_VERIFY(f.view->windowStates() & Qt::WindowFullScreen);
    } else { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    auto* close = f.button("close"); QVERIFY(close && close->isVisible());
    const auto handle = nativeHandle(f.view);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    QVERIFY(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    const RECT target = fullscreen ? monitor.rcMonitor : monitor.rcWork;
    QTRY_VERIFY(clientFills(handle, target));
    const POINT corner{target.right - 1, target.top};
    QTRY_VERIFY(containsScreenPixel(close, corner));
    QVector<TabId> closeRequests;
    f.manager.setCloseGuard([&closeRequests](const QVector<TabId>& tabs) { closeRequests = tabs; return false; });
    // Close is a Qt client hit. Deliver the client messages Windows sends for
    // the corner pixel, so Qt converts it itself.
    if (!fullscreen) QCOMPARE(hitTest(f.view, MAKELPARAM(corner.x, corner.y)), LRESULT(HTCLIENT));
    POINT client = corner; QVERIFY(ScreenToClient(handle, &client));
    sendClientClick(handle, client);
    QTRY_VERIFY(closeRequests.contains(f.tab));
    QVERIFY(f.view->isVisible());
    QVERIFY(f.manager.model().validate().ok);
}
#endif

WINDOW_SYSTEM_TEST_MAIN(CaptionStripTest, "caption-strip", Gui)
#include "caption_strip_test.moc"
