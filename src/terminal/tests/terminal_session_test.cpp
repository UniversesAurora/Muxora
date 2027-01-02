// Command-line detection and finished-command reporting across session states.
#include "terminal/terminal_session.hpp"

#include <QElapsedTimer>
#include <QCoreApplication>
#include <QTest>
#include <memory>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

struct FakeProgram {
    TerminalTransport::Callbacks callbacks;
    terminal_core::Size size;
    QByteArray sent;
};

class FakeTransport final : public TerminalTransport {
public:
    explicit FakeTransport(std::shared_ptr<FakeProgram> program, Protocol protocol)
        : program_(std::move(program))
        , protocol_(protocol)
    {
    }

    Protocol protocol() const override { return protocol_; }
    bool write(QByteArrayView bytes) override
    {
        program_->sent += bytes;
        return true;
    }
    void resize(const terminal_core::Size& size) override { program_->size = size; }
    void close() override {}

private:
    std::shared_ptr<FakeProgram> program_;
    Protocol protocol_;
};

struct Harness {
    std::shared_ptr<FakeProgram> program;
    std::unique_ptr<TerminalSession> session;
    QList<FinishedCommand> finished;

    explicit Harness(const terminal_core::Size& size = {80, 24, 8, 16},
                     TerminalTransport::Protocol protocol = TerminalTransport::Protocol::Local)
    {
        session = std::make_unique<TerminalSession>(
            terminal_core::Options{.size = size},
            [this, protocol](const terminal_core::Size& current, TerminalTransport::Callbacks callbacks, QString*) {
                program = std::make_shared<FakeProgram>(FakeProgram{std::move(callbacks), current, {}});
                return std::make_unique<FakeTransport>(program, protocol);
            });
        QObject::connect(session.get(), &TerminalSession::commandFinished, session.get(),
                         [this](FinishedCommand command) {
                             // These cases are not about its time and output.
                             command.durationMs = 0;
                             command.output.reset();
                             command.number = 0;
                             command.startedAt = {};
                             finished.append(command);
                         });
    }

    void startAndOpen(const terminal_core::Size& size = {80, 24, 8, 16}) const
    {
        session->start(size);
        program->callbacks.opened();
    }
};

QByteArray runCommand(QByteArrayView command, int exitCode = 0, QByteArrayView nextDirectory = {})
{
    QByteArray bytes = "\x1b]133;A\x07$ \x1b]133;B\x07";
    bytes += command;
    bytes += "\r\n\x1b]133;C\x07out\r\n\x1b]133;D;" + QByteArray::number(exitCode) + "\x07";
    if (!nextDirectory.isEmpty())
        bytes += "\x1b]7;file://box" + nextDirectory + "\x1b\\";
    return bytes;
}

} // namespace

class TerminalSessionTest final : public QObject {
    Q_OBJECT

private slots:
    void excludesCommandLineWhenSessionCannotAcceptCompletion()
    {
        Harness h;
        const auto readCommandLine = [&](bool manual = false) -> std::optional<terminal_core::CommandLine> {
            if (!h.session->acceptsInput() || h.session->connecting() || h.session->broadcasting())
                return std::nullopt;
            return h.session->terminal()->access([&](const terminal_core::Terminal& t) {
                return t.commandLine(manual);
            });
        };
        QCOMPARE(readCommandLine(), std::nullopt);
        QCOMPARE(readCommandLine(true), std::nullopt);

        // Progress text before the remote shell opens is not an editable command line.
        h.session->start({80, 24, 8, 16});
        h.program->callbacks.progress(u"Connecting…"_s);
        QVERIFY(h.session->connecting());
        QCOMPARE(readCommandLine(true), std::nullopt);

        h.program->callbacks.opened();
        h.program->callbacks.received("\x1b]133;A\x07$ \x1b]133;B\x07git st");
        QCOMPARE(readCommandLine(), (terminal_core::CommandLine{u"git st"_s, {2, 0}, true}));

        // Broadcasting input disables completion, and the command says so.
        h.session->setBroadcasting(true);
        QCOMPARE(readCommandLine(), std::nullopt);
        QCOMPARE(readCommandLine(true), std::nullopt);
        h.program->callbacks.received("\r\n\x1b]133;C\x07\x1b]133;D;0\x07");
        QCoreApplication::processEvents();
        QCOMPARE(h.finished.size(), 1);
        QVERIFY(h.finished.constFirst().broadcast);
        h.session->setBroadcasting(false);

        // ZMODEM transfer suspends command-line input until cancelled or finished.
        h.program->callbacks.received("\x1b]133;A\x07$ \x1b]133;B\x07sz a.bin\r\nrz\r**\x18" "B00000000000000\r\x8a\x11");
        QVERIFY(!h.session->acceptsInput());
        QCOMPARE(readCommandLine(), std::nullopt);
        QCOMPARE(readCommandLine(true), std::nullopt);

        // Disconnecting clears command-line availability.
        h.session->hangUp();
        QVERIFY(!h.session->acceptsInput());
        QCOMPARE(readCommandLine(), std::nullopt);
        QCOMPARE(readCommandLine(true), std::nullopt);
    }

    void recordsFinishedCommandsWithPreExecutionDirectoryAndExitCode()
    {
        Harness h;
        h.startAndOpen();

        // Startup 133;D, empty Enter, and Ctrl+C prompt abort without 133;C are not executed commands.
        h.program->callbacks.received("\x1b]133;D;0\x07\x1b]7;file://box/home/me\x1b\\\x1b]133;A\x07$ \x1b]133;B\x07");
        h.program->callbacks.received("\r\n\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07partial^C\r\n\x1b]133;D;130\x07");
        // Directory changes reported after 133;D belong to the next command, not to `cd` itself;
        // percent-encoded OSC 7 URLs decode to paths, and nested hosts do not overwrite the session host's path.
        h.program->callbacks.received(runCommand("cd '/var/my log'", 0, "/var/my%20log"));
        h.program->callbacks.received("\x1b]7;file://nested-host/tmp\x1b\\");
        h.program->callbacks.received(runCommand("grep -R fatal .", 2));
        QCoreApplication::processEvents();

        QCOMPARE(h.session->reportedDirectory(), u"/var/my log"_s);
        QCOMPARE(h.finished, (QList<FinishedCommand>{
            {u"cd '/var/my log'"_s, u"/home/me"_s, 0},
            {u"grep -R fatal ."_s, u"/var/my log"_s, 2},
        }));
    }

    void dropsUnfinishedCommandOnReconnectAndRetry()
    {
        Harness h;
        h.session->setRetry([](int attempt) { return attempt == 1; });
        h.startAndOpen();

        // Start a command (133;C), then lose the network before 133;D arrives.
        h.program->callbacks.received("\x1b]7;file://box/srv\x1b\\\x1b]133;A\x07$ \x1b]133;B\x07sleep 300\r\n\x1b]133;C\x07");
        h.program->callbacks.ended({std::nullopt, u"Connection lost"_s, TransportEnd::Network::Lost});
        QCoreApplication::processEvents();
        QVERIFY(h.session->retrying());
        QVERIFY(!h.session->acceptsInput());

        // Reconnect immediately; the new shell's initial 133;D;0 must not record `sleep 300` as succeeded.
        h.startAndOpen();
        h.program->callbacks.received("\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
        h.program->callbacks.received(runCommand("uptime", 0));
        QCoreApplication::processEvents();

        QCOMPARE(h.finished, (QList<FinishedCommand>{
            {u"uptime"_s, QString(), 0},
        }));
    }

    void acceptsInputWhileItReachesTheProgram()
    {
        Harness h;
        h.session->setRetry([](int) { return true; });
        QVERIFY(!h.session->acceptsInput());
        h.startAndOpen();
        QVERIFY(h.session->acceptsInput());

        h.program->callbacks.received("rz\r**\x18" "B00000000000000\r\x8a\x11");
        QVERIFY(!h.session->acceptsInput());

        h.program->callbacks.ended({std::nullopt, u"Connection lost"_s, TransportEnd::Network::Lost});
        QTRY_VERIFY(h.session->retrying());
        QVERIFY(!h.session->acceptsInput());
        h.session->start({80, 24, 8, 16});
        QVERIFY(!h.session->acceptsInput()); // Until it is connected.
        h.program->callbacks.opened();
        QTRY_VERIFY(h.session->acceptsInput());
    }

    void detectsPasswordPrompts_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("expected");

        QTest::newRow("plain password") << u"Password:"_s << true;
        QTest::newRow("sudo prompt") << u"[sudo] password for dev: "_s << true;
        QTest::newRow("ssh key passphrase") << u"Enter passphrase for key '/home/dev/.ssh/id_ed25519': "_s << true;
        QTest::newRow("pin prompt") << u"Enter PIN: "_s << true;
        QTest::newRow("chinese password") << u"请输入密码："_s << true;
        QTest::newRow("shell prompt in password dir") << u"dev@box:~/password$ "_s << false;
        QTest::newRow("command in password dir") << u"dev@box:~/password$ echo a:"_s << false;
        QTest::newRow("ordinary command") << u"echo password: hi"_s << false;
    }

    void detectsPasswordPrompts()
    {
        QFETCH(QString, text);
        QFETCH(bool, expected);
        QCOMPARE(looksLikePasswordPrompt(text), expected);
    }

    // A macro can become a snippet, which is a file that anyone can read.
    void recordsWhatIsTypedButNoPasswords_data()
    {
        QTest::addColumn<QByteArray>("echo"); // For each character of it.
        QTest::newRow("no echo") << QByteArray();
        QTest::newRow("stars") << "*"_ba;
    }

    void recordsWhatIsTypedButNoPasswords()
    {
        QFETCH(QByteArray, echo);
        Harness h;
        h.startAndOpen();
        const auto type = [&](const QString& text) {
            h.session->terminal()->access([&](terminal_core::Terminal& terminal) { terminal.sendText(text); });
        };
        type(u"before"_s);
        h.session->startRecording();
        h.program->callbacks.received("$ ");
        type(u"sudo ls\r"_s);
        h.program->callbacks.received("sudo ls\r\n[sudo] password for me: ");
        for (const QChar letter : u"secret"_s) {
            type(letter);
            h.program->callbacks.received(echo);
        }
        type(u"\r"_s);
        h.program->callbacks.received("\r\nfile\r\n$ ");
        type(u"id\r"_s);
        const auto recorded = h.session->stopRecording();
        type(u"after"_s);
        QString typed;
        for (const terminal_core::TypedInput& each : recorded.typed)
            typed += std::get<terminal_core::TextInput>(each).text;
        QCOMPARE(typed, u"sudo ls\rid\r"_s);
        QVERIFY(recorded.leftOut);
        QCOMPARE(h.program->sent, "beforesudo ls\rsecret\rid\rafter"_ba);
    }

    void recordsNoPasswordThatIsAskedForAlready()
    {
        Harness h;
        h.startAndOpen();
        h.program->callbacks.received("Password: ");
        h.session->startRecording();
        h.session->terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"secret\r"_s); });
        const auto recorded = h.session->stopRecording();
        QVERIFY(recorded.typed.isEmpty());
        QVERIFY(recorded.leftOut);
    }

    void recordsOnlyWhatTheProgramGets()
    {
        Harness h;
        h.startAndOpen();
        h.session->startRecording();
        h.session->hangUp();
        h.session->terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"late"_s); });
        QVERIFY(h.session->stopRecording().typed.isEmpty());
    }

    void marksSensitiveFinishedCommandsOnPasswordPromptAndEchoOff()
    {
        Harness h;
        h.session->setActivityOptions({.longCommand = std::chrono::seconds(0)});
        h.startAndOpen();

        // 1. Password prompt with explicit 133;C cmdline_url command text is marked sensitive
        //    and redacted from both commandFinished and TerminalActivity notices.
        h.program->callbacks.received(
            "\x1b]133;A\x07[sudo] password for dev: \x1b]133;B\x07\x1b]133;C;cmdline_url=my-secret\x07\r\n\x1b]133;D;0\x07");
        QCoreApplication::processEvents();
        QVERIFY(!h.session->activity().notice().isEmpty());
        QVERIFY(!h.session->activity().notice().contains(u"my-secret"_s));

        // 2. Normal prompt where printable input was sent without being echoed on screen (echo off).
        h.program->callbacks.received("\x1b]133;A\x07$ \x1b]133;B\x07");
        h.session->terminal()->access([](terminal_core::Terminal& t) { t.sendText(u"hunter2"_s); });
        h.program->callbacks.received("\x1b]133;C;cmdline_url=hunter2\x07\r\n\x1b]133;D;0\x07");
        QCoreApplication::processEvents();
        QVERIFY(!h.session->activity().notice().isEmpty());
        QVERIFY(!h.session->activity().notice().contains(u"hunter2"_s));

        // 3. Normal echoed command is not marked sensitive and keeps its text.
        h.program->callbacks.received("\x1b]133;A\x07$ \x1b]133;B\x07");
        h.session->terminal()->access([](terminal_core::Terminal& t) { t.sendText(u"ls"_s); });
        h.program->callbacks.received("ls\r\n\x1b]133;C\x07\x1b]133;D;0\x07");
        QCoreApplication::processEvents();
        QVERIFY(h.session->activity().notice().contains(u"ls"_s));

        QCOMPARE(h.finished.size(), 3);
        QVERIFY(h.finished.at(0).command.isEmpty());
        QVERIFY(h.finished.at(0).sensitive);
        QCOMPARE(h.finished.at(0).exitCode, 0);
        QVERIFY(h.finished.at(1).command.isEmpty());
        QVERIFY(h.finished.at(1).sensitive);
        QCOMPARE(h.finished.at(1).exitCode, 0);
        QCOMPARE(h.finished.at(2).command, u"ls"_s);
        QVERIFY(!h.finished.at(2).sensitive);
    }

    void discardsStaleQueuedCommandFinishedAfterRestart()
    {
        Harness h;
        h.startAndOpen();

        // Queue commandFinished on connection 1 without draining the main-thread event queue yet.
        h.program->callbacks.received(runCommand("stale-old-conn", 0));

        // Restart into connection 2 before the queued event runs, then complete a new command.
        h.session->restart({80, 24, 8, 16});
        h.program->callbacks.opened();
        h.program->callbacks.received(runCommand("fresh-new-conn", 0));
        QCoreApplication::processEvents();

        QCOMPARE(h.finished, (QList<FinishedCommand>{
            {u"fresh-new-conn"_s, QString(), 0},
        }));
    }

    void keepsRecentFinishedCommandsPerConnection()
    {
        Harness h;
        h.startAndOpen();

        for (int i = 1; i <= 205; ++i)
            h.program->callbacks.received(runCommand("cmd " + QByteArray::number(i), i % 3));

        const QList<FinishedCommand> kept = h.session->commands();
        QCOMPARE(kept.size(), 200);
        QCOMPARE(kept.first().number, 6);
        QCOMPARE(kept.first().command, u"cmd 6"_s);
        QVERIFY(kept.first().startedAt.isValid());
        QCOMPARE(kept.last().number, 205);
        QCOMPARE(kept.last().command, u"cmd 205"_s);
        QCOMPARE(kept.last().exitCode, 205 % 3);

        h.session->restart({80, 24, 8, 16});
        h.program->callbacks.opened();
        QVERIFY(h.session->commands().isEmpty());
        h.program->callbacks.received(runCommand("again", 0));
        QCOMPARE(h.session->commands().size(), 1);
        QCOMPARE(h.session->commands().first().number, 1);
    }

    void keepsAnIdleTerminalAlive()
    {
        using namespace std::chrono_literals;
        Harness h({80, 24, 8, 16}, TerminalTransport::Protocol::Ssh);
        h.startAndOpen();
        h.session->setKeepAlive(1ms, "k");
        QTRY_VERIFY(h.program->sent.endsWith("kk"));

        // Nothing for full-screen programs and into passwords, and again afterwards.
        for (const auto& [begin, end] : {std::pair("\x1b[?1049h", "\x1b[?1049l"), std::pair("Password: ", "\r\n$ ")}) {
            h.program->callbacks.received(begin);
            h.session->terminal()->access([](terminal_core::Terminal& terminal) { terminal.selectAll(); }); // It may stay for long.
            h.program->sent.clear();
            QTest::qWait(50);
            QCOMPARE(h.program->sent, QByteArray());
            h.program->callbacks.received(end);
            QTRY_VERIFY(h.program->sent.endsWith("k"));
        }

        h.session->setKeepAlive(0ms, {});
        h.program->sent.clear();
        QTest::qWait(50);
        QCOMPARE(h.program->sent, QByteArray());
    }

    void waitsWithKeepingAliveWhileSomethingIsTyped()
    {
        using namespace std::chrono_literals;
        Harness h({80, 24, 8, 16}, TerminalTransport::Protocol::Ssh);
        h.startAndOpen();
        h.session->setKeepAlive(500ms, "k");
        QElapsedTimer typed;
        for (int i = 0; i < 8; ++i) {
            QTest::qWait(100);
            h.session->terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"x"_s); });
            h.program->sent.clear();
            typed.start();
        }
        QTRY_VERIFY(h.program->sent.contains('k'));
        QVERIFY(typed.durationElapsed() >= 490ms); // Timers may fire a little early.
    }
};

QTEST_GUILESS_MAIN(TerminalSessionTest)
#include "terminal_session_test.moc"
