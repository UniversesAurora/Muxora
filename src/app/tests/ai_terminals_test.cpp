#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_terminal_tools.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"

#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QTemporaryDir>

using namespace muxora;
using namespace window_system;

namespace {

// A shell that knows a few commands. With integration it tells about them.
class Shell final : public TerminalTransport {
public:
    Shell(Callbacks callbacks, bool integrated) : callbacks_(std::move(callbacks)), integrated_(integrated)
    {
        later([this] {
            callbacks_.opened();
            prompt();
        });
    }

    Protocol protocol() const override { return Protocol::Ssh; }
    bool write(QByteArrayView bytes) override
    {
        // The terminal is locked now.
        later([this, text = bytes.toByteArray()] {
            for (const char byte : text)
                typed(byte);
        });
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

    void end(int exitCode)
    {
        if (integrated_)
            say("\x1b]133;D;" + QByteArray::number(exitCode) + "\x07");
        runs_ = false;
        prompt();
    }
    void say(const QByteArray& text) { callbacks_.received(text); }
    void disconnect() { callbacks_.ended({std::nullopt, u"Connection lost"_s, TransportEnd::Network::Lost}); }

private:
    void later(const std::function<void()>& work) { QMetaObject::invokeMethod(&context_, work, Qt::QueuedConnection); }
    void prompt() { say(integrated_ ? "\x1b]133;A\x07$ \x1b]133;B\x07" : "$ "); }
    void typed(char byte)
    {
        if (byte != '\r') {
            line_ += byte;
            say(QByteArray(1, byte));
            return;
        }
        say("\r\n");
        const QByteArray line = std::exchange(line_, {});
        if (runs_) { // An answer.
            say("answer: " + line + "\r\n");
            return end(0);
        }
        if (line == "echo (") {
            say("syntax error\r\n");
            return prompt();
        }
        runs_ = true;
        if (integrated_)
            say("\x1b]133;C\x07");
        if (line.startsWith("echo "))
            say(line.sliced(5) + "\r\n");
        else if (line == "fail")
            return end(3);
        else if (line == "many")
            for (int i = 1; i <= 5000; ++i)
                say("line " + QByteArray::number(i) + "\r\n");
        else if (line == "ask")
            return say("Continue? ");
        else if (line == "sudo")
            return say("[sudo] password for me: ");
        else if (line == "sleep")
            return say("begun\r\n");
        end(0);
    }

    Callbacks callbacks_;
    bool integrated_;
    bool runs_ = false;
    QByteArray line_;
    QObject context_;
};

} // namespace

class AiTerminalsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        integrated_ = true;
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        instance_ = std::make_unique<RunningInstance>(directory_->path());
        QCOMPARE(instance_->start({}), RunningInstance::Start::First);
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        workspace_->setContentFactory([this](const TabOptions&, PaneId) -> QQuickItem* {
            return pane_ = new TerminalPane(std::make_unique<TerminalSession>(
                terminal_core::Options{.historyLines = 20'000},
                [this](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                    auto shell = std::make_unique<Shell>(std::move(callbacks), integrated_);
                    shell_ = shell.get();
                    return shell;
                }));
        });
        AiAccess::declareSettings(windows_->settings());
        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addTerminalTools(*access_, *windows_, *workspace_);
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"full"_s));
        const WindowId window = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        tab_ = windows_->addTab(window, {.title = u"shell"_s, .contentType = u"terminal.ssh"_s});
        program_ = std::make_unique<AiProgram>(directory_->path());
        QTRY_VERIFY(pane_);
    }
    void cleanup()
    {
        program_.reset();
        access_.reset();
        workspace_.reset();
        windows_.reset();
        instance_.reset();
    }

    // Once allowed in a terminal, typing there is allowed too, but nothing in another.
    void asksOncePerTerminal()
    {
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"ask"_s));
        const int first = program_->start(u"terminal_run"_s, {{u"command"_s, u"echo one"_s}});
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        QVERIFY(itemNamed(dialog->contentItem(), u"arguments"_s)->property("text").toString().contains("echo one"_L1));
        clickItem(itemNamed(dialog->contentItem(), u"DialogDiscard"_s));
        QCOMPARE(program_->reply(first).text(), u"one"_s);
        QVERIFY(program_->ask(u"terminal_input"_s, {{u"text"_s, u"x"_s}}).ok);

        const TerminalPane* before = pane_;
        windows_->addTab(windows_->context().window, {.title = u"other"_s, .contentType = u"terminal.ssh"_s});
        QTRY_VERIFY(pane_ != before);
        program_->start(u"terminal_run"_s, {{u"command"_s, u"echo two"_s}});
        QTRY_VERIFY(dialogNamed(u"AiRequest"_s));
    }

    void runsACommand()
    {
        const auto reply = run(u"echo 你好"_s);
        QVERIFY2(reply.ok, qPrintable(reply.texts.join(u'\n')));
        QCOMPARE(reply.text(), u"你好"_s);
        QCOMPARE(reply.facts()["exit_code"_L1], 0);
        QVERIFY(shown().contains(u"$ echo 你好"_s)); // The user sees all of it.

        const auto failed = run(u"fail"_s);
        QVERIFY(failed.ok);
        QCOMPARE(failed.facts()["exit_code"_L1], 3);
        QCOMPARE(failed.text(), QString());
    }

    void saysWhatItCannotKnowWithoutIntegration()
    {
        integrated_ = false;
        pane_->restart();
        const auto reply = run(u"echo done"_s);
        QVERIFY(reply.ok);
        QVERIFY2(reply.text().contains("\ndone"_L1), qPrintable(reply.text()));
        QVERIFY(!reply.facts().contains("exit_code"_L1));
    }

    void endsWhenTheShellRunsNothing()
    {
        const auto reply = run(u"echo ("_s);
        QCOMPARE(reply.facts()["result"_L1].toString(), u"command ended"_s);
        QVERIFY(!reply.facts().contains("exit_code"_L1));
        QVERIFY2(reply.text().contains("syntax error"_L1), qPrintable(reply.text()));
    }

    void goesOnAfterItsTime()
    {
        const auto started = run(u"sleep"_s, 1);
        QVERIFY(started.ok);
        QCOMPARE(started.facts()["running"_L1].toString(), u"sleep"_s);
        QCOMPARE(started.text(), u"begun"_s);

        const auto other = run(u"echo no"_s);
        QVERIFY(!other.ok); // It would be typed into the one that runs.
        QVERIFY2(other.texts.value(0).contains("sleep"_L1), qPrintable(other.texts.value(0)));
        QVERIFY(!shown().contains("echo no"_L1));

        const int waiting = program_->start(u"terminal_wait"_s);
        shell_->say("over\r\n");
        shell_->end(7);
        const auto ended = program_->reply(waiting);
        QCOMPARE(ended.facts()["exit_code"_L1], 7);
        QCOMPARE(ended.text(), u"begun\nover"_s);
        QCOMPARE(program_->ask(u"terminal_read"_s, {{u"what"_s, u"output"_s}}).text(), u"begun\nover"_s);
    }

    void leavesWhatTheUserHasBegunToType()
    {
        QVERIFY(run(u"echo ready"_s).ok);
        pane_->session().terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"git com"_s); });
        QTRY_VERIFY(shown().endsWith("$ git com"_L1));
        QVERIFY(!run(u"echo no"_s).ok);
        QVERIFY(shown().endsWith("$ git com"_L1));
    }

    void answersAQuestion()
    {
        QVERIFY(run(u"echo before"_s).ok);
        const int running = program_->start(u"terminal_run"_s, {{u"command"_s, u"ask"_s}});
        QTRY_VERIFY(shown().contains("Continue?"_L1));
        const auto asked = program_->ask(u"terminal_wait"_s, {{u"text"_s, u"Continue\\?"_s}});
        QCOMPARE(asked.facts()["line"_L1].toString(), u"Continue?"_s);
        const auto typed = program_->ask(u"terminal_input"_s, {{u"text"_s, u"Yes"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}});
        QVERIFY2(typed.text().contains("answer: Yes"_L1), qPrintable(typed.texts.join(u'\n')));
        QVERIFY2(!typed.text().contains("before"_L1), qPrintable(typed.text()));
        QCOMPARE(typed.facts()["exit_code"_L1], 0);
        QCOMPARE(program_->reply(running).facts()["exit_code"_L1], 0);
    }

    void typesPasswordsToo()
    {
        program_->start(u"terminal_run"_s, {{u"command"_s, u"sudo"_s}});
        QTRY_VERIFY(shown().contains("password for me:"_L1));
        const auto typed = program_->ask(u"terminal_input"_s, {{u"text"_s, u"secret"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}});
        QVERIFY2(typed.text().contains("answer: secret"_L1), qPrintable(typed.texts.join(u'\n')));
    }

    void givesTheEndOfMuchOutputAndTheRestWhenAsked()
    {
        const auto reply = run(u"many"_s);
        QVERIFY(reply.ok);
        QVERIFY2(reply.text().endsWith("\nline 5000"_L1), qPrintable(reply.text().right(100)));
        QVERIFY(!reply.text().contains("line 1\n"_L1));
        const QJsonObject facts = reply.facts();
        QVERIFY(facts.contains("left_out"_L1));

        // Rows keep their number while more is written.
        const qint64 first = facts["rows"_L1][1].toInteger() - 4999;
        QVERIFY(run(u"echo more"_s).ok);
        const auto rest = program_->ask(u"terminal_read"_s, {{u"what"_s, u"history"_s}, {u"from"_s, first}, {u"rows"_s, 2}});
        QCOMPARE(rest.text(), u"line 1\nline 2"_s);

        const QJsonArray found = program_->ask(u"terminal_read"_s, {{u"find"_s, u"^LINE 77$"_s}}).facts()["found"_L1].toArray();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0]["row"_L1].toInteger(), first + 76);
        QCOMPARE(found[0]["text"_L1].toString(), u"line 77"_s);
    }

    void tellsWhenTheTerminalIsGone_data()
    {
        QTest::addColumn<bool>("closed");
        QTest::newRow("closed") << true;
        QTest::newRow("disconnected") << false;
    }
    void tellsWhenTheTerminalIsGone()
    {
        QFETCH(bool, closed);
        const int running = program_->start(u"terminal_run"_s, {{u"command"_s, u"sleep"_s}});
        QTRY_VERIFY(shown().contains("begun"_L1));
        if (closed)
            QVERIFY(windows_->closeTab(tab_));
        else
            shell_->disconnect();
        const auto reply = program_->reply(running);
        QCOMPARE(reply.ok, !closed);
        QVERIFY2(reply.texts.value(0).contains(closed ? "closed"_L1 : "disconnected"_L1), qPrintable(reply.texts.value(0)));
    }

private:
    AiProgram::Reply run(const QString& command, int seconds = 9)
    {
        return program_->ask(u"terminal_run"_s, {{u"command"_s, command}, {u"seconds"_s, seconds}});
    }
    QString shown() const
    {
        return pane_->session().terminal()->access([](const terminal_core::Terminal& terminal) { return terminal.allText(); }).trimmed();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<AiAccess> access_;
    std::unique_ptr<AiProgram> program_;
    QPointer<TerminalPane> pane_;
    Shell* shell_ = nullptr;
    TabId tab_;
    bool integrated_ = true;
};

QTEST_MAIN(AiTerminalsTest)
#include "ai_terminals_test.moc"
