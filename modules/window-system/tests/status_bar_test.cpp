// SPDX-License-Identifier: MIT
// The status capsule strip on a Quick workbench: its menu listing each item
// with its visibility state, per-item preferences outliving bar visibility and
// window-kind changes, the strip remaining visible while toolbars hide, moved
// to the top and restored from a layout, command items acting in their own
// window from mouse and keyboard, non-command clicks opening the detail sheet
// with every item (including overflowed ones), items removed while the sheet
// is open, and host code deleting the manager when a menu opens or an item
// hides. Content ordering, transient messages and plural forms are in
// status-strip-model.
#include "quick_toolbar_test_support.hpp"
#include "support/test_main.hpp"
#include "translation_checks.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTest>
#include <memory>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    Fixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    ~Fixture() { workspace.reset(); }
    QQuickWindow* view(WindowId window) const { return workspace ? workspace->window(window) : nullptr; }
    QQuickWindow* show(WindowId window, QSize size = {1000, 600}) const
    {
        QQuickWindow* shown = nullptr;
        if (!QTest::qWaitFor([&] { return (shown = view(window)); })) return nullptr;
        shown->resize(size);
        shown->requestActivate();
        if (!QTest::qWaitForWindowActive(shown)) return nullptr;
        if (!QTest::qWaitFor([&] { return qRound(toolbarsOf(shown)->width()) == size.width(); })) return nullptr;
        quick_settle::settle();
        return shown;
    }
    StripItem* bar(WindowId window) const { return stripItem(view(window), QStringLiteral("status")); }
    QQuickItem* part(WindowId window, const QString& id) const
    {
        auto* strip = bar(window);
        return strip ? namedItem(strip, QStringLiteral("StatusPart/") + id) : nullptr;
    }
    QQuickItem* detail(WindowId window, const QString& id) const
    {
        auto* shown = view(window);
        auto* item = shown ? namedItem(shown->contentItem(), QStringLiteral("StatusDetail/") + id) : nullptr;
        return item && item->isVisible() ? item : nullptr;
    }
};

// The secondary description text inside a StatusDetail row, when shown.
QString detailDescription(const QQuickItem* row)
{
    const auto* content = row ? row->property("contentItem").value<QQuickItem*>() : nullptr;
    if (!content) return {};
    const auto children = content->childItems();
    return children.size() > 1 && children.at(1)->isVisible() ? children.at(1)->property("text").toString() : QString{};
}

} // namespace

class StatusBarTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase()
    {
        QVERIFY(chineseUi_.install());
        qApp->setQuitOnLastWindowClosed(false);
    }
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*")));
    }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    void theMenuListsEachEntryWithItsStateAndInToolbarList();
    void entriesKeepTheirPreferenceWhileTheBarHides();
    void hidingToolbarsLeavesTheStatusStrip();
    void optionsAndWindowKindChangesKeepTheSamePreference();
    void statusContentReflectsMessagesAndCurrentTabs();
    void anOpenMenuGoesWithTheManager();
    void entryVisibilityMayDeferManagerDestruction();
    void commandItemsUseTheirOwnWindowAndSupportKeyboard();
    void detailListsEveryItemIncludingOverflowAndRunsCommands();
    void removingAnItemWhileDetailIsOpenUpdatesTheSheet();
    void statusStripMovesToTopRowAndRestoresFromLayout();
    void emptyCommandItemsPreserveVisibilityPreferences();
    void focusedCommandItemShowsFocusRingWithoutHover();
    void detailClampsAndScrollsWhenManyItemsDoNotFit();
};

// The strip's context menu offers "显示哪些内容" with each status item checked
// while shown, toggles them, hides the strip through StripHideAction, and the
// toolbar area menu brings the status strip back.
void StatusBarTest::theMenuListsEachEntryWithItsStateAndInToolbarList()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    manager.setStatus(window, QStringLiteral("Saved"));
    auto* view = f.show(window);
    QVERIFY(view);
    const auto id = QStringLiteral("workspace");
    QTRY_VERIFY(f.part(window, QStringLiteral("message")) && f.part(window, id));

    const auto openItems = [&] {
        QVERIFY(comesToRest(f.bar(window)));
        askForMenu(view, middleOf(f.bar(window)));
        QTRY_VERIFY(popupRow(view, QStringLiteral("StatusItemsMenu")).second);
        QCOMPARE(popupRow(view, QStringLiteral("StatusItemsMenu")).second->property("text").toString(), QStringLiteral("显示哪些内容"));
        choosePopup(view, QStringLiteral("StatusItemsMenu"));
        QTRY_VERIFY(popupRow(view, QStringLiteral("StatusItemToggle/") + id).second);
    };

    openItems();
    auto* messageRow = popupRow(view, QStringLiteral("StatusItemToggle/message")).second;
    auto* workspaceRow = popupRow(view, QStringLiteral("StatusItemToggle/") + id).second;
    QVERIFY(messageRow && workspaceRow && messageRow->y() < workspaceRow->y());
    QVERIFY(workspaceRow->property("checked").toBool());
    choosePopup(view, QStringLiteral("StatusItemToggle/") + id);
    QTRY_VERIFY(!manager.statusItemVisible(window, id));
    QTRY_VERIFY(!f.part(window, id));
    QTRY_VERIFY(!popup(view));

    openItems();
    QVERIFY(!popupRow(view, QStringLiteral("StatusItemToggle/") + id).second->property("checked").toBool());
    choosePopup(view, QStringLiteral("StatusItemToggle/") + id);
    QTRY_VERIFY(manager.statusItemVisible(window, id));
    QTRY_VERIFY(f.part(window, id) && f.part(window, id)->isVisible());
    QTRY_VERIFY(!popup(view));

    // Its toolbar menu can hide the whole strip, and the ground menu lists it.
    askForMenu(view, middleOf(f.bar(window)));
    choosePopup(view, QStringLiteral("StripHideAction"));
    QTRY_VERIFY(!manager.statusBarVisible(window));
    QTRY_VERIFY(!f.bar(window)->isVisible());

    askForMenu(view, {view->width() / 2, 3});
    QTRY_VERIFY(popup(view));
    auto* areaMenu = popup(view);
    QVERIFY(QTest::qWaitForWindowExposed(areaMenu));
    QQuickItem* row = nullptr;
    QTRY_VERIFY((row = namedItem(areaMenu->contentItem(), QStringLiteral("StripVisibility/status"))));
    QVERIFY(!row->property("checked").toBool());
    QTest::mouseClick(areaMenu, Qt::LeftButton, Qt::NoModifier, middleOf(row));
    QTRY_VERIFY(manager.statusBarVisible(window));
    QTRY_VERIFY(f.bar(window)->isVisible());
}

// Hiding and showing the whole bar keeps each entry's own preference.
void StatusBarTest::entriesKeepTheirPreferenceWhileTheBarHides()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    manager.setStatus(window, QStringLiteral("Saved"));
    QVERIFY(f.show(window));
    QTRY_VERIFY(f.part(window, QStringLiteral("message")) && f.part(window, QStringLiteral("workspace")));
    QVERIFY(manager.setStatusItemVisible(window, QStringLiteral("message"), false));
    QVERIFY(manager.setStatusBarVisible(window, false));
    QTRY_VERIFY(!f.bar(window)->isVisible());
    QVERIFY(!manager.statusItemVisible(window, QStringLiteral("message")));
    QVERIFY(manager.statusItemVisible(window, QStringLiteral("workspace")));
    QVERIFY(manager.setStatusBarVisible(window, true));
    QTRY_VERIFY(f.bar(window)->isVisible());
    QTRY_VERIFY(f.part(window, QStringLiteral("workspace")) && f.part(window, QStringLiteral("workspace"))->isVisible());
    QVERIFY(!f.part(window, QStringLiteral("message")));
}

// Hiding the toolbars hides menu and command strips, while the status strip stays.
void StatusBarTest::hidingToolbarsLeavesTheStatusStrip()
{
    Fixture f;
    auto& manager = *f.manager;
    QVERIFY(manager.registerToolbar({QStringLiteral("test.bar"), QStringLiteral("Test"), {QStringLiteral("window.settings")}}));
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    auto* view = f.show(window);
    QVERIFY(view);
    QTRY_VERIFY(stripItem(view, QStringLiteral("test.bar")) && stripItem(view, QStringLiteral("test.bar"))->shown());
    QTRY_VERIFY(f.bar(window) && f.bar(window)->shown() && f.bar(window)->isVisible());

    QVERIFY(manager.setToolbarsVisible(window, false));
    QTRY_VERIFY(!stripItem(view, QStringLiteral("menu"))->shown());
    QTRY_VERIFY(!stripItem(view, QStringLiteral("test.bar"))->shown());
    QVERIFY(f.bar(window)->shown() && f.bar(window)->isVisible());
    QVERIFY(f.part(window, QStringLiteral("workspace")) && f.part(window, QStringLiteral("workspace"))->isVisible());
}

// A floating window has no status strip; promoted, its strip follows the items
// it was created without and those hidden since, through every change.
void StatusBarTest::optionsAndWindowKindChangesKeepTheSamePreference()
{
    Fixture f;
    auto& manager = *f.manager;
    WindowOptions options;
    options.hiddenStatusItems = {QStringLiteral("workspace")};
    const auto owner = manager.createWindow();
    manager.addTab(owner, {QStringLiteral("Owner")});
    const auto floating = manager.createWindow(WindowKind::Floating, options, owner);
    manager.addTab(floating, {QStringLiteral("Movable")});
    manager.setStatus(floating, QStringLiteral("Saved"));
    QVERIFY(f.show(owner));
    QVERIFY(f.show(floating));
    QVERIFY(!f.bar(floating));
    QVERIFY(!manager.statusItemVisible(floating, QStringLiteral("workspace")));

    QVERIFY(manager.promoteWindow(floating));
    QTRY_VERIFY(f.bar(floating) && f.bar(floating)->isVisible());
    QTRY_VERIFY(f.part(floating, QStringLiteral("message")) && f.part(floating, QStringLiteral("message"))->isVisible());
    QVERIFY(!f.part(floating, QStringLiteral("workspace")));

    QVERIFY(manager.setStatusItemVisible(floating, QStringLiteral("message"), false));
    QVERIFY(manager.demoteWindow(floating, owner));
    QTRY_VERIFY(!f.bar(floating) || !f.bar(floating)->shown());
    QVERIFY(manager.promoteWindow(floating));
    QTRY_VERIFY(f.bar(floating) && f.bar(floating)->isVisible());
    QVERIFY(!f.part(floating, QStringLiteral("message")));
    QVERIFY(!f.part(floating, QStringLiteral("workspace")));
}

// No message part exists before a message is set; setting and clearing messages
// and switching tabs update the window's status parts.
void StatusBarTest::statusContentReflectsMessagesAndCurrentTabs()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto first = manager.addTab(window, {QStringLiteral("First")});
    const auto second = manager.addTab(window, {QStringLiteral("Second")});
    QVERIFY(f.show(window));
    QTRY_VERIFY(f.part(window, QStringLiteral("workspace")));
    QVERIFY(!f.part(window, QStringLiteral("message")));

    const auto text = [&](const QString& id) {
        const auto* item = f.part(window, id);
        return item ? item->property("text").toString() : QString{};
    };
    manager.setStatus(window, QStringLiteral("Saved"));
    QTRY_COMPARE(text(QStringLiteral("message")), QStringLiteral("Saved"));
    QVERIFY(manager.activateTab(first));
    QTRY_COMPARE(text(QStringLiteral("workspace")), QStringLiteral("First  ·  2 个标签"));
    QVERIFY(manager.activateTab(second));
    QTRY_COMPARE(text(QStringLiteral("workspace")), QStringLiteral("Second  ·  2 个标签"));
    manager.setStatus(window, {});
    QTRY_VERIFY(!f.part(window, QStringLiteral("message")));
}

// Deleting the workspace and manager closes an open status strip menu.
void StatusBarTest::anOpenMenuGoesWithTheManager()
{
    Fixture f;
    const auto window = f.manager->createWindow();
    f.manager->addTab(window, {QStringLiteral("First")});
    auto* view = f.show(window);
    QVERIFY(view);
    QVERIFY(comesToRest(f.bar(window)));
    askForMenu(view, middleOf(f.bar(window)));
    QTRY_VERIFY(popupRow(view, QStringLiteral("StatusItemsMenu")).second);
    const QPointer<QQuickWindow> shown(view);
    f.workspace.reset();
    f.manager.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!shown);
}

// Host code that deletes the manager later when an entry hides: the
// preference is set first, then everything goes once, queued calls with it.
void StatusBarTest::entryVisibilityMayDeferManagerDestruction()
{
    Fixture f;
    const auto window = f.manager->createWindow();
    f.manager->addTab(window, {QStringLiteral("First")});
    f.manager->setStatus(window, QStringLiteral("Saved"));
    QVERIFY(f.show(window));
    const QPointer<QQuickItem> message = f.part(window, QStringLiteral("message"));
    QTRY_VERIFY(message && message->isVisible());
    const QPointer<WindowManager> retained(f.manager.get());
    const QPointer<QuickWorkspace> workspace(f.workspace.get());
    const QPointer<QQuickWindow> view(f.view(window));
    int destroyed = 0, queued = 0;
    bool preferenceSet = false;
    connect(retained, &QObject::destroyed, this, [&] { ++destroyed; });
    connect(message.data(), &QQuickItem::visibleChanged, this, [&] {
        if (!f.manager) return;
        preferenceSet = !f.manager->statusItemVisible(window, QStringLiteral("message"))
            && f.manager->statusItemVisible(window, QStringLiteral("workspace"));
        f.workspace.release()->deleteLater();
        f.manager.release()->deleteLater();
    });
    QVERIFY(retained->setStatusItemVisible(window, QStringLiteral("message"), false));
    QVERIFY(!f.manager);
    QVERIFY(retained);
    QVERIFY(preferenceSet);
    QVERIFY(!f.part(window, QStringLiteral("message")));
    QMetaObject::invokeMethod(retained, [&] { ++queued; }, Qt::QueuedConnection);
    QMetaObject::invokeMethod(workspace, [&] { ++queued; }, Qt::QueuedConnection);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!retained);
    QVERIFY(!workspace);
    QCOMPARE(destroyed, 1);
    QTRY_VERIFY(!view);
    QVERIFY(!message);
    QCoreApplication::processEvents();
    QCOMPARE(queued, 0);
}

// A command item runs its command in the window it was clicked in, with that
// window's tab, without opening the detail sheet, and takes Tab focus and Space.
void StatusBarTest::commandItemsUseTheirOwnWindowAndSupportKeyboard()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto first = manager.createWindow(), second = manager.createWindow();
    const auto firstTab = manager.addTab(first, {QStringLiteral("First")});
    const auto secondTab = manager.addTab(second, {QStringLiteral("Second")});
    QVector<CommandContext> calls;
    QVERIFY(manager.commands().add({QStringLiteral("test.status"), QStringLiteral("Status"), {}, {}, {},
        [&](const CommandContext& context) { calls.append(context); return true; }}));
    QVERIFY(!manager.registerStatusItem({QStringLiteral("bad"), QStringLiteral("Bad"), {}, QStringLiteral(" invalid ")}));
    QVERIFY(manager.registerStatusItem({QStringLiteral("running"), QStringLiteral("Lua 脚本运行中"),
        QStringLiteral("停止正在运行的 Lua 脚本"), QStringLiteral("test.status")}));
    QVERIFY(f.show(second));
    auto* view = f.show(first);
    QVERIFY(view);
    QQuickItem* item = nullptr;
    QTRY_VERIFY((item = f.part(first, QStringLiteral("running"))) && item->isVisible());
    QVERIFY(comesToRest(f.bar(first)));
    QVERIFY(item->activeFocusOnTab());
    QVERIFY(!f.part(first, QStringLiteral("workspace"))->activeFocusOnTab());

    click(view, item);
    QTRY_COMPARE(calls.size(), 1);
    QCOMPARE(calls.first().window, first);
    QCOMPARE(calls.first().tab, firstTab);
    QVERIFY(!f.detail(first, QStringLiteral("running")));

    item->forceActiveFocus(Qt::TabFocusReason);
    QVERIFY(item->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(calls.size(), 2);
    QCOMPARE(calls.last().window, first);

    auto* other = f.show(second);
    QVERIFY(other);
    QTRY_VERIFY(f.part(second, QStringLiteral("running")) && f.part(second, QStringLiteral("running"))->isVisible());
    QVERIFY(comesToRest(f.bar(second)));
    click(other, f.part(second, QStringLiteral("running")));
    QTRY_COMPARE(calls.size(), 3);
    QCOMPARE(calls.last().window, second);
    QCOMPARE(calls.last().tab, secondTab);
}

// In a narrow window later items drop out from the right, while clicking a
// non-command area opens the detail sheet with every item's full text and tip,
// closes on Esc or an outside click, and runs a command item when clicked.
void StatusBarTest::detailListsEveryItemIncludingOverflowAndRunsCommands()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Workspace tab with a descriptive title")});
    QVector<CommandContext> calls;
    QVERIFY(manager.commands().add({QStringLiteral("test.status"), QStringLiteral("Status"), {}, {}, {},
        [&](const CommandContext& context) { calls.append(context); return true; }}));
    const auto noteTitle = QStringLiteral("Primary host status summary that stays at the front");
    const auto noteTip = QStringLiteral("Full explanation for the primary status item");
    const auto actionTitle = QStringLiteral("Secondary runnable status action with extra text");
    const auto actionTip = QStringLiteral("Click to run the status action");
    const auto statusMessage = QStringLiteral("Background synchronization completed across sessions");
    QVERIFY(manager.registerStatusItem({QStringLiteral("host.note"), noteTitle, noteTip}));
    QVERIFY(manager.registerStatusItem({QStringLiteral("host.action"), actionTitle, actionTip, QStringLiteral("test.status")}));
    manager.setStatus(window, statusMessage);

    auto* view = f.show(window, {1400, 600});
    QVERIFY(view);
    for (const auto* id : {"host.note", "host.action", "message", "workspace"})
        QTRY_VERIFY2(f.part(window, QString::fromLatin1(id)) && f.part(window, QString::fromLatin1(id))->isVisible(), id);

    view->resize(view->minimumWidth(), 600);
    QTRY_VERIFY(f.part(window, QStringLiteral("host.note")) && f.part(window, QStringLiteral("host.note"))->isVisible());
    QTRY_VERIFY(f.part(window, QStringLiteral("workspace")) && !f.part(window, QStringLiteral("workspace"))->isVisible());
    QVERIFY(f.part(window, QStringLiteral("host.action")) && !f.part(window, QStringLiteral("host.action"))->isVisible());
    QVERIFY(comesToRest(f.bar(window)));

    click(view, f.part(window, QStringLiteral("host.note")));
    for (const auto* id : {"host.note", "host.action", "message", "workspace"})
        QTRY_VERIFY2(f.detail(window, QString::fromLatin1(id)), id);
    QCOMPARE(f.detail(window, QStringLiteral("host.note"))->property("text").toString(), noteTitle);
    QCOMPARE(detailDescription(f.detail(window, QStringLiteral("host.note"))), noteTip);
    QVERIFY(!f.detail(window, QStringLiteral("host.note"))->isEnabled());
    QCOMPARE(f.detail(window, QStringLiteral("host.action"))->property("text").toString(), actionTitle);
    QCOMPARE(detailDescription(f.detail(window, QStringLiteral("host.action"))), actionTip);
    QVERIFY(f.detail(window, QStringLiteral("host.action"))->isEnabled());
    QCOMPARE(f.detail(window, QStringLiteral("message"))->property("text").toString(), statusMessage);
    QVERIFY(f.detail(window, QStringLiteral("workspace"))->property("text").toString().contains(QStringLiteral("Workspace tab")));

    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!f.detail(window, QStringLiteral("host.note")));

    click(view, f.part(window, QStringLiteral("host.note")));
    QTRY_VERIFY(f.detail(window, QStringLiteral("host.note")));
    const int aboveSheet = qRound(f.detail(window, QStringLiteral("host.note"))->mapToScene(QPointF()).y()) / 2;
    QVERIFY(aboveSheet > 10);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, {view->width() / 2, aboveSheet});
    QTRY_VERIFY(!f.detail(window, QStringLiteral("host.note")));

    click(view, f.part(window, QStringLiteral("host.note")));
    QTRY_VERIFY(f.detail(window, QStringLiteral("host.action")));
    QVERIFY(comesToRest(f.detail(window, QStringLiteral("host.action"))));
    click(view, f.detail(window, QStringLiteral("host.action")));
    QTRY_COMPARE(calls.size(), 1);
    QCOMPARE(calls.first().window, window);
    QCOMPARE(calls.first().tab, tab);
    QTRY_VERIFY(!f.detail(window, QStringLiteral("host.action")));
}

// Removing a status item while the detail sheet is open drops its row without
// closing the sheet or disturbing the remaining items.
void StatusBarTest::removingAnItemWhileDetailIsOpenUpdatesTheSheet()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(manager.registerStatusItem({QStringLiteral("first.item"), QStringLiteral("First item"), QStringLiteral("First detail")}));
    QVERIFY(manager.registerStatusItem({QStringLiteral("second.item"), QStringLiteral("Second item"), QStringLiteral("Second detail")}));
    auto* view = f.show(window);
    QVERIFY(view);
    QTRY_VERIFY(f.part(window, QStringLiteral("workspace")) && f.part(window, QStringLiteral("workspace"))->isVisible());
    QVERIFY(comesToRest(f.bar(window)));

    click(view, f.part(window, QStringLiteral("workspace")));
    QTRY_VERIFY(f.detail(window, QStringLiteral("first.item")));
    QVERIFY(f.detail(window, QStringLiteral("second.item")));
    QVERIFY(f.detail(window, QStringLiteral("workspace")));

    QVERIFY(manager.removeStatusItem(QStringLiteral("first.item")));
    QTRY_VERIFY(!f.detail(window, QStringLiteral("first.item")));
    QVERIFY(!f.part(window, QStringLiteral("first.item")));
    QVERIFY(f.detail(window, QStringLiteral("second.item")));
    QVERIFY(f.detail(window, QStringLiteral("workspace")));

    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!f.detail(window, QStringLiteral("second.item")));
}

// Moving the status strip onto a top row places it above the content, writes it
// into the saved layout, and restores it to that top row.
void StatusBarTest::statusStripMovesToTopRowAndRestoresFromLayout()
{
    QJsonObject saved;
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First")});
        auto* view = f.show(window);
        QVERIFY(view);
        QTRY_VERIFY(f.bar(window) && f.bar(window)->shown());
        QCOMPARE(manager.toolbarState(window, QStringLiteral("status"))->area, ToolbarArea::Bottom);
        QCOMPARE(manager.toolbarState(window, QStringLiteral("status"))->index, 0);
        QVERIFY(f.bar(window)->y() > view->height() / 2);

        const int topRow = int(toolbarsOf(view)->toolbarRows(ToolbarArea::Top).size());
        QVERIFY(manager.moveToolbar(window, QStringLiteral("status"), ToolbarArea::Top, topRow, 0));
        QCOMPARE(manager.toolbarState(window, QStringLiteral("status"))->area, ToolbarArea::Top);
        QVERIFY(comesToRest(f.bar(window)));
        QVERIFY(f.bar(window)->y() < view->height() / 2);
        saved = manager.saveLayout();
    }

    Fixture restored;
    const auto result = restored.manager->restoreLayout(saved);
    QVERIFY2(result, qPrintable(result.error));
    const auto window = restored.manager->model().windowOrder().constFirst();
    auto* view = restored.show(window);
    QVERIFY(view);
    QTRY_VERIFY(restored.bar(window) && restored.bar(window)->shown());
    QCOMPARE(restored.manager->toolbarState(window, QStringLiteral("status"))->area, ToolbarArea::Top);
    QVERIFY(comesToRest(restored.bar(window)));
    QVERIFY(restored.bar(window)->y() < view->height() / 2);
}

// An item without text is omitted from the strip while the menu still names it
// by its command; clearing and restoring the text preserves its own preference.
void StatusBarTest::emptyCommandItemsPreserveVisibilityPreferences()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(manager.commands().add({QStringLiteral("test.status"), QStringLiteral("Status"), {}, {}, {},
        [](const CommandContext&) { return true; }}));
    QVERIFY(manager.registerStatusItem({QStringLiteral("running"), {}, {}, QStringLiteral("test.status")}));
    auto* view = f.show(window);
    QVERIFY(view);
    QTRY_VERIFY(f.part(window, QStringLiteral("workspace")));
    QVERIFY(!f.part(window, QStringLiteral("running")));

    QVERIFY(comesToRest(f.bar(window)));
    askForMenu(view, middleOf(f.bar(window)));
    choosePopup(view, QStringLiteral("StatusItemsMenu"));
    QQuickItem* row = nullptr;
    QTRY_VERIFY((row = popupRow(view, QStringLiteral("StatusItemToggle/running")).second));
    QCOMPARE(row->property("text").toString(), QStringLiteral("Status"));
    closePopups(view);
    QTRY_VERIFY(!popup(view));

    QVERIFY(manager.setStatusItemText(QStringLiteral("running"), QStringLiteral("Running")));
    QTRY_VERIFY(f.part(window, QStringLiteral("running")) && f.part(window, QStringLiteral("running"))->isVisible());
    QVERIFY(manager.setStatusItemVisible(window, QStringLiteral("running"), false));
    QTRY_VERIFY(!f.part(window, QStringLiteral("running")));
    QVERIFY(manager.setStatusItemText(QStringLiteral("running"), {}));
    QVERIFY(manager.setStatusItemText(QStringLiteral("running"), QStringLiteral("Running again")));
    QCoreApplication::processEvents();
    QVERIFY(!f.part(window, QStringLiteral("running")));
    QVERIFY(manager.setStatusItemVisible(window, QStringLiteral("running"), true));
    QTRY_VERIFY(f.part(window, QStringLiteral("running")) && f.part(window, QStringLiteral("running"))->isVisible());
    QVERIFY(manager.setStatusItemText(QStringLiteral("running"), {}));
    QTRY_VERIFY(!f.part(window, QStringLiteral("running")));
}

// Keyboard focus on a command status item shows its focus ring even when the
// pointer is not hovering over the item.
void StatusBarTest::focusedCommandItemShowsFocusRingWithoutHover()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(manager.commands().add({QStringLiteral("test.status"), QStringLiteral("Status"), {}, {}, {},
        [](const CommandContext&) { return true; }}));
    QVERIFY(manager.registerStatusItem({QStringLiteral("running"), QStringLiteral("Running"), {}, QStringLiteral("test.status")}));
    auto* view = f.show(window);
    QVERIFY(view);
    QQuickItem* item = nullptr;
    QTRY_VERIFY((item = f.part(window, QStringLiteral("running"))) && item->isVisible());
    QVERIFY(comesToRest(f.bar(window)));

    QTest::mouseMove(view, QPoint(10, 10));
    QTRY_VERIFY(!item->property("hovered").toBool());
    item->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(item->property("visualFocus").toBool());

    auto* ring = namedItem(item, QStringLiteral("StatusPartFocusRing"));
    QVERIFY(ring);
    for (auto* node = ring; node; node = node->parentItem()) {
        QVERIFY(node->isVisible());
        QVERIFY(node->opacity() > 0);
        if (node == item) break;
    }
}

// Many status items in a short window stay inside the window bounds and scroll
// to keep the focused row visible.
void StatusBarTest::detailClampsAndScrollsWhenManyItemsDoNotFit()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(manager.commands().add({QStringLiteral("test.status"), QStringLiteral("Status"), {}, {}, {},
        [](const CommandContext&) { return true; }}));
    for (int i = 0; i < 18; ++i) {
        QVERIFY(manager.registerStatusItem({
            QStringLiteral("item.%1").arg(i),
            QStringLiteral("Status item %1 with descriptive text").arg(i),
            QStringLiteral("Additional detail line %1").arg(i),
            i == 17 ? QStringLiteral("test.status") : QString()
        }));
    }
    auto* view = f.show(window, {600, 260});
    QVERIFY(view);
    QTRY_VERIFY(f.part(window, QStringLiteral("item.0")) && f.part(window, QStringLiteral("item.0"))->isVisible());
    QVERIFY(comesToRest(f.bar(window)));

    click(view, f.part(window, QStringLiteral("item.0")));
    QTRY_VERIFY(f.detail(window, QStringLiteral("item.0")));
    auto* firstRow = f.detail(window, QStringLiteral("item.0"));
    QQuickItem* scroller = nullptr;
    for (auto* p = firstRow->parentItem(); p; p = p->parentItem())
        if (p->inherits("QQuickFlickable")) { scroller = p; break; }
    QVERIFY(scroller);
    const QRectF scrollerRect = scroller->mapRectToScene({0, 0, scroller->width(), scroller->height()});
    QVERIFY(QRectF(0, 0, view->width(), view->height()).contains(scrollerRect));
    QVERIFY(scroller->property("contentHeight").toDouble() > scroller->height());

    // Focusing the last command row scrolls it into the visible viewport.
    auto* lastRow = f.detail(window, QStringLiteral("item.17"));
    QVERIFY(lastRow);
    lastRow->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(scroller->property("contentY").toDouble() > 0);
    const QRectF lastRect = lastRow->mapRectToScene({0, 0, lastRow->width(), lastRow->height()});
    QVERIFY(scrollerRect.intersects(lastRect));
}

WINDOW_SYSTEM_TEST_MAIN(StatusBarTest, "status-bar", Gui)
#include "status_bar_test.moc"
