// SPDX-License-Identifier: MIT
// Real shells, with a home directory of the test's own instead of the user's.
#include "platform/windows/conpty_transport.hpp"
#include "platform/windows/system_probe.hpp"
#include "terminal/profiles/local_profiles.hpp"
#include "terminal/profiles/shell_paths.hpp"
#include "terminal/shell_integration/shell_integration.hpp"
#include "terminal/shell_integration/unix_shell.hpp"

#include <terminal_core/shared_terminal.hpp>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using terminal_core::SharedTerminal;
using terminal_core::Terminal;

class ShellIntegrationTest : public QObject {
    Q_OBJECT

private slots:
    void reportsTheDirectory_data()
    {
        QTest::addColumn<QString>("shell");
        QTest::addColumn<QString>("options");
        QTest::addColumn<QString>("change");
        QTest::newRow("cmd") << u"cmd"_s << QString() << u"cd \"%1\""_s;
        // Without the user's profile, which may do anything.
        QTest::newRow("Windows PowerShell") << u"powershell"_s << u" -NoProfile"_s << u"cd '%1'"_s;
        QTest::newRow("PowerShell") << u"pwsh"_s << u" -NoProfile"_s << u"cd '%1'"_s;
        QTest::newRow("Git Bash") << u"git-bash"_s << QString() << u"cd '%1'"_s;
    }
    void reportsTheDirectory()
    {
        QFETCH(QString, shell);
        QFETCH(QString, options);
        QFETCH(QString, change);
        const auto profiles = detectProfiles(SystemProbe());
        const auto profile = std::ranges::find(profiles, shell, &TerminalProfile::id);
        if (profile == profiles.end())
            QSKIP("Not installed here.");

        const QTemporaryDir home;
        const QString there = home.filePath(u"100% \u4e2d"_s);
        QVERIFY(QDir().mkpath(there));
        // A prompt that shows a variable and how each part of a pipeline ended.
        const QByteArray ownFiles = "PS1='mine> '\nPROMPT_COMMAND='printf \"[%s]\" \"${PIPESTATUS[*]}\"'\n";
        QFile own(home.filePath(u".bash_profile"_s));
        QVERIFY(own.open(QIODevice::WriteOnly) && own.write(ownFiles) > 0);
        own.close();

        LocalProgram program{profile->commandLine + options, home.path()};
        program.environment.insert(u"HOME"_s, home.path());
        prepareShell(program, {}, true);
        if (shell == u"powershell" || shell == u"pwsh") {
            // Its history is the user's, wherever the home directory is.
            const auto start = u" -Command \""_s;
            const qsizetype at = program.commandLine.indexOf(start);
            QVERIFY2(at >= 0, qPrintable(program.commandLine));
            program.commandLine.insert(at + start.size(), u"Set-PSReadLineOption -HistorySaveStyle SaveNothing; $code = 'mine'; function prompt { $code + '> ' }; "_s);
        }
        SharedTerminal terminal({}, {});
        QByteArray output;
        std::mutex mutex;
        std::atomic<bool> ended = false;
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [&](QByteArrayView bytes) {
            const std::lock_guard lock(mutex);
            output += bytes;
            terminal.write(bytes);
        };
        callbacks.ended = [&](const TransportEnd&) { ended = true; };
        const auto count = [&](const char* sequence) {
            const std::lock_guard lock(mutex);
            return output.count(sequence);
        };
        QString error;
        const auto transport = ConptyTransport::start(program, {120, 30, 8, 16}, callbacks, &error);
        QVERIFY2(transport, qPrintable(error));
        const auto directory = [&] {
            const QString reported = terminal.access([](Terminal& shown) { return shown.workingDirectory(); });
            return QDir(ShellPaths(profile->commandLine, SystemProbe()).toWindows(reported)).canonicalPath();
        };
        const auto text = [&] {
            return terminal.access([](Terminal& shown) {
                shown.selectAll();
                return shown.selectedText();
            });
        };
        QTRY_COMPARE_WITH_TIMEOUT(directory(), QDir(home.path()).canonicalPath(), 20000);
        QTRY_VERIFY(count("\x1b]133;B") > 0);
        QVERIFY2(!text().contains(u"133;"), qPrintable(text())); // Nothing of it shows.
        transport->write((change.arg(QDir::toNativeSeparators(there)) + u'\r').toUtf8());
        QTRY_COMPARE_WITH_TIMEOUT(directory(), QDir(there).canonicalPath(), 10000);
        QTRY_COMPARE(count("\x1b]133;B"), 2);
        QCOMPARE(count("\x1b]133;A"), 2); // Once for each prompt.
        // The user's own prompt still counts.
        if (shell != u"cmd")
            QVERIFY2(text().contains(u"mine> "_s), qPrintable(text()));
        if (shell == u"git-bash") {
            QVERIFY(own.open(QIODevice::ReadOnly));
            QCOMPARE(own.readAll(), ownFiles);
            transport->write("false | true\r");
            QTRY_VERIFY2(text().contains(u"[1 0]mine>"_s), qPrintable(text()));
        }
        transport->close();
        QTRY_VERIFY(ended); // Then its directory can be removed.
    }

    void whatIsTypedAfterASixelImageStaysAtThePrompt_data()
    {
        QTest::addColumn<QString>("shell");
        QTest::addColumn<QString>("options");
        QTest::newRow("cmd") << u"cmd"_s << u" /d"_s;
        QTest::newRow("Windows PowerShell") << u"powershell"_s << u" -NoProfile"_s;
        QTest::newRow("PowerShell") << u"pwsh"_s << u" -NoProfile"_s;
    }
    void whatIsTypedAfterASixelImageStaysAtThePrompt()
    {
        QFETCH(QString, shell);
        QFETCH(QString, options);
        const auto profiles = detectProfiles(SystemProbe());
        const auto profile = std::ranges::find(profiles, shell, &TerminalProfile::id);
        if (profile == profiles.end())
            QSKIP("Not installed here.");
        const QTemporaryDir home;
        // 162 pixels high: eleven rows here, and nine for the console.
        QFile image(home.filePath(u"image"_s));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.write("\x1bPq#1" + QByteArray("~-").repeated(26) + "~\x1b\\\n");
        image.close();
        LocalProgram program{profile->commandLine + options, home.path()};
        program.environment.insert(u"PROMPT"_s, u"mine$G "_s);
        prepareShell(program, {}, true);
        if (shell != u"cmd") {
            const auto start = u" -Command \""_s;
            const qsizetype at = program.commandLine.indexOf(start);
            QVERIFY2(at >= 0, qPrintable(program.commandLine));
            program.commandLine.insert(at + start.size(), u"Set-PSReadLineOption -HistorySaveStyle SaveNothing; function prompt { 'mine> ' }; "_s);
        }

        terminal_core::Options screen;
        screen.size = {80, 30, 8, 16};
        screen.imageBytes = 1024 * 1024;
        std::mutex starting;
        std::unique_ptr<ConptyTransport> transport;
        terminal_core::Events events;
        events.reported = [&](QByteArrayView bytes) { transport->write(bytes); };
        SharedTerminal terminal(screen, events);
        std::atomic<bool> ended = false;
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [&](QByteArrayView bytes) {
            const std::lock_guard wait(starting);
            terminal.write(bytes);
        };
        callbacks.ended = [&](const TransportEnd&) { ended = true; };
        QString error;
        {
            const std::lock_guard hold(starting);
            transport = ConptyTransport::start(program, screen.size, callbacks, &error);
        }
        QVERIFY2(transport, qPrintable(error));
        const auto text = [&] {
            return terminal.access([](Terminal& shown) {
                shown.selectAll();
                const QString all = shown.selectedText();
                shown.clearSelection();
                return all;
            });
        };
        QTRY_VERIFY2_WITH_TIMEOUT(text().contains(u"mine>"_s), qPrintable(text()), 8000);
        transport->write("type image\r");
        QTRY_COMPARE_WITH_TIMEOUT(text().count(u"mine>"_s), 2, 10000);
        transport->write("words");
        QTRY_VERIFY(text().contains(u"words"_s));
        QVERIFY2(text().endsWith(u"mine> words"_s), qPrintable(text()));
        transport->close();
        QTRY_VERIFY(ended);
    }

    // The functions of WSL, which not every computer has, in Git Bash.
    void namesTheFilesToTransfer()
    {
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");
        const QTemporaryDir home;
        const QString file = home.filePath(u"it's; 100% \u4e2d"_s);
        QFile written(file);
        QVERIFY(written.open(QIODevice::WriteOnly));
        written.close();

        LocalProgram program{bash->commandLine, home.path()};
        program.environment.insert(u"HOME"_s, home.path());
        prepareShell(program, {}, true);
        program.environment.insert(u"MUXORA_FILES"_s, u"key"_s);
        std::mutex mutex;
        QStringList commands;
        terminal_core::Events events;
        events.unknownCommand = [&](const QString& command) {
            const std::lock_guard lock(mutex);
            commands << command;
        };
        SharedTerminal terminal({}, events);
        std::atomic<bool> ended = false;
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [&](QByteArrayView bytes) { terminal.write(bytes); };
        callbacks.ended = [&](const TransportEnd&) { ended = true; };
        QString error;
        const auto transport = ConptyTransport::start(program, {120, 30, 8, 16}, callbacks, &error);
        QVERIFY2(transport, qPrintable(error));
        const ShellPaths paths(bash->commandLine, SystemProbe());
        // What it asked for last, with paths as Windows names them.
        const auto asked = [&](bool toUser) {
            const std::lock_guard lock(mutex);
            const auto transfer = commands.isEmpty() ? std::nullopt : ShellTransfer::parse(commands.last(), u"key"_s);
            return transfer && transfer->toUser == toUser ? QFileInfo(paths.toWindows(transfer->paths.value(0))).canonicalFilePath() : QString();
        };
        const auto shown = [&] {
            return terminal.access([](Terminal& all) {
                all.selectAll();
                return all.selectedText();
            });
        };
        transport->write("sz -b missing it*\r");
        QTRY_COMPARE_WITH_TIMEOUT(asked(true), QFileInfo(file).canonicalFilePath(), 20000);
        QVERIFY(shown().contains(u"sz: cannot open missing"_s));
        QVERIFY(!ShellTransfer::parse(commands.last(), u"another"_s));
        transport->write("rz\r");
        QTRY_COMPARE(asked(false), QFileInfo(home.path()).canonicalFilePath());
        // Without its last character it would be the folder that exists.
        transport->write("mkdir a a$'\\n'; cd a$'\\n'; rz\r");
        QTRY_VERIFY(shown().contains(u"rz: cannot name"_s));
        QCOMPARE(commands.size(), 2);
        transport->close();
        QTRY_VERIFY(ended); // Then its directory can be removed.
    }

    // With Git Bash as the shell of the account.
    void startsTheShellOfAServer()
    {
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");
        const QTemporaryDir home;
        const QString there = home.filePath(u"it's 100% \u4e2d!"_s);
        QVERIFY(QDir().mkpath(there));
        const auto write = [&home](const QString& name, const QByteArray& text) {
            QFile file(home.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) > 0);
        };
        write(u".bash_profile"_s, "PS1='mine> '\n");
        write(u".bash_logout"_s, "echo bye > ~/left\n");

        // After what a file that the shell reads for commands may write.
        const RemoteShell shell = remoteShell({.directory = there, .asksForVariables = true});
        LocalProgram program{QProcess::splitCommand(bash->commandLine).first(), home.path()};
        program.commandLine = u'"' + program.commandLine + u"\" -c \"eval \\\"$COMMAND\\\"\""_s;
        program.environment.insert(u"COMMAND"_s, u"echo noise; "_s + QString::fromUtf8(shell.command));
        program.environment.insert(u"SHELL"_s, u"/usr/bin/bash"_s);
        program.environment.insert(u"HOME"_s, home.path());
        SharedTerminal terminal({}, {});
        std::atomic<bool> ended = false;
        TerminalTransport::Callbacks callbacks;
        callbacks.received = [&](QByteArrayView bytes) { terminal.write(bytes); };
        callbacks.ended = [&](const TransportEnd&) { ended = true; };
        QString error;
        const auto transport = ConptyTransport::start(program, {120, 30, 8, 16}, callbacks, &error);
        QVERIFY2(transport, qPrintable(error));
        const auto text = [&] {
            return terminal.access([](Terminal& shown) {
                shown.selectAll();
                return shown.selectedText();
            });
        };
        const auto directory = [&] {
            const QString reported = terminal.access([](Terminal& shown) { return shown.workingDirectory(); });
            return QDir(ShellPaths(bash->commandLine, SystemProbe()).toWindows(reported)).canonicalPath();
        };
        transport->write(remoteVariables({u"lent=it's 1"_s, u"two=2"_s}));
        QTRY_COMPARE_WITH_TIMEOUT(directory(), QDir(there).canonicalPath(), 20000);
        QTRY_VERIFY2(text().contains(u"mine>"_s), qPrintable(text()));
        QVERIFY2(!text().contains(u"noise"_s) && !text().contains(u"muxora"_s), qPrintable(text()));
        transport->write("echo \"<$lent>\"\r");
        QTRY_VERIFY2(text().contains(u"<it's 1>"_s), qPrintable(text()));
        transport->write("logout\r"); // Which only a login shell knows.
        QTRY_VERIFY(ended);
        QVERIFY(QFile::exists(home.filePath(u"left"_s)));
    }

    void runsInTmux_data()
    {
        QTest::addColumn<QByteArray>("version");
        QTest::addColumn<bool>("there");
        QTest::newRow("there") << QByteArray("3.5a") << true;
        QTest::newRow("too old") << QByteArray("1.7") << false;
        QTest::newRow("missing") << QByteArray() << false;
    }
    // One that only says what it is told, and that only a login shell finds.
    void runsInTmux()
    {
        QFETCH(QByteArray, version);
        QFETCH(bool, there);
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");
        const QTemporaryDir home;
        QVERIFY(QDir(home.path()).mkpath(u"tools"_s) && QDir(home.path()).mkpath(u"@reports@"_s));
        const auto write = [&home](const QString& name, const QByteArray& text) {
            QFile file(home.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) > 0);
        };
        write(u".bash_profile"_s, "PATH=~/tools:/usr/bin\necho hello\n");
        if (!version.isEmpty())
            write(u"tools/tmux"_s, "#!/bin/sh\n[ \"$1\" = -V ] && echo tmux " + version + " || echo \"[$* in ${PWD##*/}]\"\n");

        const RemoteShell shell = remoteShell({.directory = home.filePath(u"@reports@"_s), .reports = false,
                                               .tmuxSession = u"muxora-1"_s, .withoutTmux = u"It's not there!"_s});
        QProcess process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"SHELL"_s, u"/usr/bin/bash"_s);
        environment.insert(u"HOME"_s, home.path());
        process.setProcessEnvironment(environment);
        process.start(QProcess::splitCommand(bash->commandLine).first(), {u"-c"_s, u"eval \"$0\""_s, QString::fromUtf8(shell.command)});
        process.write("echo \"<${PWD##*/}>\"\n"); // For the shell, if there is one.
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished());
        const QByteArray output = process.readAllStandardOutput();
        QCOMPARE(output.contains("[new-session -A -s muxora-1 in @reports@]"), there);
        QCOMPARE(output.contains("It's not there!"), !there);
        QCOMPARE(output.contains("<@reports@>"), !there);
    }

    void reportsRemoteDirectoryFailure()
    {
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");
        const QTemporaryDir home;
        const QString missing = home.filePath(u"no-such-muxora-directory"_s);
        const RemoteShell shell = remoteShell({.directory = missing, .reports = false});
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"SHELL"_s, u"/usr/bin/bash"_s);
        environment.insert(u"HOME"_s, home.path());
        process.setProcessEnvironment(environment);
        process.start(QProcess::splitCommand(bash->commandLine).first(), {u"-c"_s, u"eval \"$0\""_s, QString::fromUtf8(shell.command)});
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished());
        const QByteArray output = process.readAllStandardOutput();
        QVERIFY2(output.contains("no-such-muxora-directory"), output.constData());
    }

    void leavesOtherProgramsAlone_data()
    {
        QTest::addColumn<QString>("command");
        QTest::newRow("no shell") << u"python.exe"_s;
        QTest::newRow("PowerShell with a command") << u"pwsh.exe -NoExit -Command ls"_s;
        QTest::newRow("PowerShell with a file") << u"powershell.exe -File \"C:\\a b.ps1\""_s;
        QTest::newRow("Bash with a command") << u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -l -c ls"_s;
        QTest::newRow("Bash with a script") << u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -l run.sh"_s;
        QTest::newRow("WSL with a command") << u"wsl.exe -d Debian -- top"_s;
        QTest::newRow("WSL with a program") << u"wsl.exe top"_s;
        QTest::newRow("nothing") << QString();
    }
    void leavesOtherProgramsAlone()
    {
        QFETCH(QString, command);
        LocalProgram program{command, {}};
        const QProcessEnvironment before = program.environment;
        prepareShell(program, u"C:\\work"_s, true);
        QCOMPARE(program.commandLine, command);
        QVERIFY(program.environment == before);
    }

    void canBeTurnedOff_data()
    {
        QTest::addColumn<QString>("command");
        QTest::newRow("cmd") << u"C:\\Windows\\System32\\cmd.exe"_s;
        QTest::newRow("PowerShell") << u"\"C:\\Program Files\\PowerShell\\7\\pwsh.exe\" -NoLogo"_s;
        QTest::newRow("Git Bash") << u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -i -l"_s;
        QTest::newRow("WSL") << u"wsl.exe -d Debian --cd ~"_s;
    }
    void canBeTurnedOff()
    {
        QFETCH(QString, command);
        LocalProgram program{command, {}};
        const QProcessEnvironment before = program.environment;
        prepareShell(program, {}, false);
        QCOMPARE(program.commandLine, command);
        QVERIFY(program.environment == before);
    }

    void fishIntegrationScriptAvoidsRemoteTranslatedControlChars()
    {
        const QString script = unixShellScript();
        QVERIFY(script.contains(u"*/fish|fish)"_s));
        QVERIFY(script.contains(u"__muxora_cwd"_s));
        QVERIFY(!script.contains(u"@fish@"_s));
        for (const QChar forbidden : {QChar('\v'), QChar('\f'), QChar('\a'), QChar('\b')})
            QVERIFY(!script.contains(forbidden));

        const RemoteShell remote = remoteShell({.reports = true});
        QVERIFY(remote.command.contains("__muxora_cwd"));
    }

    void startsFishInlineAndFallsBackWhenFlagUnsupported_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("inline -C without temp files") << 0;
        QTest::newRow("unsupported -C falls back to plain login") << 1;
        QTest::newRow("supports -C without -N falls back without running config twice") << 2;
    }

    void startsFishInlineAndFallsBackWhenFlagUnsupported()
    {
        QFETCH(int, mode);
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");

        const QTemporaryDir home;
        const QTemporaryDir tmp;
        QVERIFY(home.isValid() && tmp.isValid());
        QVERIFY(QDir(home.path()).mkpath(u"bin"_s));
        const QString fakeFish = home.filePath(u"bin/fish"_s);
        const QString configRuns = home.filePath(u"config-runs.log"_s);
        QFile scriptFile(fakeFish);
        QVERIFY(scriptFile.open(QIODevice::WriteOnly));
        if (mode == 0) {
            scriptFile.write(
                "#!/bin/sh\n"
                "if [ \"$1\" = -N ] && [ \"$2\" = -C ]; then exit 0; fi\n"
                "if [ \"$1\" = -l ] && [ \"$2\" = -C ]; then\n"
                "  printf 'INLINE_OK:%s\\n' \"$3\"\n"
                "  exit 0\n"
                "fi\n"
                "printf 'UNEXPECTED:%s\\n' \"$*\"\n"
                "exit 1\n");
        } else if (mode == 1) {
            scriptFile.write(
                "#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  if [ \"$arg\" = -C ]; then exit 1; fi\n"
                "done\n"
                "printf 'FALLBACK_LOGIN:%s\\n' \"$*\"\n");
        } else {
            // Simulates fish that rejects -N while accepting -C (loading user config whenever -N is absent).
            scriptFile.write(
                "#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  if [ \"$arg\" = -N ]; then exit 1; fi\n"
                "done\n"
                "printf 'run\\n' >> \"$HOME/config-runs.log\"\n"
                "printf 'FALLBACK_LOGIN:%s\\n' \"$*\"\n");
        }
        scriptFile.close();

        const RemoteShell shell = remoteShell({.reports = true});
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"SHELL"_s, fakeFish);
        env.insert(u"HOME"_s, home.path());
        env.insert(u"TMPDIR"_s, tmp.path());
        process.setProcessEnvironment(env);
        process.start(QProcess::splitCommand(bash->commandLine).first(),
                      {u"-c"_s, u"eval \"$0\""_s, QString::fromUtf8(shell.command)});
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(15'000));
        const QByteArray output = process.readAllStandardOutput();
        if (mode == 0) {
            QVERIFY2(output.contains("INLINE_OK:"), output.constData());
            QVERIFY2(output.contains("__muxora_cwd"), output.constData());
            QVERIFY2(output.contains("mark-prompt"), output.constData());
        } else {
            QVERIFY2(output.contains("FALLBACK_LOGIN:-l"), output.constData());
            if (mode == 2) {
                QFile runs(configRuns);
                QVERIFY(runs.open(QIODevice::ReadOnly));
                QCOMPARE(runs.readAll().count('\n'), 1);
            }
        }
        QVERIFY(QDir(tmp.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    }

    void zshFallsBackCleanlyWhenTempDirCreationFails()
    {
        const auto profiles = detectProfiles(SystemProbe());
        const auto bash = std::ranges::find(profiles, u"git-bash"_s, &TerminalProfile::id);
        if (bash == profiles.end())
            QSKIP("Git Bash is not installed here.");

        const QTemporaryDir home;
        QVERIFY(home.isValid());
        QVERIFY(QDir(home.path()).mkpath(u"bin"_s));
        QFile fakeZsh(home.filePath(u"bin/zsh"_s));
        QVERIFY(fakeZsh.open(QIODevice::WriteOnly));
        fakeZsh.write("#!/bin/sh\nprintf 'ZSH_OK:%s|ZDOT=%s|ORIG=%s\\n' \"$*\" \"$ZDOTDIR\" \"$MUXORA_ZDOTDIR\"\n");
        fakeZsh.close();

        const RemoteShell shell = remoteShell({.reports = true});
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"SHELL"_s, home.filePath(u"bin/zsh"_s));
        env.insert(u"HOME"_s, home.path());
        env.insert(u"ZDOTDIR"_s, u"/orig/zdot"_s);
        // Unwritable/missing TMPDIR makes mktemp -d fail so start.sh must fall back to a plain login shell.
        env.insert(u"TMPDIR"_s, home.filePath(u"no-such-tmp-dir/sub"_s));
        process.setProcessEnvironment(env);
        process.start(QProcess::splitCommand(bash->commandLine).first(),
                      {u"-c"_s, u"eval \"$0\""_s, QString::fromUtf8(shell.command)});
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(15'000));
        const QByteArray output = process.readAllStandardOutput();
        QVERIFY2(output.contains("ZSH_OK:-l|ZDOT=/orig/zdot|ORIG="), output.constData());
    }
};

QTEST_GUILESS_MAIN(ShellIntegrationTest)
#include "shell_integration_test.moc"
