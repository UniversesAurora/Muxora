// SPDX-License-Identifier: MIT
// The cases that need the real pointer, gathered here because they take the
// screen: hover tips ask Windows where the pointer is, and a window dragged
// by its title or torn out of a strip moves in the system's modal loop, which
// follows only the real button. Anything a message can drive belongs in the
// other suites, see native_input.hpp.
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/window_chrome_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QStyleHints>
#include <QTest>
#include <QTimer>
#include <functional>
#include <qt_windows.h>

using namespace window_system;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

bool inSystemMove()
{
    GUITHREADINFO info{}; info.cbSize = sizeof(info);
    return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMOVESIZE);
}

// Sends the button only to this test's own windows. A release is still
// allowed after an assertion failed, so that nothing leaves it held.
void leftButton(bool pressed)
{
    if (pressed && QTest::currentTestFailed()) return;
    POINT point{}; QVERIFY(GetCursorPos(&point));
    const HWND receiver = GetCapture() ? GetCapture() : WindowFromPoint(point);
    DWORD process = 0;
    QVERIFY(receiver && GetWindowThreadProcessId(receiver, &process) && process == GetCurrentProcessId());
    INPUT event{}; event.type = INPUT_MOUSE;
    event.mi.dwFlags = pressed ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    QCOMPARE(SendInput(1, &event, sizeof(INPUT)), UINT(1));
}

// Moves the pointer to a point given in Qt's global coordinates.
void pointer(QWindow* window, QPointF global)
{
    if (QTest::currentTestFailed()) return;
    const QPointF client = window->mapFromGlobal(global) * window->devicePixelRatio();
    POINT point{qRound(client.x()), qRound(client.y())};
    QVERIFY(ClientToScreen(reinterpret_cast<HWND>(window->winId()), &point));
    // Qt takes the first move that brings the pointer into its windows only
    // as an entry and drops it, and Windows merges moves not received yet. A
    // hovering pointer arrives from the point beside once that move is here.
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        QVERIFY2(SetCursorPos(point.x - 1, point.y), "Only the desktop on the screen has the real pointer");
        QTest::qWait(20);
    }
    QVERIFY(SetCursorPos(point.x, point.y));
}

// A tab's label center, in global coordinates.
QPoint tabPoint(quick::GroupItem* group, TabId tab)
{
    auto* bar = group->tabBar();
    const auto& strip = bar->controller();
    const auto label = strip.tabLayout().tabs.at(strip.indexOf(tab)).translated(strip.tabOrigin());
    return bar->mapToGlobal(QPointF(label.center())).toPoint();
}

// A point just inside a tab's leading edge, in global coordinates.
QPoint tabLead(quick::GroupItem* group, int index)
{
    auto* bar = group->tabBar();
    const auto& strip = bar->controller();
    const auto label = strip.tabLayout().tabs.at(index).translated(strip.tabOrigin());
    return bar->mapToGlobal(QPointF(label.left() + 4, label.center().y())).toPoint();
}

// The title row's middle, where a torn-out window is held.
QPoint titlePoint(const QQuickWindow* window)
{
    return window->mapToGlobal(QPoint(window->width() / 2, quick::WindowChromeItem::rowHeight() / 2));
}

// Each step acts once its condition holds. The steps run from a timer,
// which Windows keeps firing inside its move loop.
struct Step {
    QString name;
    std::function<bool()> ready;
    std::function<void()> act;
};

QString drive(const QVector<Step>& steps)
{
    int index = 0;
    QString error;
    bool held = false;
    QTimer timer;
    timer.setInterval(10);
    QElapsedTimer clock; clock.start();
    const auto release = [&] { if (std::exchange(held, false)) leftButton(false); };
    const auto cleanup = qScopeGuard(release);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        if (index == steps.size() || !error.isEmpty()) return;
        if (clock.elapsed() > 6000) { error = QStringLiteral("Timed out before \"%1\"").arg(steps.at(index).name); release(); return; }
        if (!steps.at(index).ready()) return;
        steps.at(index).act();
        if (index == 0) held = true;
        if (++index == steps.size()) held = false;
    });
    timer.start();
    (void)QTest::qWaitFor([&] { return index == steps.size() || !error.isEmpty(); }, 8000);
    if (index < steps.size() && error.isEmpty()) error = QStringLiteral("Stopped before \"%1\"").arg(steps.at(index).name);
    return error;
}

} // namespace

class NativePointerTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }

    // Hover tips, as QToolTip shows them: a button's after the wake-up
    // delay, a tab's title at once while tips are awake, and none once the
    // pointer leaves.
    void hoverTipsFollowThePointer()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First tab")});
        const auto second = manager.addTab(window, {QStringLiteral("Second tab")});
        QTRY_VERIFY(workspace.window(window));
        const QPointer<QQuickWindow> view(workspace.window(window));
        view->resize(900, 500);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        const auto shownTip = [&]() -> QString {
            for (auto* candidate : QGuiApplication::topLevelWindows()) {
                auto* tip = qobject_cast<QQuickWindow*>(candidate);
                if (!tip || tip == view || !tip->isVisible() || tip->transientParent() != view) continue;
                QList<QQuickItem*> items{tip->contentItem()};
                while (!items.isEmpty()) {
                    auto* item = items.takeFirst();
                    if (const auto text = item->property("text"); text.isValid() && !text.toString().isEmpty()) return text.toString();
                    items += item->childItems();
                }
            }
            return {};
        };
        auto* create = view->contentItem()->findChild<quick::ButtonItem*>(QStringLiteral("NewTabButton"));
        QVERIFY(create);
        pointer(view, create->mapToGlobal(create->boundingRect().center()).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("New tab"));
        QPointer<quick::TabBarItem> bar;
        for (auto* item : view->contentItem()->findChildren<quick::TabBarItem*>()) if (item->isVisible()) bar = item;
        QVERIFY(bar);
        const auto title = bar->controller().tabRect(1).center();
        pointer(view, bar->mapToGlobal(QPointF(title)).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("Second tab"));
        // The dock below the strips has no tip.
        pointer(view, view->mapToGlobal(QPoint(view->width() / 2, view->height() - 40)));
        QTRY_VERIFY(shownTip().isEmpty());
        // The maximize button lies in the frame, where Windows sends other messages.
        QQuickItem* maximize = nullptr;
        for (auto* item : view->contentItem()->findChildren<QQuickItem*>())
            if (item->property("role").toString() == QStringLiteral("maximize")) maximize = item;
        QVERIFY(maximize);
        pointer(view, maximize->mapToGlobal(maximize->boundingRect().center()).toPoint());
        QTRY_COMPARE(shownTip(), static_cast<quick::ButtonItem*>(maximize)->toolTip());

        // A renamed tab's tip and a hidden icon reach the built strip.
        QVERIFY(bar->controller().labelContent(1)->icon.isNull() == false);
        QVERIFY(manager.renameTab(second, QStringLiteral("Renamed tab")));
        QVERIFY(manager.setTabIconVisible(second, false));
        QTRY_VERIFY(bar->controller().labelContent(1)->icon.isNull());
        pointer(view, bar->mapToGlobal(QPointF(bar->controller().titleRect(1).center())).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("Renamed tab"));
    }
    void aWindowDraggedByItsTitleDropsIntoAStrip()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto available = qApp->primaryScreen()->availableGeometry();
        const auto window = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Native drag"), QSize(std::min(900, available.width() - 24), std::min(560, available.height() - 24))});
        const auto floated = manager.addTab(window, named(QStringLiteral("Floated")));
        manager.addTab(window, named(QStringLiteral("Stays")));
        const auto kept = manager.addTab(window, named(QStringLiteral("Kept")));
        const auto left = manager.model().groupForTab(floated);
        QVERIFY(manager.moveTab(kept, left, Placement::Right));
        const auto right = manager.model().groupForTab(kept);
        QTRY_VERIFY(workspace.window(window));
        auto* host = workspace.window(window);
        host->setPosition(available.topLeft() + QPoint(12, 12));
        host->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(host));
        auto* dock = host->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock->group(left) && dock->group(right) && dock->group(left)->count() == 2);

        // The window moves in the system's loop until the strip opens a gap.
        const auto floating = manager.detachTab(floated, WindowKind::Floating);
        QTRY_VERIFY(workspace.window(floating));
        auto* carried = workspace.window(floating);
        carried->setPosition(host->position() + QPoint(80, 220));
        QVERIFY(QTest::qWaitForWindowExposed(carried));
        QTRY_VERIFY(dock->group(right) && dock->group(right)->count() == 1);
        auto* title = carried->contentItem()->findChild<quick::WindowChromeItem*>(); QVERIFY(title);
        const auto grip = title->mapToGlobal(title->boundingRect().center()).toPoint();
        const auto error = drive({
            {"press", [] { return true; }, [&] { pointer(carried, grip); leftButton(true); }},
            {"carry", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(carried, grip + QPoint(0, 40)); }},
            {"system loop", [] { return inSystemMove(); },
             [&] { pointer(host, tabPoint(dock->group(right), kept) + QPoint(30, 0)); }},
            {"gap", [&] { return !dock->group(right)->insertionPreviewRectGlobal().isEmpty(); },
             [&] { leftButton(false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().group(right)->tabs, (QVector<TabId>{kept, floated}));
        QTRY_VERIFY(!manager.model().window(floating));
        QVERIFY(!inSystemMove());
    }

    // A target strip of several rows with its sticky tabs on a row of their
    // own: each time the torn-out tab comes back from the system's loop,
    // the gap opens and follows the pointer along the regular tabs, and the
    // tab drops there as a regular one with its page.
    void theGapFollowsThePointerEachTimeTheTabComesBack()
    {
        WindowManager manager;
        auto appearance = manager.tabAppearance();
        appearance.multiline = true; appearance.stickyMultiline = true;
        appearance.stickyTabsOnSeparateRow = true; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto available = qApp->primaryScreen()->availableGeometry();
        const auto window = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Native rows"), QSize(std::min(1100, available.width() - 24), std::min(600, available.height() - 24))});
        const auto moving = manager.addTab(window, named(QStringLiteral("Moving tab")));
        const auto source = manager.model().groupForTab(moving);
        manager.addTab(window, named(QStringLiteral("Source")));
        const auto first = manager.addTabToNewGroup(window, named(QStringLiteral("Target tab 0")), source, Placement::Right);
        const auto target = manager.model().groupForTab(first);
        QVERIFY(manager.setTabSticky(first, true));
        for (int i = 1; i < 8; ++i) {
            const auto tab = manager.addTab(window, named(QStringLiteral("Target tab %1").arg(i)), target);
            if (i < 3) QVERIFY(manager.setTabSticky(tab, true));
        }
        const auto pane = manager.model().tab(moving)->activePane;
        QTRY_VERIFY(workspace.window(window));
        auto* host = workspace.window(window);
        host->setPosition(available.topLeft() + QPoint(12, 12));
        host->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(host));
        auto* dock = host->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock->group(source) && dock->group(target) && dock->group(target)->count() == 8);
        QTRY_VERIFY(workspace.content(pane));
        const QPointer<QQuickItem> page = workspace.content(pane);
        const auto windowOf = [&](TabId tab) { return manager.model().group(manager.model().groupForTab(tab))->windowId; };

        const auto start = tabPoint(dock->group(source), moving);
        const auto outside = dock->groupContentRect(source).center() + QPoint(0, 120);
        const auto atFirst = [&] { return tabLead(dock->group(target), 3); };
        const auto atLast = [&] { return tabLead(dock->group(target), 7); };
        const auto gap = [&] { return dock->group(target)->insertionPreviewRectGlobal(); };
        QQuickWindow* carrier = nullptr;
        QRect firstGap;
        const auto overStrip = [&] {
            return !inSystemMove() && carrier && carrier->opacity() == 0.0 && !gap().isEmpty()
                && dock->group(target)->incomingRectGlobal().contains(QCursor::pos());
        };
        const auto inLoop = [&] {
            return inSystemMove() && carrier && carrier->opacity() == 1.0 && dock->group(target)->incomingRectGlobal().isEmpty();
        };
        const auto error = drive({
            {"press", [] { return true; }, [&] { pointer(host, start); leftButton(true); }},
            {"lift", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(host, start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0)); }},
            {"tear out", [] { return true; }, [&] { pointer(host, outside); }},
            {"system loop", [&] { return windowOf(moving) != window && inSystemMove(); },
             [&] { carrier = workspace.window(windowOf(moving)); pointer(host, outside + QPoint(60, 30)); }},
            {"follow", [&] { return carrier && (titlePoint(carrier) - QCursor::pos()).manhattanLength() <= 2; },
             [&] { pointer(host, atFirst()); }},
            {"strip", overStrip, [&] { firstGap = gap(); pointer(host, atLast()); }},
            {"gap follows", [&] { return overStrip() && gap() != firstGap; }, [&] { pointer(host, outside); }},
            {"system loop again", inLoop, [&] { pointer(host, atFirst()); }},
            {"strip again", overStrip, [&] { firstGap = gap(); pointer(host, atLast()); }},
            {"gap follows again", [&] { return overStrip() && gap() != firstGap; }, [&] { leftButton(false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().groupForTab(moving), target);
        QVERIFY(!manager.isTabSticky(moving));
        QTRY_COMPARE(manager.model().windowOrder().size(), 1);
        QVERIFY(page);
        QCOMPARE(workspace.content(pane), page.data());
        QVERIFY(!inSystemMove());
        QVERIFY(manager.model().validate());
    }
};

QTEST_MAIN(NativePointerTest)
#include "native_pointer_test.moc"
