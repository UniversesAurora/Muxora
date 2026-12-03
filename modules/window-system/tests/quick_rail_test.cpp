// SPDX-License-Identifier: MIT
// Phase 10.3, Quick sidebar rail (window interaction design, sidebars):
// order along the rail, the all-pin action at its end, drops by pointer,
// the dragged tab's gap, scrolling only when the tabs overflow, the wheel
// and drag hover, and the anchored active tab.
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QQuickWindow>
#include <QTest>
#include <QWheelEvent>
#include <algorithm>

using namespace window_system;
using namespace window_system::quick;

namespace {
void addEdges()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left);
    QTest::newRow("right") << int(Edge::Right);
    QTest::newRow("top") << int(Edge::Top);
    QTest::newRow("bottom") << int(Edge::Bottom);
}

struct Fixture {
    explicit Fixture(Edge edge, int count = 4, QSize size = {600, 400})
    {
        window.resize(size);
        rail = new RailItem(edge, defaultTheme(), window.contentItem());
        const bool vertical = edge == Edge::Left || edge == Edge::Right;
        for (int index = 0; index < count; ++index) {
            const auto tab = QUuid::createUuid(); tabs.append(tab);
            auto* button = new RailButtonItem(defaultTheme(), tab, QStringLiteral("Sidebar tab %1").arg(index), vertical,
                                              defaultTheme().metrics.edgeThickness);
            button->clicked = [this] { ++clicks; };
            rail->addButton(button);
        }
        tail = new ButtonItem(defaultTheme());
        QObject::connect(tail, &ButtonItem::clicked, tail, [this] { ++tailClicks; });
        rail->setTail(tail);
        setLength(vertical ? size.height() : size.width());
        window.show();
    }
    [[nodiscard]] bool vertical() const { return rail->vertical(); }
    [[nodiscard]] int axis(QPoint point) const { return vertical() ? point.y() : point.x(); }
    [[nodiscard]] int extent(QRect rect) const { return vertical() ? rect.height() : rect.width(); }
    void setLength(int length)
    {
        rail->setSize(vertical() ? QSizeF(rail->thickness(), length) : QSizeF(length, rail->thickness()));
    }
    [[nodiscard]] int length() const { return int(vertical() ? rail->height() : rail->width()); }
    [[nodiscard]] static QRect globalRect(const QQuickItem* item)
    {
        return QRect(item->mapToGlobal(QPointF()).toPoint(), item->size().toSize());
    }
    [[nodiscard]] QRect buttonRect(int index) const { return globalRect(rail->buttons().at(index)); }
    // The rail's own length besides the track: the all-pin action and the
    // spacing before it.
    [[nodiscard]] int chrome() const { return length() - extent(rail->viewportRectGlobal()); }
    // The spacing between two buttons.
    [[nodiscard]] int spacing() const { return axis(buttonRect(1).topLeft()) - axis(buttonRect(0).bottomRight()) - 1; }
    [[nodiscard]] QQuickItem* bar() const { return rail->findChild<QQuickItem*>(QStringLiteral("RailScrollBar")); }
    void leave() { QTest::mouseMove(&window, QPoint(window.width() - 10, window.height() - 10)); }
    // From outside: a move to where the pointer already is reaches nothing.
    void hover() { leave(); QTest::mouseMove(&window, window.mapFromGlobal(rail->viewportRectGlobal().center())); }
    // Near the trailing end of the track, where a drag scrolls on.
    [[nodiscard]] QPoint trailingEnd() const
    {
        const auto viewport = rail->viewportRectGlobal();
        return vertical() ? QPoint(viewport.center().x(), viewport.bottom() - 4) : QPoint(viewport.right() - 4, viewport.center().y());
    }

    QQuickWindow window;
    RailItem* rail;
    ButtonItem* tail;
    QVector<TabId> tabs;
    int clicks = 0;
    int tailClicks = 0;
};

// The offset stays put for longer than the first auto-scroll step waits.
void verifyStill(const RailItem& rail)
{
    const int offset = rail.scrollOffset();
    QTest::qWait(300);
    QCOMPARE(rail.scrollOffset(), offset);
}
} // namespace

class QuickRailTest final : public QObject {
    Q_OBJECT
private slots:
    void buttonsFollowTheirOrderAndTheTailStaysAtTheEnd_data() { addEdges(); }
    void buttonsFollowTheirOrderAndTheTailStaysAtTheEnd()
    {
        QFETCH(int, edge);
        Fixture fixture{Edge(edge)};
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        const bool vertical = fixture.rail->vertical();
        QVERIFY(fixture.rail->thickness() >= defaultTheme().metrics.edgeThickness);
        for (int index = 1; index < fixture.tabs.size(); ++index) {
            const auto previous = fixture.buttonRect(index - 1), current = fixture.buttonRect(index);
            QVERIFY(vertical ? current.top() > previous.bottom() : current.left() > previous.right());
        }
        const auto viewport = fixture.rail->viewportRectGlobal();
        QVERIFY(viewport.contains(fixture.buttonRect(0).topLeft()));
        const auto railRect = QRect(fixture.rail->mapToGlobal(QPointF()).toPoint(), fixture.rail->size().toSize());
        QVERIFY(vertical ? viewport.bottom() < railRect.bottom() : viewport.right() < railRect.right());
    }

    // A rail scrolls, and shows its scroll bar, only while its tabs do not
    // fit: not when empty or short, not on a drag held at its end, and not
    // once a resize makes them fit again, down to the last pixel.
    void theRailScrollsOnlyWhenItsTabsOverflow_data() { addEdges(); }
    void theRailScrollsOnlyWhenItsTabsOverflow()
    {
        QFETCH(int, edge);
        {
            Fixture empty(Edge(edge), 0);
            QVERIFY(QTest::qWaitForWindowExposed(&empty.window));
            QCOMPARE(empty.rail->maximumOffset(), 0);
            empty.hover(); QVERIFY(!empty.bar()->isVisible());
        }
        Fixture fixture(Edge(edge), 1);
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        fixture.hover(); QVERIFY(!fixture.bar()->isVisible());
        fixture.rail->setDragHover(fixture.trailingEnd());
        QVERIFY(!fixture.bar()->isVisible());
        verifyStill(*fixture.rail);
        QCOMPARE(fixture.rail->scrollOffset(), 0);
        fixture.rail->setDragHover(QPoint(-10000, -10000));

        // Exactly as long as the tab, then one pixel short, then back.
        const int fit = fixture.extent(fixture.buttonRect(0)) + fixture.chrome();
        fixture.setLength(fit);
        QCOMPARE(fixture.extent(fixture.rail->viewportRectGlobal()), fixture.extent(fixture.buttonRect(0)));
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        fixture.hover(); QVERIFY(!fixture.bar()->isVisible());
        fixture.setLength(fit - 1);
        QCOMPARE(fixture.rail->maximumOffset(), 1);
        fixture.hover(); QVERIFY(fixture.bar()->isVisible());
        fixture.rail->restoreScrollOffset(1);
        QCOMPARE(fixture.rail->scrollOffset(), 1);
        fixture.setLength(fit);
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        QCOMPARE(fixture.rail->scrollOffset(), 0);
        QVERIFY(!fixture.bar()->isVisible());
        fixture.setLength(fit + 300);
        QCOMPARE(fixture.rail->maximumOffset(), 0); QVERIFY(!fixture.bar()->isVisible());
        QCOMPARE(fixture.clicks, 0);
    }

    // The wheel over a tab scrolls the track a third of its angle and the
    // tabs move with it; no tab is activated.
    void theWheelOverATabScrollsTheTrack_data() { addEdges(); }
    void theWheelOverATabScrollsTheTrack()
    {
        QFETCH(int, edge);
        Fixture fixture(Edge(edge), 8, QSize(400, 280));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        QVERIFY(fixture.rail->maximumOffset() > 0);
        const auto before = fixture.buttonRect(0);
        const auto local = QPointF(fixture.window.mapFromGlobal(before.center()));
        QWheelEvent wheel(local, QPointF(before.center()), {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&fixture.window, &wheel);
        QTRY_COMPARE(fixture.rail->scrollOffset(), std::min(40, fixture.rail->maximumOffset()));
        QCOMPARE(fixture.axis(fixture.buttonRect(0).topLeft() - before.topLeft()), -fixture.rail->scrollOffset());
        fixture.hover(); QVERIFY(fixture.bar()->isVisible());
        QCOMPARE(fixture.clicks, 0);
    }

    // The all-pin action keeps its place outside the scrolling track at any
    // offset and with a gap open, and a click there reaches it alone.
    void theAllPinActionStaysOutsideTheTrack_data() { addEdges(); }
    void theAllPinActionStaysOutsideTheTrack()
    {
        QFETCH(int, edge);
        Fixture fixture(Edge(edge), 12);
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        const int maximum = fixture.rail->maximumOffset();
        QVERIFY(maximum > 0);
        const auto tail = Fixture::globalRect(fixture.tail);
        const auto rail = Fixture::globalRect(fixture.rail);
        QCOMPARE(fixture.axis(tail.bottomRight()), fixture.axis(rail.bottomRight()));
        for (const int offset : {0, maximum / 2, maximum}) {
            fixture.rail->restoreScrollOffset(offset);
            QCOMPARE(Fixture::globalRect(fixture.tail), tail);
            QVERIFY(fixture.tail->isVisible());
            QVERIFY(!fixture.rail->viewportRectGlobal().intersects(tail));
            QTest::mouseClick(&fixture.window, Qt::LeftButton, {}, fixture.window.mapFromGlobal(tail.center()));
        }
        QCOMPARE(fixture.tailClicks, 3); QCOMPARE(fixture.clicks, 0);
        fixture.rail->setInsertionPreview(2, 60);
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
        fixture.rail->setInsertionPreview(-1, 0);
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
    }

    void dropsFollowThePointerAndTheDraggedTabLeavesAGap()
    {
        Fixture fixture(Edge::Left, 4, QSize(600, 760));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        const auto first = fixture.buttonRect(0), last = fixture.buttonRect(3);
        QVERIFY(fixture.rail->viewportRectGlobal().contains(last));
        QCOMPARE(fixture.rail->insertionIndex(first.center() - QPoint(0, first.height() / 4)), 0);
        QCOMPARE(fixture.rail->insertionIndex(QPoint(last.center().x(), last.bottom() + 4)), 4);
        QCOMPARE(fixture.rail->insertionIndex(first.topLeft() - QPoint(40, 0)), -1);
        // The carried tab leaves; a gap as long as it opens where it lands.
        fixture.rail->setDraggedTab(fixture.tabs[1]);
        QVERIFY(!fixture.rail->buttons().at(1)->isVisible());
        fixture.rail->setInsertionPreview(2, 50);
        const auto gap = fixture.rail->insertionPreviewRect();
        QCOMPARE(gap.height(), 50);
        QVERIFY(gap.top() > fixture.buttonRect(2).bottom());
        QVERIFY(gap.bottom() < fixture.buttonRect(3).top());
        fixture.rail->setInsertionPreview(-1, 0); fixture.rail->setDraggedTab({});
        QVERIFY(fixture.rail->insertionPreviewRect().isEmpty()); QVERIFY(fixture.rail->buttons().at(1)->isVisible());
    }

    // A gap moves the real buttons after it, keeps every button and its
    // order, and holds its own index wherever the pointer is inside it.
    // Without a gap everything goes back; a gap past the end opens nothing.
    void aGapMovesTheButtonsAfterItAndHoldsItsIndex_data() { addEdges(); }
    void aGapMovesTheButtonsAfterItAndHoldsItsIndex()
    {
        QFETCH(int, edge);
        Fixture fixture(Edge(edge), 8);
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        const auto buttons = fixture.rail->buttons();
        const int spacing = fixture.spacing();
        fixture.rail->restoreScrollOffset(fixture.axis(fixture.buttonRect(2).topLeft()) - fixture.axis(fixture.buttonRect(0).topLeft()) - 40);
        QVector<QRect> before;
        for (int index = 0; index < buttons.size(); ++index) before.append(fixture.buttonRect(index));
        const auto tail = Fixture::globalRect(fixture.tail);
        fixture.rail->setInsertionPreview(2, 60);
        QCOMPARE(fixture.rail->buttons(), buttons);
        for (int index = 0; index < buttons.size(); ++index) {
            QCOMPARE(buttons[index]->tab(), fixture.tabs[index]);
            const int shift = index >= 2 ? 60 + spacing : 0;
            QCOMPARE(fixture.buttonRect(index), before[index].translated(fixture.vertical() ? QPoint(0, shift) : QPoint(shift, 0)));
        }
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
        const auto gap = fixture.rail->insertionPreviewRect();
        QCOMPARE(fixture.extent(gap), 60);
        for (const int offset : {1, 15, 30, 45, 58}) {
            const auto point = fixture.vertical() ? QPoint(gap.center().x(), gap.top() + offset) : QPoint(gap.left() + offset, gap.center().y());
            QCOMPARE(fixture.rail->insertionIndex(point), 2);
        }
        fixture.rail->setInsertionPreview(-1, 0);
        QVERIFY(fixture.rail->insertionPreviewRect().isEmpty());
        for (int index = 0; index < buttons.size(); ++index) QCOMPARE(fixture.buttonRect(index), before[index]);
        const int maximum = fixture.rail->maximumOffset();
        fixture.rail->setInsertionPreview(int(buttons.size()), 42);
        QCOMPARE(fixture.rail->maximumOffset(), maximum + 42 + spacing);
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
        fixture.rail->setInsertionPreview(int(buttons.size()) + 1, 42);
        QCOMPARE(fixture.rail->maximumOffset(), maximum);
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
        QCOMPARE(fixture.clicks, 0);
    }

    // The range a gap or a tab took comes back once it goes, and the offset
    // with it; the remaining tab and the all-pin action stay in place.
    void theScrollRangeShrinksWhenAGapOrTabGoes_data() { addEdges(); }
    void theScrollRangeShrinksWhenAGapOrTabGoes()
    {
        QFETCH(int, edge);
        Fixture fixture(Edge(edge), 2);
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        const int spacing = fixture.spacing();
        const int first = fixture.extent(fixture.buttonRect(0)), second = fixture.extent(fixture.buttonRect(1));
        fixture.setLength(first + spacing + second + fixture.chrome());
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        fixture.hover();
        fixture.rail->setInsertionPreview(1, 40);
        QCOMPARE(fixture.rail->maximumOffset(), 40 + spacing);
        QVERIFY(fixture.bar()->isVisible());
        fixture.rail->restoreScrollOffset(40 + spacing);
        fixture.rail->setInsertionPreview(-1, 0);
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        QCOMPARE(fixture.rail->scrollOffset(), 0);
        QVERIFY(!fixture.bar()->isVisible());

        fixture.setLength(first + fixture.chrome());
        QCOMPARE(fixture.rail->maximumOffset(), spacing + second);
        fixture.rail->restoreScrollOffset(spacing + second);
        const auto tail = Fixture::globalRect(fixture.tail);
        auto* remaining = fixture.rail->buttons().first();
        delete fixture.rail->buttons().last();
        QCOMPARE(fixture.rail->buttons().size(), 1);
        QCOMPARE(fixture.rail->buttons().first(), remaining);
        QCOMPARE(fixture.rail->maximumOffset(), 0);
        QCOMPARE(fixture.rail->scrollOffset(), 0);
        QVERIFY(!fixture.bar()->isVisible());
        QCOMPARE(Fixture::globalRect(fixture.tail), tail);
        QCOMPARE(fixture.clicks, 0);
    }

    // A drag held near the end scrolls on and reports the moving geometry;
    // leaving the end or hiding the rail stops it.
    void aDragHeldNearTheEndScrollsUntilItLeaves_data() { addEdges(); }
    void aDragHeldNearTheEndScrollsUntilItLeaves()
    {
        QFETCH(int, edge);
        Fixture fixture(Edge(edge), 8, QSize(400, 280));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        QVERIFY(fixture.rail->maximumOffset() > 0);
        int notifications = 0;
        fixture.rail->hoverGeometryChanged = [&] { ++notifications; };
        fixture.rail->setDragHover(fixture.trailingEnd());
        QTRY_VERIFY(fixture.rail->scrollOffset() > 0);
        QVERIFY(notifications > 0);
        QVERIFY(fixture.bar()->isVisible());
        fixture.rail->setDragHover(QPoint(-10000, -10000));
        verifyStill(*fixture.rail);
        const int stopped = fixture.rail->scrollOffset();
        QVERIFY(stopped < fixture.rail->maximumOffset());
        fixture.rail->setDragHover(fixture.trailingEnd());
        QTRY_VERIFY(fixture.rail->scrollOffset() > stopped);
        fixture.rail->setVisible(false);
        verifyStill(*fixture.rail);
        QCOMPARE(fixture.clicks, 0);
    }

    // In a window, a gap in the rail is presentation only: the model, the
    // rail's order, its buttons and the tabs' content stay as they are.
    void aRailGapLeavesTheModelAndContentAlone_data() { addEdges(); }
    void aRailGapLeavesTheModelAndContentAlone()
    {
        QFETCH(int, edge);
        WindowManager manager(WindowManager::Presentation::External);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(900, 700)});
        manager.addTab(window, {QStringLiteral("Center"), QStringLiteral("test"), {}});
        const auto first = manager.addTab(window, {QStringLiteral("Side 0"), QStringLiteral("test"), {}});
        const auto pane = manager.model().tab(first)->activePane;
        QVERIFY(manager.moveTabToEdge(first, Edge(edge)));
        for (int index = 1; index < 4; ++index) {
            const auto tab = manager.addTab(window, {QStringLiteral("Side %1").arg(index), QStringLiteral("test"), {}});
            QVERIFY(manager.moveTab(tab, manager.model().groupForTab(first)));
        }
        QTRY_VERIFY(workspace.window(window) && workspace.window(window)->isExposed());
        auto* dock = workspace.window(window)->contentItem()->findChild<DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(dock->rail(Edge(edge)) && dock->rail(Edge(edge))->buttons().size() == 4);
        auto* rail = dock->rail(Edge(edge));
        auto* content = workspace.content(pane);
        QVERIFY(content);
        const auto model = manager.model().toJson();
        const auto order = manager.model().autoHiddenTabs(window, Edge(edge));
        const auto buttons = rail->buttons();
        dock->showRailInsertion(Edge(edge), 2, 50);
        QVERIFY(!rail->insertionPreviewRect().isEmpty());
        QCoreApplication::processEvents();
        QCOMPARE(manager.model().toJson(), model);
        QCOMPARE(manager.model().autoHiddenTabs(window, Edge(edge)), order);
        QCOMPARE(dock->rail(Edge(edge)), rail);
        QCOMPARE(rail->buttons(), buttons);
        QCOMPARE(workspace.content(pane), content);
        dock->showRailInsertion(std::nullopt, -1, 0);
        QVERIFY(rail->insertionPreviewRect().isEmpty());
        QCOMPARE(manager.model().toJson(), model);
        QCOMPARE(workspace.content(pane), content);
        QVERIFY(manager.model().validate().ok);
    }

    void wheelScrollsWithinTheTrackAndRebuildsKeepTheActiveTab()
    {
        Fixture fixture(Edge::Left, 14, QSize(600, 300));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        fixture.rail->scrollByWheel({0, -90}, false);
        QCOMPARE(fixture.rail->scrollOffset(), 90);
        fixture.rail->scrollByWheel({0, -100000}, false);
        const int end = fixture.rail->scrollOffset();
        QVERIFY(end > 90);
        fixture.rail->scrollByWheel({0, 100000}, false);
        QCOMPARE(fixture.rail->scrollOffset(), 0);
        fixture.rail->scrollByWheel({0, -200}, false);
        const auto viewport = fixture.rail->viewportRectGlobal();
        int shown = 1;
        while (shown < fixture.tabs.size() && !viewport.contains(fixture.buttonRect(shown))) ++shown;
        QVERIFY(shown < fixture.tabs.size());
        fixture.rail->buttons().at(shown)->setChecked(true);
        const auto before = fixture.buttonRect(shown);
        const auto anchor = fixture.rail->scrollAnchor();
        QVERIFY(anchor.active); QCOMPARE(anchor.tab, fixture.tabs[shown]);
        fixture.rail->restoreScrollOffset(0);
        fixture.rail->restoreScrollAnchor(anchor);
        QCOMPARE(fixture.buttonRect(shown).top(), before.top());
    }

    void theScrollBarShowsWhileThePointerIsOverTheRail()
    {
        // As the Widgets rail: its buttons do not end the rail's hover, so
        // the bar shows as soon as the pointer reaches one.
        Fixture fixture(Edge::Left, 14, QSize(600, 300));
        QVERIFY(QTest::qWaitForWindowExposed(&fixture.window));
        auto* bar = fixture.bar();
        QVERIFY(bar);
        const auto onButton = fixture.window.mapFromGlobal(fixture.buttonRect(0).center());
        QTest::mouseMove(&fixture.window, QPoint(fixture.window.width() - 10, onButton.y()));
        QVERIFY(!bar->isVisible());
        QTest::mouseMove(&fixture.window, onButton);
        QVERIFY(bar->isVisible());
        QTest::mouseMove(&fixture.window, QPoint(fixture.window.width() - 10, onButton.y()));
        QVERIFY(!bar->isVisible());
    }
};

QTEST_MAIN(QuickRailTest)
#include "quick_rail_test.moc"
