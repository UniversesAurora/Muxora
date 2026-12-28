#include "completion/command_completion.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using muxora::CommandCompletion;
using muxora::CommandHistory;
using muxora::LocalFiles;
using muxora::ShellHistoryEntry;
using terminal_core::CommandLine;

namespace {

QDateTime utcAt(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
}

QStringList textsOf(const QList<CommandCompletion::Candidate>& candidates)
{
    QStringList out;
    out.reserve(candidates.size());
    for (const auto& candidate : candidates)
        out.append(candidate.text);
    return out;
}

QString applyCandidate(const QString& input, const CommandCompletion::Candidate& candidate)
{
    QString copy = input;
    copy.replace(candidate.replaceOffset, candidate.replaceLength, candidate.insertText);
    return copy;
}

bool writeFile(const QString& path, const QByteArray& bytes = {})
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString seedBrokenHostFile(const QTemporaryDir& dir, const QString& host)
{
    {
        CommandHistory seed(dir.path(), 10, [] { return utcAt(1'000); });
        seed.record(host, {.command = u"true"_s, .at = utcAt(1'000)});
    }
    const QStringList files = QDir(dir.path()).entryList(QDir::Files);
    if (files.size() != 1)
        return {};
    const QString path = dir.filePath(files.first());
    return writeFile(path, "{ broken json") ? path : QString();
}

} // namespace

class CommandCompletionTest final : public QObject {
    Q_OBJECT

private slots:
    void staysDormantUntilCompletionOrRecordingNeedsData()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString broken = seedBrokenHostFile(dir, u"box"_s);
        QVERIFY(!broken.isEmpty());

        bool remoteAsked = false;
        bool directoryAsked = false;
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });

        const auto ssh = completion.addSession({
            .host = [] { return u"box"_s; },
            .listDirectory = [&](const QString&, const QString&, const std::stop_token&, auto done) {
                directoryAsked = true;
                done({});
            },
            .fetchRemoteHistory = [&](const std::stop_token&, auto done) {
                remoteAsked = true;
                done({});
            },
        });
        const auto serial = completion.addSession({
            .host = [] { return QString(); },
        });

        // Empty auto-trigger, non-integrated auto-trigger, broadcasting, missing prompt, and Telnet/serial do nothing.
        QCOMPARE(completion.complete(ssh, {.commandLine = CommandLine{.text = {}, .integrated = true}}),
                 CommandCompletion::Result{});
        QCOMPARE(completion.complete(ssh, {.commandLine = CommandLine{.text = u"git"_s, .integrated = false}}),
                 CommandCompletion::Result{});
        QCOMPARE(completion.complete(ssh, {.commandLine = CommandLine{.text = u"git"_s, .integrated = true},
                                           .broadcasting = true}),
                 CommandCompletion::Result{});
        QCOMPARE(completion.complete(ssh, {.commandLine = std::nullopt, .manual = true}),
                 CommandCompletion::Result{});
        QVERIFY(!completion.record(serial, u"git status"_s, u"/work"_s, 0, utcAt(2'000)));
        QCOMPARE(completion.complete(serial, {.commandLine = CommandLine{.text = u"git"_s, .integrated = true},
                                              .manual = true}),
                 CommandCompletion::Result{});

        QVERIFY(!remoteAsked);
        QVERIFY(!directoryAsked);
        QVERIFY(completion.historyProblem(u"box"_s).isEmpty());
        QVERIFY(QDir(dir.path()).entryList({u"invalid-*.json"_s}, QDir::Files).isEmpty());
    }

    void manualModeWithoutShellIntegration_data()
    {
        QTest::addColumn<QString>("lineText");
        QTest::addColumn<QString>("recordedCommand");
        QTest::addColumn<QString>("expectedReplacedLine");

        QTest::newRow("bare command line")
            << u"git st"_s << u"git status"_s << u"git status"_s;
        QTest::newRow("posix user prompt")
            << u"dev@prod:~/repo$ git st"_s << u"git status"_s << u"dev@prod:~/repo$ git status"_s;
        QTest::newRow("root hash prompt")
            << u"root@prod:/etc# systemctl re"_s << u"systemctl reload nginx"_s
            << u"root@prod:/etc# systemctl reload nginx"_s;
        QTest::newRow("zsh percent prompt")
            << u"box% cargo te"_s << u"cargo test"_s << u"box% cargo test"_s;
        QTest::newRow("powershell prompt")
            << u"PS C:\\work> git st"_s << u"git status"_s << u"PS C:\\work> git status"_s;
        QTest::newRow("bare shell redirection is not stripped as prompt")
            << u"echo hi > out"_s << u"echo hi > out.txt"_s << u"echo hi > out.txt"_s;
        QTest::newRow("fd redirection is not stripped as prompt")
            << u"make 2> build"_s << u"make 2> build.log"_s << u"make 2> build.log"_s;
        QTest::newRow("redirection after dollar prompt")
            << u"$ echo hi > out"_s << u"echo hi > out.txt"_s << u"$ echo hi > out.txt"_s;
    }

    void manualModeWithoutShellIntegration()
    {
        QFETCH(QString, lineText);
        QFETCH(QString, recordedCommand);
        QFETCH(QString, expectedReplacedLine);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        bool listedPaths = false;
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(20'000); });
        const auto session = completion.addSession({
            .host = [] { return u"legacy"_s; },
            .listDirectory = [&](const QString&, const QString&, const std::stop_token&, auto done) {
                listedPaths = true;
                done({.entries = {{.name = u"should-not-appear"_s, .isDirectory = false}}});
            },
        });
        QVERIFY(completion.record(session, recordedCommand, u"/srv"_s, 0, utcAt(10'000)));

        const auto result = completion.complete(session, {
            .commandLine = CommandLine{.text = lineText, .integrated = false},
            .manual = true,
        });
        QVERIFY(!listedPaths);
        QCOMPARE(result.candidates.size(), 1);
        QCOMPARE(result.candidates.first().kind, CommandCompletion::Candidate::Kind::History);
        QCOMPARE(applyCandidate(lineText, result.candidates.first()), expectedReplacedLine);
    }

    void mergesDeduplicatesAndRanksSources()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(50'000); });

        std::function<void(CommandCompletion::RemoteHistoryResult)> deliverRemote;
        const auto session = completion.addSession({
            .host = [] { return u"ssh:dev@box:22"_s; },
            .listDirectory = [](const QString&, const QString&, const std::stop_token&, auto done) {
                done({.entries = {
                    {.name = u"git-notes.txt"_s, .isDirectory = false, .executable = false},
                    {.name = u"my-git-tool"_s, .isDirectory = false, .executable = true},
                }});
            },
            .fetchRemoteHistory = [&](const std::stop_token&, auto done) {
                deliverRemote = std::move(done);
            },
        });
        QSignalSpy updatedSpy(&completion, &CommandCompletion::updated);

        // Leading-space commands are ignored and do not disturb transition scoring.
        QVERIFY(completion.record(session, u"git add ."_s, u"/repo"_s, 0, utcAt(10'000)));
        QVERIFY(!completion.record(session, u" export SECRET=1"_s, u"/repo"_s, 0, utcAt(15'000)));
        QVERIFY(completion.record(session, u"git commit -m fix"_s, u"/repo"_s, 0, utcAt(20'000)));

        // Reset transition context to "git add ." to verify sequence bonus after async merge.
        QVERIFY(completion.record(session, u"git add ."_s, u"/repo"_s, 0, utcAt(30'000)));

        const auto initial = completion.complete(session, {
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .directory = u"/repo"_s,
        });
        QVERIFY(initial.pending);
        QCOMPARE(textsOf(initial.candidates), (QStringList{u"git commit -m fix"_s, u"git add ."_s}));

        QVERIFY(bool(deliverRemote));
        deliverRemote({
            .entries = {
                // Duplicate of Muxora history: must not appear twice and must keep Muxora's `/repo` detail.
                {.command = u"git commit -m fix"_s, .count = 20, .lastUsed = utcAt(49'000), .order = 0},
                {.command = u"git status"_s, .count = 2, .lastUsed = utcAt(25'000), .order = 1},
                {.command = u"sudo git fetch"_s, .count = 10, .lastUsed = utcAt(49'000), .order = 2},
            },
        });
        QTRY_COMPARE(updatedSpy.count(), 1);
        QCOMPARE(updatedSpy.first().first().value<CommandCompletion::SessionId>(), session);

        const auto merged = completion.complete(session, {
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .directory = u"/repo"_s,
        });
        QVERIFY(!merged.pending);
        // `git commit` has followed `git add` before. All three prefix matches come before the fuzzy match (`sudo git fetch`).
        QCOMPARE(textsOf(merged.candidates),
                 (QStringList{u"git commit -m fix"_s, u"git add ."_s, u"git status"_s, u"sudo git fetch"_s}));
        QCOMPARE(merged.candidates[0].detail, u"/repo"_s);
        QCOMPARE(merged.candidates[0].matchRanges, (QList<muxora::FuzzyRange>{{0, 3}}));
    }

    // What was run before comes first, then what the command takes.
    void offersWhatACommandTakes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({.host = [] { return u"box"_s; }});
        QVERIFY(completion.record(session, u"git checkout main"_s, u"/work"_s, 0, utcAt(2'000)));

        const QString typed = u"git chec"_s;
        const auto candidates = completion.complete(session, {.commandLine = CommandLine{.text = typed}}).candidates;
        QVERIFY(candidates.size() >= 2);
        QCOMPARE(applyCandidate(typed, candidates[0]), u"git checkout main"_s);
        QCOMPARE(applyCandidate(typed, candidates[1]), u"git checkout"_s);
        QCOMPARE(candidates[1].kind, CommandCompletion::Candidate::Kind::Subcommand);
        QVERIFY(!candidates[1].detail.isEmpty());
        QCOMPARE(candidates[1].matchRanges, (QList<muxora::FuzzyRange>{{0, 4}}));
    }

    void formatsAndFiltersPaths_data()
    {
        QTest::addColumn<CommandCompletion::PathStyle>("style");
        QTest::addColumn<QString>("input");
        QTest::addColumn<QStringList>("expectedTexts");
        QTest::addColumn<QString>("expectedFirstApplied");

        QTest::newRow("bare command name does not list working directory files")
            << CommandCompletion::PathStyle::Unix
            << u"readme"_s
            << QStringList{}
            << QString();

        QTest::newRow("explicit ./ at command position keeps only directories and executables")
            << CommandCompletion::PathStyle::Unix
            << u"./"_s
            << QStringList{u"docs/"_s, u"my dir/"_s, u"run.sh"_s}
            << u"./docs/"_s;

        QTest::newRow("cd lists only directories")
            << CommandCompletion::PathStyle::Unix
            << u"cd "_s
            << QStringList{u"docs/"_s, u"my dir/"_s}
            << u"cd docs/"_s;

        QTest::newRow("dotfiles stay hidden until dot is typed")
            << CommandCompletion::PathStyle::Unix
            << u"cat ."_s
            << QStringList{u".env"_s}
            << u"cat .env"_s;

        QTest::newRow("unix unquoted escapes spaces and specials")
            << CommandCompletion::PathStyle::Unix
            << u"cat my"_s
            << QStringList{u"my dir/"_s, u"my file$1.txt"_s}
            << u"cat my\\ dir/"_s;

        QTest::newRow("unix unquoted file with dollar and space")
            << CommandCompletion::PathStyle::Unix
            << u"cat \"my f"_s
            << QStringList{u"my file$1.txt"_s}
            << u"cat \"my file\\$1.txt\""_s;

        QTest::newRow("unix single-quoted file with apostrophe closes quote")
            << CommandCompletion::PathStyle::Unix
            << u"cat 'o"_s
            << QStringList{u"o'hare.txt"_s, u"docs/"_s}
            << u"cat 'o'\\''hare.txt'"_s;

        QTest::newRow("option equals path replaces after equals")
            << CommandCompletion::PathStyle::Unix
            << u"app --config=./r"_s
            << QStringList{u"readme.md"_s, u"run.sh"_s, u"o'hare.txt"_s, u"my dir/"_s}
            << u"app --config=./readme.md"_s;

        QTest::newRow("windows unquoted path with spaces wraps whole token in single quotes")
            << CommandCompletion::PathStyle::Windows
            << u"Get-Content sub\\my"_s
            << QStringList{u"my dir\\"_s, u"my file$1.txt"_s}
            << u"Get-Content 'sub\\my dir\\'"_s;

        QTest::newRow("windows single-quoted file doubles apostrophe and closes quote")
            << CommandCompletion::PathStyle::Windows
            << u"Get-Content 'o'"_s
            << QStringList{u"o'hare.txt"_s, u"docs\\"_s}
            << u"Get-Content 'o''hare.txt'"_s;
    }

    void formatsAndFiltersPaths()
    {
        QFETCH(CommandCompletion::PathStyle, style);
        QFETCH(QString, input);
        QFETCH(QStringList, expectedTexts);
        QFETCH(QString, expectedFirstApplied);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local"_s; },
            .pathStyle = style,
            .listDirectory = [](const QString&, const QString&, const std::stop_token&, auto done) {
                done({.entries = {
                    {.name = u".env"_s, .isDirectory = false, .executable = false},
                    {.name = u"docs"_s, .isDirectory = true, .executable = true},
                    {.name = u"my dir"_s, .isDirectory = true, .executable = true},
                    {.name = u"my file$1.txt"_s, .isDirectory = false, .executable = false},
                    {.name = u"o'hare.txt"_s, .isDirectory = false, .executable = false},
                    {.name = u"readme.md"_s, .isDirectory = false, .executable = false},
                    {.name = u"run.sh"_s, .isDirectory = false, .executable = true},
                }});
            },
        });

        const auto result = completion.complete(session, {
            .commandLine = CommandLine{.text = input, .integrated = true},
            .directory = u"/work"_s,
            .sources = CommandCompletion::Source::Paths,
        });
        QCOMPARE(textsOf(result.candidates), expectedTexts);
        if (!expectedTexts.isEmpty())
            QCOMPARE(applyCandidate(input, result.candidates.first()), expectedFirstApplied);
    }

    void listsLocalFilesWithPathMappingCacheExpiryAndEntryLimit()
    {
        QTemporaryDir historyDir;
        QTemporaryDir rootDir;
        QVERIFY(historyDir.isValid());
        QVERIFY(rootDir.isValid());
        QVERIFY(QDir(rootDir.path()).mkdir(u"etc"_s));
        QVERIFY(QDir(rootDir.path()).mkdir(u"etc/ssh"_s));
        QVERIFY(writeFile(rootDir.filePath(u"etc/hosts"_s), "127.0.0.1 localhost\n"));

        qint64 nowMs = 100'000;
        CommandCompletion completion(historyDir.path(), 100, [&] { return utcAt(nowMs); });
        QSignalSpy updatedSpy(&completion, &CommandCompletion::updated);

        const auto session = completion.addSession({
            .host = [] { return u"local:wsl"_s; },
            .pathStyle = CommandCompletion::PathStyle::Unix,
            .toLocalPath = [root = rootDir.path()](const QString& shellPath) -> QString {
                if (shellPath == u"/etc" || shellPath.startsWith(u"/etc/"_s))
                    return QDir(root).filePath(shellPath.sliced(1));
                return {};
            },
            .files = std::make_shared<LocalFiles>(),
        });

        const CommandCompletion::Request request{
            .commandLine = CommandLine{.text = u"ls /etc/"_s, .integrated = true},
            .directory = u"/home/dev"_s,
            .sources = CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(session, request).pending);
        QTRY_COMPARE(updatedSpy.count(), 1);
        QCOMPARE(textsOf(completion.complete(session, request).candidates),
                 (QStringList{u"ssh/"_s, u"hosts"_s}));

        // Within 30 seconds, the cached listing is reused without re-reading disk.
        QVERIFY(writeFile(rootDir.filePath(u"etc/resolv.conf"_s), "nameserver 1.1.1.1\n"));
        nowMs += 29'000;
        const auto stillCached = completion.complete(session, request);
        QVERIFY(!stillCached.pending);
        QCOMPARE(textsOf(stillCached.candidates), (QStringList{u"ssh/"_s, u"hosts"_s}));

        // At 30 seconds, the directory cache expires and refreshes asynchronously.
        nowMs += 1'000;
        QVERIFY(completion.complete(session, request).pending);
        QTRY_COMPARE(updatedSpy.count(), 2);
        QCOMPARE(textsOf(completion.complete(session, request).candidates),
                 (QStringList{u"ssh/"_s, u"hosts"_s, u"resolv.conf"_s}));

        // Directories exceeding 500 entries are capped at 500.
        QTemporaryDir crowdedDir;
        QVERIFY(crowdedDir.isValid());
        for (int i = 0; i < 530; ++i)
            QVERIFY(writeFile(crowdedDir.filePath(u"f-%1.txt"_s.arg(i, 3, 10, u'0'))));
        const auto winSession = completion.addSession({
            .host = [] { return u"local:pwsh"_s; },
            .pathStyle = CommandCompletion::PathStyle::Windows,
            .files = std::make_shared<LocalFiles>(),
        });
        const CommandCompletion::Request crowdedReq{
            .commandLine = CommandLine{.text = u"dir "_s, .integrated = true},
            .directory = crowdedDir.path(),
            .sources = CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(winSession, crowdedReq).pending);
        QTRY_COMPARE(updatedSpy.count(), 3);
        QCOMPARE(completion.complete(winSession, crowdedReq).candidates.size(),
                 CommandCompletion::maximumDirectoryEntries);
    }

    void dropsHostCachesOnDisconnectAndUnloadsHistoryWhenAllSessionsClose()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(50'000); });

        int alphaRemoteCalls = 0;
        int betaRemoteCalls = 0;
        const auto makeSession = [&](QString host, int& counter) {
            return completion.addSession({
                .host = [host] { return host; },
                .fetchRemoteHistory = [&, host](const std::stop_token&, auto done) {
                    const int call = ++counter;
                    done({.entries = {{.command = u"%1-cmd-%2"_s.arg(host).arg(call), .count = 1, .order = 0}}});
                },
            });
        };

        const auto alpha1 = makeSession(u"ssh:alpha"_s, alphaRemoteCalls);
        const auto beta1 = makeSession(u"ssh:beta"_s, betaRemoteCalls);
        QVERIFY(completion.record(alpha1, u"git status"_s, u"/a"_s, 0, utcAt(10'000)));

        (void)completion.complete(alpha1, {.commandLine = CommandLine{.text = u"ssh:"_s, .integrated = true}});
        (void)completion.complete(beta1, {.commandLine = CommandLine{.text = u"ssh:"_s, .integrated = true}});
        QCOMPARE(alphaRemoteCalls, 1);
        QCOMPARE(betaRemoteCalls, 1);

        // Closing alpha's last session drops alpha's remote cache while keeping beta's.
        completion.removeSession(alpha1);
        (void)completion.complete(beta1, {.commandLine = CommandLine{.text = u"ssh:"_s, .integrated = true}});
        QCOMPARE(betaRemoteCalls, 1);

        const auto alpha2 = makeSession(u"ssh:alpha"_s, alphaRemoteCalls);
        const auto alphaReopened = completion.complete(alpha2, {
            .commandLine = CommandLine{.text = u"ssh:"_s, .integrated = true},
        });
        QCOMPARE(alphaRemoteCalls, 2);
        QCOMPARE(textsOf(alphaReopened.candidates), QStringList{u"ssh:alpha-cmd-2"_s});

        // Closing every session releases in-memory CommandHistory so disk changes are read fresh on next open.
        completion.removeSession(alpha2);
        completion.removeSession(beta1);
        {
            CommandHistory externalWriter(dir.path(), 100, [] { return utcAt(55'000); });
            QVERIFY(externalWriter.record(u"ssh:alpha"_s, {.command = u"git log --oneline"_s, .at = utcAt(45'000)}));
        }

        const auto alpha3 = completion.addSession({.host = [] { return u"ssh:alpha"_s; }});
        const auto fromDisk = completion.complete(alpha3, {
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .sources = CommandCompletion::Source::History,
        });
        QCOMPARE(textsOf(fromDisk.candidates), (QStringList{u"git log --oneline"_s, u"git status"_s}));

        completion.clearHostHistory(u"ssh:alpha"_s);
        QVERIFY(completion.complete(alpha3, {
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .sources = CommandCompletion::Source::History,
        }).candidates.isEmpty());
    }

    void clearingHistoryDropsPreviousCommand_data()
    {
        QTest::addColumn<bool>("clearAll");
        QTest::newRow("single host") << false;
        QTest::newRow("all hosts") << true;
    }

    void clearingHistoryDropsPreviousCommand()
    {
        QFETCH(bool, clearAll);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            CommandCompletion completion(dir.path(), 100, [] { return utcAt(50'000); });
            const auto session = completion.addSession({.host = [] { return u"ssh:alpha"_s; }});
            QVERIFY(completion.record(session, u"curl -H 'Authorization: Bearer secret-token' https://example.com"_s,
                                      u"/work"_s, 0, utcAt(10'000)));
            if (clearAll)
                completion.clearHistory();
            else
                completion.clearHostHistory(u"ssh:alpha"_s);
            QVERIFY(completion.record(session, u"ls"_s, u"/work"_s, 0, utcAt(20'000)));
        }

        const QStringList files = QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files);
        QCOMPARE(files.size(), 1);
        const QByteArray content = readFile(dir.filePath(files.first()));
        QVERIFY(content.contains("ls"));
        QVERIFY(!content.contains("secret-token"));
    }

    void switchingHostDropsPreviousCommand()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            QString host = u"ssh:alpha"_s;
            CommandCompletion completion(dir.path(), 100, [] { return utcAt(50'000); });
            const auto session = completion.addSession({.host = [&host] { return host; }});
            QVERIFY(completion.record(session, u"curl -H 'Authorization: Bearer host-a-secret' https://example.com"_s,
                                      u"/work"_s, 0, utcAt(10'000)));
            host = u"ssh:beta"_s;
            QVERIFY(completion.record(session, u"uptime"_s, u"/work"_s, 0, utcAt(20'000)));
        }

        bool foundBeta = false;
        for (const QString& name : QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files)) {
            const QByteArray content = readFile(dir.filePath(name));
            if (content.contains("uptime")) {
                foundBeta = true;
                QVERIFY(!content.contains("host-a-secret"));
            }
        }
        QVERIFY(foundBeta);
    }
};

QTEST_GUILESS_MAIN(CommandCompletionTest)
#include "command_completion_test.moc"
