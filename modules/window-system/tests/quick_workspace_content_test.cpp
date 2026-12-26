// SPDX-License-Identifier: MIT
// Phase 10.3: content focus, visibility notifications, and stable pane identity.
// Dimensions: command/user focus, tab/window changes, late subscriptions,
// shared/per-pane bars, tab/pane ownership, fullscreen and zen.
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/peek_item.hpp"
#include "quick_tabs.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;

namespace {
class InputBar final : public QQuickItem {
public:
    InputBar() { setImplicitHeight(24); setAcceptedMouseButtons(Qt::LeftButton); setFocusPolicy(Qt::StrongFocus); }
    int presses = 0;
protected:
    void mousePressEvent(QMouseEvent* event) override { ++presses; event->accept(); forceActiveFocus(Qt::MouseFocusReason); }
};

QRectF area(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); }
}

class QuickWorkspaceContentTest final : public QObject {
    Q_OBJECT
private slots:
    void unrelatedLayoutsPreserveLiveEditors_data()
    {
        QTest::addColumn<QString>("change");
        QTest::newRow("split-inactive-tab") << QStringLiteral("split");
        QTest::newRow("move-unrelated-tab-to-existing-window") << QStringLiteral("move");
        QTest::newRow("metadata-and-theme") << QStringLiteral("theme");
        QTest::newRow("retire-split-root-and-hide-group") << QStringLiteral("retire");
    }

    void unrelatedLayoutsPreserveLiveEditors()
    {
        QFETCH(QString, change);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; FocusScope { TextEdit { focus: true } TextEdit { objectName: 'editor'; text: 'editing'; persistentSelection: true; y: 40 } }", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([&](const TabOptions&, PaneId) { return qobject_cast<QQuickItem*>(component.create()); });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        manager.addTab(window, {QStringLiteral("Sibling")});
        const auto other = manager.addTab(window, {QStringLiteral("Other group")});
        QVERIFY(manager.moveTab(other, manager.model().groupForTab(first), Placement::Right));
        const auto last = manager.addTab(window, {QStringLiteral("Last")}, manager.model().groupForTab(other));
        const auto destination = manager.createWindow();
        manager.addTab(destination, {QStringLiteral("Destination")});
        QVERIFY(manager.activateTab(first));
        const auto pane = manager.model().tab(first)->activePane;
        QTRY_VERIFY(workspace.window(destination) && workspace.content(pane));
        QHash<PaneId, QPointer<QQuickItem>> existing;
        for (const auto tab : manager.model().tabs().keys())
            for (const auto id : manager.model().panes(tab)) { QVERIFY(workspace.content(id)); existing.insert(id, workspace.content(id)); }
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        QPointer<QQuickItem> editor = workspace.content(pane)->findChild<QQuickItem*>(QStringLiteral("editor"));
        QVERIFY(editor);
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 1), Q_ARG(int, 4)));
        PaneId requestedPane = pane;
        if (change == QLatin1String("split")) {
            requestedPane = manager.splitPane(other, manager.model().tab(other)->activePane, Placement::Bottom);
            QVERIFY(!requestedPane.isNull());
        }
        else if (change == QLatin1String("move")) QVERIFY(manager.moveTabToWindow(other, destination));
        else if (change == QLatin1String("theme")) {
            QVERIFY(manager.renameTab(last, QStringLiteral("Renamed")));
            auto theme = manager.theme();
            theme.metrics.iconSize += 4;
            manager.setTheme(theme);
        } else {
            QVERIFY(manager.closeTab(other));
            QVERIFY(manager.moveTabToEdgeBar(last, window, Edge::Left));
        }
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        for (auto it = existing.cbegin(); it != existing.cend(); ++it) {
            if (manager.model().tabForPane(it.key()).isNull()) { QTRY_VERIFY(!it.value()); continue; }
            QVERIFY(it.value());
            QCOMPARE(workspace.content(it.key()), it.value().data());
            QCOMPARE(it.value()->findChild<QQuickItem*>(QStringLiteral("editor"))->property("text").toString(), QStringLiteral("editing"));
        }
        if (change != QLatin1String("retire")) QTRY_COMPARE(manager.context(window).pane, requestedPane);
        if (change == QLatin1String("split")) {
            auto* requested = workspace.content(requestedPane);
            QVERIFY(requested && requested->isAncestorOf(view->activeFocusItem()));
        } else if (change != QLatin1String("retire")) QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(editor->property("selectedText").toString(), QStringLiteral("dit"));
        QVERIFY(manager.focusPane(first, pane));
        QTRY_VERIFY(editor->hasActiveFocus());
        if (change == QLatin1String("theme")) {
            auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
            QVERIFY(dock);
            QTRY_VERIFY([&] {
                auto* group = dock->group(manager.model().groupForTab(last));
                auto* tab = group ? test::tabItem(group, last) : nullptr;
                return tab && tab->property("title").toString() == QStringLiteral("Renamed");
            }());
        }
    }

    void peekAndMinimizeReportActualContentVisibility()
    {
        QHash<PaneId, bool> visibility;
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        manager.setContentVisibilityHandler([&](const QVector<ContentVisibilityChange>& changes) {
            for (const auto& change : changes) visibility.insert(change.pane, change.visible);
        });
        const auto window = manager.createWindow();
        const auto central = manager.addTab(window, {QStringLiteral("Central")});
        const auto side = manager.addTab(window, {QStringLiteral("Side")});
        const auto centralPane = manager.model().tab(central)->activePane;
        const auto sidePane = manager.model().tab(side)->activePane;
        QVERIFY(manager.moveTabToEdge(side, Edge::Right));
        QVERIFY(manager.activateTab(central));
        QTRY_VERIFY(workspace.content(sidePane));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        QTRY_VERIFY(visibility.contains(sidePane) && !visibility.value(sidePane));
        dock->showPeek(manager.model().groupForTab(side), side);
        QTRY_VERIFY(visibility.value(sidePane));
        QVERIFY(workspace.content(sidePane)->isVisible());
        dock->closePeek();
        QTRY_VERIFY(!visibility.value(sidePane));
        QVERIFY(!workspace.content(sidePane)->isVisible());
        QTRY_VERIFY(visibility.value(centralPane));
        view->showMinimized();
        QTRY_VERIFY(view->windowStates().testFlag(Qt::WindowMinimized));
        QTRY_VERIFY(!visibility.value(centralPane));
        view->showNormal();
        QTRY_VERIFY(!view->windowStates().testFlag(Qt::WindowMinimized));
        QTRY_VERIFY(visibility.value(centralPane));
        manager.setContentVisibilityHandler({});
    }

    // A sidebar panel holds the tab's real content with its bars: typing
    // there edits the live document, which keeps its text when the panel
    // closes and opens again and when the tab is pinned.
    void aPanelHoldsTheLiveContentAndItsBars()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; TextEdit { text: 'Persistent editor content' }", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([&](const TabOptions&, PaneId) { return qobject_cast<QQuickItem*>(component.create()); });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("Center")});
        const auto tab = manager.addTab(window, {QStringLiteral("Editor")});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        const QPointer<QQuickItem> document = workspace.content(pane);
        auto* top = new InputBar; auto* bottom = new InputBar;
        QVERIFY(workspace.setPaneBar(pane, top, true));
        QVERIFY(workspace.setPaneBar(pane, bottom, false));
        QVERIFY(manager.moveTabToEdge(tab, Edge::Left));
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const auto inPanel = [&](const QQuickItem* item) {
            return dock->peek() && item && item->isVisible() && item->width() > 0 && dock->peek()->isAncestorOf(item);
        };
        QVERIFY(manager.activateTab(tab));
        QTRY_VERIFY(inPanel(document) && inPanel(top) && inPanel(bottom));
        QVERIFY(document->width() > 120); QVERIFY(document->height() > 80);
        QVERIFY(area(top).bottom() <= area(document).top());
        QVERIFY(area(bottom).top() >= area(document).bottom());
        QTest::mouseClick(view, Qt::LeftButton, {}, area(document).center().toPoint());
        QTRY_VERIFY(document->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_End, Qt::ControlModifier);
        for (const char key : {' ', 'k', 'e', 'p', 't'}) QTest::keyClick(view, key);
        QCOMPARE(document->property("text").toString(), QStringLiteral("Persistent editor content kept"));
        dock->closePeek();
        QTRY_VERIFY(!document->isVisible());
        QVERIFY(manager.activateTab(tab));
        QTRY_VERIFY(inPanel(document) && inPanel(top) && inPanel(bottom));
        QCOMPARE(workspace.content(pane), document.data());
        QCOMPARE(document->property("text").toString(), QStringLiteral("Persistent editor content kept"));
        QVERIFY(manager.pinTab(tab, true));
        QTRY_VERIFY(!dock->peek());
        QTRY_VERIFY(document->window() == view && document->isVisible() && top->isVisible() && bottom->isVisible());
        QCOMPARE(workspace.content(pane), document.data());
        QCOMPARE(document->property("text").toString(), QStringLiteral("Persistent editor content kept"));
        QVERIFY(manager.model().validate().ok);
    }

    void contentFactoryMayReleaseItsWorkspace_data()
    {
        QTest::addColumn<int>("releaseOnCall");
        QTest::newRow("first-content") << 1;
        QTest::newRow("after-one-content") << 2;
    }

    void contentFactoryMayReleaseItsWorkspace()
    {
        QFETCH(int, releaseOnCall);
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        int calls = 0, destroyed = 0;
        QVector<QPointer<QQuickItem>> created;
        workspace->setContentFactory([&](const TabOptions&, PaneId) {
            if (++calls == releaseOnCall) workspace.reset();
            auto* item = new QQuickItem;
            created.append(item);
            connect(item, &QObject::destroyed, this, [&] { ++destroyed; });
            return item;
        });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First")});
        manager.addTab(window, {QStringLiteral("Second")});
        QTRY_VERIFY(!workspace);
        QCOMPARE(calls, releaseOnCall);
        QCOMPARE(destroyed, releaseOnCall);
        for (const auto& item : created) QVERIFY(!item);
        QVERIFY(manager.model().validate());
    }

    void liveEditorsSurviveWindowAndPaneTransfers_data()
    {
        QTest::addColumn<int>("route");
        QTest::newRow("detach-promote-demote-redock") << -1;
        QTest::newRow("extract-pane") << -2;
        QTest::newRow("edge") << int(Edge::Right);
    }

    void liveEditorsSurviveWindowAndPaneTransfers()
    {
        QFETCH(int, route);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        // Like the original editor, the host keeps its selection on focus loss.
        component.setData("import QtQuick; TextEdit { text: 'A live, editable document'; persistentSelection: true }", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) {
            ++creations;
            return qobject_cast<QQuickItem*>(component.create());
        });
        const auto root = manager.createWindow();
        const auto staying = manager.addTab(root, {QStringLiteral("Staying")});
        const auto stayingPane = manager.model().tab(staying)->activePane;
        const auto moving = manager.addTab(root, {QStringLiteral("Moving")});
        const auto originalPane = manager.model().tab(moving)->activePane;
        const auto pane = route == -2 ? manager.splitPane(moving, originalPane, Placement::Right) : originalPane;
        QTRY_VERIFY(workspace.content(pane));
        QPointer<QQuickItem> content = workspace.content(pane), stationary = workspace.content(stayingPane);
        QVERIFY(stationary);
        QSignalSpy destroyed(content, &QObject::destroyed);
        QVERIFY(QMetaObject::invokeMethod(content, "select", Q_ARG(int, 2), Q_ARG(int, 8)));
        QCOMPARE(content->property("selectedText").toString(), QStringLiteral("live, "));
        const int initialCreations = creations;
        if (route == -1) {
            for (int iteration = 0; iteration < 3; ++iteration) {
                const auto floating = manager.detachTab(moving);
                QVERIFY(!floating.isNull());
                QTRY_VERIFY(workspace.window(floating));
                QPointer<QQuickWindow> retired = workspace.window(floating);
                QTRY_COMPARE(content->window(), retired.data());
                QVERIFY(manager.promoteWindow(floating));
                QTRY_COMPARE(workspace.window(floating), retired.data());
                QCOMPARE(manager.model().window(floating)->kind, WindowKind::Workbench);
                QVERIFY(manager.demoteWindow(floating, root));
                QTRY_COMPARE(workspace.window(floating), retired.data());
                QVERIFY(manager.execute("window.redock", {}, floating));
                QTRY_COMPARE(content->window(), workspace.window(root));
                QTRY_VERIFY(!retired);
                QCOMPARE(workspace.content(pane), content.data());
                QCOMPARE(content->property("selectedText").toString(), QStringLiteral("live, "));
                QCOMPARE(creations, initialCreations);
            }
        } else if (route == -2) {
            const auto extracted = manager.extractPane(moving, pane);
            QVERIFY(!extracted.isNull());
            const auto destination = manager.model().group(manager.model().groupForTab(extracted))->windowId;
            QTRY_VERIFY(workspace.window(destination));
            QTRY_COMPARE(content->window(), workspace.window(destination));
            QVERIFY(manager.closeTab(moving));
            QTRY_VERIFY(!workspace.content(originalPane));
            QVERIFY(content);
            QCOMPARE(workspace.content(pane), content.data());
            QCOMPARE(content->property("text").toString(), QStringLiteral("A live, editable document"));
            QCOMPARE(content->property("selectedText").toString(), QStringLiteral("live, "));
            QCOMPARE(destroyed.count(), 0);
            QVERIFY(manager.requestCloseWindow(destination));
        } else {
            QVERIFY(manager.moveTabToEdge(moving, Edge(route)));
            const auto group = manager.model().groupForTab(moving);
            QVERIFY(manager.activateTab(moving));
            QTRY_VERIFY(content->isVisible());
            QVERIFY(manager.pinGroup(group, true));
            QTRY_COMPARE(content->window(), workspace.window(root));
            QCOMPARE(manager.model().group(group)->location, GroupLocation::Pinned);
            QVERIFY(manager.pinGroup(group, false));
            QVERIFY(manager.moveGroupToCenter(group));
            QTRY_VERIFY(content->isVisible());
            QCOMPARE(manager.model().group(group)->location, GroupLocation::Central);
        }
        if (route != -2) {
            QCOMPARE(workspace.content(pane), content.data());
            QCOMPARE(content->property("text").toString(), QStringLiteral("A live, editable document"));
            QCOMPARE(content->property("selectedText").toString(), QStringLiteral("live, "));
            QCOMPARE(destroyed.count(), 0);
            QVERIFY(manager.closeTab(moving));
        }
        QTRY_VERIFY(!content);
        QCOMPARE(destroyed.count(), 1);
        QCOMPARE(workspace.content(stayingPane), stationary.data());
        QCOMPARE(stationary->property("text").toString(), QStringLiteral("A live, editable document"));
        QCOMPARE(creations, initialCreations);
        QVERIFY(manager.model().validate());
    }

    void restoringUnchangedPanesKeepsLiveContent()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto root = manager.createWindow();
        const auto tab = manager.addTab(root, {"A", "test", {}});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        QPointer<QQuickItem> live = workspace.content(pane);
        const auto saved = manager.saveLayout();
        manager.setCloseGuard([](const QVector<TabId>&) { return false; });
        QVERIFY(manager.restoreLayout(saved));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(live);
        QCOMPARE(workspace.content(pane), live.data());

        QVERIFY(manager.setPaneState(pane, {{"changed", true}}));
        const auto before = manager.saveLayout();
        QVERIFY(!manager.restoreLayout(saved));
        QCOMPARE(manager.saveLayout(), before);
        QCOMPARE(workspace.content(pane), live.data());

        const auto split = manager.splitPane(tab, pane, Placement::Right);
        QVERIFY(!split.isNull());
        QTRY_VERIFY(workspace.content(split));
        QPointer<QQuickItem> other = workspace.content(split);
        const auto both = manager.saveLayout();
        QVERIFY(manager.setPaneState(pane, {{"changed", false}}));
        QVector<PaneId> requested;
        manager.setCloseGuard([&](const QVector<TabId>&) {
            requested = manager.pendingClose().panes;
            return true;
        });
        QVERIFY(manager.restoreLayout(both));
        QCOMPARE(requested, QVector<PaneId>{pane});
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!live);
        QVERIFY(other);
        QCOMPARE(workspace.content(split), other.data());
    }

    void restoringReplacesContentAndBarsAsAWhole_data()
    {
        QTest::addColumn<QString>("restore");
        QTest::newRow("same-ids") << QStringLiteral("same-ids");
        QTest::newRow("factory-fails") << QStringLiteral("factory-fails");
        QTest::newRow("from-close-approval") << QStringLiteral("from-close-approval");
    }

    void restoringReplacesContentAndBarsAsAWhole()
    {
        QFETCH(QString, restore);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; TextEdit {}", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        QVector<PaneId> made;
        bool failSecond = false;
        QPointer<QQuickItem> preparedOnly;
        workspace.setContentFactory([&](const TabOptions&, PaneId pane) -> QQuickItem* {
            made.append(pane);
            if (failSecond && made.size() == 2) return nullptr;
            auto* item = qobject_cast<QQuickItem*>(component.create());
            // Content that keeps its own state asks the manager for it.
            item->setProperty("text", manager.paneOptions(pane).state.value(QStringLiteral("text")));
            if (failSecond) preparedOnly = item;
            return item;
        });
        const auto root = manager.createWindow();
        const auto tabA = manager.addTab(root, {QStringLiteral("A"), QStringLiteral("test.editor"), {{QStringLiteral("text"), QStringLiteral("State A")}}});
        const auto tabB = manager.addTab(root, {QStringLiteral("B"), QStringLiteral("test.editor"), {{QStringLiteral("text"), QStringLiteral("State B")}}});
        const auto floating = manager.detachTab(tabB);
        const auto paneA = manager.model().tab(tabA)->activePane, paneB = manager.model().tab(tabB)->activePane;
        QTRY_VERIFY(workspace.content(paneA) && workspace.content(paneB));
        QPointer<QQuickItem> oldA = workspace.content(paneA), oldB = workspace.content(paneB);
        auto* bar = new QQuickItem;
        bar->setImplicitHeight(20);
        QPointer<QQuickItem> oldBar = bar;
        QVERIFY(workspace.setTabBar(tabA, bar, true));
        const auto snapshot = manager.saveLayout();
        if (restore != QStringLiteral("from-close-approval")) {
            QVERIFY(manager.setPaneState(paneA, {{"text", "Changed A"}}));
            QVERIFY(manager.setPaneState(paneB, {{"text", "Changed B"}}));
        }
        const auto before = manager.model().toJson();
        const std::weak_ptr<const LayoutNode> oldTree = manager.model().tab(tabA)->panes;
        made.clear();

        if (restore == QStringLiteral("factory-fails")) {
            failSecond = true;
            QVERIFY(!manager.restoreLayout(snapshot).ok);
            QCOMPARE(made.size(), 2);
            QVERIFY(!preparedOnly);
            QCOMPARE(manager.model().toJson(), before);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
            QCOMPARE(workspace.content(paneA), oldA.data());
            QCOMPARE(workspace.content(paneB), oldB.data());
            QVERIFY(oldBar);
            return;
        }
        if (restore == QStringLiteral("from-close-approval")) {
            // Installing a layout during approval invalidates the outstanding close.
            manager.setCloseGuard([&](const QVector<TabId>&) { return manager.restoreLayout(manager.saveLayout()).ok; });
            QVERIFY(!manager.requestCloseAllWindows());
            QVERIFY(manager.model().tab(tabA)); QVERIFY(manager.model().window(root));
            QVERIFY(manager.model().validate().ok);
            QCOMPARE(workspace.content(paneA), oldA.data());
            QCOMPARE(workspace.content(paneB), oldB.data());
            return;
        }
        const auto result = manager.restoreLayout(snapshot);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(manager.model().toJson(), before);
        QCOMPARE(QSet<PaneId>(made.cbegin(), made.cend()), (QSet<PaneId>{paneA, paneB}));
        QTRY_VERIFY(workspace.content(paneA) && workspace.content(paneB));
        QVERIFY(workspace.content(paneA) != oldA.data());
        QVERIFY(workspace.content(paneB) != oldB.data());
        QCOMPARE(workspace.content(paneA)->property("text").toString(), QStringLiteral("State A"));
        QCOMPARE(workspace.content(paneB)->property("text").toString(), QStringLiteral("State B"));
        QTRY_COMPARE(workspace.content(paneB)->window(), workspace.window(floating));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!oldA); QVERIFY(!oldB); QVERIFY(!oldBar);
        QVERIFY(oldTree.expired()); // Nothing cached keeps the replaced layout.
    }

    void editorStateSurvivesCommandsAndRejectedRestore()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; TextEdit { text: 'Keyboard content' }", QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) {
            ++creations;
            return qobject_cast<QQuickItem*>(component.create());
        });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Editor")});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        QPointer<QQuickItem> editor = workspace.content(pane);
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        editor->forceActiveFocus();
        QTRY_VERIFY(editor->hasActiveFocus());
        int calls = 0;
        TabId commandTab;
        QVERIFY(manager.commands().add({QStringLiteral("test.keyboard"), QStringLiteral("Keyboard action"),
            QStringLiteral("Host"), QKeySequence(QStringLiteral("Ctrl+Alt+F9")), {},
            [&](const CommandContext& context) { ++calls; commandTab = context.tab; return true; }}));
        QTest::keyClick(view, Qt::Key_F9, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(calls, 1);
        QCOMPARE(commandTab, tab);
        QCOMPARE(editor->property("text").toString(), QStringLiteral("Keyboard content"));
        const auto before = manager.model().toJson();
        auto malformed = manager.saveLayout();
        malformed.insert("model", QJsonObject{{"schemaVersion", 99}});
        QVERIFY(!manager.restoreLayout(malformed));
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(manager.model().toJson(), before);
        QCOMPARE(workspace.content(pane), editor.data());
        QCOMPARE(creations, 1);
        QCOMPARE(editor->property("text").toString(), QStringLiteral("Keyboard content"));
    }

    void hierarchyConversionKeepsTheExistingBars_data()
    {
        QTest::addColumn<bool>("wholeGroup");
        QTest::addColumn<bool>("paneBars");
        QTest::newRow("tab-stacked") << false << true;
        QTest::newRow("group-outer") << true << false;
    }

    void hierarchyConversionKeepsTheExistingBars()
    {
        QFETCH(bool, wholeGroup);
        QFETCH(bool, paneBars);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto target = manager.addTab(window, {QStringLiteral("Target")});
        const auto targetPane = manager.model().tab(target)->activePane;
        TabOptions options{QStringLiteral("Source")};
        options.topBarSharing = options.bottomBarSharing = PaneBarSharing::PerPane;
        const auto source = manager.addTab(window, options);
        QVERIFY(manager.moveTab(source, manager.model().groupForTab(target), Placement::Left));
        const auto sourceGroup = manager.model().groupForTab(source);
        const auto sourcePane = manager.model().tab(source)->activePane;
        QPointer<QQuickItem> extraBar;
        if (wholeGroup) {
            const auto extra = manager.addTab(window, {QStringLiteral("Extra")}, sourceGroup);
            extraBar = new InputBar;
            QVERIFY(workspace.setTabBar(extra, extraBar, true));
        }
        QPointer<InputBar> top = new InputBar, bottom = new InputBar;
        QPointer<InputBar> innerTop, innerBottom;
        QVERIFY(workspace.setTabBar(source, top, true));
        QVERIFY(workspace.setTabBar(source, bottom, false));
        if (paneBars) {
            innerTop = new InputBar; innerBottom = new InputBar;
            QVERIFY(workspace.setPaneBar(sourcePane, innerTop, true));
            QVERIFY(workspace.setPaneBar(sourcePane, innerBottom, false));
        }
        QVERIFY(manager.activateTab(source));
        QTRY_VERIFY(top->window());
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        top->forceActiveFocus();
        QTRY_VERIFY(top->hasActiveFocus());
        if (wholeGroup) QVERIFY(manager.moveGroupIntoTab(sourceGroup, target, targetPane, Placement::Left));
        else QVERIFY(manager.moveTabIntoTab(source, target, targetPane, Placement::Left));
        QVERIFY(!manager.model().tab(source));
        QTRY_VERIFY(top->isVisible() && bottom->isVisible());
        QTRY_VERIFY(top->hasActiveFocus());
        QCOMPARE(manager.context().pane, sourcePane);
        if (wholeGroup) QTRY_VERIFY(extraBar->isVisible());
        QList<QPointer<InputBar>> bars{top, bottom};
        if (paneBars) { bars.append(innerTop); bars.append(innerBottom); }
        for (const auto& bar : bars) {
            QTRY_VERIFY(bar->isVisible());
            const int presses = bar->presses;
            QTest::mouseClick(view, Qt::LeftButton, {}, area(bar).center().toPoint());
            QCOMPARE(bar->presses, presses + 1);
            QTRY_COMPARE(manager.context().pane, sourcePane);
            QVERIFY(!area(bar).intersects(area(workspace.content(sourcePane))));
        }
        QVERIFY(manager.closeTab(target));
        QTRY_VERIFY(!top && !bottom && !innerTop && !innerBottom && !extraBar);
    }

    // Converting a group into one tab's panes and back keeps every page and
    // bar, and closes nothing, so no close check is asked.
    void conversionBothWaysKeepsContentAndBars()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto firstPane = manager.model().tab(first)->activePane;
        const auto second = manager.addTab(window, {QStringLiteral("Second")});
        const auto secondPane = manager.model().tab(second)->activePane;
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        const QPointer<QQuickItem> firstContent = workspace.content(firstPane), secondContent = workspace.content(secondPane);
        QVERIFY(firstContent && secondContent);
        const QPointer<QQuickItem> outerTop = new InputBar, paneTop = new InputBar, outerBottom = new InputBar;
        QVERIFY(workspace.setTabBar(first, outerTop, true));
        QVERIFY(workspace.setPaneBar(firstPane, paneTop, true));
        QVERIFY(workspace.setTabBar(first, outerBottom, false));
        int closeChecks = 0;
        manager.setCloseGuard([&](const QVector<TabId>&) { ++closeChecks; return false; });

        QCOMPARE(manager.convertGroupToTab(manager.model().groupForTab(second)), second);
        QCOMPARE(manager.model().tabForPane(firstPane), second);
        QCOMPARE(manager.model().tabForPane(secondPane), second);
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(workspace.content(firstPane), firstContent.data());
        QCOMPARE(workspace.content(secondPane), secondContent.data());
        QVERIFY(outerTop && paneTop && outerBottom);
        QTRY_VERIFY(outerTop->isVisible() && paneTop->isVisible() && outerBottom->isVisible());
        QCOMPARE(closeChecks, 0);

        const auto converted = manager.convertTabToGroup(second);
        QVERIFY(!converted.isNull());
        QCOMPARE(manager.model().group(converted)->tabs.size(), 2);
        QCoreApplication::sendPostedEvents(&workspace, QEvent::MetaCall);
        QCOMPARE(workspace.content(firstPane), firstContent.data());
        QCOMPARE(workspace.content(secondPane), secondContent.data());
        QVERIFY(outerTop && paneTop && outerBottom);
        QCOMPARE(closeChecks, 0);
    }

    void inactiveBarsFollowTheirOwnerAndReleaseReplacements_data()
    {
        QTest::addColumn<int>("route");
        QTest::newRow("activate") << 0;
        QTest::newRow("convert-group-to-tab") << 1;
        QTest::newRow("detach-redock") << 2;
    }

    void inactiveBarsFollowTheirOwnerAndReleaseReplacements()
    {
        QFETCH(int, route);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto pending = manager.addTab(window, {QStringLiteral("Pending")});
        const auto pane = manager.model().tab(pending)->activePane;
        const auto active = manager.addTab(window, {QStringLiteral("Active")});
        QTRY_VERIFY(workspace.content(pane));
        QVERIFY(manager.context(window).tab == active);
        QPointer<QQuickItem> original = new InputBar, top = new InputBar, bottom = new InputBar;
        QVERIFY(workspace.setTabBar(pending, original, true));
        QVERIFY(!original->isVisible());
        QVERIFY(workspace.setTabBar(pending, top, true));
        QVERIFY(original && !original->isVisible());
        QVERIFY(workspace.setTabBar(pending, bottom, false));
        QTRY_VERIFY(!original);
        QVERIFY(!top->isVisible() && !bottom->isVisible());
        TabId closing = pending;
        if (route == 1) {
            closing = manager.convertGroupToTab(manager.model().groupForTab(pending));
            QVERIFY(!closing.isNull());
        } else if (route == 2) {
            const auto floating = manager.detachTab(pending);
            QVERIFY(!floating.isNull());
            QTRY_VERIFY(workspace.window(floating));
            QTRY_COMPARE(top->window(), workspace.window(floating));
            QTRY_COMPARE(bottom->window(), workspace.window(floating));
            QVERIFY(manager.execute("window.redock", {}, floating));
            QVERIFY(manager.activateTab(pending));
        } else QVERIFY(manager.activateTab(pending));
        QTRY_VERIFY(top->isVisible() && bottom->isVisible());
        QTRY_COMPARE(top->window(), workspace.window(window));
        QTRY_COMPARE(bottom->window(), workspace.window(window));
        QVERIFY(route == 1 ? workspace.setPaneBar(pane, nullptr, true) : workspace.setTabBar(pending, nullptr, true));
        QVERIFY(top && !top->isVisible());
        QTRY_VERIFY(!top);
        QVERIFY(bottom);
        const auto removed = manager.addTab(window, {QStringLiteral("Removed before activation")});
        QVERIFY(manager.activateTab(closing));
        QPointer<QQuickItem> abandoned = new InputBar;
        QVERIFY(workspace.setTabBar(removed, abandoned, true));
        QVERIFY(!abandoned->isVisible());
        QVERIFY(manager.closeTab(removed));
        QTRY_VERIFY(!abandoned);
        QVERIFY(manager.closeTab(closing));
        QTRY_VERIFY(!bottom);
    }

    // An extracted pane takes its content, its own bars and its tab's bar
    // policies to its new window, from a floating one too; the tab it left
    // keeps its bar. Moved back, the new tab takes its bars along, and
    // closing it releases the bars that moved.
    void anExtractedPaneTakesItsOwnBars()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto root = manager.createWindow();
        TabOptions options{QStringLiteral("Source")};
        options.topBarSharing = PaneBarSharing::PerPane;
        const auto tab = manager.addTab(root, options);
        const auto first = manager.model().tab(tab)->activePane;
        const auto second = manager.splitPane(tab, first, Placement::Right);
        QTRY_VERIFY(workspace.content(second));
        const QPointer<QQuickItem> content = workspace.content(second);
        const QPointer<InputBar> top = new InputBar, bottom = new InputBar, fallback = new InputBar;
        QVERIFY(workspace.setTabBar(tab, fallback, true));
        QVERIFY(workspace.setPaneBar(second, top, true));
        QVERIFY(workspace.setPaneBar(second, bottom, false));
        // The tab and its bars float first.
        const auto window = manager.detachTab(tab);
        QVERIFY(!window.isNull());
        QTRY_VERIFY(workspace.window(window));
        QTRY_COMPARE(top->window(), workspace.window(window));
        QCOMPARE(manager.tabOptions(tab).topBarSharing, PaneBarSharing::PerPane);
        const auto extracted = manager.extractPane(tab, second);
        QVERIFY(!extracted.isNull() && extracted != tab);
        QCOMPARE(manager.tabOptions(extracted).topBarSharing, PaneBarSharing::PerPane);
        QCOMPARE(manager.tabOptions(extracted).bottomBarSharing, PaneBarSharing::Shared);
        const auto target = manager.model().group(manager.model().groupForTab(extracted))->windowId;
        QVERIFY(target != window);
        QTRY_VERIFY(workspace.window(target));
        QTRY_COMPARE(workspace.content(second), content.data());
        QTRY_VERIFY(top && bottom && top->isVisible() && bottom->isVisible());
        QCOMPARE(top->window(), workspace.window(target));
        QCOMPARE(bottom->window(), workspace.window(target));
        QTRY_VERIFY(fallback->isVisible());
        QCOMPARE(fallback->window(), workspace.window(window));
        // Moved back beside its source, the tab takes its bars along.
        QVERIFY(manager.moveTab(extracted, manager.model().groupForTab(tab)));
        QVERIFY(manager.activateTab(extracted));
        QTRY_COMPARE(top->window(), workspace.window(window));
        QCOMPARE(manager.tabOptions(extracted).topBarSharing, PaneBarSharing::PerPane);
        QCOMPARE(workspace.content(second), content.data());
        QVERIFY(manager.closeTab(extracted));
        QTRY_VERIFY(!top && !bottom);
        QVERIFY(fallback);
    }

    void barsFollowTheirSharingPolicy_data()
    {
        QTest::addColumn<bool>("perPane");
        QTest::addColumn<bool>("bottomPerPane");
        QTest::newRow("top-per-pane") << true << false;
        QTest::newRow("bottom-per-pane") << false << true;
    }

    // The top and bottom policies apply on their own: a shared bar shows the
    // focused pane's bar once, per-pane bars show in every pane. Focusing
    // another pane changes the bars, not the panes' places.
    void barsFollowTheirSharingPolicy()
    {
        QFETCH(bool, perPane); QFETCH(bool, bottomPerPane);
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        TabOptions options{QStringLiteral("Bars")};
        options.topBarSharing = perPane ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
        options.bottomBarSharing = bottomPerPane ? PaneBarSharing::PerPane : PaneBarSharing::Shared;
        const auto tab = manager.addTab(window, options);
        const auto left = manager.model().tab(tab)->activePane;
        const auto right = manager.splitPane(tab, left, Placement::Right);
        QTRY_VERIFY(workspace.content(right));
        auto* view = workspace.window(window);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QVERIFY(dock);
        const auto minimum = dock->minimumSize();
        auto* tabTop = new InputBar; auto* tabBottom = new InputBar;
        auto* leftTop = new InputBar; auto* leftBottom = new InputBar;
        auto* rightTop = new InputBar; auto* rightBottom = new InputBar;
        QVERIFY(workspace.setTabBar(tab, tabTop, true));
        QVERIFY(workspace.setTabBar(tab, tabBottom, false));
        QVERIFY(workspace.setPaneBar(left, leftTop, true));
        QVERIFY(workspace.setPaneBar(left, leftBottom, false));
        QVERIFY(workspace.setPaneBar(right, rightTop, true));
        QVERIFY(workspace.setPaneBar(right, rightBottom, false));
        QTRY_VERIFY(rightTop->isVisible() && rightBottom->isVisible());
        QTRY_VERIFY(dock->minimumSize().height() > minimum.height());
        QCOMPARE(leftTop->isVisible(), perPane);
        QCOMPARE(leftBottom->isVisible(), bottomPerPane);
        QCOMPARE(tabTop->isVisible(), perPane);
        QCOMPARE(tabBottom->isVisible(), bottomPerPane);
        for (const auto pane : {left, right}) {
            // A shared bar is the focused pane's, which clicking a bar changes.
            const auto shown = bottomPerPane ? pane : manager.model().tab(tab)->activePane;
            auto* top = perPane && pane == left ? leftTop : rightTop;
            auto* bottom = shown == left ? leftBottom : rightBottom;
            QTRY_VERIFY(top->isVisible() && bottom->isVisible());
            QVERIFY(!area(top).intersects(area(workspace.content(pane))));
            QVERIFY(!area(bottom).intersects(area(workspace.content(pane))));
            const QPoint point(qRound(area(workspace.content(pane)).center().x()), qRound(area(top).center().y()));
            const int presses = top->presses;
            QTest::mouseClick(view, Qt::LeftButton, {}, point);
            QCOMPARE(top->presses, presses + 1);
            QTRY_VERIFY(top->hasActiveFocus());
        }
        const int beforeGrowth = dock->minimumSize().height();
        rightBottom->setImplicitHeight(rightBottom->implicitHeight() + 40);
        QTRY_VERIFY(dock->minimumSize().height() > beforeGrowth);
        rightBottom->setImplicitHeight(leftBottom->implicitHeight());
        QTRY_VERIFY(dock->minimumSize().height() == beforeGrowth);
        QVERIFY(manager.focusPane(tab, right));
        QTRY_VERIFY(rightTop->isVisible() && rightBottom->isVisible());
        QTRY_COMPARE(area(workspace.content(right)).bottom(), area(rightBottom).top());
        const auto places = std::pair(area(workspace.content(left)), area(workspace.content(right)));
        QVERIFY(manager.focusPane(tab, left));
        QTRY_VERIFY(leftTop->isVisible() && leftBottom->isVisible());
        QTRY_COMPARE(rightTop->isVisible(), perPane);
        QTRY_COMPARE(rightBottom->isVisible(), bottomPerPane);
        QCOMPARE(std::pair(area(workspace.content(left)), area(workspace.content(right))), places);
        if (!perPane) {
            QVERIFY(workspace.setPaneBar(left, nullptr, true));
            QTRY_VERIFY(tabTop->isVisible()); // Fall back to the tab's own bar.
        } else {
            QVERIFY(manager.focusPane(tab, left));
            QVERIFY(manager.setViewMode(window, ViewMode::PaneFullscreen));
            QTRY_VERIFY(leftTop->isVisible() && !rightTop->isVisible());
            QVERIFY(!workspace.content(right)->isVisible());
            QVERIFY(manager.setViewMode(window, ViewMode::Normal));
            QTRY_VERIFY(rightTop->isVisible());
            QVERIFY(manager.setZenMode(window, true));
            QTRY_VERIFY(!tabTop->isVisible() && !tabBottom->isVisible() && !leftTop->isVisible()
                && !leftBottom->isVisible() && !rightTop->isVisible() && !rightBottom->isVisible());
            QVERIFY(manager.setZenMode(window, false));
            QTRY_VERIFY(tabTop->isVisible() && leftTop->isVisible() && rightTop->isVisible());
        }
    }

    // Scripts set text bars through the manager; the Quick page shows them
    // above or below the content, replaces and removes them.
    void textBarsShowAroundTheContent()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, TabOptions{QStringLiteral("Text bars")});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(workspace.content(pane));
        auto* view = workspace.window(window);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        const auto bar = [&](const QString& text) -> QQuickItem* {
            for (QList<QQuickItem*> items{view->contentItem()}; !items.isEmpty();) {
                auto* item = items.takeFirst();
                if (item->property("text").toString() == text && item->isVisible() && item->height() > 0) return item;
                items += item->childItems();
            }
            return nullptr;
        };
        QVERIFY(manager.setTabTextBar(tab, true, TextBar{QStringLiteral("Tab & status"), QStringLiteral("Tip")}));
        QVERIFY(manager.setPaneTextBar(pane, false, TextBar{QStringLiteral("Pane status"), {}}));
        QTRY_VERIFY(bar(QStringLiteral("Tab & status")) && bar(QStringLiteral("Pane status")));
        const auto content = area(workspace.content(pane));
        QVERIFY(area(bar(QStringLiteral("Tab & status"))).bottom() <= content.top());
        QVERIFY(area(bar(QStringLiteral("Pane status"))).top() >= content.bottom());
        QVERIFY(manager.setTabTextBar(tab, true, TextBar{QStringLiteral("Replaced"), {}}));
        QTRY_VERIFY(bar(QStringLiteral("Replaced")) && !bar(QStringLiteral("Tab & status")));
        QVERIFY(manager.setPaneTextBar(pane, false, std::nullopt));
        QTRY_VERIFY(!bar(QStringLiteral("Pane status")));
        QVERIFY(!manager.setTabTextBar(TabId::createUuid(), true, TextBar{QStringLiteral("Lost"), {}}));
    }

    void barOwnershipFollowsTabsAndPanesRatherThanPages()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow();
        manager.addTab(first, {QStringLiteral("Staying")});
        TabOptions options{QStringLiteral("Moving")};
        options.topBarSharing = PaneBarSharing::PerPane;
        const auto moving = manager.addTab(first, options);
        const auto left = manager.model().tab(moving)->activePane;
        const auto right = manager.splitPane(moving, left, Placement::Right);
        const auto second = manager.createWindow();
        const auto other = manager.addTab(second, {QStringLiteral("Other")});
        QTRY_VERIFY(workspace.content(right));
        QPointer<QQuickItem> tabBar = new InputBar, leftBar = new InputBar, rightBar = new InputBar, rightBottom = new InputBar;
        QVERIFY(workspace.setTabBar(moving, tabBar, true));
        QVERIFY(workspace.setPaneBar(left, leftBar, true));
        QVERIFY(workspace.setPaneBar(right, rightBar, true));
        // A bar has one owner and one side.
        QVERIFY(!workspace.setPaneBar(left, tabBar, false));
        QVERIFY(!workspace.setTabBar(moving, tabBar, false));
        QVERIFY(!workspace.setTabBar(other, tabBar, true));
        QVERIFY(!workspace.setPaneBar(manager.model().tab(other)->activePane, tabBar, true));
        QVERIFY(!workspace.setTabBar(other, workspace.content(right), true));
        auto rejected = std::make_unique<InputBar>();
        QVERIFY(!workspace.setTabBar(QUuid::createUuid(), rejected.get(), true));
        QVERIFY(!rejected->parent());
        auto* retiring = new InputBar;
        QPointer<QQuickItem> successor = new InputBar;
        connect(retiring, &QObject::destroyed, &workspace, [&] { QVERIFY(workspace.setTabBar(moving, successor, false)); });
        QVERIFY(workspace.setTabBar(moving, retiring, false));
        delete retiring;
        QTRY_VERIFY(successor->isVisible());
        const auto owner = tabBar->parent();
        QVERIFY(owner);
        QVERIFY(manager.moveTabToWindow(moving, second));
        QVERIFY(manager.activateTab(moving));
        QTRY_COMPARE(tabBar->window(), workspace.window(second));
        QTRY_COMPARE(rightBar->window(), workspace.window(second));
        QCOMPARE(tabBar->parent(), owner);
        QVERIFY(manager.movePane(moving, right, other, manager.model().tab(other)->activePane, Placement::Right));
        QVERIFY(manager.activateTab(other));
        QTRY_VERIFY(rightBar->isVisible());
        QVERIFY(workspace.setPaneBar(right, rightBottom, false));
        QVERIFY(manager.closePane(other, right));
        QTRY_VERIFY(!rightBar && !rightBottom);
        QVERIFY(tabBar && leftBar);
        QVERIFY(manager.closeTab(moving));
        QTRY_VERIFY(!tabBar && !leftBar && !successor);
    }

    // The tabs at the side lie over the page: what is there keeps clear of them,
    // its background does not.
    void backgroundOfAPageGoesOnBelowTheTabsBesideIt()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; Item { property rect backgroundArea }", QUrl());
        WindowManager manager;
        auto look = manager.tabAppearance();
        look.centralPlacement = TabBarPlacement::Left;
        QVERIFY(manager.setTabAppearance(look));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([&](const TabOptions&, PaneId) { return qobject_cast<QQuickItem*>(component.create()); });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {QStringLiteral("Tab")});
        const auto left = manager.model().tab(tab)->activePane;
        const auto right = manager.splitPane(tab, left, Placement::Right);
        QTRY_VERIFY(workspace.content(left) && workspace.content(right));
        const auto background = [&](PaneId pane) {
            const auto* item = workspace.content(pane);
            return item->mapRectToScene(item->property("backgroundArea").toRectF());
        };
        auto* bar = workspace.window(window)->contentItem()->findChild<QQuickItem*>(QStringLiteral("TabSheet"));
        QVERIFY(bar);
        QTRY_VERIFY(area(bar).width() > 0 && area(workspace.content(left)).left() >= area(bar).right());
        QTRY_VERIFY(background(left).contains(area(bar)));
        QCOMPARE(background(left).right(), area(workspace.content(left)).right());
        QCOMPARE(background(right).left(), area(workspace.content(right)).left());
    }

    void focusTracksThePaneAndPreservesItsEditorAcrossWindows()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        QHash<PaneId, QPointer<QQuickItem>> editors;
        workspace.setContentFactory([&](const TabOptions&, PaneId pane) {
            auto* content = new QQuickItem;
            content->setFlag(QQuickItem::ItemIsFocusScope);
            // The child that has focus first, as a form's first field does.
            auto* initial = new QQuickItem(content);
            initial->setFocusPolicy(Qt::StrongFocus);
            initial->setFocus(true);
            auto* editor = new QQuickItem(content);
            editor->setFocusPolicy(Qt::StrongFocus);
            editors.insert(pane, editor);
            return content;
        });
        const auto first = manager.createWindow();
        const auto tab = manager.addTab(first, {QStringLiteral("Editor")});
        const auto left = manager.model().tab(tab)->activePane;
        const auto right = manager.splitPane(tab, left, Placement::Right);
        const auto second = manager.createWindow();
        manager.addTab(second, {QStringLiteral("Other")});
        QTRY_VERIFY(workspace.content(right));
        auto* window = workspace.window(first);
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        editors[left]->forceActiveFocus();
        QTRY_COMPARE(manager.context().pane, left);
        editors[right]->forceActiveFocus();
        QTRY_COMPARE(manager.context().pane, right);
        // Returning to a pane goes back to the child last used there, not
        // the one the content focuses first.
        QVERIFY(manager.focusPane(tab, left));
        QTRY_VERIFY(editors[left]->hasActiveFocus());
        const QPointer<QQuickItem> editor = editors[left];
        QVERIFY(manager.moveTabToWindow(tab, second));
        QTRY_COMPARE(workspace.content(left)->window(), workspace.window(second));
        QTRY_VERIFY(editor->hasFocus());
        QCOMPARE(editors.value(left), editor);
        QCOMPARE(manager.context().pane, left);
        workspace.window(second)->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(workspace.window(second)));
        QTRY_VERIFY(editor->hasActiveFocus());

        bool ran = false;
        manager.commands().add({QStringLiteral("test.contentChord"), QStringLiteral("Content chord"), QStringLiteral("test"),
            QKeySequence(QStringLiteral("Ctrl+K, Ctrl+T")), {}, [&](const CommandContext&) { ran = true; return true; }});
        QTest::keyClick(workspace.window(second), Qt::Key_K, Qt::ControlModifier);
        QVERIFY(manager.renameTab(tab, QStringLiteral("Renamed")));
        QTRY_VERIFY(workspace.window(second)->title().contains(QStringLiteral("Renamed")));
        QTest::keyClick(workspace.window(second), Qt::Key_T, Qt::ControlModifier);
        QVERIFY(ran); // Layout-only synchronization must not cancel a chord.
    }

    void visibilityReportsActualContentAndResendsALateSnapshot()
    {
        WindowManager manager;
        QHash<PaneId, bool> visibility;
        const auto observe = [&](const QVector<ContentVisibilityChange>& changes) {
            for (const auto& change : changes) visibility.insert(change.pane, change.visible);
        };
        manager.setContentVisibilityHandler(observe);
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {QStringLiteral("First")});
        const auto second = manager.addTab(window, {QStringLiteral("Second")});
        const auto firstPane = manager.model().tab(first)->activePane;
        const auto secondPane = manager.model().tab(second)->activePane;
        QTRY_VERIFY(workspace.content(secondPane));
        QVERIFY(QTest::qWaitForWindowExposed(workspace.window(window)));
        QTRY_COMPARE(visibility.size(), 2);
        QVERIFY(!visibility.value(firstPane));
        QVERIFY(visibility.value(secondPane));
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(visibility.value(firstPane) && !visibility.value(secondPane));
        workspace.window(window)->hide();
        QTRY_VERIFY(!visibility.value(firstPane));
        workspace.window(window)->show();
        QTRY_VERIFY(visibility.value(firstPane));
        // Changes within one turn arrive together, as their outcome.
        int batches = 0;
        manager.setContentVisibilityHandler([&](const QVector<ContentVisibilityChange>& changes) { ++batches; observe(changes); });
        QTRY_COMPARE(batches, 1);
        QVERIFY(manager.activateTab(second)); QVERIFY(manager.activateTab(first)); QVERIFY(manager.activateTab(second));
        QTRY_COMPARE(batches, 2);
        QVERIFY(!visibility.value(firstPane) && visibility.value(secondPane));
        QVERIFY(manager.activateTab(first));
        QTRY_VERIFY(visibility.value(firstPane));
        // Replacing the observer must receive all panes even without a delta.
        visibility.clear();
        manager.setContentVisibilityHandler(observe);
        QTRY_COMPARE(visibility.size(), 2);
        QVERIFY(visibility.value(firstPane));
        QVERIFY(!visibility.value(secondPane));
        QVERIFY(manager.closeTab(first));
        QTRY_VERIFY(!visibility.value(firstPane));
        QTRY_VERIFY(visibility.value(secondPane));
        manager.setContentVisibilityHandler({});
    }

    void aVisibilityObserverCanReleaseTheWorkspaceDuringAWindowMove()
    {
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow();
        const auto moving = manager.addTab(first, {QStringLiteral("Moving")});
        const auto pane = manager.model().tab(moving)->activePane;
        const auto second = manager.createWindow();
        manager.addTab(second, {QStringLiteral("Other")});
        QVERIFY(manager.activateTab(moving));
        QTRY_VERIFY(workspace->content(pane));
        QPointer<QQuickItem> content = workspace->content(pane);
        QVERIFY(QTest::qWaitForWindowExposed(workspace->window(first)));
        bool visible = false, closing = false, reportedBeforeMoving = false;
        manager.setContentVisibilityHandler([&](const QVector<ContentVisibilityChange>& changes) {
            for (const auto& change : changes) if (change.pane == pane) {
                visible = change.visible;
                if (closing && !visible) {
                    reportedBeforeMoving = content && content->window() == workspace->window(first);
                    workspace.reset();
                    return;
                }
            }
        });
        QTRY_VERIFY(visible);
        closing = true;
        QVERIFY(manager.moveTabToWindow(moving, second));
        QVERIFY(manager.activateTab(moving)); // Mount it, rather than leave it as a lazy background page.
        QTRY_VERIFY(!workspace);
        QVERIFY(reportedBeforeMoving);
        QVERIFY(!content);
        manager.setContentVisibilityHandler({});
    }
    void barReparentCallbacksMayChangeTheLayout_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::addColumn<QString>("mutation");
        QTest::addColumn<bool>("onPaneBar");
        const auto add = [](const char* operation, const char* mutation, bool onPaneBar) {
            QTest::addRow("%s-%s", operation, mutation) << QString::fromLatin1(operation) << QString::fromLatin1(mutation) << onPaneBar;
        };
        add("move-tab", "close-destination", false);
        add("move-group", "close-carried-pane", true);
        add("convert-group", "close-other-source", false);
        add("move-tab", "restore-layout", true);
        // Not from the pane bar: Qt reads the item and its new parent after
        // parentChanged, so replacing the bar that reports it is outside Qt's
        // contract (QQuickItem::setParentItem), as deleting it is.
        add("move-group", "replace-pane-bar", false);
        add("convert-group", "delete-other-bar", true);
    }
    // A host bar that moves with a converted tab or group tells its owner
    // through parentChanged, inside the conversion. The owner may close tabs
    // and panes, replace or delete the other bar, or restore an older layout
    // there; the conversion still completes, the layout stays valid and each
    // bar ends shown or released.
    void barReparentCallbacksMayChangeTheLayout()
    {
        QFETCH(QString, operation);
        QFETCH(QString, mutation);
        QFETCH(bool, onPaneBar);
        WindowManager manager;
        auto workspace = std::make_unique<QuickWorkspace>(manager);
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        TabOptions options{QStringLiteral("Source")};
        options.topBarSharing = options.bottomBarSharing = PaneBarSharing::PerPane;
        const auto source = manager.addTab(window, options);
        const auto sourcePane = manager.model().tab(source)->activePane;
        const auto sourceGroup = manager.model().groupForTab(source);
        const auto otherSource = manager.addTab(window, {QStringLiteral("Other source")}, sourceGroup);
        const auto otherPane = manager.model().tab(otherSource)->activePane;
        const auto target = operation == "convert-group" ? otherSource
            : manager.addTabToNewGroup(window, {QStringLiteral("Target")}, sourceGroup, Placement::Right);
        const auto before = manager.saveLayout();
        QPointer<InputBar> outer = new InputBar, inner = new InputBar, replacement;
        QVERIFY(workspace->setTabBar(source, outer, true));
        QVERIFY(workspace->setPaneBar(sourcePane, inner, true));
        QVERIFY(manager.activateTab(source));
        QTRY_VERIFY(outer->isVisible() && inner->isVisible());
        QPointer<QuickWorkspace> owner(workspace.get());
        QPointer<InputBar> watched = onPaneBar ? inner : outer, other = onPaneBar ? outer : inner;
        bool invoked = false;
        const auto reentry = connect(watched, &QQuickItem::parentChanged, this, [&] {
            if (std::exchange(invoked, true)) return;
            if (mutation == "close-destination") QVERIFY(manager.closeTab(manager.model().tabForPane(sourcePane)));
            else if (mutation == "close-carried-pane") QVERIFY(manager.closePane(manager.model().tabForPane(sourcePane), sourcePane));
            else if (mutation == "close-other-source") QVERIFY(manager.closePane(manager.model().tabForPane(otherPane), otherPane));
            else if (mutation == "restore-layout") QVERIFY(manager.restoreLayout(before));
            else if (mutation == "replace-pane-bar") {
                replacement = new InputBar;
                QVERIFY(workspace->setPaneBar(sourcePane, replacement, true));
            } else delete other.data();
        });
        const bool result = operation == "convert-group" ? !manager.convertGroupToTab(sourceGroup).isNull()
                          : operation == "move-group" ? manager.moveGroupIntoTab(sourceGroup, target)
                                                      : manager.moveTabIntoTab(source, target);
        QVERIFY(invoked);
        // A conversion whose destination closed meanwhile reports failure.
        QCOMPARE(result, mutation != "close-destination");
        disconnect(reentry);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(manager.model().validate());
        QVERIFY(owner);
        const auto shown = [](const QPointer<InputBar>& bar) { return bar && bar->window() && bar->isVisible(); };
        if (mutation == "close-destination" || mutation == "close-carried-pane") {
            QVERIFY(manager.model().tabForPane(sourcePane).isNull());
            QTRY_VERIFY(!outer && !inner);
        } else if (mutation == "restore-layout") {
            QCOMPARE(manager.model().toJson(), before.value("model").toObject());
            QTRY_VERIFY(!outer && !inner);
        } else {
            if (mutation == "close-other-source") QVERIFY(manager.model().tabForPane(otherPane).isNull());
            QVERIFY(!manager.model().tabForPane(sourcePane).isNull());
            QVERIFY(manager.focusPane(manager.model().tabForPane(sourcePane), sourcePane));
            // The replacement takes the pane's place, with what was moving there.
            if (mutation == "replace-pane-bar") QTRY_VERIFY(!outer && !inner && shown(replacement));
            else if (mutation == "delete-other-bar") QTRY_VERIFY(!other && shown(watched));
            else QTRY_VERIFY(shown(outer) && shown(inner));
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickWorkspaceContentTest, "quick-workspace-content", Gui)
#include "quick_workspace_content_test.moc"
