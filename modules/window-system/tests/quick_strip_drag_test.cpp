// SPDX-License-Identifier: MIT
// Phase 10.6, a tab dragged from its own strip or rail in a Quick window
// (tab strip design 6): it stays in the strip, with the layout and the page
// untouched, until it leaves; it then tears out into a carrier that keeps
// its page, and Escape puts everything back. The source keeps its scroll
// position through all of it, and the wheel scrolls the strip under the
// pointer. The manager may go away from its own notifications meanwhile.
//
// State dimensions:
//   strip    central, pinned on each edge, auto-hide rail on each edge
//   phase    lifted in the strip, torn out, back over the strip, cancelled
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "tab_reveal.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStyleHints>
#include <QTest>
#include <QWheelEvent>
#include <memory>

using namespace window_system;
using namespace window_system::quick;

namespace {
enum class StripKind { Central, Pinned, AutoHide };

void addStripRows()
{
    QTest::addColumn<int>("kindValue"); QTest::addColumn<int>("edgeValue");
    QTest::newRow("central") << int(StripKind::Central) << int(Edge::Top);
    for (int edge = 0; edge < 4; ++edge) {
        QTest::newRow(qPrintable(QStringLiteral("pinned-%1").arg(edge))) << int(StripKind::Pinned) << edge;
        QTest::newRow(qPrintable(QStringLiteral("auto-hide-%1").arg(edge))) << int(StripKind::AutoHide) << edge;
    }
}

QRect globalRect(const QQuickItem* item) { return QRect(item->mapToGlobal(QPointF()).toPoint(), item->size().toSize()); }

// Mouse input through one Quick window, which keeps the mouse for the
// whole drag, as a real press does. Qt warns about points off the window.
struct Pointer {
    explicit Pointer(QQuickWindow* window) : window(window) {}
    void allow(QPoint global) const
    {
        if (!QRect(QPoint(), window->size()).contains(window->mapFromGlobal(global)))
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("occurs outside target window")));
    }
    void press(QPoint global) { last = global; QTest::mousePress(window, Qt::LeftButton, {}, window->mapFromGlobal(global)); }
    // In steps, as a hand moves.
    void move(QPoint global)
    {
        const auto from = last;
        for (int step = 1; step <= 8; ++step) {
            const auto point = from + (global - from) * step / 8;
            allow(point);
            QTest::mouseMove(window, window->mapFromGlobal(point));
        }
        last = global;
    }
    // At once, as a quick flick.
    void jump(QPoint global) { allow(global); QTest::mouseMove(window, window->mapFromGlobal(global)); last = global; }
    void release(QPoint global) { allow(global); QTest::mouseRelease(window, Qt::LeftButton, {}, window->mapFromGlobal(global)); last = global; }
    // The release after Escape only ends the press.
    void escape()
    {
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(window->width() / 2, window->height() / 2));
    }
    void wheel(QPoint pixel, QPoint angle)
    {
        const QPointF local(window->mapFromGlobal(last));
        QWheelEvent event(local, QPointF(last), pixel, angle, Qt::LeftButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        event.ignore();
        QCoreApplication::sendEvent(window, &event);
        QVERIFY(event.isAccepted());
    }

    QQuickWindow* window;
    QPoint last;
};

// One window whose tabs A, B, C (or 18 long ones) sit in the central
// strip, in a group pinned to an edge, or on an edge's rail.
struct Fixture {
    Fixture(StripKind kind, Edge edge, int count = 3) : kind(kind), edge(edge)
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        id = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Strip drag"), QSize(760, 460)});
        if (kind != StripKind::Central) manager.addTab(id, {QStringLiteral("Central"), QStringLiteral("test"), {}});
        for (int index = 0; index < count; ++index) {
            const auto title = count == 3 ? QString(QChar('A' + index)) : QStringLiteral("Long label %1").arg(index);
            tabs << manager.addTab(id, {title, QStringLiteral("test"), {}});
        }
        if (kind != StripKind::Central) {
            ready = manager.moveTabToEdge(tabs[0], edge, kind == StripKind::Pinned);
            for (int index = 1; index < tabs.size(); ++index)
                ready = ready && manager.moveTab(tabs[index], manager.model().groupForTab(tabs[0]));
        }
        sourceGroup = manager.model().groupForTab(tabs[0]);
    }
    bool show()
    {
        if (!ready || !QTest::qWaitFor([this] { return view(); }) || !QTest::qWaitForWindowExposed(view())) return false;
        dock = view()->contentItem()->findChild<DockSurfaceItem*>();
        pointer = std::make_unique<Pointer>(view());
        const bool shown = dock && QTest::qWaitFor([this] {
            if (kind == StripKind::AutoHide) return rail() && rail()->buttons().size() == tabs.size();
            return dock->group(sourceGroup) && dock->group(sourceGroup)->count() == tabs.size();
        });
        // Offsets are read right after each step; interpolation has its own
        // suite (quick-tab-viewport).
        if (shown) for (auto* group : dock->findChildren<GroupItem*>()) group->tabBar()->setSmoothScrolling(false);
        return shown;
    }
    [[nodiscard]] QQuickWindow* view() const { return workspace.window(id); }
    [[nodiscard]] bool vertical() const { return kind == StripKind::AutoHide && (edge == Edge::Left || edge == Edge::Right); }
    [[nodiscard]] QPoint along(int distance) const { return vertical() ? QPoint(0, distance) : QPoint(distance, 0); }
    [[nodiscard]] RailItem* rail() const { return dock->rail(edge); }
    [[nodiscard]] GroupItem* source() const { return dock->group(sourceGroup); }
    [[nodiscard]] const TabStripController& strip() const { return source()->tabBar()->controller(); }
    [[nodiscard]] RailButtonItem* button(TabId tab) const
    {
        for (auto* button : rail()->buttons()) if (button->tab() == tab) return button;
        return nullptr;
    }
    [[nodiscard]] QRect labelRect(TabId tab) const
    {
        if (kind == StripKind::AutoHide) { auto* item = button(tab); return item && item->isVisible() ? globalRect(item) : QRect(); }
        auto* group = dock->group(manager.model().groupForTab(tab));
        if (!group) return {};
        const int index = group->tabBar()->controller().indexOf(tab);
        if (index < 0) return {};
        return group->tabBar()->controller().tabRect(index).translated(group->tabBar()->mapToGlobal(QPointF()).toPoint());
    }
    [[nodiscard]] QRect viewportRect() const
    {
        if (kind == StripKind::AutoHide) return rail()->viewportRectGlobal();
        auto* bar = source()->tabBar();
        const auto viewport = bar->controller().scrollViewport();
        return QRect(bar->mapToGlobal(QPointF(viewport.topLeft())).toPoint(), viewport.size());
    }
    [[nodiscard]] QRect stripRect() const { return kind == StripKind::AutoHide ? globalRect(rail()) : source()->stripRectGlobal(); }
    [[nodiscard]] QRect gap() const
    {
        return kind == StripKind::AutoHide ? dock->railInsertionRectGlobal(edge) : source()->insertionPreviewRectGlobal();
    }
    [[nodiscard]] int offset() const { return kind == StripKind::AutoHide ? rail()->scrollOffset() : strip().scrollOffset(); }
    [[nodiscard]] int maximum() const { return kind == StripKind::AutoHide ? rail()->maximumOffset() : strip().maximumScrollOffset(); }
    void setOffset(int value)
    {
        if (kind == StripKind::AutoHide) rail()->restoreScrollOffset(value);
        else source()->tabBar()->edit([&] { source()->tabBar()->controller().setScrollOffset(value); });
    }
    // Where a rebuilt strip settles from `original`: the same offset, or the
    // least scrolling that shows a partly hidden active tab in full (tab
    // strip design 3.5).
    [[nodiscard]] int restoredFrom(int original) const
    {
        return kind == StripKind::AutoHide ? std::min(original, maximum()) : tab_reveal::offsetFrom(strip(), strip().currentIndex(), original);
    }
    [[nodiscard]] QPoint endpoint(bool last) const
    {
        const auto viewport = viewportRect();
        return vertical() ? QPoint(viewport.center().x(), last ? viewport.bottom() - 3 : viewport.top() + 3)
                          : QPoint(last ? viewport.right() - 3 : viewport.left() + 3, viewport.center().y());
    }
    // A point off the strip, toward the window's middle.
    [[nodiscard]] QPoint outside() const
    {
        const auto bounds = stripRect();
        if (kind != StripKind::AutoHide) return QPoint(bounds.center().x(), bounds.bottom() + 40);
        switch (edge) {
        case Edge::Left: return QPoint(bounds.right() + 40, bounds.center().y());
        case Edge::Right: return QPoint(bounds.left() - 40, bounds.center().y());
        case Edge::Top: return QPoint(bounds.center().x(), bounds.bottom() + 40);
        case Edge::Bottom: return QPoint(bounds.center().x(), bounds.top() - 40);
        }
        return {};
    }
    [[nodiscard]] QVector<TabId> order() const
    {
        return kind == StripKind::AutoHide ? manager.model().autoHiddenTabs(id, edge)
                                           : manager.model().group(manager.model().groupForTab(tabs[0]))->tabs;
    }
    // Presses a tab's label and moves past the drag threshold; true once the
    // strip lifts the tab out of its row.
    bool begin(TabId tab, int distance = 20)
    {
        const auto start = labelRect(tab).center();
        if (!viewportRect().contains(start + along(distance))) return false;
        pointer->press(start);
        pointer->move(start + along(distance));
        if (kind == StripKind::AutoHide) return button(tab) && !button(tab)->isVisible();
        return !dock->group(manager.model().groupForTab(tab))->tabBar()->controller().liftedRect().isEmpty();
    }
    [[nodiscard]] QQuickWindow* carrier(TabId tab) const
    {
        const auto* group = manager.model().group(manager.model().groupForTab(tab));
        return group && group->windowId != id ? workspace.window(group->windowId) : nullptr;
    }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    StripKind kind;
    Edge edge;
    WindowId id;
    GroupId sourceGroup;
    QVector<TabId> tabs;
    DockSurfaceItem* dock = nullptr;
    std::unique_ptr<Pointer> pointer;
    bool ready = true;
};

// The scene rectangle an item covers.
QRectF sceneRect(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); }
} // namespace

class QuickStripDragTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QGuiApplication::setQuitOnLastWindowClosed(false); }

    // Until it leaves its strip a lifted tab changes nothing: the layout,
    // the page and an open sidebar panel stay as they are, a gap shows where
    // it would land, and Escape clears it. Released inside its own label it
    // keeps its place; released at an end it moves there.
    void aDragWithinItsStripChangesNothingUntilReleased_data()
    {
        QTest::addColumn<int>("kindValue"); QTest::addColumn<int>("edgeValue"); QTest::addColumn<bool>("peek");
        QTest::newRow("central") << int(StripKind::Central) << int(Edge::Top) << true;
        for (int edge = 0; edge < 4; ++edge) {
            QTest::newRow(qPrintable(QStringLiteral("pinned-%1").arg(edge))) << int(StripKind::Pinned) << edge << true;
            for (bool peek : {false, true})
                QTest::newRow(qPrintable(QStringLiteral("auto-hide-%1-peek-%2").arg(edge).arg(peek))) << int(StripKind::AutoHide) << edge << peek;
        }
    }
    void aDragWithinItsStripChangesNothingUntilReleased()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue); QFETCH(bool, peek);
        Fixture f{StripKind(kindValue), Edge(edgeValue)};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        const bool rail = f.kind == StripKind::AutoHide;
        const auto moving = f.tabs[1];
        const auto pane = f.manager.model().tab(moving)->activePane;
        const bool shown = !rail || peek;
        if (shown) {
            QVERIFY(f.manager.activateTab(moving));
            QTRY_VERIFY(f.workspace.content(pane) && f.workspace.content(pane)->isVisible());
            if (rail) QTRY_VERIFY(f.dock->peek());
        }
        QPointer<QQuickItem> page = f.workspace.content(pane);
        const QPointer<QQuickItem> parent = page ? page->parentItem() : nullptr;
        const auto pageRect = page ? sceneRect(page) : QRectF();
        QPointer<PeekItem> panel = f.dock->peek();
        const auto before = f.manager.model().toJson();
        const auto group = f.manager.model().groupForTab(moving);
        const auto label = f.labelRect(moving);
        const auto pageKept = [&] {
            if (!page) return !f.workspace.content(pane);
            return f.workspace.content(pane) == page && page->parentItem() == parent && page->isVisible() == shown;
        };

        QVERIFY(f.begin(moving));
        if (!rail) QCOMPARE(f.strip().liftedRect().size(), label.size());
        pointer.move(f.endpoint(true));
        QCOMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().toJson(), before);
        QCOMPARE(f.manager.model().groupForTab(moving), group);
        QVERIFY(pageKept());
        if (page) QCOMPARE(sceneRect(page), pageRect);
        if (panel) { QVERIFY(panel->isVisible()); QVERIFY(panel->isAncestorOf(page)); }
        QVERIFY(!f.gap().isEmpty());
        const auto third = f.labelRect(f.tabs[2]);
        QVERIFY(f.vertical() ? third.bottom() < f.gap().top() : third.right() < f.gap().left());
        pointer.escape();
        QCOMPARE(f.manager.model().toJson(), before);
        QVERIFY(pageKept());
        QVERIFY(f.gap().isEmpty());
        if (rail) QVERIFY(f.button(moving)->isVisible());
        else QVERIFY(f.strip().liftedRect().isEmpty());

        // Released inside its own label, past the drag threshold: the gap
        // takes the label's place and the neighbors stay.
        const auto first = f.labelRect(f.tabs[0]), own = f.labelRect(moving), last = f.labelRect(f.tabs[2]);
        const int distance = std::max(QGuiApplication::styleHints()->startDragDistance() + 1,
                                      std::min(20, (f.vertical() ? own.height() : own.width()) / 2 - 1));
        const auto released = own.center() + f.along(distance);
        QVERIFY2(own.contains(released), "The drag threshold must be reached inside the label");
        QVERIFY(f.begin(moving, distance));
        QCOMPARE(f.gap(), own);
        QCOMPARE(f.labelRect(f.tabs[0]), first);
        QCOMPARE(f.labelRect(f.tabs[2]), last);
        pointer.release(released);
        QCOMPARE(f.order(), f.tabs);
        QCOMPARE(f.manager.model().toJson(), before);
        QVERIFY(pageKept());

        // Released at either end of the strip, it moves there.
        QVERIFY(f.begin(f.tabs[0]));
        pointer.move(f.endpoint(true));
        pointer.release(f.endpoint(true));
        QCOMPARE(f.order(), (QVector<TabId>{f.tabs[1], f.tabs[2], f.tabs[0]}));
        QVERIFY(f.begin(f.tabs[0]));
        pointer.move(f.endpoint(false));
        pointer.release(f.endpoint(false));
        QCOMPARE(f.order(), f.tabs);
        QCOMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().groupForTab(f.tabs[0]), group);
        // The dropped tab becomes the current one; the other page stays.
        QCOMPARE(f.workspace.content(pane), page.data());
        QVERIFY(f.manager.model().validate());
    }

    // Leaving the strip tears the tab out into a floating carrier that keeps
    // its page; back over the strip the carrier hides and the strip shows
    // the gap. The source strip keeps its scroll position throughout, also
    // after it scrolled by itself near an end, and Escape restores the
    // layout and the position.
    void aTornOutTabKeepsItsPageAndTheSourceScroll_data() { addStripRows(); }
    void aTornOutTabKeepsItsPageAndTheSourceScroll()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue);
        Fixture f{StripKind(kindValue), Edge(edgeValue), 18};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        const bool rail = f.kind == StripKind::AutoHide;
        QTRY_VERIFY(f.maximum() > 400);
        f.setOffset(std::min(360, f.maximum() / 2));
        TabId moving;
        for (const auto tab : f.tabs) {
            const auto label = f.labelRect(tab);
            if (f.viewportRect().contains(label) && f.viewportRect().contains(label.center() + f.along(20))) { moving = tab; break; }
        }
        QVERIFY(!moving.isNull());
        QVERIFY(f.manager.activateTab(moving));
        const auto pane = f.manager.model().tab(moving)->activePane;
        QTRY_VERIFY(f.workspace.content(pane) && f.workspace.content(pane)->isVisible());
        if (rail) QTRY_VERIFY(f.dock->peek());
        QPointer<QQuickItem> page = f.workspace.content(pane);
        const int offset = f.offset();
        QVERIFY(offset > 0);
        const auto before = f.manager.model().toJson();

        QVERIFY(f.begin(moving));
        QCOMPARE(f.offset(), offset);
        pointer.move(f.outside());
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QPointer<QQuickWindow> carrier = f.carrier(moving);
        QVERIFY(carrier); QVERIFY(carrier->isVisible());
        QCOMPARE(f.manager.model().window(f.manager.model().group(f.manager.model().groupForTab(moving))->windowId)->kind, WindowKind::Floating);
        QCOMPARE(f.workspace.content(pane), page.data());
        QCOMPARE(page->window(), carrier.data());
        if (rail) QVERIFY(!f.dock->peek());
        QTRY_COMPARE(f.offset(), f.restoredFrom(offset));
        const int detachedOffset = f.offset();
        QVERIFY(detachedOffset > 0);

        // Back over the strip, away from its ends: still carried, hidden,
        // the strip showing where it would land.
        pointer.move(f.viewportRect().center());
        QCOMPARE(f.manager.model().windows().size(), 2);
        QCOMPARE(f.carrier(moving), carrier.data());
        QCOMPARE(carrier->opacity(), 0.0);
        QVERIFY(!f.gap().isEmpty());
        QCOMPARE(f.workspace.content(pane), page.data());
        pointer.escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QCOMPARE(f.manager.model().toJson(), before);
        QCOMPARE(f.workspace.content(pane), page.data());
        QTRY_COMPARE(f.offset(), f.restoredFrom(detachedOffset));
        // Choosing a tab still shows it.
        if (!rail) {
            QVERIFY(f.manager.activateTab(f.tabs.first()));
            QTRY_COMPARE(f.offset(), 0);
        }

        // Scrolled by resting near the end, the strip keeps that position
        // once the tab leaves, and stops scrolling.
        f.setOffset(0);
        if (rail) QVERIFY(f.manager.activateTab(f.tabs.first()));
        QVERIFY(f.begin(f.tabs.first()));
        pointer.move(f.endpoint(true));
        QTRY_VERIFY(f.offset() >= 80);
        const int scrolled = f.offset();
        pointer.jump(f.outside());
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QTRY_COMPARE(f.offset(), f.restoredFrom(scrolled));
        const int left = f.offset();
        QTest::qWait(100);
        QCOMPARE(f.offset(), left);
        pointer.escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QTRY_COMPARE(f.offset(), f.restoredFrom(left));
        QVERIFY(f.manager.model().validate());
    }

    // While a tab is carried, on the strip or torn out, the wheel scrolls
    // the strip under the pointer by angle and by pixels, without choosing
    // another tab; tearing out or cancelling keeps that position.
    void theWheelScrollsTheStripUnderACarriedTab_data() { addStripRows(); }
    void theWheelScrollsTheStripUnderACarriedTab()
    {
        QFETCH(int, kindValue); QFETCH(int, edgeValue);
        Fixture f{StripKind(kindValue), Edge(edgeValue), 18};
        QVERIFY(f.show());
        auto& pointer = *f.pointer;
        QTRY_VERIFY(f.maximum() > 400);
        for (const bool detached : {false, true}) {
            f.setOffset(0);
            QVERIFY(f.begin(f.tabs[0]));
            if (detached) {
                pointer.move(f.outside());
                QTRY_COMPARE(f.manager.model().windows().size(), 2);
            }
            pointer.move(f.viewportRect().center());
            const auto active = f.manager.context(f.id).tab;
            const int initial = f.offset();
            pointer.wheel({}, {0, -120});
            QTRY_COMPARE(f.offset(), initial + 40);
            pointer.wheel(f.along(-17), {});
            QTRY_COMPARE(f.offset(), initial + 57);
            pointer.wheel({}, {0, 120});
            QTRY_COMPARE(f.offset(), initial + 17);
            QCOMPARE(f.manager.context(f.id).tab, active);
            pointer.move(f.outside());
            QTRY_COMPARE(f.manager.model().windows().size(), 2);
            // A tab already torn out activates nothing now: the offset stays.
            QTRY_COMPARE(f.offset(), detached ? initial + 17 : f.restoredFrom(initial + 17));
            pointer.escape();
            QTRY_COMPARE(f.manager.model().windows().size(), 1);
            QTRY_COMPARE(f.offset(), f.restoredFrom(initial + 17));
        }
    }

    // The last tab leaving a split group closes the group at once; Escape
    // brings it back with its id.
    void anEmptiedGroupClosesAndComesBackOnEscape()
    {
        Fixture f(StripKind::Central, Edge::Top);
        const auto moving = f.tabs.back();
        QVERIFY(f.manager.moveTab(moving, f.manager.model().groupForTab(f.tabs.front()), Placement::Right));
        const auto group = f.manager.model().groupForTab(moving);
        f.tabs.removeLast();
        QVERIFY(f.show());
        QVERIFY(f.manager.activateTab(moving));
        QTRY_VERIFY(f.dock->group(group));
        QPointer<GroupItem> view = f.dock->group(group);
        f.sourceGroup = group; f.tabs = {moving};
        QVERIFY(f.begin(moving));
        QCOMPARE(f.manager.model().windows().size(), 1);
        QVERIFY(f.manager.model().group(group));
        QVERIFY(view->isVisible());
        f.pointer->move(f.outside());
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QVERIFY(!f.manager.model().group(group));
        QCOMPARE(f.manager.model().centralGroups(f.id).size(), 1);
        QTRY_VERIFY(!view);
        f.pointer->escape();
        QTRY_COMPARE(f.manager.model().groupForTab(moving), group);
        QCOMPARE(f.manager.model().centralGroups(f.id).size(), 2);
        QVERIFY(f.manager.model().validate());
    }

    // The source window moving or shrinking under a resting pointer counts
    // as the pointer leaving the strip: the tab tears out with its page.
    void sourceWindowChangesTearTheTabOut_data()
    {
        QTest::addColumn<int>("kindValue"); QTest::addColumn<bool>("resize");
        for (const auto kind : {StripKind::Central, StripKind::AutoHide})
            for (const bool resize : {false, true})
                QTest::newRow(qPrintable(QStringLiteral("kind-%1-%2").arg(int(kind)).arg(resize ? "resize" : "move"))) << int(kind) << resize;
    }
    void sourceWindowChangesTearTheTabOut()
    {
        QFETCH(int, kindValue); QFETCH(bool, resize);
        Fixture f{StripKind(kindValue), Edge::Top};
        // No reveal either, which would look again at the pointer's place.
        auto behavior = f.manager.behavior(); behavior.revealDuringDrag = false; f.manager.setBehavior(behavior);
        QVERIFY(f.show());
        const auto moving = f.tabs[1];
        QVERIFY(f.manager.activateTab(moving));
        const auto pane = f.manager.model().tab(moving)->activePane;
        QTRY_VERIFY(f.workspace.content(pane));
        QPointer<QQuickItem> page = f.workspace.content(pane);
        QVERIFY(f.begin(moving));
        const auto oldStrip = f.stripRect();
        // Far enough that the resting pointer is off the strip (tab strip
        // design 6.2).
        if (resize) {
            f.pointer->move(f.endpoint(true));
            f.view()->setWidth(f.view()->width() - 120);
        } else {
            f.view()->setPosition(f.view()->position() + QPoint(24, 80));
        }
        QTRY_COMPARE(f.manager.model().windows().size(), 2);
        QVERIFY(f.stripRect() != oldStrip);
        QVERIFY(f.carrier(moving));
        QCOMPARE(f.workspace.content(pane), page.data());
        QCOMPARE(page->window(), f.carrier(moving));
        f.pointer->escape();
        QTRY_COMPARE(f.manager.model().windows().size(), 1);
        QVERIFY(f.manager.model().validate());
    }

    // The owner may delete the workspace and the manager from the layout
    // notification of the tear-out, or while the list of target windows is
    // open; the carrier may also close then. Everything goes, nothing stays
    // open or holds the mouse.
    void theManagerMayGoDuringADrag_data()
    {
        QTest::addColumn<QString>("when");
        QTest::newRow("tear-out-notification") << QStringLiteral("detach");
        QTest::newRow("picker-closes-carrier") << QStringLiteral("close");
        QTest::newRow("picker-destroys-manager") << QStringLiteral("destroy");
    }
    void theManagerMayGoDuringADrag()
    {
        QFETCH(QString, when);
        auto manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
        auto workspace = std::make_unique<QuickWorkspace>(*manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto source = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Lifetime"), QSize(600, 360)});
        const auto kept = manager->addTab(source, {QStringLiteral("Kept"), QStringLiteral("test"), {}});
        const auto moving = manager->addTab(source, {QStringLiteral("Moving"), QStringLiteral("test"), {}});
        const auto group = manager->model().groupForTab(moving);
        QTRY_VERIFY(workspace->window(source));
        QPointer<QQuickWindow> view = workspace->window(source);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<DockSurfaceItem*>();
        QTRY_VERIFY(dock->group(group) && dock->group(group)->count() == 2);
        const auto pane = manager->model().tab(moving)->activePane;
        QTRY_VERIFY(workspace->content(pane));
        QPointer<QQuickItem> page = workspace->content(pane);
        Pointer pointer(view);
        auto* bar = dock->group(group)->tabBar();
        const auto& strip = bar->controller();
        const auto start = bar->mapToGlobal(QPointF(strip.tabRect(strip.indexOf(moving)).center())).toPoint();
        pointer.press(start);
        pointer.move(start + QPoint(20, 0));
        QVERIFY(!strip.liftedRect().isEmpty());
        const auto bounds = dock->group(group)->stripRectGlobal();
        const QPoint outside(bounds.center().x(), bounds.bottom() + 40);
        const auto openPopup = [] {
            for (auto* window : QGuiApplication::topLevelWindows())
                if (window->type() == Qt::Popup && window->isVisible()) return window;
            return static_cast<QWindow*>(nullptr);
        };
        QPointer<QQuickWindow> carrier;
        const auto gone = [&] { workspace.reset(); manager.reset(); };

        if (when == QLatin1String("detach")) {
            bool destroyed = false;
            connect(manager.get(), &WindowManager::layoutChanged, this, [&] {
                if (!manager || manager->model().windows().size() != 2) return;
                const auto* moved = manager->model().group(manager->model().groupForTab(moving));
                if (!moved || moved->windowId == source) return;
                carrier = workspace->window(moved->windowId);
                destroyed = true;
                gone();
            });
            pointer.allow(outside);
            QTest::mouseMove(view, view->mapFromGlobal(outside));
            QVERIFY(destroyed);
        } else {
            pointer.move(outside);
            QTRY_COMPARE(manager->model().windows().size(), 2);
            const auto carrierId = manager->model().group(manager->model().groupForTab(moving))->windowId;
            carrier = workspace->window(carrierId);
            QVERIFY(carrier);
            QTest::keyClick(view, Qt::Key_Tab);
            QTRY_VERIFY(openPopup());
            if (when == QLatin1String("destroy")) gone();
            else {
                QVERIFY(manager->execute(QStringLiteral("window.close"), {}, carrierId));
                // The next pointer move finds the carried tab gone.
                pointer.move(outside + QPoint(10, 10));
            }
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!openPopup());
        QVERIFY(!carrier);
        QVERIFY(!page);
        if (manager) {
            QVERIFY(view);
            QCOMPARE(manager->model().windows().size(), 1);
            QVERIFY(manager->model().tab(kept));
            QVERIFY(!manager->model().tab(moving));
            QVERIFY(manager->model().validate());
            pointer.release(pointer.last);
        } else {
            QVERIFY(!view);
            QVERIFY(!QGuiApplication::focusWindow() || QGuiApplication::focusWindow()->type() != Qt::Popup);
        }
    }

    // A sidebar panel covering a strip takes the wheel itself; a strip
    // hidden by a full-screen group takes none.
    void theWheelLeavesCoveredAndHiddenStripsAlone()
    {
        Fixture f(StripKind::Central, Edge::Top, 18);
        const auto hidden = f.manager.addTab(f.id, {QStringLiteral("Peek"), QStringLiteral("test"), {}});
        QVERIFY(f.manager.moveTabToEdge(hidden, Edge::Left));
        QVERIFY(f.manager.setPeekSizePolicy(hidden, Edge::Left, {420, std::nullopt}));
        QVERIFY(f.show());
        QTRY_VERIFY(f.maximum() > 0);
        QVERIFY(f.manager.activateTab(hidden));
        QTRY_VERIFY(f.dock->peek());
        const auto viewport = f.viewportRect();
        const QPoint over(viewport.left() + 80, viewport.center().y());
        QVERIFY(globalRect(f.dock->peek()).contains(over));
        const int before = f.offset();
        f.pointer->last = over;
        QWheelEvent wheel(QPointF(f.view()->mapFromGlobal(over)), QPointF(over), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(f.view(), &wheel);
        QTest::qWait(50);
        QCOMPARE(f.offset(), before);

        const auto other = f.manager.addTab(f.id, {QStringLiteral("Other"), QStringLiteral("test"), {}});
        QVERIFY(f.manager.moveTab(other, f.sourceGroup, Placement::Right));
        QTRY_VERIFY(f.dock->group(f.manager.model().groupForTab(other)));
        f.setOffset(120);
        const int scrolled = f.offset();
        QVERIFY(f.manager.activateTab(other));
        QVERIFY(f.manager.setViewMode(f.id, ViewMode::GroupFullscreen));
        QTRY_VERIFY(!f.source() || !f.source()->isVisible());
        QVERIFY(!f.dock->scrollStripAt(viewport.center(), {0, -40}, false));
        if (f.source()) QCOMPARE(f.offset(), scrolled);
    }
};

QTEST_MAIN(QuickStripDragTest)
#include "quick_strip_drag_test.moc"
