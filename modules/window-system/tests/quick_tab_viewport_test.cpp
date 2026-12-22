// SPDX-License-Identifier: MIT
// A Quick strip keeps what the user sees while its group or window changes
// size or place (tab strip design 3.5): a shown active tab stays shown with
// the least scrolling, otherwise the tabs keep their place on screen, and a
// wheel or scrollbar step made meanwhile wins. The arithmetic is covered by
// tab-viewport-reflow; these cases drive it through Quick windows and input.
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/split_tree_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "tab_reveal.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace window_system;
using namespace window_system::quick;

namespace {
void settle()
{
    for (int round = 0; round < 3; ++round) { QCoreApplication::processEvents(); QTest::qWait(10); }
}
void wheel(QQuickWindow* view, QPointF scene, QPoint pixels)
{
    QWheelEvent event(scene, view->mapToGlobal(scene), pixels, {}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view, &event);
}
// The regular lane's content: its tabs and the controls after them.
int contentWidth(const TabStripController& strip)
{
    for (const auto& lane : strip.tabLayout().laneList) if (!lane.sticky) return lane.extent;
    return 0;
}
void setOffset(GroupItem* group, int offset)
{
    group->tabBar()->edit([&] { group->tabBar()->controller().setScrollOffset(offset); });
}
// The screen position of the strip's content start: what a hidden active tab keeps.
int anchor(const TabViewportState& state) { return state.windowClientBounds.left() + state.bounds.left() - state.offset; }

struct Workspace {
    Workspace() { workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    QVector<TabId> addTabs(WindowId window, int count)
    {
        QVector<TabId> ids;
        for (int index = 0; index < count; ++index)
            ids.append(manager.addTab(window, {QString("Workspace tab %1").arg(index), "label", {}}));
        return ids;
    }
    QQuickWindow* view(WindowId window)
    {
        if (!QTest::qWaitFor([&] { return workspace.window(window); })) return nullptr;
        auto* view = workspace.window(window);
        if (!QTest::qWaitForWindowExposed(view)) return nullptr;
        settle();
        return view;
    }
    DockSurfaceItem* dock(WindowId window)
    {
        auto* shown = view(window);
        return shown ? shown->contentItem()->findChild<DockSurfaceItem*>() : nullptr;
    }
    GroupItem* group(WindowId window, GroupId id)
    {
        auto* surface = dock(window);
        auto* item = surface ? surface->group(id) : nullptr;
        if (item) item->tabBar()->setSmoothScrolling(false);
        return item;
    }
    QQuickItem* content(TabId tab) const { return workspace.content(manager.model().tab(tab)->activePane); }

    WindowManager manager;
    QuickWorkspace workspace{manager};
};

// A group alone in a window, placed by the test.
struct LoneGroup {
    explicit LoneGroup(int count, const QString& title = QStringLiteral("Workspace tab %1"))
    {
        window.resize(760, 380);
        group = new GroupItem(defaultTheme(), window.contentItem());
        group->setPosition({20, 20}); group->setSize({680, 300});
        for (int index = 0; index < count; ++index)
            group->addTab(new QQuickItem, {}, title.arg(index), QUuid::createUuid());
        group->tabBar()->setSmoothScrolling(false);
    }
    bool show() { window.show(); const bool exposed = QTest::qWaitForWindowExposed(&window); settle(); return exposed; }
    [[nodiscard]] const TabStripController& strip() const { return group->tabBar()->controller(); }
    void place(QRect area) { group->setPosition(area.topLeft()); group->setSize(area.size()); settle(); }

    QQuickWindow window;
    GroupItem* group = nullptr;
};
} // namespace

class QuickTabViewportTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // A short strip shows every tab unscrolled, also when its window first
    // showed too narrow for them.
    void shortStripsShowEveryTabUnscrolled_data()
    {
        QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("narrowFirst");
        for (bool floating : {false, true}) for (bool narrowFirst : {false, true})
            QTest::newRow(qPrintable(QString("%1-%2").arg(floating ? "floating" : "workbench", narrowFirst ? "narrow-first" : "wide")))
                << floating << narrowFirst;
    }
    void shortStripsShowEveryTabUnscrolled()
    {
        QFETCH(bool, floating); QFETCH(bool, narrowFirst);
        Workspace w;
        const QSize size = narrowFirst ? QSize(120, 240) : QSize(920, 600);
        const auto owner = w.manager.createWindow();
        const auto window = floating ? w.manager.createWindow(WindowKind::Floating, {"Initial fit", size}, owner)
                                     : w.manager.createWindow(WindowKind::Workbench, {"Initial fit", size});
        const auto ids = w.addTabs(window, 3);
        QVERIFY(w.manager.activateTab(ids.last()));
        auto* group = w.group(window, w.manager.model().groupForTab(ids.first())); QVERIFY(group);
        if (narrowFirst) {
            auto* view = w.view(window);
            view->resize(920, 600); QTRY_COMPARE(view->size(), QSize(920, 600)); settle();
        }
        const auto& strip = group->tabBar()->controller();
        QCOMPARE(strip.scrollOffset(), 0); QCOMPARE(strip.maximumScrollOffset(), 0);
        QVERIFY(contentWidth(strip) < strip.scrollViewport().width());
        for (int index = 0; index < strip.count(); ++index) QVERIFY(strip.scrollViewport().contains(strip.tabRect(index)));
        QVERIFY(w.manager.model().validate());
    }

    // Moving the window, changing only its height, or resizing one edge: the
    // shown active tab stays shown with the least scrolling; otherwise the
    // tabs keep their place on screen, and a later move or widening keeps it.
    void windowGeometryKeepsTheStripAnchor_data()
    {
        QTest::addColumn<int>("change"); QTest::addColumn<bool>("visible");
        QTest::newRow("move") << 0 << false;
        QTest::newRow("height") << 1 << false;
        for (bool visible : {false, true}) {
            QTest::newRow(qPrintable(QString("left-edge-active-%1").arg(visible))) << 2 << visible;
            QTest::newRow(qPrintable(QString("right-edge-active-%1").arg(visible))) << 3 << visible;
        }
    }
    void windowGeometryKeepsTheStripAnchor()
    {
        QFETCH(int, change); QFETCH(bool, visible);
        Workspace w;
        const auto window = w.manager.createWindow(WindowKind::Workbench, {"Window resize", {1100, 680}});
        const auto ids = w.addTabs(window, 22);
        const int active = visible ? 8 : 0;
        QVERIFY(w.manager.activateTab(ids[active]));
        auto* group = w.group(window, w.manager.model().groupForTab(ids[active])); QVERIFY(group);
        auto* view = w.view(window);
        const auto& strip = group->tabBar()->controller();
        const bool left = change == 2;
        const auto area = strip.contentTabRect(active);
        const int viewport = group->captureViewportState().bounds.width();
        setOffset(group, !visible ? 500 : left ? area.left() - 20 : area.right() - viewport + 21); settle();
        const auto old = group->captureViewportState(); QCOMPARE(old.activeFullyVisible, visible);
        const auto before = view->geometry(); constexpr int shrink = 330;
        QRect target = before;
        if (change == 0) target.translate(70, 30);
        else if (change == 1) target.setHeight(before.height() - 100);
        else if (left) target.setLeft(before.left() + shrink);
        else target.setWidth(before.width() - shrink);
        view->setGeometry(target); QTRY_COMPARE(view->geometry(), target); settle();
        const auto current = group->captureViewportState();
        if (change <= 1) QCOMPARE(current.offset, old.offset);
        else if (visible) {
            const int candidate = old.offset + current.bounds.left() - old.bounds.left() + target.left() - before.left();
            QCOMPARE(current.offset, tab_reveal::offsetFrom(strip, active, candidate));
            QVERIFY(current.activeFullyVisible);
        } else {
            QCOMPARE(anchor(current), anchor(old));
            QCOMPARE(current.offset, old.offset + (left ? shrink : 0));
            QVERIFY(!current.activeFullyVisible);
        }
        const int kept = current.offset;
        settle(); QCOMPARE(strip.scrollOffset(), kept);
        if (change <= 1) return;
        view->setPosition(view->position() + QPoint(40, 25)); settle(); QCOMPARE(strip.scrollOffset(), kept);
        view->resize(before.width(), view->height()); QTRY_COMPARE(view->width(), before.width()); settle();
        QCOMPARE(strip.scrollOffset(), kept);
        QCOMPARE(w.manager.model().group(w.manager.model().groupForTab(ids[active]))->tabs.size(), 22);
        QVERIFY(w.manager.model().validate());
    }

    // Splitting the group or pinning a tab to an edge rebuilds the window's
    // layout; the scrolled-away tabs keep their place and their content.
    void splitsAndPinsKeepTheCentralAnchor_data()
    {
        QTest::addColumn<bool>("pin"); QTest::addColumn<int>("side");
        for (int side = 0; side < 4; ++side) {
            QTest::newRow(qPrintable(QString("split-%1").arg(side))) << false << side;
            QTest::newRow(qPrintable(QString("pin-%1").arg(side))) << true << side;
        }
    }
    void splitsAndPinsKeepTheCentralAnchor()
    {
        QFETCH(bool, pin); QFETCH(int, side);
        Workspace w;
        const auto window = w.manager.createWindow(WindowKind::Workbench, {"Anchor", {1100, 680}});
        const auto ids = w.addTabs(window, 22);
        QVERIFY(w.manager.activateTab(ids.first()));
        const auto id = w.manager.model().groupForTab(ids.first());
        auto* group = w.group(window, id); QVERIFY(group);
        auto* dock = w.dock(window);
        setOffset(group, 500); settle();
        const auto old = group->captureViewportState(); QVERIFY(!old.activeFullyVisible);
        const QPointer<QQuickItem> content = w.content(ids.first()); QVERIFY(content);
        const auto check = [&](const QRect& previous) {
            QTRY_VERIFY(dock->groupRect(id) != previous); settle();
            QCOMPARE(dock->group(id), group);
            const auto current = group->captureViewportState();
            QCOMPARE(anchor(current), anchor(old));
            const int offset = current.offset; settle(); QCOMPARE(group->tabBar()->controller().scrollOffset(), offset);
            QCOMPARE(w.content(ids.first()), content.data());
        };
        const auto rect = dock->groupRect(id);
        if (!pin) {
            const Placement placements[] = {Placement::Left, Placement::Right, Placement::Top, Placement::Bottom};
            QVERIFY(w.manager.moveTab(ids.last(), id, placements[side]));
            check(rect);
        } else {
            const Edge edges[] = {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom};
            QVERIFY(w.manager.moveTabToEdge(ids.last(), edges[side], true));
            check(rect);
            // Unpinning brings in the auto-hide rail; the tabs still keep their place.
            QVERIFY(w.manager.pinTab(ids.last(), false));
            check(dock->groupRect(id));
        }
        QVERIFY(w.manager.model().validate());
    }

    // After a split, by moving a tab or by command, before or after the
    // window first shows, the original group's active tab is shown in full.
    void splittingKeepsTheActiveTabVisible_data()
    {
        QTest::addColumn<bool>("left"); QTest::addColumn<int>("active");
        QTest::addColumn<bool>("shownFirst"); QTest::addColumn<bool>("command");
        for (bool left : {true, false}) for (const int active : {2, 8, 17})
            for (bool shownFirst : {false, true}) for (bool command : {false, true})
                QTest::newRow(qPrintable(QString("%1-active-%2-shown-%3-command-%4")
                    .arg(left ? "left" : "right").arg(active).arg(shownFirst).arg(command)))
                    << left << active << shownFirst << command;
    }
    void splittingKeepsTheActiveTabVisible()
    {
        QFETCH(bool, left); QFETCH(int, active); QFETCH(bool, shownFirst); QFETCH(bool, command);
        Workspace w;
        const auto window = w.manager.createWindow(WindowKind::Workbench, {"Active split", {1100, 680}});
        const auto ids = w.addTabs(window, 22);
        QVERIFY(w.manager.activateTab(ids[active]));
        const auto id = w.manager.model().groupForTab(ids[active]);
        QPointer<QQuickItem> content;
        if (shownFirst) {
            auto* group = w.group(window, id); QVERIFY(group);
            QVERIFY(group->captureViewportState().activeFullyVisible);
            content = w.content(ids[active]); QVERIFY(content);
        }
        if (command) QVERIFY(w.manager.execute(left ? "workspace.splitGroup.left" : "workspace.splitGroup.right", {}, window));
        else QVERIFY(w.manager.moveTab(ids.last(), id, left ? Placement::Left : Placement::Right));
        auto* group = w.group(window, id); QVERIFY(group); settle();
        QCOMPARE(w.manager.model().group(id)->activeTab, ids[active]);
        const auto& strip = group->tabBar()->controller();
        QCOMPARE(strip.tabData(strip.currentIndex()).toUuid(), ids[active]);
        const auto state = group->captureViewportState();
        QVERIFY2(state.activeFullyVisible, qPrintable(QString("offset=%1 viewport=%2 tab=[%3,%4]").arg(state.offset)
            .arg(state.bounds.width()).arg(strip.contentTabRect(strip.currentIndex()).left())
            .arg(strip.contentTabRect(strip.currentIndex()).right())));
        if (shownFirst) QCOMPARE(w.content(ids[active]), content.data());
        else QVERIFY(w.content(ids[active]));
        QVERIFY(w.manager.model().validate());
    }

    // A wheel step or scrollbar press made after the window moved or
    // resized, before the strip reflows, is what the strip keeps.
    void directScrollInputWinsOverAQueuedReflow_data()
    {
        QTest::addColumn<bool>("scrollbar"); QTest::addColumn<bool>("resize");
        for (bool scrollbar : {false, true}) for (bool resize : {true, false})
            QTest::newRow(qPrintable(QString("%1-%2").arg(scrollbar ? "scrollbar" : "pixel-wheel", resize ? "resize" : "move")))
                << scrollbar << resize;
    }
    void directScrollInputWinsOverAQueuedReflow()
    {
        QFETCH(bool, scrollbar); QFETCH(bool, resize);
        Workspace w;
        const auto window = w.manager.createWindow(WindowKind::Workbench, {"Direct input", {1100, 680}});
        const auto ids = w.addTabs(window, 22);
        QVERIFY(w.manager.activateTab(ids.first()));
        auto* group = w.group(window, w.manager.model().groupForTab(ids.first())); QVERIFY(group);
        auto* view = w.view(window);
        auto* bar = group->tabBar();
        const auto& strip = bar->controller();
        // An earlier move must not count as a left-edge resize later.
        view->setPosition(view->position() + QPoint(40, 25)); settle();
        setOffset(group, 499); setOffset(group, 500); // shows the scrollbar
        QTRY_VERIFY(!strip.scrollbarHitRect().isEmpty());
        // Runs after the group has queued its reflow for the same signal.
        bool sent = false;
        const auto input = [&] {
            if (sent) return;
            sent = true;
            if (scrollbar) {
                const auto hit = strip.scrollbarHitRect();
                const auto point = bar->mapToScene(QPointF(hit.right() - 4, hit.center().y())).toPoint();
                QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, point);
                QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, point);
            } else wheel(view, bar->mapToScene(QPointF(strip.scrollViewport().center())), QPoint(0, -60));
        };
        const auto connection = resize ? connect(view, &QWindow::widthChanged, this, input)
                                       : connect(view, &QWindow::xChanged, this, input);
        if (resize) view->resize(view->width() - 120, view->height());
        else view->setPosition(view->position() + QPoint(60, 0));
        QTRY_VERIFY(sent);
        disconnect(connection);
        const int authored = strip.scrollOffset();
        QVERIFY(authored != 500);
        if (!scrollbar) QCOMPARE(authored, 560);
        settle(); QCOMPARE(strip.scrollOffset(), authored);
        QCOMPARE(w.manager.model().group(w.manager.model().groupForTab(ids.first()))->tabs.size(), 22);
    }

    // A group resized inside its window: its new edge decides as a window's would.
    void localResizePreservesTheVisibleAnchor_data()
    {
        QTest::addColumn<int>("direction"); QTest::addColumn<bool>("visible");
        for (int direction = 0; direction < 4; ++direction) for (bool visible : {false, true})
            QTest::newRow(qPrintable(QString("direction-%1-active-%2").arg(direction).arg(visible))) << direction << visible;
    }
    void localResizePreservesTheVisibleAnchor()
    {
        QFETCH(int, direction); QFETCH(bool, visible);
        LoneGroup lone(22); QVERIFY(lone.show());
        auto* group = lone.group;
        const int active = visible ? 8 : 0; group->setCurrentIndex(active, false); settle();
        const auto area = lone.strip().contentTabRect(active);
        const int viewport = group->captureViewportState().bounds.width();
        setOffset(group, !visible ? 500 : direction == 1 ? area.right() - viewport + 21 : area.left() - 20); settle();
        const auto old = group->captureViewportState(); QCOMPARE(old.activeFullyVisible, visible);
        const QRect areas[] = {{361, 20, 339, 300}, {20, 20, 339, 300}, {20, 171, 680, 149}, {20, 20, 680, 149}};
        lone.place(areas[direction]);
        const auto current = group->captureViewportState();
        if (direction >= 2) QCOMPARE(current.offset, old.offset);
        else if (visible) {
            const int candidate = old.offset + current.bounds.left() - old.bounds.left();
            QCOMPARE(current.offset, tab_reveal::offsetFrom(lone.strip(), active, candidate));
            QVERIFY(current.activeFullyVisible);
        } else {
            QCOMPARE(current.bounds.left() - current.offset, old.bounds.left() - old.offset);
            QVERIFY(!current.activeFullyVisible);
        }
        const int stable = current.offset; settle(); QCOMPARE(lone.strip().scrollOffset(), stable);
        QCOMPARE(group->count(), 22);
    }

    // While an edge is dragged the strips follow it in the same frame, and
    // where they stand depends on where the edge is, not on how it got there.
    void draggedEdgeCarriesTheStrips_data()
    {
        QTest::addColumn<bool>("divider");
        QTest::newRow("divider") << true;
#ifdef Q_OS_WIN
        QTest::newRow("window-left-edge") << false;
#endif
    }
    void draggedEdgeCarriesTheStrips()
    {
        QFETCH(bool, divider);
        Workspace w;
        const auto window = w.manager.createWindow(WindowKind::Workbench, {"Dragged edge", {1300, 680}});
        const auto left = w.addTabs(window, 12);
        auto* view = w.view(window); QVERIFY(view);
        QVERIFY(w.manager.execute("workspace.splitGroup.right", {}, window)); settle();
        const auto right = w.addTabs(window, 12);
        QVERIFY(w.manager.activateTab(left.at(6))); settle();
        QVERIFY(w.manager.activateTab(right.at(3))); settle();
        const std::array groups{w.group(window, w.manager.model().groupForTab(left.at(6))),
                                w.group(window, w.manager.model().groupForTab(right.at(3)))};
        QVERIFY(groups[0] && groups[1] && groups[0] != groups[1]);
        const auto place = [&](int side) {
            const auto* bar = groups[size_t(side)]->tabBar();
            const auto& strip = bar->controller();
            return qRound(bar->mapToScene(QPointF()).x()) + strip.tabOrigin().x()
                + strip.tabLayout().tabs.at(strip.currentIndex()).left();
        };
        auto* split = view->contentItem()->findChild<DockSurfaceItem*>()->findChild<SplitTreeItem*>(); QVERIFY(split);
        const auto grab = split->mapToScene(QPointF(split->dividerRect(w.manager.model().window(window)->central->id).center())).toPoint();
        const auto geometry = view->geometry();
        const auto native = [&](unsigned message) {
#ifdef Q_OS_WIN
            RECT area{}; const auto handle = HWND(view->winId());
            GetWindowRect(handle, &area);
            SendMessageW(handle, message, message == WM_SIZING ? WMSZ_LEFT : 0, message == WM_SIZING ? LPARAM(&area) : 0);
#else
            Q_UNUSED(message);
#endif
        };
        // Where each step left the tabs, by the edge's distance from its start.
        QHash<int, std::array<int, 2>> settled;
        std::array<int, 2> before{place(0), place(1)};
        const auto start = before;
        if (divider) QTest::mousePress(view, Qt::LeftButton, {}, grab);
        QVector<std::array<int, 2>> frames;
        connect(view, &QQuickWindow::beforeSynchronizing, this, [&] { frames.append({place(0), place(1)}); }, Qt::DirectConnection);
        const auto step = [&](int distance) {
            frames.clear();
            if (divider) QTest::mouseMove(view, grab + QPoint(distance, 0));
            else {
#ifdef Q_OS_WIN
                native(WM_SIZING);
#endif
                view->setGeometry(geometry.adjusted(distance, 0, 0, 0));
            }
            QTest::qWait(20);
        };
        int distance = 0;
        for (const int leg : {240, -240, 0}) {
            while (distance != leg) {
                distance += leg > distance ? 20 : -20;
                step(distance);
                const std::array now{place(0), place(1)};
                for (const auto& frame : std::as_const(frames)) for (size_t side = 0; side < 2; ++side)
                    QVERIFY2(frame[side] >= std::min(before[side], now[side]) && frame[side] <= std::max(before[side], now[side]),
                        qPrintable(QStringLiteral("side %1 at %2 drew %3 between %4 and %5").arg(side).arg(distance).arg(frame[side]).arg(before[side]).arg(now[side])));
                if (settled.contains(distance)) QCOMPARE(now, settled.value(distance));
                settled.insert(distance, now);
                before = now;
            }
        }
        QCOMPARE(before, start);
        disconnect(view, &QQuickWindow::beforeSynchronizing, this, nullptr);
        if (divider) QTest::mouseRelease(view, Qt::LeftButton, {}, grab);
#ifdef Q_OS_WIN
        else native(WM_EXITSIZEMOVE);
#endif
        settle();
        QCOMPARE((std::array{place(0), place(1)}), start);
    }

    // The strip's scrollbar is drawn over its tabs: neither hovering the
    // strip, which shows it, nor scrolling moves the page or changes the
    // current tab. The page stays below the strip at any width and takes the
    // strip's place while the strip is hidden.
    void theScrollbarOverlaysTheTabsWithoutMovingThePage()
    {
        LoneGroup lone(12, QStringLiteral("Long workspace tab %1"));
        lone.place(QRect(20, 20, 380, 240));
        QVERIFY(lone.show());
        auto* group = lone.group;
        QVERIFY(lone.strip().maximumScrollOffset() > 0);
        const auto strip = group->stripRect(), page = group->contentRect();
        QVERIFY(page.top() > strip.bottom());
        QTest::mouseMove(&lone.window, group->mapToScene(QPointF(strip.center())).toPoint());
        settle();
        QCOMPARE(group->stripRect(), strip); QCOMPARE(group->contentRect(), page);
        const int current = group->currentIndex();
        setOffset(group, lone.strip().maximumScrollOffset() / 2);
        settle();
        QVERIFY(lone.strip().scrollOffset() > 0);
        QCOMPARE(group->currentIndex(), current);
        QCOMPARE(group->contentRect(), page);
        for (const int width : {520, 280}) {
            lone.place(QRect(20, 20, width, 240));
            QVERIFY(group->contentRect().top() > group->stripRect().bottom());
        }
        group->setTabBarVisible(false); settle();
        QVERIFY(group->contentRect().top() < strip.bottom());
        group->setTabBarVisible(true); settle();
        QVERIFY(group->contentRect().top() > group->stripRect().bottom());
    }

    void underfilledStripNeverScrolls()
    {
        LoneGroup lone(3, QStringLiteral("%1")); lone.window.resize(940, 400); lone.place({450, 20, 460, 300}); QVERIFY(lone.show());
        for (const QRect area : {QRect(300, 20, 610, 300), QRect(500, 20, 410, 300), QRect(350, 20, 560, 300), QRect(550, 20, 360, 300)}) {
            lone.place(area);
            const auto& strip = lone.strip();
            QCOMPARE(strip.maximumScrollOffset(), 0); QCOMPARE(strip.scrollOffset(), 0);
            for (int index = 0; index < strip.count(); ++index) QVERIFY(strip.scrollViewport().contains(strip.tabRect(index)));
            setOffset(lone.group, 999999); QCOMPARE(strip.scrollOffset(), 0);
        }
    }

    // A shown active tab near the end moves only once the shrinking edge
    // reaches it, and only as far as needed.
    void activeTabMovesOnlyAfterTheShrinkingEdgeReachesIt()
    {
        LoneGroup lone(18); lone.window.resize(940, 400); lone.place({20, 20, 780, 300}); QVERIFY(lone.show());
        lone.group->setCurrentIndex(5, false); settle();
        const auto& strip = lone.strip();
        const auto active = strip.contentTabRect(5);
        constexpr int clearance = 40;
        setOffset(lone.group, active.right() - strip.scrollViewport().width() + clearance + 1); settle();
        const auto initial = lone.group->captureViewportState(); QVERIFY(initial.activeFullyVisible);
        for (const int shrink : {10, 25, 40, 45, 60, 90}) {
            lone.place({20, 20, 780 - shrink, 300});
            QCOMPARE(strip.scrollOffset(), initial.offset + std::max(0, shrink - clearance));
            QVERIFY(lone.group->captureViewportState().activeFullyVisible);
            QCOMPARE(strip.maximumScrollOffset(), std::max(0, contentWidth(strip) - strip.scrollViewport().width()));
        }
    }

    // The last active tab stays shown through resizes without the strip
    // growing trailing space, and a later wheel step is not undone.
    void lastActiveTabNeverAddsTrailingSpace()
    {
        LoneGroup lone(12); lone.window.resize(700, 320); lone.place({0, 0, 700, 320}); QVERIFY(lone.show());
        auto* group = lone.group;
        const auto& strip = lone.strip();
        group->setCurrentIndex(11); settle(); QVERIFY(group->captureViewportState().activeFullyVisible);
        const int natural = contentWidth(strip);
        const auto resize = [&](int width) {
            lone.window.resize(width, 320); QTRY_COMPARE(lone.window.width(), width); lone.place({0, 0, width, 320});
        };
        resize(340);
        QCOMPARE(strip.scrollOffset(), tab_reveal::offsetFrom(strip, 11, 0));
        QCOMPARE(contentWidth(strip), natural);
        for (const int width : {540, 380, 620, 340}) {
            resize(width);
            QVERIFY(group->captureViewportState().activeFullyVisible);
            QCOMPARE(contentWidth(strip), natural);
            QCOMPARE(strip.maximumScrollOffset(), std::max(0, natural - strip.scrollViewport().width()));
            QVERIFY(strip.scrollOffset() <= strip.maximumScrollOffset());
            QCOMPARE(group->count(), 12);
        }
        const int before = strip.scrollOffset();
        wheel(&lone.window, group->tabBar()->mapToScene(QPointF(strip.scrollViewport().center())), QPoint(0, 300));
        settle(); QCOMPARE(strip.scrollOffset(), std::max(0, before - 300));
    }
};

QTEST_MAIN(QuickTabViewportTest)
#include "quick_tab_viewport_test.moc"
