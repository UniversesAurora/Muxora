// SPDX-License-Identifier: MIT
// Port forwarding tunnels, TunnelsPage draft lifecycle, and proxy secrets.
// Nothing here may copy: the clipboard is the user's.
#include "ssh_workspace.hpp"

#include "tunnels_page.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class TunnelsPageTest : public QObject {
    Q_OBJECT

private slots:
    void cleanup()
    {
        if (!ws_)
            return;
        if (dropWorkspace_ || ws_->manager().model().windowOrder().isEmpty()
            || (!tunnelsTab_.isNull() && !ws_->manager().model().tab(tunnelsTab_))) {
            dropWorkspace_ = false;
            tunnelsTab_ = {};
            ws_.reset();
            return;
        }
        ws_->closePopups();
        if (!tunnelsTab_.isNull() && ws_->content(tunnelsTab_)) {
            if (auto* page = qobject_cast<TunnelsPage*>(ws_->content(tunnelsTab_)->property("tunnels").value<QObject*>())) {
                page->revert();
                page->leave();
                page->sortBy(u"name"_s, false);
            }
            if (auto* list = itemNamed(ws_->content(tunnelsTab_), u"TunnelsList"_s))
                QMetaObject::invokeMethod(list, "showColumn", Q_ARG(int, 0));
        }
        for (const TabId tab : ws_->manager().model().tabs().keys()) {
            if (tab != tunnelsTab_)
                ws_->manager().closeTab(tab);
        }
        QString error;
        for (const QString& id : ws_->ssh().tunnels().store().tunnels().keys())
            ws_->ssh().tunnels().remove(id, &error);
        for (const QString& id : ws_->ssh().catalog().sessions().sessions().keys())
            ws_->ssh().catalog().sessions().remove(id, &error);
        shared_.resetServer();
        QFile::remove(ws_->filePath(u"known_hosts"_s));
        ws_->resetAnswered();
        QCoreApplication::processEvents();
    }

    void cleanupTestCase()
    {
        tunnelsTab_ = {};
        ws_.reset();
        shared_.shutdown();
    }

    // One that goes with the terminals of its server, and tells them of it.
    void lendsTheNetworkToATerminal()
    {
        SshWorkspace ws(shared_);
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 port = free.serverPort();
        free.close();
        Tunnel tunnel{.name = u"Lent"_s, .server = u"box"_s, .atServer = true, .start = Tunnel::Start::WithTerminal, .environment = true};
        tunnel.forward.port = port;
        QString error;
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));
        const auto listens = [&] {
            QTcpSocket socket;
            socket.setProxy(QNetworkProxy::NoProxy);
            socket.connectToHost(u"127.0.0.1"_s, port);
            return socket.waitForConnected(100);
        };
        QVERIFY(ws.ssh().open(u"box"_s));
        const TabId tab = ws.manager().context().tab;
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"http_proxy=http://127.0.0.1:"_s + QString::number(port)));
        QTRY_VERIFY(listens());
        QCOMPARE(ws.server().logins(), 1);
        QVERIFY(ws.manager().closeTab(tab));
        QTRY_VERIFY(!listens());
    }

    void makesATunnelOnThePage()
    {
        SshWorkspace& ws = pageWorkspace();
        QTcpServer web; // What only the server is meant to reach.
        QVERIFY(web.listen(QHostAddress::LocalHost));
        QTcpServer free;
        QVERIFY(free.listen(QHostAddress::LocalHost));
        const quint16 port = free.serverPort();
        free.close();

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TunnelNew"_s);
        ws.fill(tab, u"TunnelName"_s, u"Panel"_s);
        ws.fill(tab, u"TunnelServer"_s, u"box"_s);
        ws.fill(tab, u"TunnelPort"_s, QString::number(port));
        ws.click(tab, u"TunnelApply"_s); // Without where it leads.
        auto* pageModel = ws.content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(pageModel);
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"hostPort"_s);
        QVERIFY(!pageModel->property("problem").toString().isEmpty());
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TunnelHostPort"_s)->hasActiveFocus());
        QVERIFY(ws.ssh().tunnels().store().tunnels().isEmpty());
        ws.fill(tab, u"TunnelHostPort"_s, QString::number(web.serverPort()));
        ws.click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TableRow/Panel"_s));

        // The actions column lies beyond the narrowed table when the inspector is open; scroll it into view.
        auto* list = itemNamed(ws.content(tab), u"TunnelsList"_s);
        QVERIFY(list);
        QMetaObject::invokeMethod(list, "showColumn", Q_ARG(int, 7));
        ws.click(tab, u"TunnelToggle"_s);
        ws.answer({});
        ws.answer(u"secret"_s);
        const QString id = ws.ssh().tunnels().store().tunnels().firstKey();
        QTRY_COMPARE(ws.ssh().tunnels().state(id).step, Tunnels::State::Step::Open);
        QTcpSocket browser;
        browser.setProxy(QNetworkProxy::NoProxy);
        browser.connectToHost(u"127.0.0.1"_s, port);
        QTRY_VERIFY(web.hasPendingConnections());

        // Edits stay in a draft until Apply, and renaming does not stop it.
        ws.fill(tab, u"TunnelName"_s, u"Metrics"_s);
        QVERIFY(itemNamed(ws.content(tab), u"TableRow/Panel"_s));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[id].name, u"Panel"_s);
        ws.click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TableRow/Metrics"_s));
        QCOMPARE(ws.ssh().tunnels().state(id).step, Tunnels::State::Step::Open);
        ws.click(tab, u"TunnelToggle"_s);
        QTRY_COMPARE(browser.state(), QAbstractSocket::UnconnectedState);

        ws.click(tab, u"TunnelDelete"_s);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = SshWorkspace::dialog(u"RemoveTunnelDialog"_s)));
        QTRY_VERIFY(question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(ws.ssh().tunnels().store().tunnels().isEmpty());
        QTRY_COMPARE(itemNamed(ws.content(tab), u"TunnelsList"_s)->property("count").toInt(), 0);
        QVERIFY(!itemNamed(ws.content(tab), u"TunnelSettings"_s)->isVisible()); // A change there would bring it back.
    }

    // Editing a tunnel modifies only a draft; Apply/Revert stay disabled until
    // edited, invalid Apply points out the offending field without touching the
    // running tunnel, and valid Apply updates the running tunnel.
    void tunnelEditsStayInDraftUntilApplied()
    {
        SshWorkspace& ws = pageWorkspace();
        QTcpServer web;
        QVERIFY(web.listen(QHostAddress::LocalHost));
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 firstPort = hold1.serverPort();
        const quint16 secondPort = hold2.serverPort();
        QVERIFY(firstPort != secondPort);
        hold1.close();

        QString error;
        Tunnel tunnel{.name = u"Web"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = firstPort, .route = {.host = u"127.0.0.1"_s, .port = web.serverPort()}}};
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Web"_s);
        auto* apply = itemNamed(ws.content(tab), u"TunnelApply"_s);
        auto* revert = itemNamed(ws.content(tab), u"TunnelRevert"_s);
        auto* pageModel = ws.content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(apply && revert && pageModel);
        QVERIFY(!apply->isEnabled() && !revert->isEnabled());

        // Start tunnel on firstPort.
        ws.click(tab, u"TunnelPanelToggle"_s);
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Editing port enables Apply/Revert but does not save or interrupt the running tunnel.
        ws.fill(tab, u"TunnelPort"_s, u"99999"_s);
        QTRY_VERIFY(apply->isEnabled() && revert->isEnabled());
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].forward.port, int(firstPort));
        QCOMPARE(ws.ssh().tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Applying an invalid port points out the port field and does not save.
        ws.click(tab, u"TunnelApply"_s);
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"port"_s);
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TunnelPort"_s)->hasActiveFocus());
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].forward.port, int(firstPort));
        QCOMPARE(ws.ssh().tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);

        // Reverting restores the saved port and disables both buttons.
        ws.click(tab, u"TunnelRevert"_s);
        QTRY_VERIFY(!apply->isEnabled() && !revert->isEnabled());
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelPort"_s)->property("text").toString(), QString::number(firstPort));

        // Applying a valid new port saves and moves the running tunnel onto secondPort, releasing firstPort.
        hold2.close();
        ws.fill(tab, u"TunnelPort"_s, QString::number(secondPort));
        QTRY_VERIFY(apply->isEnabled());
        ws.click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(!apply->isEnabled() && !revert->isEnabled());
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].forward.port, int(secondPort));
        QTRY_COMPARE(ws.ssh().tunnels().state(tunnel.id).step, Tunnels::State::Step::Open);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, firstPort));
        QTcpSocket probe;
        probe.setProxy(QNetworkProxy::NoProxy);
        probe.connectToHost(u"127.0.0.1"_s, secondPort);
        QTRY_VERIFY(web.hasPendingConnections());
        ws.ssh().tunnels().stop(tunnel.id);
    }

    // A newly created tunnel stays a draft until applied, and Cancel discards it.
    void newTunnelDraftCancelsWithoutSaving()
    {
        SshWorkspace& ws = pageWorkspace();
        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TunnelNew"_s);
        auto* apply = itemNamed(ws.content(tab), u"TunnelApply"_s);
        QVERIFY(apply && !apply->isEnabled());
        ws.fill(tab, u"TunnelName"_s, u"Temporary"_s);
        QTRY_VERIFY(apply->isEnabled());
        QVERIFY(ws.ssh().tunnels().store().tunnels().isEmpty());
        ws.click(tab, u"TunnelCancel"_s);
        QTRY_VERIFY(!itemNamed(ws.content(tab), u"TunnelSettings"_s)->isVisible());
        QVERIFY(ws.ssh().tunnels().store().tunnels().isEmpty());
    }

    // Switching tunnels or closing the tunnels page/window with unapplied edits
    // prompts Apply / Don't save / Cancel.
    void unsavedTunnelDraftPromptsOnSwitchAndClose()
    {
        SshWorkspace& ws = pageWorkspace();
        QString error;
        Tunnel first{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s),
                     .forward = {.port = 18081, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        Tunnel second{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = 18082, .route = {.host = u"127.0.0.1"_s, .port = 81}}};
        QVERIFY2(ws.ssh().tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(second, &error), qPrintable(error));

        const WindowId win = ws.windowId();
        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Alpha"_s);
        ws.fill(tab, u"TunnelName"_s, u"AlphaEdited"_s);

        // Switching to Beta: Cancel stays on Alpha with the draft intact.
        ws.click(tab, u"TableRow/Beta"_s);
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"AlphaEdited"_s);
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        // Switching to Beta: Don't save discards the draft and switches to Beta.
        ws.click(tab, u"TableRow/Beta"_s);
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogDiscard"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        QTRY_COMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"Beta"_s);
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        // Switching to Alpha with an invalid draft: Apply keeps Beta open and points out the field.
        ws.fill(tab, u"TunnelPort"_s, u"0"_s);
        ws.click(tab, u"TableRow/Alpha"_s);
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        auto* pageModel = ws.content(tab)->property("tunnels").value<QObject*>();
        QTRY_COMPARE(pageModel->property("problemField").toString(), u"port"_s);
        QCOMPARE(pageModel->property("selected").toString(), second.id);

        // Switching to Alpha with a valid draft: Apply saves Beta and switches to Alpha.
        ws.fill(tab, u"TunnelPort"_s, u"18092"_s);
        ws.click(tab, u"TableRow/Alpha"_s);
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        QTRY_COMPARE(pageModel->property("selected").toString(), first.id);
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[second.id].forward.port, 18092);

        // Closing the tab with a draft: Cancel keeps it open, Apply saves and closes it.
        // Keep a placeholder tab open so closing `tab` closes only the tab, not the last-tab window.
        const TabId keepWindowOpen = ws.manager().addTab(win, {u"Other"_s, u"other"_s, {}});
        QVERIFY(!keepWindowOpen.isNull());
        QVERIFY(ws.manager().activateTab(tab));
        ws.fill(tab, u"TunnelName"_s, u"AlphaSaved"_s);
        QVERIFY(!ws.manager().closeTab(tab));
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        QVERIFY(ws.manager().model().tab(tab));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].name, u"Alpha"_s);

        QVERIFY(!ws.manager().closeTab(tab));
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!ws.manager().model().tab(tab));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].name, u"AlphaSaved"_s);

        // Closing the window with a draft: Don't save discards and closes the window.
        const TabId tab2 = ws.manager().addTab(win, {u"Tunnels"_s, u"tunnels"_s, {}});
        QTRY_VERIFY(ws.content(tab2));
        ws.click(tab2, u"TableRow/AlphaSaved"_s);
        ws.fill(tab2, u"TunnelName"_s, u"Dropped"_s);
        QVERIFY(!ws.manager().requestCloseWindow(win));
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogDiscard"_s));
        QTRY_VERIFY(!ws.manager().model().window(win));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].name, u"AlphaSaved"_s);
    }

    // External tunnel file changes update an unmodified selection immediately,
    // while keeping an active draft untouched until reverted.
    void externalTunnelFileChangeRespectsDraft()
    {
        dropWorkspace_ = true;
        SshWorkspace& ws = pageWorkspace();
        QString error;
        Tunnel tunnel{.name = u"Initial"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = 18083, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Initial"_s);
        const auto writeFile = [&](const QByteArray& name, int port) {
            QFile file(ws.filePath(u"user/tunnels/%1.json"_s.arg(tunnel.id)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("{\"name\": \"" + name + "\", \"server\": \"box\", \"type\": \"local\", \"listen\": \""
                       + QByteArray::number(port) + "\", \"to\": \"127.0.0.1:80\"}");
        };

        // Without a draft, external changes flow straight into the inspector.
        writeFile("FromDisk", 18084);
        QTRY_COMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"FromDisk"_s);
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelPort"_s)->property("text").toString(), u"18084"_s);

        // With a draft, external changes do not overwrite the draft; Revert loads them.
        ws.fill(tab, u"TunnelName"_s, u"MyDraft"_s);
        writeFile("ExternalAgain", 18085);
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TableRow/ExternalAgain"_s));
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"MyDraft"_s);
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelPort"_s)->property("text").toString(), u"18084"_s);

        ws.click(tab, u"TunnelRevert"_s);
        QTRY_COMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"ExternalAgain"_s);
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelPort"_s)->property("text").toString(), u"18085"_s);
    }

    // Starting a tunnel with unapplied edits asks to apply first, while stopping
    // a running tunnel or starting another undrafted tunnel runs directly.
    void startingDraftedTunnelAsksToApplyFirst()
    {
        SshWorkspace& ws = pageWorkspace();
        QTcpServer holdOld, holdNew, holdOther;
        QVERIFY(holdOld.listen(QHostAddress::LocalHost));
        QVERIFY(holdNew.listen(QHostAddress::LocalHost));
        QVERIFY(holdOther.listen(QHostAddress::LocalHost));
        const quint16 oldPort = holdOld.serverPort();
        const quint16 newPort = holdNew.serverPort();
        const quint16 otherPort = holdOther.serverPort();
        QVERIFY(oldPort != newPort && oldPort != otherPort && newPort != otherPort);
        holdOld.close();
        QString error;
        Tunnel first{.name = u"Drafted"_s, .server = SessionCatalog::hostReference(u"box"_s),
                     .forward = {.port = oldPort}};
        Tunnel second{.name = u"Clean"_s, .server = SessionCatalog::hostReference(u"box"_s),
                      .forward = {.port = otherPort}};
        QVERIFY2(ws.ssh().tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(second, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Drafted"_s);

        // Start, then edit: stopping while drafted works directly without asking.
        ws.click(tab, u"TunnelPanelToggle"_s);
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(first.id).step, Tunnels::State::Step::Open);

        ws.fill(tab, u"TunnelPort"_s, QString::number(newPort));
        ws.click(tab, u"TunnelPanelToggle"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(first.id).step, Tunnels::State::Step::Stopped);
        QVERIFY(!SshWorkspace::dialog(u"ApplyTunnelDialog"_s));

        // Starting the drafted tunnel asks to apply first: Cancel leaves it stopped and unapplied.
        ws.click(tab, u"TunnelPanelToggle"_s);
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"ApplyTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"ApplyTunnelDialog"_s));
        QCOMPARE(ws.ssh().tunnels().state(first.id).step, Tunnels::State::Step::Stopped);
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].forward.port, int(oldPort));

        // Starting another tunnel without a draft runs immediately without asking.
        holdOther.close();
        auto* pageModel = ws.content(tab)->property("tunnels").value<QObject*>();
        QVERIFY(QMetaObject::invokeMethod(pageModel, "toggle", Q_ARG(QString, second.id)));
        QVERIFY(!SshWorkspace::dialog(u"ApplyTunnelDialog"_s));
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(second.id).step, Tunnels::State::Step::Open);
        ws.ssh().tunnels().stop(second.id);

        // Accepting ApplyTunnelDialog applies the draft and starts with the new port.
        holdNew.close();
        ws.click(tab, u"TunnelPanelToggle"_s);
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"ApplyTunnelDialog"_s)));
        clickItem(itemNamed(prompt->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"ApplyTunnelDialog"_s));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[first.id].forward.port, int(newPort));
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(first.id).step, Tunnels::State::Step::Open);
        QTRY_VERIFY(QTcpServer().listen(QHostAddress::LocalHost, oldPort));
        ws.ssh().tunnels().stop(first.id);
    }

    // Renaming a tunnel keeps its original server reference even when a session
    // and an OpenSSH host share the same display name.
    void renamingTunnelKeepsServerReferenceWhenNamesCollide()
    {
        SshWorkspace& ws = pageWorkspace();
        QString error;
        const QString sessionId = ws.ssh().catalog().sessions().add(
            u"box"_s, SshTarget{.host = u"other.example"_s, .port = 2222}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));

        const QString hostRef = SessionCatalog::hostReference(u"box"_s);
        Tunnel tunnel{.name = u"Portal"_s, .server = hostRef, .forward = {.port = 18080, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Portal"_s);
        ws.fill(tab, u"TunnelName"_s, u"Renamed"_s);
        ws.click(tab, u"TunnelApply"_s);
        QTRY_VERIFY(itemNamed(ws.content(tab), u"TableRow/Renamed"_s));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].server, hostRef);
    }

    // Prevents editing a tunnel after its target session was renamed (and another
    // took the old name) from silently rebinding to the wrong session, and fails
    // on "server" if the referenced session was deleted.
    void tunnelKeepsSessionIdAcrossRenameAndRejectsDeletedSession()
    {
        SshWorkspace& ws = pageWorkspace();
        QString error;
        AppSessionStore& store = ws.ssh().catalog().sessions();
        const QString idA = store.add(u"srv"_s, SshTarget{.host = u"a.example"_s, .port = 22}, &error);
        QVERIFY2(!idA.isEmpty(), qPrintable(error));
        const QString refA = SessionCatalog::reference(idA);
        Tunnel tunnel{.name = u"App"_s, .server = refA, .forward = {.port = 18210, .route = {.host = u"127.0.0.1"_s, .port = 80}}};
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        auto* tunnels = qobject_cast<TunnelsPage*>(ws.content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->edit(tunnel.id);

        // Rename session A to "srv-renamed" and create session B with old name "srv".
        const auto beforeA = store.sessions().value(idA);
        auto renamedA = beforeA;
        renamedA.name = u"srv-renamed"_s;
        QVERIFY2(store.update(beforeA, renamedA, &error), qPrintable(error));
        const QString idB = store.add(u"srv"_s, SshTarget{.host = u"b.example"_s, .port = 22}, &error);
        QVERIFY2(!idB.isEmpty(), qPrintable(error));

        tunnels->change(u"name"_s, u"AppRenamed"_s);
        QVERIFY(tunnels->apply());
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].server, refA);

        // Delete session A and create session C with name "srv-renamed": apply must fail on "server".
        QVERIFY2(store.remove(idA, &error), qPrintable(error));
        const QString idC = store.add(u"srv-renamed"_s, SshTarget{.host = u"c.example"_s, .port = 22}, &error);
        QVERIFY2(!idC.isEmpty(), qPrintable(error));

        tunnels->change(u"name"_s, u"AppAfterDelete"_s);
        QVERIFY(!tunnels->apply());
        QCOMPARE(tunnels->problemField(), u"server"_s);
        QVERIFY(!tunnels->problem().isEmpty());
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].server, refA);
    }

    // Prevents dirty tunnel drafts from being silently discarded or allowing tab
    // switches when no confirmation dialog can be presented.
    void unsavedTunnelDraftStaysWhenDialogCannotOpen()
    {
        SshWorkspace ws(shared_);
        ws.setHeadless();
        QString error;
        Tunnel first{.name = u"One"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18220}};
        Tunnel second{.name = u"Two"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18221}};
        QVERIFY2(ws.ssh().tunnels().store().save(first, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(second, &error), qPrintable(error));

        // A bare WindowManager has no QuickWorkspace presentation, so openDialog() returns 0.
        WindowManager bare;
        const WindowId bareWin = bare.createWindow();
        const TabId bareTab = bare.addTab(bareWin, {u"Tunnels"_s, u"tunnels"_s, {}});
        const PaneId barePane = bare.model().panes(bareTab).first();
        SharedTableState tableState(ws.filePath(u"state/bare-runtime.json"_s), u"tunnels"_s, u"name"_s, {u"name"_s}, u"name"_s);
        TunnelsPage page(bare, ws.ssh().tunnels(), ws.ssh().catalog(), tableState, barePane);

        page.edit(first.id);
        page.change(u"name"_s, u"UnsavedEdit"_s);
        QVERIFY(page.dirty());

        // Switching to another tunnel, creating, or leaving keeps the dirty draft intact.
        page.edit(second.id);
        QCOMPARE(page.selected(), first.id);
        QCOMPARE(page.draft().value(u"name"_s).toString(), u"UnsavedEdit"_s);
        QVERIFY(page.dirty());

        page.create();
        QCOMPARE(page.selected(), first.id);
        QCOMPARE(page.draft().value(u"name"_s).toString(), u"UnsavedEdit"_s);

        page.leave();
        QVERIFY(page.editing());
        QCOMPARE(page.selected(), first.id);
        QVERIFY(page.dirty());

        bool proceeded = false;
        QVERIFY(!page.askToLeave([&] { proceeded = true; }));
        QVERIFY(!proceeded);
        QVERIFY(page.dirty());
    }

    // Prevents clearing the proxy password field from silently regenerating a
    // random password, and prevents secret-store read errors from inventing one.
    void clearingProxySecretStaysEmptyAndReadErrorFailsWithoutGenerating()
    {
        SshWorkspace& ws = pageWorkspace();
        QString error;
        Tunnel proxy{.name = u"Proxy"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18230}, .password = true};
        proxy.forward.route.toThisComputer = true;
        QVERIFY2(ws.ssh().tunnels().save(proxy, u"keep-secret"_s, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        auto* tunnels = qobject_cast<TunnelsPage*>(ws.content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->edit(proxy.id);
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), u"keep-secret"_s);

        // Clearing secret keeps it empty and fails validation on Apply without touching saved password.
        tunnels->change(u"secret"_s, QString());
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), QString());
        QVERIFY(tunnels->dirty());
        QVERIFY(!tunnels->apply());
        QCOMPARE(tunnels->problemField(), u"secret"_s);
        QCOMPARE(ws.ssh().tunnels().existingPassword(proxy.id, &error), u"keep-secret"_s);

        // Turning password off and back on repopulates the existing secret.
        tunnels->change(u"password"_s, false);
        tunnels->change(u"password"_s, true);
        QCOMPARE(tunnels->draft().value(u"secret"_s).toString(), u"keep-secret"_s);

        // Secret-store read error reports the error instead of generating a replacement password.
        class FailingReadSecrets final : public SecretStore {
        public:
            std::optional<QString> read(const QString&, QString* err) const override
            {
                if (err) *err = u"Keychain locked."_s;
                return std::nullopt;
            }
            QStringList list(const QString&, QString*) const override { return {}; }
            bool write(const QString&, const QString&, QString*) override { return true; }
            void remove(const QString&) override {}
        };
        Tunnels isolated(ws.filePath(u"user-failread"_s), std::make_unique<FailingReadSecrets>(), {});
        Tunnel plain{.name = u"NoPass"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18231}, .password = false};
        plain.forward.route.toThisComputer = true;
        QVERIFY2(isolated.store().save(plain, &error), qPrintable(error));
        SharedTableState state(ws.filePath(u"state/failread.json"_s), u"tunnels"_s, u"name"_s, {u"name"_s}, u"name"_s);
        TunnelsPage isolatedPage(ws.manager(), isolated, ws.ssh().catalog(), state);
        isolatedPage.edit(plain.id);
        isolatedPage.change(u"password"_s, true);
        QCOMPARE(isolatedPage.draft().value(u"secret"_s).toString(), QString());
        QVERIFY(isolatedPage.problem().contains(u"Keychain locked"_s));
    }

    // Prevents sorting tunnels by dynamic columns (status/connections) from
    // going stale when a tunnel starts or stops.
    void tunnelsTableResortsWhenStatusChanges()
    {
        SshWorkspace& ws = pageWorkspace();
        QTcpServer hold1, hold2;
        QVERIFY(hold1.listen(QHostAddress::LocalHost));
        QVERIFY(hold2.listen(QHostAddress::LocalHost));
        const quint16 port1 = hold1.serverPort();
        const quint16 port2 = hold2.serverPort();
        QVERIFY(port1 != port2);
        hold1.close();
        hold2.close();

        QString error;
        Tunnel alpha{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = port1}};
        Tunnel beta{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = port2}};
        QVERIFY2(ws.ssh().tunnels().store().save(alpha, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(beta, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        auto* tunnels = qobject_cast<TunnelsPage*>(ws.content(tab)->property("tunnels").value<QObject*>());
        QVERIFY(tunnels);
        tunnels->sortBy(u"status"_s, false);
        QCOMPARE(tunnels->idOf(0), alpha.id); // Both stopped; tiebreaker by name.

        // Starting Beta changes its status text ("Open" / traffic) and moves it ahead of Stopped Alpha.
        tunnels->toggle(beta.id);
        ws.answer({});
        ws.answer(u"secret"_s);
        QTRY_COMPARE(ws.ssh().tunnels().state(beta.id).step, Tunnels::State::Step::Open);
        QTRY_COMPARE(tunnels->idOf(0), beta.id);

        tunnels->toggle(beta.id);
        QTRY_COMPARE(ws.ssh().tunnels().state(beta.id).step, Tunnels::State::Step::Stopped);
        QTRY_COMPARE(tunnels->idOf(0), alpha.id);
    }

    // Prevents right-clicking a different tunnel while another tunnel has an
    // unapplied draft from opening the row menu for the old tunnel.
    void rightClickOtherTunnelWithDraftAsksWithoutOpeningMenu()
    {
        SshWorkspace& ws = pageWorkspace();
        QString error;
        Tunnel alpha{.name = u"Alpha"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18240}};
        Tunnel beta{.name = u"Beta"_s, .server = SessionCatalog::hostReference(u"box"_s), .forward = {.port = 18241}};
        QVERIFY2(ws.ssh().tunnels().store().save(alpha, &error), qPrintable(error));
        QVERIFY2(ws.ssh().tunnels().store().save(beta, &error), qPrintable(error));

        const TabId tab = openTunnelsTab();
        ws.click(tab, u"TableRow/Alpha"_s);
        ws.fill(tab, u"TunnelName"_s, u"AlphaDirty"_s);

        auto* view = ws.view();
        QQuickItem* betaRow = itemNamed(ws.content(tab), u"TableRow/Beta"_s);
        auto* rowMenu = itemNamed(ws.content(tab), u"TunnelsList"_s)->findChild<QObject*>(u"TunnelsRowMenu"_s);
        QVERIFY(view && betaRow && rowMenu && QQuickTest::qWaitForPolish(view));

        QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, betaRow->mapToScene(betaRow->boundingRect().center()).toPoint());
        QQuickWindow* prompt = nullptr;
        QTRY_VERIFY((prompt = SshWorkspace::dialog(u"UnsavedTunnelDialog"_s)));
        QVERIFY(!rowMenu->property("opened").toBool());
        // Neither the row menu nor a fallback pane context menu may open alongside the dialog.
        for (auto* w : QGuiApplication::topLevelWindows())
            QVERIFY(!(w->isVisible() && w->type() == Qt::Popup));

        clickItem(itemNamed(prompt->contentItem(), u"DialogCancel"_s));
        QTRY_VERIFY(!SshWorkspace::dialog(u"UnsavedTunnelDialog"_s));
        QVERIFY(!rowMenu->property("opened").toBool());
        QCOMPARE(itemNamed(ws.content(tab), u"TunnelName"_s)->property("text").toString(), u"AlphaDirty"_s);
    }

private:
    SshWorkspace& pageWorkspace()
    {
        if (!ws_)
            ws_ = std::make_unique<SshWorkspace>(shared_);
        return *ws_;
    }

    TabId openTunnelsTab()
    {
        SshWorkspace& ws = pageWorkspace();
        if (tunnelsTab_.isNull() || !ws.manager().model().tab(tunnelsTab_)) {
            tunnelsTab_ = ws.manager().addTab(ws.windowId(), {u"Tunnels"_s, u"tunnels"_s, {}});
            [&] { QTRY_VERIFY(ws.content(tunnelsTab_)); }();
        } else {
            ws.manager().activateTab(tunnelsTab_);
        }
        return tunnelsTab_;
    }

    SharedSshServer shared_;
    std::unique_ptr<SshWorkspace> ws_;
    TabId tunnelsTab_;
    bool dropWorkspace_ = false;
};

QTEST_MAIN(TunnelsPageTest)
#include "tunnels_page_test.moc"
