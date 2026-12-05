#include <window_system/window_manager.hpp>
#include <window_system/quick_workspace.hpp>

#include <QGuiApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QJsonArray>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using namespace window_system;

namespace {

TabOptions editorOptions(const QString& title, const QString& text)
{
    return {title, QStringLiteral("test.editor"), {{QStringLiteral("text"), text}}};
}

void deliverDeferredDeletes()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

QSet<TabId> tabSet(const QVector<TabId>& tabs)
{
    return QSet<TabId>(tabs.cbegin(), tabs.cend());
}

} // namespace

class WorkspaceTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();
    void refusedFamilyCloseLeavesEveryWindowAndContentAlive();
    void closeWindowRejectsContentAddedDuringConfirmation_data();
    void closeWindowRejectsContentAddedDuringConfirmation();
    void closeRejectsPanesAddedDuringConfirmation_data();
    void closeRejectsPanesAddedDuringConfirmation();
    void recursiveCloseCannotBypassConfirmation();
    void closingFloatingWindowOnlyReleasesItsOwnContent();
    void closingAnUnrelatedPaneCannotCloseTheTab();
    void allCommandsCanBeBoundAndDefaultsHaveNoCollisions();
    void customCommandsReceiveArgumentsAndRespectTheirPrecondition();
    void invalidTabArgumentCannotChangeEdgeLayout();
    void restoredWindowTitlesSurviveFreshAndExistingHosts();
    void windowsWithoutAPresentationKeepTheirRecords();
    void emptyRootWithFloatingContentSurvivesAutomaticClosePolicy();
    void bulkCloseCommandsRespectTheSelectedTabAndGroup_data();
    void bulkCloseCommandsRespectTheSelectedTabAndGroup();
    void refusedBulkCloseIsAtomicAndDoesNotCloseNewTabs();
    void closeAllApprovesOnceAndSavesTheCompleteWorkspace();
    void refusedCloseAllPreservesEveryFamily();
    void closeAllRejectsChangesDuringCallbacks_data();
    void closeAllRejectsChangesDuringCallbacks();
    void recursiveCloseAllCannotBypassConfirmation();
    void closeAllHandlesManagerDestruction_data();
    void closeAllHandlesManagerDestruction();
    void closeAllFromLayoutNotificationEmitsClosedOnce();
    void closeAllAllowsUnchangedFocusAfterApproval();
    void closeAllRejectsModelChangeFromGuard_data();
    void closeAllRejectsModelChangeFromGuard();
    void closeAllRejectsToolbarEditFromGuard();
};

void WorkspaceTest::initTestCase()
{
    qApp->setQuitOnLastWindowClosed(false);
}

void WorkspaceTest::cleanup()
{
    deliverDeferredDeletes();
}

void WorkspaceTest::refusedFamilyCloseLeavesEveryWindowAndContentAlive()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> first;
    QPointer<QQuickItem> second;
    const auto rootTab = manager.addTab(root, editorOptions("Root", "Root document"));
    const auto floatingTab = manager.addTab(root, editorOptions("Float", "Floating document"));
    const auto floating = manager.detachTab(floatingTab);
    QTRY_VERIFY(workspace.content(manager.model().tab(floatingTab)->activePane));
    first = workspace.content(manager.model().tab(rootTab)->activePane);
    second = workspace.content(manager.model().tab(floatingTab)->activePane);
    QPointer<QQuickWindow> rootWindow = workspace.window(root);
    QPointer<QQuickWindow> floatingWindow = workspace.window(floating);
    QVector<TabId> permissionRequest;
    int permissionCalls = 0;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) {
        permissionRequest = tabs;
        ++permissionCalls;
        return false;
    });
    const auto before = manager.model().toJson();
    QVERIFY(!manager.requestCloseWindow(root));
    QCOMPARE(permissionCalls, 1);
    QCOMPARE(tabSet(permissionRequest), (QSet<TabId>{rootTab, floatingTab}));
    QCOMPARE(manager.model().toJson(), before);
    deliverDeferredDeletes();
    QVERIFY(first && second && rootWindow && floatingWindow);
    manager.setCloseGuard([](const QVector<TabId>&) { return true; });
    QVERIFY(manager.requestCloseWindow(root));
    deliverDeferredDeletes();
    QVERIFY(first.isNull() && second.isNull() && rootWindow.isNull() && floatingWindow.isNull());
}

void WorkspaceTest::closeWindowRejectsContentAddedDuringConfirmation_data()
{
    QTest::addColumn<bool>("newFloatingWindow");
    QTest::newRow("new-tab") << false;
    QTest::newRow("new-family-window") << true;
}

void WorkspaceTest::closeWindowRejectsContentAddedDuringConfirmation()
{
    QFETCH(bool, newFloatingWindow);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> original;
    const auto originalTab = manager.addTab(root, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.content(manager.model().tab(originalTab)->activePane));
    original = workspace.content(manager.model().tab(originalTab)->activePane);
    QPointer<QQuickItem> added;
    TabId addedTab;
    WindowId addedWindow;
    QVector<TabId> approvedTabs;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) {
        approvedTabs = tabs;
        addedWindow = newFloatingWindow ? manager.createWindow(WindowKind::Floating, {}, root) : root;
        addedTab = manager.addTab(addedWindow, editorOptions("Added", "Added during confirmation"));
        return true;
    });
    QVERIFY(!manager.requestCloseWindow(root));
    QCOMPARE(approvedTabs, (QVector<TabId>{originalTab}));
    QVERIFY(!addedTab.isNull());
    deliverDeferredDeletes();
    added = workspace.content(manager.model().tab(addedTab)->activePane);
    QVERIFY(original && added);
    QVERIFY(manager.model().window(root));
    QVERIFY(manager.model().window(addedWindow));
    QVERIFY(manager.model().tab(originalTab));
    QVERIFY(manager.model().tab(addedTab));
    QVERIFY(manager.model().validate().ok);

    manager.setCloseGuard([](const QVector<TabId>&) { return true; });
    QVERIFY(manager.requestCloseWindow(root));
    deliverDeferredDeletes();
    QVERIFY(original.isNull() && added.isNull());
    QVERIFY(manager.model().windows().isEmpty());
}

void WorkspaceTest::closeRejectsPanesAddedDuringConfirmation_data()
{
    QTest::addColumn<bool>("closeOnePane");
    QTest::newRow("close-tab") << false;
    QTest::newRow("close-pane") << true;
}

void WorkspaceTest::closeRejectsPanesAddedDuringConfirmation()
{
    QFETCH(bool, closeOnePane);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> original;
    const auto tab = manager.addTab(root, editorOptions("Original", "Original pane"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    original = workspace.content(manager.model().tab(tab)->activePane);
    const auto originalPane = manager.model().tab(tab)->activePane;
    if (closeOnePane)
        QVERIFY(!manager.splitPane(tab, originalPane, Placement::Right).isNull());
    const auto originalPanes = tabSet(manager.model().panes(tab));
    QPointer<QQuickItem> added;
    PaneId addedPane;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        addedPane = manager.splitPane(tab, originalPane, Placement::Bottom);
        return true;
    });
    QVERIFY(!(closeOnePane ? manager.closePane(tab, originalPane) : manager.closeTab(tab)));
    QVERIFY(!addedPane.isNull());
    deliverDeferredDeletes();
    added = workspace.content(addedPane);
    QVERIFY(original && added);
    auto expectedPanes = originalPanes;
    expectedPanes.insert(addedPane);
    QCOMPARE(tabSet(manager.model().panes(tab)), expectedPanes);
    QCOMPARE(workspace.content(originalPane), original.data());
    QCOMPARE(workspace.content(addedPane), added.data());
    QVERIFY(manager.model().validate().ok);
}

void WorkspaceTest::recursiveCloseCannotBypassConfirmation()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> content;
    const auto tab = manager.addTab(root, editorOptions("Retained", "Retained until approved"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    content = workspace.content(manager.model().tab(tab)->activePane);
    bool nestedWindowClose = true;
    bool nestedTabClose = true;
    int guardCalls = 0;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        ++guardCalls;
        manager.setCloseGuard({});
        nestedWindowClose = manager.requestCloseWindow(root);
        nestedTabClose = manager.closeTab(tab);
        return false;
    });
    const auto before = manager.model().toJson();
    QVERIFY(!manager.requestCloseWindow(root));
    QCOMPARE(guardCalls, 1);
    QVERIFY(!nestedWindowClose && !nestedTabClose);
    deliverDeferredDeletes();
    QCOMPARE(manager.model().toJson(), before);
    QVERIFY(content);
    QVERIFY(manager.requestCloseWindow(root));
    deliverDeferredDeletes();
    QVERIFY(content.isNull());
}

void WorkspaceTest::closingFloatingWindowOnlyReleasesItsOwnContent()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> rootContent;
    QPointer<QQuickItem> floatContent;
    const auto rootTab = manager.addTab(root, editorOptions("Root", "Root stays"));
    const auto floatingTab = manager.addTab(root, editorOptions("Float", "Float closes"));
    const auto floating = manager.detachTab(floatingTab);
    QTRY_VERIFY(workspace.content(manager.model().tab(floatingTab)->activePane));
    rootContent = workspace.content(manager.model().tab(rootTab)->activePane);
    floatContent = workspace.content(manager.model().tab(floatingTab)->activePane);
    QVector<TabId> permissionRequest;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) { permissionRequest = tabs; return true; });
    QVERIFY(manager.requestCloseWindow(floating));
    QCOMPARE(permissionRequest, (QVector<TabId>{floatingTab}));
    deliverDeferredDeletes();
    QVERIFY(floatContent.isNull());
    QVERIFY(rootContent);
    QVERIFY(manager.model().window(root));
    QVERIFY(manager.model().tab(rootTab));
    QVERIFY(!manager.model().tab(floatingTab));
}

void WorkspaceTest::closingAnUnrelatedPaneCannotCloseTheTab()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> content;
    const auto tab = manager.addTab(root, editorOptions("Retained", "Must survive"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    content = workspace.content(manager.model().tab(tab)->activePane);
    const auto before = manager.model().toJson();
    QVERIFY(!manager.closePane(tab, QUuid::createUuid()));
    deliverDeferredDeletes();
    QCOMPARE(manager.model().toJson(), before);
    QVERIFY(content);
    QVERIFY(manager.model().tab(tab));
}

void WorkspaceTest::allCommandsCanBeBoundAndDefaultsHaveNoCollisions()
{
    WindowManager manager;
    const auto catalog = manager.commands().commands();
    QVERIFY(!catalog.isEmpty());
    QSet<QString> identifiers;
    QSet<QString> defaultShortcuts;
    for (const auto& command : catalog) {
        QVERIFY2(!command.id.isEmpty() && bool(command.execute), qPrintable(command.id));
        QVERIFY2(!identifiers.contains(command.id), qPrintable(command.id));
        identifiers.insert(command.id);
        if (!command.shortcut.isEmpty()) {
            const auto shortcut = command.shortcut.toString(QKeySequence::PortableText);
            QVERIFY2(!defaultShortcuts.contains(shortcut), qPrintable("Default shortcut collision: " + command.id + " / " + shortcut));
            defaultShortcuts.insert(shortcut);
        }
        const QKeySequence userShortcut("Ctrl+Alt+Shift+F24");
        QVERIFY(manager.commands().setShortcut(command.id, userShortcut));
        QCOMPARE(manager.commands().find(command.id)->shortcut, userShortcut);
        QVERIFY(manager.commands().setShortcut(command.id, {}));
    }
    QCOMPARE(manager.commands().commands().size(), catalog.size());
    QVERIFY(!manager.commands().setShortcut("missing.command", QKeySequence("Ctrl+F24")));
    Command duplicate = catalog.first();
    QVERIFY(!manager.commands().add(std::move(duplicate)));
    QCOMPARE(manager.commands().commands().size(), catalog.size());
}

void WorkspaceTest::customCommandsReceiveArgumentsAndRespectTheirPrecondition()
{
    WindowManager manager;
    const auto root = manager.createWindow();
    const auto tab = manager.addTab(root, editorOptions("Context", "Context"));
    int calls = 0;
    CommandContext captured;
    QVERIFY(manager.commands().add({"test.hostCommand", "Host command", "Host", {},
        [](const CommandContext& context) { return context.args.value("allowed").toBool(); },
        [&](const CommandContext& context) { captured = context; ++calls; return true; }}));
    QVERIFY(!manager.execute("test.hostCommand", {{"allowed", false}}, root));
    QCOMPARE(calls, 0);
    QVERIFY(manager.execute("test.hostCommand", {{"allowed", true}, {"value", 42}}, root));
    QCOMPARE(calls, 1);
    QCOMPARE(captured.window, root);
    QCOMPARE(captured.tab, tab);
    QCOMPARE(captured.pane, manager.model().tab(tab)->activePane);
    QCOMPARE(captured.args.value("value").toInt(), 42);
    QVERIFY(!manager.execute("test.missingCommand", {}, root));
    QCOMPARE(calls, 1);
}

void WorkspaceTest::invalidTabArgumentCannotChangeEdgeLayout()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto source = manager.createWindow();
    const auto target = manager.createWindow();
    QPointer<QQuickItem> content;
    const auto tab = manager.addTab(source, editorOptions("Retained", "Retained content"));
    const auto pane = manager.model().tab(tab)->activePane;
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    content = workspace.content(manager.model().tab(tab)->activePane);
    const auto before = manager.model().toJson();
    QSignalSpy failure(&manager, &WindowManager::commandFailed);
    QVERIFY(!manager.execute("workspace.moveTabToEdge", {
        {"tab", QUuid::createUuid()}, {"targetWindow", target}, {"edge", int(Edge::Left)}
    }, source));
    QCOMPARE(failure.count(), 1);
    QCOMPARE(manager.model().toJson(), before);
    QCOMPARE(workspace.content(pane), content.data());
    QCOMPARE(content->window(), workspace.window(source));
    QVERIFY(manager.model().validate().ok);
}

void WorkspaceTest::restoredWindowTitlesSurviveFreshAndExistingHosts()
{
    QJsonObject snapshot;
    WindowId root;
    WindowId floating;
    {
        WindowManager source;
        QuickWorkspace sourceWorkspace(source);
        sourceWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        root = source.createWindow(WindowKind::Workbench, {"Saved host", QSize(980, 640)});
        source.addTab(root, editorOptions("Root", "Root"));
        const auto tab = source.addTab(root, editorOptions("Float", "Float"));
        floating = source.detachTab(tab);
        QTRY_VERIFY(sourceWorkspace.window(floating));
        snapshot = source.saveLayout();
    }
    deliverDeferredDeletes();
    WindowManager restored;
    QuickWorkspace restoredWorkspace(restored);
    restoredWorkspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot).ok);
    QCoreApplication::sendPostedEvents(&restoredWorkspace, QEvent::MetaCall);
    QVERIFY(restoredWorkspace.window(root)->title().endsWith(" — Saved host"));
    QVERIFY(restoredWorkspace.window(floating)->title().contains("Saved host"));
    auto records = snapshot.value("windows").toArray();
    for (qsizetype i = 0; i < records.size(); ++i) {
        auto record = records.at(i).toObject();
        record.insert("title", "Updated host"); records[i] = record;
    }
    snapshot.insert("windows", records);
    QVERIFY(restored.restoreLayout(snapshot).ok);
    QCoreApplication::sendPostedEvents(&restoredWorkspace, QEvent::MetaCall);
    QVERIFY(restoredWorkspace.window(root)->title().endsWith(" — Updated host"));
    QVERIFY(restoredWorkspace.window(floating)->title().contains("Updated host"));
    for (const auto& entry : restored.saveLayout().value("windows").toArray())
        QCOMPARE(entry.toObject().value("title").toString(), QStringLiteral("Updated host"));
    QVERIFY(restored.execute("window.new", {}, root));
    const auto newWindow = restored.model().windowOrder().last();
    QTRY_VERIFY(restoredWorkspace.window(newWindow));
    QVERIFY(newWindow != root && newWindow != floating);
    QCOMPARE(restoredWorkspace.window(newWindow)->title(), QStringLiteral("Updated host"));
}

// A manager no presentation shows still saves each window, without a
// position; a presentation restoring it places it as a new window.
void WorkspaceTest::windowsWithoutAPresentationKeepTheirRecords()
{
    WindowManager manager;
    WindowOptions options{"Headless host", QSize(900, 640)};
    options.statusBarVisible = false;
    const auto window = manager.createWindow(WindowKind::Workbench, options);
    QVERIFY(!manager.addTab(window, editorOptions("Notes", "Kept")).isNull());
    const auto snapshot = manager.saveLayout();
    const auto records = snapshot.value("windows").toArray();
    QCOMPARE(records.size(), 1);
    const auto record = records.first().toObject();
    QCOMPARE(record.value("title").toString(), QStringLiteral("Headless host"));
    QCOMPARE(record.value("width").toInt(), 900);
    QCOMPARE(record.value("height").toInt(), 640);
    QVERIFY(!record.value("statusBarVisible").toBool());
    QVERIFY(!record.contains("x") && !record.contains("y"));
    WindowManager restored;
    QuickWorkspace workspace(restored);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    QVERIFY(restored.restoreLayout(snapshot).ok);
    QTRY_VERIFY(workspace.window(window));
    QVERIFY(workspace.window(window)->title().contains("Headless host"));
    QCOMPARE(workspace.window(window)->size(), QSize(900, 640));
    QVERIFY(!restored.saveLayout().value("windows").toArray().first().toObject().value("statusBarVisible").toBool());
}

void WorkspaceTest::emptyRootWithFloatingContentSurvivesAutomaticClosePolicy()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto tab = manager.addTab(root, editorOptions("Only", "Floating keeps family alive"));
    auto behavior = manager.behavior();
    behavior.closeEmptyWorkbench = true;
    manager.setBehavior(behavior);
    const auto floating = manager.detachTab(tab);
    deliverDeferredDeletes();
    QVERIFY(manager.model().window(root));
    QVERIFY(workspace.window(root));
    QVERIFY(manager.model().window(floating));
    QVERIFY(manager.model().orderedTabs(root).isEmpty());
    QVERIFY(manager.model().familyHasTabs(manager.model().window(root)->familyId));
    QVERIFY(manager.requestCloseWindow(floating));
    QTRY_VERIFY(manager.model().windows().isEmpty());
}

void WorkspaceTest::bulkCloseCommandsRespectTheSelectedTabAndGroup_data()
{
    QTest::addColumn<QString>("scope"); QTest::addColumn<QVector<int>>("surviving");
    QTest::newRow("left") << QStringLiteral("left") << QVector<int>{1, 2, 3};
    QTest::newRow("right") << QStringLiteral("right") << QVector<int>{0, 1};
    QTest::newRow("others") << QStringLiteral("others") << QVector<int>{1};
    QTest::newRow("all") << QStringLiteral("all") << QVector<int>{};
}
void WorkspaceTest::bulkCloseCommandsRespectTheSelectedTabAndGroup()
{
    QFETCH(QString, scope); QFETCH(QVector<int>, surviving);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto window = manager.createWindow();
    QVector<TabId> tabs; QVector<QPointer<QQuickItem>> contents;
    for (int i = 0; i < 4; ++i) {
        tabs << manager.addTab(window, editorOptions(QString::number(i), QString::number(i)));
    }
    QPointer<QQuickItem> independent;
    const auto other = manager.addTab(window, editorOptions("Independent", "Independent"));
    QVERIFY(manager.moveTab(other, manager.model().groupForTab(tabs.first()), Placement::Right));
    QTRY_VERIFY(workspace.content(manager.model().tab(other)->activePane));
    independent = workspace.content(manager.model().tab(other)->activePane);
    for (const auto tab : tabs) contents.append(workspace.content(manager.model().tab(tab)->activePane));
    QVERIFY(manager.activateTab(tabs[1]));
    QVERIFY(manager.execute("workspace.closeTabs." + scope, {}, window));
    deliverDeferredDeletes();
    for (int i = 0; i < tabs.size(); ++i) {
        QCOMPARE(manager.model().tab(tabs[i]) != nullptr, surviving.contains(i));
        QCOMPARE(!contents[i].isNull(), surviving.contains(i));
    }
    QVERIFY(manager.model().tab(other)); QVERIFY(independent);
    QVERIFY(manager.model().validate().ok);
}
void WorkspaceTest::refusedBulkCloseIsAtomicAndDoesNotCloseNewTabs()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto a = manager.addTab(window, editorOptions("A", "A"));
    const auto b = manager.addTab(window, editorOptions("B", "B"));
    int requests = 0;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) { ++requests; return tabs.size() == 1; });
    const auto before = manager.model().toJson();
    QVERIFY(!manager.closeTabs({a, b})); QCOMPARE(requests, 1); QCOMPARE(manager.model().toJson(), before);
    TabId added;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) {
        ++requests;
        added = manager.addTab(window, editorOptions("New", "New"));
        return tabSet(tabs) == (QSet<TabId>{a, b});
    });
    QVERIFY(manager.closeTabs({a, b}));
    QVERIFY(!added.isNull()); QVERIFY(manager.model().tab(added));
    QCOMPARE(manager.model().orderedTabs(window), (QVector<TabId>{added}));
    QVERIFY(manager.model().validate().ok);
}

void WorkspaceTest::closeAllApprovesOnceAndSavesTheCompleteWorkspace()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto first = manager.createWindow();
    const auto second = manager.createWindow();
    QVector<QPointer<QQuickItem>> contents;
    const auto a = manager.addTab(first, editorOptions("First", "First"));
    const auto b = manager.addTab(second, editorOptions("Second", "Second"));
    const auto c = manager.addTab(first, editorOptions("Float", "Float"));
    const auto floating = manager.detachTab(c);
    QTRY_VERIFY(workspace.content(manager.model().tab(c)->activePane));
    contents = {workspace.content(manager.model().tab(a)->activePane), workspace.content(manager.model().tab(b)->activePane), workspace.content(manager.model().tab(c)->activePane)};
    const auto before = manager.saveLayout();
    int approvalCalls = 0;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) {
        ++approvalCalls;
        return tabSet(tabs) == (QSet<TabId>{a, b, c});
    });
    QJsonObject saved;
    QObject::connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] {
        saved = manager.saveLayout();
        QVERIFY(manager.model().window(first)); QVERIFY(manager.model().window(second));
        QVERIFY(manager.model().window(floating));
        for (const auto& content : contents) QVERIFY(content);
    });
    QSignalSpy finalSave(&manager, &WindowManager::lastWindowAboutToClose);
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QVERIFY(manager.requestCloseAllWindows());
    QCOMPARE(approvalCalls, 1); QCOMPARE(finalSave.count(), 1); QCOMPARE(closed.count(), 1);
    QCOMPARE(saved, before); QCOMPARE(saved.value("windows").toArray().size(), 3);
    QVERIFY(manager.model().windows().isEmpty()); QVERIFY(manager.model().tabs().isEmpty());
    QVERIFY(!manager.requestCloseAllWindows()); QCOMPARE(closed.count(), 1);
    deliverDeferredDeletes();
    for (const auto& content : contents) QVERIFY(content.isNull());
}

void WorkspaceTest::refusedCloseAllPreservesEveryFamily()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    QPointer<QQuickItem> a; QPointer<QQuickItem> b;
    const auto firstTab = manager.addTab(first, editorOptions("First", "First"));
    const auto secondTab = manager.addTab(second, editorOptions("Second", "Second"));
    const auto floating = manager.detachTab(secondTab);
    QTRY_VERIFY(workspace.content(manager.model().tab(secondTab)->activePane));
    a = workspace.content(manager.model().tab(firstTab)->activePane);
    b = workspace.content(manager.model().tab(secondTab)->activePane);
    const auto before = manager.saveLayout();
    int approvals = 0;
    QVector<TabId> requested;
    manager.setCloseGuard([&](const QVector<TabId>& tabs) {
        ++approvals; requested = tabs; return false;
    });
    QSignalSpy finalSave(&manager, &WindowManager::lastWindowAboutToClose);
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QVERIFY(!manager.requestCloseAllWindows());
    QCOMPARE(approvals, 1); QCOMPARE(manager.saveLayout(), before);
    QCOMPARE(tabSet(requested), (QSet<TabId>{firstTab, secondTab}));
    QCOMPARE(finalSave.count(), 0); QCOMPARE(closed.count(), 0);
    deliverDeferredDeletes(); QVERIFY(a && b); QVERIFY(manager.model().window(floating));
    manager.setCloseGuard({}); QVERIFY(manager.requestCloseAllWindows());
    QCOMPARE(closed.count(), 1);
}

void WorkspaceTest::closeAllRejectsChangesDuringCallbacks_data()
{
    QTest::addColumn<bool>("notification"); QTest::addColumn<QString>("mutation");
    for (const bool notification : {false, true})
        for (const auto* mutation : {"pane", "tab", "window", "options", "placement", "layout"})
            QTest::newRow(qPrintable(QString("%1-%2").arg(notification ? "notification" : "approval", mutation)))
                << notification << QString(mutation);
}
void WorkspaceTest::closeAllRejectsChangesDuringCallbacks()
{
    QFETCH(bool, notification); QFETCH(QString, mutation);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    QPointer<QQuickItem> original;
    const auto tab = manager.addTab(first, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    original = workspace.content(manager.model().tab(tab)->activePane);
    const auto pane = manager.model().tab(tab)->activePane;
    const auto other = manager.addTab(second, editorOptions("Other", "Other"));
    QPointer<QQuickItem> added; TabId addedTab; PaneId addedPane; WindowId addedWindow;
    bool changed = false;
    auto mutate = [&] {
        changed = true;
        if (mutation == "pane") {
            addedPane = manager.splitPane(tab, pane, Placement::Right);
        } else if (mutation == "tab") {
            addedTab = manager.addTab(first, editorOptions("Added", "Added"));
            addedPane = manager.model().tab(addedTab)->activePane;
        } else if (mutation == "window") addedWindow = manager.createWindow();
        else if (mutation == "options") QVERIFY(manager.setSideBarsVisible(first, false));
        else if (mutation == "placement") workspace.window(first)->setPosition(321, 234);
        else QVERIFY(manager.moveTab(other, manager.model().groupForTab(tab), Placement::Right));
    };
    manager.setCloseGuard([&](const QVector<TabId>&) { if (!notification) mutate(); return true; });
    QObject::connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] { if (notification) mutate(); });
    QTRY_VERIFY(workspace.window(second));
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QVERIFY(!manager.requestCloseAllWindows()); QVERIFY(changed); QCOMPARE(closed.count(), 0);
    deliverDeferredDeletes(); added = workspace.content(addedPane); QVERIFY(original); QVERIFY(manager.model().window(first));
    QVERIFY(manager.model().window(second)); QVERIFY(manager.model().tab(tab)); QVERIFY(manager.model().tab(other));
    if (mutation == "pane") { QVERIFY(!addedPane.isNull()); QCOMPARE(workspace.content(addedPane), added.data()); }
    if (mutation == "tab") { QVERIFY(!addedTab.isNull()); QVERIFY(manager.model().tab(addedTab)); QVERIFY(added); }
    if (mutation == "window") { QVERIFY(!addedWindow.isNull()); QVERIFY(manager.model().window(addedWindow)); }
    QVERIFY(manager.model().validate().ok);
}

void WorkspaceTest::recursiveCloseAllCannotBypassConfirmation()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto empty = manager.createWindow();
    QPointer<QQuickItem> original;
    const auto tab = manager.addTab(root, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    original = workspace.content(manager.model().tab(tab)->activePane);
    const auto pane = manager.model().tab(tab)->activePane;
    int approvals = 0;
    QVector<bool> nestedResults;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        ++approvals; manager.setCloseGuard({});
        nestedResults = {manager.requestCloseAllWindows(), manager.requestCloseWindow(root),
            manager.requestCloseWindow(empty), manager.closeTab(tab), manager.closeTabs({tab}), manager.closePane(tab, pane)};
        return false;
    });
    const auto before = manager.saveLayout();
    QVERIFY(!manager.requestCloseAllWindows()); QCOMPARE(approvals, 1);
    QCOMPARE(nestedResults, (QVector<bool>{false, false, false, false, false, false}));
    QCOMPARE(manager.saveLayout(), before); QVERIFY(original);
    QVERIFY(manager.requestCloseAllWindows());
}

void WorkspaceTest::closeAllHandlesManagerDestruction_data()
{
    QTest::addColumn<QString>("stage");
    for (const auto* stage : {"approval", "notification", "closed"}) QTest::newRow(stage) << QString(stage);
}
void WorkspaceTest::closeAllHandlesManagerDestruction()
{
    QFETCH(QString, stage);
    auto manager = std::make_unique<WindowManager>(); const auto root = manager->createWindow();
    manager->addTab(root, editorOptions("Original", "Original"));
    QPointer<WindowManager> observed(manager.get());
    if (stage == "approval") manager->setCloseGuard([&](const QVector<TabId>&) { manager.reset(); return true; });
    else QObject::connect(manager.get(), stage == "notification" ? &WindowManager::lastWindowAboutToClose
        : &WindowManager::allWindowsClosed, [&] { manager.reset(); });
    const bool accepted = manager->requestCloseAllWindows();
    QVERIFY(observed.isNull()); QCOMPARE(accepted, stage == "closed");
}

void WorkspaceTest::closeAllFromLayoutNotificationEmitsClosedOnce()
{
    WindowManager manager; const auto root = manager.createWindow();
    const auto tab = manager.addTab(root, editorOptions("Original", "Original"));
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QSignalSpy finalSave(&manager, &WindowManager::lastWindowAboutToClose);
    bool requested = false; bool accepted = false;
    QObject::connect(&manager, &WindowManager::layoutChanged, &manager, [&] {
        if (!requested) { requested = true; accepted = manager.requestCloseAllWindows(); }
    });
    QVERIFY(manager.setTabIconVisible(tab, false)); QVERIFY(requested && accepted);
    QCOMPARE(closed.count(), 1); QCOMPARE(finalSave.count(), 1); QVERIFY(manager.model().windows().isEmpty());
}
void WorkspaceTest::closeAllAllowsUnchangedFocusAfterApproval()
{
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    const auto tab = manager.addTab(root, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.window(root));
    const auto before = manager.saveLayout(); bool focused = false;
    manager.setCloseGuard([&](const QVector<TabId>&) { focused = manager.activateTab(tab); return true; });
    QJsonObject saved;
    QObject::connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] { saved = manager.saveLayout(); });
    QVERIFY(manager.requestCloseAllWindows()); QVERIFY(focused); QCOMPARE(saved, before);
}

void WorkspaceTest::closeAllRejectsModelChangeFromGuard_data()
{
    QTest::addColumn<bool>("notification");
    QTest::newRow("approval") << false;
    QTest::newRow("notification") << true;
}
void WorkspaceTest::closeAllRejectsModelChangeFromGuard()
{
    QFETCH(bool, notification);
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> content;
    const auto tab = manager.addTab(root, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.content(manager.model().tab(tab)->activePane));
    content = workspace.content(manager.model().tab(tab)->activePane);
    bool renamed = false;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        if (!notification) renamed = manager.renameTab(tab, "Renamed");
        return true;
    });
    QObject::connect(&manager, &WindowManager::lastWindowAboutToClose, &manager, [&] {
        if (notification) renamed = manager.renameTab(tab, "Renamed");
    });
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QVERIFY(!manager.requestCloseAllWindows()); QVERIFY(renamed); QCOMPARE(closed.count(), 0);
    deliverDeferredDeletes(); QVERIFY(content); QVERIFY(manager.model().window(root));
    QCOMPARE(manager.model().tab(tab)->title, QString("Renamed"));
    QCOMPARE(workspace.content(manager.model().tab(tab)->activePane), content.data());
    QVERIFY(manager.model().validate().ok);
}
void WorkspaceTest::closeAllRejectsToolbarEditFromGuard()
{
    // The model-free view comparison still covers toolbar state.
    WindowManager manager;
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    QPointer<QQuickItem> content;
    manager.addTab(root, editorOptions("Original", "Original"));
    QTRY_VERIFY(workspace.content(manager.model().tab(manager.model().orderedTabs(root).first())->activePane));
    content = workspace.content(manager.model().tab(manager.model().orderedTabs(root).first())->activePane);
    const auto before = manager.saveLayout();
    bool edited = false;
    manager.setCloseGuard([&](const QVector<TabId>&) {
        edited = manager.setToolbarsLocked(root, false) && manager.saveLayout() != before;
        return true;
    });
    QSignalSpy closed(&manager, &WindowManager::allWindowsClosed);
    QVERIFY(!manager.requestCloseAllWindows()); QVERIFY(edited); QCOMPARE(closed.count(), 0);
    deliverDeferredDeletes(); QVERIFY(content); QVERIFY(manager.model().window(root));
}

QTEST_MAIN(WorkspaceTest)
#include "workspace_test.moc"
