// SPDX-License-Identifier: MIT
// Phase 10.6, what a torn-out tab shows on its way across Quick windows
// (tab strip design 6, floating window design): the carrier keeps its page
// and hides over a strip or rail while the target paints the tab; the dock
// guides keep their target across their own gaps, follow a target window
// that changes under a still pointer, and let a strip take over; a save
// during the drag gets the layout from before it; keyboard focus stays in
// the carried page.
//
// State dimensions:
//   target   strip, rail on each edge, guides beside pinned or stacked groups
//   end      Escape, the cancel command, a drop, an API change
#include "quick_pointer.hpp"
#include "docking/dock_guides.hpp"
#include "quick/dock_guide_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "quick/window_chrome_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QStyleHints>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace window_system::quick;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

// A page that takes the keyboard and counts the keys it gets.
class Page final : public QQuickItem {
public:
    Page() { setActiveFocusOnTab(true); }
    int keys = 0;

protected:
    void keyPressEvent(QKeyEvent* event) override { ++keys; event->accept(); }
};

// Content declaring a small minimum, as a narrow tool page does.
QQuickItem* narrowContent()
{
    static auto* engine = new QQmlEngine(qApp);
    QQmlComponent component(engine);
    component.setData("import QtQuick\nimport QtQuick.Layouts\nItem { Layout.minimumWidth: 40; Layout.minimumHeight: 40 }", {});
    return qobject_cast<QQuickItem*>(component.create());
}

QVector<QRect> guideRects(const DropTarget& target)
{
    QVector<QRect> rects;
    for (const auto& guide : target.guides) rects.append(guide.rect);
    return rects;
}

// A source window whose tab "Moving" tears out, beside a target window.
struct Windows {
    explicit Windows(WindowKind targetKind = WindowKind::Workbench, QSize targetSize = {760, 520})
    {
        // A window coming forward would look again at the pointer's place.
        auto behavior = manager.behavior(); behavior.revealDuringDrag = false; manager.setBehavior(behavior);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new Page; });
        source = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Source"), QSize(380, 300)});
        moving = manager.addTab(source, named(QStringLiteral("Moving")));
        staying = manager.addTab(source, named(QStringLiteral("Staying")));
        manager.activateTab(moving);
        pane = manager.model().tab(moving)->activePane;
        target = manager.createWindow(targetKind, {QStringLiteral("Target"), targetSize},
                                      targetKind == WindowKind::Floating ? source : WindowId{});
    }
    bool show()
    {
        if (!QTest::qWaitFor([this] { return view(source) && view(target); })) return false;
        const auto origin = QGuiApplication::primaryScreen()->availableGeometry().topLeft() + QPoint(16, 16);
        view(source)->setPosition(origin + QPoint(0, 40));
        if (view(target)->windowStates() == Qt::WindowNoState) view(target)->setPosition(origin + QPoint(440, 0));
        if (!QTest::qWaitForWindowExposed(view(source)) || !QTest::qWaitForWindowExposed(view(target))) return false;
        pointer = std::make_unique<test::QuickPointer>(view(source));
        return QTest::qWaitFor([this] {
            for (const auto& group : manager.model().groups())
                if (group.location != GroupLocation::AutoHide && (!dock(group.windowId) || !dock(group.windowId)->group(group.id))) return false;
            return workspace.content(pane) != nullptr;
        });
    }
    [[nodiscard]] QQuickWindow* view(WindowId window) const { return workspace.window(window); }
    [[nodiscard]] DockSurfaceItem* dock(WindowId window) const
    {
        auto* quick = view(window);
        return quick ? quick->contentItem()->findChild<DockSurfaceItem*>() : nullptr;
    }
    [[nodiscard]] GroupItem* group(TabId tab) const
    {
        const auto* record = manager.model().group(manager.model().groupForTab(tab));
        return record ? dock(record->windowId)->group(record->id) : nullptr;
    }
    [[nodiscard]] QRect label(TabId tab) const
    {
        auto* view = group(tab);
        if (!view) return {};
        const auto& strip = view->tabBar()->controller();
        return strip.tabRect(strip.indexOf(tab)).translated(view->tabBar()->mapToGlobal(QPointF()).toPoint());
    }
    [[nodiscard]] WindowId holder() const { return manager.model().group(manager.model().groupForTab(moving))->windowId; }
    [[nodiscard]] QQuickWindow* carrier() const { return holder() != source ? view(holder()) : nullptr; }
    [[nodiscard]] QQuickItem* page() const { return workspace.content(pane); }
    // Presses Moving and leaves the source strip downward; true once it
    // tore out.
    bool tearOut()
    {
        const auto start = label(moving).center();
        pointer->press(start);
        pointer->move(start + QPoint(0, 120));
        return QTest::qWaitFor([this] { return carrier() != nullptr; });
    }
    [[nodiscard]] QPoint railPoint(Edge edge) const
    {
        const auto area = dock(target)->edgeBarRects().value(edge);
        return edge == Edge::Left || edge == Edge::Right ? QPoint(area.center().x(), area.top() + 8) : QPoint(area.left() + 8, area.center().y());
    }
    [[nodiscard]] QPoint beside() const { return view(target)->frameGeometry().topRight() + QPoint(200, 100); }
    [[nodiscard]] QVector<DockGuide> guidesOver(QRect group) const
    {
        const auto* surface = dock(target);
        return dockGuides(surface->globalRect(), group, true, surface->dockStrips(), surface->edgeBarRects());
    }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId source, target;
    TabId moving, staying;
    PaneId pane;
    std::unique_ptr<test::QuickPointer> pointer;
};

Placement inward(Edge side)
{
    return side == Edge::Left ? Placement::Right : side == Edge::Right ? Placement::Left : side == Edge::Top ? Placement::Bottom : Placement::Top;
}

void addEdgeRows()
{
    QTest::addColumn<int>("edgeValue");
    for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
        QTest::newRow(qPrintable(QStringLiteral("edge-%1").arg(int(edge)))) << int(edge);
}

} // namespace

class QuickDragPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // Whatever saves during a drag gets the layout from before the tear-out,
    // never the carrier; Escape and the cancel command put it back, a drop
    // or a change through the API ends the drag and the layout is the new
    // one.
    void aSaveDuringADragKeepsTheCommittedLayout_data()
    {
        QTest::addColumn<QString>("end");
        for (const auto* end : {"escape", "command", "drop", "api"}) QTest::newRow(end) << QString::fromLatin1(end);
    }
    void aSaveDuringADragKeepsTheCommittedLayout()
    {
        QFETCH(QString, end);
        Windows w;
        const auto central = w.manager.addTab(w.target, named(QStringLiteral("Central")));
        const auto side = w.manager.addTab(w.target, named(QStringLiteral("Side")));
        QVERIFY(w.manager.moveTabToEdge(side, Edge::Left));
        QVERIFY(w.show());
        const QPointer<QQuickItem> page = w.page();
        const auto committed = w.manager.saveLayout();
        QVector<QJsonObject> saves;
        connect(&w.manager, &WindowManager::layoutChanged, this, [&] { saves.append(w.manager.saveLayout()); });
        QVERIFY(w.tearOut());
        const auto carrierId = w.holder();
        const auto point = w.railPoint(Edge::Left);
        w.pointer->move(point);
        QTRY_COMPARE(w.carrier()->opacity(), 0.0);
        QVERIFY(!saves.isEmpty());
        for (const auto& save : saves) QCOMPARE(save, committed);
        QCOMPARE(w.manager.saveLayout(), committed);

        if (end == QLatin1String("escape")) w.pointer->escape();
        else if (end == QLatin1String("command")) {
            QVERIFY(w.manager.execute(QStringLiteral("window.drag.cancel"), {}, w.source));
            w.pointer->release(point);
        } else if (end == QLatin1String("api")) {
            QVERIFY(w.manager.moveTab(w.moving, w.manager.model().groupForTab(central)));
            w.pointer->release(point);
        } else w.pointer->release(point);
        QTRY_VERIFY(!w.manager.model().window(carrierId));
        const auto completed = w.manager.saveLayout();
        if (end == QLatin1String("escape") || end == QLatin1String("command")) {
            QCOMPARE(completed.value("model"), committed.value("model"));
        } else {
            const auto* group = w.manager.model().group(w.manager.model().groupForTab(w.moving));
            QCOMPARE(group->windowId, w.target);
            QCOMPARE(group->location, end == QLatin1String("drop") ? GroupLocation::AutoHide : GroupLocation::Central);
            QVERIFY(completed.value("model") != committed.value("model"));
        }
        QCOMPARE(saves.back(), completed);
        for (const auto& save : saves) QVERIFY(save == committed || save == completed);
        QCOMPARE(w.page(), page.data());
        QVERIFY(w.manager.model().validate());
    }

    // Over another window's strip the carrier keeps its window and its page
    // but hides; the target paints the tab and opens a gap, and nothing in
    // the model changes. Off the strip the carrier shows again. Dropped, the
    // tab joins the strip with its page and the carrier closes unseen.
    void aTabOverAStripKeepsItsCarrierAndPage_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("workbench") << false;
        QTest::newRow("floating") << true;
    }
    void aTabOverAStripKeepsItsCarrierAndPage()
    {
        QFETCH(bool, floating);
        Windows w(floating ? WindowKind::Floating : WindowKind::Workbench);
        const auto a = w.manager.addTab(w.target, named(QStringLiteral("First")));
        const auto b = w.manager.addTab(w.target, named(QStringLiteral("Second")));
        QVERIFY(w.show());
        const QPointer<QQuickItem> page = w.page();
        const auto committed = w.manager.saveLayout();
        QVERIFY(w.tearOut());
        QPointer<QQuickWindow> carrier = w.carrier();
        auto* target = w.group(a);
        const auto second = w.label(b);
        const QPoint point(second.left() + 2, second.center().y());
        const auto model = w.manager.model().toJson();
        w.pointer->move(point);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QCOMPARE(w.carrier(), carrier.data());
        QVERIFY(!target->incomingRectGlobal().isEmpty());
        const auto gap = target->insertionPreviewRectGlobal();
        QVERIFY(!gap.isEmpty());
        QTRY_COMPARE(w.label(b).left(), second.left() + gap.width());
        QCOMPARE(w.page(), page.data()); QCOMPARE(page->window(), carrier.data());
        QCOMPARE(w.manager.model().toJson(), model);
        QCOMPARE(target->count(), 2);
        QCOMPARE(w.manager.saveLayout(), committed);

        w.pointer->move(w.beside());
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(target->incomingRectGlobal().isEmpty());
        QVERIFY(target->insertionPreviewRectGlobal().isEmpty());
        QCOMPARE(w.carrier(), carrier.data());

        w.pointer->move(point);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        // The gap's place: the carried label's edges decide it.
        auto order = QVector<TabId>{a, b};
        order.insert(target->tabBar()->controller().dropIndex(), w.moving);
        QVector<qreal> shown;
        connect(carrier, &QWindow::opacityChanged, this, [&](qreal opacity) { shown.append(opacity); });
        w.pointer->release(point);
        QTRY_COMPARE(w.manager.model().group(w.manager.model().groupForTab(a))->tabs, order);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!carrier);
        QVERIFY(!shown.contains(1.0));
        QCOMPARE(w.page(), page.data()); QCOMPARE(page->window(), w.view(w.target));
        QTRY_VERIFY(w.group(a)->insertionPreviewRectGlobal().isEmpty());
        QVERIFY(w.group(a)->incomingRectGlobal().isEmpty());
        QVERIFY(w.manager.model().validate());
    }

    // A pinned group's cross reaches over its neighbour. Crossing the blank
    // between its guides keeps the cross, so its inward arm still docks
    // beside it; once the pointer leaves the cross for the neighbour, that
    // group's guides take over.
    void theGuidesHoldTheirTargetAcrossGapsAndNeighbours_data()
    {
        QTest::addColumn<int>("edgeValue"); QTest::addColumn<bool>("leave");
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            for (const bool leave : {false, true})
                QTest::newRow(qPrintable(QStringLiteral("edge-%1-leave-%2").arg(int(edge)).arg(leave))) << int(edge) << leave;
    }
    void theGuidesHoldTheirTargetAcrossGapsAndNeighbours()
    {
        QFETCH(int, edgeValue); QFETCH(bool, leave);
        const auto side = Edge(edgeValue);
        Windows w(WindowKind::Workbench, {780, 560});
        // The pinned group is narrower than its cross.
        w.workspace.setContentFactory([](const TabOptions&, PaneId) { return narrowContent(); });
        const auto central = w.manager.addTab(w.target, named(QStringLiteral("Central")));
        const auto pinned = w.manager.addTab(w.target, named(QStringLiteral("Pinned")));
        QVERIFY(w.manager.moveTabToEdge(pinned, side, true));
        const auto pinnedGroup = w.manager.model().groupForTab(pinned), centralGroup = w.manager.model().groupForTab(central);
        QVERIFY(w.manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", pinnedGroup}, {"extent", 100}}, w.target));
        QVERIFY(w.show());
        const QPointer<QQuickItem> page = w.page();
        QVERIFY(w.tearOut());
        auto* dock = w.dock(w.target);
        QTRY_VERIFY(!dock->groupRects().value(pinnedGroup).isEmpty());
        const auto groupRect = dock->groupRects().value(pinnedGroup);
        w.pointer->move(groupRect.center());
        QRect center, arm, cross;
        for (const auto& guide : w.guidesOver(groupRect)) if (!guide.toEdge) {
            cross = cross.united(guide.rect);
            if (guide.placement == Placement::Center) center = guide.rect;
            if (guide.placement == inward(side)) arm = guide.rect;
        }
        QVERIFY(!center.isEmpty()); QVERIFY(!arm.isEmpty());
        QVERIFY2(dock->groupRects().value(centralGroup).contains(arm.center()), "The inward arm lies over the neighbouring group");
        QPoint gap;
        if (side == Edge::Left) gap = {center.right() + 2, center.center().y()};
        if (side == Edge::Right) gap = {center.left() - 2, center.center().y()};
        if (side == Edge::Top) gap = {center.center().x(), center.bottom() + 2};
        if (side == Edge::Bottom) gap = {center.center().x(), center.top() - 2};
        QVERIFY(cross.contains(gap));
        for (const auto& guide : w.guidesOver(groupRect)) if (!guide.toEdge) QVERIFY(!guide.rect.contains(gap));
        // Straight onto the guides, as the Widgets case: a slower path over
        // the neighbour's strip would hand the drag to that strip.
        w.pointer->jump(center.center()); w.pointer->jump(gap); w.pointer->jump(arm.center());
        auto destination = arm.center();
        if (leave) {
            const auto centralRect = dock->groupRects().value(centralGroup);
            QVERIFY(!cross.contains(centralRect.center()));
            w.pointer->move(centralRect.center());
            for (const auto& guide : w.guidesOver(centralRect))
                if (!guide.toEdge && guide.placement == Placement::Center) destination = guide.rect.center();
            w.pointer->move(destination);
        }
        w.pointer->release(destination);
        QTRY_COMPARE(w.holder(), w.target);
        const auto resultId = w.manager.model().groupForTab(w.moving);
        const auto* result = w.manager.model().group(resultId);
        if (leave) QCOMPARE(resultId, centralGroup);
        else {
            QCOMPARE(result->location, GroupLocation::Pinned); QCOMPARE(result->edge, side);
            QVERIFY(resultId != pinnedGroup); QCOMPARE(w.manager.model().groupForTab(pinned), pinnedGroup);
        }
        QCOMPARE(w.page(), page.data());
        QVERIFY(w.manager.model().validate());
    }

    // Over a strip the guides go, and the places their arms had take
    // nothing: released there, over the neighbour, the tab stays torn out.
    void aStripTakesOverFromTheGuides_data() { addEdgeRows(); }
    void aStripTakesOverFromTheGuides()
    {
        QFETCH(int, edgeValue);
        const auto side = Edge(edgeValue);
        Windows w(WindowKind::Workbench, {780, 560});
        // The pinned group is narrower than its cross.
        w.workspace.setContentFactory([](const TabOptions&, PaneId) { return narrowContent(); });
        const auto central = w.manager.addTab(w.target, named(QStringLiteral("Central")));
        const auto pinned = w.manager.addTab(w.target, named(QStringLiteral("Pinned")));
        QVERIFY(w.manager.moveTabToEdge(pinned, side, true));
        const auto pinnedGroup = w.manager.model().groupForTab(pinned), centralGroup = w.manager.model().groupForTab(central);
        QVERIFY(w.manager.execute(QStringLiteral("layout.setEdgeExtent"), {{"group", pinnedGroup}, {"extent", 100}}, w.target));
        QVERIFY(w.show());
        const QPointer<QQuickItem> page = w.page();
        QVERIFY(w.tearOut());
        const auto carrierId = w.holder();
        auto* dock = w.dock(w.target);
        QTRY_VERIFY(!dock->tabBarRects().value(pinnedGroup).isEmpty());
        w.pointer->move(dock->tabBarRects().value(pinnedGroup).center());
        QTRY_COMPARE(w.carrier()->opacity(), 0.0);
        auto* overlay = dock->findChild<DockGuideItem*>();
        QVERIFY(overlay); QVERIFY(overlay->target().guides.isEmpty());
        QPoint stale;
        for (const auto& guide : w.guidesOver(dock->groupRects().value(pinnedGroup)))
            if (!guide.toEdge && guide.placement == inward(side)) stale = guide.rect.center();
        QVERIFY(!stale.isNull());
        QVERIFY(dock->groupRects().value(centralGroup).contains(stale));
        for (const auto& guide : w.guidesOver(dock->groupRects().value(centralGroup))) QVERIFY(!guide.rect.contains(stale));
        w.pointer->move(stale);
        w.pointer->release(stale);
        QTest::qWait(50);
        QCOMPARE(w.holder(), carrierId);
        QCOMPARE(w.manager.model().window(carrierId)->kind, WindowKind::Floating);
        QCOMPARE(w.manager.model().group(pinnedGroup)->tabs, QVector<TabId>{pinned});
        QCOMPARE(w.manager.model().group(centralGroup)->tabs, QVector<TabId>{central});
        QCOMPARE(w.page(), page.data()); QCOMPARE(page->window(), w.view(carrierId));
        QVERIFY(w.manager.model().validate());
    }

    // Beside two stacked groups the side guides sit in the window's own
    // side band, clear of every strip, and dock the tab to that side,
    // pinned or auto-hidden.
    void sideGuidesBesideStackedGroupsDockThere_data()
    {
        QTest::addColumn<int>("edgeValue"); QTest::addColumn<bool>("pinned");
        for (const auto edge : {Edge::Left, Edge::Right}) for (const bool pinned : {false, true})
            QTest::newRow(qPrintable(QStringLiteral("side-%1-pinned-%2").arg(int(edge)).arg(pinned))) << int(edge) << pinned;
    }
    void sideGuidesBesideStackedGroupsDockThere()
    {
        QFETCH(int, edgeValue); QFETCH(bool, pinned);
        const auto side = Edge(edgeValue);
        Windows w(WindowKind::Workbench, {700, 450});
        const auto top = w.manager.addTab(w.target, named(QStringLiteral("Top")));
        const auto bottom = w.manager.addTab(w.target, named(QStringLiteral("Bottom")));
        QVERIFY(w.manager.moveTab(bottom, w.manager.model().groupForTab(top), Placement::Bottom));
        QVERIFY(w.show());
        const QPointer<QQuickItem> page = w.page();
        QVERIFY(w.tearOut());
        auto* dock = w.dock(w.target);
        const auto bounds = dock->globalRect();
        QPoint point;
        for (const auto& guide : w.guidesOver(dock->groupRects().value(w.manager.model().groupForTab(top))))
            if (guide.toEdge && guide.edge == side && guide.pinned == pinned) {
                point = guide.rect.center();
                if (side == Edge::Left) QVERIFY(guide.rect.right() < bounds.left() + 70);
                else QVERIFY(guide.rect.left() > bounds.right() - 70);
                for (const auto& strip : dock->dockStrips()) QVERIFY(!guide.rect.intersects(strip.rect));
            }
        QVERIFY(!point.isNull());
        w.pointer->move(point);
        w.pointer->release(point);
        QTRY_COMPARE(w.holder(), w.target);
        const auto* group = w.manager.model().group(w.manager.model().groupForTab(w.moving));
        QCOMPARE(group->edge, side);
        QCOMPARE(group->location, pinned ? GroupLocation::Pinned : GroupLocation::AutoHide);
        QCOMPARE(w.page(), page.data());
        QVERIFY(w.manager.model().validate());
    }

    // A target window that moves, resizes, maximizes or restores under a
    // still pointer gets guides for its new layout at once, and a side
    // guide there docks the tab.
    void theGuidesFollowATargetWindowThatChanges_data()
    {
        QTest::addColumn<bool>("floating"); QTest::addColumn<QString>("change");
        for (const bool floating : {false, true}) for (const auto* change : {"move", "resize", "maximize", "restore"})
            QTest::newRow(qPrintable(QStringLiteral("floating-%1-%2").arg(floating).arg(QLatin1String(change))))
                << floating << QString::fromLatin1(change);
    }
    void theGuidesFollowATargetWindowThatChanges()
    {
        QFETCH(bool, floating); QFETCH(QString, change);
        Windows w(floating ? WindowKind::Floating : WindowKind::Workbench, {640, 420});
        w.manager.addTab(w.target, named(QStringLiteral("Target")));
        QVERIFY(w.show());
        auto* view = w.view(w.target);
        if (change == QLatin1String("restore")) { view->showMaximized(); QTRY_VERIFY(view->windowStates() & Qt::WindowMaximized); }
        const QPointer<QQuickItem> page = w.page();
        QVERIFY(w.tearOut());
        auto* dock = w.dock(w.target);
        const auto hover = dock->centralRectGlobal().center() + QPoint(50, 0);
        w.pointer->move(hover);
        auto* overlay = dock->findChild<DockGuideItem*>();
        QVERIFY(overlay);
        QTRY_VERIFY(!overlay->target().guides.isEmpty());
        const auto before = guideRects(overlay->target());
        const auto bounds = dock->globalRect();
        if (change == QLatin1String("move")) view->setPosition(view->position() + QPoint(60, 40));
        else if (change == QLatin1String("resize")) view->resize(view->size() + QSize(160, 80));
        else if (change == QLatin1String("maximize")) view->showMaximized();
        else view->showNormal();
        QTRY_VERIFY(dock->globalRect() != bounds);
        // No pointer event follows: the guides shown are those of the new
        // layout under the same point.
        const auto fresh = [&] {
            DropQuery query; query.global = hover; query.edgeThickness = w.manager.interfaceTheme().metrics.edgeThickness;
            return guideRects(dropTargetAt(*dock, w.manager.model(), query));
        };
        QTRY_COMPARE(guideRects(overlay->target()), fresh());
        QVERIFY(guideRects(overlay->target()) != before);
        const auto drop = [&] {
            for (const auto& guide : w.guidesOver(dock->centralRectGlobal()))
                if (guide.toEdge && !guide.pinned && guide.edge == (floating ? Edge::Right : Edge::Left)) return guide.rect.center();
            return QPoint();
        }();
        QVERIFY(!drop.isNull());
        w.pointer->move(drop);
        w.pointer->release(drop);
        QTRY_COMPARE(w.holder(), w.target);
        const auto* group = w.manager.model().group(w.manager.model().groupForTab(w.moving));
        QCOMPARE(group->edge, floating ? Edge::Right : Edge::Left);
        QCOMPARE(group->location, GroupLocation::AutoHide);
        QCOMPARE(w.page(), page.data());
        QTRY_VERIFY(overlay->target().guides.isEmpty());
        QVERIFY(w.manager.model().validate());
    }

    // A sticky tab on its own row tears out only past both rows. Over
    // another strip its carrier hides and the strip paints it, the saved
    // layout and the tab's stickiness unchanged, as often as it comes back;
    // Escape restores the layout.
    void aStickyTabTearsOutOnlyPastBothRows_data()
    {
        QTest::addColumn<bool>("bottom"); QTest::addColumn<int>("rows");
        for (const bool bottom : {false, true}) for (int rows = 0; rows < 3; ++rows)
            QTest::newRow(qPrintable(QStringLiteral("%1-rows-%2").arg(bottom ? "bottom" : "top").arg(rows))) << bottom << rows;
    }
    void aStickyTabTearsOutOnlyPastBothRows()
    {
        QFETCH(bool, bottom); QFETCH(int, rows);
        Windows w(WindowKind::Workbench, {560, 300});
        auto appearance = w.manager.tabAppearance();
        appearance.stickyTabsOnSeparateRow = true;
        appearance.centralPlacement = bottom ? TabBarPlacement::Bottom : TabBarPlacement::Top;
        appearance.multiline = rows != 0; appearance.wheelExpandRows = rows == 2;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QVERIFY(w.manager.setTabSticky(w.moving, true));
        const auto targetTab = w.manager.addTab(w.target, named(QStringLiteral("Target")));
        QVERIFY(w.show());
        // The sticky tab has a row of its own.
        QTRY_VERIFY(w.label(w.staying).top() != w.label(w.moving).top());
        const QPointer<QQuickItem> page = w.page();
        const auto start = w.label(w.moving).center();
        w.pointer->press(start);
        const auto committed = w.manager.saveLayout();
        w.pointer->move(start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 3, 0));
        // Onto the other row: still in the strip.
        w.pointer->move(QPoint(start.x(), w.label(w.staying).center().y()));
        QCOMPARE(w.manager.model().windows().size(), 2);
        const auto strip = w.group(w.staying)->stripRectGlobal();
        const int beyond = 2 * w.group(w.staying)->tabBar()->controller().metrics().rowHeight;
        const QPoint outside(start.x(), bottom ? strip.top() - beyond : strip.bottom() + beyond);
        w.pointer->move(outside);
        QTRY_VERIFY(w.carrier());
        QPointer<QQuickWindow> carrier = w.carrier();
        const auto point = w.label(targetTab).center();
        for (int visit = 0; visit < 2; ++visit) {
            w.pointer->move(point);
            QTRY_COMPARE(carrier->opacity(), 0.0);
            QVERIFY(!w.group(targetTab)->incomingRectGlobal().isEmpty());
            QCOMPARE(w.carrier(), carrier.data());
            QCOMPARE(w.page(), page.data()); QCOMPARE(page->window(), carrier.data());
            QCOMPARE(w.manager.saveLayout(), committed);
            QVERIFY(w.manager.isTabSticky(w.moving));
            w.pointer->move(outside);
            QTRY_COMPARE(carrier->opacity(), 1.0);
        }
        w.pointer->escape();
        QTRY_COMPARE(w.holder(), w.source);
        QCOMPARE(w.manager.saveLayout(), committed);
        QCOMPARE(w.page(), page.data());
        QVERIFY(w.manager.isTabSticky(w.moving));
        QVERIFY(w.manager.model().validate());
    }

    // Over a rail the carrier hides and the rail shows the tab as a checked
    // button, its gap as long as that button; the carried page keeps the
    // keyboard throughout, over a strip or off the window too. Escape puts
    // the layout back and clears the rail.
    void aRailTargetKeepsTheCarriedPageFocused_data() { addEdgeRows(); }
    void aRailTargetKeepsTheCarriedPageFocused()
    {
        QFETCH(int, edgeValue);
        const auto edge = Edge(edgeValue);
        Windows w(WindowKind::Workbench, {700, 450});
        const auto a = w.manager.addTab(w.target, named(QStringLiteral("Railed")));
        const auto b = w.manager.addTab(w.target, named(QStringLiteral("Second")));
        const auto central = w.manager.addTab(w.target, named(QStringLiteral("Central")));
        QVERIFY(w.manager.moveTabToEdge(a, edge)); QVERIFY(w.manager.moveTabToEdge(b, edge));
        QVERIFY(w.show());
        auto* page = static_cast<Page*>(w.page());
        const auto before = w.manager.model().toJson();
        const auto committed = w.manager.saveLayout();
        QVERIFY(w.tearOut());
        QPointer<QQuickWindow> carrier = w.carrier();
        carrier->requestActivate();
        page->forceActiveFocus();
        QTRY_VERIFY(page->hasActiveFocus());
        auto* dock = w.dock(w.target);
        const auto point = w.railPoint(edge);
        w.pointer->move(point);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        const auto gap = dock->railInsertionRectGlobal(edge);
        QVERIFY(!gap.isEmpty());
        const bool vertical = edge == Edge::Left || edge == Edge::Right;
        QCOMPARE(vertical ? gap.height() : gap.width(), dock->railExtent(edge, {w.moving}));
        QCOMPARE(w.page(), page); QCOMPARE(page->window(), carrier.data());
        QVERIFY(page->hasActiveFocus());
        QCOMPARE(w.manager.saveLayout(), committed);

        w.pointer->move(w.beside());
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(dock->railInsertionRectGlobal(edge).isEmpty());
        QVERIFY(page->hasActiveFocus());
        w.pointer->move(w.label(central).center());
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QVERIFY(page->hasActiveFocus());
        w.pointer->move(point);
        QTRY_VERIFY(!dock->railInsertionRectGlobal(edge).isEmpty());
        w.pointer->escape();
        QTRY_COMPARE(w.manager.model().toJson(), before);
        QCOMPARE(w.page(), page);
        QTRY_VERIFY(dock->railInsertionRectGlobal(edge).isEmpty());
        QVERIFY(w.manager.model().validate());
    }

    // A floating window carried by its title over a rail and off again
    // keeps its page's keyboard focus; afterwards, cancelled or released,
    // the page still takes keys, the model is unchanged, and Escape puts the
    // window back where it was.
    void aWindowCarriedByItsTitleKeepsItsFocus_data()
    {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("cancel") << true;
        QTest::newRow("release") << false;
    }
    void aWindowCarriedByItsTitleKeepsItsFocus()
    {
        QFETCH(bool, cancel);
        Windows w(WindowKind::Workbench, {700, 450});
        const auto side = w.manager.addTab(w.target, named(QStringLiteral("Side")));
        QVERIFY(w.manager.moveTabToEdge(side, Edge::Left));
        const auto floating = w.manager.createWindow(WindowKind::Floating, {QStringLiteral("Carrier"), QSize(420, 300)}, w.source);
        const auto tab = w.manager.addTab(floating, named(QStringLiteral("Keyboard")));
        QVERIFY(w.show());
        QTRY_VERIFY(w.view(floating));
        auto* carrier = w.view(floating);
        carrier->setPosition(w.view(w.target)->position() + QPoint(260, 120));
        QVERIFY(QTest::qWaitForWindowExposed(carrier));
        const auto pane = w.manager.model().tab(tab)->activePane;
        QTRY_VERIFY(w.workspace.content(pane));
        auto* page = static_cast<Page*>(w.workspace.content(pane));
        carrier->requestActivate();
        page->forceActiveFocus();
        QTRY_VERIFY(page->hasActiveFocus());
        const auto model = w.manager.model().toJson();
        const auto position = carrier->position();
        test::QuickPointer pointer(carrier);
        const auto title = carrier->mapToGlobal(QPoint(carrier->width() / 2, WindowChromeItem::rowHeight() / 2));
        pointer.press(title);
        pointer.move(title + QPoint(60, 40));
        QTRY_VERIFY(carrier->position() != position);
        const auto rail = w.railPoint(Edge::Left);
        pointer.move(rail);
        QTRY_COMPARE(carrier->opacity(), 0.0);
        QVERIFY(page->hasActiveFocus());
        const auto outside = w.beside();
        pointer.move(outside);
        QTRY_COMPARE(carrier->opacity(), 1.0);
        QVERIFY(page->hasActiveFocus());
        if (cancel) pointer.escape(); else pointer.release(outside);
        QTRY_VERIFY(page->hasActiveFocus());
        QCOMPARE(carrier->opacity(), 1.0);
        QCOMPARE(w.workspace.content(pane), page);
        QCOMPARE(w.manager.model().toJson(), model);
        if (cancel) QTRY_COMPARE(carrier->position(), position);
        const int keys = page->keys;
        QTest::keyClick(carrier, Qt::Key_X);
        QCOMPARE(page->keys, keys + 1);
    }
};

QTEST_MAIN(QuickDragPresentationTest)
#include "quick_drag_presentation_test.moc"
