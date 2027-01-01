// SPDX-License-Identifier: MIT
// Session creation, editing, import, OpenSSH host rename/protection/details,
// and per-content settings editing. Nothing here may copy: the clipboard is
// the user's.
#include "ssh_workspace.hpp"

#include "agent_control.hpp"
#include "session_dialog.hpp"
#include "sessions/session_tree.hpp"
#include "sessions_page.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUuid>
#include <functional>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class SessionEditingTest : public QObject {
    Q_OBJECT

private slots:
    void cleanupTestCase() { shared_.shutdown(); }

    // A host can be changed once the user allows it, and what is open follows.
    void renamesAHost()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        ws.click(listTab, u"Session-box"_s);
        QVERIFY(!ws.manager().execute(u"sessions.renameHost"_s));
        QTest::keyClick(ws.view(), Qt::Key_Return);
        const PaneId pane = ws.manager().context().pane;
        QCOMPARE(SshSetup::serverOf(ws.manager().paneOptions(pane)), SessionCatalog::hostReference(u"box"_s));
        // It asks sooner or later, and brings its tab to the front for that.
        QTRY_VERIFY(SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QTest::keyClick(SshWorkspace::dialog(u"SshQuestionDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SshQuestionDialog"_s));
        QString error;
        Tunnel tunnel{.name = u"T"_s, .server = SessionCatalog::hostReference(u"me@box"_s), .forward = {.port = 1}};
        QVERIFY2(ws.ssh().tunnels().store().save(tunnel, &error), qPrintable(error));

        QVERIFY(ws.manager().settings().setValue(u"ssh.config.allowEditing"_s, true));
        QVERIFY(ws.manager().settings().setValue(u"ssh.config.confirmWrites"_s, false));
        ws.manager().activateTab(listTab);
        ws.click(listTab, u"Session-box"_s);
        QVERIFY(ws.manager().execute(u"sessions.renameHost"_s));
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = SshWorkspace::dialog(u"RenameHostDialog"_s)) && question->activeFocusItem());
        type(question, u"crate"_s);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().hosts().names(), QStringList(u"crate"_s));
        QCOMPARE(SshSetup::serverOf(ws.manager().paneOptions(pane)), SessionCatalog::hostReference(u"crate"_s));
        QCOMPARE(ws.ssh().tunnels().store().tunnels()[tunnel.id].server, SessionCatalog::hostReference(u"me@crate"_s));
    }

    // Made, opened and deleted on the page.
    void aSessionOfTheUsersOwn()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        ws.click(listTab, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto enter = [&](const QString& field, const QString& text) {
            auto* target = itemNamed(editor->contentItem(), field);
            auto* within = target->property("editor").value<QQuickItem*>(); // Of several lines.
            (within ? within : target)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Mine"_s);
        enter(u"host"_s, u"127.0.0.1"_s);
        enter(u"port"_s, QString::number(ws.server().port()));
        enter(u"options"_s, u"HostName other"_s);
        QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(SshWorkspace::dialog(u"SessionDialog"_s)); // That has a field of its own.
        QVERIFY(itemNamed(editor->contentItem(), u"DialogProblem"_s)->property("text").toString().contains(u"HostName"_s));
        QTest::keyClick(editor, Qt::Key_A, Qt::ControlModifier);
        type(editor, u"SetEnv A=1"_s);
        enter(u"user"_s, u"me"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().sessions().sessions().size(), 1);

        ws.click(listTab, u"Session-Mine"_s);
        QTest::keyClick(ws.view(), Qt::Key_Return);
        ws.answer({});
        ws.answer(u"secret"_s);
        const TabId tab = ws.manager().context().tab;
        QCOMPARE(ws.manager().model().tab(tab)->title, u"Mine"_s);
        QTRY_VERIFY(ws.text(tab).contains(u"size "_s));

        ws.manager().activateTab(listTab);
        ws.click(listTab, u"Session-Mine"_s);
        QVERIFY(ws.manager().execute(u"sessions.delete"_s));
        QVERIFY(ws.ssh().catalog().sessions().sessions().isEmpty());
        QCOMPARE(ws.manager().model().tab(tab)->title, u"Mine"_s); // What is open stays.
        QVERIFY(ws.terminal(tab)->session().running());
    }

    void sessionDialogTogglesX11Forwarding()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        ws.click(listTab, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"GuiBox"_s);
        enter(u"host"_s, u"127.0.0.1"_s);
        QQuickItem* x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->isVisible() && !x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().sessions().sessions().size(), 1);
        QCOMPARE(ws.ssh().catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"yes"_s});

        // Reopen: checkbox reflects ForwardX11 yes without duplicating it in the free-form options box.
        ws.click(listTab, u"Session-GuiBox"_s);
        QVERIFY(ws.manager().execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        auto* optionsEditor = field(u"options"_s)->property("editor").value<QQuickItem*>();
        QVERIFY(optionsEditor && !optionsEditor->property("text").toString().contains(u"ForwardX11"_s));

        // Unchecking removes ForwardX11.
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(!ws.ssh().catalog().sessions().sessions().first().options.contains(u"ForwardX11"_s));

        // Inherited Host * ForwardX11 yes: checkbox starts checked; unchecking writes ForwardX11 no and hides it from options.
        ws.configure("Host *\n  ForwardX11 yes\n");
        ws.click(listTab, u"Session-GuiBox"_s);
        QVERIFY(ws.manager().execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"no"_s});

        // Reopen with explicit ForwardX11 no: stays hidden from options box and preserved when untouched.
        ws.click(listTab, u"Session-GuiBox"_s);
        QVERIFY(ws.manager().execute(u"sessions.edit"_s));
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        x11 = field(u"forwardX11"_s);
        QVERIFY(x11 && !x11->property("checked").toBool());
        optionsEditor = field(u"options"_s)->property("editor").value<QQuickItem*>();
        QVERIFY(optionsEditor && !optionsEditor->property("text").toString().contains(u"ForwardX11"_s));
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SessionDialog"_s));
        QCOMPARE(ws.ssh().catalog().sessions().sessions().first().options.value(u"ForwardX11"_s).toArray(), QJsonArray{u"no"_s});
    }

    // From the dialog to what the other side gets of it.
    void aTelnetSessionOfTheUsersOwn()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        ws.click(listTab, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Switch"_s);
        field(u"kind"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_T);
        QTRY_VERIFY(!field(u"user"_s)->isVisible());
        enter(u"host"_s, u"127.0.0.1"_s);
        enter(u"port"_s, QString::number(device.serverPort()));
        field(u"encoding"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_G);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().sessions().sessions().size(), 1);

        ws.click(listTab, u"Session-Switch"_s);
        QTest::keyClick(ws.view(), Qt::Key_Return);
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        line->write("\xc4\xe3\xba\xc3>"); // GB18030.
        QTRY_VERIFY(ws.text(tab).contains(u"你好>"_s));
        QVERIFY(ws.manager().execute(u"terminal.sendBreak"_s));
        QTRY_COMPARE(line->peek(100), "\xff\xf3"_ba);
        QVERIFY(!ws.manager().execute(u"terminal.files"_s)); // Only SSH has some.
    }

    void aRawSessionOfTheUsersOwn()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QTcpServer device;
        device.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(device.listen(QHostAddress::LocalHost));
        ws.click(listTab, u"SessionsNew"_s);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        const auto field = [&](const QString& name) { return itemNamed(editor->contentItem(), name); };
        const auto enter = [&](const QString& name, const QString& text) {
            field(name)->forceActiveFocus();
            type(editor, text);
        };
        enter(u"name"_s, u"Device"_s);
        field(u"kind"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_R);
        QTRY_VERIFY(!field(u"user"_s)->isVisible());
        enter(u"host"_s, u"127.0.0.1"_s);
        QVERIFY(!field(u"DialogAccept"_s)->isEnabled());
        enter(u"port"_s, QString::number(device.serverPort()));
        QTRY_VERIFY(field(u"DialogAccept"_s)->isEnabled());
        field(u"localEcho"_s)->forceActiveFocus();
        QTest::keyClick(editor, Qt::Key_Space);
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().sessions().sessions().size(), 1);

        ws.click(listTab, u"Session-Device"_s);
        auto* view = ws.view();
        QTest::keyClick(view, Qt::Key_Return);
        const TabId tab = ws.manager().context().tab;
        QTRY_VERIFY(device.hasPendingConnections());
        QTcpSocket* line = device.nextPendingConnection();
        QVERIFY(!ws.manager().execute(u"terminal.sendBreak"_s));
        QVERIFY(!ws.manager().execute(u"terminal.files"_s));
        line->write("\xff\xfb\x01ready>");
        QTRY_VERIFY(ws.text(tab).contains(u"ready>"_s));
        for (const QChar c : u"hi\r"_s)
            QTest::keyClick(view, c.toLatin1());
        QTRY_VERIFY(ws.text(tab).contains(u"ready>hi"_s));
        QTRY_COMPARE(line->peek(100), "hi\r"_ba);
    }

    void takesSessionsFromOtherPrograms()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QFile file(ws.filePath(u"exported.mxtsessions"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[Bookmarks]\nSubRep=\nImgNum=42\nfiles=#140#7%host\n[Bookmarks_1]\nSubRep=Work\nImgNum=41\n"
                   "db=#109#0%db.example%22%me%%-1%-1%%%%%0%0%0%%%-1%0%0%0%%1080%%0%0%1#MobaFont%10\n");
        file.close();
        ws.manager().activateTab(listTab);
        QVERIFY(ws.manager().execute(u"sessions.import"_s));
        QTRY_VERIFY(picker(u"ImportPicker"_s));
        type(picker(u"ImportPicker"_s), u"moba"_s);
        QTest::keyClick(picker(u"ImportPicker"_s), Qt::Key_Return);
        QTRY_VERIFY(SshWorkspace::dialog(u"ImportDialog"_s) && SshWorkspace::dialog(u"ImportDialog"_s)->activeFocusItem());
        QTest::keyClick(SshWorkspace::dialog(u"ImportDialog"_s), Qt::Key_A, Qt::ControlModifier);
        type(SshWorkspace::dialog(u"ImportDialog"_s), file.fileName());
        QTest::keyClick(SshWorkspace::dialog(u"ImportDialog"_s), Qt::Key_Return);
        QTRY_VERIFY(SshWorkspace::dialog(u"ImportedDialog"_s));
        QTest::keyClick(SshWorkspace::dialog(u"ImportedDialog"_s), Qt::Key_Return);
        const auto& store = ws.ssh().catalog().sessions();
        QCOMPARE(store.sessions().size(), 1);
        QCOMPARE(session_target::text(store.sessions().first().target), u"me@db.example:22"_s);
        QCOMPARE(session_tree::names(store.tree(), session_tree::find(store.tree(), store.sessions().firstKey()).first(2)),
                 QStringList({u"MobaXterm"_s, u"Work"_s}));
    }

    // Prevents protected SSH config hosts from appearing editable in SessionsPage.
    void protectedHostShowsAsReadOnlyInSessionsList()
    {
        SshWorkspace ws(shared_);
        QVERIFY(QDir(ws.path()).mkpath(u"managed"_s));
        QFile included(ws.filePath(u"managed/hosts"_s));
        QVERIFY(included.open(QIODevice::WriteOnly));
        included.write("Host locked\n  HostName 127.0.0.1\n");
        included.close();
        ws.configure("Include managed/*\nHost box\n  HostName 127.0.0.1\n");
        const TabId listTab = ws.list();
        const WindowId win = ws.windowId();
        QVERIFY(ws.manager().settings().setValue(u"ssh.config.allowEditing"_s, true));
        QVERIFY(ws.manager().settings().setValue(u"ssh.config.protectedFiles"_s, QJsonArray{ws.filePath(u"managed/*"_s)}));

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"locked"_s) >= 0 && !page->data(page->index(rowOf(u"locked"_s)), Qt::UserRole + 2).toString().isEmpty());
        QVERIFY(page->data(page->index(rowOf(u"box"_s)), Qt::UserRole + 2).toString().isEmpty());

        const auto enabled = [&](const QString& id) {
            const Command* cmd = ws.manager().commands().find(id);
            return cmd && (!cmd->enabled || cmd->enabled(ws.manager().context(win)));
        };
        page->setCurrent(rowOf(u"locked"_s));
        QVERIFY(!enabled(u"sessions.edit"_s));
        QVERIFY(!enabled(u"sessions.renameHost"_s));
        QVERIFY(!enabled(u"sessions.delete"_s));

        page->setCurrent(rowOf(u"box"_s));
        QVERIFY(enabled(u"sessions.edit"_s));
        QVERIFY(enabled(u"sessions.renameHost"_s));
        QVERIFY(enabled(u"sessions.delete"_s));
    }

    // Prevents special SSH config aliases (leading '-', ':', '@') from crashing
    // list refresh, Quick Connect, or Copy, or writing overrides onto another host.
    void specialSshAliasesWorkSafelyFromSessionsList()
    {
        SshWorkspace ws(shared_);
        ws.configure("Host -weird\n  HostName 10.9.8.7\n"
                     "Host box\n  HostName 127.0.0.1\n"
                     "Host box:2222\n  HostName 10.0.0.2\n");
        const TabId listTab = ws.list();
        QTRY_COMPARE(ws.ssh().catalog().hosts().names(), (QStringList{u"-weird"_s, u"box"_s, u"box:2222"_s}));

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"-weird"_s) >= 0 && rowOf(u"box"_s) >= 0 && rowOf(u"box:2222"_s) >= 0);

        // Quick Connect opens cleanly when -weird is in the catalog.
        QVERIFY(ws.manager().execute(u"ssh.connect"_s));
        QTRY_VERIFY(picker(u"ConnectPicker"_s));
        QTest::keyClick(picker(u"ConnectPicker"_s), Qt::Key_Escape);
        QTRY_VERIFY(!picker(u"ConnectPicker"_s));

        // Details, Copy (reports status without crashing), and Settings work on -weird.
        page->setCurrent(rowOf(u"-weird"_s));
        QVERIFY(ws.manager().execute(u"sessions.hostDetails"_s));
        QQuickWindow* details = nullptr;
        QTRY_VERIFY((details = SshWorkspace::dialog(u"HostDetailsDialog"_s)));
        QCOMPARE(itemNamed(details->contentItem(), u"alias"_s)->property("text").toString(), u"-weird"_s);
        QTest::keyClick(details, Qt::Key_Escape);
        QTRY_VERIFY(!SshWorkspace::dialog(u"HostDetailsDialog"_s));

        QVERIFY(ws.manager().execute(u"sessions.copy"_s));
        QVERIFY(!SshWorkspace::dialog(u"SessionDialog"_s));
        const auto* win = ws.view();
        QTRY_VERIFY(itemNamed(win->contentItem(), u"StatusPart/message"_s)->property("text").toString().contains(u"-weird"_s));

        QVERIFY(ws.manager().execute(u"sessions.settings"_s));
        const TabId weirdSettings = ws.manager().context().tab;
        QQuickItem* settingsView = nullptr;
        QTRY_VERIFY((settingsView = ws.content(weirdSettings)) && settingsView->objectName() == u"ContentSettingsPage"_s);
        QQuickItem* titleControl = nullptr;
        QTRY_VERIFY((titleControl = itemNamed(settingsView, u"SettingControl/terminal.tabTitle"_s)));
        clickItem(titleControl);
        QTRY_VERIFY(titleControl->hasActiveFocus());
        QTest::keyClick(ws.view(), Qt::Key_A, Qt::ControlModifier);
        type(ws.view(), u"Weird ${profile}"_s);
        QTest::keyClick(ws.view(), Qt::Key_Return);
        QTRY_COMPARE(ws.ssh().catalog().hostSettings(u"-weird"_s).value(u"terminal.tabTitle"_s).toString(), u"Weird ${profile}"_s);
        QVERIFY(ws.manager().closeTab(weirdSettings));

        // Favoriting and coloring box:2222 updates only box:2222 and leaves box untouched.
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"box:2222"_s));
        QVERIFY(ws.manager().execute(u"sessions.favorite"_s));
        QVERIFY(ws.manager().execute(u"sessions.color"_s, {{u"color"_s, u"red"_s}}));
        QTRY_VERIFY(ws.ssh().catalog().hostFavorite(u"box:2222"_s));
        QCOMPARE(ws.ssh().catalog().hostColor(u"box:2222"_s), u"red"_s);
        QVERIFY(!ws.ssh().catalog().hostFavorite(u"box"_s));
        QCOMPARE(ws.ssh().catalog().hostColor(u"box"_s), QString());
    }

    // Prevents per-content settings editing from breaking across app sessions,
    // read-only SSH config hosts, and local terminal profiles, or failing on
    // manual default-restore, context-menu reset, protocol change, hidden local
    // live updates, or external file conflict.
    void editsPerContentSettingsForSessionHostAndLocalInSharedPage()
    {
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        SshWorkspace ws(shared_);
        ws.configure("Host box\n  HostName 127.0.0.1\n  Port " + QByteArray::number(silent.serverPort()) + "\n");
        const TabId listTab = ws.list();
        QTRY_VERIFY(ws.ssh().catalog().hosts().names().contains(u"box"_s));
        QVERIFY(!ws.manager().settings().value(u"ssh.config.allowEditing"_s).toBool());

        QString error;
        const QString sessionId = ws.ssh().catalog().sessions().add(u"Web"_s, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error);
        QVERIFY2(!sessionId.isEmpty(), qPrintable(error));
        ws.terminals().profiles().setExtraDetected({{u"cmd"_s, u"Command Prompt"_s, u"cmd.exe"_s}});

        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        const auto rowOf = [&](const QString& name) {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == name)
                    return i;
            }
            return -1;
        };
        QTRY_VERIFY(rowOf(u"Web"_s) >= 0 && rowOf(u"box"_s) >= 0 && rowOf(u"Command Prompt"_s) >= 0);

        // Open a terminal for session Web first to verify live application of settings.
        QVERIFY(ws.ssh().open(SessionCatalog::reference(sessionId)));
        const TabId webTerminalTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.terminal(webTerminalTab));

        const QString globalTitle = ws.manager().settings().value(u"terminal.tabTitle"_s).toString();
        const auto editTabTitleAndReset = [&](const QString& rowName, const QString& newTitle,
                                              const std::function<QJsonObject()>& readStored,
                                              bool expectSshPage, TabId* outTab = nullptr) {
            QVERIFY(ws.manager().activateTab(listTab));
            page->setCurrent(rowOf(rowName));
            QVERIFY(ws.manager().execute(u"sessions.settings"_s));
            const TabId settingsTab = ws.manager().context().tab;
            if (outTab)
                *outTab = settingsTab;
            QVERIFY(settingsTab != listTab);
            QQuickItem* settingsView = nullptr;
            QTRY_VERIFY((settingsView = ws.content(settingsTab)) && settingsView->width() > 0 && settingsView->height() > 0);
            QCOMPARE(settingsView->objectName(), u"ContentSettingsPage"_s);
            QVERIFY(QQuickTest::qWaitForPolish(ws.view()));
            QTRY_VERIFY(itemNamed(settingsView, u"SettingsPage/terminal"_s));
            QCOMPARE(itemNamed(settingsView, u"SettingsPage/ssh"_s) != nullptr, expectSshPage);

            // Re-running sessions.settings focuses the same tab instead of duplicating it.
            const int tabsBefore = ws.manager().model().tabs().size();
            QVERIFY(ws.manager().activateTab(listTab));
            page->setCurrent(rowOf(rowName));
            QVERIFY(ws.manager().execute(u"sessions.settings"_s));
            QCOMPARE(ws.manager().context().tab, settingsTab);
            QCOMPARE(ws.manager().model().tabs().size(), tabsBefore);

            QObject* settingsModel = settingsView->property("page").value<QObject*>();
            QVERIFY(settingsModel);
            QQuickItem* titleControl = nullptr;
            QTRY_VERIFY((titleControl = itemNamed(settingsView, u"SettingControl/terminal.tabTitle"_s)));
            QQuickWindow* view = ws.view();
            const auto setTitleField = [&](const QString& text) {
                clickItem(titleControl);
                QTRY_VERIFY(titleControl->hasActiveFocus());
                QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
                type(view, text);
                QTest::keyClick(view, Qt::Key_Return);
            };
            int settingIndex = -1;
            const QVariantList sections = settingsModel->property("sections").toList();
            for (const QVariant& secVar : sections) {
                for (const QVariant& itemVar : secVar.toMap().value(u"settings"_s).toList()) {
                    const QVariantMap item = itemVar.toMap();
                    if (item.value(u"id"_s).toString() == u"terminal.tabTitle"_s)
                        settingIndex = item.value(u"setting"_s).toInt();
                }
            }
            QVERIFY(settingIndex >= 0);

            // 1. Set override, then manually type the global value back -> override disappears.
            setTitleField(newTitle);
            QTRY_COMPARE(readStored().value(u"terminal.tabTitle"_s).toString(), newTitle);
            bool isDefault = true;
            QVERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)));
            QVERIFY(!isDefault);
            if (rowName == u"Web"_s)
                QTRY_COMPARE(ws.manager().model().tab(webTerminalTab)->title, u"Custom Web"_s);

            setTitleField(globalTitle);
            QTRY_VERIFY(!readStored().contains(u"terminal.tabTitle"_s));
            QTRY_VERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)) && isDefault);

            // 2. Set override again, then reset via the real SettingMenu ("Reset to Default").
            setTitleField(newTitle);
            QTRY_COMPARE(readStored().value(u"terminal.tabTitle"_s).toString(), newTitle);
            auto* rowItem = itemNamed(settingsView, u"SettingRow/terminal.tabTitle"_s);
            auto* menu = settingsView->findChild<QObject*>(u"SettingMenu"_s);
            QVERIFY(rowItem && menu);
            QVERIFY(QQuickTest::qWaitForPolish(view));
            const QPoint at = rowItem->mapToScene(QPointF(30, rowItem->height() / 2)).toPoint();
            QTest::mouseClick(view, Qt::RightButton, Qt::NoModifier, at);
            QTRY_VERIFY(menu->property("opened").toBool());
            QQuickItem* resetEntry = nullptr;
            QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, resetEntry), Q_ARG(int, 0)) && resetEntry);
            QVERIFY(resetEntry->isEnabled());
            QTRY_VERIFY(resetEntry->window() && QQuickTest::qWaitForPolish(resetEntry->window()));
            QTest::mouseClick(resetEntry->window(), Qt::LeftButton, Qt::NoModifier,
                              resetEntry->mapToScene(resetEntry->boundingRect().center()).toPoint());
            QTRY_VERIFY(!menu->property("visible").toBool());
            view->requestActivate();
            QTRY_VERIFY(!readStored().contains(u"terminal.tabTitle"_s));
            QTRY_VERIFY(QMetaObject::invokeMethod(settingsModel, "isDefault", Q_RETURN_ARG(bool, isDefault), Q_ARG(int, settingIndex)) && isDefault);
            if (rowName == u"Web"_s)
                QTRY_COMPARE(ws.manager().model().tab(webTerminalTab)->title, u"Web"_s);
        };

        TabId webSettingsTab;
        editTabTitleAndReset(u"Web"_s, u"Custom ${profile}"_s,
                             [&] { return ws.ssh().catalog().sessions().sessions().value(sessionId).settings; }, true, &webSettingsTab);
        QVERIFY(!webSettingsTab.isNull());
        // Works on SSH config host even while ssh.config.allowEditing is false.
        editTabTitleAndReset(u"box"_s, u"Box ${profile}"_s,
                             [&] { return ws.ssh().catalog().hostSettings(u"box"_s); }, true);
        // Works on local terminal profile and omits SSH-only settings.
        editTabTitleAndReset(u"Command Prompt"_s, u"Local ${profile}"_s,
                             [&] { return ws.terminals().profiles().find(u"cmd"_s)->settings; }, false);

        // Switching session Web's protocol while its settings tab is open updates visible categories.
        QVERIFY(ws.manager().activateTab(webSettingsTab));
        QQuickItem* webSettingsView = nullptr;
        QTRY_VERIFY((webSettingsView = ws.content(webSettingsTab)) && webSettingsView->window() && webSettingsView->width() > 0);
        QVERIFY(itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
        {
            AppSessionStore& store = ws.ssh().catalog().sessions();
            const auto before = store.sessions().value(sessionId);
            QVERIFY2(store.update(before, before.name, SerialTarget{.port = u"COM9"_s}, &error), qPrintable(error));
            QTRY_VERIFY(!itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
            const auto asSerial = store.sessions().value(sessionId);
            QVERIFY2(store.update(asSerial, asSerial.name, SshTarget{.host = u"127.0.0.1"_s, .port = silent.serverPort()}, &error),
                     qPrintable(error));
            QTRY_VERIFY(itemNamed(webSettingsView, u"SettingsPage/ssh"_s));
        }

        // External file modification before saving a setting in the page rejects overwrite and reports status.
        {
            QQuickItem* titleControl = nullptr;
            QTRY_VERIFY((titleControl = itemNamed(webSettingsView, u"SettingControl/terminal.tabTitle"_s)) && titleControl->window());
            QQuickWindow* view = ws.view();
            clickItem(titleControl);
            QTRY_VERIFY(titleControl->hasActiveFocus());
            QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
            type(view, u"Conflict ${profile}"_s);
            QFile sessionFile(ws.filePath(u"user/sessions/items/%1.json"_s.arg(sessionId)));
            const QByteArray externalBytes = R"({"name":"WebExternal","host":"127.0.0.1"})";
            QVERIFY(sessionFile.open(QIODevice::WriteOnly));
            QCOMPARE(sessionFile.write(externalBytes), externalBytes.size());
            sessionFile.close();
            QTest::keyClick(view, Qt::Key_Return);
            QTRY_VERIFY(!itemNamed(view->contentItem(), u"StatusPart/message"_s)->property("text").toString().isEmpty());
            QVERIFY(sessionFile.open(QIODevice::ReadOnly));
            QCOMPARE(sessionFile.readAll(), externalBytes);
        }

        // Editing a hidden local profile from its open terminal tab updates the live tab title.
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(ws.manager().execute(u"sessions.openLocal"_s));
        const TabId cmdTab = ws.manager().context().tab;
        QTRY_VERIFY(ws.terminal(cmdTab));
        QVERIFY(ws.manager().activateTab(listTab));
        page->setCurrent(rowOf(u"Command Prompt"_s));
        QVERIFY(ws.manager().execute(u"sessions.hideLocal"_s));
        QTRY_COMPARE(rowOf(u"Command Prompt"_s), -1);

        QVERIFY(ws.manager().activateTab(cmdTab));
        QVERIFY(ws.manager().execute(u"terminal.profileSettings"_s));
        const TabId hiddenSettingsTab = ws.manager().context().tab;
        QQuickItem* hiddenSettingsView = nullptr;
        QTRY_VERIFY((hiddenSettingsView = ws.content(hiddenSettingsTab)) && hiddenSettingsView->window()
                    && hiddenSettingsView->width() > 0 && hiddenSettingsView->objectName() == u"ContentSettingsPage"_s);
        QQuickItem* hiddenTitle = nullptr;
        QTRY_VERIFY((hiddenTitle = itemNamed(hiddenSettingsView, u"SettingControl/terminal.tabTitle"_s)) && hiddenTitle->window());
        clickItem(hiddenTitle);
        QTRY_VERIFY(hiddenTitle->hasActiveFocus());
        QTest::keyClick(ws.view(), Qt::Key_A, Qt::ControlModifier);
        type(ws.view(), u"Hidden ${profile}"_s);
        QTest::keyClick(ws.view(), Qt::Key_Return);
        QTRY_COMPARE(ws.manager().model().tab(cmdTab)->title, u"Hidden Command Prompt"_s);
        QVERIFY(ws.manager().closeTab(cmdTab));
    }

    // Prevents SSH host Details from being gated behind ssh.config.allowEditing.
    void opensHostDetailsWhenEditingIsDisabled()
    {
        SshWorkspace ws(shared_);
        const TabId listTab = ws.list();
        QVERIFY(!ws.manager().settings().value(u"ssh.config.allowEditing"_s).toBool());
        auto* page = qobject_cast<SessionsPage*>(ws.content(listTab)->property("sessions").value<QObject*>());
        QVERIFY(page);
        int boxRow = -1;
        QTRY_VERIFY([&] {
            for (int i = 0; i < page->rowCount(); ++i) {
                if (page->data(page->index(i), Qt::UserRole + 1).toString() == u"box"_s) {
                    boxRow = i;
                    return true;
                }
            }
            return false;
        }());
        page->setCurrent(boxRow);
        QVERIFY(ws.manager().execute(u"sessions.hostDetails"_s));
        QQuickWindow* details = nullptr;
        QTRY_VERIFY((details = SshWorkspace::dialog(u"HostDetailsDialog"_s)));
        QCOMPARE(itemNamed(details->contentItem(), u"alias"_s)->property("text").toString(), u"box"_s);
        QTest::keyClick(details, Qt::Key_Escape);
        QTRY_VERIFY(!SshWorkspace::dialog(u"HostDetailsDialog"_s));
    }

    // Others cannot use a key that is kept in Muxora, unless one of two things
    // is done. The window offers both, and what was typed stays.
    void offersWhatLetsOthersUseTheKey_data()
    {
        QTest::addColumn<QString>("offer");
        QTest::newRow("agent") << u"turnOnAgent"_s;
        QTest::newRow("export") << u"exportKey"_s;
    }
    void offersWhatLetsOthersUseTheKey()
    {
        QFETCH(QString, offer);
        SshWorkspace ws(shared_);
        SessionCatalog& catalog = ws.ssh().catalog();
        QString error;
        const QString key = catalog.keys().add(u"work"_s, SshKey::generate(SshKey::Algorithm::Ed25519, u"work"_s, {}), SessionKeys::Place::Vault, &error);
        QVERIFY2(!key.isEmpty(), qPrintable(error));
        AppSessionStore& store = catalog.sessions();
        const QString id = store.add(u"Mine"_s, SshTarget{.host = u"127.0.0.1"_s}, &error);
        auto session = store.sessions().value(id);
        session.options = {{u"IdentityFile"_s, QJsonArray{key}}, {u"SetEnv"_s, QJsonArray{u"A=1"_s}}};
        QVERIFY2(store.update(store.sessions().value(id), session, &error), qPrintable(error));
        QVERIFY(ws.manager().settings().setValue(u"ssh.config.syncAppSessions"_s, true));
        QVERIFY(ws.manager().settings().setValue(u"ssh.agent.start"_s, u"onDemand"_s));
        // Whether the agent really starts is for agent-control.
        AgentControl agent(ws.manager(), ws.filePath(u"no-agent.exe"_s), {}, u"muxora-test-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces));

        editSession(ws.manager(), catalog, store.sessions().value(id), {}, &agent);
        QQuickWindow* editor = nullptr;
        QTRY_VERIFY((editor = SshWorkspace::dialog(u"SessionDialog"_s)) && editor->activeFocusItem());
        itemNamed(editor->contentItem(), u"user"_s)->forceActiveFocus();
        type(editor, u"ops"_s);
        QQuickItem* button = itemNamed(editor->contentItem(), offer);
        QVERIFY(button && button->isVisible());
        clickItem(button);
        QTRY_VERIFY(!button->isVisible());
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_VERIFY(!SshWorkspace::dialog(u"SessionDialog"_s));

        const auto saved = store.sessions().value(id);
        QCOMPARE(std::get<SshTarget>(saved.target).user, u"ops"_s);
        QCOMPARE(saved.options["SetEnv"_L1].toArray(), QJsonArray{u"A=1"_s});
        QCOMPARE(catalog.keys().vault().list().entries.size(), 1); // Kept in Muxora in any case.
        QCOMPARE(AgentControl::wanted(ws.manager().settings()), offer == u"turnOnAgent"_s);
        QCOMPARE(SessionKeys::vaultReferences(saved.options).isEmpty(), offer == u"exportKey"_s);
        QCOMPARE(QFile::exists(ws.filePath(u"work"_s)), offer == u"exportKey"_s);
    }

private:
    SharedSshServer shared_;
};

QTEST_MAIN(SessionEditingTest)
#include "session_editing_test.moc"
