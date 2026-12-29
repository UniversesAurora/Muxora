#include "common/json_file.hpp"
#include "completion/command_completion.hpp"
#include "completion/command_specs.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <functional>

using namespace Qt::StringLiterals;
using muxora::CommandSpecs;
using Candidate = CommandSpecs::Candidate;
using CandidateKind = CommandSpecs::CandidateKind;
using Completion = CommandSpecs::Completion;

namespace {

bool writeSpec(const QTemporaryDir& dir, const QString& fileName, const QByteArray& bytes)
{
    QFile file(dir.filePath(fileName));
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QStringList textsOf(const QList<Candidate>& candidates)
{
    QStringList list;
    list.reserve(candidates.size());
    for (const Candidate& candidate : candidates)
        list.append(candidate.text);
    return list;
}

bool seedFixtureSpecs(const QTemporaryDir& dir)
{
    const QByteArray toolSpec = R"json({
        "name": "tool",
        "options": [
            {"name": ["--config", "-c"], "description": "Config file", "persistent": true, "args": [{"files": true}]},
            {"name": "-v", "description": "Verbosity", "persistent": true, "repeatable": 3},
            {"name": "--tag", "description": "Tag label", "repeatable": true, "args": [{}]},
            {"name": "--color", "description": "Color mode", "requiresSeparator": true, "args": [{"values": ["auto", "always", "never"]}]}
        ],
        "subcommands": [
            {
                "name": ["checkout", "co"],
                "description": "Switch branch",
                "options": [
                    {"name": ["-b", "--branch"], "description": "Create branch", "args": [{}]},
                    {"name": "--ours", "exclusiveOn": ["--theirs"]},
                    {"name": "--theirs"}
                ],
                "args": [
                    {"optional": true, "values": ["HEAD", {"name": "-", "hidden": true}], "commands": [["tool", "branches"]]}
                ]
            },
            {
                "name": "cherry-pick",
                "description": "Apply commit"
            },
            {
                "name": "copy",
                "optionsBeforeArgs": true,
                "options": [
                    {"name": "-a", "description": "Archive"},
                    {"name": "-A", "description": "ACL"}
                ],
                "args": [
                    {"values": ["local", "remote"]},
                    {"variadic": true, "files": true, "folders": true}
                ]
            },
            {
                "name": "echo",
                "options": [{"name": "-n"}],
                "args": [{"variadic": true, "noOptionBreak": true}]
            },
            {
                "name": "exec",
                "options": [{"name": "-i"}, {"name": "-t"}],
                "args": [{}, {"isCommand": true}]
            },
            {
                "name": "compose",
                "loadSpec": "subtool"
            }
        ]
    })json";

    const QByteArray subtoolSpec = R"json({
        "name": "subtool",
        "subcommands": [
            {
                "name": "up",
                "options": [{"name": ["-d", "--detach"], "description": "Detached mode"}],
                "args": [{"optional": true, "folders": true}]
            }
        ]
    })json";

    const QByteArray sudoSpec = R"json({
        "name": "sudo",
        "options": [
            {"name": ["-u", "--user"], "args": [{}]},
            {"name": ["-h", "--help"]}
        ],
        "args": [{"isCommand": true}]
    })json";

    const QByteArray cycleASpec = R"json({"name": "cycle-a", "loadSpec": "cycle-b"})json";
    const QByteArray cycleBSpec = R"json({
        "name": "cycle-b",
        "loadSpec": "cycle-a",
        "options": [{"name": "--ok"}]
    })json";

    return writeSpec(dir, u"tool.json"_s, toolSpec)
        && writeSpec(dir, u"subtool.json"_s, subtoolSpec)
        && writeSpec(dir, u"sudo.json"_s, sudoSpec)
        && writeSpec(dir, u"cycle-a.json"_s, cycleASpec)
        && writeSpec(dir, u"cycle-b.json"_s, cycleBSpec);
}

} // namespace

class CommandSpecsTest final : public QObject {
    Q_OBJECT

private slots:
    void loadsEachCommandOnFirstUseAndClearsCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(writeSpec(dir, u"alpha.json"_s, R"({"name":"alpha","subcommands":[{"name":"start"}]})"));
        QVERIFY(writeSpec(dir, u"beta.json"_s, "{ broken before first use"));

        CommandSpecs specs(dir.path());
        // Typing only the command word does not load its spec yet.
        QVERIFY(specs.complete(u"beta"_s).isEmpty());
        QCOMPARE(textsOf(specs.complete(u"alpha "_s).candidates), QStringList{u"start"_s});

        // `beta.json` has not been read yet, so fixing it now still takes effect.
        QVERIFY(writeSpec(dir, u"beta.json"_s, R"({"name":"beta","subcommands":[{"name":"run"}]})"));
        QCOMPARE(textsOf(specs.complete(u"beta "_s).candidates), QStringList{u"run"_s});

        // Once loaded, `alpha` is served from memory until clear() releases all specs.
        QVERIFY(QFile::remove(dir.filePath(u"alpha.json"_s)));
        QCOMPARE(textsOf(specs.complete(u"alpha "_s).candidates), QStringList{u"start"_s});
        specs.clear();
        QVERIFY(specs.complete(u"alpha "_s).isEmpty());
    }

    void rejectsMalformedOrUnsafeSpecs_data()
    {
        QTest::addColumn<QString>("fileName");
        QTest::addColumn<QByteArray>("contents");
        QTest::addColumn<QString>("commandLine");

        QTest::newRow("truncated json") << u"bad.json"_s << QByteArray("{ not json") << u"bad "_s;
        QTest::newRow("invalid utf8") << u"bad.json"_s << QByteArray("\xff\xfe\x80") << u"bad "_s;
        QTest::newRow("array root") << u"bad.json"_s << QByteArray("[1,2,3]") << u"bad "_s;
        QTest::newRow("missing name") << u"bad.json"_s << QByteArray(R"({"options":[{"name":"-a"}]})") << u"bad "_s;
        QTest::newRow("mismatched name") << u"bad.json"_s
            << QByteArray(R"({"name":"other","options":[{"name":"-a"}]})") << u"bad "_s;
        QTest::newRow("case mismatch on command name") << u"bad.json"_s
            << QByteArray(R"({"name":"bad","options":[{"name":"-a"}]})") << u"BAD "_s;
        QTest::newRow("oversized file") << u"bad.json"_s
            << QByteArray(int(muxora::JsonFile::maximumBytes) + 64, ' ') << u"bad "_s;
        QTest::newRow("relative script path") << u"bad.json"_s
            << QByteArray(R"({"name":"bad","options":[{"name":"-a"}]})") << u"./bad "_s;
        QTest::newRow("parent traversal") << u"bad.json"_s
            << QByteArray(R"({"name":"bad","options":[{"name":"-a"}]})") << u"../bad "_s;
    }

    void rejectsMalformedOrUnsafeSpecs()
    {
        QFETCH(QString, fileName);
        QFETCH(QByteArray, contents);
        QFETCH(QString, commandLine);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(writeSpec(dir, fileName, contents));

        CommandSpecs specs(dir.path());
        QVERIFY(specs.complete(commandLine).isEmpty());
    }

    void splitsShellCommandBeforeCursor_data()
    {
        QTest::addColumn<QString>("beforeCursor");
        QTest::addColumn<QString>("expectedPrefix");
        QTest::addColumn<qsizetype>("expectedReplaceStart");
        QTest::addColumn<QStringList>("mustContain");
        QTest::addColumn<bool>("expectedFiles");

        QTest::newRow("empty line") << QString() << QString() << qsizetype(0) << QStringList{} << false;
        QTest::newRow("only command word") << u"tool"_s << QString() << qsizetype(0) << QStringList{} << false;
        QTest::newRow("after pipe") << u"cat a.txt | tool che"_s
            << u"che"_s << qsizetype(17) << QStringList{u"checkout"_s, u"cherry-pick"_s} << false;
        QTest::newRow("after logical and") << u"mkdir d && tool compose "_s
            << QString() << qsizetype(24) << QStringList{u"up"_s} << false;
        QTest::newRow("after logical or") << u"false || tool compose up -"_s
            << u"-"_s << qsizetype(25) << QStringList{u"-d"_s, u"--detach"_s} << false;
        QTest::newRow("after semicolon") << u"echo a; tool che"_s
            << u"che"_s << qsizetype(13) << QStringList{u"checkout"_s} << false;
        QTest::newRow("multiline after newline") << u"echo first\ntool che"_s
            << u"che"_s << qsizetype(16) << QStringList{u"checkout"_s} << false;
        QTest::newRow("backslash line continuation stays in same command") << u"tool \\\nche"_s
            << u"che"_s << qsizetype(7) << QStringList{u"checkout"_s} << false;
        QTest::newRow("operators inside single quotes do not split") << u"tool --tag 'a | b && c' che"_s
            << u"che"_s << qsizetype(24) << QStringList{u"checkout"_s} << false;
        QTest::newRow("operators inside double quotes do not split") << u"tool --tag \"a; b \\\"| c\" che"_s
            << u"che"_s << qsizetype(24) << QStringList{u"checkout"_s} << false;
        QTest::newRow("ansi-c single quote with escaped apostrophe") << u"tool --tag $'don\\'t | split' che"_s
            << u"che"_s << qsizetype(29) << QStringList{u"checkout"_s} << false;
        QTest::newRow("unclosed quote in option value") << u"tool --color=\"alw"_s
            << u"alw"_s << qsizetype(13) << QStringList{u"always"_s} << false;
        QTest::newRow("escaped space in filename prefix") << u"tool -c my\\ fi"_s
            << u"my fi"_s << qsizetype(8) << QStringList{} << true;
        QTest::newRow("inside unclosed command substitution") << u"echo \"$(tool che"_s
            << u"che"_s << qsizetype(13) << QStringList{u"checkout"_s} << false;
        QTest::newRow("inside unclosed backtick substitution") << u"echo `tool che"_s
            << u"che"_s << qsizetype(11) << QStringList{u"checkout"_s} << false;
        QTest::newRow("after closed command substitution") << u"tool --tag $(echo v1) che"_s
            << u"che"_s << qsizetype(22) << QStringList{u"checkout"_s} << false;
        QTest::newRow("comment suppresses completions") << u"tool # che"_s
            << QString() << qsizetype(0) << QStringList{} << false;
        QTest::newRow("redirection target requests files") << u"tool checkout > /tmp/o"_s
            << u"/tmp/o"_s << qsizetype(16) << QStringList{} << true;
        QTest::newRow("completed redirection stripped from argv") << u"tool 2>/dev/null che"_s
            << u"che"_s << qsizetype(17) << QStringList{u"checkout"_s} << false;
        QTest::newRow("variable assignments before command") << u"FOO=1 BAR=\"a b\" BAZ+=2 tool che"_s
            << u"che"_s << qsizetype(28) << QStringList{u"checkout"_s} << false;
        QTest::newRow("quoted equals is command name not assignment") << u"\"FOO=1\" tool "_s
            << QString() << qsizetype(0) << QStringList{} << false;
        QTest::newRow("sudo with flags and assignment unwraps to target") << u"sudo -E -u root FOO=1 /usr/bin/tool che"_s
            << u"che"_s << qsizetype(36) << QStringList{u"checkout"_s} << false;
        QTest::newRow("sudo own options still complete before target command") << u"sudo -"_s
            << u"-"_s << qsizetype(5) << QStringList{u"-u"_s, u"--user"_s, u"-h"_s} << false;
        QTest::newRow("chained env and time prefixes unwrap") << u"env -i PATH=/usr/bin time -p tool che"_s
            << u"che"_s << qsizetype(34) << QStringList{u"checkout"_s} << false;
    }

    void splitsShellCommandBeforeCursor()
    {
        QFETCH(QString, beforeCursor);
        QFETCH(QString, expectedPrefix);
        QFETCH(qsizetype, expectedReplaceStart);
        QFETCH(QStringList, mustContain);
        QFETCH(bool, expectedFiles);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(seedFixtureSpecs(dir));

        CommandSpecs specs(dir.path());
        const Completion completion = specs.complete(beforeCursor);
        QCOMPARE(completion.prefix, expectedPrefix);
        QCOMPARE(completion.replaceStart, expectedReplaceStart);
        QCOMPARE(completion.files, expectedFiles);
        const QStringList got = textsOf(completion.candidates);
        if (mustContain.isEmpty()) {
            QVERIFY(got.isEmpty());
        } else {
            for (const QString& expected : mustContain)
                QVERIFY2(got.contains(expected), qPrintable(u"missing %1 in [%2]"_s.arg(expected, got.join(u", "_s))));
        }
    }

    void walksSubcommandsOptionsAndArguments_data()
    {
        QTest::addColumn<QString>("beforeCursor");
        QTest::addColumn<QStringList>("mustContain");
        QTest::addColumn<QStringList>("mustExclude");
        QTest::addColumn<bool>("expectedFiles");
        QTest::addColumn<bool>("expectedFolders");
        QTest::addColumn<QList<QStringList>>("expectedCommands");

        QTest::newRow("root lists subcommands before options")
            << u"tool "_s
            << QStringList{u"checkout"_s, u"co"_s, u"copy"_s, u"--config"_s, u"-v"_s}
            << QStringList{u"-b"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("subcommand alias enters subcommand and requests dynamic script")
            << u"tool co "_s
            << QStringList{u"HEAD"_s, u"-b"_s, u"--branch"_s, u"--config"_s}
            << QStringList{u"checkout"_s, u"-"_s}
            << false << false << QList<QStringList>{{u"tool"_s, u"branches"_s}};

        QTest::newRow("hidden value appears only on exact match")
            << u"tool checkout -"_s
            << QStringList{u"-"_s, u"-b"_s, u"--ours"_s}
            << QStringList{}
            << false << false << QList<QStringList>{};

        QTest::newRow("non-repeatable option and its alias are excluded once passed")
            << u"tool checkout -b feat -"_s
            << QStringList{u"--ours"_s, u"--theirs"_s, u"-v"_s}
            << QStringList{u"-b"_s, u"--branch"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("repeatable option stays available and bounded option stops at limit")
            << u"tool --tag one -vv -"_s
            << QStringList{u"--tag"_s, u"-v"_s}
            << QStringList{}
            << false << false << QList<QStringList>{};

        QTest::newRow("bounded repeatable option excluded after reaching max count")
            << u"tool -vv -v -"_s
            << QStringList{u"--tag"_s, u"--config"_s}
            << QStringList{u"-v"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("persistent option passed before subcommand stays excluded inside subcommand")
            << u"tool -c app.json checkout -"_s
            << QStringList{u"-b"_s, u"-v"_s}
            << QStringList{u"-c"_s, u"--config"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("mutually exclusive options exclude each other symmetrically")
            << u"tool checkout --theirs -"_s
            << QStringList{u"-b"_s}
            << QStringList{u"--ours"_s, u"--theirs"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("mandatory option argument suppresses options and requests files")
            << u"tool -c "_s
            << QStringList{}
            << QStringList{u"-v"_s, u"checkout"_s}
            << true << false << QList<QStringList>{};

        QTest::newRow("attached short option argument completes argument directly")
            << u"tool -csrc/"_s
            << QStringList{}
            << QStringList{u"-v"_s}
            << true << false << QList<QStringList>{};

        QTest::newRow("requiresSeparator option does not consume next token as its argument")
            << u"tool --color "_s
            << QStringList{u"checkout"_s, u"--tag"_s}
            << QStringList{u"always"_s, u"--color"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("inline equals completes option fixed values")
            << u"tool --color=a"_s
            << QStringList{u"auto"_s, u"always"_s}
            << QStringList{u"never"_s, u"checkout"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("positional arguments advance from first to second variadic arg")
            << u"tool copy local "_s
            << QStringList{}
            << QStringList{u"local"_s, u"remote"_s, u"-a"_s}
            << true << true << QList<QStringList>{};

        QTest::newRow("double dash ends option parsing")
            << u"tool checkout -- -"_s
            << QStringList{u"-"_s}
            << QStringList{u"-b"_s, u"--ours"_s, u"-v"_s}
            << false << false << QList<QStringList>{{u"tool"_s, u"branches"_s}};

        QTest::newRow("noOptionBreak keeps variadic argument from offering options")
            << u"tool echo hello -"_s
            << QStringList{}
            << QStringList{u"-n"_s, u"-v"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("loadSpec delegates to target command spec")
            << u"tool compose up "_s
            << QStringList{u"-d"_s, u"--detach"_s}
            << QStringList{}
            << false << true << QList<QStringList>{};

        QTest::newRow("isCommand transitions into nested command spec")
            << u"tool exec -it container subtool up -"_s
            << QStringList{u"-d"_s, u"--detach"_s}
            << QStringList{u"-i"_s, u"-t"_s}
            << false << false << QList<QStringList>{};

        QTest::newRow("cyclic loadSpec terminates cleanly")
            << u"cycle-a -"_s
            << QStringList{u"--ok"_s}
            << QStringList{}
            << false << false << QList<QStringList>{};
    }

    void walksSubcommandsOptionsAndArguments()
    {
        QFETCH(QString, beforeCursor);
        QFETCH(QStringList, mustContain);
        QFETCH(QStringList, mustExclude);
        QFETCH(bool, expectedFiles);
        QFETCH(bool, expectedFolders);
        QFETCH(QList<QStringList>, expectedCommands);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(seedFixtureSpecs(dir));

        CommandSpecs specs(dir.path());
        const Completion completion = specs.complete(beforeCursor);
        QCOMPARE(completion.files, expectedFiles);
        QCOMPARE(completion.folders, expectedFolders);
        QCOMPARE(completion.commands, expectedCommands);

        const QStringList got = textsOf(completion.candidates);
        for (const QString& expected : mustContain)
            QVERIFY2(got.contains(expected), qPrintable(u"missing %1 in [%2]"_s.arg(expected, got.join(u", "_s))));
        for (const QString& forbidden : mustExclude)
            QVERIFY2(!got.contains(forbidden), qPrintable(u"unexpected %1 in [%2]"_s.arg(forbidden, got.join(u", "_s))));
    }

    void ranksPrefixAndExactCaseAheadOfFuzzy_data()
    {
        QTest::addColumn<QString>("beforeCursor");
        QTest::addColumn<QString>("expectedFirst");

        QTest::newRow("prefix subcommand beats fuzzy") << u"tool co"_s << u"co"_s;
        QTest::newRow("fuzzy subsequence finds hyphenated subcommand") << u"tool cpk"_s << u"cherry-pick"_s;
        QTest::newRow("uppercase short flag beats lowercase") << u"tool copy -A"_s << u"-A"_s;
        QTest::newRow("lowercase short flag beats uppercase") << u"tool copy -a"_s << u"-a"_s;
    }

    void ranksPrefixAndExactCaseAheadOfFuzzy()
    {
        QFETCH(QString, beforeCursor);
        QFETCH(QString, expectedFirst);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(seedFixtureSpecs(dir));

        CommandSpecs specs(dir.path());
        const QList<Candidate> candidates = specs.complete(beforeCursor).candidates;
        QVERIFY(!candidates.isEmpty());
        QCOMPARE(candidates.first().text, expectedFirst);
    }

    void completesBundledSpecs_data()
    {
        QTest::addColumn<QString>("beforeCursor");
        QTest::addColumn<QString>("expectedText");
        QTest::addColumn<CandidateKind>("expectedKind");
        QTest::addColumn<bool>("expectedFiles");
        QTest::addColumn<bool>("expectedFolders");
        QTest::addColumn<bool>("expectsDynamicCommands");

        QTest::newRow("git subcommand") << u"git che"_s
            << u"checkout"_s << CandidateKind::Subcommand << false << false << false;
        QTest::newRow("git commit option") << u"git commit --am"_s
            << u"--amend"_s << CandidateKind::Option << false << false << false;
        QTest::newRow("sudo systemctl subcommand") << u"sudo systemctl res"_s
            << u"restart"_s << CandidateKind::Subcommand << false << false << false;
        QTest::newRow("docker compose delegated subcommand") << u"docker compose "_s
            << u"up"_s << CandidateKind::Subcommand << false << false << false;
        QTest::newRow("curl fixed option value") << u"curl -X "_s
            << u"POST"_s << CandidateKind::Value << false << false << false;
        QTest::newRow("cd requests folders only") << u"cd "_s
            << QString() << CandidateKind::Value << false << true << false;
        QTest::newRow("ssh -F requests config file") << u"ssh -F "_s
            << QString() << CandidateKind::Value << true << false << false;
        QTest::newRow("kubectl get requests dynamic resource command") << u"kubectl get "_s
            << u"-o"_s << CandidateKind::Option << false << false << true;
    }

    void completesBundledSpecs()
    {
        QFETCH(QString, beforeCursor);
        QFETCH(QString, expectedText);
        QFETCH(CandidateKind, expectedKind);
        QFETCH(bool, expectedFiles);
        QFETCH(bool, expectedFolders);
        QFETCH(bool, expectsDynamicCommands);

        CommandSpecs specs;
        const Completion completion = specs.complete(beforeCursor);
        QCOMPARE(completion.files, expectedFiles);
        QCOMPARE(completion.folders, expectedFolders);
        QCOMPARE(!completion.commands.isEmpty(), expectsDynamicCommands);

        if (!expectedText.isEmpty()) {
            const auto found = std::ranges::find(completion.candidates, expectedText, &Candidate::text);
            QVERIFY2(found != completion.candidates.end(),
                     qPrintable(u"missing %1 in [%2]"_s.arg(expectedText, textsOf(completion.candidates).join(u", "_s))));
            QCOMPARE(found->kind, expectedKind);
        }
    }

    void bundledDynamicCommandsAreAllAuditedReadOnly()
    {
        CommandSpecs specs;
        const QDir dir(specs.directory());
        const QStringList files = dir.entryList({u"*.json"_s}, QDir::Files);
        QVERIFY(!files.isEmpty());

        int dynamicCount = 0;
        std::function<void(const QString&, const QJsonObject&)> checkNode =
            [&](const QString& file, const QJsonObject& node) {
                const auto checkArgs = [&](const QJsonArray& args) {
                    for (const QJsonValue& argVal : args) {
                        for (const QJsonValue& cmdVal : argVal.toObject().value(u"commands"_s).toArray()) {
                            QStringList argv;
                            for (const QJsonValue& part : cmdVal.toArray())
                                argv.append(part.toString());
                            ++dynamicCount;
                            QVERIFY2(muxora::CommandCompletion::isAllowedDynamicCommand(argv),
                                     qPrintable(u"%1: disallowed dynamic command [%2]"_s.arg(file, argv.join(u' '))));
                        }
                    }
                };
                checkArgs(node.value(u"args"_s).toArray());
                for (const QJsonValue& opt : node.value(u"options"_s).toArray())
                    checkArgs(opt.toObject().value(u"args"_s).toArray());
                for (const QJsonValue& sub : node.value(u"subcommands"_s).toArray())
                    checkNode(file, sub.toObject());
            };

        for (const QString& fileName : files) {
            QFile file(dir.filePath(fileName));
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
            QVERIFY2(doc.isObject(), qPrintable(fileName));
            checkNode(fileName, doc.object());
        }
        QVERIFY(dynamicCount > 0);
        // `uv run` must not execute arbitrary project scripts for completion.
        QVERIFY(specs.complete(u"uv run "_s).commands.isEmpty());
    }
};

QTEST_GUILESS_MAIN(CommandSpecsTest)
#include "command_specs_test.moc"
