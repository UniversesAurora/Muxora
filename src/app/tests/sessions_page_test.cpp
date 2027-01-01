// SPDX-License-Identifier: MIT
// SessionsPage browsing, filtering, sorting, drag-and-drop folders, tag colors,
// local profiles, and argumented list commands. Nothing here may copy: the
// clipboard is the user's.
#include "ssh_workspace.hpp"

#include "sessions/session_tree.hpp"
#include "sessions_page.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointingDevice>
#include <QTcpServer>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class SessionsPageTest : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { shared_.shutdown(); }

    void opensAHostFromTheList()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        auto* list = ws.content(listTab)->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 2); // With their heading.
        ws.configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(ws.server().port()) + "\nHost other\n");
        QTRY_COMPARE(list->property("count").toInt(), 3);

        auto* view = ws.view();
        QQuickItem* first = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 1)) && first);
        clickItem(first);
        QTest::keyClick(view, Qt::Key_Return);
        QQuickWindow* trust = nullptr;
        QTRY_VERIFY((trust = SshWorkspace::dialog(u"SshQuestionDialog"_s)));
        QCOMPARE(itemNamed(trust->contentItem(), u"DialogAccept"_s)->property("text").toString(), u"Trust and connect"_s); // What it does.
        ws.answer({});
        ws.answer(u"wrong"_s);
        QQuickWindow* again = nullptr;
        QTRY_VERIFY((again = SshWorkspace::dialog(u"SshQuestionDialog"_s)));
        auto* field = itemNamed(again->contentItem(), u"0"_s);
        QVERIFY(field);
        QCOMPARE(field->property("displayText").toString(), QString()); // Not what was typed before.
        auto* remember = itemNamed(again->contentItem(), u"remember"_s);
        QVERIFY(remember && !remember->property("checked").toBool()); // Only when the user wants.
        ws.answer(u"secret"_s);
        const TabId tab = ws.manager().context().tab;
        QVERIFY(tab != listTab);
        QCOMPARE(ws.manager().model().tab(tab)->title, u"box"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));
        for (const QChar c : u"hello\r"_s)
            QTest::keyClick(view, c.toLatin1());
        QTRY_VERIFY(ws.text(tab).contains(u"[hello]"_s));
        QVERIFY(!ws.text(tab).contains(u"secret"_s));
    }

    // Session search auto-selects the first connectable match so Enter connects
    // directly, and keeps folders open during search without altering their
    // collapsed state.
    void searchAutoSelectsFirstConnectableAndPreservesFoldState()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString id = store.add(u"Web"_s, SshTarget{.host = u"127.0.0.1"_s, .user = u"me"_s, .port = ws.server().port()}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({session_tree::Node{.name = u"Work"_s, .children = {session_tree::Node{.id = id}}}}, &error), qPrintable(error));

        auto* sessionsPage = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(sessionsPage);
        const auto rowOfName = [&](const QString& target) {
            for (int i = 0; i < sessionsPage->rowCount(); ++i) {
                if (sessionsPage->data(sessionsPage->index(i), Qt::UserRole + 1).toString() == target)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOfName(u"Web"_s) >= 0);

        // Collapse Work before searching.
        ws.click(listTab, u"SessionFold-Work"_s);
        QTRY_VERIFY(rowOfName(u"Web"_s) < 0);

        // Typing a search query expands Work, auto-selects Web, and disables folding.
        QQuickWindow* view = ws.view();
        ws.click(listTab, u"SessionsFilter"_s);
        type(view, u"Web"_s);
        QTRY_VERIFY(rowOfName(u"Web"_s) >= 0);
        QCOMPARE(sessionsPage->current(), rowOfName(u"Web"_s));
        QQuickItem* fold = itemNamed(ws.content(listTab), u"SessionFold-Work"_s);
        QVERIFY(fold && !fold->isEnabled());

        // Activating the folder row during search does not collapse it or change its saved state.
        sessionsPage->setCurrent(rowOfName(u"Work"_s));
        sessionsPage->activate();
        QVERIFY(rowOfName(u"Web"_s) >= 0);

        // Clearing search restores Work's collapsed state.
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(rowOfName(u"Web"_s) < 0);

        // Searching from no selection and pressing Enter connects directly.
        sessionsPage->setCurrent(-1);
        ws.click(listTab, u"SessionsFilter"_s);
        type(view, u"box"_s);
        QTRY_COMPARE(sessionsPage->current(), rowOfName(u"box"_s));
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_VERIFY(ws.manager().context().tab != listTab);
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->title, u"box"_s);
        QVERIFY(ws.manager().closeTab(ws.manager().context().tab));
    }

    // Prevents truncated session names and addresses from lacking a full-text tooltip.
    void truncatedSessionRowShowsFullToolTip()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        const QString longName = u"production-eu-west-primary-bastion-gateway-host"_s;
        const QString longHost = u"bastion.internal.eu-west-1.production.example.com"_s;
        QString error;
        const QString id = ws.ssh().catalog().sessions().add(
            longName, SshTarget{.host = longHost, .user = u"ops"_s, .port = 22}, &error);
        QVERIFY2(!id.isEmpty(), qPrintable(error));
        auto* view = ws.view();
        QVERIFY(view && QTest::qWaitForWindowActive(view));
        ws.manager().resizeWindow(ws.windowId(), QSize(320, 480));
        QQuickItem* rowItem = nullptr;
        QTRY_VERIFY((rowItem = itemNamed(ws.content(listTab), u"Session-"_s + longName)) && rowItem->property("truncated").toBool());
        const QString tipText = rowItem->property("tip").toString();
        QVERIFY(tipText.contains(longName));
        QVERIFY(tipText.contains(longHost));

        QObject* tip = nullptr;
        for (auto* child : rowItem->findChildren<QObject*>(Qt::FindDirectChildrenOnly))
            if (child->inherits("QQuickToolTip")) tip = child;
        QVERIFY(tip);
        tip->setProperty("delay", 0);
        const QPoint at = rowItem->mapToScene({rowItem->width() / 3, rowItem->height() / 2}).toPoint();
        QTest::mouseMove(view, at - QPoint(4, 0));
        QTest::mouseMove(view, at);
        QTRY_VERIFY(tip->property("opened").toBool());
        QCOMPARE(tip->property("text").toString(), tipText);
    }

    // With zero sessions, EmptyNote offers a single action button wired to
    // sessions.new; when search yields no matches, that button is hidden.
    void emptyStateOffersNewSessionOnlyWithoutSearch()
    {
        SshWorkspace ws(shared_);
        ws.configure("");
        const TabId listTab = ws.list();
        auto* page = ws.content(listTab);
        auto* list = page->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 0);

        QQuickItem* emptyNew = nullptr;
        QTRY_VERIFY((emptyNew = itemNamed(page, u"SessionsEmptyNew"_s)) && emptyNew->isVisible());
        clickItem(emptyNew);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)));
        QTest::keyClick(editor, Qt::Key_Escape);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SessionDialog"_s));

        ws.configure("Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(ws.server().port()) + "\n");
        QTRY_VERIFY(list->property("count").toInt() > 0);
        QTRY_VERIFY(!emptyNew->isVisible());

        ws.fill(listTab, u"SessionsFilter"_s, u"zzz-no-such-session"_s);
        QTRY_COMPARE(list->property("count").toInt(), 0);
        QVERIFY(!emptyNew->isVisible());
    }

    // Prevents sessions.show from opening a second Sessions tab when Sessions
    // already exists in an inactive split pane.
    void sessionsShowFocusesInactiveSplitPane()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        const WindowId win = ws.windowId();
        const PaneId sessionsPane = ws.manager().model().tab(listTab)->activePane;
        const PaneId sibling = ws.manager().splitPane(listTab, sessionsPane, Placement::Right, {u"Keys"_s, u"keys"_s, {}});
        QVERIFY(ws.manager().focusPane(listTab, sibling));
        QCOMPARE(ws.manager().context(win).pane, sibling);
        const int tabsBefore = ws.manager().model().tabs().size();

        QVERIFY(ws.manager().execute(u"sessions.show"_s, {}, win));
        QCOMPARE(ws.manager().model().tabs().size(), tabsBefore);
        QCOMPARE(ws.manager().context(win).pane, sessionsPane);
    }

    // Prevents session sorting (name / recent) and favorites-first ordering from
    // falling out of sync with recent usage or failing to persist across tabs.
    void sortsSessionsByNameAndRecentWithFavoritesFirst()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        const QByteArray port = QByteArray::number(silent.serverPort());
        SshWorkspace ws(shared_);
        ws.configure("Host zeta\nHost alpha\nHost beta\nHost *\n  HostName 127.0.0.1\n  Port " + port + "\n");
        const TabId listTab = ws.list();
        QTRY_COMPARE(ws.ssh().catalog().hosts().names(), (QStringList{u"zeta"_s, u"alpha"_s, u"beta"_s}));

        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString zId = store.add(u"Zulu"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString mId = store.add(u"Mid"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString aId = store.add(u"Alpha"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!zId.isEmpty() && !mId.isEmpty() && !aId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.id = zId}, {.id = mId}, {.id = aId}}, &error), qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto namesIn = [&] {
            QStringList list;
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole).toString() != u"group"_s)
                    list << page->data(page->index(i), Qt::UserRole + 1).toString();
            }
            return list;
        };
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_COMPARE(namesIn(), (QStringList{u"Zulu"_s, u"Mid"_s, u"Alpha"_s, u"zeta"_s, u"alpha"_s, u"beta"_s}));

        // Favorite Alpha and beta; both move to the front of their groups even in default order.
        page->setCurrent(rowOf(u"Alpha"_s));
        QVERIFY(ws.manager().execute(u"sessions.favorite"_s));
        page->setCurrent(rowOf(u"beta"_s));
        QVERIFY(ws.manager().execute(u"sessions.favorite"_s));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Zulu"_s, u"Mid"_s, u"beta"_s, u"zeta"_s, u"alpha"_s}));

        // Sort by name through the toolbar menu: favorites stay first, remaining items sort alphabetically.
        auto* view = ws.view();
        QVERIFY(view && QTest::qWaitForWindowActive(view) && QQuickTest::qWaitForPolish(view));
        ws.click(listTab, u"SessionsSort"_s);
        auto* sortMenu = itemNamed(ws.content(listTab), u"SessionsSort"_s)->findChild<QObject*>(u"SessionsSortMenu"_s);
        QVERIFY(sortMenu);
        QTRY_VERIFY(sortMenu->property("opened").toBool());
        auto* nameItem = itemNamed(sortMenu->property("contentItem").value<QQuickItem*>(), u"SessionsSort/name"_s);
        QTRY_VERIFY(nameItem && nameItem->window() && QQuickTest::qWaitForPolish(nameItem->window()));
        QTest::mouseClick(nameItem->window(), Qt::LeftButton, Qt::NoModifier,
                          nameItem->mapToScene(nameItem->boundingRect().center()).toPoint());
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Mid"_s, u"Zulu"_s, u"beta"_s, u"alpha"_s, u"zeta"_s}));

        // Open Zulu and zeta (after Mid and alpha alphabetically), then sort by recently used.
        QVERIFY(ws.ssh().open(SessionCatalog::reference(zId)));
        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"zeta"_s)));
        QVERIFY(ws.manager().activateTab(listTab));
        QVERIFY(ws.manager().execute(u"sessions.sort"_s, {{u"order"_s, u"recent"_s}}));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Zulu"_s, u"Mid"_s, u"beta"_s, u"zeta"_s, u"alpha"_s}));

        // Reconstructing SshSetup from the same state directory proves runtime.json persistence.
        {
            WindowManager reopenedManager;
            QuickWorkspace reopenedWorkspace(reopenedManager);
            TerminalSetup::declareSettings(reopenedManager.settings());
            SshSetup::declareSettings(reopenedManager.settings());
            auto* reopenedTerminals = new TerminalSetup(reopenedManager, reopenedWorkspace, {}, ws.filePath(u"user"_s));
            auto* reopenedSsh = new SshSetup(reopenedManager, reopenedWorkspace, *reopenedTerminals, QuickWorkspace::engine(),
                                             ws.filePath(u"user"_s), ws.filePath(u"state"_s), ws.path());
            reopenedWorkspace.setContentFactory([reopenedTerminals, reopenedSsh](const TabOptions& tab, PaneId pane) {
                if (QQuickItem* local = reopenedTerminals->create(tab, pane))
                    return local;
                return reopenedSsh->create(tab, pane);
            });
            const WindowId reopenedWin = reopenedManager.createWindow(WindowKind::Workbench, {u"Reopened"_s, QSize(700, 500)});
            const TabId reopenedTab = reopenedManager.addTab(reopenedWin, {u"Sessions"_s, u"sessions"_s, {}});
            QQuickItem* reopenedContent = nullptr;
            QTRY_VERIFY((reopenedContent = reopenedWorkspace.content(reopenedManager.model().panes(reopenedTab).first())));
            auto* reopenedPage = qobject_cast<SessionsPage*>(reopenedContent->property("sessions").value<QObject*>());
            QVERIFY(reopenedPage);
            QCOMPARE(reopenedPage->sortOrder(), u"recent"_s);
        }

        // Clearing recent servers via ssh.recentServers = 0 refreshes an already-open recent-sorted list
        // back to alphabetical tie-breaking (Mid before Zulu, alpha before zeta).
        QVERIFY(ws.manager().settings().setValue(u"ssh.recentServers"_s, 0));
        QTRY_COMPARE(namesIn(), (QStringList{u"Alpha"_s, u"Mid"_s, u"Zulu"_s, u"beta"_s, u"alpha"_s, u"zeta"_s}));
    }

    // Prevents dragging a session onto a folder or back to root from failing,
    // committing after Escape, or breaking while sorted by name.
    void dragsSessionIntoFolderAndCancelsOnEscape()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString webId = store.add(u"Web"_s, SshTarget{.host = u"web.example"_s}, &error);
        const QString dbId = store.add(u"Db"_s, SshTarget{.host = u"db.example"_s}, &error);
        QVERIFY2(!webId.isEmpty() && !dbId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Work"_s}, {.id = webId}, {.id = dbId}}, &error), qPrintable(error));

        auto* view = ws.view();
        QVERIFY(view && QTest::qWaitForWindowActive(view));
        auto* listView = ws.content(listTab)->findChild<QQuickItem*>(u"SessionsList"_s);
        QVERIFY(listView);
        QQuickItem* webRow = nullptr;
        QQuickItem* workRow = nullptr;
        QTRY_VERIFY((webRow = itemNamed(ws.content(listTab), u"Session-Web"_s))
                    && (workRow = itemNamed(ws.content(listTab), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));

        const auto centerOf = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };
        const QPoint fromWeb = centerOf(webRow);
        const QPoint overWork = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromWeb);
        QTest::mouseMove(view, (fromWeb + overWork) / 2);
        QTest::mouseMove(view, overWork);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overWork);
        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), webId).first(1)), QStringList{u"Work"_s});

        // Escape mid-drag cancels moving Db into Work (verify drag is actually active first).
        QQuickItem* dbRow = nullptr;
        QTRY_VERIFY((dbRow = itemNamed(ws.content(listTab), u"Session-Db"_s))
                    && (workRow = itemNamed(ws.content(listTab), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromDb = centerOf(dbRow);
        const QPoint overWorkAgain = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromDb);
        QTest::mouseMove(view, (fromDb + overWorkAgain) / 2);
        QTest::mouseMove(view, overWorkAgain);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overWorkAgain);
        QCOMPARE(session_tree::find(store.tree(), dbId).size(), 1);

        // Dragging Web onto the Muxora group header moves it back out to the root.
        QQuickItem* groupRow = nullptr;
        QTRY_VERIFY((webRow = itemNamed(ws.content(listTab), u"Session-Web"_s))
                    && (groupRow = itemNamed(ws.content(listTab), u"Session-Sessions of Muxora"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromNested = centerOf(webRow);
        const QPoint overRoot = centerOf(groupRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromNested);
        QTest::mouseMove(view, (fromNested + overRoot) / 2);
        QTest::mouseMove(view, overRoot);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overRoot);
        QTRY_COMPARE(session_tree::find(store.tree(), webId).size(), 1);

        // Dragging Db into Work also succeeds while sorted by name.
        QVERIFY(ws.manager().execute(u"sessions.sort"_s, {{u"order"_s, u"name"_s}}));
        QTRY_VERIFY((dbRow = itemNamed(ws.content(listTab), u"Session-Db"_s))
                    && (workRow = itemNamed(ws.content(listTab), u"Session-Work"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromSortedDb = centerOf(dbRow);
        const QPoint overSortedWork = centerOf(workRow);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromSortedDb);
        QTest::mouseMove(view, (fromSortedDb + overSortedWork) / 2);
        QTest::mouseMove(view, overSortedWork);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overSortedWork);
        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), dbId).first(1)), QStringList{u"Work"_s});
    }

    // Prevents same-name sibling folders from sharing collapse/selection state,
    // dragging a collapsed folder from losing selection or re-expanding, or
    // grab cancellation / touch drag from committing a move.
    void handlesSameNameFoldersCollapsedDragAndGrabCancel()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString firstId = store.add(u"First"_s, SshTarget{.host = u"first.example"_s}, &error);
        const QString secondId = store.add(u"Second"_s, SshTarget{.host = u"second.example"_s}, &error);
        QVERIFY2(!firstId.isEmpty() && !secondId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Work"_s, .children = {{.id = firstId}}},
                                {.name = u"Work"_s, .children = {{.id = secondId}}},
                                {.name = u"Archive"_s}},
                               &error),
                 qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        auto* listView = ws.content(listTab)->findChild<QQuickItem*>(u"SessionsList"_s);
        auto* view = ws.view();
        QVERIFY(page && listView && view && QTest::qWaitForWindowActive(view));

        const auto rowOf = [&](const QString& name, int occurrence = 0) {
            int seen = 0;
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name) {
                    if (seen++ == occurrence)
                        return i;
                }
            }
            return -1;
        };
        const auto itemAt = [&](int row) -> QQuickItem* {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(listView, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, row));
            return item;
        };
        const auto centerOf = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };

        QTRY_VERIFY(rowOf(u"Work"_s, 0) >= 0 && rowOf(u"Work"_s, 1) >= 0 && rowOf(u"Archive"_s) >= 0);

        // Collapsing the first Work leaves the second Work expanded.
        page->setCurrent(rowOf(u"Work"_s, 0));
        page->activate();
        QTRY_COMPARE(rowOf(u"First"_s), -1);
        QVERIFY(rowOf(u"Second"_s) >= 0);

        // Selecting the second Work and coloring / refreshing keeps selection on the second Work.
        const int secondWork = rowOf(u"Work"_s, 1);
        page->setCurrent(secondWork);
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"red"_s}}));
        QTRY_COMPARE(store.tree().at(1).color, u"red"_s);
        QCOMPARE(store.tree().at(0).color, QString());
        QCOMPARE(page->current(), rowOf(u"Work"_s, 1));

        // Collapse the second Work, then drag it into Archive: it stays collapsed and selected.
        page->activate();
        QTRY_COMPARE(rowOf(u"Second"_s), -1);
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QQuickItem* secondWorkItem = itemAt(rowOf(u"Work"_s, 1));
        QQuickItem* archiveItem = itemAt(rowOf(u"Archive"_s));
        QVERIFY(secondWorkItem && archiveItem);
        const QPoint fromSecondWork = centerOf(secondWorkItem);
        const QPoint overArchive = centerOf(archiveItem);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromSecondWork);
        QTest::mouseMove(view, (fromSecondWork + overArchive) / 2);
        QTest::mouseMove(view, overArchive);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overArchive);

        QTRY_COMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                     (QStringList{u"Archive"_s, u"Work"_s}));
        QCOMPARE(rowOf(u"Second"_s), -1); // Collapsed state preserved after drag.
        const int movedWorkRow = rowOf(u"Work"_s, 1);
        QVERIFY(movedWorkRow >= 0);
        QCOMPARE(page->current(), movedWorkRow);
        QCOMPARE(page->data(page->index(movedWorkRow), Qt::UserRole + 3).toInt(), 1); // Depth inside Archive.
        QCOMPARE(page->data(page->index(movedWorkRow), Qt::UserRole + 4).toBool(), false); // Still closed.

        // Losing grab/activation mid-drag cancels without committing a drop.
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QQuickItem* movedWorkItem = itemAt(movedWorkRow);
        QQuickItem* groupItem = itemNamed(ws.content(listTab), u"Session-Sessions of Muxora"_s);
        QVERIFY(movedWorkItem && groupItem);
        const QPoint fromMoved = centerOf(movedWorkItem);
        const QPoint overRoot = centerOf(groupItem);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromMoved);
        QTest::mouseMove(view, (fromMoved + overRoot) / 2);
        QTest::mouseMove(view, overRoot);
        QTRY_VERIFY(listView->property("dragIndex").toInt() >= 0 && listView->property("dropIndex").toInt() >= 0);
        QVERIFY(ws.manager().execute(u"ssh.connect"_s));
        QTRY_VERIFY(picker(u"ConnectPicker"_s));
        QTRY_COMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overRoot);
        QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Escape);
        QTRY_VERIFY(!picker(u"ConnectPicker"_s));
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                 (QStringList{u"Archive"_s, u"Work"_s}));

        // Touch drag on the list must not start a session drag.
        QVERIFY(QTest::qWaitForWindowActive(view) && QQuickTest::qWaitForPolish(view));
        auto* touch = QTest::createTouchDevice();
        QTest::touchEvent(view, touch).press(0, fromMoved);
        QTest::touchEvent(view, touch).move(0, (fromMoved + overRoot) / 2);
        QTest::touchEvent(view, touch).move(0, overRoot);
        QCOMPARE(listView->property("dragIndex").toInt(), -1);
        QTest::touchEvent(view, touch).release(0, overRoot);
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), secondId).first(2)),
                 (QStringList{u"Archive"_s, u"Work"_s}));
    }

    // Prevents session, folder, and host tag colors from failing to show on
    // rows, inherit from a folder, or color opened terminal tabs.
    void tagColorsShowInListAndApplyToOpenedTabs()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        SshWorkspace ws(shared_);
        ws.configure("Host box\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n");
        const TabId listTab = ws.list();
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"box"_s));

        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString nestedId = store.add(u"Nested"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        const QString ownId = store.add(u"Own"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!nestedId.isEmpty() && !ownId.isEmpty(), qPrintable(error));
        QVERIFY2(store.setTree({{.name = u"Prod"_s, .children = {{.id = nestedId}, {.id = ownId}}}}, &error), qPrintable(error));

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Prod"_s) >= 0 && rowOf(u"Nested"_s) >= 0 && rowOf(u"Own"_s) >= 0);

        // Set folder Prod to red via picker, session Own to blue via argument, and host box to green.
        page->setCurrent(rowOf(u"Prod"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s));
        QQuickWindow* colors = nullptr;
        QTRY_VERIFY((colors = picker(u"ColorPicker"_s)));
        type(colors, u"Red"_s);
        QTest::keyClick(colors, Qt::Key_Return);
        QTRY_VERIFY(!picker(u"ColorPicker"_s));
        QTRY_VERIFY(itemNamed(ws.content(listTab), u"SessionColor-Prod"_s)->isVisible());

        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"blue"_s}}));
        QTRY_VERIFY(itemNamed(ws.content(listTab), u"SessionColor-Own"_s)->isVisible());
        QVERIFY(!itemNamed(ws.content(listTab), u"SessionColor-Nested"_s)->isVisible());

        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"green"_s}}));
        QTRY_VERIFY(itemNamed(ws.content(listTab), u"SessionColor-box"_s)->isVisible());

        // Unknown color ID is rejected.
        QVERIFY(!ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"no-such-color"_s}}));

        // Opening Nested inherits folder Prod's red; Own uses blue; box uses green.
        QVERIFY(ws.ssh().open(SessionCatalog::reference(nestedId)));
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->colorId, u"red"_s);
        QVERIFY(ws.ssh().open(SessionCatalog::reference(ownId)));
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->colorId, u"blue"_s);
        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->colorId, u"green"_s);

        // Clearing host box's color hides its dot and opens tabs with default color.
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, QString()}}));
        QTRY_VERIFY(!itemNamed(ws.content(listTab), u"SessionColor-box"_s)->isVisible());
        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->colorId, QString());

        // Custom color preset with id "default" selects that color instead of clearing.
        QJsonArray customColors = ws.manager().settings().value(u"tabs.colors"_s).toArray();
        QVERIFY(!customColors.isEmpty());
        QJsonObject defaultPreset = customColors.first().toObject();
        defaultPreset.insert(u"id"_s, u"default"_s);
        defaultPreset.insert(u"name"_s, u"Slate"_s);
        customColors.prepend(defaultPreset);
        QVERIFY(ws.manager().settings().setValue(u"tabs.colors"_s, customColors));
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s));
        QTRY_VERIFY((colors = picker(u"ColorPicker"_s)));
        type(colors, u"Slate"_s);
        QTest::keyClick(colors, Qt::Key_Return);
        QTRY_VERIFY(!picker(u"ColorPicker"_s));
        QTRY_COMPARE(ws.ssh().catalog().hostColor(u"box"_s), u"default"_s);
        QTRY_VERIFY(itemNamed(ws.content(listTab), u"SessionColor-box"_s)->isVisible());
        QVERIFY(ws.ssh().open(SessionCatalog::hostReference(u"box"_s)));
        QCOMPARE(ws.manager().model().tab(ws.manager().context().tab)->colorId, u"default"_s);
    }

    // Prevents the Local group in SessionsPage from missing profiles, failing to
    // color opened local tabs, or failing to set default and hide profiles.
    void localGroupListsColorsDefaultsAndHidesProfiles()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        ws.terminals().profiles().setExtraDetected({
            {u"cmd"_s, u"Command Prompt"_s, u"cmd.exe"_s},
            {u"pwsh"_s, u"PowerShell"_s, u"pwsh.exe"_s},
        });
        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Local"_s) >= 0 && rowOf(u"Command Prompt"_s) >= 0 && rowOf(u"PowerShell"_s) >= 0);

        // Tag color applies to the list dot and to an opened local terminal tab.
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"purple"_s}}));
        QTRY_VERIFY(itemNamed(ws.content(listTab), u"SessionColor-Command Prompt"_s)->isVisible());
        QVERIFY(ws.manager().execute(u"sessions.openLocal"_s));
        const TabId cmdTab = ws.manager().context().tab;
        QVERIFY(cmdTab != listTab);
        QCOMPARE(ws.manager().model().tab(cmdTab)->colorId, u"purple"_s);
        QVERIFY(ws.manager().closeTab(cmdTab));

        // Set PowerShell as default profile.
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"PowerShell"_s));
        QVERIFY(ws.manager().execute(u"sessions.setDefaultLocal"_s));
        QCOMPARE(ws.manager().settings().value(u"terminal.defaultProfile"_s).toString(), u"pwsh"_s);
        QVERIFY(!ws.manager().execute(u"sessions.setDefaultLocal"_s));

        // Hiding Command Prompt removes it from the list via overrides.
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(ws.manager().execute(u"sessions.hideLocal"_s));
        QTRY_COMPARE(rowOf(u"Command Prompt"_s), -1);
        QVERIFY(rowOf(u"PowerShell"_s) >= 0);
    }

    void sessionPagePickerCommandsAcceptArgumentsWithoutPickers()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        AppSessionStore& store = ws.ssh().catalog().sessions();
        QString error;
        const QString ownId = store.add(u"Own"_s, SshTarget{.host = u"box"_s}, &error);
        QVERIFY2(!ownId.isEmpty(), qPrintable(error));
        QList<session_tree::Node> tree = store.tree();
        session_tree::append(tree, {}, {.name = u"Work"_s, .children = {{.name = u"Prod"_s}}});
        QVERIFY2(store.setTree(tree, &error), qPrintable(error));

        QVERIFY(ws.manager().activateTab(listTab));
        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [page](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        const auto symbolOf = [page, &rowOf](const QString& name) {
            const int r = rowOf(name);
            return r < 0 ? QString() : page->data(page->index(r), Qt::UserRole + 5).toString();
        };
        QTRY_VERIFY(rowOf(u"Own"_s) >= 0 && rowOf(u"Work"_s) >= 0 && rowOf(u"Prod"_s) >= 0);

        // sessions.icon
        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(!ws.manager().execute(u"sessions.icon"_s, {{u"icon"_s, u"no-such-icon"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QCOMPARE(symbolOf(u"Own"_s), u"server"_s);
        QVERIFY(ws.manager().execute(u"sessions.icon"_s, {{u"icon"_s, u"os/fedora"_s}}));
        QVERIFY(!picker(u"IconPicker"_s));
        QTRY_COMPARE(symbolOf(u"Own"_s), u"os/fedora"_s);
        QVERIFY(ws.manager().execute(u"sessions.icon"_s, {{u"icon"_s, QString()}}));
        QTRY_COMPARE(symbolOf(u"Own"_s), u"server"_s);

        // sessions.move
        page->setCurrent(rowOf(u"Own"_s));
        QVERIFY(!ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, u"NoSuch/Folder"_s}}));
        QVERIFY(!ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, 42}}));
        QVERIFY(!picker(u"FolderPicker"_s));
        QCOMPARE(session_tree::find(store.tree(), ownId).size(), 1);

        QVERIFY(ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, u"Work/Prod"_s}}));
        QVERIFY(!picker(u"FolderPicker"_s));
        const session_tree::Path movedPath = session_tree::find(store.tree(), ownId);
        QCOMPARE(movedPath.size(), 3);
        QCOMPARE(session_tree::names(store.tree(), movedPath.first(2)), QStringList({u"Work"_s, u"Prod"_s}));
        QTRY_COMPARE(page->data(page->index(rowOf(u"Own"_s)), Qt::UserRole + 3).toInt(), 2);

        QVERIFY(ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, QString()}}));
        QCOMPARE(session_tree::find(store.tree(), ownId).size(), 1);

        page->setCurrent(rowOf(u"Work"_s));
        QVERIFY(!ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, u"Work"_s}}));
        QVERIFY(!ws.manager().execute(u"sessions.move"_s, {{u"folder"_s, u"Work/Prod"_s}}));

        // sessions.sort rejects unknown values.
        const QString sortBefore = page->sortOrder();
        QVERIFY(!ws.manager().execute(u"sessions.sort"_s, {{u"order"_s, u"bogus"_s}}));
        QVERIFY(!ws.manager().execute(u"sessions.sort"_s, {{u"order"_s, QString()}}));
        QVERIFY(!picker(u"SortPicker"_s));
        QCOMPARE(page->sortOrder(), sortBefore);

        // sessions.restore
        QVERIFY2(store.remove(ownId, &error), qPrintable(error));
        QTRY_COMPARE(rowOf(u"Own"_s), -1);
        QVERIFY(!ws.manager().execute(u"sessions.restore"_s, {{u"session"_s, u"no-such-id"_s}}));
        QVERIFY(!ws.manager().execute(u"sessions.restore"_s, {{u"session"_s, QString()}}));
        QVERIFY(!picker(u"DeletedPicker"_s));
        QVERIFY(!store.sessions().contains(ownId));

        QVERIFY(ws.manager().execute(u"sessions.restore"_s, {{u"session"_s, ownId}}));
        QVERIFY(!picker(u"DeletedPicker"_s));
        QTRY_VERIFY(rowOf(u"Own"_s) >= 0);

        // sessions.import
        QFile file(ws.filePath(u"arg-import.mxtsessions"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Bookmarks]\nSubRep=\nImgNum=42\n"
                   "db=#109#0%db.example%22%me%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10\n");
        file.close();
        const auto countBefore = store.sessions().size();
        QVERIFY(!ws.manager().execute(u"sessions.import"_s, {{u"program"_s, u"Unknown"_s}}));
        QVERIFY(!ws.manager().execute(u"sessions.import"_s, {{u"path"_s, file.fileName()}}));
        QVERIFY(!ws.manager().execute(u"sessions.import"_s, {{u"program"_s, u"MobaXterm"_s}, {u"path"_s, ws.filePath(u"missing.mxtsessions"_s)}}));
        QVERIFY(!picker(u"ImportPicker"_s));
        QVERIFY(!SshWorkspace::dialog(u"ImportDialog"_s));
        QCOMPARE(store.sessions().size(), countBefore);

        QVERIFY(ws.manager().execute(u"sessions.import"_s, {{u"program"_s, u"MobaXterm"_s}, {u"path"_s, file.fileName()}}));
        QVERIFY(!picker(u"ImportPicker"_s));
        QVERIFY(!SshWorkspace::dialog(u"ImportDialog"_s));
        QTRY_VERIFY(SshWorkspace::dialog(u"ImportedDialog"_s));
        QTest::keyClick(SshWorkspace::dialog(u"ImportedDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(!SshWorkspace::dialog(u"ImportedDialog"_s));
        QCOMPARE(store.sessions().size(), countBefore + 1);
    }

private:
    SharedSshServer shared_;
};

QTEST_MAIN(SessionsPageTest)
#include "sessions_page_test.moc"
