// SPDX-License-Identifier: MIT
// The workbench status bar on a Quick workbench: its menu listing each
// entry with its state, entries hidden apart from the whole bar and across
// window kinds, the message and current tab it shows, host code deleting
// the manager while an entry hides or a menu is open, its height, command
// items acting in their own window from the mouse and the keyboard, queued
// clicks of removed items, and items without text. Preferences also round
// trip through a saved layout and reject invalid input.
#include "translation_checks.hpp"
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTest>
#include <algorithm>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {
// A Quick workbench whose content items stay with their panes.
struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>(WindowManager::Presentation::External);
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    Fixture() { workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; }); }
    ~Fixture() { workspace.reset(); }
    QQuickWindow* view(WindowId window) const { return workspace ? workspace->window(window) : nullptr; }
    QQuickWindow* show(WindowId window) const
    {
        QQuickWindow* shown = nullptr;
        if (!QTest::qWaitFor([&] { return (shown = view(window)); })) return nullptr;
        shown->requestActivate();
        return QTest::qWaitForWindowActive(shown) ? shown : nullptr;
    }
    QQuickItem* entry(WindowId window, const QString& name) const
    {
        auto* shown = view(window);
        return shown ? shown->contentItem()->findChild<QQuickItem*>(name) : nullptr;
    }
    // Opens the bar's menu as a right click does.
    QQuickWindow* openMenu(WindowId window) const
    {
        auto* shown = view(window);
        auto* bar = entry(window, QStringLiteral("StatusBar"));
        if (!shown || !bar || !QTest::qWaitFor([&] { return !popup(shown); })) return nullptr;
        const auto point = bar->mapToScene(QPointF(4, bar->height() / 2)).toPoint();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, shown->mapToGlobal(point));
        QCoreApplication::sendEvent(shown, &event);
        QQuickWindow* menu = nullptr;
        if (!QTest::qWaitFor([&] { return (menu = popup(shown)); })) return nullptr;
        return QTest::qWaitForWindowExposed(menu) ? menu : nullptr;
    }
};
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }
// The menu's entry toggles, in order.
QStringList toggles(QQuickItem* item)
{
    QStringList result;
    if (item->objectName().startsWith(QStringLiteral("StatusItemToggle/"))) result.append(item->objectName().mid(17));
    for (auto* child : item->childItems()) result += toggles(child);
    return result;
}
// The first text a menu row shows.
QString rowText(QQuickItem* row)
{
    QList<QQuickItem*> items{row};
    while (!items.isEmpty()) {
        auto* item = items.takeFirst();
        if (const auto text = item->property("text"); text.isValid() && !text.toString().isEmpty()) return text.toString();
        items += item->childItems();
    }
    return {};
}
// A click whose command is still queued: QTest's clicks process events.
void clickWithoutProcessing(QQuickWindow* view, const QQuickItem* item)
{
    const QPointF local = item->mapToScene(item->boundingRect().center()), global = view->mapToGlobal(local);
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view, &press); QCoreApplication::sendEvent(view, &release);
}
bool clickRow(QQuickWindow* menu, const QString& id)
{
    auto* row = namedItem(menu->contentItem(), QStringLiteral("StatusItemToggle/") + id);
    if (!row) return false;
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, centre(row));
    return true;
}
} // namespace

class StatusBarTest final : public QObject {
    Q_OBJECT
    translation_test::ChineseUiCatalog chineseUi_;
private slots:
    void initTestCase() { QVERIFY(chineseUi_.install()); qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void theMenuListsEachEntryWithItsState();
    void entriesKeepTheirPreferenceWhileTheBarHides();
    void optionsAndWindowKindChangesKeepTheSamePreference();
    void preferencesRoundTripWithoutChangingOtherWindows();
    void invalidIdsAndTypesDoNotMutatePreferences();
    void statusContentReflectsMessagesAndCurrentTabs();
    void anOpenMenuGoesWithTheManager();
    void entryVisibilityMayDeferManagerDestruction();
    void heightFollowsThemeMetricAndFont();
    void commandItemsUseTheirOwnWindowAndSupportKeyboard();
    void removedCommandItemsCancelQueuedClicks();
    void emptyCommandItemsPreserveVisibilityPreferences();
};

// The menu lists both built-in entries, checked while shown; each toggles
// its entry, and the menu opened again shows the new state.
void StatusBarTest::theMenuListsEachEntryWithItsState()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(f.show(window));
    for (const auto& id : {QStringLiteral("message"), QStringLiteral("workspace")}) {
        auto* content = f.entry(window, id == "message" ? QStringLiteral("StatusMessage") : QStringLiteral("StatusWorkspace"));
        QVERIFY(content); QTRY_VERIFY(content->isVisible());
        auto* menu = f.openMenu(window); QVERIFY(menu);
        QCOMPARE(toggles(menu->contentItem()), (QStringList{QStringLiteral("message"), QStringLiteral("workspace")}));
        QVERIFY(namedItem(menu->contentItem(), QStringLiteral("StatusItemToggle/") + id)->property("checked").toBool());
        QVERIFY(clickRow(menu, id));
        QTRY_VERIFY(!manager.statusItemVisible(window, id));
        QTRY_VERIFY(!content->isVisible());
        menu = f.openMenu(window); QVERIFY(menu);
        QVERIFY(!namedItem(menu->contentItem(), QStringLiteral("StatusItemToggle/") + id)->property("checked").toBool());
        QVERIFY(clickRow(menu, id));
        QTRY_VERIFY(manager.statusItemVisible(window, id));
        QTRY_VERIFY(content->isVisible());
    }
}

// Hiding and showing the whole bar keeps each entry's own preference.
void StatusBarTest::entriesKeepTheirPreferenceWhileTheBarHides()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(f.show(window));
    QVERIFY(manager.setStatusItemVisible(window, "message", false));
    QVERIFY(manager.setStatusBarVisible(window, false));
    QTRY_VERIFY(!f.entry(window, QStringLiteral("StatusBar"))->isVisible());
    QVERIFY(!manager.statusItemVisible(window, "message")); QVERIFY(manager.statusItemVisible(window, "workspace"));
    QVERIFY(manager.setStatusBarVisible(window, true));
    QTRY_VERIFY(f.entry(window, QStringLiteral("StatusBar"))->isVisible());
    QTRY_VERIFY(f.entry(window, QStringLiteral("StatusWorkspace"))->isVisible());
    QVERIFY(!f.entry(window, QStringLiteral("StatusMessage"))->isVisible());
}

// A floating window has no bar; promoted, its bar follows the entries it
// was created without and those hidden since, through every change.
void StatusBarTest::optionsAndWindowKindChangesKeepTheSamePreference()
{
    Fixture f;
    auto& manager = *f.manager;
    WindowOptions options; options.hiddenStatusItems = {"workspace"};
    const auto owner = manager.createWindow();
    manager.addTab(owner, {QStringLiteral("Owner")});
    const auto floating = manager.createWindow(WindowKind::Floating, options, owner);
    manager.addTab(floating, {QStringLiteral("Movable")});
    QVERIFY(f.show(owner)); QVERIFY(f.show(floating));
    const auto bar = [&] { return f.entry(floating, QStringLiteral("StatusBar")); };
    const auto shown = [&](const QString& name) { auto* item = f.entry(floating, name); return item && item->isVisible(); };
    QTRY_VERIFY(bar() && !bar()->isVisible()); QVERIFY(!manager.statusItemVisible(floating, "workspace"));
    QVERIFY(manager.promoteWindow(floating));
    QTRY_VERIFY(bar() && bar()->isVisible());
    QTRY_VERIFY(shown(QStringLiteral("StatusMessage"))); QVERIFY(!shown(QStringLiteral("StatusWorkspace")));
    QVERIFY(manager.setStatusItemVisible(floating, "message", false));
    QVERIFY(manager.demoteWindow(floating, owner));
    QTRY_VERIFY(bar() && !bar()->isVisible());
    QVERIFY(manager.promoteWindow(floating));
    QTRY_VERIFY(bar() && bar()->isVisible());
    QVERIFY(!shown(QStringLiteral("StatusMessage"))); QVERIFY(!shown(QStringLiteral("StatusWorkspace")));
}

void StatusBarTest::preferencesRoundTripWithoutChangingOtherWindows()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    manager.addTab(first, {"One", "label", {}});
    manager.addTab(second, {"Two", "label", {}});
    QVERIFY(manager.setStatusItemVisible(first, "message", false));
    QVERIFY(manager.setStatusItemVisible(second, "workspace", false));
    QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
    const auto snapshot = manager.saveLayout(); WindowManager restored(WindowManager::Presentation::External);
    QuickWorkspace restoredWorkspace(restored);
    restoredWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot));
    QVERIFY(!restored.statusItemVisible(first, "message")); QVERIFY(restored.statusItemVisible(first, "workspace"));
    QVERIFY(restored.statusItemVisible(second, "message")); QVERIFY(!restored.statusItemVisible(second, "workspace"));
    QCOMPARE(restored.model().toJson(), manager.model().toJson());
}

void StatusBarTest::invalidIdsAndTypesDoNotMutatePreferences()
{
    WindowManager manager(WindowManager::Presentation::External); const auto window = manager.createWindow();
    const auto before = manager.saveLayout();
    QVERIFY(!manager.setStatusItemVisible(window, "unknown", false));
    QVERIFY(!manager.setStatusItemVisible(QUuid::createUuid(), "message", false));
    QVERIFY(!manager.execute("window.statusItem.setVisible", {{"item", "message"}, {"visible", 1}}, window));
    QVERIFY(!manager.execute("window.statusItem.setVisible", {{"item", "unknown"}, {"visible", false}}, window));
    QCOMPARE(manager.saveLayout(), before);
}

void StatusBarTest::statusContentReflectsMessagesAndCurrentTabs()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto first = manager.addTab(window, {QStringLiteral("First")});
    const auto second = manager.addTab(window, {QStringLiteral("Second")});
    QVERIFY(f.show(window));
    const auto text = [&](const QString& name) { return f.entry(window, name)->property("text").toString(); };
    manager.setStatus(window, QStringLiteral("Saved"));
    QTRY_COMPARE(text(QStringLiteral("StatusMessage")), QStringLiteral("Saved"));
    QVERIFY(manager.activateTab(first));
    QTRY_COMPARE(text(QStringLiteral("StatusWorkspace")), QStringLiteral("First  ·  2 个标签"));
    QVERIFY(manager.activateTab(second));
    QTRY_COMPARE(text(QStringLiteral("StatusWorkspace")), QStringLiteral("Second  ·  2 个标签"));
}

// Deleting the workspace and manager closes an open status menu.
void StatusBarTest::anOpenMenuGoesWithTheManager()
{
    Fixture f;
    const auto window = f.manager->createWindow();
    f.manager->addTab(window, {QStringLiteral("First")});
    QVERIFY(f.show(window));
    QPointer<QQuickWindow> menu = f.openMenu(window); QVERIFY(menu);
    f.workspace.reset(); f.manager.reset();
    QTRY_VERIFY(!menu || !menu->isVisible());
}

// Host code that deletes the manager later when an entry hides: the
// preference is set first, then everything goes once, queued calls with it.
void StatusBarTest::entryVisibilityMayDeferManagerDestruction()
{
    Fixture f;
    const auto window = f.manager->createWindow();
    f.manager->addTab(window, {QStringLiteral("First")});
    QVERIFY(f.show(window));
    const QPointer<QQuickItem> message = f.entry(window, QStringLiteral("StatusMessage"));
    QTRY_VERIFY(message && message->isVisible());
    const QPointer<WindowManager> retained(f.manager.get());
    const QPointer<QuickWorkspace> workspace(f.workspace.get());
    const QPointer<QQuickWindow> view(f.view(window));
    int destroyed = 0, queued = 0;
    bool preferenceSet = false;
    connect(retained, &QObject::destroyed, this, [&] { ++destroyed; });
    connect(message.data(), &QQuickItem::visibleChanged, this, [&] {
        if (!f.manager) return;
        preferenceSet = !f.manager->statusItemVisible(window, "message") && f.manager->statusItemVisible(window, "workspace");
        f.workspace.release()->deleteLater(); f.manager.release()->deleteLater();
    });
    QVERIFY(retained->setStatusItemVisible(window, "message", false));
    QVERIFY(!f.manager); QVERIFY(retained); QVERIFY(preferenceSet);
    QVERIFY(message && !message->isVisible());
    QMetaObject::invokeMethod(retained, [&] { ++queued; }, Qt::QueuedConnection);
    QMetaObject::invokeMethod(workspace, [&] { ++queued; }, Qt::QueuedConnection);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!retained); QVERIFY(!workspace); QCOMPARE(destroyed, 1);
    QTRY_VERIFY(!view); QVERIFY(!message);
    QCoreApplication::processEvents(); QCOMPARE(queued, 0);
}

// As VS Code's 22 px bar while the font fits; a theme sets another height,
// and a larger application font expands the bar instead of clipping it.
void StatusBarTest::heightFollowsThemeMetricAndFont()
{
    const auto font = QGuiApplication::font();
    const auto restoreFont = qScopeGuard([font] { QGuiApplication::setFont(font); });
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(f.show(window));
    auto* bar = f.entry(window, QStringLiteral("StatusBar")); QVERIFY(bar);
    const auto fitting = [](int metric) { return qreal(std::max(uiPixels(metric), QFontMetrics(QGuiApplication::font()).height() + uiPixels(6))); };
    QCOMPARE(ThemeMetrics{}.statusHeight, 22);
    QTRY_COMPARE(bar->height(), fitting(22));
    auto theme = manager.theme(); theme.metrics.statusHeight = 30; manager.setTheme(theme);
    QTRY_COMPARE(bar->height(), fitting(30));
    theme.metrics.statusHeight = 22; manager.setTheme(theme);
    QTRY_COMPARE(bar->height(), fitting(22));
    auto larger = font; larger.setPointSizeF(std::max(qreal(24), font.pointSizeF() * 2));
    QGuiApplication::setFont(larger);
    QVERIFY(QFontMetrics(larger).height() + uiPixels(6) > uiPixels(22));
    QTRY_COMPARE(bar->height(), fitting(22));
}

// A command item runs its command in the window it was clicked in, with
// that window's tab, and takes Tab focus and Space like a button.
void StatusBarTest::commandItemsUseTheirOwnWindowAndSupportKeyboard()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto first = manager.createWindow(), second = manager.createWindow();
    const auto firstTab = manager.addTab(first, {QStringLiteral("First")});
    const auto secondTab = manager.addTab(second, {QStringLiteral("Second")});
    QVector<CommandContext> calls;
    QVERIFY(manager.commands().add({"test.status", "Status", {}, {}, {},
        [&](const CommandContext& context) { calls.append(context); return true; }}));
    QVERIFY(!manager.registerStatusItem({"bad", "Bad", {}, " invalid "}));
    QVERIFY(manager.registerStatusItem({"running", "Lua 脚本运行中", "停止正在运行的 Lua 脚本", "test.status"}));
    QVERIFY(f.show(second));
    auto* view = f.show(first); QVERIFY(view);
    auto* bar = f.entry(first, QStringLiteral("StatusBar"));
    QQuickItem* item = nullptr;
    QTRY_VERIFY((item = f.entry(first, QStringLiteral("CustomStatusCommandItem"))) && item->isVisible());
    QVERIFY(item->activeFocusOnTab());
    QVERIFY(QRectF(QPointF(), bar->size()).contains(item->mapRectToItem(bar, item->boundingRect())));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(item));
    QTRY_COMPARE(calls.size(), 1);
    QCOMPARE(calls.first().window, first); QCOMPARE(calls.first().tab, firstTab);
    item->forceActiveFocus(Qt::TabFocusReason); QVERIFY(item->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(calls.size(), 2);
    QCOMPARE(calls.last().window, first);
    auto* other = f.show(second); QVERIFY(other);
    auto* secondItem = f.entry(second, QStringLiteral("CustomStatusCommandItem")); QVERIFY(secondItem);
    QTest::mouseClick(other, Qt::LeftButton, Qt::NoModifier, centre(secondItem));
    QTRY_COMPARE(calls.size(), 3);
    QCOMPARE(calls.last().window, second); QCOMPARE(calls.last().tab, secondTab);
}

// A click still queued when its item is removed does not run, even after an
// item with the same ID and command takes its place; nor after the manager
// goes.
void StatusBarTest::removedCommandItemsCancelQueuedClicks()
{
    Fixture f;
    const auto window = f.manager->createWindow();
    f.manager->addTab(window, {QStringLiteral("First")});
    int calls = 0;
    QVERIFY(f.manager->commands().add({"test.status", "Status", {}, {}, {},
        [&](const CommandContext&) { ++calls; return true; }}));
    QVERIFY(f.manager->registerStatusItem({"running", "Running", {}, "test.status"}));
    auto* view = f.show(window); QVERIFY(view);
    QQuickItem* item = nullptr;
    QTRY_VERIFY((item = f.entry(window, QStringLiteral("CustomStatusCommandItem"))) && item->isVisible());
    clickWithoutProcessing(view, item);
    QVERIFY(f.manager->removeStatusItem("running"));
    QVERIFY(f.manager->registerStatusItem({"running", "Replacement", {}, "test.status"}));
    QCoreApplication::processEvents(); QCOMPARE(calls, 0);
    QTRY_VERIFY((item = f.entry(window, QStringLiteral("CustomStatusCommandItem"))) && item->isVisible());
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(item));
    QTRY_COMPARE(calls, 1);
    clickWithoutProcessing(view, item);
    f.workspace.reset(); f.manager.reset();
    QCoreApplication::processEvents(); QCOMPARE(calls, 1);
}

// An item without text hides; the menu names it by its command. Clearing
// and setting the text again keeps the item's own visibility preference.
void StatusBarTest::emptyCommandItemsPreserveVisibilityPreferences()
{
    Fixture f;
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    manager.addTab(window, {QStringLiteral("First")});
    QVERIFY(manager.commands().add({"test.status", "Status", {}, {}, {}, [](const CommandContext&) { return true; }}));
    QVERIFY(manager.registerStatusItem({"running", {}, {}, "test.status"}));
    QVERIFY(f.show(window));
    QQuickItem* item = nullptr;
    QTRY_VERIFY((item = f.entry(window, QStringLiteral("CustomStatusCommandItem"))));
    QVERIFY(!item->isVisible());
    auto* menu = f.openMenu(window); QVERIFY(menu);
    auto* row = namedItem(menu->contentItem(), QStringLiteral("StatusItemToggle/running")); QVERIFY(row);
    QCOMPARE(rowText(row), QStringLiteral("Status"));
    QTest::keyClick(menu, Qt::Key_Escape);
    QVERIFY(manager.setStatusItemText("running", "Running")); QTRY_VERIFY(item->isVisible());
    QVERIFY(manager.setStatusItemVisible(window, "running", false)); QTRY_VERIFY(!item->isVisible());
    QVERIFY(manager.setStatusItemText("running", {}));
    QVERIFY(manager.setStatusItemText("running", "Running again")); QTest::qWait(20); QVERIFY(!item->isVisible());
    QVERIFY(manager.setStatusItemVisible(window, "running", true)); QTRY_VERIFY(item->isVisible());
    QVERIFY(manager.setStatusItemText("running", {})); QTRY_VERIFY(!item->isVisible());
}

QTEST_MAIN(StatusBarTest)
#include "status_bar_test.moc"
