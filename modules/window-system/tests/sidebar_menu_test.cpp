// SPDX-License-Identifier: MIT
#include "translation_checks.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>
#include "commands/menu_description.hpp"
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/peek_item.hpp"
#include "quick/rail_button_item.hpp"
#include "quick/rail_item.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <algorithm>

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
    WindowManager manager{WindowManager::Presentation::External};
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
    quick::RailButtonItem* railButton(TabId tab) const
    {
        for (const auto edge : {Edge::Left, Edge::Right, Edge::Top, Edge::Bottom})
            if (auto* rail = dock()->rail(edge)) for (auto* button : rail->buttons()) if (button->tab() == tab) return button;
        return nullptr;
    }
    quick::ButtonItem* peekClose() const
    {
        for (auto* button : dock()->peek()->findChildren<quick::ButtonItem*>())
            if (button->toolTip() == QCoreApplication::translate("WindowSystem", "Close tab")) return button;
        return nullptr;
    }
};

} // namespace

class SidebarMenuTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { processDeletes(); }
    void peekCloseRemovesTheActualTab_data();
    void peekCloseRemovesTheActualTab();
    void rejectedPeekCloseKeepsThePanelAndContent();
    void sidebarContextMenuUsesTheExistingTabCommands_data();
    void sidebarContextMenuUsesTheExistingTabCommands();
    void sidebarContextMenuCanPinTheClickedInactiveTab();
};

void SidebarMenuTest::peekCloseRemovesTheActualTab_data()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left);
    QTest::newRow("right") << int(Edge::Right);
    QTest::newRow("top") << int(Edge::Top);
    QTest::newRow("bottom") << int(Edge::Bottom);
}

// The panel's close button, named in the interface language, asks the
// guard about its own tab and closes it with its content and rail button.
void SidebarMenuTest::peekCloseRemovesTheActualTab()
{
    QFETCH(int, edge);
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {QStringLiteral("side"), {}, {}});
    const auto pane = manager.model().tab(tab)->activePane;
    const auto kept = manager.addTab(s.window, {QStringLiteral("kept"), {}, {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge(edge)));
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
    QCOMPARE(close->toolTip(), QStringLiteral("关闭标签"));
    QTRY_VERIFY(close->isVisible() && close->width() > 0);
    QTest::mouseClick(s.view, Qt::LeftButton, Qt::NoModifier, centre(close));
    QTRY_COMPARE(approvals, 1);
    QCOMPARE(approved, QVector<TabId>{tab});
    QVERIFY(!manager.model().tab(tab));
    QVERIFY(manager.model().tab(kept));
    processDeletes();
    QTRY_VERIFY(peek.isNull());
    QVERIFY(!s.railButton(tab));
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
    QVERIFY(s.railButton(tab));
}

void SidebarMenuTest::sidebarContextMenuUsesTheExistingTabCommands_data()
{
    QTest::addColumn<int>("edge");
    QTest::newRow("left") << int(Edge::Left);
    QTest::newRow("right") << int(Edge::Right);
    QTest::newRow("top") << int(Edge::Top);
    QTest::newRow("bottom") << int(Edge::Bottom);
}

// A rail button's menu offers the tab commands of a strip's tab, and opening
// it changes neither the selection nor the layout nor opens the panel.
void SidebarMenuTest::sidebarContextMenuUsesTheExistingTabCommands()
{
    QFETCH(int, edge);
    Shown s;
    auto& manager = s.manager;
    const auto tab = manager.addTab(s.window, {QStringLiteral("side"), {}, {}});
    const auto active = manager.addTab(s.window, {QStringLiteral("central"), {}, {}});
    QVERIFY(manager.moveTabToEdge(tab, Edge(edge)));
    QVERIFY(s.show());
    QVERIFY(manager.activateTab(active));
    const auto original = manager.model().toJson();
    QTRY_VERIFY(s.railButton(tab));
    QTest::mouseClick(s.view, Qt::RightButton, Qt::NoModifier, centre(s.railButton(tab)));
    QTRY_VERIFY(popup(s.view));
    auto* menu = popup(s.view); QVERIFY(QTest::qWaitForWindowExposed(menu));
    QCOMPARE(manager.context(s.window).tab, active);
    QCOMPARE(manager.model().toJson(), original);
    QVERIFY(!s.dock()->peek());
    // The rows of the menu, its submenus' too, as the menu shows them.
    auto captured = manager.context(s.window);
    captured.group = manager.model().groupForTab(tab); captured.tab = tab;
    const auto items = describeContextMenu(CommandMenuSurface::Tab, &manager, captured);
    const auto shown = [&](const QString& id) {
        const auto find = [&](auto&& self, const QVector<MenuItemDescription>& rows) -> bool {
            return std::any_of(rows.cbegin(), rows.cend(), [&](const auto& row) {
                return (row.id == id && row.action.visible) || self(self, row.children);
            });
        };
        return find(find, items);
    };
    QVERIFY(namedItem(menu->contentItem(), QStringLiteral("workspace.closeTab")));
    for (const auto* id : {"workspace.closeTab", "workspace.closeTabs.left", "workspace.closeTabs.right", "workspace.closeTabs.others",
                           "workspace.closeTabs.all", "workspace.detachFloating", "workspace.pinTab"})
        QVERIFY2(shown(QString::fromLatin1(id)), id);
    QVERIFY(!shown(QStringLiteral("workspace.unpinTab")));
    QTest::keyClick(menu, Qt::Key_Escape);
    QTRY_VERIFY(!popup(s.view));
    QVERIFY(manager.model().tab(tab));
    QCOMPARE(manager.context(s.window).tab, active);
    QCOMPARE(manager.model().toJson(), original);
    QVERIFY(!s.dock()->peek());
}

// Pinning from the menu of an inactive rail tab pins that tab, while its
// group's active tab stays in the rail; the menu leaves the selection.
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
    QTRY_VERIFY(s.railButton(clicked));
    QTest::mouseClick(s.view, Qt::RightButton, Qt::NoModifier, centre(s.railButton(clicked)));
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

QTEST_MAIN(SidebarMenuTest)
#include "sidebar_menu_test.moc"
