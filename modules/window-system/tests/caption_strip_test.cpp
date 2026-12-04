// SPDX-License-Identifier: MIT
// The window's caption controls and title in the Quick presentation: the
// controls' fixed width, their order and actions, the title's minimum, full
// name and double click, and on Windows the native hits of the caption, the
// resize rim and the screen edges of an expanded window.
#include "quick_toolbar_test_support.hpp"
#include "quick/window_chrome_item.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QTest>
#include <QtMath>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

void windowKinds()
{
    QTest::addColumn<bool>("floating");
    QTest::newRow("workbench") << false;
    QTest::newRow("floating") << true;
}

// A shown workbench, or a floating window over one, with a tab.
struct Fixture {
    WindowManager manager{WindowManager::Presentation::External};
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
    quick::ButtonItem* button(const QString& role) const
    {
        for (auto* item : chrome()->captionContent()->childItems())
            if (item->property("role").toString() == role) return static_cast<quick::ButtonItem*>(item);
        return nullptr;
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
LPARAM nativePoint(const QQuickItem* item, QPointF local)
{
    auto* window = item->window();
    const auto scene = item->mapToScene(local);
    const qreal ratio = window->devicePixelRatio();
    POINT point{qRound(scene.x() * ratio), qRound(scene.y() * ratio)};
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

// The visible tip of an anchor with its text.
bool showsToolTip(const QQuickItem* anchor, const QString& text)
{
    for (auto* child : anchor->findChildren<QObject*>())
        if (child->property("text").toString() == text && child->property("visible").toBool()) return true;
    return false;
}
#endif

} // namespace

class CaptionStripTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void captionControlsKeepTheirFixedWidth_data() { windowKinds(); }
    void captionControlsKeepTheirFixedWidth();
    void captionButtonsFollowTheOrderAndAct_data();
    void captionButtonsFollowTheOrderAndAct();
    void captionButtonOrderIsSavedWithTheBehavior();
    void titleKeepsItsMinimumFullNameAndDoubleClick_data() { windowKinds(); }
    void titleKeepsItsMinimumFullNameAndDoubleClick();
#ifdef Q_OS_WIN
    void maximizeIsTheOnlyNativeCaptionHit_data();
    void maximizeIsTheOnlyNativeCaptionHit();
    void unavailableCaptionButtonsLeaveTheNativeHit_data() { windowKinds(); }
    void unavailableCaptionButtonsLeaveTheNativeHit();
    void resizeRimFollowsTheWindowState_data() { windowKinds(); }
    void resizeRimFollowsTheWindowState();
    void maximizedControlsOwnTheTopEdge_data();
    void maximizedControlsOwnTheTopEdge();
    void expandedCloseReachesEveryScreenCorner_data();
    void expandedCloseReachesEveryScreenCorner();
#endif
};

// The controls have no options, no elastic sizing and no width of their own;
// they keep it when a neighbour leaves, when a saved layout asks otherwise,
// in another row and in the narrowest window.
void CaptionStripTest::captionControlsKeepTheirFixedWidth()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    Command custom;
    custom.id = QStringLiteral("custom.command"); custom.title = QStringLiteral("Custom command");
    custom.execute = [](const CommandContext&) { return true; };
    QVERIFY(f.manager.commands().add(std::move(custom)));
    QVERIFY(f.manager.registerToolbar({"custom", "Custom strip", {"custom.command"}, ToolbarArea::Top, 0}));
    f.show();
    QPointer<quick::CommandStripItem> controls = stripItem(f.view, "caption-controls");
    QVERIFY(controls);
    const int natural = authored(controls);
    QVERIFY(!controls->findChild<quick::ButtonItem*>("StripOverflowButton"));
    QVERIFY(!f.manager.setToolbarElastic(f.id, "caption-controls", true));
    QVERIFY(!f.manager.execute("window.toolbar.setSizing", {{"strip", "caption-controls"}, {"sizing", "elastic"}}, f.id));
    QVERIFY(!f.manager.setToolbarWidth(f.id, "caption-controls", natural - 1));
    QVERIFY(!f.manager.setToolbarWidth(f.id, "caption-controls", natural + 80));
    QCOMPARE(authored(controls), natural);
    QVERIFY(!f.manager.toolbarState(f.id, "caption-controls")->elastic);
    // The strip after the controls leaves; they do not take its width.
    QVERIFY(f.manager.moveToolbar(f.id, "caption-controls", ToolbarArea::Top, 0, 0));
    QVERIFY(f.manager.moveToolbar(f.id, "custom", ToolbarArea::Top, 0, 1));
    QCOMPARE(toolbarsOf(f.view)->toolbarRows(ToolbarArea::Top).value(0).mid(0, 3),
        (QStringList{"caption-controls", "custom", f.menuId()}));
    QVERIFY(f.manager.moveToolbar(f.id, "custom", ToolbarArea::Bottom, 0, 0));
    QCoreApplication::processEvents();
    QCOMPARE(authored(controls), natural);
    QCOMPARE(f.settings("caption-controls").value("width").toInt(-1), -1);
    // A saved layout cannot widen them or make them elastic.
    auto layout = f.layout();
    auto strips = layout.value("strips").toObject();
    strips.insert("caption-controls", QJsonObject{{"width", 349}, {"sizing", "elastic"}});
    layout.insert("strips", strips);
    const auto restored = f.manager.restoreLayout(withStrips(f.manager.saveLayout(), f.id, layout));
    QVERIFY2(restored, qPrintable(restored.error));
    QTRY_VERIFY((controls = stripItem(f.view, "caption-controls")));
    QTRY_COMPARE(authored(controls), natural);
    QVERIFY(!f.manager.toolbarState(f.id, "caption-controls")->elastic);
    // In a row of their own and in the narrowest window every button stays
    // whole inside the controls. The edit saves no width for them.
    QVERIFY(f.manager.moveToolbar(f.id, "caption-controls", ToolbarArea::Top, 1, 0));
    QCOMPARE(f.settings("caption-controls").value("width").toInt(-1), -1);
    QCOMPARE(toolbarsOf(f.view)->toolbarRows(ToolbarArea::Top).value(1).value(0), QStringLiteral("caption-controls"));
    f.view->resize(toolbarsOf(f.view)->minimumWidth(), f.view->height());
    QTRY_COMPARE(qRound(toolbarsOf(f.view)->width()), f.view->width());
    QCOMPARE(authored(controls), natural);
    for (const auto* role : {"minimize", "maximize", "close"}) {
        auto* button = f.button(role); QVERIFY(button && button->isVisible());
        QVERIFY2(sceneRect(controls).contains(sceneRect(button)), role);
        QVERIFY2(QRect(QPoint(), f.view->size()).contains(sceneRect(button)), role);
    }
}

void CaptionStripTest::captionButtonsFollowTheOrderAndAct_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("maximized");
    for (const bool floating : {false, true}) for (const bool maximized : {false, true})
        QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(floating ? "floating" : "workbench", maximized ? "maximized" : "restored")))
            << floating << maximized;
}

// In a second row, restored or maximized, each order puts the three buttons
// side by side across the whole strip. The buttons then minimize, maximize,
// restore and close the window, asking the close guard.
void CaptionStripTest::captionButtonsFollowTheOrderAndAct()
{
    QFETCH(bool, floating); QFETCH(bool, maximized);
    Fixture f(floating);
    f.show();
    QVERIFY(f.manager.moveToolbar(f.id, "caption-controls", ToolbarArea::Top, 1, 0));
    if (maximized) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    QPointer<quick::CommandStripItem> controls = stripItem(f.view, "caption-controls");
    QVERIFY(controls);
    const int natural = authored(controls);
    const auto sideBySide = [&](const QStringList& roles) {
        int x = sceneRect(controls).left();
        for (const auto& role : roles) {
            const auto* button = f.button(role);
            const auto rect = sceneRect(button);
            if (!button->isVisible() || rect.left() != x || rect.top() != sceneRect(f.button(roles.first())).top()) return false;
            x = rect.right() + 1;
        }
        return x == sceneRect(controls).right() + 1;
    };
    QVERIFY(sideBySide({"minimize", "maximize", "close"}));
    const struct { CaptionButtonOrder order; QStringList roles; } orders[] = {
        {CaptionButtonOrder::Reversed, {"close", "maximize", "minimize"}},
        {CaptionButtonOrder::MacOS, {"close", "minimize", "maximize"}},
        {CaptionButtonOrder::Windows, {"minimize", "maximize", "close"}}};
    for (const auto& expected : orders) {
        auto behavior = f.manager.behavior(); behavior.captionButtonOrder = expected.order; f.manager.setBehavior(behavior);
        QTRY_VERIFY2(sideBySide(expected.roles), qPrintable(expected.roles.join(',')));
        QCOMPARE(authored(controls), natural);
    }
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

// The order is saved with the other window behavior and restored exactly;
// unknown values are rejected, and a layout without it keeps the default.
void CaptionStripTest::captionButtonOrderIsSavedWithTheBehavior()
{
    WindowManager manager(WindowManager::Presentation::External);
    manager.createWindow();
    QCOMPARE(manager.behavior().captionButtonOrder, CaptionButtonOrder::Windows);
    const struct { CaptionButtonOrder order; const char* key; } orders[] = {
        {CaptionButtonOrder::Reversed, "reversed"}, {CaptionButtonOrder::MacOS, "macos"}, {CaptionButtonOrder::Windows, "windows"}};
    for (const auto& expected : orders) {
        auto behavior = manager.behavior(); behavior.captionButtonOrder = expected.order; manager.setBehavior(behavior);
        const auto snapshot = manager.saveLayout();
        QCOMPARE(snapshot.value("behavior").toObject().value("captionButtonOrder").toString(), QString::fromLatin1(expected.key));
        WindowManager restored(WindowManager::Presentation::External);
        QVERIFY(restored.restoreLayout(snapshot).ok);
        QCOMPARE(restored.behavior().captionButtonOrder, expected.order);
    }
    for (const QJsonValue& value : {QJsonValue("mac"), QJsonValue(true), QJsonValue(2)}) {
        auto invalid = manager.saveLayout(); auto settings = invalid.value("behavior").toObject();
        settings.insert("captionButtonOrder", value); invalid.insert("behavior", settings);
        WindowManager rejected(WindowManager::Presentation::External);
        QVERIFY(!rejected.restoreLayout(invalid).ok);
    }
    auto missing = manager.saveLayout(); auto settings = missing.value("behavior").toObject();
    settings.remove("captionButtonOrder"); missing.insert("behavior", settings);
    WindowManager restored(WindowManager::Presentation::External);
    QVERIFY(restored.restoreLayout(missing).ok);
    QCOMPARE(restored.behavior().captionButtonOrder, CaptionButtonOrder::Windows);
}

// Double-clicking the title maximizes and restores the window with its
// content in place. The title stays elastic and keeps 96 pixels for its
// text, plus the handle while unlocked, whatever a saved width says; its
// full name stays readable to assistive tools however narrow it is.
void CaptionStripTest::titleKeepsItsMinimumFullNameAndDoubleClick()
{
    QFETCH(bool, floating);
    const auto title = QStringLiteral("Muxora — 远程工作空间 / Production servers / Complete caption");
    Fixture f(floating, title);
    f.show(QSize(900, 500));
    const auto pane = f.manager.model().tab(f.tab)->activePane;
    const QPointer<QQuickItem> content = f.workspace.content(pane);
    QVERIFY(content);
    auto* chrome = f.chrome(); QVERIFY(chrome);
    const auto doubleClick = [&] {
        QTest::mouseDClick(f.view, Qt::LeftButton, Qt::NoModifier, chrome->mapToScene(chrome->boundingRect().center()).toPoint());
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
    const auto full = floating ? f.view->title() : title;
    QCOMPARE(QAccessible::queryAccessibleInterface(chrome)->text(QAccessible::Name), full);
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
    QCOMPARE(QAccessible::queryAccessibleInterface(f.chrome())->text(QAccessible::Name), full);
}

#ifdef Q_OS_WIN
void CaptionStripTest::maximizeIsTheOnlyNativeCaptionHit_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<QString>("placement");
    QTest::addColumn<int>("order"); QTest::addColumn<int>("vertical");
    const char* orders[] = {"windows", "reversed", "macos"};
    for (const bool floating : {false, true})
        for (const auto* placement : {"restored", "maximized", "second-row"})
            for (const int order : {0, 1, 2}) for (const int vertical : {0, 1, 2}) {
                // In a second row only the default order: the rows above are what matters.
                if (QString(placement) == "second-row" && order) continue;
                QTest::newRow(qPrintable(QStringLiteral("%1-%2-%3-%4").arg(floating ? "floating" : "workbench", placement,
                    orders[order]).arg(vertical))) << floating << QString(placement) << order << vertical;
            }
}

// Wherever the order and the row put it, the whole maximize (restore) button
// is the native maximize hit, so Windows 11 offers its Snap flyout; hovering
// lights the button and pressing it maximizes or restores the window. The
// other buttons are Qt hits, so Windows shows no caption tooltip for them.
void CaptionStripTest::maximizeIsTheOnlyNativeCaptionHit()
{
    QFETCH(bool, floating); QFETCH(QString, placement); QFETCH(int, order); QFETCH(int, vertical);
    Fixture f(floating);
    auto behavior = f.manager.behavior(); behavior.captionButtonOrder = CaptionButtonOrder(order); f.manager.setBehavior(behavior);
    f.show();
    if (placement == "second-row") QVERIFY(f.manager.moveToolbar(f.id, "caption-controls", ToolbarArea::Top, 1, 0));
    const bool maximized = placement == "maximized";
    if (maximized) { f.view->showMaximized(); QTRY_VERIFY(f.maximized()); }
    auto* button = f.button("maximize"); QVERIFY(button && button->isVisible() && button->isEnabled());
    const auto handle = nativeHandle(f.view);
    const auto location = [button, vertical] {
        const qreal y = vertical == 0 ? 0 : vertical == 1 ? button->height() / 2 : button->height() - 1;
        return nativePoint(button, QPointF(button->width() / 2, y));
    };
    // Qt reports the state before the native layout settles.
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTMAXBUTTON));
    for (const auto* role : {"minimize", "close"}) {
        auto* other = f.button(role);
        QCOMPARE(hitTest(f.view, nativePoint(other, other->boundingRect().center())), LRESULT(HTCLIENT));
    }
    const auto geometry = f.view->geometry();
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0); QVERIFY(!button->hovered());
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location());
    QVERIFY(button->hovered());
    SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
    QVERIFY(!button->hovered());
    QCOMPARE(f.view->geometry(), geometry); QCOMPARE(f.maximized(), maximized);
    SendMessageW(handle, WM_NCLBUTTONDOWN, HTMAXBUTTON, location());
    QCOMPARE(GetCapture(), handle);
    SendMessageW(handle, WM_NCLBUTTONUP, HTMAXBUTTON, location());
    QVERIFY(GetCapture() != handle);
    QTRY_COMPARE(f.maximized(), !maximized);
}

// A disabled or hidden maximize button, and any button in full screen, is
// no native hit and takes no native hover; the rim does not resize in full
// screen. Back to normal the button is the native hit again.
void CaptionStripTest::unavailableCaptionButtonsLeaveTheNativeHit()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    auto* button = f.button("maximize"); QVERIFY(button);
    const auto handle = nativeHandle(f.view);
    const auto location = [button] { return nativePoint(button, button->boundingRect().center()); };
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTMAXBUTTON));
    button->setEnabled(false);
    QCOMPARE(hitTest(f.view, location()), LRESULT(HTCLIENT));
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location()); QVERIFY(!button->hovered());
    button->setEnabled(true);
    button->setVisible(false);
    QVERIFY(hitTest(f.view, location()) != HTMAXBUTTON);
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location()); QVERIFY(!button->hovered());
    button->setVisible(true);
    QVERIFY(f.manager.setViewMode(f.id, ViewMode::WindowFullscreen));
    QTRY_VERIFY(f.view->windowStates() & Qt::WindowFullScreen);
    QVERIFY(button->isVisible());
    QTRY_COMPARE(hitTest(f.view, location()), LRESULT(HTCLIENT));
    SendMessageW(handle, WM_NCMOUSEMOVE, HTMAXBUTTON, location()); QVERIFY(!button->hovered());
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
    QFETCH(bool, floating);
    Fixture f(floating);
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
    QVERIFY(MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(&client), 2) != 0);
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
    for (const bool startsAtWorkArea : {false, true}) for (const bool floating : {false, true})
        for (const auto& role : {QStringLiteral("minimize"), QStringLiteral("maximize")})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2%3").arg(floating ? "floating" : "workbench", role,
                startsAtWorkArea ? QStringLiteral("-already-fills-work-area") : QString{})))
                << floating << role << startsAtWorkArea;
}

// Maximized, the last physical row of the work area belongs to the caption
// buttons. Restore is the native hit there, showing its themed tip, and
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
    connect(button, &quick::ButtonItem::clicked, f.view, [&clicks] { ++clicks; });
    if (role == "maximize") {
        // The tip shows only while the pointer is really there.
        SetCursorPos(edge.x, edge.y);
        QCOMPARE(hitTest(f.view, position), LRESULT(HTMAXBUTTON));
        SendMessageW(handle, WM_NCMOUSEMOVE, WPARAM(HTMAXBUTTON), position);
        QVERIFY(button->hovered());
        QTRY_VERIFY(showsToolTip(button, button->toolTip()));
        SendMessageW(handle, WM_NCMOUSELEAVE, 0, 0);
        QVERIFY(!button->hovered());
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

void CaptionStripTest::expandedCloseReachesEveryScreenCorner_data()
{
    QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("left");
    QTest::addColumn<bool>("bottom"); QTest::addColumn<bool>("fullscreen");
    for (const bool floating : {false, true}) for (const bool fullscreen : {false, true})
        for (const bool bottom : {false, true}) for (const bool left : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("%1-%2-%3-%4").arg(floating ? "floating" : "workbench",
                fullscreen ? "fullscreen" : "maximized", bottom ? "bottom" : "top", left ? "left" : "right")))
                << floating << left << bottom << fullscreen;
}

// Maximized or full screen, with the controls in any corner, the corner's
// last physical pixel is in the close button, and clicking it asks the close
// guard.
void CaptionStripTest::expandedCloseReachesEveryScreenCorner()
{
    QFETCH(bool, floating); QFETCH(bool, left); QFETCH(bool, bottom); QFETCH(bool, fullscreen);
    Fixture f(floating);
    // Close is the outermost button in every corner: the left corners use
    // both close-first orders.
    auto behavior = f.manager.behavior();
    behavior.captionButtonOrder = !left ? CaptionButtonOrder::Windows
        : floating ? CaptionButtonOrder::MacOS : CaptionButtonOrder::Reversed;
    f.manager.setBehavior(behavior);
    f.show();
    const auto area = bottom ? ToolbarArea::Bottom : ToolbarArea::Top;
    QVERIFY(f.manager.moveToolbar(f.id, "caption-controls", area, 0, left ? 0 : -1));
    // Alone in a new bottom row the strip starts at the leading edge. Put the
    // elastic title before it, as a user would, so it reaches the right corner.
    if (bottom && !left) QVERIFY(f.manager.moveToolbar(f.id, "title", ToolbarArea::Bottom, 0, 0));
    // The status bar lies below the bottom toolbars.
    if (bottom && !floating) QVERIFY(f.manager.setStatusBarVisible(f.id, false));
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
    const POINT corner{left ? target.left : target.right - 1, bottom ? target.bottom - 1 : target.top};
    QTRY_VERIFY2(containsScreenPixel(close, corner), qPrintable(QStringLiteral("corner=(%1,%2) close=%3,%4 %5x%6 window=%7x%8")
        .arg(corner.x).arg(corner.y).arg(sceneRect(close).x()).arg(sceneRect(close).y()).arg(sceneRect(close).width())
        .arg(sceneRect(close).height()).arg(f.view->width()).arg(f.view->height())));
    QVector<TabId> closeRequests;
    f.manager.setCloseGuard([&closeRequests](const QVector<TabId>& tabs) { closeRequests = tabs; return false; });
    int clicks = 0;
    connect(close, &quick::ButtonItem::clicked, f.view, [&clicks] { ++clicks; });
    // Close is a Qt client hit. Deliver the client messages Windows sends for
    // the corner pixel, so Qt converts it itself.
    if (!fullscreen) QCOMPARE(hitTest(f.view, MAKELPARAM(corner.x, corner.y)), LRESULT(HTCLIENT));
    POINT client = corner; QVERIFY(ScreenToClient(handle, &client));
    sendClientClick(handle, client);
    QTRY_COMPARE(clicks, 1);
    QVERIFY(closeRequests.contains(f.tab));
    QVERIFY(f.view->isVisible());
    QVERIFY(f.manager.model().validate().ok);
}
#endif

QTEST_MAIN(CaptionStripTest)
#include "caption_strip_test.moc"
