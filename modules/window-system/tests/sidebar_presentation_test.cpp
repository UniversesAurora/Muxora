// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "quick/dock_surface_item.hpp"
#include "quick/button_item.hpp"
#include "quick/peek_item.hpp"
#include "commands/menu_definition.hpp"
#include "commands/menu_description.hpp"
#include <QApplication>
#include <QJsonArray>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <optional>

using namespace window_system;

namespace {
quick::DockSurfaceItem* surfaceOf(QuickWorkspace& workspace, WindowId id)
{
    auto* window = workspace.window(id);
    return window ? window->contentItem()->findChild<quick::DockSurfaceItem*>() : nullptr;
}

// The window menu entry of a command, as its menu bar shows it.
std::optional<MenuItemDescription> menuEntry(const QVector<MenuItemDescription>& items, const QString& command)
{
    for (const auto& item : items) {
        if (item.commandId == command) return item;
        if (auto found = menuEntry(item.children, command)) return found;
    }
    return std::nullopt;
}
} // namespace

class SidebarPresentationTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void hidingKeepsPinnedContentAndCentralTabs_data();
    void hidingKeepsPinnedContentAndCentralTabs();
    void firstPinUsesTheOuterPartition_data();
    void firstPinUsesTheOuterPartition();
    void bulkFirstPinPreservesTheNewGroupOrder_data();
    void bulkFirstPinPreservesTheNewGroupOrder();
    void visibilityRestoresAndRejectsMalformedSnapshots();
    void hiddenRailsDoNotOccupySpaceWhenExplicitlyOpeningATab();
};

void SidebarPresentationTest::hidingKeepsPinnedContentAndCentralTabs_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<bool>("floating");
    for (int edge = 0; edge < 4; ++edge) for (bool floating : {false, true})
        QTest::newRow(qPrintable(QString("edge-%1-%2").arg(edge).arg(floating))) << edge << floating;
}
// Hiding the sidebars of one window closes its open panel and keeps its
// pinned content and central tab bars; new rails follow the setting.
void SidebarPresentationTest::hidingKeepsPinnedContentAndCentralTabs()
{
    QFETCH(int, edge); QFETCH(bool, floating);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto id = floating ? manager.createWindow(WindowKind::Floating, {}, root) : root;
    const auto central = manager.addTab(id, {"central", "label", {}});
    const auto pinned = manager.addTab(id, {"pinned", "label", {}});
    QVERIFY(manager.moveTabToEdge(pinned, Edge(edge), true));
    const auto hidden = manager.addTab(id, {"hidden", "label", {}});
    QVERIFY(manager.moveTabToEdge(hidden, Edge(edge)));
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    window->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(window));
    auto* surface = surfaceOf(workspace, id); QVERIFY(surface);
    const QPointer<QQuickItem> pinnedContent = workspace.content(manager.model().tab(pinned)->activePane);
    QVERIFY(manager.activateTab(hidden));
    QTRY_VERIFY(surface->peek() && surface->peek()->isVisible());
    const QPointer<QQuickItem> hiddenContent = workspace.content(manager.model().tab(hidden)->activePane);
    const auto model = manager.model().toJson();
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(manager.execute("window.sideBars.toggle", {}, id));
    QVERIFY(!manager.sideBarsVisible(id)); QVERIFY(manager.tabBarsVisible(id));
    QTRY_VERIFY(surface->edgeBarRects().isEmpty());
    QTRY_VERIFY(!surface->peek());
    QCOMPARE(surface->tabBarRects().size(), 2);
    QVERIFY(pinnedContent && pinnedContent->isVisible());
    QVERIFY(hiddenContent); QVERIFY(!hiddenContent->isVisible() || hiddenContent->window() != window);
    QCOMPARE(manager.model().toJson(), model); QVERIFY(!changes.isEmpty());
    const auto* command = manager.commands().find("window.sideBars.toggle"); QVERIFY(command);
    QCOMPARE(command->shortcut, QKeySequence("Ctrl+Alt+B")); QVERIFY(command->enabled(manager.context(id)));
    // Both window kinds have the menu entry, checked by their own setting.
    const auto entry = menuEntry(describeApplicationMenu(floating ? CommandMenuSurface::FloatingApplication
        : CommandMenuSurface::Application, &manager, id), "window.sideBars.toggle");
    QVERIFY(entry); QVERIFY(entry->action.checkable); QCOMPARE(entry->action.checked, std::optional<bool>(false));
    // Rebuild while hidden: new rails follow the setting, pinned content
    // stays, and the tab bars' setting is separate.
    const auto extra = manager.addTab(id, {"extra", "label", {}});
    QVERIFY(manager.moveTabToEdge(extra, Edge(edge)));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    QVERIFY(surface->edgeBarRects().isEmpty());
    QCOMPARE(workspace.content(manager.model().tab(pinned)->activePane), pinnedContent.data());
    QVERIFY(manager.setTabBarsVisible(id, false));
    QTRY_COMPARE(surface->tabBarRects().size(), 1);
    QVERIFY(manager.setSideBarsVisible(id, true));
    QTRY_COMPARE(surface->edgeBarRects().size(), 1);
    QCOMPARE(surface->tabBarRects().size(), 1);
    QVERIFY(manager.activateTab(central));
    QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier | Qt::AltModifier);
    QTRY_VERIFY(!manager.sideBarsVisible(id)); QVERIFY(!manager.tabBarsVisible(id));
    if (floating) QVERIFY(manager.sideBarsVisible(root));
}

void SidebarPresentationTest::firstPinUsesTheOuterPartition_data()
{
    QTest::addColumn<int>("edge"); QTest::addColumn<QString>("method");
    for (int edge = 0; edge < 4; ++edge) for (const auto& method : {"peek", "group", "all", "multi"})
        QTest::newRow(qPrintable(QString("%1-%2").arg(edge).arg(method))) << edge << QString(method);
}
// A group pinned first goes to the outer side of the pinned ones there,
// by any way of pinning; pinning again keeps an inner group's place.
void SidebarPresentationTest::firstPinUsesTheOuterPartition()
{
    QFETCH(int, edge); QFETCH(QString, method);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {"central", "label", {}});
    const auto existing = manager.addTab(id, {"existing", "label", {}});
    QVERIFY(manager.moveTabToEdge(existing, Edge(edge), true));
    const auto tab = manager.addTab(id, {"new", "label", {}});
    const auto pane = manager.model().tab(tab)->activePane;
    QVERIFY(manager.moveTabToEdge(tab, Edge(edge)));
    TabId peer;
    if (method == "multi") {
        peer = manager.addTab(id, {"peer", "label", {}});
        QVERIFY(manager.moveTab(peer, manager.model().groupForTab(tab)));
    }
    QTRY_VERIFY(workspace.window(id));
    auto* window = workspace.window(id);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto* surface = surfaceOf(workspace, id); QVERIFY(surface);
    const QPointer<QQuickItem> content = workspace.content(pane);
    QVERIFY(content);
    if (method == "peek") {
        QVERIFY(manager.activateTab(tab));
        QTRY_VERIFY(surface->peek() && surface->peek()->isVisible());
        quick::ButtonItem* pin = nullptr;
        for (auto* button : surface->peek()->findChildren<quick::ButtonItem*>())
            if (button->toolTip() == QCoreApplication::translate("WindowSystem", "Pin and reserve layout space")) pin = button;
        QVERIFY(pin);
        QTest::mouseClick(window, Qt::LeftButton, {}, pin->mapToScene(pin->boundingRect().center()).toPoint());
        QTRY_COMPARE(manager.model().group(manager.model().groupForTab(tab))->location, GroupLocation::Pinned);
    } else if (method == "group") QVERIFY(manager.pinGroup(manager.model().groupForTab(tab), true));
    else if (method == "all") QVERIFY(manager.pinEdge(id, Edge(edge), true));
    else QVERIFY(manager.pinTab(tab, true));
    const auto group = manager.model().groupForTab(tab);
    const auto previous = manager.model().groupForTab(existing);
    QCOMPARE(manager.model().group(group)->location, GroupLocation::Pinned);
    const auto order = manager.model().window(id)->edgeGroups;
    QVERIFY(order.indexOf(group) < order.indexOf(previous));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto bounds = surface->groupRects();
    const auto current = bounds.value(group); const auto other = bounds.value(previous);
    QVERIFY(!current.isEmpty()); QVERIFY(!other.isEmpty());
    if (Edge(edge) == Edge::Left) QVERIFY(current.right() < other.left());
    if (Edge(edge) == Edge::Right) QVERIFY(current.left() > other.right());
    if (Edge(edge) == Edge::Top) QVERIFY(current.bottom() < other.top());
    if (Edge(edge) == Edge::Bottom) QVERIFY(current.top() > other.bottom());
    QCOMPARE(workspace.content(pane), content.data());
    if (!peer.isNull()) QCOMPARE(manager.model().group(manager.model().groupForTab(peer))->location, GroupLocation::AutoHide);
    // An existing inner partition must return to its old rank, not jump out.
    QVERIFY(manager.pinTab(existing, false)); QVERIFY(manager.pinTab(existing, true));
    QVERIFY(manager.model().window(id)->edgeGroups.indexOf(group)
        < manager.model().window(id)->edgeGroups.indexOf(manager.model().groupForTab(existing)));
    if (method == "group") {
        const auto previousGroup = manager.model().groupForTab(existing);
        const auto previousIndex = manager.model().window(id)->edgeGroups.indexOf(previousGroup);
        QVERIFY(manager.pinGroup(previousGroup, false)); QVERIFY(manager.pinGroup(previousGroup, true));
        QCOMPARE(manager.model().window(id)->edgeGroups.indexOf(previousGroup), previousIndex);
    }
    QVERIFY(manager.model().validate());
}

void SidebarPresentationTest::bulkFirstPinPreservesTheNewGroupOrder_data()
{
    QTest::addColumn<int>("edge");
    for (int edge = 0; edge < 4; ++edge) QTest::newRow(qPrintable(QString::number(edge))) << edge;
}
void SidebarPresentationTest::bulkFirstPinPreservesTheNewGroupOrder()
{
    QFETCH(int, edge);
    WindowManager manager(WindowManager::Presentation::External); const auto id = manager.createWindow();
    const auto existing = manager.addTab(id, {"existing", "label", {}});
    QVERIFY(manager.moveTabToEdge(existing, Edge(edge), true));
    const auto a = manager.addTab(id, {"a", "label", {}});
    const auto b = manager.addTab(id, {"b", "label", {}});
    QVERIFY(manager.moveTabToEdge(a, Edge(edge))); QVERIFY(manager.moveTabToEdge(b, Edge(edge)));
    const auto old = manager.model().groupForTab(existing);
    const auto first = manager.model().groupForTab(a); const auto second = manager.model().groupForTab(b);
    QVERIFY(manager.pinEdge(id, Edge(edge), true));
    QCOMPARE(manager.model().window(id)->edgeGroups, (QVector<GroupId>{first, second, old}));
    QVERIFY(manager.pinEdge(id, Edge(edge), false)); QVERIFY(manager.pinEdge(id, Edge(edge), true));
    QCOMPARE(manager.model().window(id)->edgeGroups, (QVector<GroupId>{first, second, old}));
    QVERIFY(manager.model().validate());
}

void SidebarPresentationTest::visibilityRestoresAndRejectsMalformedSnapshots()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    const auto id = manager.createWindow(WindowKind::Workbench, {"Hidden", {900, 600}, true, false});
    const auto tab = manager.addTab(id, {"side", "label", {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge::Right));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    auto snapshot = manager.saveLayout();
    WindowManager restored(WindowManager::Presentation::External);
    QuickWorkspace restoredWorkspace(restored);
    restoredWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot)); QVERIFY(!restored.sideBarsVisible(id));
    QTRY_VERIFY(restoredWorkspace.window(id));
    auto* window = restoredWorkspace.window(id);
    auto* surface = window->findChild<quick::DockSurfaceItem*>(); QVERIFY(surface);
    QVERIFY(QTest::qWaitForWindowExposed(window)); QVERIFY(surface->edgeBarRects().isEmpty());
    const auto before = restored.saveLayout();
    auto windows = snapshot.value("windows").toArray(); auto record = windows[0].toObject();
    record.insert("sideBarsVisible", "false"); windows[0] = record; snapshot.insert("windows", windows);
    QVERIFY(!restored.restoreLayout(snapshot)); QCOMPARE(restored.saveLayout(), before);
    QVERIFY(!restored.setSideBarsVisible({}, true)); QVERIFY(!restored.sideBarsVisible({}));
    record.remove("sideBarsVisible"); windows[0] = record; snapshot.insert("windows", windows);
    QVERIFY(restored.restoreLayout(snapshot)); QVERIFY(restored.sideBarsVisible(id));
    QCoreApplication::sendPostedEvents(&restoredWorkspace, QEvent::MetaCall);
    QCOMPARE(surface->edgeBarRects().size(), 1);
}
// With the sidebars hidden, a sidebar tab opened by command shows its panel
// from the surface's own edge: no space is kept for the hidden rail.
void SidebarPresentationTest::hiddenRailsDoNotOccupySpaceWhenExplicitlyOpeningATab()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    const auto tab = manager.addTab(id, {"side", "label", {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
    QTRY_VERIFY(workspace.window(id));
    QVERIFY(QTest::qWaitForWindowExposed(workspace.window(id)));
    auto* surface = surfaceOf(workspace, id); QVERIFY(surface);
    QVERIFY(manager.setSideBarsVisible(id, false)); QVERIFY(manager.activateTab(tab));
    QTRY_VERIFY(surface->peek() && surface->peek()->isVisible());
    QCOMPARE(qRound(surface->peek()->mapToItem(surface, QPointF()).x()), 0);
    QVERIFY(surface->edgeBarRects().isEmpty());
}
QTEST_MAIN(SidebarPresentationTest)
#include "sidebar_presentation_test.moc"
