// SPDX-License-Identifier: MIT
// Private key creation, vault migration, and shared table sorting/columns.
// Nothing here may copy: the clipboard is the user's.
#include "ssh_workspace.hpp"

#include "keys_page.hpp"
#include "tunnels_page.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QKeyEvent>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class KeysPageTest : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { shared_.shutdown(); }

    // Made on the page; it moves along with the place for new ones.
    void aKeyOfTheUsersOwn()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.manager().execute(u"ssh.keys"_s));
        const TabId page = ws.manager().context().tab;
        QTRY_VERIFY(ws.content(page));
        ws.click(page, u"KeyNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"NewKeyDialog"_s)) && editor->activeFocusItem());
        type(editor, u"work"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(itemNamed(ws.content(page), u"TableRow/work"_s));
        const QString file = ws.filePath(u"work"_s);
        QVERIFY(QFile::exists(file));

        AppSessionStore& store = ws.ssh().catalog().sessions();
        QString error;
        const QString id = store.add(u"Mine"_s, SshTarget{.host = u"box"_s}, &error);
        const auto before = store.sessions().value(id);
        auto after = before;
        after.options = {{u"IdentityFile"_s, QJsonArray{u'"' + file + u'"'}}};
        QVERIFY2(store.update(before, after, &error), qPrintable(error));

        QVERIFY(ws.manager().settings().setValue(KeysPage::storage, u"vault"_s));
        QQuickWindow* offer = nullptr;
        QTRY_VERIFY((offer = SshWorkspace::dialog(u"MoveKeysDialog"_s)) && offer->activeFocusItem());
        QTest::keyClick(offer, Qt::Key_Return);
        const auto keys = ws.ssh().catalog().keys().list().keys;
        const auto moved = std::ranges::find(keys, SessionKeys::Place::Vault, &SessionKeys::Key::place);
        QVERIFY(moved != keys.end());
        QCOMPARE(moved->sessions, QStringList(id));
        QVERIFY(QFile::exists(file)); // As the dialog proposes.
    }

    // One can go on meanwhile, only not make another.
    void newKeyIsMadeInTheBackground()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.manager().execute(u"ssh.keys"_s));
        const TabId page = ws.manager().context().tab;
        QTRY_VERIFY(ws.content(page));
        auto* keysPage = qobject_cast<KeysPage*>(ws.content(page)->property("keys").value<QObject*>());
        QVERIFY(keysPage);

        ws.click(page, u"KeyNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"NewKeyDialog"_s)) && editor->activeFocusItem());
        type(editor, u"async_key"_s);
        QKeyEvent acceptKey(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(editor, &acceptKey);

        // Before queued completion runs, generation is active and New Key is disabled.
        QVERIFY(keysPage->generating());
        QVERIFY(!itemNamed(ws.content(page), u"KeyNew"_s)->isEnabled());
        keysPage->create();
        QVERIFY(!SshWorkspace::dialog(u"NewKeyDialog"_s));

        QTRY_VERIFY(!keysPage->generating());
        QTRY_VERIFY(itemNamed(ws.content(page), u"TableRow/async_key"_s));
        QVERIFY(itemNamed(ws.content(page), u"KeyNew"_s)->isEnabled());
        QVERIFY(QFile::exists(ws.filePath(u"async_key"_s)));
        QVERIFY(ws.manager().closeTab(page));
    }

    // Prevents KeysPage and TunnelsPage from losing sorting or column settings when reopened,
    // or letting two open TunnelsPage tabs diverge or overwrite each other.
    void keysAndTunnelsTablesSortAndRememberColumns()
    {
        SshWorkspace ws(shared_);
        QVERIFY(ws.manager().execute(u"ssh.keys"_s));
        const TabId keysTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.content(keysTab));
        auto* keys = qobject_cast<KeysPage*>(ws.content(keysTab)->property("keys").value<QObject*>());
        QVERIFY(keys);
        keys->sortBy(u"type"_s, true);
        keys->setColumns({
            QVariantMap{{u"role"_s, u"fingerprint"_s}, {u"shown"_s, false}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 180}},
            QVariantMap{{u"role"_s, u"type"_s}, {u"shown"_s, true}, {u"width"_s, 120}},
        });
        QVERIFY(ws.manager().closeTab(keysTab));

        QVERIFY(ws.manager().execute(u"ssh.keys"_s));
        const TabId keysAgain = ws.manager().context().tab;
        QTRY_VERIFY(ws.content(keysAgain));
        auto* keysRestored = qobject_cast<KeysPage*>(ws.content(keysAgain)->property("keys").value<QObject*>());
        QVERIFY(keysRestored);
        QCOMPARE(keysRestored->sortRole(), u"type"_s);
        QVERIFY(keysRestored->sortDescending());
        QCOMPARE(keysRestored->columns().first().toMap().value(u"role"_s).toString(), u"name"_s);
        QVERIFY(keysRestored->columns().first().toMap().value(u"shown"_s).toBool());
        QTRY_VERIFY(itemNamed(ws.content(keysAgain), u"TableHeading/name"_s));
        QTRY_VERIFY(!itemNamed(ws.content(keysAgain), u"TableHeading/fingerprint"_s));
        QVERIFY(ws.manager().closeTab(keysAgain));

        // Seed two tunnels so TunnelsList is visible and test real UI drag, resize, hide, and two-tab sync.
        QString error;
        Tunnel t1{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18201}};
        Tunnel t2{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18202}};
        QVERIFY2(ws.ssh().tunnels().store().save(t1, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(t2, &error), qPrintable(error));

        const TabId tunnelsTab1 = ws.manager().addTab(ws.windowId(), {u"Tunnels 1"_s, u"tunnels"_s, {}});
        const TabId tunnelsTab2 = ws.manager().addTab(ws.windowId(), {u"Tunnels 2"_s, u"tunnels"_s, {}});
        QVERIFY(ws.manager().activateTab(tunnelsTab1));
        QTRY_VERIFY(ws.content(tunnelsTab1) && ws.content(tunnelsTab2));
        auto* tunnels1 = qobject_cast<TunnelsPage*>(ws.content(tunnelsTab1)->property("tunnels").value<QObject*>());
        auto* tunnels2 = qobject_cast<TunnelsPage*>(ws.content(tunnelsTab2)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels1 && tunnels2);
        auto* view = ws.view();
        QVERIFY(view && QTest::qWaitForWindowActive(view));

        // 1. Real header drag: drag Server before Kind in tab 1.
        QQuickItem* serverHeading = nullptr;
        QQuickItem* kindHeading = nullptr;
        QTRY_VERIFY((serverHeading = itemNamed(ws.content(tunnelsTab1), u"TableHeading/server"_s))
                    && (kindHeading = itemNamed(ws.content(tunnelsTab1), u"TableHeading/kind"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const QPoint fromServer = serverHeading->mapToScene(serverHeading->boundingRect().center()).toPoint();
        const QPoint overKind = kindHeading->mapToScene(kindHeading->boundingRect().center()).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, fromServer);
        QTest::mouseMove(view, (fromServer + overKind) / 2);
        QTest::mouseMove(view, overKind);
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, overKind);
        QTRY_VERIFY(itemNamed(ws.content(tunnelsTab1), u"TableHeading/server"_s)->x()
                    < itemNamed(ws.content(tunnelsTab1), u"TableHeading/kind"_s)->x());

        // 2. Real divider resize: widen Server by 40px in tab 1.
        QVERIFY(QQuickTest::qWaitForPolish(view));
        const double serverBefore = itemNamed(ws.content(tunnelsTab1), u"TableHeading/server"_s)->width();
        QQuickItem* divider = itemNamed(ws.content(tunnelsTab1), u"TableLine/kind"_s);
        QVERIFY(divider);
        const QPoint divStart = divider->mapToScene(divider->boundingRect().center()).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, divStart);
        QTest::mouseMove(view, divStart + QPoint(40, 0));
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, divStart + QPoint(40, 0));
        QTRY_VERIFY(itemNamed(ws.content(tunnelsTab1), u"TableHeading/server"_s)->width() >= serverBefore + 30.0);
        const double resizedServer = itemNamed(ws.content(tunnelsTab1), u"TableHeading/server"_s)->width();

        // 3. Real header menu hide: hide Kind in tab 1.
        QQuickItem* kindNow = itemNamed(ws.content(tunnelsTab1), u"TableHeading/kind"_s);
        auto* headerMenu = itemNamed(ws.content(tunnelsTab1), u"TunnelsList"_s)->findChild<QObject*>(u"TableHeaderMenu"_s);
        QVERIFY(kindNow && headerMenu && QQuickTest::qWaitForPolish(view));
        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, kindNow->mapToScene(kindNow->boundingRect().center()).toPoint());
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QQuickItem* kindItem = itemNamed(menuContent, u"TableColumnItem/kind"_s);
        QTRY_VERIFY(kindItem && kindItem->window());
        QVERIFY(QQuickTest::qWaitForPolish(kindItem->window()));
        QTest::mouseClick(kindItem->window(), Qt::LeftButton, Qt::NoModifier,
                          kindItem->mapToScene(kindItem->boundingRect().center()).toPoint());
        QTRY_VERIFY(!itemNamed(ws.content(tunnelsTab1), u"TableHeading/kind"_s));

        // 4. Tab 2 receives column updates live, and sorting tab 2 updates tab 1 live without losing columns.
        QVERIFY(ws.manager().activateTab(tunnelsTab2));
        QTRY_VERIFY(!itemNamed(ws.content(tunnelsTab2), u"TableHeading/kind"_s));
        QTRY_VERIFY(itemNamed(ws.content(tunnelsTab2), u"TableHeading/server"_s)->x()
                    < itemNamed(ws.content(tunnelsTab2), u"TableHeading/listen"_s)->x());
        tunnels2->sortBy(u"server"_s, true);
        QCOMPARE(tunnels1->sortRole(), u"server"_s);
        QVERIFY(tunnels1->sortDescending());
        QVERIFY(ws.manager().closeTab(tunnelsTab1));
        QVERIFY(ws.manager().closeTab(tunnelsTab2));

        // 5. Reopen and verify restored heading order, non-first width, hidden column, and sort.
        QVERIFY(ws.manager().execute(u"ssh.tunnels"_s));
        const TabId tunnelsAgain = ws.manager().context().tab;
        QTRY_VERIFY(ws.content(tunnelsAgain));
        auto* tunnelsRestored = qobject_cast<TunnelsPage*>(ws.content(tunnelsAgain)->property("tunnels").value<QObject*>());
        QVERIFY(tunnelsRestored);
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QCOMPARE(tunnelsRestored->sortRole(), u"server"_s);
        QVERIFY(tunnelsRestored->sortDescending());
        QTRY_VERIFY(!itemNamed(ws.content(tunnelsAgain), u"TableHeading/kind"_s));
        QQuickItem* restoredServer = itemNamed(ws.content(tunnelsAgain), u"TableHeading/server"_s);
        QQuickItem* restoredListen = itemNamed(ws.content(tunnelsAgain), u"TableHeading/listen"_s);
        QVERIFY(restoredServer && restoredListen);
        QVERIFY(restoredServer->x() < restoredListen->x());
        QVERIFY(qAbs(restoredServer->width() - resizedServer) < 2.0);
        QVERIFY(ws.manager().closeTab(tunnelsAgain));
    }

private:
    SharedSshServer shared_;
};

QTEST_MAIN(KeysPageTest)
#include "keys_page_test.moc"
