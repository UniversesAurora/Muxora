#include "compose_bar.hpp"
#include "compose_strip.hpp"
#include "terminal_commands.hpp"
#include "terminal_setup.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QClipboard>
#include <QGuiApplication>
#include <QHash>
#include <QMap>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

struct Endpoint {
    TerminalPane* pane = nullptr;
    TerminalTransport::Callbacks callbacks;
    QByteArray received;
};

class FakeProgram final : public TerminalTransport {
public:
    FakeProgram(Endpoint& endpoint, Protocol protocol)
        : endpoint_(endpoint)
        , protocol_(protocol)
    {
    }
    Protocol protocol() const override { return protocol_; }
    bool write(QByteArrayView bytes) override
    {
        endpoint_.received += bytes;
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

private:
    Endpoint& endpoint_;
    Protocol protocol_;
};

} // namespace

class ComposeBarTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        deferOpen_ = false;
        endpoints_.clear();
        sent_.clear();
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        workspace_->setContentFactory([this](const TabOptions& options, PaneId id) -> QQuickItem* {
            if (!options.contentType.startsWith(u"terminal."_s))
                return new QQuickItem;
            auto endpoint = std::make_shared<Endpoint>();
            endpoints_.insert(id, endpoint);
            // Telnet is a server like any other until it is connected.
            const auto protocol = options.title == u"Telnet" ? TerminalTransport::Protocol::Telnet
                : options.contentType == u"terminal.ssh"     ? TerminalTransport::Protocol::Ssh
                                                             : TerminalTransport::Protocol::Local;
            auto* pane = new TerminalPane(std::make_unique<TerminalSession>(
                terminal_core::Options(),
                [this, endpoint, protocol](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                    endpoint->callbacks = std::move(callbacks);
                    if (!deferOpen_ && endpoint->callbacks.opened)
                        endpoint->callbacks.opened();
                    return std::make_unique<FakeProgram>(*endpoint, protocol);
                }));
            TerminalBehavior behavior = pane->behavior();
            behavior.closeOnExit = TerminalBehavior::Close::Never;
            pane->setBehavior(behavior);
            endpoint->pane = pane;
            return pane;
        });
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
    }

    void cleanup()
    {
        workspace_.reset();
        manager_.reset();
        endpoints_.clear();
    }

    void sendsBytesToCurrentTerminal_data()
    {
        QTest::addColumn<QByteArray>("modes");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("multiline without bracketed paste")
            << QByteArray() << u"echo one\necho two"_s << "echo one\recho two\r"_ba;
        QTest::newRow("trailing line breaks stripped, middle kept")
            << QByteArray() << u"echo one\n\necho two\r\n\n"_s << "echo one\r\recho two\r"_ba;
        QTest::newRow("multiline with bracketed paste")
            << "\x1b[?2004h"_ba << u"echo one\necho two\n"_s << "\x1b[200~echo one\necho two\x1b[201~\r"_ba;
        QTest::newRow("bracketed paste with kitty keyboard protocol")
            << "\x1b[?2004h\x1b[>8u"_ba << u"pwd"_s << "\x1b[200~pwd\x1b[201~\x1b[13u"_ba;
    }

    void sendsBytesToCurrentTerminal()
    {
        QFETCH(QByteArray, modes);
        QFETCH(QString, text);
        QFETCH(QByteArray, expected);

        const PaneId paneId = openTerminal(window_, {u"Local"_s, u"terminal.local"_s});
        Endpoint& endpoint = *endpoints_.value(paneId);
        QByteArray history;
        for (int i = 0; i < 80; ++i)
            history += "line " + QByteArray::number(i) + "\r\n";
        endpoint.callbacks.received(history + modes);
        QTRY_VERIFY(endpoint.pane->view().scrollable());
        endpoint.pane->view().scrollTo(0.0);
        QTRY_VERIFY(!endpoint.pane->view().atEnd());

        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        QCOMPARE(bar.target(), ComposeBar::Current);
        QVERIFY(bar.send(text));
        QCOMPARE(endpoint.received, expected);
        QTRY_VERIFY(endpoint.pane->view().atEnd());
    }

    void sendsToChosenTarget_data()
    {
        QTest::addColumn<ComposeBar::Target>("target");
        QTest::addColumn<QStringList>("expectedReceivers");
        QTest::newRow("current") << ComposeBar::Current << QStringList{u"active"_s};
        QTest::newRow("group") << ComposeBar::Group << QStringList{u"active"_s, u"split"_s, u"tabInGroup"_s};
        QTest::newRow("ssh") << ComposeBar::Ssh << QStringList{u"split"_s, u"otherGroup"_s, u"otherWindow"_s};
        QTest::newRow("all") << ComposeBar::All
                             << QStringList{u"active"_s, u"split"_s, u"tabInGroup"_s, u"otherGroup"_s, u"telnet"_s,
                                            u"otherWindow"_s};
    }

    void sendsToChosenTarget()
    {
        QFETCH(ComposeBar::Target, target);
        QFETCH(QStringList, expectedReceivers);

        const TabId firstTab = manager_->addTab(window_, {u"Local"_s, u"terminal.local"_s});
        const PaneId active = manager_->model().tab(firstTab)->activePane;
        waitStarted(active);
        const GroupId firstGroup = manager_->model().groupForTab(firstTab);
        const PaneId split = splitTerminal(firstTab, active, {u"Server"_s, u"terminal.ssh"_s});
        const PaneId tabInGroup = openTerminal(window_, {u"Second"_s, u"terminal.local"_s}, firstGroup);
        QVERIFY(!manager_->addTab(window_, {u"Notes"_s, u"notes"_s}, firstGroup).isNull());

        const TabId secondGroupTab = manager_->addTabToNewGroup(
            window_, {u"Other group"_s, u"terminal.ssh"_s}, firstGroup, Placement::Right);
        const PaneId otherGroup = manager_->model().tab(secondGroupTab)->activePane;
        waitStarted(otherGroup);
        const GroupId secondGroup = manager_->model().groupForTab(secondGroupTab);
        const PaneId telnet = openTerminal(
            window_, {u"Telnet"_s, u"terminal.ssh"_s}, secondGroup);

        const WindowId secondWindow = manager_->createWindow(WindowKind::Workbench, {u"Other"_s, QSize(800, 500)});
        const PaneId otherWindow = openTerminal(
            secondWindow, {u"Remote"_s, u"terminal.ssh"_s});

        QVERIFY(manager_->activateTab(firstTab));
        QVERIFY(manager_->focusPane(firstTab, active));

        const QList<QPair<QString, PaneId>> named{
            {u"active"_s, active}, {u"split"_s, split}, {u"tabInGroup"_s, tabInGroup},
            {u"otherGroup"_s, otherGroup}, {u"telnet"_s, telnet}, {u"otherWindow"_s, otherWindow},
        };

        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        bar.setTarget(target);
        QCOMPARE(bar.count(target), expectedReceivers.size());
        QVERIFY(bar.send(u"go"_s));

        QMap<QString, QByteArray> expected;
        for (const QString& name : expectedReceivers)
            expected.insert(name, "go\r"_ba);
        QCOMPARE(receivedBy(named), expected);
    }

    void includesCompanionsOnlyForCurrent()
    {
        TerminalCommands commands(*manager_, *workspace_, nullptr);

        const TabId tab = manager_->addTab(window_, {u"First"_s, u"terminal.local"_s});
        const PaneId first = manager_->model().tab(tab)->activePane;
        waitStarted(first);
        const PaneId second = splitTerminal(tab, first, {u"Second"_s, u"terminal.local"_s});
        const WindowId secondWindow = manager_->createWindow(WindowKind::Workbench, {u"Other"_s, QSize(800, 500)});
        const PaneId other = openTerminal(secondWindow, {u"Other"_s, u"terminal.local"_s});

        QVERIFY(manager_->execute(u"terminal.together.tab"_s, {}, window_));
        QVERIFY(manager_->execute(u"terminal.together.toggle"_s, {}, secondWindow));
        QVERIFY(manager_->focusPane(tab, first));

        const QList<QPair<QString, PaneId>> named{{u"first"_s, first}, {u"second"_s, second}, {u"other"_s, other}};
        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        QCOMPARE(bar.count(ComposeBar::Current), 3);
        QVERIFY(bar.send(u"together"_s));
        QCOMPARE(receivedBy(named),
                 (QMap<QString, QByteArray>{{u"first"_s, "together\r"_ba},
                                            {u"second"_s, "together\r"_ba},
                                            {u"other"_s, "together\r"_ba}}));

        clearReceived();
        bar.setTarget(ComposeBar::Group);
        QCOMPARE(bar.count(ComposeBar::Group), 2);
        QVERIFY(bar.send(u"group"_s));
        QCOMPARE(receivedBy(named),
                 (QMap<QString, QByteArray>{{u"first"_s, "group\r"_ba}, {u"second"_s, "group\r"_ba}}));
    }

    void skipsMarkingAndStoppedTerminals()
    {
        const TabId tab = manager_->addTab(window_, {u"First"_s, u"terminal.local"_s});
        const PaneId first = manager_->model().tab(tab)->activePane;
        waitStarted(first);
        const PaneId marking = splitTerminal(tab, first, {u"Marking"_s, u"terminal.local"_s});
        const PaneId stopped = splitTerminal(tab, marking, {u"Stopped"_s, u"terminal.local"_s});
        QVERIFY(manager_->focusPane(tab, first));

        Endpoint& firstEndpoint = *endpoints_.value(first);
        Endpoint& markingEndpoint = *endpoints_.value(marking);
        Endpoint& stoppedEndpoint = *endpoints_.value(stopped);
        firstEndpoint.pane->setCompanions({firstEndpoint.pane, markingEndpoint.pane, stoppedEndpoint.pane});
        markingEndpoint.pane->view().startMarking();
        QVERIFY(markingEndpoint.pane->view().marking());
        stoppedEndpoint.callbacks.ended({1, {}});
        QTRY_VERIFY(!stoppedEndpoint.pane->session().running());

        const QList<QPair<QString, PaneId>> named{{u"first"_s, first}, {u"marking"_s, marking}, {u"stopped"_s, stopped}};
        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        QCOMPARE(bar.count(ComposeBar::Current), 1);
        QCOMPARE(bar.count(ComposeBar::Group), 1);
        QVERIFY(bar.send(u"ls"_s));
        QCOMPARE(receivedBy(named), (QMap<QString, QByteArray>{{u"first"_s, "ls\r"_ba}}));

        clearReceived();
        markingEndpoint.pane->view().stopMarking();
        QCOMPARE(bar.count(ComposeBar::Current), 2);
        QVERIFY(bar.send(u"pwd"_s));
        QCOMPARE(receivedBy(named),
                 (QMap<QString, QByteArray>{{u"first"_s, "pwd\r"_ba}, {u"marking"_s, "pwd\r"_ba}}));
    }

    void returnsFalseWhenNothingReceives_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QString>("text");
        QTest::newRow("empty text") << u"running"_s << QString();
        QTest::newRow("only line breaks") << u"running"_s << u"\r\n\n"_s;
        QTest::newRow("non-terminal active") << u"notes"_s << u"ls"_s;
        QTest::newRow("marking terminal") << u"marking"_s << u"ls"_s;
        QTest::newRow("stopped terminal") << u"stopped"_s << u"ls"_s;
    }

    void returnsFalseWhenNothingReceives()
    {
        QFETCH(QString, scenario);
        QFETCH(QString, text);

        PaneId pane;
        if (scenario == u"notes") {
            QVERIFY(!manager_->addTab(window_, {u"Notes"_s, u"notes"_s}).isNull());
        } else {
            pane = openTerminal(window_, {u"Local"_s, u"terminal.local"_s});
            Endpoint& endpoint = *endpoints_.value(pane);
            if (scenario == u"marking") {
                endpoint.pane->view().startMarking();
            } else if (scenario == u"stopped") {
                endpoint.callbacks.ended({1, {}});
                QTRY_VERIFY(!endpoint.pane->session().running());
            }
        }

        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        if (scenario != u"running")
            QCOMPARE(bar.count(ComposeBar::Current), 0);
        QVERIFY(!bar.send(text));
        if (!pane.isNull())
            QCOMPARE(endpoints_.value(pane)->received, QByteArray());
        QCOMPARE(bar.older(u"draft"_s), u"draft"_s);
    }

    void navigatesSharedHistoryAndDraft()
    {
        openTerminal(window_, {u"First"_s, u"terminal.local"_s});
        const WindowId secondWindow = manager_->createWindow(WindowKind::Workbench, {u"Other"_s, QSize(800, 500)});
        QVERIFY(!manager_->addTab(secondWindow, {u"Notes"_s, u"notes"_s}).isNull());

        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        ComposeBar other(*manager_, *workspace_, secondWindow, sent_);
        QCOMPARE(bar.older(u"draft"_s), u"draft"_s);
        QCOMPARE(bar.newer(u"draft"_s), u"draft"_s);

        QVERIFY(bar.send(u"first"_s));
        QVERIFY(bar.send(u"second"_s));
        QVERIFY(bar.send(u"second\n"_s)); // Once is enough to find it.
        QVERIFY(!other.send(u"unsent"_s));

        QCOMPARE(other.older(u"draft"_s), u"second"_s);
        QCOMPARE(other.older(u"second"_s), u"first"_s);
        QCOMPARE(other.older(u"edited"_s), u"edited"_s);
        QCOMPARE(other.newer(u"edited"_s), u"second"_s);
        QCOMPARE(other.newer(u"second"_s), u"draft"_s);
        QCOMPARE(other.newer(u"changed draft"_s), u"changed draft"_s);
    }

    // Escape in the bar: what is typed next goes to the terminal again.
    void leavingGoesBackToTheTerminal()
    {
        const PaneId pane = openTerminal(window_, {u"Local"_s, u"terminal.local"_s});
        QQuickWindow* window = workspace_->window(window_);
        auto* editor = new QQuickItem(window->contentItem());
        editor->forceActiveFocus();
        QVERIFY(editor->hasActiveFocus());
        ComposeBar(*manager_, *workspace_, window_, sent_).leave();
        QTRY_VERIFY(endpoints_.value(pane)->pane->view().hasActiveFocus());
    }

    // What is sent there would be lost.
    void leavesOutATerminalThatTransfersFiles()
    {
        const PaneId pane = openTerminal(window_, {u"Terminal"_s, u"terminal.local"_s});
        endpoints_.value(pane)->callbacks.received("rz\r**\x18" "B00000000000000\r\x8a\x11");
        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        QCOMPARE(bar.count(ComposeBar::Current), 0);
        QVERIFY(!bar.send(u"lost"_s));
        QCOMPARE(endpoints_.value(pane)->received, QByteArray());
    }

    // Connecting SSH terminals are excluded from the compose bar while direct
    // terminal input still reaches the transport during login.
    void skipsConnectingTerminals()
    {
        deferOpen_ = true;
        const PaneId pane = openTerminal(window_, {u"Server"_s, u"terminal.ssh"_s});
        Endpoint& endpoint = *endpoints_.value(pane);
        QVERIFY(endpoint.pane->session().connecting());
        QVERIFY(endpoint.pane->session().acceptsInput());

        ComposeBar bar(*manager_, *workspace_, window_, sent_);
        QCOMPARE(bar.count(ComposeBar::Current), 0);
        QCOMPARE(bar.count(ComposeBar::Ssh), 0);
        QVERIFY(!bar.send(u"ls"_s));
        QCOMPARE(endpoint.received, QByteArray());

        endpoint.pane->session().terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"pw"_s); });
        QCOMPARE(endpoint.received, "pw"_ba);

        endpoint.received.clear();
        endpoint.callbacks.opened();
        QVERIFY(!endpoint.pane->session().connecting());
        QCOMPARE(bar.count(ComposeBar::Current), 1);
        QCOMPARE(bar.count(ComposeBar::Ssh), 1);
        QVERIFY(bar.send(u"ls"_s));
        QCOMPARE(endpoint.received, "ls\r"_ba);
    }

    // Target button displays the live receiver count from the same source as its
    // menu, updates as terminals connect/change/end, and disables sending at 0.
    void receiverCountTracksLiveChangesAndDisablesSendWhenZero()
    {
        manager_->settings().add({.category = u"terminal"_s,
                                  .id = u"terminal.fontFamily"_s,
                                  .title = u"Terminal font"_s,
                                  .kind = SettingDefinition::Kind::Text,
                                  .defaultValue = QString(),
                                  .perContent = true});
        ComposeStrip strip(*manager_, *workspace_, QuickWorkspace::engine());
        QQuickWindow* view = nullptr;
        QTRY_VERIFY((view = workspace_->window(window_)));
        manager_->setToolbarsVisible(window_, true);
        QVERIFY(manager_->setToolbarVisible(window_, u"compose"_s, true));
        deferOpen_ = true;
        const PaneId first = openTerminal(window_, {u"Server"_s, u"terminal.ssh"_s});
        Endpoint& firstEp = *endpoints_.value(first);

        QQuickItem* targetButton = nullptr;
        QQuickItem* sendButton = nullptr;
        QQuickItem* composeText = nullptr;
        QTRY_VERIFY((targetButton = view->contentItem()->findChild<QQuickItem*>(u"ComposeTarget"_s)));
        QTRY_VERIFY((sendButton = view->contentItem()->findChild<QQuickItem*>(u"ComposeSend"_s)));
        QTRY_VERIFY((composeText = view->contentItem()->findChild<QQuickItem*>(u"ComposeText"_s)));

        ComposeBar* bar = nullptr;
        for (auto* candidate : view->contentItem()->findChildren<ComposeBar*>())
            bar = candidate;
        QVERIFY(bar);
        QSignalSpy countSpy(bar, &ComposeBar::receiverCountChanged);

        // Connecting terminal: 0 receivers, target button reflects 0, send disabled even with text.
        QCOMPARE(bar->receiverCount(), 0);
        QCOMPARE(bar->receiverCount(), bar->count(bar->target()));
        QVERIFY(targetButton->property("text").toString().contains(u"(0)"_s));
        composeText->setProperty("text", u"uptime"_s);
        QVERIFY(!sendButton->isEnabled());

        // Connection opens -> live count becomes 1 and send enables.
        firstEp.callbacks.opened();
        QTRY_COMPARE(bar->receiverCount(), 1);
        QVERIFY(countSpy.count() >= 1);
        QCOMPARE(bar->receiverCount(), bar->count(bar->target()));
        QTRY_VERIFY(targetButton->property("text").toString().contains(u"(1)"_s));
        QTRY_VERIFY(sendButton->isEnabled());

        // Adding a second ready terminal in the same group and targeting Group updates count to 2.
        deferOpen_ = false;
        const TabId firstTab = manager_->context(window_).tab;
        const PaneId second = splitTerminal(firstTab, first, {u"Local"_s, u"terminal.local"_s});
        bar->setTarget(ComposeBar::Group);
        QTRY_COMPARE(bar->receiverCount(), 2);
        QCOMPARE(bar->receiverCount(), bar->count(ComposeBar::Group));
        QTRY_VERIFY(targetButton->property("text").toString().contains(u"(2)"_s));

        // Marking mode excludes the terminal live and restoring brings it back.
        endpoints_.value(second)->pane->view().startMarking();
        QTRY_COMPARE(bar->receiverCount(), 1);
        QTRY_VERIFY(targetButton->property("text").toString().contains(u"(1)"_s));
        endpoints_.value(second)->pane->view().stopMarking();
        QTRY_COMPARE(bar->receiverCount(), 2);

        // Ending all terminals drops receiverCount to 0 and disables Send again.
        firstEp.callbacks.ended({0, {}});
        endpoints_.value(second)->callbacks.ended({0, {}});
        QTRY_COMPARE(bar->receiverCount(), 0);
        QCOMPARE(bar->receiverCount(), bar->count(bar->target()));
        QTRY_VERIFY(targetButton->property("text").toString().contains(u"(0)"_s));
        QTRY_VERIFY(!sendButton->isEnabled());
    }

    // Prevents Edit menu Copy, Paste and Select all from bypassing a focused
    // text editor (ComposeBar) to act on the terminal underneath. Runs offscreen
    // so its clipboard stays isolated from the user's desktop clipboard.
    void editCommandsCopyPasteSelectAllInFocusedComposeBar()
    {
        TerminalSetup::declareSettings(manager_->settings());
        TerminalCommands commands(*manager_, *workspace_, nullptr);
        ComposeStrip strip(*manager_, *workspace_, QuickWorkspace::engine());
        const WindowId win = manager_->createWindow(WindowKind::Workbench, {u"Compose"_s, QSize(900, 600)});
        const PaneId pane = openTerminal(win, {u"Local"_s, u"terminal.local"_s});
        Endpoint& endpoint = *endpoints_.value(pane);
        QVERIFY(manager_->execute(u"terminal.compose"_s, {}, win));

        QQuickWindow* view = nullptr;
        QQuickItem* composeText = nullptr;
        QQuickItem* editor = nullptr;
        QTRY_VERIFY((view = workspace_->window(win))
                    && (composeText = view->contentItem()->findChild<QQuickItem*>(u"ComposeText"_s))
                    && (editor = composeText->property("editor").value<QQuickItem*>())
                    && editor->hasActiveFocus());

        const auto enabled = [&](const QString& id) {
            const auto* cmd = manager_->commands().find(id);
            return cmd && (!cmd->enabled || cmd->enabled(manager_->context(win)));
        };

        editor->setProperty("text", u"hello"_s);
        QVERIFY(!enabled(u"terminal.copy"_s));
        QVERIFY(enabled(u"terminal.selectAll"_s));
        QVERIFY(!enabled(u"terminal.pasteSingleLine"_s));
        QVERIFY(!enabled(u"terminal.clear"_s));
        QVERIFY(!enabled(u"terminal.reset"_s));

        // Select all acts on ComposeText, leaving the terminal unselected.
        QVERIFY(manager_->execute(u"terminal.selectAll"_s, {}, win));
        QCOMPARE(editor->property("selectedText").toString(), u"hello"_s);
        QVERIFY(!endpoint.pane->session().terminal()->access([](const auto& t) { return t.hasSelection(); }));
        QVERIFY(enabled(u"terminal.copy"_s));

        // Copy copies from ComposeText without touching the terminal.
        QGuiApplication::clipboard()->setText(u"initial"_s);
        QVERIFY(manager_->execute(u"terminal.copy"_s, {}, win));
        QCOMPARE(QGuiApplication::clipboard()->text(), u"hello"_s);
        QCOMPARE(endpoint.received, QByteArray());

        // Paste inserts into ComposeText without sending bytes to the terminal.
        QGuiApplication::clipboard()->setText(u" world"_s);
        editor->setProperty("cursorPosition", 5);
        QVERIFY(enabled(u"terminal.paste"_s));
        QVERIFY(manager_->execute(u"terminal.paste"_s, {}, win));
        QCOMPARE(editor->property("text").toString(), u"hello world"_s);
        QCOMPARE(endpoint.received, QByteArray());

        // Returning focus to the terminal sends Paste directly to the terminal.
        endpoint.pane->view().forceActiveFocus();
        QTRY_VERIFY(endpoint.pane->view().hasActiveFocus());
        QVERIFY(enabled(u"terminal.pasteSingleLine"_s));
        QVERIFY(manager_->execute(u"terminal.paste"_s, {}, win));
        QCOMPARE(endpoint.received, " world"_ba);
    }

private:
    void waitStarted(PaneId pane)
    {
        QTRY_VERIFY(endpoints_.value(pane) && endpoints_.value(pane)->pane
                    && endpoints_.value(pane)->pane->session().running());
    }

    PaneId openTerminal(WindowId window, const TabOptions& options, GroupId group = {})
    {
        const TabId tab = manager_->addTab(window, options, group);
        const PaneId pane = manager_->model().tab(tab)->activePane;
        waitStarted(pane);
        return pane;
    }

    PaneId splitTerminal(TabId tab, PaneId pane, const TabOptions& options)
    {
        const PaneId split = manager_->splitPane(tab, pane, Placement::Right, options);
        waitStarted(split);
        return split;
    }

    QMap<QString, QByteArray> receivedBy(const QList<QPair<QString, PaneId>>& named) const
    {
        QMap<QString, QByteArray> result;
        for (const auto& [name, id] : named) {
            const QByteArray& bytes = endpoints_.value(id)->received;
            if (!bytes.isEmpty())
                result.insert(name, bytes);
        }
        return result;
    }

    void clearReceived()
    {
        for (const auto& endpoint : std::as_const(endpoints_))
            endpoint->received.clear();
    }

    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    QHash<PaneId, std::shared_ptr<Endpoint>> endpoints_;
    WindowId window_;
    QStringList sent_;
    bool deferOpen_ = false;
};

QTEST_MAIN(ComposeBarTest)
#include "compose_bar_test.moc"
