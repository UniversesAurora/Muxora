// SPDX-License-Identifier: MIT
// Phase 10.3: real held input drives the Quick drag through Windows' modal
// move loop, which authored events cannot exercise. A torn-out tab's window
// and a floating window dragged by its title both move in the system's loop,
// keep the pointer where it took them, and drop into a strip. Over a strip
// the drag takes the mouse back and the loop resumes once it leaves; in a
// strip of several rows, sticky tabs on their own, the gap follows the
// pointer each time the tab comes back.
#include "native_input.hpp"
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
#include <QTimer>
#include <functional>

using namespace window_system;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

bool inSystemMove()
{
    GUITHREADINFO info{}; info.cbSize = sizeof(info);
    return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMOVESIZE);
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

QString drive(QWindow* host, const QVector<Step>& steps)
{
    int index = 0;
    QString error;
    bool held = false;
    QTimer timer;
    timer.setInterval(10);
    QElapsedTimer clock; clock.start();
    const auto release = [&] { if (std::exchange(held, false)) native_input::leftButton(host, false); };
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

void pointer(QQuickWindow* window, QPoint global) { native_input::mouse(window, window->mapFromGlobal(global)); }

} // namespace

class QuickNativeDragTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }

    void carriedWindowsMoveInTheSystemLoopAndDropIntoStrips()
    {
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto available = qApp->primaryScreen()->availableGeometry();
        const auto window = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Native drag"), QSize(std::min(900, available.width() - 24), std::min(560, available.height() - 24))});
        const auto torn = manager.addTab(window, named(QStringLiteral("Torn")));
        const auto floated = manager.addTab(window, named(QStringLiteral("Floated")));
        const auto kept = manager.addTab(window, named(QStringLiteral("Kept")));
        const auto left = manager.model().groupForTab(torn);
        QVERIFY(manager.moveTab(kept, left, Placement::Right));
        const auto right = manager.model().groupForTab(kept);
        QTRY_VERIFY(workspace.window(window));
        auto* host = workspace.window(window);
        host->setPosition(available.topLeft() + QPoint(12, 12));
        host->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(host));
        auto* dock = host->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock->group(left) && dock->group(right) && dock->group(left)->count() == 2);
        const auto windowOf = [&](TabId tab) { return manager.model().group(manager.model().groupForTab(tab))->windowId; };

        // Torn out of its strip, the tab's window moves in the system's loop
        // under the pointer; over the other strip the gap opens, and the tab
        // drops there.
        const auto start = tabPoint(dock->group(left), torn);
        const auto below = start + QPoint(40, 200);
        QQuickWindow* carrier = nullptr;
        const auto onStrip = [&] { return tabPoint(dock->group(right), kept) + QPoint(30, 0); };
        // Over the strip the drag holds the mouse, the window hides and the
        // strip paints the tab at the pointer, beside its gap.
        const auto overStrip = [&] {
            auto* view = dock->group(right);
            return !inSystemMove() && carrier->opacity() == 0.0 && !view->insertionPreviewRectGlobal().isEmpty()
                && view->incomingRectGlobal().contains(QCursor::pos());
        };
        auto error = drive(host, {
            {"press", [] { return true; }, [&] { pointer(host, start); native_input::leftButton(host, true); }},
            {"lift", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(host, start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0)); }},
            {"tear out", [] { return true; }, [&] { pointer(host, below); }},
            {"system loop", [&] { return windowOf(torn) != window && inSystemMove(); },
             [&] { carrier = workspace.window(windowOf(torn)); pointer(host, below + QPoint(60, 30)); }},
            {"follow", [&] { return carrier && (titlePoint(carrier) - QCursor::pos()).manhattanLength() <= 2; },
             [&] { pointer(host, onStrip()); }},
            {"strip", overStrip, [&] { pointer(host, below); }},
            {"system loop again", [&] { return inSystemMove() && carrier->opacity() == 1.0
                                            && dock->group(right)->incomingRectGlobal().isEmpty(); },
             [&] { pointer(host, onStrip()); }},
            {"strip again", overStrip, [&] { native_input::leftButton(host, false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().group(right)->tabs, (QVector<TabId>{kept, torn}));
        QTRY_COMPARE(manager.model().windowOrder().size(), 1);
        QVERIFY(!inSystemMove());

        // A floating window dragged by its title does the same with its tabs.
        const auto floating = manager.detachTab(floated, WindowKind::Floating);
        QTRY_VERIFY(workspace.window(floating));
        auto* carried = workspace.window(floating);
        carried->setPosition(host->position() + QPoint(80, 220));
        QVERIFY(QTest::qWaitForWindowExposed(carried));
        QTRY_VERIFY(dock->group(right) && dock->group(right)->count() == 2);
        auto* title = carried->contentItem()->findChild<quick::WindowChromeItem*>(); QVERIFY(title);
        const auto grip = title->mapToGlobal(title->boundingRect().center()).toPoint();
        error = drive(carried, {
            {"press", [] { return true; }, [&] { pointer(carried, grip); native_input::leftButton(carried, true); }},
            {"carry", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(carried, grip + QPoint(0, 40)); }},
            {"system loop", [] { return inSystemMove(); },
             [&] { pointer(host, tabPoint(dock->group(right), torn) + QPoint(30, 0)); }},
            {"gap", [&] { return !dock->group(right)->insertionPreviewRectGlobal().isEmpty(); },
             [&] { native_input::leftButton(carried, false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().group(right)->tabs, (QVector<TabId>{kept, torn, floated}));
        QTRY_VERIFY(!manager.model().window(floating));
        QVERIFY(!inSystemMove());
    }

    // A target strip of several rows with its sticky tabs on a row of their
    // own: each time the torn-out tab comes back from the system's loop,
    // the gap opens and follows the pointer along the regular tabs, and the
    // tab drops there as a regular one with its page.
    void theGapFollowsThePointerEachTimeTheTabComesBack()
    {
        WindowManager manager(WindowManager::Presentation::External);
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
        const auto error = drive(host, {
            {"press", [] { return true; }, [&] { pointer(host, start); native_input::leftButton(host, true); }},
            {"lift", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(host, start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0)); }},
            {"tear out", [] { return true; }, [&] { pointer(host, outside); }},
            {"system loop", [&] { return windowOf(moving) != window && inSystemMove(); },
             [&] { carrier = workspace.window(windowOf(moving)); pointer(host, atFirst()); }},
            {"strip", overStrip, [&] { firstGap = gap(); pointer(host, atLast()); }},
            {"gap follows", [&] { return overStrip() && gap() != firstGap; }, [&] { pointer(host, outside); }},
            {"system loop again", inLoop, [&] { pointer(host, atFirst()); }},
            {"strip again", overStrip, [&] { firstGap = gap(); pointer(host, atLast()); }},
            {"gap follows again", [&] { return overStrip() && gap() != firstGap; }, [&] { native_input::leftButton(host, false); }},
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

QTEST_MAIN(QuickNativeDragTest)
#include "quick_native_drag_test.moc"
