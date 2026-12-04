// SPDX-License-Identifier: MIT
// Phase 10.3, Quick sidebar rail (window interaction design, sidebars):
// order along the rail, the all-pin action at its end, drops by pointer,
// the dragged tab's gap, scrolling only when the tabs overflow, the wheel
// and drag hover, the anchored active tab, and clipped titles. The rails of
// a workspace window add hits across groups, gaps that leave the model,
// and the sidebar's own icon, number and title settings.
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "style/tab_label_geometry.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/interface_appearance.hpp>

#include <QAccessible>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonObject>
#include <QPointer>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QWheelEvent>
#include <algorithm>
#include <climits>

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

// A workspace window with a central tab, for rails the dock builds.
struct Workspace {
    explicit Workspace(QSize size = {900, 700})
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), size});
        center = manager.addTab(window, {QStringLiteral("Center"), QStringLiteral("test"), {}});
    }
    // A tab on `edge`, in `group` when given, else in a new group there.
    TabId addSide(Edge edge, const QString& title, GroupId group = {})
    {
        const auto tab = manager.addTab(window, {title, QStringLiteral("test"), {}});
        if (group.isNull()) manager.moveTabToEdge(tab, edge); else manager.moveTab(tab, group);
        return tab;
    }
    bool show() { return QTest::qWaitFor([&] { return workspace.window(window) && workspace.window(window)->isExposed(); }); }
    [[nodiscard]] DockSurfaceItem* dock() const { return workspace.window(window)->contentItem()->findChild<DockSurfaceItem*>(); }
    [[nodiscard]] RailItem* rail(Edge edge) const { return dock() ? dock()->rail(edge) : nullptr; }
    [[nodiscard]] RailButtonItem* button(Edge edge, TabId tab) const
    {
        if (auto* found = rail(edge))
            for (auto* button : found->buttons()) if (button->tab() == tab) return button;
        return nullptr;
    }

    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId window;
    TabId center;
};

// Content shows when it sits in a window, visible, with a real size.
bool shown(const QQuickItem* item)
{
    if (!item || !item->window() || item->width() <= 0 || item->height() <= 0) return false;
    for (auto* ancestor = item; ancestor; ancestor = ancestor->parentItem())
        if (!ancestor->isVisible()) return false;
    return true;
}

Edge rowEdge() { QFETCH(int, edge); return Edge(edge); }
int along(Edge edge, QSizeF size) { return int(edge == Edge::Left || edge == Edge::Right ? size.height() : size.width()); }
int along(Edge edge, QPoint point) { return edge == Edge::Left || edge == Edge::Right ? point.y() : point.x(); }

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

    // In a window, a rail runs across the groups on its edge: each half of a
    // button gives the slot before or after it. A gap there is presentation
    // only: the model, the rail's order, its buttons and the tabs' content
    // stay as they are.
    void aWorkspaceRailHitsItsTabsAndItsGapChangesNothing_data() { addEdges(); }
    void aWorkspaceRailHitsItsTabsAndItsGapChangesNothing()
    {
        const auto edge = rowEdge();
        Workspace w;
        const auto first = w.manager.addTab(w.window, {QStringLiteral("Side 0"), QStringLiteral("test"), {}});
        const auto pane = w.manager.model().tab(first)->activePane;
        QVERIFY(w.manager.moveTabToEdge(first, edge));
        for (int index = 1; index < 4; ++index) w.addSide(edge, QStringLiteral("Side %1").arg(index), w.manager.model().groupForTab(first));
        w.addSide(edge, QStringLiteral("Separate group"));
        QVERIFY(w.show());
        QTRY_VERIFY(w.rail(edge) && w.rail(edge)->buttons().size() == 5);
        auto* rail = w.rail(edge);
        const bool vertical = rail->vertical();
        for (int index = 0; index < 5; ++index) {
            const auto button = Fixture::globalRect(rail->buttons().at(index));
            const auto offset = vertical ? QPoint(0, 8) : QPoint(8, 0);
            QCOMPARE(rail->insertionIndex(button.center() - offset), index);
            QCOMPARE(rail->insertionIndex(button.center() + offset), index + 1);
        }
        auto* content = w.workspace.content(pane);
        QVERIFY(content);
        const auto model = w.manager.model().toJson();
        const auto order = w.manager.model().autoHiddenTabs(w.window, edge);
        const auto buttons = rail->buttons();
        w.dock()->showRailInsertion(edge, 2, 50);
        QVERIFY(!rail->insertionPreviewRect().isEmpty());
        QCoreApplication::processEvents();
        QCOMPARE(w.manager.model().toJson(), model);
        QCOMPARE(w.manager.model().autoHiddenTabs(w.window, edge), order);
        QCOMPARE(w.rail(edge), rail);
        QCOMPARE(rail->buttons(), buttons);
        QCOMPARE(w.workspace.content(pane), content);
        w.dock()->showRailInsertion(std::nullopt, -1, 0);
        QVERIFY(rail->insertionPreviewRect().isEmpty());
        QCOMPARE(w.manager.model().toJson(), model);
        QCOMPARE(w.workspace.content(pane), content);
        QVERIFY(w.manager.model().validate().ok);
    }

    // A clipped rail title keeps its full text in the model and the
    // accessible name; the button, the length a drag reserves for the tab
    // and the gap it opens agree. Clipping off gives the whole title back.
    void clippedTitlesKeepTheirTextAndSizeTheGap_data()
    {
        QTest::addColumn<int>("edge"); QTest::addColumn<bool>("decorated");
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            for (const bool decorated : {false, true})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(int(edge)).arg(decorated ? "decorated" : "plain")))
                    << int(edge) << decorated;
    }
    void clippedTitlesKeepTheirTextAndSizeTheGap()
    {
        QFETCH(bool, decorated);
        const auto edge = rowEdge();
        Workspace w;
        auto appearance = w.manager.tabAppearance();
        appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 77;
        appearance.showSidebarIcons = decorated; appearance.showSidebarNumbers = decorated;
        QVERIFY(w.manager.setTabAppearance(appearance));
        const QString title(25, QLatin1Char('W'));
        const auto side = w.addSide(edge, title);
        QVERIFY(w.show());
        QTRY_VERIFY(w.button(edge, side));
        auto* button = w.button(edge, side);
        const int length = along(edge, button->size());
        const int natural = RailButtonItem::extent(title, decorated, decorated ? 1 : 0, w.rail(edge)->thickness(), false, 0);
        QVERIFY(length < natural);
        QCOMPARE(w.dock()->railExtent(edge, {side}), length);
        w.dock()->showRailInsertion(edge, 1, length);
        const auto gap = w.rail(edge)->insertionPreviewRect();
        QCOMPARE(along(edge, QSizeF(gap.size())), length);
        QCOMPARE(w.rail(edge)->insertionIndex(gap.center()), 1);
        w.dock()->showRailInsertion(std::nullopt, -1, 0);
        QCOMPARE(button->title(), title);
        QCOMPARE(QAccessible::queryAccessibleInterface(button)->text(QAccessible::Name), title);
        QCOMPARE(w.manager.model().tab(side)->title, title);

        appearance.clipSidebarTitles = false;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_COMPARE(along(edge, w.button(edge, side)->size()), natural);
        QCOMPARE(w.dock()->railExtent(edge, {side}), natural);
        QCOMPARE(w.manager.model().tab(side)->title, title);
    }

    // A title shorter than the limit is not stretched to it; a zero limit
    // leaves the rail's thickness; a title too long for any item stops at
    // the label limit, across no thicker than its text, still whole.
    void titleLengthsStayWithinTheirLimits()
    {
        const int thickness = defaultTheme().metrics.edgeThickness;
        QCOMPARE(RailButtonItem::extent(QStringLiteral("i"), false, 0, thickness, true, 160),
                 RailButtonItem::extent(QStringLiteral("i"), false, 0, thickness, false, 160));
        QCOMPARE(RailButtonItem::extent(QString(25, QLatin1Char('W')), false, 0, thickness, true, 0), thickness);

        // Measure only: no window, so nothing is drawn at this length.
        const auto original = QGuiApplication::font();
        auto font = original; font.setPixelSize(1024);
        QGuiApplication::setFont(font);
        const QString title(24000, QLatin1Char('W'));
        QVERIFY(qint64(QFontMetrics(font).horizontalAdvance(title)) > tabLabelMaximumExtent);
        const int extent = RailButtonItem::extent(title, true, 123, thickness, false, 0);
        for (const bool vertical : {false, true}) {
            RailButtonItem button(defaultTheme(), QUuid::createUuid(), title, vertical, thickness);
            const auto size = button.preferredSize();
            QCOMPARE(vertical ? size.height() : size.width(), tabLabelMaximumExtent);
            const int across = vertical ? size.width() : size.height();
            QVERIFY(across >= thickness); QVERIFY(across < 4 * 1024);
            QCOMPARE(button.title(), title);
        }
        QGuiApplication::setFont(original);
        QCOMPARE(extent, tabLabelMaximumExtent);
    }

    // The rail is rebuilt as the title limit changes; the tab at the
    // track's leading edge stays there instead of the raw offset now
    // pointing into other tabs.
    void titleLengthChangesKeepTheLeadingTabInPlace()
    {
        Workspace w(QSize(700, 500));
        auto appearance = w.manager.tabAppearance();
        appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 160;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QVector<TabId> side;
        for (int index = 0; index < 25; ++index)
            side << w.addSide(Edge::Left, QStringLiteral("Side %1 ").arg(index) + QString(30, QLatin1Char('W')));
        QVERIFY(w.show());
        QTRY_VERIFY(w.rail(Edge::Left) && w.rail(Edge::Left)->buttons().size() == 25);
        const auto leading = [&] {
            auto* button = w.button(Edge::Left, side[8]);
            return button ? int(button->mapToGlobal(QPointF()).y()) - w.rail(Edge::Left)->viewportRectGlobal().top() : INT_MIN;
        };
        auto* rail = w.rail(Edge::Left);
        QVERIFY(rail->maximumOffset() > 0);
        rail->restoreScrollOffset(rail->scrollOffset() + leading());
        QCOMPARE(leading(), 0);
        for (const int length : {40, 300, 0, 160}) {
            appearance.maximumSidebarTitleWidth = length;
            QVERIFY(w.manager.setTabAppearance(appearance));
            QCoreApplication::processEvents(); QCoreApplication::processEvents();
            // The buttons took their new length.
            auto* button = w.button(Edge::Left, side[8]);
            QCOMPARE(int(button->height()), button->preferredSize().height());
            if (w.rail(Edge::Left)->maximumOffset() < int(button->y())) {
                // Too short to scroll that far: the track ends at its last tab.
                QCOMPARE(w.rail(Edge::Left)->scrollOffset(), w.rail(Edge::Left)->maximumOffset());
                continue;
            }
            QCOMPARE(leading(), 0);
        }
    }

    // The sidebar's icon and number settings are its own: the strips' do not
    // reach the rails. A tab's own icon setting holds on the strip and on the
    // rail, whatever the sidebar setting; numbers run along the whole rail
    // across its groups and follow a reorder.
    void sidebarIconsAndNumbersHaveTheirOwnSettings_data() { addEdges(); }
    void sidebarIconsAndNumbersHaveTheirOwnSettings()
    {
        const auto edge = rowEdge();
        Workspace w;
        const auto center = w.center;
        const QVector<QString> titles{QStringLiteral("Side A"), QStringLiteral("Side B"), QStringLiteral("Separate group")};
        QVector<TabId> ids;
        ids << w.addSide(edge, titles[0]);
        const auto firstGroup = w.manager.model().groupForTab(ids[0]);
        ids << w.addSide(edge, titles[1], firstGroup) << w.addSide(edge, titles[2]);
        QVERIFY(w.manager.model().groupForTab(ids[2]) != firstGroup);
        QVERIFY(w.manager.setTabIconVisible(ids[1], false));
        QVERIFY(w.show());
        QTRY_VERIFY(w.rail(edge) && w.rail(edge)->buttons().size() == 3);
        QVector<QPointer<QQuickItem>> contents;
        for (const auto id : ids) {
            contents << w.workspace.content(w.manager.model().tab(id)->activePane);
            QVERIFY(contents.last());
        }
        const auto expect = [&](const QVector<bool>& icons, const QVector<int>& numbers) {
            for (int index = 0; index < ids.size(); ++index) {
                auto* button = w.button(edge, ids[index]);
                if (!button) return false;
                if (button->showsIcon() != icons[index] || button->number() != numbers[index] || button->title() != titles[index]) return false;
            }
            return true;
        };
        QVERIFY(expect({false, false, false}, {0, 0, 0}));
        // The center strip shows the tab's own icon; its setting is the host's.
        const auto centerIcon = [&] {
            auto* group = w.dock()->group(w.manager.model().groupForTab(center));
            return !group->tabBar()->controller().tabIcon(0).isNull();
        };
        QVERIFY(centerIcon());
        QVERIFY(w.manager.setTabIconVisible(center, false));
        QTRY_VERIFY(!centerIcon()); QVERIFY(!w.manager.tabOptions(center).showIcon);
        QVERIFY(w.manager.setTabIconVisible(center, true));
        QTRY_VERIFY(centerIcon()); QVERIFY(w.manager.tabOptions(center).showIcon);

        auto appearance = w.manager.tabAppearance();
        appearance.showNumbers = true; appearance.showIcons = false;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_VERIFY(expect({false, false, false}, {0, 0, 0}));
        appearance.showSidebarNumbers = true; appearance.showSidebarIcons = true;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_VERIFY(expect({true, false, true}, {1, 2, 3}));
        // Turning the sidebar's icons off and on keeps the tab's own choice.
        appearance.showSidebarIcons = false;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_VERIFY(expect({false, false, false}, {1, 2, 3}));
        QVERIFY(w.manager.tabOptions(ids[0]).showIcon); QVERIFY(!w.manager.tabOptions(ids[1]).showIcon);
        appearance.showSidebarIcons = true;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_VERIFY(expect({true, false, true}, {1, 2, 3}));
        QVERIFY(w.manager.setTabIconVisible(ids[1], true));
        QTRY_VERIFY(expect({true, true, true}, {1, 2, 3}));
        QVERIFY(w.manager.setTabIconVisible(ids[1], false));
        QTRY_VERIFY(expect({true, false, true}, {1, 2, 3}));
        QVERIFY(w.manager.moveTab(ids[1], firstGroup, Placement::Center, 0));
        QCOMPARE(w.manager.model().group(firstGroup)->tabs, (QVector<TabId>{ids[1], ids[0]}));
        QTRY_VERIFY(expect({true, false, true}, {2, 1, 3}));
        appearance.showSidebarNumbers = false;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QTRY_VERIFY(expect({true, false, true}, {0, 0, 0}));
        for (int index = 0; index < ids.size(); ++index) {
            QCOMPARE(w.workspace.content(w.manager.model().tab(ids[index])->activePane), contents[index].data());
            QCOMPARE(w.manager.model().tab(ids[index])->title, titles[index]);
        }
        QVERIFY(w.manager.model().validate().ok);
    }

    // Strip tabs, central or pinned, clip to the tabs' limit and rail
    // buttons to the sidebar's, each setting alone; every title stays whole.
    void eachTitleLimitAppliesToItsOwnTabs()
    {
        Workspace w;
        auto appearance = w.manager.tabAppearance();
        appearance.showIcons = false; appearance.showSidebarIcons = false;
        appearance.showNumbers = false; appearance.showSidebarNumbers = false;
        appearance.maximumTitleWidth = 73; appearance.maximumSidebarTitleWidth = 137;
        QVERIFY(w.manager.setTabAppearance(appearance));
        const QString title(25, QLatin1Char('W'));
        const auto regular = w.manager.addTab(w.window, {title, QStringLiteral("test"), {}});
        const auto pinned = w.manager.addTab(w.window, {title, QStringLiteral("test"), {}});
        QVERIFY(w.manager.moveTabToEdge(pinned, Edge::Left, true));
        const auto sidebar = w.addSide(Edge::Right, title);
        QVERIFY(w.show());
        QTRY_VERIFY(w.button(Edge::Right, sidebar));
        const auto stripWidth = [&](TabId tab) {
            const auto group = w.manager.model().groupForTab(tab);
            const auto& strip = w.dock()->group(group)->tabBar()->controller();
            const int index = int(w.manager.model().group(group)->tabs.indexOf(tab));
            return strip.tabText(index) == title ? strip.tabRect(index).width() : -1;
        };
        const auto railLength = [&] {
            auto* button = w.button(Edge::Right, sidebar);
            return button && button->title() == title ? int(button->height()) : -1;
        };
        const auto apply = [&](bool tabs, bool rail) {
            appearance.clipTitles = tabs; appearance.clipSidebarTitles = rail;
            QVERIFY(w.manager.setTabAppearance(appearance));
            QCoreApplication::processEvents();
        };
        apply(false, false);
        const int regularNatural = stripWidth(regular), pinnedNatural = stripWidth(pinned), railNatural = railLength();
        QVERIFY(regularNatural > 0); QVERIFY(pinnedNatural > 0); QVERIFY(railNatural > 0);
        const int thickness = w.rail(Edge::Right)->thickness();
        const int railClipped = RailButtonItem::extent(title, false, 0, thickness, true, 137);
        QVERIFY(railClipped < railNatural);
        QVERIFY(railClipped != RailButtonItem::extent(title, false, 0, thickness, true, 73));
        apply(true, false);
        const int regularClipped = stripWidth(regular);
        QVERIFY(regularClipped > 0); QVERIFY(regularClipped < regularNatural);
        QCOMPARE(stripWidth(pinned), regularClipped); QVERIFY(regularClipped < pinnedNatural);
        QCOMPARE(railLength(), railNatural);
        apply(false, true);
        QCOMPARE(stripWidth(regular), regularNatural); QCOMPARE(stripWidth(pinned), pinnedNatural);
        QCOMPARE(railLength(), railClipped);
        apply(true, true);
        QCOMPARE(stripWidth(regular), regularClipped); QCOMPARE(stripWidth(pinned), regularClipped);
        QCOMPARE(railLength(), railClipped);
        for (const auto tab : {regular, pinned, sidebar}) QCOMPARE(w.manager.model().tab(tab)->title, title);
    }

    // A setting change relabels the rail in place: the same buttons with
    // their new length and number, the open panel and its content stay, and
    // the window saves the new setting.
    void settingChangesRelabelTheRailInPlace()
    {
        Workspace w;
        auto appearance = w.manager.tabAppearance();
        appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 160;
        QVERIFY(w.manager.setTabAppearance(appearance));
        const auto side = w.addSide(Edge::Left, QString(30, QLatin1Char('W')));
        QVERIFY(w.show());
        QTRY_VERIFY(w.button(Edge::Left, side));
        QVERIFY(w.manager.activateTab(side));
        QTRY_VERIFY(w.dock()->peek());
        const QPointer<QQuickItem> peek = w.dock()->peek();
        const QPointer<QQuickItem> content = w.workspace.content(w.manager.model().tab(side)->activePane);
        QTRY_VERIFY(shown(content));
        const QPointer<RailButtonItem> button = w.button(Edge::Left, side);
        const int before = int(button->height());
        QCoreApplication::processEvents();
        QSignalSpy changes(&w.manager, &WindowManager::layoutChanged);
        appearance.maximumSidebarTitleWidth = 40;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QCoreApplication::processEvents();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(w.button(Edge::Left, side), button.data());
        QCOMPARE(int(button->height()), before - 120);
        QVERIFY(peek); QCOMPARE(w.dock()->peek(), peek.data()); QVERIFY(peek->isVisible());
        QVERIFY(shown(content));
        appearance.showSidebarNumbers = true;
        QVERIFY(w.manager.setTabAppearance(appearance));
        QCoreApplication::processEvents();
        QCOMPARE(w.button(Edge::Left, side), button.data());
        QCOMPARE(button->number(), 1);
        QVERIFY(peek); QVERIFY(peek->isVisible()); QVERIFY(shown(content));
        QCOMPARE(w.manager.saveLayout().value(QStringLiteral("tabAppearance")).toObject()
                     .value(QStringLiteral("maximumSidebarTitleWidth")).toInt(), 40);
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
    void buttonsFollowTheInterfaceFont_data()
    {
        QTest::addColumn<int>("edge"); QTest::addColumn<bool>("startup");
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            for (const bool startup : {false, true})
                QTest::newRow(qPrintable(QStringLiteral("%1-%2").arg(int(edge)).arg(startup ? "startup" : "live")))
                    << int(edge) << startup;
    }
    // A sidebar button measures its number, icon and title in the interface
    // font and scale, set before the window opens or while it is open.
    void buttonsFollowTheInterfaceFont()
    {
        QFETCH(bool, startup);
        const auto edge = rowEdge();
        InterfaceAppearanceController controller;
        auto value = controller.appearance(); value.fontFamily = "serif"; value.fontSize = 26; value.zoomLevel = 0.5;
        if (startup) QVERIFY(controller.setAppearance(value));
        Workspace w;
        auto appearance = w.manager.tabAppearance();
        appearance.showSidebarIcons = true; appearance.showSidebarNumbers = true; appearance.clipSidebarTitles = false;
        QVERIFY(w.manager.setTabAppearance(appearance));
        const auto title = QStringLiteral("A wide sidebar label");
        const auto side = w.addSide(edge, title);
        QVERIFY(w.show());
        QTRY_VERIFY(w.button(edge, side));
        const auto natural = [&] { return RailButtonItem::extent(title, true, 1, w.rail(edge)->thickness(), false, 0); };
        QTRY_COMPARE(along(edge, w.button(edge, side)->size()), natural());
        const int before = natural();
        if (!startup) {
            QVERIFY(controller.setAppearance(value));
            QVERIFY(natural() > before);
            QTRY_COMPARE(along(edge, w.button(edge, side)->size()), natural());
        }
        QCOMPARE(QGuiApplication::font().families(), controller.font().families());
        QCOMPARE(w.dock()->railExtent(edge, {side}), natural());
    }
};

QTEST_MAIN(QuickRailTest)
#include "quick_rail_test.moc"
