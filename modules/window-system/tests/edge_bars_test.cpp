// SPDX-License-Identifier: MIT
// The bars of panels put away at the sides of a window, by pointer and
// keyboard. Dragging tabs into and out of them is in quick-drag-drops, the
// sizes of the panels in peek-size.
#include "quick/dock_surface_item.hpp"
#include "quick/edge_bar_item.hpp"
#include "quick/peek_item.hpp"
#include "quick_tabs.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAccessible>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
#include <QWheelEvent>

using namespace window_system;
using namespace window_system::quick;

namespace {
void addEdges()
{
    QTest::addColumn<Edge>("edge");
    QTest::newRow("left") << Edge::Left;
    QTest::newRow("right") << Edge::Right;
    QTest::newRow("top") << Edge::Top;
    QTest::newRow("bottom") << Edge::Bottom;
}

// A page that takes the keyboard.
class Page final : public QQuickItem {
public:
    Page() { setActiveFocusOnTab(true); }
    bool editing = false;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (editing && event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
            editing = false;
            event->accept();
            return;
        }
        QQuickItem::keyPressEvent(event);
    }
};

// A window with a central tab, and panels put away at one side.
struct Fixture {
    explicit Fixture(Edge edge, int count = 3) : edge(edge)
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new Page; });
        window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(900, 600)});
        center = manager.addTab(window, {QStringLiteral("Center")});
        for (int index = 0; index < count; ++index) {
            tabs << manager.addTab(window, {QStringLiteral("Panel %1").arg(index)});
            manager.moveTabToEdge(tabs.last(), edge);
        }
        manager.activateTab(center);
    }
    bool show()
    {
        if (!QTest::qWaitFor([&] { return workspace.window(window); })) return false;
        view = workspace.window(window);
        dock = view->contentItem()->findChild<DockSurfaceItem*>();
        bar = dock->edgeBar(edge);
        view->requestActivate();
        return QTest::qWaitForWindowActive(view) && QTest::qWaitFor([&] { return bar->shown() && bar->view(); });
    }
    [[nodiscard]] QPoint inView(QPoint global) const { return view->mapFromGlobal(global); }
    void click(TabId tab) const { QTest::mouseClick(view, Qt::LeftButton, {}, inView(test::tabPoint(bar, tab))); }
    void leave() const { QTest::mouseMove(view, view->contentItem()->boundingRect().center().toPoint()); }
    [[nodiscard]] QRect panel() const
    {
        const auto* peek = dock->peek();
        return peek ? QRectF(peek->mapToGlobal(peek->place().topLeft()), peek->place().size()).toRect() : QRect();
    }
    [[nodiscard]] QQuickItem* content(TabId tab) const { return workspace.content(manager.model().tab(tab)->activePane); }

    WindowManager manager;
    QuickWorkspace workspace{manager};
    Edge edge;
    WindowId window;
    TabId center;
    QVector<TabId> tabs;
    QQuickWindow* view = nullptr;
    DockSurfaceItem* dock = nullptr;
    EdgeBarItem* bar = nullptr;
};
} // namespace

class EdgeBarsTest final : public QObject {
    Q_OBJECT
private slots:
    // The bar at a side only comes over the content for the pointer, and
    // takes no room from it otherwise.
    void barAtASideComesForThePointerAndGoes_data()
    {
        QTest::addColumn<Edge>("edge");
        QTest::newRow("left") << Edge::Left;
        QTest::newRow("right") << Edge::Right;
    }
    void barAtASideComesForThePointerAndGoes()
    {
        QFETCH(Edge, edge);
        Fixture f(edge);
        QVERIFY(f.show());
        const auto room = f.dock->centralRectGlobal();
        QVERIFY(!test::tabReady(f.bar, f.tabs[1]));
        QVERIFY(test::pointAtTab(f.bar, f.tabs[1]));
        // On its way to the tab the pointer stays on the bar.
        QTest::mouseMove(f.view, f.inView(test::tabPoint(f.bar, f.tabs[1])));
        QVERIFY(test::tabReady(f.bar, f.tabs[1]));
        QCOMPARE(f.dock->centralRectGlobal(), room);
        f.leave();
        QTRY_VERIFY(!test::tabReady(f.bar, f.tabs[1]));
        QVERIFY(f.manager.setSideBarsVisible(f.window, false));
        QTRY_VERIFY(!f.bar->shown());
        QCOMPARE(f.dock->centralRectGlobal(), room);
    }

    // The names come out while a panel is open too, and it makes way.
    void namesComeOutBesideAnOpenPanel_data() { barAtASideComesForThePointerAndGoes_data(); }
    void namesComeOutBesideAnOpenPanel()
    {
        QFETCH(Edge, edge);
        Fixture f(edge);
        QVERIFY(f.show());
        QVERIFY(test::pointAtTab(f.bar, f.tabs[0]));
        const int named = f.bar->barRectGlobal().width();
        f.click(f.tabs[0]);
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[0]);
        f.leave();
        const auto beside = [&] {
            const auto bar = f.bar->barRectGlobal(), panel = f.panel();
            return edge == Edge::Left ? panel.left() - bar.right() : bar.left() - panel.right();
        };
        QTRY_VERIFY(f.bar->barRectGlobal().width() < named);
        QVERIFY(test::tabReady(f.bar, f.tabs[2]));
        QTRY_VERIFY(beside() > 0);
        QVERIFY(test::pointAtTab(f.bar, f.tabs[2]));
        QTRY_COMPARE(f.bar->barRectGlobal().width(), named);
        QTRY_VERIFY(beside() > 0);
        QCOMPARE(f.dock->peekTab(), f.tabs[0]);
    }

    // A click opens a panel, another one closes it, one on another tab
    // changes over, and a double click pins the one it is on.
    void clicksOpenAndCloseAndADoubleClickPins_data() { addEdges(); }
    void clicksOpenAndCloseAndADoubleClickPins()
    {
        QFETCH(Edge, edge);
        Fixture f(edge);
        QVERIFY(f.show());
        const auto click = [&](TabId tab) { return test::pointAtTab(f.bar, tab) && (f.click(tab), true); };
        QVERIFY(click(f.tabs[0]));
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[0]);
        QVERIFY(click(f.tabs[1]));
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[1]);
        QVERIFY(click(f.tabs[1]));
        QTRY_VERIFY(!f.dock->peek());
        QVERIFY(test::pointAtTab(f.bar, f.tabs[2]));
        QTest::mouseDClick(f.view, Qt::LeftButton, {}, f.inView(test::tabPoint(f.bar, f.tabs[2])));
        QTRY_COMPARE(f.manager.model().group(f.manager.model().groupForTab(f.tabs[2]))->location, GroupLocation::Pinned);
        QCOMPARE(f.manager.model().autoHiddenTabs(f.window, edge), (QVector<TabId>{f.tabs[0], f.tabs[1]}));
        QTRY_VERIFY(!f.dock->peek());
        QTRY_VERIFY(f.content(f.tabs[2])->isVisible());
    }

    // An open panel has the keys. Closed, whatever had them before has them
    // again.
    void closedPanelGivesTheKeysBack()
    {
        Fixture f(Edge::Left);
        QVERIFY(f.show());
        QTRY_VERIFY(f.content(f.center) && f.content(f.center)->hasActiveFocus());
        QVERIFY(test::pointAtTab(f.bar, f.tabs[0]));
        f.click(f.tabs[0]);
        QTRY_VERIFY(f.content(f.tabs[0]) && f.content(f.tabs[0])->hasActiveFocus());
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(f.content(f.center)->hasActiveFocus());
        QCOMPARE(f.manager.context(f.window).tab, f.center);
        QVERIFY(!f.dock->peek());
    }

    // The bar comes out for the keyboard, whose arrows open the panels, and a
    // screen reader can name and open each.
    void keysAndAScreenReaderOpenPanels()
    {
        Fixture f(Edge::Left);
        QVERIFY(f.show());
        auto* tabs = f.bar->view()->findChild<QQuickItem*>(QStringLiteral("EdgeTabs"));
        QVERIFY(tabs);
        tabs->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(test::tabReady(f.bar, f.tabs[0]));
        QTest::keyClick(f.view, Qt::Key_Down);
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[0]);
        tabs->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(f.view, Qt::Key_Down);
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[1]);

        auto* third = QAccessible::queryAccessibleInterface(test::tabItem(f.bar, f.tabs[2]));
        QVERIFY(third);
        QCOMPARE(third->text(QAccessible::Name), QStringLiteral("Panel 2"));
        third->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QTRY_COMPARE(f.dock->peekTab(), f.tabs[2]);
    }

    // Of more panels than there is room for, a wheel brings the rest.
    void wheelBringsThePanelsThatDoNotFit()
    {
        Fixture f(Edge::Left, 30);
        QVERIFY(f.show());
        QVERIFY(test::pointAtTab(f.bar, f.tabs[1]));
        QVERIFY(!f.bar->barRectGlobal().contains(test::tabPoint(f.bar, f.tabs.last())));
        const auto at = f.bar->barRectGlobal().center();
        QTest::mouseMove(f.view, f.inView(at));
        QTRY_VERIFY([&] {
            QWheelEvent wheel(QPointF(f.inView(at)), QPointF(at), {}, QPoint(0, -360), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(f.view, &wheel);
            return test::tabReady(f.bar, f.tabs.last());
        }());
        QVERIFY(!f.dock->peek());
        f.click(f.tabs.last());
        QTRY_COMPARE(f.dock->peekTab(), f.tabs.last());
    }

    // Numbers run along the whole side, across its groups, and follow the
    // order; turning them on leaves the open panel as it is.
    void numbersRunAlongTheSide()
    {
        Fixture f(Edge::Right);
        QVERIFY(f.manager.moveTab(f.tabs[1], f.manager.model().groupForTab(f.tabs[0])));
        QVERIFY(f.show());
        QVERIFY(f.manager.activateTab(f.tabs[0]));
        QTRY_VERIFY(f.dock->peek());
        const QPointer<PeekItem> panel = f.dock->peek();
        const auto titles = [&] {
            QStringList found;
            for (const auto& row : f.bar->tabs()->rows()) found << row.title.simplified();
            return found;
        };
        QCOMPARE(titles(), (QStringList{"Panel 0", "Panel 1", "Panel 2"}));
        auto appearance = f.manager.tabAppearance();
        appearance.showSidebarNumbers = true;
        QVERIFY(f.manager.setTabAppearance(appearance));
        QTRY_COMPARE(titles(), (QStringList{"1 Panel 0", "2 Panel 1", "3 Panel 2"}));
        QCOMPARE(f.dock->peek(), panel.data());
        QVERIFY(f.content(f.tabs[0])->isVisible());
        QVERIFY(f.manager.moveTab(f.tabs[1], f.manager.model().groupForTab(f.tabs[0]), Placement::Center, 0));
        QTRY_COMPARE(titles(), (QStringList{"1 Panel 1", "2 Panel 0", "3 Panel 2"}));
    }

    // Prevents a peek panel from swallowing Escape before an active editor
    // inside it cancels, or closing on modified Escape (e.g. Ctrl+Esc).
    void escapeCancelsInternalControlBeforeClosingPeek()
    {
        Fixture f(Edge::Left);
        QVERIFY(f.show());
        QVERIFY(test::pointAtTab(f.bar, f.tabs[0]));
        f.click(f.tabs[0]);
        auto* page = dynamic_cast<Page*>(f.content(f.tabs[0]));
        QVERIFY(page);
        QTRY_VERIFY(page->hasActiveFocus());
        page->editing = true;

        QTest::keyClick(f.view, Qt::Key_Escape, Qt::ControlModifier);
        QVERIFY(page->editing);
        QVERIFY(f.dock->peek());

        QTest::keyClick(f.view, Qt::Key_Escape);
        QVERIFY(!page->editing);
        QVERIFY(f.dock->peek());

        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(!f.dock->peek());
    }
};

WINDOW_SYSTEM_TEST_MAIN(EdgeBarsTest, "edge-bars", Gui)
#include "edge_bars_test.moc"
