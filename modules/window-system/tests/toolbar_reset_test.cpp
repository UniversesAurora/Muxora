// SPDX-License-Identifier: MIT
// Resetting a toolbar's width: the API, the command with a strip or its
// picker, the options menu's entry, and a picker whose window closes.
#include "native_input.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_toolbar_test_support.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QJsonObject>
#include <QPointer>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

using namespace window_system;
using namespace quick_menu_test;
using namespace quick_toolbar_test;

namespace {

void windowKinds()
{
    QTest::addColumn<bool>("floating");
    QTest::newRow("workbench") << false;
    QTest::newRow("floating") << true;
}

// A shown workbench, or a floating window over one, with a tab each.
struct Fixture {
    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId id;
    QPointer<QQuickWindow> view;

    explicit Fixture(bool floating)
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto root = manager.createWindow();
        manager.addTab(root, {QStringLiteral("Content")});
        id = floating ? manager.createWindow(WindowKind::Floating, {}, root) : root;
        if (floating) manager.addTab(id, {QStringLiteral("Floating")});
    }
    // Waits for the window and its toolbars at the window's width.
    void show()
    {
        QTRY_VERIFY(workspace.window(id));
        view = workspace.window(id);
        view->resize(1000, 600);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        QTRY_COMPARE(qRound(toolbarsOf(view)->width()), view->width());
    }
    QJsonObject settings(const QString& strip) const
    {
        return windowRecord(manager.saveLayout(), id).value("strips").toObject().value("strips").toObject().value(strip).toObject();
    }
    QStringList firstRow() const { return toolbarsOf(view)->toolbarRows(ToolbarArea::Top).value(0); }
};

// A strip's width in authored pixels, as the API takes it.
int authored(const QQuickItem* strip) { return qRound(strip->width() / uiPixelsF(1)); }

QQuickWindow* anyPopup()
{
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->type() == Qt::Popup && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
    return nullptr;
}

} // namespace

class ToolbarResetTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void publicApiAndExplicitCommandRestoreNaturalWidth_data() { windowKinds(); }
    void publicApiAndExplicitCommandRestoreNaturalWidth();
    void optionsMenuDispatchesTheRegisteredCommand_data() { windowKinds(); }
    void optionsMenuDispatchesTheRegisteredCommand();
    void pickerSupportsKeyboardSelectionAndCancellation_data();
    void pickerSupportsKeyboardSelectionAndCancellation();
    void invalidRequestsLeaveTheLayoutUnchanged();
    void closingTheWindowDismissesItsPicker();
};

// The API and the command with a strip bring the menu strip back to its
// natural width, save no width and keep the order; the title stays elastic.
// The window controls take no width and have no options; resetting them
// does nothing.
void ToolbarResetTest::publicApiAndExplicitCommandRestoreNaturalWidth()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    f.show();
    const auto menuId = floating ? QStringLiteral("floating-menu") : QStringLiteral("menu");
    QPointer<CommandStripItem> menu = stripItem(f.view, menuId);
    QPointer<CommandStripItem> controls = stripItem(f.view, "caption-controls");
    QVERIFY(menu && controls);
    const int natural = authored(menu);
    const int controlsWidth = authored(controls);
    const auto order = f.firstRow();
    QVERIFY(f.manager.setToolbarWidth(f.id, menuId, natural + 70));
    QTRY_COMPARE(authored(menu), natural + 70);
    QVERIFY(f.manager.resetToolbarWidth(f.id, menuId));
    QTRY_COMPARE(authored(menu), natural);
    QCOMPARE(f.firstRow(), order);
    QCOMPARE(f.settings(menuId).value("width").toInt(), -1);
    QVERIFY(f.manager.setToolbarWidth(f.id, menuId, natural + 90));
    QTRY_COMPARE(authored(menu), natural + 90);
    QVERIFY(f.manager.execute("window.toolbar.resetSize", {{"strip", menuId}}, f.id));
    QTRY_COMPARE(authored(menu), natural);
    QCOMPARE(f.firstRow(), order);
    QVERIFY(f.manager.toolbarState(f.id, "title")->elastic);
    QVERIFY(!controls->findChild<ButtonItem*>("StripOverflowButton"));
    QVERIFY(!f.manager.setToolbarWidth(f.id, "caption-controls", controlsWidth + 70));
    QVERIFY(f.manager.resetToolbarWidth(f.id, "caption-controls"));
    QCOMPARE(authored(controls), controlsWidth);
    QCOMPARE(f.settings("caption-controls").value("width").toInt(), -1);
}

// The options menu's reset runs the registered command: nothing fails, the
// layout changes, and the strip is natural again with no saved width.
void ToolbarResetTest::optionsMenuDispatchesTheRegisteredCommand()
{
    QFETCH(bool, floating);
    Fixture f(floating);
    Command custom;
    custom.id = QStringLiteral("custom.command"); custom.title = QStringLiteral("Custom command");
    custom.execute = [](const CommandContext&) { return true; };
    QVERIFY(f.manager.commands().add(std::move(custom)));
    QVERIFY(f.manager.registerToolbar({"custom", "Custom strip", {"custom.command"}, ToolbarArea::Top, 1}));
    f.show();
    QPointer<CommandStripItem> strip;
    QTRY_VERIFY((strip = stripItem(f.view, "custom")));
    const int natural = authored(strip);
    QVERIFY(f.manager.setToolbarWidth(f.id, "custom", natural + 100));
    QTRY_COMPARE(authored(strip), natural + 100);
    QVERIFY(f.manager.commands().find("window.toolbar.resetSize"));
    auto* tail = strip->findChild<ButtonItem*>("StripOverflowButton");
    QVERIFY(tail);
    native_input::mouse(f.view.data(), tail->mapToScene(tail->boundingRect().center()).toPoint(), true);
    QTRY_VERIFY(popup(f.view));
    auto* menu = popup(f.view);
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QQuickItem* reset = nullptr;
    QTRY_VERIFY((reset = namedItem(menu->contentItem(), QStringLiteral("StripResetWidthAction"))));
    QSignalSpy failures(&f.manager, &WindowManager::commandFailed);
    QSignalSpy changes(&f.manager, &WindowManager::layoutChanged);
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, reset->mapToScene(reset->boundingRect().center()).toPoint());
    QTRY_COMPARE(authored(strip), natural);
    QCOMPARE(failures.count(), 0);
    QVERIFY(changes.count() > 0);
    QCOMPARE(f.settings("custom").value("width").toInt(), -1);
    QTRY_VERIFY(!popup(f.view));
}

void ToolbarResetTest::pickerSupportsKeyboardSelectionAndCancellation_data()
{
    QTest::addColumn<bool>("cancel");
    QTest::newRow("choose") << false;
    QTest::newRow("cancel") << true;
}

// Without a strip the command offers every strip in a menu: End and Return
// pick the last one, the workspace strip, and reset it; Esc changes nothing.
void ToolbarResetTest::pickerSupportsKeyboardSelectionAndCancellation()
{
    QFETCH(bool, cancel);
    Fixture f(false);
    f.show();
    QPointer<CommandStripItem> workspace = stripItem(f.view, "workspace");
    QVERIFY(workspace);
    const int natural = authored(workspace);
    QVERIFY(f.manager.setToolbarWidth(f.id, "workspace", natural + 80));
    QTRY_COMPARE(authored(workspace), natural + 80);
    const auto before = f.manager.saveLayout();
    QVERIFY(f.manager.execute("window.toolbar.resetSize", {}, f.id));
    QTRY_VERIFY(popup(f.view));
    auto* picker = popup(f.view);
    QVERIFY(QTest::qWaitForWindowExposed(picker));
    QTRY_VERIFY(namedItem(picker->contentItem(), QStringLiteral("Workspace")));
    if (cancel) QTest::keyClick(picker, Qt::Key_Escape);
    else {
        QTest::keyClick(picker, Qt::Key_End);
        QTest::keyClick(picker, Qt::Key_Return);
    }
    QTRY_VERIFY(!popup(f.view));
    if (cancel) QCOMPARE(f.manager.saveLayout(), before);
    else QTRY_COMPARE(authored(workspace), natural);
}

void ToolbarResetTest::invalidRequestsLeaveTheLayoutUnchanged()
{
    WindowManager manager(WindowManager::Presentation::External);
    const auto id = manager.createWindow();
    const auto before = manager.saveLayout();
    QVERIFY(!manager.resetToolbarWidth({}, "title"));
    QVERIFY(!manager.resetToolbarWidth(id, ""));
    QVERIFY(!manager.resetToolbarWidth(id, "missing"));
    QVERIFY(!manager.execute("window.toolbar.resetSize", {{"strip", "missing"}}, id));
    QCOMPARE(manager.saveLayout(), before);
}

// Closing the window closes its open picker; nothing is reset afterwards.
void ToolbarResetTest::closingTheWindowDismissesItsPicker()
{
    Fixture f(false);
    const auto other = f.manager.createWindow();
    f.manager.addTab(other, {QStringLiteral("Other")});
    f.show();
    QVERIFY(f.manager.execute("window.toolbar.resetSize", {}, f.id));
    QTRY_VERIFY(popup(f.view));
    QSignalSpy failures(&f.manager, &WindowManager::commandFailed);
    QVERIFY(f.manager.requestCloseWindow(f.id));
    QVERIFY(!f.manager.model().window(f.id));
    QTRY_VERIFY(!anyPopup());
    QCOMPARE(failures.count(), 0);
}

QTEST_MAIN(ToolbarResetTest)
#include "toolbar_reset_test.moc"
