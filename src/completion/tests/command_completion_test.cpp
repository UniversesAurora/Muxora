#include "completion/command_completion.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <thread>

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
        QTest::newRow("greater-than prompt")
            << u"box> git st"_s << u"git status"_s << u"box> git status"_s;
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

        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = lineText, .integrated = false},
            .manual = true,
        };
        QTRY_VERIFY(!completion.complete(session, req).pending);
        const auto result = completion.complete(session, req);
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

        // Wait for local history file load + pending record replay before testing remote merge.
        QTRY_VERIFY(!completion.complete(session, {
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .directory = u"/repo"_s,
            .sources = CommandCompletion::Source::History,
        }).pending);
        updatedSpy.clear();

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
        QTRY_VERIFY(updatedSpy.count() >= 1);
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
        const CommandCompletion::Request req{.commandLine = CommandLine{.text = typed}};
        QTRY_VERIFY(!completion.complete(session, req).pending);
        const auto candidates = completion.complete(session, req).candidates;
        QVERIFY(candidates.size() >= 2);
        QCOMPARE(applyCandidate(typed, candidates[0]), u"git checkout main"_s);
        QCOMPARE(applyCandidate(typed, candidates[1]), u"git checkout"_s);
        QCOMPARE(candidates[1].kind, CommandCompletion::Candidate::Kind::Subcommand);
        QVERIFY(!candidates[1].detail.isEmpty());
        QCOMPARE(candidates[1].matchRanges, (QList<muxora::FuzzyRange>{{0, 4}}));
    }

    void formatsAndFiltersPaths_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QStringList>("expectedTexts");
        QTest::addColumn<QString>("expectedFirstApplied");

        QTest::newRow("bare command name does not list working directory files")
            << u"readme"_s
            << QStringList{}
            << QString();

        QTest::newRow("explicit ./ at command position keeps only directories and executables")
            << u"./"_s
            << QStringList{u"docs/"_s, u"my dir/"_s, u"run.sh"_s}
            << u"./docs/"_s;

        QTest::newRow("cd lists only directories")
            << u"cd "_s
            << QStringList{u"docs/"_s, u"my dir/"_s}
            << u"cd docs/"_s;

        QTest::newRow("dotfiles stay hidden until dot is typed")
            << u"cat ."_s
            << QStringList{u".env"_s}
            << u"cat .env"_s;

        QTest::newRow("unix unquoted escapes spaces and specials")
            << u"cat my"_s
            << QStringList{u"my dir/"_s, u"my file$1.txt"_s}
            << u"cat my\\ dir/"_s;

        QTest::newRow("unix unquoted file with dollar and space")
            << u"cat \"my f"_s
            << QStringList{u"my file$1.txt"_s}
            << u"cat \"my file\\$1.txt\""_s;

        QTest::newRow("unix single-quoted file with apostrophe closes quote")
            << u"cat 'o"_s
            << QStringList{u"o'hare.txt"_s, u"docs/"_s}
            << u"cat 'o'\\''hare.txt'"_s;

        QTest::newRow("option equals path replaces after equals")
            << u"app --config=./r"_s
            << QStringList{u"readme.md"_s, u"run.sh"_s, u"o'hare.txt"_s, u"my dir/"_s}
            << u"app --config=./readme.md"_s;

        QTest::newRow("closed double-quoted directory path preserves closing quote")
            << u"cat \"docs/r\""_s
            << QStringList{u"readme.md"_s, u"run.sh"_s, u"o'hare.txt"_s, u"my dir/"_s}
            << u"cat \"docs/readme.md\""_s;

        QTest::newRow("closed single-quoted directory path preserves closing quote")
            << u"cat 'docs/o'"_s
            << QStringList{u"o'hare.txt"_s, u"docs/"_s}
            << u"cat 'docs/o'\\''hare.txt'"_s;

        QTest::newRow("unquoted dir with open quote after slash stays balanced")
            << u"cat docs/\"my f"_s
            << QStringList{u"my file$1.txt"_s}
            << u"cat docs/my\\ file\\$1.txt"_s;
    }

    void formatsAndFiltersPaths()
    {
        QFETCH(QString, input);
        QFETCH(QStringList, expectedTexts);
        QFETCH(QString, expectedFirstApplied);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local"_s; },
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
        const auto crowdedSession = completion.addSession({
            .host = [] { return u"local:crowded"_s; },
            .files = std::make_shared<LocalFiles>(),
        });
        const CommandCompletion::Request crowdedReq{
            .commandLine = CommandLine{.text = u"ls "_s, .integrated = true},
            .directory = crowdedDir.path(),
            .sources = CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(crowdedSession, crowdedReq).pending);
        QTRY_COMPARE(updatedSpy.count(), 3);
        QCOMPARE(completion.complete(crowdedSession, crowdedReq).candidates.size(),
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
        // Wait until the earlier async write of `git status` finishes before editing the file externally.
        QTRY_VERIFY(!QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).isEmpty());
        completion.removeSession(alpha2);
        completion.removeSession(beta1);
        {
            CommandHistory externalWriter(dir.path(), 100, [] { return utcAt(55'000); });
            QVERIFY(externalWriter.record(u"ssh:alpha"_s, {.command = u"git log --oneline"_s, .at = utcAt(45'000)}));
        }

        const auto alpha3 = completion.addSession({.host = [] { return u"ssh:alpha"_s; }});
        const CommandCompletion::Request gitHistReq{
            .commandLine = CommandLine{.text = u"git"_s, .integrated = true},
            .sources = CommandCompletion::Source::History,
        };
        QTRY_VERIFY(!completion.complete(alpha3, gitHistReq).pending);
        QCOMPARE(textsOf(completion.complete(alpha3, gitHistReq).candidates),
                 (QStringList{u"git log --oneline"_s, u"git status"_s}));

        bool cleared = false;
        QString clearError = u"unset"_s;
        completion.clearHostHistory(u"ssh:alpha"_s, [&](const QString& err) {
            clearError = err;
            cleared = true;
        });
        QTRY_VERIFY(cleared);
        QCOMPARE(clearError, QString());
        QVERIFY(completion.complete(alpha3, gitHistReq).candidates.isEmpty());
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
            QTRY_VERIFY(!QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).isEmpty());
        }

        QTRY_COMPARE(QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).size(), 1);
        const QString filePath = dir.filePath(QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).first());
        QTRY_VERIFY(readFile(filePath).contains("ls"));
        QVERIFY(!readFile(filePath).contains("secret-token"));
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
            QTRY_COMPARE(QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).size(), 2);
        }

        bool foundBeta = false;
        QTRY_VERIFY([&] {
            for (const QString& name : QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files)) {
                const QByteArray content = readFile(dir.filePath(name));
                if (content.contains("uptime")) {
                    foundBeta = true;
                    return true;
                }
            }
            return false;
        }());
        QVERIFY(foundBeta);
        for (const QString& name : QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files)) {
            const QByteArray content = readFile(dir.filePath(name));
            if (content.contains("uptime"))
                QVERIFY(!content.contains("host-a-secret"));
        }
    }

    void runsDynamicSpecCommandsCachesAndInvalidatesOnRecord()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qint64 nowMs = 100'000;
        CommandCompletion completion(dir.path(), 100, [&] { return utcAt(nowMs); });
        QSignalSpy updatedSpy(&completion, &CommandCompletion::updated);

        int calls = 0;
        QStringList lastCmd;
        std::function<void(CommandCompletion::CommandResult)> deliver;
        const auto session = completion.addSession({
            .host = [] { return u"ssh:dev@box:22"_s; },
            .runCommand = [&](const QStringList& cmd, const QString&, const std::stop_token&, auto done) {
                ++calls;
                lastCmd = cmd;
                deliver = std::move(done);
            },
        });

        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"git tag "_s, .integrated = true},
            .directory = u"/repo"_s,
            .sources = CommandCompletion::Source::Specs,
        };
        // First call loads git.json asynchronously; once loaded, re-querying dispatches runCommand.
        QVERIFY(completion.complete(session, req).pending);
        QTRY_VERIFY(updatedSpy.count() >= 1);
        updatedSpy.clear();
        QVERIFY(completion.complete(session, req).pending);
        QCOMPARE(calls, 1);
        QCOMPARE(lastCmd.first(), u"git"_s);
        QVERIFY(bool(deliver));

        deliver({.lines = {u"v2.0.0"_s, u"v1.9.0"_s, u"v2.0.0"_s}});
        QTRY_COMPARE(updatedSpy.count(), 1);

        const auto second = completion.complete(session, req);
        QVERIFY(!second.pending);
        QCOMPARE(calls, 1);
        const QStringList texts = textsOf(second.candidates);
        QVERIFY(texts.contains(u"v2.0.0"_s));
        QVERIFY(texts.contains(u"v1.9.0"_s));
        QCOMPARE(texts.count(u"v2.0.0"_s), 1);

        // Prefix filtering narrows dynamic values with match ranges.
        const auto filtered = completion.complete(session, {
            .commandLine = CommandLine{.text = u"git tag v2"_s, .integrated = true},
            .directory = u"/repo"_s,
            .sources = CommandCompletion::Source::Specs,
        });
        QVERIFY(!filtered.pending);
        QCOMPARE(textsOf(filtered.candidates), QStringList{u"v2.0.0"_s});
        QCOMPARE(filtered.candidates.first().kind, CommandCompletion::Candidate::Kind::Value);
        QCOMPARE(filtered.candidates.first().matchRanges, (QList<muxora::FuzzyRange>{{0, 2}}));

        // Recording a command on the host invalidates cached dynamic command values.
        QVERIFY(completion.record(session, u"git tag v2.1.0"_s, u"/repo"_s, 0, utcAt(nowMs + 1'000)));
        QVERIFY(completion.complete(session, req).pending);
        QCOMPARE(calls, 2);
        deliver({.lines = {u"v2.1.0"_s}});
        QTRY_VERIFY(updatedSpy.count() >= 2);

        // Cache expires after commandCacheSeconds.
        nowMs += qint64(CommandCompletion::commandCacheSeconds) * 1'000;
        QVERIFY(completion.complete(session, req).pending);
        QCOMPARE(calls, 3);
        // Wait for async persistence of recorded history before QTemporaryDir cleanup.
        QTRY_VERIFY(!QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).isEmpty());
    }

    void honorsSpecFilesAndFoldersFiltering()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local"_s; },
            .listDirectory = [](const QString&, const QString&, const std::stop_token&, auto done) {
                done({.entries = {
                    {.name = u"docs"_s, .isDirectory = true, .executable = true},
                    {.name = u"readme.md"_s, .isDirectory = false, .executable = false},
                    {.name = u"run.sh"_s, .isDirectory = false, .executable = true},
                }});
            },
        });
        const CommandCompletion::Sources both =
            CommandCompletion::Sources(CommandCompletion::Source::Paths) | CommandCompletion::Source::Specs;
        const auto settled = [&](const QString& text) {
            const CommandCompletion::Request req{
                .commandLine = CommandLine{.text = text, .integrated = true},
                .directory = u"/work"_s,
                .sources = both,
            };
            const bool ok = QTest::qWaitFor([&] { return !completion.complete(session, req).pending; }, 5'000);
            Q_ASSERT(ok);
            return completion.complete(session, req);
        };

        // `mkdir ` spec has folders=true, files=false -> only directories appear.
        const auto mkdirRes = settled(u"mkdir "_s);
        QVERIFY(textsOf(mkdirRes.candidates).contains(u"docs/"_s));
        QVERIFY(!textsOf(mkdirRes.candidates).contains(u"readme.md"_s));
        QVERIFY(!textsOf(mkdirRes.candidates).contains(u"run.sh"_s));

        // `cat ` spec has files=true, folders=false -> only files appear (strict spec filtering).
        const auto catRes = settled(u"cat "_s);
        QVERIFY(!textsOf(catRes.candidates).contains(u"docs/"_s));
        QVERIFY(textsOf(catRes.candidates).contains(u"readme.md"_s));
        QVERIFY(textsOf(catRes.candidates).contains(u"run.sh"_s));

        // `git tag ` spec expects tag names (files=false, folders=false) -> suppresses paths.
        const auto tagRes = settled(u"git tag "_s);
        QVERIFY(!textsOf(tagRes.candidates).contains(u"readme.md"_s));
        QVERIFY(!textsOf(tagRes.candidates).contains(u"docs/"_s));

        // Explicit path prefix (`./`) does not override a spec position that takes neither files nor folders.
        const auto explicitPathRes = settled(u"git tag ./"_s);
        QVERIFY(!textsOf(explicitPathRes.candidates).contains(u"readme.md"_s));
        QVERIFY(!textsOf(explicitPathRes.candidates).contains(u"docs/"_s));
    }

    void runLocalCommandReadsLinesHonorsTimeoutCancellationAndErrors()
    {
        std::stop_source neverStop;
#ifdef Q_OS_WIN
        const QStringList echoCmd{u"cmd.exe"_s, u"/d"_s, u"/c"_s, u"echo alpha& echo beta"_s};
        const QStringList failCmd{u"cmd.exe"_s, u"/d"_s, u"/c"_s, u"echo nope& exit /b 1"_s};
        const QStringList slowCmd{u"cmd.exe"_s, u"/d"_s, u"/c"_s, u"ping -n 6 127.0.0.1 >nul"_s};
#else
        const QStringList echoCmd{u"sh"_s, u"-c"_s, u"printf 'alpha\\nbeta\\n'"_s};
        const QStringList failCmd{u"sh"_s, u"-c"_s, u"echo nope; exit 1"_s};
        const QStringList slowCmd{u"sh"_s, u"-c"_s, u"sleep 5"_s};
#endif

        const auto ok = CommandCompletion::runLocalCommand(echoCmd, QDir::tempPath(), neverStop.get_token());
        QCOMPARE(ok.lines, (QStringList{u"alpha"_s, u"beta"_s}));

        const auto failed = CommandCompletion::runLocalCommand(failCmd, QDir::tempPath(), neverStop.get_token());
        QVERIFY(failed.lines.isEmpty());

        QElapsedTimer timer;
        timer.start();
        const auto timedOut = CommandCompletion::runLocalCommand(
            slowCmd, QDir::tempPath(), neverStop.get_token(), std::chrono::milliseconds(150));
        QVERIFY(timedOut.lines.isEmpty());
        QVERIFY(timer.elapsed() < 3'000);

        std::stop_source cancel;
        std::jthread stopper([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            cancel.request_stop();
        });
        timer.restart();
        const auto cancelled = CommandCompletion::runLocalCommand(
            slowCmd, QDir::tempPath(), cancel.get_token(), std::chrono::milliseconds(5'000));
        QVERIFY(cancelled.lines.isEmpty());
        QVERIFY(timer.elapsed() < 3'000);
    }

    void computesKeystrokeAcceptanceByCodePoints_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<qsizetype>("offset");
        QTest::addColumn<qsizetype>("length");
        QTest::addColumn<QString>("insertText");
        QTest::addColumn<qsizetype>("expectedBackspaces");
        QTest::addColumn<QString>("expectedText");

        QTest::newRow("pure prefix")
            << u"git st"_s << qsizetype(0) << qsizetype(6) << u"git status"_s << qsizetype(0) << u"atus"_s;
        QTest::newRow("non-prefix deletes whole replaced token")
            << u"gst"_s << qsizetype(0) << qsizetype(3) << u"git status"_s << qsizetype(3) << u"git status"_s;
        QTest::newRow("non-bmp emoji counts as one code point")
            << u"echo 测🚀"_s << qsizetype(0) << qsizetype(8) << u"echo 测试🚀世界"_s << qsizetype(7) << u"echo 测试🚀世界"_s;
        QTest::newRow("control characters are rejected instead of spliced")
            << u"echo "_s << qsizetype(5) << qsizetype(0) << u"ok\r\n\x1b"_s << qsizetype(0) << QString();
    }

    void computesKeystrokeAcceptanceByCodePoints()
    {
        QFETCH(QString, line);
        QFETCH(qsizetype, offset);
        QFETCH(qsizetype, length);
        QFETCH(QString, insertText);
        QFETCH(qsizetype, expectedBackspaces);
        QFETCH(QString, expectedText);

        CommandCompletion::Candidate cand;
        cand.replaceOffset = offset;
        cand.replaceLength = length;
        cand.insertText = insertText;
        const auto acc = CommandCompletion::computeAcceptance(line, cand);
        QCOMPARE(acc.backspaces, expectedBackspaces);
        QCOMPARE(acc.text, expectedText);
    }

    void excludesMultilineHistoryAndFormatsDynamicValues()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local:bash"_s; },
            .runCommand = [](const QStringList&, const QString&, const std::stop_token&, auto done) {
                done({.lines = {u"v 1$tag"_s}});
            },
        });
        QVERIFY(completion.record(session, u"echo first\necho second"_s, u"/work"_s, 0, utcAt(5'000)));
        QVERIFY(completion.record(session, u"echo single"_s, u"/work"_s, 0, utcAt(6'000)));

        const CommandCompletion::Request histReq{
            .commandLine = CommandLine{.text = u"echo"_s, .integrated = true},
            .sources = CommandCompletion::Source::History,
        };
        QTRY_VERIFY(!completion.complete(session, histReq).pending);
        QCOMPARE(textsOf(completion.complete(session, histReq).candidates), QStringList{u"echo single"_s});

        // Dynamic spec values are formatted as safe POSIX shell arguments instead of raw unquoted text,
        // including with non-empty plain, double-quoted, and single-quoted prefixes.
        for (const auto& [typed, expected] : std::array<std::pair<QString, QString>, 4>{{
                 {u"git tag "_s, u"git tag v\\ 1\\$tag"_s},
                 {u"git tag v"_s, u"git tag v\\ 1\\$tag"_s},
                 {u"git tag \"v"_s, u"git tag \"v 1\\$tag\""_s},
                 {u"git tag 'v"_s, u"git tag 'v 1$tag'"_s},
             }}) {
            const CommandCompletion::Request tagReq{
                .commandLine = CommandLine{.text = typed, .integrated = true},
                .directory = u"/work"_s,
                .sources = CommandCompletion::Source::Specs,
            };
            QTRY_VERIFY(!completion.complete(session, tagReq).pending);
            const auto tagRes = completion.complete(session, tagReq);
            const auto found = std::ranges::find(tagRes.candidates, u"v 1$tag"_s, &CommandCompletion::Candidate::text);
            QVERIFY2(found != tagRes.candidates.end(), qPrintable(typed));
            QCOMPARE(applyCandidate(typed, *found), expected);
        }
    }

    void multilineInputSkipsHistoryAndNeverBackspacesAcrossNewlines()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local:bash"_s; },
            .listDirectory = [](const QString&, const QString&, const std::stop_token&, auto done) {
                done({.entries = {{.name = u"readme.md"_s, .isDirectory = false}}});
            },
            .fetchRemoteHistory = [](const std::stop_token&, auto done) {
                done({.entries = {{.command = u"echo one git status"_s, .count = 5, .order = 0}}});
            },
        });
        QVERIFY(completion.record(session, u"echo one git status"_s, u"/work"_s, 0, utcAt(5'000)));
        QTRY_VERIFY(!completion.complete(session, {
            .commandLine = CommandLine{.text = u"echo"_s, .integrated = true},
            .sources = CommandCompletion::Source::History,
        }).pending);

        // Multi-line continuation input must not match single-line recorded or remote history.
        const auto histOnMultiline = completion.complete(session, {
            .commandLine = CommandLine{.text = u"echo one\ngit st"_s, .integrated = true},
            .sources = CommandCompletion::Sources(CommandCompletion::Source::History)
                | CommandCompletion::Source::RemoteHistory,
            .manual = true,
        });
        QVERIFY(histOnMultiline.candidates.isEmpty());

        // Acceptance computation itself refuses any candidate whose replacement crosses a newline.
        CommandCompletion::Candidate crossing;
        crossing.replaceOffset = 0;
        crossing.replaceLength = 15;
        crossing.insertText = u"echo one git status"_s;
        QCOMPARE(CommandCompletion::computeAcceptance(u"echo one\ngit st"_s, crossing),
                 CommandCompletion::Acceptance{});

        // Token completion strictly on the current continuation line still works cleanly.
        const QString contPath = u"echo one &&\ncat re"_s;
        const auto pathOnCont = completion.complete(session, {
            .commandLine = CommandLine{.text = contPath, .integrated = true},
            .directory = u"/work"_s,
            .sources = CommandCompletion::Source::Paths,
        });
        QCOMPARE(textsOf(pathOnCont.candidates), QStringList{u"readme.md"_s});
        QVERIFY(pathOnCont.candidates.first().replaceOffset > contPath.lastIndexOf(u'\n'));
        QCOMPARE(applyCandidate(contPath, pathOnCont.candidates.first()), u"echo one &&\ncat readme.md"_s);
    }

    void flushesPendingRecordsOnReleaseAndReportsWriteFailure()
    {
        // 1. Closing the last session before first history load finishes must still persist queued records.
        {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            {
                CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
                const auto session = completion.addSession({.host = [] { return u"ssh:flush-host"_s; }});
                QVERIFY(completion.record(session, u"kubectl get nodes"_s, u"/srv"_s, 0, utcAt(10'000)));
                completion.removeSession(session); // Triggers release() while initial read is still queued.
            }
            const QString filePath = CommandHistory::hostFilePath(dir.path(), u"ssh:flush-host"_s);
            QTRY_VERIFY(readFile(filePath).contains("kubectl get nodes"));
        }

        // 2. Background write failures are surfaced by historyProblem() instead of being silently dropped.
        {
            QTemporaryDir blockedDir;
            QVERIFY(blockedDir.isValid());
            const QString host = u"ssh:unwritable-host"_s;
            const QString blockedPath = CommandHistory::hostFilePath(blockedDir.path(), host);
            CommandCompletion writer(blockedDir.path(), 100, [] { return utcAt(10'000); });
            const auto s2 = writer.addSession({.host = [host] { return host; }});
            QTRY_VERIFY(!writer.complete(s2, {
                .commandLine = CommandLine{.text = u"ls"_s, .integrated = true},
                .sources = CommandCompletion::Source::History,
            }).pending);
            // Create a directory at the host history file path so saveFile() deterministically fails.
            QVERIFY(QDir().mkpath(blockedPath));
            QVERIFY(writer.record(s2, u"uptime"_s, u"/srv"_s, 0, utcAt(10'000)));
            QTRY_VERIFY(!writer.historyProblem(host).isEmpty());
        }
    }

    void doesNotCacheFailedDirectoryOrCommandResults()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        int dirCalls = 0;
        int cmdCalls = 0;
        const auto session = completion.addSession({
            .host = [] { return u"ssh:flaky"_s; },
            .listDirectory = [&](const QString&, const QString&, const std::stop_token&, auto done) {
                if (++dirCalls == 1)
                    done({.entries = {}, .notice = {}, .ok = false});
                else
                    done({.entries = {{.name = u"recovered.txt"_s, .isDirectory = false}}, .ok = true});
            },
            .runCommand = [&](const QStringList&, const QString&, const std::stop_token&, auto done) {
                if (++cmdCalls == 1)
                    done({.lines = {}, .notice = {}, .ok = false});
                else
                    done({.lines = {u"v3.0.0"_s}, .ok = true});
            },
        });

        // Failed directory query does not poison the 30s cache.
        const CommandCompletion::Request dirReq{
            .commandLine = CommandLine{.text = u"cat re"_s, .integrated = true},
            .directory = u"/work"_s,
            .sources = CommandCompletion::Source::Paths,
        };
        QVERIFY(completion.complete(session, dirReq).candidates.isEmpty());
        QCOMPARE(dirCalls, 1);
        const auto dirRetry = completion.complete(session, dirReq);
        QCOMPARE(dirCalls, 2);
        QCOMPARE(textsOf(dirRetry.candidates), QStringList{u"recovered.txt"_s});

        // Failed dynamic command does not poison the 15s cache.
        const CommandCompletion::Request cmdReq{
            .commandLine = CommandLine{.text = u"git tag v3"_s, .integrated = true},
            .directory = u"/work"_s,
            .sources = CommandCompletion::Source::Specs,
        };
        QTRY_VERIFY(!completion.complete(session, cmdReq).pending && cmdCalls >= 1);
        if (cmdCalls == 1) {
            const auto cmdRetry = completion.complete(session, cmdReq);
            QCOMPARE(cmdCalls, 2);
            QCOMPARE(textsOf(cmdRetry.candidates), QStringList{u"v3.0.0"_s});
        } else {
            QCOMPARE(textsOf(completion.complete(session, cmdReq).candidates), QStringList{u"v3.0.0"_s});
        }
    }

    void listFileSystemStopsBeforeSymlinkStatsWhenCancelled()
    {
        struct SymlinkStub final : muxora::FileSystem {
            std::stop_source* stop = nullptr;
            int statCalls = 0;

            std::optional<muxora::FilePath> home(muxora::FileError*) override { return muxora::FilePath{"/"}; }
            std::optional<muxora::FilePath> resolve(const muxora::FilePath& p, muxora::FileError*) override { return p; }
            bool list(const muxora::FilePath&, const std::function<bool(QList<muxora::FileInfo>)>& take, muxora::FileError*) override
            {
                QList<muxora::FileInfo> batch;
                for (int i = 0; i < 8; ++i)
                    batch.append({.name = "link-" + QByteArray::number(i), .kind = muxora::FileInfo::Kind::Link});
                (void)take(std::move(batch));
                return true;
            }
            std::optional<muxora::FileInfo> stat(const muxora::FilePath& p, bool, muxora::FileError*) override
            {
                ++statCalls;
                if (stop)
                    stop->request_stop();
                return muxora::FileInfo{.name = p.name(), .kind = muxora::FileInfo::Kind::File};
            }
            std::optional<muxora::FilePath> linkTarget(const muxora::FilePath&, muxora::FileError*) override { return {}; }
            std::unique_ptr<muxora::FileReader> read(const muxora::FilePath&, quint64, muxora::FileError*) override { return {}; }
            std::unique_ptr<muxora::FileWriter> write(const muxora::FilePath&, Open, quint64, muxora::FileError*) override { return {}; }
            bool makeDirectory(const muxora::FilePath&, muxora::FileError*) override { return false; }
            bool makeLink(const muxora::FilePath&, const muxora::FilePath&, muxora::FileError*) override { return false; }
            bool rename(const muxora::FilePath&, const muxora::FilePath&, bool, muxora::FileError*) override { return false; }
            bool remove(const muxora::FilePath&, bool, muxora::FileError*) override { return false; }
            bool setPermissions(const muxora::FilePath&, quint32, muxora::FileError*) override { return false; }
            bool setModified(const muxora::FilePath&, qint64, muxora::FileError*) override { return false; }
            std::optional<quint64> freeSpace(const muxora::FilePath&, muxora::FileError*) override { return {}; }
        };

        std::stop_source stop;
        SymlinkStub fs;
        fs.stop = &stop;
        const auto res = CommandCompletion::listFileSystem(fs, u"/dir"_s, {}, {}, stop.get_token());
        QVERIFY(!res.ok);
        QCOMPARE(fs.statCalls, 1);
    }

    void wslTildeDoesNotFallBackToWindowsHome()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        const auto session = completion.addSession({
            .host = [] { return u"local:wsl"_s; },
            .toLocalPath = [](const QString&) { return QString(); },
            .files = std::make_shared<LocalFiles>(),
        });
        for (const auto& [typed, cwd] : std::array<std::pair<QString, QString>, 2>{{
                 {u"cat ~/"_s, u"/home/dev"_s},
                 {u"cat "_s, QString()},
             }}) {
            const CommandCompletion::Request req{
                .commandLine = CommandLine{.text = typed, .integrated = true},
                .directory = cwd,
                .sources = CommandCompletion::Source::Paths,
            };
            QTRY_VERIFY(!completion.complete(session, req).pending);
            QVERIFY2(completion.complete(session, req).candidates.isEmpty(), qPrintable(typed));
        }
    }

    void blocksDisallowedDynamicCommandsAndDegradesRemoteToLocalHistory()
    {
        QVERIFY(!CommandCompletion::isAllowedDynamicCommand({}));
        QVERIFY(!CommandCompletion::isAllowedDynamicCommand({u"sh"_s, u"-c"_s, u"echo pwned"_s}));
        QVERIFY(!CommandCompletion::isAllowedDynamicCommand({u"bash"_s, u"-c"_s, u"uv run"_s}));
        QVERIFY(!CommandCompletion::isAllowedDynamicCommand({u"git"_s, u"commit"_s, u"-m"_s, u"x"_s}));
        QVERIFY(CommandCompletion::isAllowedDynamicCommand(
            {u"git"_s, u"--no-optional-locks"_s, u"tag"_s, u"--list"_s, u"--sort=-committerdate"_s}));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        bool ran = false;
        const auto session = completion.addSession({
            .host = [] { return u"ssh:restricted"_s; },
            .listDirectory = [](const QString&, const QString&, const std::stop_token&, auto done) {
                done({.entries = {{.name = u"should-not-show"_s}}});
            },
            .fetchRemoteHistory = [](const std::stop_token&, auto done) {
                done({.notice = u"Server refused auxiliary channel."_s});
            },
            .runCommand = [&](const QStringList&, const QString&, const std::stop_token&, auto done) {
                ran = true;
                done({.lines = {u"v1.0"_s}});
            },
        });
        QVERIFY(completion.record(session, u"git local-hist"_s, u"/work"_s, 0, utcAt(5'000)));

        // Trigger remote degradation and confirm fallback uses only Muxora history plus notice.
        const CommandCompletion::Request allReq{
            .commandLine = CommandLine{.text = u"git "_s, .integrated = true},
            .directory = u"/work"_s,
        };
        QTRY_VERIFY(!completion.complete(session, allReq).pending);
        const auto degraded = completion.complete(session, allReq);
        QCOMPARE(degraded.notice, u"Server refused auxiliary channel."_s);
        QCOMPARE(textsOf(degraded.candidates), QStringList{u"git local-hist"_s});
        QVERIFY(!ran);
        QTRY_VERIFY(!QDir(dir.path()).entryList({u"host-*.json"_s}, QDir::Files).isEmpty());
    }

    void cancelPendingAndLocalCommandEnvironmentAndDeadline()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        std::stop_token capturedStop;
        const auto session = completion.addSession({
            .host = [] { return u"ssh:cancel"_s; },
            .runCommand = [&](const QStringList&, const QString&, const std::stop_token& stop, auto) {
                capturedStop = stop;
            },
        });
        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"git tag "_s, .integrated = true},
            .sources = CommandCompletion::Source::Specs,
        };
        QTRY_VERIFY([&] {
            (void)completion.complete(session, req);
            return capturedStop.stop_possible();
        }());
        QVERIFY(!capturedStop.stop_requested());
        completion.cancelPending(session);
        QVERIFY(capturedStop.stop_requested());

        // runLocalCommand forwards explicit QProcessEnvironment and skips spawning when deadline already expired.
        std::stop_source neverStop;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"MUXORA_TEST_VAR"_s, u"inherited-value"_s);
#ifdef Q_OS_WIN
        const QStringList envCmd{u"cmd.exe"_s, u"/d"_s, u"/c"_s, u"echo %MUXORA_TEST_VAR%"_s};
#else
        const QStringList envCmd{u"sh"_s, u"-c"_s, u"printf '%s\\n' \"$MUXORA_TEST_VAR\""_s};
#endif
        const auto ok = CommandCompletion::runLocalCommand(
            envCmd, QDir::tempPath(), neverStop.get_token(), QDeadlineTimer(5'000), env);
        QCOMPARE(ok.lines, QStringList{u"inherited-value"_s});

        const auto expired = CommandCompletion::runLocalCommand(
            envCmd, QDir::tempPath(), neverStop.get_token(), QDeadlineTimer(0), env);
        QVERIFY(expired.lines.isEmpty());
    }

    void clearHistoryReportsFailureWhenRemovalFails()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString lockedPath = dir.filePath(u"host-locked.json"_s);
        QFile lockFile(lockedPath);
        QVERIFY(lockFile.open(QIODevice::WriteOnly));
        QVERIFY(lockFile.write("{}") == 2);
        QVERIFY(lockFile.flush());
#ifndef Q_OS_WIN
        // On Unix, unlinking requires write permission on the parent directory rather than an open handle.
        QVERIFY(QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
#endif

        bool done = false;
        QString error;
        CommandCompletion::clearHistoryFilesAsync(dir.path(), {}, [&](const QString& err) {
            error = err;
            done = true;
        });
        QTRY_VERIFY(done);
        QVERIFY(!error.isEmpty());

#ifndef Q_OS_WIN
        QVERIFY(QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        lockFile.close();
    }

    void findsSnippetsByNameAndText_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QStringList>("found");
        QTest::newRow("name") << u"disk"_s << QStringList{u"Disk space"_s};
        QTest::newRow("what it says") << u"df"_s << QStringList{u"Disk space"_s};
        QTest::newRow("a word in the middle") << u"nginx"_s << QStringList{u"Restart web"_s};
        QTest::newRow("nothing") << u"xyz"_s << QStringList();
    }

    void findsSnippetsByNameAndText()
    {
        QFETCH(QString, typed);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path());
        const auto session = completion.addSession({.host = [] { return u"ssh:dev@box:22"_s; }});
        const auto result = completion.complete(session, {
            .commandLine = CommandLine{.text = typed, .integrated = true},
            .sources = CommandCompletion::Source::Snippets,
            .snippets = {{u"Disk space"_s, u"df -h"_s}, {u"Restart web"_s, u"sudo nginx -t\nsudo systemctl restart nginx"_s}},
        });
        QStringList found;
        for (const auto& candidate : result.candidates)
            found << candidate.text;
        QTEST(found, "found");
    }

    void externalQueryRunsOnlyWhenSetAndMergesCandidates()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandCompletion completion(dir.path(), 100, [] { return utcAt(10'000); });
        QSignalSpy updatedSpy(&completion, &CommandCompletion::updated);

        const auto session = completion.addSession({
            .host = [] { return u"ssh:dev@box:22"_s; },
            .paneId = u"pane-42"_s,
        });

        const CommandCompletion::Request req{
            .commandLine = CommandLine{.text = u"deploy pr"_s, .integrated = true},
            .textAfterCursor = u" --dry"_s,
            .directory = u"/srv/app"_s,
            .sources = CommandCompletion::Source::Lua,
        };
        // Zero work when no external query is registered.
        const auto noProvider = completion.complete(session, req);
        QVERIFY(!noProvider.pending);
        QVERIFY(noProvider.candidates.isEmpty());

        int calls = 0;
        CommandCompletion::ExternalRequest seenReq;
        std::stop_token seenStop;
        std::function<void(QList<CommandCompletion::ExternalCandidate>, bool)> deliver;
        completion.setExternalQuery([&](const CommandCompletion::ExternalRequest& extReq,
                                        const std::stop_token& stop,
                                        std::function<void(QList<CommandCompletion::ExternalCandidate>, bool)> done) {
            ++calls;
            seenReq = extReq;
            seenStop = stop;
            deliver = std::move(done);
            return true;
        });

        // Excluded when Source::Lua is off (without touching externalQuery).
        const CommandCompletion::Request specOnlyReq{
            .commandLine = CommandLine{.text = u"deploy pr"_s, .integrated = true},
            .directory = u"/srv/app"_s,
            .sources = CommandCompletion::Source::Specs,
        };
        QTRY_VERIFY(!completion.complete(session, specOnlyReq).pending);
        QCOMPARE(calls, 0);
        updatedSpy.clear();

        const auto pending = completion.complete(session, req);
        QVERIFY(pending.pending);
        QCOMPARE(calls, 1);
        QCOMPARE(seenReq.line, u"deploy pr --dry"_s);
        QCOMPARE(seenReq.cursor, qsizetype(9));
        QCOMPARE(seenReq.directory, u"/srv/app"_s);
        QCOMPARE(seenReq.host, u"ssh:dev@box:22"_s);
        QCOMPARE(seenReq.paneId, u"pane-42"_s);
        QVERIFY(bool(deliver));

        // Incremental delivery (done=false) surfaces fast candidates immediately while remaining pending.
        deliver({
            {.kind = CommandCompletion::Candidate::Kind::Value, .text = u"production"_s, .detail = u"env"_s},
        }, false);
        QTRY_COMPARE(updatedSpy.count(), 1);
        const auto partial = completion.complete(session, req);
        QVERIFY(partial.pending);
        QCOMPARE(calls, 1);
        QCOMPARE(textsOf(partial.candidates), QStringList{u"production"_s});

        // Final delivery (done=true) completes the query with all providers merged.
        deliver({
            {.kind = CommandCompletion::Candidate::Kind::Value, .text = u"production"_s, .detail = u"env"_s},
            {.kind = CommandCompletion::Candidate::Kind::Subcommand, .text = u"preview-1"_s, .insertText = u"preview-1 --yes"_s,
             .detail = u"ephemeral"_s, .replaceStart = 7},
            {.kind = CommandCompletion::Candidate::Kind::Value, .text = u"staging"_s, .detail = u"does not match pr"_s},
        }, true);
        QTRY_COMPARE(updatedSpy.count(), 2);

        const auto merged = completion.complete(session, req);
        QVERIFY(!merged.pending);
        QCOMPARE(calls, 1); // Cached for identical line+cursor+dir.
        QCOMPARE(textsOf(merged.candidates), (QStringList{u"production"_s, u"preview-1"_s}));
        QCOMPARE(merged.candidates.at(0).matchRanges, (QList<muxora::FuzzyRange>{{0, 2}}));
        QCOMPARE(applyCandidate(u"deploy pr"_s, merged.candidates.at(0)), u"deploy production"_s);
        QCOMPARE(applyCandidate(u"deploy pr"_s, merged.candidates.at(1)), u"deploy preview-1 --yes"_s);

        // cancelPending cancels an in-flight external query.
        deliver = {};
        QVERIFY(completion.complete(session, {
            .commandLine = CommandLine{.text = u"deploy st"_s, .integrated = true},
            .directory = u"/srv/app"_s,
            .sources = CommandCompletion::Source::Lua,
        }).pending);
        QVERIFY(seenStop.stop_possible() && !seenStop.stop_requested());
        completion.cancelPending(session);
        QVERIFY(seenStop.stop_requested());

        // Clearing external query invalidates cache and stops calling it.
        completion.setExternalQuery({});
        const auto afterClear = completion.complete(session, req);
        QVERIFY(!afterClear.pending);
        QVERIFY(afterClear.candidates.isEmpty());
        QCOMPARE(calls, 2);
    }
};

QTEST_GUILESS_MAIN(CommandCompletionTest)
#include "command_completion_test.moc"
