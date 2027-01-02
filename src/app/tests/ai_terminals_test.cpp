#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_targets.hpp"
#include "ai_terminal_tools.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"

#include "control/terminal_control.hpp"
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
            received_ += text;
            if (rawMode_) {
                if (text.contains('q')) {
                    rawMode_ = false;
                    say("\x1b[?1000l\x1b[?1006l\x1b[?2004l\x1b[?1049l\r\ndone\r\n");
                    end(0);
                }
                return;
            }
            for (const char byte : text)
                typed(byte);
        });
        return true;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

    QByteArray takeReceived() { return std::exchange(received_, {}); }
    QByteArray received() const { return received_; }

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
        if (byte == '\x15') {
            const qsizetype n = line_.size();
            line_.clear();
            if (n > 0)
                say(QByteArray(n, '\b') + QByteArray(n, ' ') + QByteArray(n, '\b'));
            return;
        }
        if (byte != '\r') {
            line_ += byte;
            say(QByteArray(1, byte));
            return;
        }
        say("\r\n");
        const QByteArray line = std::exchange(line_, {});
        if (runs_) { // An answer.
            if (stepQuestion_ == 1) {
                askedName_ = line;
                stepQuestion_ = 2;
                return say("Role for " + line + "? ");
            }
            if (stepQuestion_ == 2) {
                stepQuestion_ = 0;
                say("Created " + askedName_ + " (" + line + ")\r\n");
                return end(0);
            }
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
        else if (line == "ask2") {
            stepQuestion_ = 1;
            return say("Name? ");
        } else if (line == "sudo")
            return say("[sudo] password for me: ");
        else if (line == "sleep")
            return say("begun\r\n");
        else if (line == "styled")
            say("plain\r\n\x1b[7m> Selected\x1b[m tail\r\n\x1b[1;31mAlert\x1b[m \x1b]8;;https://example.com\x07"
                "docs\x1b]8;;\x07\r\n");
        else if (line == "table")
            say("A你好B\r\nC世界D\r\n");
        else if (line == "log")
            say("boot ok\r\nWARN 12:中文 disk\r\nBEGIN job1\r\n  part a\r\n  part b\r\nEND job1 rest\r\nWARN 99:end\r\n");
        else if (line == "fullscreen") {
            rawMode_ = true;
            return say("\x1b[?1049h\x1b[HMenu\r\n\x1b[7mChoice 1\x1b[m\r\nChoice 2");
        } else if (line == "mouse") {
            rawMode_ = true;
            return say("\x1b[?1000h\x1b[?1006h\x1b[?2004hMouse ready");
        }
        end(0);
    }

    Callbacks callbacks_;
    bool integrated_;
    bool runs_ = false;
    bool rawMode_ = false;
    int stepQuestion_ = 0;
    QByteArray askedName_;
    QByteArray line_;
    QByteArray received_;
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
        addTerminalTools(*access_, *windows_, *workspace_, [](PaneId) { return QString(); });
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

    // Nothing more comes from there, so waiting would only cost time.
    void waitingEndsAtOnceWhenDisconnected()
    {
        QTRY_VERIFY(pane_->session().running() && !pane_->session().connecting());
        shell_->disconnect();
        QTRY_VERIFY(!pane_->session().running());
        const auto waited = program_->ask(u"terminal_wait"_s, {{u"text"_s, u"never"_s}, {u"seconds"_s, 50}});
        QVERIFY2(waited.ok, qPrintable(waited.texts.join(u'\n')));
        QCOMPARE(waited.facts()["result"_L1].toString(), u"terminal disconnected"_s);
    }

    // Once allowed in a terminal, typing there is allowed too, but nothing in another.
    void asksOncePerTerminal()
    {
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"limited"_s));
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

    void readsNoTerminalWithoutPermission()
    {
        QVERIFY(run(u"echo secret"_s).ok);
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"limited"_s));
        QVERIFY(windows_->settings().setValue(u"ai.readTerminals"_s, u"never"_s));
        QVERIFY(!program_->call(u"terminal_read"_s).second);

        QVERIFY(windows_->settings().setValue(u"ai.readTerminals"_s, u"ask"_s));
        const int asked = program_->start(u"terminal_read"_s);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        QVERIFY(!program_->hasReply(asked));
        clickItem(itemNamed(dialog->contentItem(), u"DialogAccept"_s));
        QVERIFY(program_->reply(asked).text().contains("secret"_L1));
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

    // The shell has not told yet that the first one runs.
    void runsOneCommandAtATime()
    {
        QVERIFY(run(u"echo ready"_s).ok);
        QCOMPARE(runCommand(*pane_, u"echo one"_s), CommandStart::Begun);
        QCOMPARE(runCommand(*pane_, u"echo two"_s), CommandStart::Busy);
    }

    void tellsOfTheCommandItHasWaitedForNotOfALaterOne()
    {
        QVERIFY(run(u"echo ready"_s).ok);
        const int running = program_->start(u"terminal_run"_s, {{u"command"_s, u"sleep"_s}});
        QTRY_VERIFY(shown().contains("begun"_L1));
        shell_->end(4);
        pane_->session().terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"echo mine\r"_s); });
        const auto reply = program_->reply(running);
        QCOMPARE(reply.facts()["command"_L1].toString(), u"sleep"_s);
        QCOMPARE(reply.facts()["exit_code"_L1], 4);
        QCOMPARE(reply.text(), u"begun"_s);
    }

    void tellsAllThatWaitForTheSameOutput()
    {
        QVERIFY(run(u"sleep"_s, 0).ok);
        QTRY_VERIFY(shown().contains("begun"_L1));
        const int first = program_->start(u"terminal_wait"_s, {{u"text"_s, u"ready"_s}});
        const int second = program_->start(u"terminal_wait"_s, {{u"text"_s, u"ready on (\\d+)"_s}});
        QTRY_COMPARE(waiting(), 2);
        shell_->say("ready on 80\r\n");
        QCOMPARE(program_->reply(first).facts()["line"_L1].toString(), u"ready on 80"_s);
        QCOMPARE(program_->reply(second).facts()["line"_L1].toString(), u"ready on 80"_s);
    }

    void typesNothingMoreOnceTheTerminalIsGone_data()
    {
        QTest::addColumn<bool>("closed");
        QTest::newRow("closed") << true;
        QTest::newRow("connected again") << false;
    }
    void typesNothingMoreOnceTheTerminalIsGone()
    {
        QFETCH(bool, closed);
        QVERIFY(run(u"ask2"_s, 0).ok);
        const int typing = program_->start(u"terminal_input"_s, {{u"steps"_s, QJsonArray{
            QJsonObject{{u"text"_s, u"Bob"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}},
            QJsonObject{{u"wait"_s, u"\\$ "_s}},
            QJsonObject{{u"text"_s, u"NeverTyped"_s}}}}});
        QTRY_VERIFY(shown().contains("Role for Bob?"_L1));
        QTRY_COMPARE(waiting(), 1);
        if (closed)
            QVERIFY(windows_->closeTab(tab_));
        else
            pane_->restart();
        const auto reply = program_->reply(typing);
        QCOMPARE(reply.ok, !closed);
        QVERIFY2(reply.texts.value(0).contains(closed ? "closed. (1 steps"_L1 : "disconnected"_L1), qPrintable(reply.texts.value(0)));
        if (!closed)
            QVERIFY(!shell_->received().contains("NeverTyped"));
    }

    void showsWhatChangesBelowTheCursor()
    {
        QVERIFY(run(u"sleep"_s, 0).ok);
        QTRY_VERIFY(shown().contains("begun"_L1));
        const int typing = program_->start(u"terminal_input"_s, {{u"steps"_s, QJsonArray{QJsonObject{{u"wait"_s, u"1 of 3"_s}}}}});
        QTRY_COMPARE(waiting(), 1);
        shell_->say("1 of 3\r\n\r\nhelp\x1b[2A\r");
        const auto reply = program_->reply(typing);
        QVERIFY2(reply.text().endsWith("1 of 3\n\nhelp"_L1), qPrintable(reply.text()));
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
        QCOMPARE(rest.facts()["next"_L1].toInteger(), first + 2);

        const QJsonArray found = program_->ask(u"terminal_read"_s, {{u"find"_s, u"^LINE 77$"_s}}).facts()["found"_L1].toArray();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0]["row"_L1].toInteger(), first + 76);
        QCOMPARE(found[0]["text"_L1].toString(), u"line 77"_s);

        // Thousands that have no end take no longer than one.
        const auto endless = program_->ask(u"terminal_read"_s, {{u"find"_s, u"line"_s}, {u"until"_s, u"nowhere"_s}});
        QCOMPARE(endless.facts()["found"_L1].toArray(), QJsonArray());
        const QJsonArray nearest = program_->ask(u"terminal_read"_s, {{u"find"_s, u"^line"_s}, {u"until"_s, u"^line 4998$"_s}, {u"newest_first"_s, true}, {u"most"_s, 1}}).facts()["found"_L1].toArray();
        QCOMPARE(nearest[0]["text"_L1].toString(), u"line 4997\nline 4998"_s);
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

    void readsCharactersFromPosition_data()
    {
        QTest::addColumn<int>("rowOffset");
        QTest::addColumn<int>("column");
        QTest::addColumn<int>("characters");
        QTest::addColumn<QString>("expected");
        QTest::newRow("wide and newline") << 0 << 1 << 5 << u"你好B\nC"_s;
        QTest::newRow("half wide cell skips to next") << 0 << 2 << 4 << u"好B\nC"_s;
        QTest::newRow("across soft wrap with wide") << 2 << -3 << 6 << u"xyz你好世"_s;
    }
    void readsCharactersFromPosition()
    {
        QFETCH(int, rowOffset);
        QFETCH(int, column);
        QFETCH(int, characters);
        QFETCH(QString, expected);

        const auto tableReply = run(u"table"_s);
        QVERIFY(tableReply.ok);
        const qint64 tableFirst = tableReply.facts()["rows"_L1][0].toInteger();
        const int width = tableReply.facts()["size"_L1]["columns"_L1].toInt();
        QVERIFY(width > 10);

        // Make a line whose "xyz" sits at the last 3 columns and wraps directly into "你好世界".
        const QString wrapped = QString(width - 3, u'a') + u"xyz你好世界"_s;
        const auto wrapReply = run(u"echo "_s + wrapped);
        QVERIFY(wrapReply.ok);
        const qint64 wrapFirst = wrapReply.facts()["rows"_L1][0].toInteger();

        const qint64 from = rowOffset < 2 ? tableFirst + rowOffset : wrapFirst;
        const int startCol = column < 0 ? width + column : column;
        const auto read = program_->ask(u"terminal_read"_s,
                                        {{u"what"_s, u"history"_s}, {u"from"_s, from}, {u"column"_s, startCol}, {u"characters"_s, characters}});
        QVERIFY2(read.ok, qPrintable(read.texts.join(u'\n')));
        QCOMPARE(read.text(), expected);
        const auto next = program_->ask(u"terminal_read"_s,
                                        {{u"what"_s, u"history"_s}, {u"from"_s, read.facts()["next"_L1]}, {u"column"_s, read.facts()["next_column"_L1]}, {u"characters"_s, 1}});
        QCOMPARE(next.text(), rowOffset < 2 ? u"世"_s : u"界"_s);
        QVERIFY(read.facts()["cursor"_L1].isObject());
        QCOMPARE(read.facts()["size"_L1]["columns"_L1].toInt(), width);
    }

    void readsRectangles_data()
    {
        QTest::addColumn<int>("column");
        QTest::addColumn<int>("columns");
        QTest::addColumn<QString>("expected");
        // "A你好B" / "C世界D": A=0, 你=1..2, 好=3..4, B=5.
        QTest::newRow("full wide chars") << 1 << 4 << u"你好\n世界"_s;
        QTest::newRow("right half cut includes start cell") << 1 << 3 << u"你好\n世界"_s;
        QTest::newRow("left half cut excludes earlier start cell") << 2 << 4 << u"好B\n界D"_s;
    }
    void readsRectangles()
    {
        QFETCH(int, column);
        QFETCH(int, columns);
        QFETCH(QString, expected);

        const auto reply = run(u"table"_s);
        QVERIFY(reply.ok);
        const auto read = program_->ask(u"terminal_read"_s,
                                        {{u"what"_s, u"output"_s}, {u"column"_s, column}, {u"columns"_s, columns}});
        QVERIFY2(read.ok, qPrintable(read.texts.join(u'\n')));
        QCOMPARE(read.text(), expected);

        const auto numbered = program_->ask(u"terminal_read"_s,
                                            {{u"what"_s, u"output"_s}, {u"rows"_s, 1}, {u"form"_s, u"rows"_s}});
        QVERIFY(numbered.ok);
        const qint64 firstRow = reply.facts()["rows"_L1][0].toInteger();
        QCOMPARE(numbered.text(), u"%1: A你好B"_s.arg(firstRow));

        pane_->session().terminal()->access([](terminal_core::Terminal& t) { t.selectAll(); });
        const auto selected = program_->ask(u"terminal_read"_s, {{u"what"_s, u"selection"_s}});
        QVERIFY(selected.ok);
        QCOMPARE(selected.facts()["selected"_L1].toBool(), true);
        QVERIFY(selected.text().contains(u"A你好B"_s));
    }

    void findsPositionsGroupsContextAndUntil()
    {
        const auto logged = run(u"log"_s);
        QVERIFY(logged.ok);
        const qint64 base = logged.facts()["rows"_L1][0].toInteger();

        // Position (accounting for 2-cell Chinese characters), capture groups, case_sensitive and newest_first.
        const auto warns = program_->ask(u"terminal_read"_s,
                                         {{u"what"_s, u"output"_s},
                                          {u"find"_s, u"WARN (\\d+):(\\S+)"_s},
                                          {u"case_sensitive"_s, true},
                                          {u"newest_first"_s, true}});
        QVERIFY2(warns.ok, qPrintable(warns.texts.join(u'\n')));
        const QJsonArray found = warns.facts()["found"_L1].toArray();
        QCOMPARE(found.size(), 2);
        QCOMPARE(found[0]["row"_L1].toInteger(), base + 6);
        QCOMPARE(found[0]["groups"_L1].toArray(), (QJsonArray{u"99"_s, u"end"_s}));
        // "WARN 12:中文" -> W(0)A(1)R(2)N(3) (4)1(5)2(6):(7)中(8..9)文(10..11) -> end_column is 12.
        QCOMPARE(found[1]["row"_L1].toInteger(), base + 1);
        QCOMPARE(found[1]["column"_L1].toInt(), 0);
        QCOMPARE(found[1]["end_row"_L1].toInteger(), base + 1);
        QCOMPARE(found[1]["end_column"_L1].toInt(), 12);
        QCOMPARE(found[1]["groups"_L1].toArray(), (QJsonArray{u"12"_s, u"中文"_s}));

        // before and after context rows.
        const auto context = program_->ask(u"terminal_read"_s,
                                           {{u"what"_s, u"output"_s},
                                            {u"find"_s, u"WARN 12"_s},
                                            {u"before"_s, 1},
                                            {u"after"_s, 1}});
        QVERIFY(context.ok);
        QCOMPARE(context.facts()["found"_L1][0]["text"_L1].toString(),
                 u"boot ok\nWARN 12:中文 disk\nBEGIN job1"_s);

        // find + until across multiple rows.
        const auto block = program_->ask(u"terminal_read"_s,
                                         {{u"what"_s, u"output"_s},
                                          {u"find"_s, u"BEGIN (\\w+)"_s},
                                          {u"until"_s, u"END \\w+"_s}});
        QVERIFY2(block.ok, qPrintable(block.texts.join(u'\n')));
        const QJsonObject span = block.facts()["found"_L1].toArray().first().toObject();
        QCOMPARE(span["row"_L1].toInteger(), base + 2);
        QCOMPARE(span["column"_L1].toInt(), 0);
        QCOMPARE(span["end_row"_L1].toInteger(), base + 5);
        QCOMPARE(span["end_column"_L1].toInt(), 8);
        QCOMPARE(span["groups"_L1].toArray(), QJsonArray{u"job1"_s});
        QCOMPARE(span["text"_L1].toString(), u"BEGIN job1\n  part a\n  part b\nEND job1"_s);
    }

    void readsStyledSegments_data()
    {
        QTest::addColumn<bool>("fullScreen");
        QTest::newRow("normal screen") << false;
        QTest::newRow("full screen") << true;
    }
    void readsStyledSegments()
    {
        QFETCH(bool, fullScreen);
        if (fullScreen) {
            QVERIFY(run(u"fullscreen"_s, 0).ok);
            QTRY_VERIFY(pane_->session().terminal()->access([](const terminal_core::Terminal& t) { return t.alternateScreen(); }));
            QTRY_VERIFY(shown().contains(u"Choice 2"_s));
        } else {
            QVERIFY(run(u"styled"_s).ok);
        }

        const auto read = program_->ask(u"terminal_read"_s,
                                        fullScreen ? QJsonObject{{u"form"_s, u"styled"_s}}
                                                   : QJsonObject{{u"what"_s, u"output"_s}, {u"form"_s, u"styled"_s}});
        QVERIFY2(read.ok, qPrintable(read.texts.join(u'\n')));
        const QJsonArray rows = read.facts()["styled"_L1].toArray();
        QCOMPARE(rows.size(), 3);
        if (fullScreen)
            QCOMPARE(rows[0]["row"_L1].toInt(), 0);

        // Plain default-styled segments carry only column and text.
        const QJsonObject plain = rows[0]["segments"_L1].toArray().first().toObject();
        QCOMPARE(plain.keys(), (QStringList{u"column"_s, u"text"_s}));
        QCOMPARE(plain["column"_L1].toInt(), 0);

        // The highlighted row stands out by inverse: true.
        const QJsonArray middle = rows[1]["segments"_L1].toArray();
        QVERIFY(!middle.isEmpty());
        QCOMPARE(middle[0]["inverse"_L1].toBool(), true);
        QCOMPARE(middle[0]["text"_L1].toString(), fullScreen ? u"Choice 1"_s : u"> Selected"_s);
        if (!fullScreen) {
            QCOMPARE(middle.size(), 2);
            QCOMPARE(middle[1].toObject().keys(), (QStringList{u"column"_s, u"text"_s}));
            const QJsonArray third = rows[2]["segments"_L1].toArray();
            QCOMPARE(third[0]["bold"_L1].toBool(), true);
            QVERIFY(third[0]["foreground"_L1].toString().startsWith(u'#'));
            QCOMPARE(third.last()["link"_L1].toString(), u"https://example.com"_s);
        } else {
            QVERIFY(program_->ask(u"terminal_input"_s, {{u"text"_s, u"q"_s}}).ok);
        }
    }

    void readsEarlierCommandOutputsAndCommandList()
    {
        const auto first = run(u"echo alpha"_s);
        const auto second = run(u"echo beta"_s);
        const auto third = run(u"fail"_s);
        const auto fourth = run(u"echo delta"_s);
        QVERIFY(first.ok && second.ok && third.ok && fourth.ok);
        QCOMPARE(first.facts()["command_number"_L1].toInt(), 1);
        QCOMPARE(fourth.facts()["command_number"_L1].toInt(), 4);

        // -2 is the command before the last; -3 is the one before that ("beta").
        QCOMPARE(program_->ask(u"terminal_read"_s, {{u"what"_s, u"output"_s}, {u"command"_s, -2}}).text(), QString());
        const auto twoBefore = program_->ask(u"terminal_read"_s, {{u"what"_s, u"output"_s}, {u"command"_s, -3}});
        QVERIFY(twoBefore.ok);
        QCOMPARE(twoBefore.text(), u"beta"_s);
        QCOMPARE(twoBefore.facts()["command_number"_L1].toInt(), 2);
        QCOMPARE(program_->ask(u"terminal_read"_s, {{u"command"_s, 1}}).text(), u"alpha"_s);

        const auto listed = program_->ask(u"terminal_read"_s, {{u"what"_s, u"commands"_s}});
        QVERIFY(listed.ok);
        const QJsonArray commands = listed.facts()["commands"_L1].toArray();
        QCOMPARE(commands.size(), 4);
        QCOMPARE(commands[0]["number"_L1].toInt(), 1);
        QCOMPARE(commands[0]["command"_L1].toString(), u"echo alpha"_s);
        QCOMPARE(commands[0]["exit_code"_L1].toInt(), 0);
        QCOMPARE(commands[0]["rows"_L1].toArray().size(), 2);
        QCOMPARE(commands[2]["number"_L1].toInt(), 3);
        QCOMPARE(commands[2]["exit_code"_L1].toInt(), 3);
        QVERIFY(!commands[2].toObject().contains("rows"_L1));

        // Once old rows scroll out of history, requesting that command's output explains so.
        pane_->session().terminal()->access([](terminal_core::Terminal& t) { t.setHistoryLimit(10, 64 * 1024); });
        QVERIFY(run(u"many"_s).ok);
        const auto gone = program_->ask(u"terminal_read"_s, {{u"what"_s, u"output"_s}, {u"command"_s, 1}});
        QVERIFY(!gone.ok);
        QVERIFY2(gone.texts.value(0).contains("history"_L1), qPrintable(gone.texts.value(0)));
        const auto lost = program_->ask(u"terminal_read"_s, {{u"what"_s, u"history"_s}, {u"from"_s, 0}, {u"rows"_s, 1}});
        QVERIFY(lost.facts().contains("gone"_L1));
        QCOMPARE(lost.text(), QString()); // Not other rows instead.
    }

    void continuesReadingFromNextRow()
    {
        QVERIFY(run(u"echo earlier"_s).ok);
        const auto firstRead = program_->ask(u"terminal_read"_s);
        QVERIFY(firstRead.ok);
        QVERIFY(firstRead.text().contains(u"earlier"_s));
        const qint64 next = firstRead.facts()["next"_L1].toInteger();

        QVERIFY(run(u"echo fresher"_s).ok);
        const auto incremental = program_->ask(u"terminal_read"_s, {{u"what"_s, u"history"_s}, {u"from"_s, next}});
        QVERIFY(incremental.ok);
        QVERIFY2(incremental.text().contains(u"fresher"_s), qPrintable(incremental.text()));
        QVERIFY2(!incremental.text().contains(u"earlier"_s), qPrintable(incremental.text()));
    }

    void runsInputStepsAndStopsWhenWaitTimesOut()
    {
        const auto started = run(u"ask2"_s, 0);
        QVERIFY(started.ok);
        const auto finished = program_->ask(
            u"terminal_input"_s,
            {{u"steps"_s, QJsonArray{
                              QJsonObject{{u"wait"_s, u"Name\\? "_s}},
                              QJsonObject{{u"text"_s, u"Alice"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}},
                              QJsonObject{{u"wait"_s, u"Role for Alice\\?"_s}},
                              QJsonObject{{u"text"_s, u"Admin"_s}},
                              QJsonObject{{u"keys"_s, QJsonArray{u"Enter"_s}}},
                              QJsonObject{{u"wait"_s, u"Created Alice \\(Admin\\)"_s}}}}});
        QVERIFY2(finished.ok, qPrintable(finished.texts.join(u'\n')));
        QCOMPARE(finished.facts()["done"_L1].toInt(), 6);
        QVERIFY2(finished.text().contains(u"Created Alice (Admin)"_s), qPrintable(finished.text()));
        QTRY_VERIFY(!pane_->session().shell().running());

        // When a wait step never matches, stops right there and tells how far it got, with the screen.
        QVERIFY(run(u"ask2"_s, 0).ok);
        const auto stopped = program_->ask(
            u"terminal_input"_s,
            {{u"steps"_s, QJsonArray{
                              QJsonObject{{u"wait"_s, u"Name\\?"_s}},
                              QJsonObject{{u"text"_s, u"Bob"_s}, {u"keys"_s, QJsonArray{u"Enter"_s}}},
                              QJsonObject{{u"wait"_s, u"NoSuchPrompt"_s}, {u"seconds"_s, 1}},
                              QJsonObject{{u"text"_s, u"NeverTyped"_s}}}}});
        QVERIFY2(stopped.ok, qPrintable(stopped.texts.join(u'\n')));
        QCOMPARE(stopped.facts()["done"_L1].toInt(), 2);
        QVERIFY2(stopped.text().contains(u"Role for Bob?"_s), qPrintable(stopped.text()));
        QVERIFY(!shown().contains(u"NeverTyped"_s));

        // Which of the two would come first?
        const auto unclear = program_->ask(u"terminal_input"_s, {{u"steps"_s, QJsonArray{QJsonObject{{u"wait"_s, u"x"_s}, {u"text"_s, u"NeverTyped"_s}}}}});
        QVERIFY(!unclear.ok);
        QVERIFY(!shown().contains(u"NeverTyped"_s));
    }

    void doesNotTypeIntoTheTerminalItRunsInUnlessTold()
    {
        const PaneId pane = windows_->model().tab(tab_)->activePane;
        AiProgram inside(directory_->path(), pane);
        QVERIFY(inside.ask(u"terminal_read"_s).ok);
        for (const auto& [tool, arguments] : {std::pair{u"terminal_run"_s, QJsonObject{{u"command"_s, u"echo no"_s}}},
                                              std::pair{u"terminal_input"_s, QJsonObject{{u"text"_s, u"no"_s}}},
                                              std::pair{u"terminal_wait"_s, QJsonObject{}}})
            QVERIFY2(!inside.ask(tool, arguments).ok, qPrintable(tool));
        QVERIFY(inside.ask(u"terminal_input"_s, {{u"text"_s, u"wanted"_s}, {u"target"_s, shortId(pane)}}).ok);
        QVERIFY(shown().endsWith("wanted"_L1));
    }

    void sendsMouseAndPasteWhenAppropriate()
    {
        bool askedConfirmation = false;
        connect(pane_, &TerminalPane::pasteNeedsConfirmation, this, [&] { askedConfirmation = true; });

        // Without mouse tracking, click fails and names how many prior steps completed.
        const auto beforeRead = program_->ask(u"terminal_read"_s);
        const qint64 promptRow = beforeRead.facts()["cursor"_L1]["row"_L1].toInteger();
        const auto refused = program_->ask(
            u"terminal_input"_s,
            {{u"steps"_s, QJsonArray{
                              QJsonObject{{u"text"_s, u"hi"_s}},
                              QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, promptRow}, {u"column"_s, 0}}}}}}});
        QVERIFY(!refused.ok);
        QVERIFY2(refused.texts.value(0).contains(u"1 steps were done"_s), qPrintable(refused.texts.value(0)));
        QVERIFY(program_->ask(u"terminal_input"_s, {{u"keys"_s, QJsonArray{u"Ctrl+U"_s}}}).ok);

        // Start a program that requests mouse tracking and bracketed paste.
        QVERIFY(run(u"mouse"_s, 0).ok);
        QTRY_VERIFY(pane_->session().terminal()->access([](const terminal_core::Terminal& t) { return t.wantsMouse(); }));
        const auto mouseRead = program_->ask(u"terminal_read"_s);
        const qint64 targetRow = mouseRead.facts()["cursor"_L1]["row"_L1].toInteger();
        const qint64 top = pane_->session().terminal()->access([](terminal_core::Terminal& t) { return t.numberOfRow(0); });
        const int y1Based = int(targetRow - top) + 1;
        shell_->takeReceived();

        // Multiline paste sends without asking confirmation.
        const auto pasted = program_->ask(u"terminal_input"_s, {{u"paste"_s, u"line A\nline B"_s}});
        QVERIFY2(pasted.ok, qPrintable(pasted.texts.join(u'\n')));
        QVERIFY(!askedConfirmation);
        QCOMPARE(shell_->takeReceived(), "\x1b[200~line A\nline B\x1b[201~"_ba);

        // Click sends press + release at cell center (1-based SGR coordinates), scroll sends wheel presses.
        const auto clicked = program_->ask(
            u"terminal_input"_s,
            {{u"steps"_s, QJsonArray{
                              QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, targetRow}, {u"column"_s, 4}, {u"button"_s, u"left"_s}}}},
                              QJsonObject{{u"scroll"_s, QJsonObject{{u"row"_s, targetRow}, {u"column"_s, 4}, {u"lines"_s, -2}}}}}}});
        QVERIFY2(clicked.ok, qPrintable(clicked.texts.join(u'\n')));
        const QByteArray expectedMouse = "\x1b[<0;5;" + QByteArray::number(y1Based) + "M"
                                         + "\x1b[<0;5;" + QByteArray::number(y1Based) + "m"
                                         + "\x1b[<64;5;" + QByteArray::number(y1Based) + "M"
                                         + "\x1b[<64;5;" + QByteArray::number(y1Based) + "M";
        QCOMPARE(shell_->takeReceived(), expectedMouse);

        QVERIFY(program_->ask(u"terminal_input"_s, {{u"text"_s, u"q"_s}}).ok);
        QTRY_VERIFY(!pane_->session().shell().running());
    }

    void waitsForFirstOfSeveralTerminalsAndSupportsZeroSeconds()
    {
        TerminalPane* firstPane = pane_;
        Shell* firstShell = shell_;
        const QString firstId = program_->ask(u"terminal_read"_s).facts()["terminal"_L1].toString();

        windows_->addTab(windows_->context().window, {.title = u"second"_s, .contentType = u"terminal.ssh"_s});
        QTRY_VERIFY(pane_ != firstPane);
        Shell* secondShell = shell_;
        const QString secondId = program_->ask(u"terminal_read"_s).facts()["terminal"_L1].toString();
        QVERIFY(firstId != secondId);

        const auto run1 = program_->ask(u"terminal_run"_s, {{u"target"_s, firstId}, {u"command"_s, u"sleep"_s}, {u"seconds"_s, 0}});
        const auto run2 = program_->ask(u"terminal_run"_s, {{u"target"_s, secondId}, {u"command"_s, u"sleep"_s}, {u"seconds"_s, 0}});
        QVERIFY(run1.ok && run2.ok);
        QCOMPARE(run1.facts()["command_number"_L1].toInt(), 1);
        QCOMPARE(run2.facts()["command_number"_L1].toInt(), 1);
        QTRY_VERIFY(firstPane->session().shell().running() && pane_->session().shell().running());

        const int waitingBoth = program_->start(u"terminal_wait"_s, {{u"targets"_s, QJsonArray{firstId, secondId}}});
        QTRY_COMPARE(waiting(), 2);
        secondShell->say("winner\r\n");
        secondShell->end(0);
        const auto won = program_->reply(waitingBoth);
        QVERIFY2(won.ok, qPrintable(won.texts.join(u'\n')));
        QCOMPARE(won.facts()["terminal"_L1].toString(), secondId);
        QCOMPARE(won.facts()["result"_L1].toString(), u"command ended"_s);
        QCOMPARE(won.facts()["command_number"_L1].toInt(), 1);
        QCOMPARE(won.text(), u"begun\nwinner"_s);

        // First terminal is still running at column 0 ("begun\r\n"); quiet_ms detects silence anyway.
        const auto quiet = program_->ask(u"terminal_wait"_s, {{u"target"_s, firstId}, {u"quiet_ms"_s, 50}});
        QVERIFY(quiet.ok);
        QVERIFY2(quiet.facts()["result"_L1].toString().contains(u"quiet"_s), qPrintable(quiet.facts()["result"_L1].toString()));

        firstShell->say("later\r\n");
        firstShell->end(0);
        const auto finishedFirst = program_->ask(u"terminal_wait"_s, {{u"target"_s, firstId}});
        QVERIFY(finishedFirst.ok);
        QCOMPARE(program_->ask(u"terminal_read"_s, {{u"target"_s, firstId}, {u"command"_s, 1}}).text(), u"begun\nlater"_s);
    }

private:
    AiProgram::Reply run(const QString& command, int seconds = 9)
    {
        return program_->ask(u"terminal_run"_s, {{u"command"_s, command}, {u"seconds"_s, seconds}});
    }
    // For what the program does next to come after the call, not before it.
    qsizetype waiting() const { return access_->findChildren<TerminalWait*>().size(); }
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
