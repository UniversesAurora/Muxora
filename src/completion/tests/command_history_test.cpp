#include "common/json_file.hpp"
#include "completion/command_history.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using muxora::CommandHistory;
using muxora::JsonFile;

namespace {

QDateTime utcAt(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
}

QStringList commandsOf(const QList<CommandHistory::Entry>& entries)
{
    QStringList list;
    list.reserve(entries.size());
    for (const auto& entry : entries)
        list.append(entry.command);
    return list;
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString seedHostFile(const QTemporaryDir& directory, const QString& host)
{
    const QStringList existing = QDir(directory.path()).entryList(QDir::Files);
    const QSet<QString> before(existing.cbegin(), existing.cend());
    {
        CommandHistory seed(directory.path(), 10, [] { return utcAt(1'000); });
        seed.record(host, {.command = u"true"_s, .at = utcAt(1'000)});
    }
    for (const QString& name : QDir(directory.path()).entryList(QDir::Files)) {
        if (!before.contains(name))
            return directory.filePath(name);
    }
    return {};
}

} // namespace

class CommandHistoryTest final : public QObject {
    Q_OBJECT

private slots:
    void ignoresUnrecordableCommands_data()
    {
        QTest::addColumn<QString>("command");
        QTest::addColumn<bool>("recorded");

        QTest::newRow("empty") << QString() << false;
        QTest::newRow("single space") << u" "_s << false;
        QTest::newRow("leading space") << u" export SECRET=1"_s << false;
        QTest::newRow("leading non-breaking space") << u"\u00a0ls"_s << false;
        QTest::newRow("only newline") << u"\n"_s << false;
        QTest::newRow("leading newline") << u"\nls"_s << false;
        QTest::newRow("tab") << u"echo\thello"_s << false;
        QTest::newRow("carriage return") << u"echo hi\r\necho bye"_s << false;
        QTest::newRow("escape sequence") << u"ls \x1b[31mred"_s << false;
        QTest::newRow("bell") << u"echo \x07"_s << false;
        QTest::newRow("delete control") << u"echo \x7f"_s << false;
        QTest::newRow("nul character") << u"ls\0a"_s << false;
        QTest::newRow("c1 control") << u"echo \u0085"_s << false;
        QTest::newRow("plain command") << u"git status"_s << true;
        QTest::newRow("unicode text") << u"echo 你好世界"_s << true;
        QTest::newRow("multiline command with indented body") << u"for x in a b; do\n  echo $x\ndone"_s << true;
    }

    void ignoresUnrecordableCommands()
    {
        QFETCH(QString, command);
        QFETCH(bool, recorded);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        CommandHistory history(directory.path(), 100, [] { return utcAt(10'000); });
        QCOMPARE(history.record(u"box"_s, {.command = command, .at = utcAt(1'000)}), recorded);
        QCOMPARE(commandsOf(history.candidates(u"box"_s)), recorded ? QStringList{command} : QStringList{});
    }

    void ignoredCommandLeavesNoTraceInTransitions()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            CommandHistory history(directory.path(), 100, [] { return utcAt(10'000); });
            QVERIFY(history.record(u"box"_s, {.command = u"git add ."_s, .at = utcAt(1'000)}));
            QVERIFY(!history.record(u"box"_s, {.command = u" export TOKEN=secret"_s, .at = utcAt(2'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"git commit"_s, .at = utcAt(3'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"git status"_s, .at = utcAt(3'000),
                                              .previousCommand = u" export OTHER=secret"_s}));
        }
        for (const QString& name : QDir(directory.path()).entryList(QDir::Files))
            QVERIFY(!readBytes(directory.filePath(name)).contains("secret"));

        CommandHistory reopened(directory.path(), 100, [] { return utcAt(10'000); });
        const auto ranked = reopened.candidates(u"box"_s, {
            .input = u"git "_s,
            .previousCommand = u"git add ."_s,
            .now = utcAt(10'000),
        });
        QCOMPARE(commandsOf(ranked).first(), u"git commit"_s);
    }

    void recordsUpdatesAndIsolatesHosts_data()
    {
        QTest::addColumn<QString>("firstHost");
        QTest::addColumn<QString>("secondHost");

        QTest::newRow("case-only difference") << u"prod"_s << u"Prod"_s;
        QTest::newRow("ports and colons") << u"ssh:dev@10.0.0.1:22"_s << u"ssh:dev@10.0.0.1:2222"_s;
        QTest::newRow("ipv6 and slashes") << u"[2001:db8::1]:22"_s << u"local/bash"_s;
        QTest::newRow("windows reserved names") << u"CON"_s << u"nul"_s;
        QTest::newRow("percent and unicode") << u"a%2fb"_s << u"服务器-1"_s;
    }

    void recordsUpdatesAndIsolatesHosts()
    {
        QFETCH(QString, firstHost);
        QFETCH(QString, secondHost);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            CommandHistory history(directory.path(), 100, [] { return utcAt(50'000); });
            QVERIFY(history.record(firstHost, {
                .command = u"git status"_s,
                .directory = u"/work/one"_s,
                .exitCode = 1,
                .at = utcAt(10'000),
            }));
            QVERIFY(history.record(firstHost, {
                .command = u"git status"_s,
                .directory = u"/work/two"_s,
                .exitCode = 0,
                .at = utcAt(20'000),
            }));
            QVERIFY(history.record(secondHost, {
                .command = u"docker ps"_s,
                .directory = u"/srv"_s,
                .exitCode = 127,
                .at = utcAt(30'000),
            }));
        }

        CommandHistory reopened(directory.path(), 100, [] { return utcAt(50'000); });
        QCOMPARE(reopened.candidates(firstHost), (QList<CommandHistory::Entry>{{
            .command = u"git status"_s,
            .count = 2,
            .lastUsed = utcAt(20'000),
            .lastDirectory = u"/work/two"_s,
            .lastExitCode = 0,
        }}));
        QCOMPARE(reopened.candidates(secondHost), (QList<CommandHistory::Entry>{{
            .command = u"docker ps"_s,
            .count = 1,
            .lastUsed = utcAt(30'000),
            .lastDirectory = u"/srv"_s,
            .lastExitCode = 127,
        }}));
    }

    void readsEachHostOnlyOnFirstUse()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString brokenFile = seedHostFile(directory, u"gamma"_s);
        QVERIFY(!brokenFile.isEmpty());
        QVERIFY(writeBytes(brokenFile, "{ broken"));
        {
            CommandHistory seed(directory.path(), 100, [] { return utcAt(5'000); });
            QVERIFY(seed.record(u"alpha"_s, {.command = u"ls -la"_s, .at = utcAt(1'000)}));
        }

        CommandHistory history(directory.path(), 100, [] { return utcAt(5'000); });
        QCOMPARE(commandsOf(history.candidates(u"alpha"_s)), QStringList{u"ls -la"_s});
        // Untouched hosts are not read yet.
        QVERIFY(history.problem(u"gamma"_s).isEmpty());
        QVERIFY(QFile::exists(brokenFile));

        QVERIFY(history.candidates(u"gamma"_s).isEmpty());
        QVERIFY(!history.problem(u"gamma"_s).isEmpty());
    }

    void evictsLeastRecentlyUsedWhenCountExceedsLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            CommandHistory history(directory.path(), 3, [] { return utcAt(100'000); });
            QVERIFY(history.record(u"box"_s, {.command = u"cmd1"_s, .at = utcAt(1'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"cmd2"_s, .at = utcAt(2'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"cmd3"_s, .at = utcAt(3'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"cmd1"_s, .at = utcAt(4'000)}));
            QVERIFY(history.record(u"box"_s, {.command = u"cmd4"_s, .at = utcAt(5'000)}));
            QCOMPARE(commandsOf(history.candidates(u"box"_s, {.now = utcAt(10'000)})),
                     (QStringList{u"cmd1"_s, u"cmd4"_s, u"cmd3"_s}));
        }

        CommandHistory reopened(directory.path(), 2, [] { return utcAt(100'000); });
        const QStringList kept = commandsOf(reopened.candidates(u"box"_s, {.now = utcAt(10'000)}));
        QCOMPARE(kept, (QStringList{u"cmd1"_s, u"cmd4"_s}));
    }

    void dropsOldestEntriesOnSaveToStayReadableWithinOneMiB()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString padding(16 * 1024, u'x');
        {
            CommandHistory history(directory.path(), 5000, [] { return utcAt(1'000'000); });
            for (int i = 0; i < 80; ++i) {
                QVERIFY(history.record(u"box"_s, {
                    .command = u"echo %1 %2"_s.arg(i).arg(padding),
                    .at = utcAt(1'000 + i * 1'000),
                }));
            }
            QVERIFY(history.candidates(u"box"_s).size() < 80);
        }

        CommandHistory reopened(directory.path(), 5000, [] { return utcAt(1'000'000); });
        const QStringList loaded = commandsOf(reopened.candidates(u"box"_s, {.now = utcAt(1'000'000)}));
        QVERIFY(reopened.problem(u"box"_s).isEmpty());
        QVERIFY(!loaded.isEmpty());
        QVERIFY(loaded.size() < 80);
        QCOMPARE(loaded.first(), u"echo 79 %1"_s.arg(padding));
        QVERIFY(!loaded.contains(u"echo 0 %1"_s.arg(padding)));
    }

    void brokenFilesKeepOriginalAsideAndStartFresh_data()
    {
        QTest::addColumn<QByteArray>("corrupted");

        QTest::newRow("truncated json") << QByteArray("{ not valid json");
        QTest::newRow("invalid utf8") << QByteArray("\xff\xfe\x80\x01");
        QTest::newRow("array root") << QByteArray("[1, 2, 3]");
        QTest::newRow("wrong entries type") << QByteArray(R"({"entries": "none"})");
        QTest::newRow("oversized file") << QByteArray(int(JsonFile::maximumBytes) + 32, 'a');
    }

    void brokenFilesKeepOriginalAsideAndStartFresh()
    {
        QFETCH(QByteArray, corrupted);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString brokenPath = seedHostFile(directory, u"broken"_s);
        QVERIFY(!brokenPath.isEmpty());
        QVERIFY(writeBytes(brokenPath, corrupted));
        {
            CommandHistory healthy(directory.path(), 100, [] { return utcAt(5'000); });
            QVERIFY(healthy.record(u"other"_s, {.command = u"uname -a"_s, .at = utcAt(1'000)}));
        }

        {
            CommandHistory history(directory.path(), 100, [] { return utcAt(20'000); });
            QVERIFY(history.candidates(u"broken"_s, {.input = u"git"_s, .now = utcAt(20'000)}).isEmpty());
            QVERIFY(!history.problem(u"broken"_s).isEmpty());
            QCOMPARE(commandsOf(history.candidates(u"other"_s)), QStringList{u"uname -a"_s});
            QVERIFY(history.record(u"broken"_s, {.command = u"git status"_s, .at = utcAt(21'000)}));
        }

        const QStringList backups = QDir(directory.path()).entryList({u"invalid-*.json"_s}, QDir::Files);
        QCOMPARE(backups.size(), 1);
        QCOMPARE(readBytes(directory.filePath(backups.first())), corrupted);

        CommandHistory reopened(directory.path(), 100, [] { return utcAt(30'000); });
        QVERIFY(reopened.problem(u"broken"_s).isEmpty());
        QCOMPARE(commandsOf(reopened.candidates(u"broken"_s)), QStringList{u"git status"_s});
    }

    void skipsInvalidEntriesWithoutMarkingFileDamaged()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = seedHostFile(directory, u"box"_s);
        QVERIFY(!path.isEmpty());
        QVERIFY(writeBytes(path, R"({
            "entries": [
                {"command": "git status", "count": 3, "lastDirectory": "/repo", "lastExitCode": 0, "lastUsedMs": 5000},
                {"command": 123, "count": 1, "lastUsedMs": 6000},
                {"command": " leading-space", "count": 1, "lastUsedMs": 7000},
                {"command": "bad-count", "count": 0, "lastUsedMs": 7500},
                {"command": "cargo test", "count": 2, "lastDirectory": "/repo", "lastExitCode": 0, "lastUsedMs": 8000}
            ]
        })"));

        CommandHistory history(directory.path(), 100, [] { return utcAt(10'000); });
        QCOMPARE(commandsOf(history.candidates(u"box"_s, {.now = utcAt(10'000)})),
                 (QStringList{u"git status"_s, u"cargo test"_s}));
        QVERIFY(history.problem(u"box"_s).isEmpty());
        QVERIFY(QDir(directory.path()).entryList({u"invalid-*.json"_s}, QDir::Files).isEmpty());
    }

    void rankingRules_data()
    {
        QTest::addColumn<QList<CommandHistory::Execution>>("executions");
        QTest::addColumn<CommandHistory::Query>("query");
        QTest::addColumn<QStringList>("expectedOrder");

        constexpr qint64 t1 = 1'000'000;
        constexpr qint64 t2 = 50'000'000;
        constexpr qint64 now = 50'010'000;

        {
            QList<CommandHistory::Execution> execs;
            for (int i = 0; i < 20; ++i) {
                execs.append({
                    .command = u"git cat-file -p HEAD"_s,
                    .directory = u"/repo"_s,
                    .exitCode = 0,
                    .at = utcAt(t2),
                });
            }
            execs.append({
                .command = u"cat README.md"_s,
                .directory = u"/other"_s,
                .exitCode = 1,
                .at = utcAt(t1),
            });
            QTest::newRow("prefix beats fuzzy") << execs
                << CommandHistory::Query{.input = u"cat"_s, .directory = u"/repo"_s, .now = utcAt(now)}
                << QStringList{u"cat README.md"_s, u"git cat-file -p HEAD"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"echo git "_s, .at = utcAt(t2)},
                {.command = u"gitk"_s, .at = utcAt(t2)},
                {.command = u"git status"_s, .at = utcAt(t1)},
            };
            QTest::newRow("trailing space belongs to the prefix") << execs
                << CommandHistory::Query{.input = u"git "_s, .now = utcAt(now)}
                << QStringList{u"git status"_s, u"gitk"_s, u"echo git "_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"echo digits"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1)},
                {.command = u"sudo git status"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1)},
            };
            QTest::newRow("word-boundary fuzzy beats mid-word fuzzy") << execs
                << CommandHistory::Query{.input = u"gits"_s, .directory = u"/a"_s, .now = utcAt(now)}
                << QStringList{u"sudo git status"_s, u"echo digits"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"git diff"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
            };
            QTest::newRow("higher frequency wins") << execs
                << CommandHistory::Query{.input = u"git"_s, .directory = u"/a"_s, .now = utcAt(now)}
                << QStringList{u"git status"_s, u"git diff"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"git log"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git fetch"_s, .directory = u"/a"_s, .exitCode = 0, .at = utcAt(t2), .previousCommand = QString()},
            };
            QTest::newRow("more recent execution wins") << execs
                << CommandHistory::Query{.input = u"git"_s, .directory = u"/a"_s, .now = utcAt(now)}
                << QStringList{u"git fetch"_s, u"git log"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"make clean"_s, .directory = u"/srv/other"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"make build"_s, .directory = u"/srv/current"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
            };
            QTest::newRow("same directory bonus wins") << execs
                << CommandHistory::Query{.input = u"make"_s, .directory = u"/srv/current"_s, .now = utcAt(now)}
                << QStringList{u"make build"_s, u"make clean"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"make unknown"_s, .directory = QString(), .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"make known"_s, .directory = u"/srv/app"_s, .exitCode = 0, .at = utcAt(t2), .previousCommand = QString()},
            };
            QTest::newRow("empty query directory gives no directory bonus") << execs
                << CommandHistory::Query{.input = u"make"_s, .directory = QString(), .now = utcAt(now)}
                << QStringList{u"make known"_s, u"make unknown"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"older-once"_s, .directory = u"/srv"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"newer-once"_s, .directory = u"/srv"_s, .exitCode = 0, .at = utcAt(t2), .previousCommand = QString()},
            };
            QTest::newRow("empty input ranks all entries by history score") << execs
                << CommandHistory::Query{.input = QString(), .directory = u"/srv"_s, .now = utcAt(now)}
                << QStringList{u"newer-once"_s, u"older-once"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"deploy staging"_s, .directory = u"/srv"_s, .exitCode = 2, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"deploy prod"_s, .directory = u"/srv"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
            };
            QTest::newRow("exit code zero bonus wins") << execs
                << CommandHistory::Query{.input = u"deploy"_s, .directory = u"/srv"_s, .now = utcAt(now)}
                << QStringList{u"deploy prod"_s, u"deploy staging"_s};
        }

        {
            const QList<CommandHistory::Execution> execs{
                {.command = u"git commit"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = u"git add ."_s},
                {.command = u"git commit"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = u"git add ."_s},
                {.command = u"git commit"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = u"git add ."_s},
                {.command = u"git push"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = u"git add ."_s},
                {.command = u"git push"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git push"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
                {.command = u"git status"_s, .directory = u"/repo"_s, .exitCode = 0, .at = utcAt(t1), .previousCommand = QString()},
            };
            QTest::newRow("following previous command bonus scales with frequency") << execs
                << CommandHistory::Query{
                       .input = u"git "_s,
                       .directory = u"/repo"_s,
                       .previousCommand = u"git add ."_s,
                       .now = utcAt(now),
                   }
                << QStringList{u"git commit"_s, u"git push"_s, u"git status"_s};
        }
    }

    void rankingRules()
    {
        QFETCH(QList<CommandHistory::Execution>, executions);
        QFETCH(CommandHistory::Query, query);
        QFETCH(QStringList, expectedOrder);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        CommandHistory history(directory.path(), 100, [] { return utcAt(0); });
        for (const auto& execution : executions)
            QVERIFY(history.record(u"box"_s, execution));

        QCOMPARE(commandsOf(history.candidates(u"box"_s, query)), expectedOrder);
    }

    void respectsCandidateLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        CommandHistory history(directory.path(), 100, [] { return utcAt(10'000); });
        for (int i = 0; i < 10; ++i)
            QVERIFY(history.record(u"box"_s, {.command = u"git step-%1"_s.arg(i), .at = utcAt(1'000 * (i + 1))}));

        const auto topThree = history.candidates(u"box"_s, {.input = u"git"_s, .now = utcAt(20'000), .limit = 3});
        QCOMPARE(commandsOf(topThree), (QStringList{u"git step-9"_s, u"git step-8"_s, u"git step-7"_s}));
    }

    void clearsSingleHostAndAllHostsIncludingUnloadedOnes()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        {
            CommandHistory seed(directory.path(), 100, [] { return utcAt(10'000); });
            QVERIFY(seed.record(u"a"_s, {.command = u"cmd-a"_s, .at = utcAt(1'000)}));
            QVERIFY(seed.record(u"b"_s, {.command = u"cmd-b"_s, .at = utcAt(2'000)}));
            QVERIFY(seed.record(u"c"_s, {.command = u"cmd-c"_s, .at = utcAt(3'000)}));
        }

        {
            CommandHistory history(directory.path(), 100, [] { return utcAt(10'000); });
            QCOMPARE(commandsOf(history.candidates(u"b"_s)), QStringList{u"cmd-b"_s});
            history.clear(u"a"_s);
            QVERIFY(history.candidates(u"a"_s).isEmpty());
        }

        {
            CommandHistory afterSingleClear(directory.path(), 100, [] { return utcAt(10'000); });
            QVERIFY(afterSingleClear.candidates(u"a"_s).isEmpty());
            QCOMPARE(commandsOf(afterSingleClear.candidates(u"b"_s)), QStringList{u"cmd-b"_s});
            // `c` stays unloaded on disk while clearAll() runs.
            afterSingleClear.clearAll();
            QVERIFY(afterSingleClear.candidates(u"b"_s).isEmpty());
            QVERIFY(afterSingleClear.record(u"d"_s, {.command = u"cmd-d"_s, .at = utcAt(4'000)}));
        }

        CommandHistory reopened(directory.path(), 100, [] { return utcAt(10'000); });
        QVERIFY(reopened.candidates(u"a"_s).isEmpty());
        QVERIFY(reopened.candidates(u"b"_s).isEmpty());
        QVERIFY(reopened.candidates(u"c"_s).isEmpty());
        QCOMPARE(commandsOf(reopened.candidates(u"d"_s)), QStringList{u"cmd-d"_s});
    }
};

QTEST_GUILESS_MAIN(CommandHistoryTest)
#include "command_history_test.moc"
