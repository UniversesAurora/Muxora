// SPDX-License-Identifier: MIT
#include "quick_menu_test_support.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick/dock_surface_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/edge_bar_item.hpp"
#include "quick_tabs.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
using namespace quick_menu_test;

namespace {

void processDeletes()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }

// A shown workspace window and its dock.
struct Shown {
    WindowManager manager;
    QuickWorkspace workspace{manager};
    WindowId window = manager.createWindow();
    QQuickWindow* view = nullptr;
    Shown() { workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    bool show()
    {
        if (!QTest::qWaitFor([&] { return workspace.window(window) != nullptr; })) return false;
        view = workspace.window(window);
        view->requestActivate();
        return QTest::qWaitForWindowActive(view);
    }
    quick::DockSurfaceItem* dock() const { return view->contentItem()->findChild<quick::DockSurfaceItem*>(); }
    quick::EdgeBarItem* bar(Edge edge) const { return dock()->edgeBar(edge); }
    void rightClick(Edge edge, TabId tab) const
    {
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, view->mapFromGlobal(test::tabPoint(bar(edge), tab)));
    }
    QQuickItem* peekClose() const { return namedItem(dock()->peek(), QStringLiteral("PeekCloseButton")); }
};

} // namespace

class SidebarMenuTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { processDeletes(); }
    void peekCloseRemovesTheActualTab();
    void rejectedPeekCloseKeepsThePanelAndContent();
    void sidebarContextMenuUsesTheExistingTabCommands();
    void sidebarContextMenuCanPinTheClickedInactiveTab();
};

// The panel's close button asks the guard about its own tab and closes it
// with its content and its place at the side.
void SidebarMenuTest::peekCloseRemovesTheActualTab()
{
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {QStringLiteral("side"), {}, {}});
    const auto pane = manager.model().tab(tab)->activePane;
    const auto kept = manager.addTab(s.window, {QStringLiteral("kept"), {}, {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge::Right));
    int approvals = 0;
    QVector<TabId> approved;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) { ++approvals; approved = tabs; return true; });
    QVERIFY(s.show());
    QVERIFY(manager.activateTab(tab));
    QTRY_VERIFY(s.dock()->peek());
    QPointer<quick::PeekItem> peek = s.dock()->peek();
    QTRY_VERIFY(s.workspace.content(pane));
    QPointer<QQuickItem> content = s.workspace.content(pane);
    auto* close = s.peekClose(); QVERIFY(close);
    QTRY_VERIFY(close->isVisible() && close->width() > 0);
    QTest::mouseClick(s.view, Qt::LeftButton, Qt::NoModifier, centre(close));
    QTRY_COMPARE(approvals, 1);
    QCOMPARE(approved, QVector<TabId>{tab});
    QVERIFY(!manager.model().tab(tab));
    QVERIFY(manager.model().tab(kept));
    processDeletes();
    QTRY_VERIFY(peek.isNull());
    QTRY_VERIFY(!s.bar(Edge::Right)->shown());
    QTRY_VERIFY(content.isNull());
    QVERIFY(manager.model().validate().ok);
}

// A close the guard refuses leaves the panel open with the same content.
void SidebarMenuTest::rejectedPeekCloseKeepsThePanelAndContent()
{
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {QStringLiteral("guarded"), {}, {}});
    const auto pane = manager.model().tab(tab)->activePane;
    QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
    int approvals = 0;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) { ++approvals; return tabs != QVector<TabId>{tab}; });
    QVERIFY(s.show());
    QVERIFY(manager.activateTab(tab));
    QTRY_VERIFY(s.dock()->peek());
    QPointer<quick::PeekItem> peek = s.dock()->peek();
    QTRY_VERIFY(s.workspace.content(pane));
    QPointer<QQuickItem> content = s.workspace.content(pane);
    content->setObjectName(QStringLiteral("retained contents"));
    auto* close = s.peekClose(); QVERIFY(close);
    QTRY_VERIFY(close->isVisible() && close->width() > 0);
    QTest::mouseClick(s.view, Qt::LeftButton, Qt::NoModifier, centre(close));
    processDeletes();
    QCOMPARE(approvals, 1);
    QVERIFY(manager.model().tab(tab));
    QVERIFY(peek && peek->isVisible());
    QVERIFY(content && content->isVisible());
    QCOMPARE(s.workspace.content(pane), content.data());
    QCOMPARE(content->objectName(), QStringLiteral("retained contents"));
    QVERIFY(peek->isAncestorOf(content));
    QVERIFY(s.bar(Edge::Left)->shown());
}

// The menu of a tab put away offers the tab commands of a strip's tab, and opening
// it changes neither the selection nor the layout nor opens the panel.
void SidebarMenuTest::sidebarContextMenuUsesTheExistingTabCommands()
{
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {QStringLiteral("side"), {}, {}});
    const auto active = manager.addTab(s.window, {QStringLiteral("central"), {}, {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge::Top));
    QVERIFY(s.show());
    QVERIFY(manager.activateTab(active));
    const auto original = manager.model().toJson();
    QVERIFY(test::pointAtTab(s.bar(Edge::Top), tab));
    s.rightClick(Edge::Top, tab);
    QTRY_VERIFY(popup(s.view));
    auto* menu = popup(s.view); QVERIFY(QTest::qWaitForWindowExposed(menu));
    QCOMPARE(manager.context(s.window).tab, active);
    QCOMPARE(manager.model().toJson(), original);
    QVERIFY(!s.dock()->peek());
    const auto shown = [&](const QString& id) {
        const auto* row = namedItem(menu->contentItem(), id);
        return row && row->isVisible();
    };
    QTRY_VERIFY(shown(QStringLiteral("workspace.closeTab")));
    QVERIFY(shown(QStringLiteral("workspace.pinTab")));
    QVERIFY(!shown(QStringLiteral("workspace.unpinTab")));
    QTest::keyClick(menu, Qt::Key_Escape);
    QTRY_VERIFY(!popup(s.view));
    QVERIFY(manager.model().tab(tab));
    QCOMPARE(manager.context(s.window).tab, active);
    QCOMPARE(manager.model().toJson(), original);
    QVERIFY(!s.dock()->peek());
}

// Pinning from the menu of an inactive tab put away pins that tab, while its
// group's active tab stays there; the menu leaves the selection.
void SidebarMenuTest::sidebarContextMenuCanPinTheClickedInactiveTab()
{
    Shown s;
    auto& manager = s.manager;
    const auto clicked = manager.addTab(s.window, {QStringLiteral("clicked"), {}, {}});
    const auto other = manager.addTab(s.window, {QStringLiteral("other"), {}, {}});
    QVERIFY(manager.moveTabToEdge(clicked, Edge::Left));
    QVERIFY(manager.moveTab(other, manager.model().groupForTab(clicked)));
    QVERIFY(s.show());
    QVERIFY(manager.activateTab(other));
    QTRY_VERIFY(s.workspace.content(manager.model().tab(clicked)->activePane));
    QPointer<QQuickItem> content = s.workspace.content(manager.model().tab(clicked)->activePane);
    QVERIFY(test::pointAtTab(s.bar(Edge::Left), clicked));
    s.rightClick(Edge::Left, clicked);
    QTRY_VERIFY(popup(s.view));
    auto* menu = popup(s.view); QVERIFY(QTest::qWaitForWindowExposed(menu));
    QCOMPARE(manager.context(s.window).tab, other);
    QVERIFY(!content->isVisible());
    auto* pin = namedItem(menu->contentItem(), QStringLiteral("workspace.pinTab")); QVERIFY(pin);
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, centre(pin));
    QTRY_COMPARE(manager.model().group(manager.model().groupForTab(clicked))->location, GroupLocation::Pinned);
    QCOMPARE(manager.model().group(manager.model().groupForTab(other))->location, GroupLocation::AutoHide);
    QTRY_COMPARE(s.workspace.content(manager.model().tab(clicked)->activePane), content.data());
    QVERIFY(content);
}

WINDOW_SYSTEM_TEST_MAIN(SidebarMenuTest, "sidebar-menu", Gui)
#include "sidebar_menu_test.moc"
