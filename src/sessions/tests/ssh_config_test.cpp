// SPDX-License-Identifier: MIT
#include "keys/tests/private_file.hpp"
#include "sessions/ssh_config/ssh_config_writer.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#ifdef Q_OS_WIN
#include "platform/windows/file_replace.hpp"
#include <qt_windows.h>
#include <aclapi.h>
#endif

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace muxora::ssh;

namespace {
const QString dev = u"dev"_s;
const SetOption port{dev, {"Port", {"22"}}};

void save(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray load(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
} // namespace

class SshConfigTest : public QObject {
    Q_OBJECT
private slots:
    void roundTrip_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("empty stays empty") << QByteArray("");
        QTest::newRow("no final LF after comment") << QByteArray("# note  ");
        QTest::newRow("mixed endings and BOM") << QByteArray("\xef\xbb\xbfHost dev\r\n\n\tPort=22\r\n");
        QTest::newRow("invalid UTF8 in directive") << QByteArray("X-Future \xff #\x80\n");
        QTest::newRow("quotes and physical continuation") << QByteArray("Match exec 'x #'\n Include a\\ b \\\n next\n");
    }

    void roundTrip()
    {
        QFETCH(QByteArray, bytes);
        QCOMPARE(Document::parse(bytes).toText(), bytes);
    }

    void edits_data()
    {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QList<Operation>>("ops");
        QTest::addColumn<QByteArray>("after");
        const auto row = [](const char* name, QByteArray before, QList<Operation> ops, QByteArray after) {
            QTest::newRow(name) << before << ops << after;
        };
        row("replace only first value", "Host dev\n pOrT = 1 #\xff\n Port 2", {port},
            "Host dev\n pOrT = 22 #\xff\n Port 2");
        row("inherit block style", "Host dev\r\n\tUSER=x", {port}, "Host dev\r\n\tUSER=x\r\n\tPORT=22");
        row("use file majority", "Host dev\nHost *\n user=x\n port=1\n", {port},
            "Host dev\n port=22\nHost *\n user=x\n port=1\n");
        row("remove option only", "Host dev\n Port 1\n X a\n", {RemoveOption{dev,"Port"}}, "Host dev\n X a\n");
        row("multiple identities", "Host dev\n", {SetOption{dev, {"IdentityFile", {"a","b"}}}},
            "Host dev\n    IdentityFile a\n    IdentityFile b\n");
        row("edit both", "Host dev b\n Port 1\n", {port}, "Host dev b\n Port 22\n");
        row("split copies unknown lines", "Host dev b\n X a\n Port 1\n", {SplitAlias{dev}, port},
            "Host dev\n X a\n Port 22\nHost b\n X a\n Port 1\n");
        row("rename one", "Host dev b\nHost dev\n", {RenameHost{dev,u"x"_s,Scope::One,1}}, "Host dev b\nHost x\n");
        row("rename all", "Host dev b\nHost dev\n", {RenameHost{dev,u"x"_s,Scope::All}}, "Host x b\nHost x\n");
        row("remove attached comments", "# keep\n\n# old\nHost dev\n X a\n# next\nHost b\n",
            {RemoveHost{dev}}, "# keep\n\n# next\nHost b\n");
        row("remove all", "Host dev\n Port 1\nHost dev\n Port 2\nHost b\n Port 3\n", {RemoveHost{dev, -1}}, "Host b\n Port 3\n");
        row("a command takes the whole line", "Host dev\n ProxyCommand a \"%h\" # old \n X a # note\n",
            {SetOption{dev, {"ProxyCommand", {"b # new"}}}, SetOption{dev, {"X", {"c"}}}},
            "Host dev\n ProxyCommand b # new \n X c # note\n");
        row("remove quoted alias", "Host x 'dev'  y # n\n", {RemoveHost{dev}}, "Host x  y # n\n");
        row("add before defaults", "Host b\nHost *\n", {AddHost{dev,{}}}, "Host b\nHost dev\nHost *\n");
        row("add where hosts are apart", "Host b\n User x\n\n# all\nHost *\n", {AddHost{dev, {{"Port", {"1"}}}}},
            "Host b\n User x\n\nHost dev\n Port 1\n\n# all\nHost *\n");
        row("global include after banner", "# hi\nHost dev\n", {InsertInclude{u"muxora/config"_s}},
            "# hi\n# Added by Muxora for synced sessions (ssh.config.syncAppSessions).\nInclude muxora/config\nHost dev\n");
        row("remove only owned pair", "Include muxora/config\n# Added by Muxora for synced sessions (ssh.config.syncAppSessions).\nInclude muxora/config\n",
            {RemoveMuxoraInclude{}}, "Include muxora/config\n");
    }

    void edits()
    {
        QFETCH(QByteArray, before);
        QFETCH(QList<Operation>, ops);
        QFETCH(QByteArray, after);
        Documents docs;
        docs.root = u"config"_s;
        docs.files.insert(docs.root, Document::parse(before));
        const Plan result = plan(docs, ops);
        QCOMPARE(result.issue, Issue::None);
        QCOMPARE(result.changes.value(docs.root), after);
    }

    void renameScopeAndDuplicateCheck()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev b\nHost dev\n");
        const auto docs = Documents::read(path);
        const auto request = plan(docs, {RenameHost{dev, u"new"_s}});
        QCOMPARE(request.issue, Issue::ChooseScope);
        QCOMPARE(request.occurrences.size(), 2);
        QCOMPARE(request.alternatives.size(), 2);
        QVERIFY(request.changes.isEmpty());
        QCOMPARE(plan(docs, {AddHost{u"b"_s, {}}}).issue, Issue::Duplicate);
        for (const auto& name : {u"bad*"_s, u"-box"_s, u"me@box"_s, u"box:22"_s})
            QCOMPARE(plan(docs, {AddHost{name, {}}}).issue, Issue::InvalidAlias);
    }

    void earlierWildcardRequiresConsent()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host d?? !dog\n Port 1\nHost dev\n Port 2\n");
        const auto docs = Documents::read(path);
        auto request = plan(docs, {port});
        QCOMPARE(request.issue, Issue::NeedsMove);
        QVERIFY(request.changes.isEmpty());
        QCOMPARE(request.alternatives.size(), 1);
        QCOMPARE(plan(docs, {request.alternatives.first(), port}).changes.value(path),
                 "Host dev\n Port 22\nHost d?? !dog\n Port 1\n");
    }

    void includesFromDirectoriesToo()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(u"teams/b"_s) && QDir(dir.path()).mkpath(u"teams/a"_s)
                && QDir(dir.path()).mkpath(u"teams/later"_s));
        save(dir.filePath(u"teams/b/hosts"_s), "Host second\n");
        save(dir.filePath(u"teams/a/hosts"_s), "Host first\n");
        save(dir.filePath(u"config"_s), "Include teams/*/hosts\n");
        const auto docs = Documents::read(dir.filePath(u"config"_s));
        QCOMPARE(docs.aliases, (QStringList{u"first"_s, u"second"_s}));
        // Where more may turn up.
        QVERIFY(docs.watched.contains(dir.filePath(u"teams/*"_s)));
        QVERIFY(docs.watched.contains(dir.filePath(u"teams/later/hosts"_s)));
    }

    void includedBlockHasItsOwnLocation()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s), child = dir.filePath(u"part one"_s);
        save(path, "Host * !dev\n Port 1\nHost *\n Include part\\ one\n");
        save(child, "Match exec 'false'\n Port 3\nHost dev b\n Port 4\n");
        const auto docs = Documents::read(path);
        QCOMPARE(analyze(docs, dev, "port").value, "4");
        const auto result = plan(docs, {port});
        QCOMPARE(result.conditions.size(), 1);
        QCOMPARE(result.shared, QStringList{u"b"_s});
        QCOMPARE(result.changes.keys(), QStringList{child});
        QCOMPARE(result.changes.value(child), "Match exec 'false'\n Port 3\nHost dev b\n Port 22\n");
        QCOMPARE(plan(docs, {port}, {u"*one"_s}).issue, Issue::Protected);
    }

    void ownOptionsOfAHost()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host *\n Compression yes\nHost dev b\n port 1\n Port 2\n IdentityFile a\n IdentityFile \"b c\" # new\n LocalForward 8080 a:80\n"
                   "Host dev\n IdentityFile d\n LocalForward 9090 b:90\n User me\n");
        QStringList lines;
        for (const auto& option : ownOptions(Documents::read(path), dev)) {
            for (const auto& value : option.values)
                lines << QString::fromUtf8(option.keyword + ' ' + value);
        }
        QCOMPARE(lines, (QStringList{u"port 1"_s, u"IdentityFile a"_s, u"IdentityFile \"b c\""_s, u"IdentityFile d"_s,
                                     u"LocalForward 8080 a:80"_s, u"LocalForward 9090 b:90"_s, u"User me"_s}));
    }

    void editsMultiValueOptionsAcrossBlocks()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev b\n  IdentityFile a\nHost dev\n  IdentityFile d\n");
        const auto docs = Documents::read(path);

        // Appending leaves the shared first block untouched.
        const auto appended = plan(docs, {SetOption{dev, {"IdentityFile", {"a", "d", "e"}}}});
        QCOMPARE(appended.issue, Issue::None);
        QVERIFY(appended.shared.isEmpty());
        QCOMPARE(appended.changes.value(path), "Host dev b\n  IdentityFile a\nHost dev\n  IdentityFile d\n  IdentityFile e\n");

        // Changing a value in the shared first block still flags the shared host.
        const auto editedFirst = plan(docs, {SetOption{dev, {"IdentityFile", {"x", "d"}}}});
        QCOMPARE(editedFirst.issue, Issue::None);
        QCOMPARE(editedFirst.shared, QStringList{u"b"_s});
        QCOMPARE(editedFirst.changes.value(path), "Host dev b\n  IdentityFile x\nHost dev\n  IdentityFile d\n");

        // Removing values removes directives from later blocks too.
        const auto trimmed = plan(docs, {SetOption{dev, {"IdentityFile", {"a"}}}});
        QCOMPARE(trimmed.issue, Issue::None);
        QVERIFY(trimmed.shared.isEmpty());
        QCOMPARE(trimmed.changes.value(path), "Host dev b\n  IdentityFile a\nHost dev\n");

        const auto removed = plan(docs, {RemoveOption{dev, "IdentityFile"}});
        QCOMPARE(removed.issue, Issue::None);
        QCOMPARE(removed.shared, QStringList{u"b"_s});
        QCOMPARE(removed.changes.value(path), "Host dev b\nHost dev\n");
    }

    void protectedHostFindsProtectedBlock()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath(u"gen"_s));
        const auto root = dir.filePath(u"config"_s);
        const auto gen = dir.filePath(u"gen/hosts"_s);
        save(gen, "Host managed\n  User bot\nHost mixed\n  User bot\n");
        save(root, "Include gen/*\nHost mine\n  User me\nHost mixed\n  Port 22\n");
        const auto docs = Documents::read(root);
        const QStringList patterns{dir.filePath(u"gen/*"_s)};
        QVERIFY(protectedHost(docs, u"mine"_s, patterns).isEmpty());
        QCOMPARE(protectedHost(docs, u"managed"_s, patterns), gen);
        QCOMPARE(protectedHost(docs, u"mixed"_s, patterns), gen);
    }

    void matchConditionTracksOnlyPrecedingRelevantBlocks()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Match exec 'one'\n  User other\nMatch exec 'two'\n  Port 3\nHost dev\n  User me\nMatch exec 'three'\n  Port 4\nHost dev\n  Port 5\nMatch exec 'four'\n  Port 6\n");
        const auto docs = Documents::read(path);

        // User is in the first block: only Match 'one' precedes it and touches User.
        const auto userAnalysis = analyze(docs, dev, "User");
        QCOMPARE(userAnalysis.conditions, (QList<MatchCondition>{{{path, 0, 0}, "Match exec 'one'"}}));

        // Port is defined in the second block: Match 'two' and 'three' precede it and touch Port; 'four' is after it.
        const auto portAnalysis = analyze(docs, dev, "Port");
        QCOMPARE(portAnalysis.conditions, (QList<MatchCondition>{{{path, 2, 2}, "Match exec 'two'"},
                                                                 {{path, 6, 6}, "Match exec 'three'"}}));

        // Compression is touched by no Match block and would go into the first block.
        QVERIFY(analyze(docs, dev, "Compression").conditions.isEmpty());
    }

    // Covers review #3, #4, #5: order-preserving multi-value edits, in-block Include order, and no shadowing move.
    void preservesOrderAndCommentsForMultiValueOptions()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);

        // Delete first item: second block keeps its comment untouched and is not flagged as shared.
        save(path, "Host dev\n    IdentityFile a # first key\nHost dev build\n    IdentityFile b # second key\n");
        const auto deleteFirst = plan(Documents::read(path), {SetOption{dev, {"IdentityFile", {"b"}}}});
        QCOMPARE(deleteFirst.issue, Issue::None);
        QVERIFY(deleteFirst.shared.isEmpty());
        QCOMPARE(deleteFirst.changes.value(path), "Host dev\nHost dev build\n    IdentityFile b # second key\n");

        // Delete middle item: surrounding items keep their original lines, comments, and blocks.
        save(path, "Host dev\n    IdentityFile a # k1\n    IdentityFile b # k2\nHost dev build\n    IdentityFile c # k3\n");
        const auto deleteMiddle = plan(Documents::read(path), {SetOption{dev, {"IdentityFile", {"a", "c"}}}});
        QCOMPARE(deleteMiddle.issue, Issue::None);
        QVERIFY(deleteMiddle.shared.isEmpty());
        QCOMPARE(deleteMiddle.changes.value(path), "Host dev\n    IdentityFile a # k1\nHost dev build\n    IdentityFile c # k3\n");

        // Duplicate values preserve occurrence order and untouched comments.
        save(path, "Host dev\n    IdentityFile dup # first\n    IdentityFile mid # mid\nHost dev build\n    IdentityFile dup # second\n");
        const auto dropFirstDup = plan(Documents::read(path), {SetOption{dev, {"IdentityFile", {"mid", "dup"}}}});
        QCOMPARE(dropFirstDup.issue, Issue::None);
        QVERIFY(dropFirstDup.shared.isEmpty());
        QCOMPARE(dropFirstDup.changes.value(path), "Host dev\n    IdentityFile mid # mid\nHost dev build\n    IdentityFile dup # second\n");

        const auto dropSecondDup = plan(Documents::read(path), {SetOption{dev, {"IdentityFile", {"dup", "mid"}}}});
        QCOMPARE(dropSecondDup.issue, Issue::None);
        QCOMPARE(dropSecondDup.shared, QStringList{u"build"_s});
        QCOMPARE(dropSecondDup.changes.value(path), "Host dev\n    IdentityFile dup # first\n    IdentityFile mid # mid\nHost dev build\n");

        // Include inside a Host block: read order follows ssh (a, b, c) and appending goes after c.
        const auto extra = dir.filePath(u"extra"_s);
        save(extra, "Host dev\n    IdentityFile b\n");
        save(path, "Host dev\n    IdentityFile a\n    Include extra\n    IdentityFile c\n");
        const auto docsWithInclude = Documents::read(path);
        const auto own = ownOptions(docsWithInclude, dev);
        QCOMPARE(own.size(), 1);
        QCOMPARE(own.first().values, (QList<QByteArray>{"a", "b", "c"}));
        const auto appendAfterInclude = plan(docsWithInclude, {SetOption{dev, {"IdentityFile", {"a", "b", "c", "d"}}}});
        QCOMPARE(appendAfterInclude.issue, Issue::None);
        QCOMPARE(appendAfterInclude.changes.keys(), QStringList{path});
        QCOMPARE(appendAfterInclude.changes.value(path), "Host dev\n    IdentityFile a\n    Include extra\n    IdentityFile c\n    IdentityFile d\n");

        // Earlier Host * multi-value directive does not shadow or trigger moving Host dev.
        save(path, "Host *\n    IdentityFile common\n    User default-user\nHost dev\n    IdentityFile personal\n    User developer\n");
        const auto noMove = plan(Documents::read(path), {SetOption{dev, {"IdentityFile", {"personal", "second"}}}});
        QCOMPARE(noMove.issue, Issue::None);
        QVERIFY(noMove.alternatives.isEmpty());
        QCOMPARE(noMove.changes.value(path),
                 "Host *\n    IdentityFile common\n    User default-user\nHost dev\n    IdentityFile personal\n    IdentityFile second\n    User developer\n");
    }

    // Covers review #10: Match preview keeps original location/text across multi-op plans and write() checks Match content.
    void matchConditionKeepsOriginalLocationAndDetectsContentChange()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev\n  User me\nMatch exec 'cond'\n  Port 99\nHost dev\n  Port 1\n");
        const auto docs = Documents::read(path);
        const QList<Operation> ops{SetOption{dev, {"HostName", {"10.0.0.1"}}}, SetOption{dev, {"Port", {"22"}}}};
        const auto planned = plan(docs, ops);
        QCOMPARE(planned.issue, Issue::None);
        QCOMPARE(planned.conditions, (QList<MatchCondition>{{{path, 2, 2}, "Match exec 'cond'"}}));

        // Changing Match text externally with the same block count must still conflict on write.
        save(path, "Host dev\n  User me\nMatch exec 'changed'\n  Port 99\nHost dev\n  Port 1\n");
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC)};
        QCOMPARE(write(docs, ops, opts).status, Status::Conflict);
    }

    // Covers review #11 & #20: clearing single-value option removes all own blocks' directives; protectedHosts uses index.
    void clearsSingleValueAcrossAllOwnBlocksAndIndexesProtectedHosts()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev\n  Port 22 # primary\n  Port 23 # fallback\nHost dev other\n  Port 24\n");
        const auto cleared = plan(Documents::read(path), {RemoveOption{dev, "Port"}});
        QCOMPARE(cleared.issue, Issue::None);
        QCOMPARE(cleared.shared, QStringList{u"other"_s});
        QCOMPARE(cleared.changes.value(path), "Host dev\nHost dev other\n");

        QVERIFY(QDir(dir.path()).mkpath(u"gen"_s));
        const auto gen = dir.filePath(u"gen/hosts"_s);
        save(gen, "Host locked\n  User bot\nHost mixed\n  User bot\n");
        save(path, "Include gen/*\nHost mine\n  User me\nHost mixed\n  Port 22\n");
        const auto docs = Documents::read(path);
        const auto map = protectedHosts(docs.aliasFiles, docs.targets, {dir.filePath(u"gen/*"_s)});
        QVERIFY(!map.contains(u"mine"_s));
        QCOMPARE(map.value(u"locked"_s), gen);
        QCOMPARE(map.value(u"mixed"_s), gen);
    }

    // What ssh would take from elsewhere is not written as if it counted.
    void addedValuesHaveToCount()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "User all\nHost b\n");
        const auto docs = Documents::read(path);
        QCOMPARE(plan(docs, {AddHost{dev, {{"User", {"me"}}}}}).issue, Issue::GlobalValue);
        QCOMPARE(plan(docs, {AddHost{dev, {{"Port", {"1"}}}}}).issue, Issue::None);
    }

    void addsNothingThatSshWouldNotFind()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s), child = dir.filePath(u"more"_s);
        save(path, "Host work*\n Include more\n");
        save(child, "Host work1\n");
        const auto docs = Documents::read(path);
        QCOMPARE(plan(docs, {AddHost{dev, {}, child}}).issue, Issue::Unreached);
        QCOMPARE(plan(docs, {AddHost{u"work2"_s, {}, child}}).issue, Issue::None);
        QCOMPARE(plan(docs, {AddHost{dev, {{"User", {"\"me"}}}}}).issue, Issue::InvalidValue);
    }

    // A name in two files is changed in both by one write, and so taken back.
    void takesBackAWholeWrite()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s), more = dir.filePath(u"more"_s);
        save(path, "Include more\nHost dev\n");
        save(more, "Host dev\n");
        const auto at = [&](int time) {
            return WriteOptions{dir.filePath(u"backups"_s), 5, QDateTime::fromMSecsSinceEpoch(time, QTimeZone::UTC)};
        };
        QVERIFY(beforeLastWrite(Documents::read(path), at(0).backupDirectory).isEmpty());
        QCOMPARE(write(Documents::read(path), {SetOption{dev, {"User", {"me"}}}}, at(1)).status, Status::Written);
        QCOMPARE(write(Documents::read(path), {RenameHost{dev, u"new"_s, Scope::All}}, at(2)).status, Status::Written);
        const auto docs = Documents::read(path);
        const auto before = beforeLastWrite(docs, at(3).backupDirectory);
        QCOMPARE(before.keys(), (QStringList{path, more}));
        save(more, "Host new\nHost other\n");
        QCOMPARE(replace(docs, before, at(3)).status, Status::Conflict);
        QCOMPARE(replace(Documents::read(path), before, at(3)).status, Status::Written);
        QCOMPARE(load(path), "Include more\nHost dev\n");
        QVERIFY(load(more).startsWith("Host dev\n"));
    }

    void includeCreationAndOwnership()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC)};
        const InsertInclude include{u"muxora/config"_s};
        QCOMPARE(write(Documents::read(path), {include}, opts).status, Status::Written);
        QVERIFY(isPrivateFile(path)); // Else ssh refuses all of the configuration.
        QCOMPARE(load(path), "# Added by Muxora for synced sessions (ssh.config.syncAppSessions).\nInclude muxora/config\n");
        save(path, "Include ./muxora/config\n");
        const auto docs = Documents::read(path);
        QVERIFY(plan(docs, {include}).changes.isEmpty());
        QVERIFY(plan(docs, {RemoveMuxoraInclude{}}).changes.isEmpty());
    }

    void splitCannotDeleteSingleHost()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev\n User x\n");
        const auto result = plan(Documents::read(path), {SplitAlias{dev}});
        QVERIFY(result.issue != Issue::None);
        QVERIFY(result.changes.isEmpty());
    }

#ifdef Q_OS_WIN
    // An editor may save between the last look at the file and its replacement.
    void keepsWhatWasSavedMeanwhile()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "theirs");
        QCOMPARE(windows::replaceFile(path, "ours", "old"), windows::Replaced::Changed);
        QCOMPARE(load(path), "theirs");
        QCOMPARE(windows::replaceFile(path, "ours", "theirs"), windows::Replaced::Yes);
        QCOMPARE(load(path), "ours");
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{u"config"_s}); // Nothing is left over.
    }

    void changesAllFilesOrNone()
    {
        QTemporaryDir dir;
        const auto first = dir.filePath(u"config"_s), second = dir.filePath(u"more"_s);
        save(first, "Host dev\n Port 1\nHost *\nInclude more\n");
        save(second, "Host dev\n User x\n");
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC)};
        const HANDLE held = CreateFileW(reinterpret_cast<LPCWSTR>(second.utf16()), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, 0, nullptr);
        QVERIFY(held != INVALID_HANDLE_VALUE);
        const auto result = write(Documents::read(first), {RenameHost{dev, u"new"_s, Scope::All}}, opts);
        CloseHandle(held);
        QCOMPARE(result.status, Status::ReplaceFailed);
        QCOMPARE(result.written, QStringList{first});
        QCOMPARE(load(first), "Host dev\n Port 1\nHost *\nInclude more\n");
        QCOMPARE(load(second), "Host dev\n User x\n");
        QVERIFY(beforeLastWrite(Documents::read(first), opts.backupDirectory).isEmpty()); // There is nothing to undo.
    }

    void linkRemainsALink()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s), target = dir.filePath(u"dotfile"_s);
        save(target, "Host dev\n Port 1\n");
        if (!CreateSymbolicLinkW(path.toStdWString().c_str(), target.toStdWString().c_str(),
                                SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            if (GetLastError() == ERROR_PRIVILEGE_NOT_HELD)
                QSKIP("Creating symlinks requires developer mode or the symlink privilege");
            QFAIL("CreateSymbolicLinkW failed");
        }
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC)};
        QCOMPARE(write(Documents::read(path), {port}, opts).status, Status::Written);
        QVERIFY(QFileInfo(path).isSymLink());
        QCOMPARE(load(target), "Host dev\n Port 22\n");
    }

    void replacementKeepsExplicitAce()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev\n Port 1\n");
        auto name = path.toStdWString();
        BYTE sid[SECURITY_MAX_SID_SIZE];
        DWORD size = sizeof sid;
        QVERIFY(CreateWellKnownSid(WinLocalServiceSid, nullptr, sid, &size));
        EXPLICIT_ACCESSW entry{};
        entry.grfAccessPermissions = FILE_READ_ATTRIBUTES;
        entry.grfAccessMode = GRANT_ACCESS;
        BuildTrusteeWithSidW(&entry.Trustee, sid);
        PACL acl = nullptr, updated = nullptr;
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        auto read = [&] {
            return GetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                         nullptr, nullptr, &acl, nullptr, &descriptor);
        };
        QCOMPARE(read(), DWORD(ERROR_SUCCESS));
        QCOMPARE(SetEntriesInAclW(1, &entry, acl, &updated), DWORD(ERROR_SUCCESS));
        LocalFree(descriptor);
        QCOMPARE(SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                      nullptr, nullptr, updated, nullptr), DWORD(ERROR_SUCCESS));
        LocalFree(updated);
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC)};
        QCOMPARE(write(Documents::read(path), {port}, opts).status, Status::Written);
        QCOMPARE(read(), DWORD(ERROR_SUCCESS));
        bool found = false;
        for (DWORD i = 0; i < acl->AceCount; ++i) {
            void* raw = nullptr;
            QVERIFY(GetAce(acl, i, &raw));
            auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
            if (ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && !(ace->Header.AceFlags & INHERITED_ACE)
                && EqualSid(&ace->SidStart, sid) && (ace->Mask & FILE_READ_ATTRIBUTES))
                found = true;
        }
        LocalFree(descriptor);
        QVERIFY(found);
    }
#endif

    void rebaseAndUndo()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"config"_s);
        save(path, "Host dev\n Port 1\n");
        const auto docs = Documents::read(path);
        const WriteOptions opts{dir.filePath(u"backups"_s), 1, QDateTime::fromMSecsSinceEpoch(1234, QTimeZone::UTC)};
        // Somebody else has changed the same value.
        save(path, "Host dev\n Port 3\n");
        const auto conflict = write(docs, {port}, opts);
        QCOMPARE(conflict.status, Status::Conflict);
        QCOMPARE(conflict.current.previous.first(), "3");
        QCOMPARE(conflict.conflicts, (QList<Conflict>{{dev, "Port", {"1"}, {"3"}}}));
        QCOMPARE(load(path), "Host dev\n Port 3\n");
        // Removing an option externally reports an empty latest list.
        save(path, "Host dev\n");
        const auto removedConflict = write(docs, {port}, opts);
        QCOMPARE(removedConflict.status, Status::Conflict);
        QCOMPARE(removedConflict.conflicts, (QList<Conflict>{{dev, "Port", {"1"}, {}}}));
        const QByteArray latest = "\xef\xbb\xbfHost b\r\nHost dev\r\n Port 1\r\n User x";
        save(path, latest);
        QCOMPARE(write(docs, {port}, opts).status, Status::Written);
        QCOMPARE(load(path), "\xef\xbb\xbfHost b\r\nHost dev\r\n Port 22\r\n User x");
        const auto written = Documents::read(path);
        const auto before = beforeLastWrite(written, opts.backupDirectory);
        QCOMPARE(replace(written, before, opts).status, Status::Written);
        QCOMPARE(load(path), latest);
        QCOMPARE(backups(path, opts.backupDirectory).size(), 1);
    }

    // Prevents static host inspection from misreporting effective option values,
    // first-value-wins/ProxyJump shadowing, multi-value accumulation, or
    // file/block provenance across Include files and system ssh_config.
    void inspectsHostEffectiveOptionsAndSources()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkpath(u"conf.d"_s));
        const QString root = dir.filePath(u"config"_s);
        const QString inc = dir.filePath(u"conf.d/dev.conf"_s);
        const QString sys = dir.filePath(u"ssh_config"_s);
        save(inc,
             "# included\n"
             "Host dev\n"
             "  HostName 10.0.0.10\n"
             "  IdentityFile ~/.ssh/dev_ed25519\n");
        save(root,
             "ServerAliveInterval 60\n"
             "Include conf.d/*\n"
             "Match exec \"echo should-not-run\"\n"
             "  User ignored\n"
             "Host dev alias2\n"
             "  HostName 10.0.0.99\n"
             "  Port 2222\n"
             "  ProxyJump bastion\n"
             "  ProxyCommand should-be-ignored\n"
             "  IdentityFile2 ~/.ssh/second_key\n"
             "Host *\n"
             "  User deploy\n"
             "  ForwardX11 yes\n");
        save(sys,
             "Host *\n"
             "  Port 9999\n"
             "  Compression yes\n");

        const Documents userDocs = Documents::read(root);
        const Documents systemDocs = Documents::read(sys);
        const HostInspection info = inspectHost(userDocs, dev, &systemDocs);

        QCOMPARE(info.alias, dev);
        QCOMPARE(info.definitions.size(), 2);
        QCOMPARE(info.definitions[0].location.file, inc);
        QCOMPARE(info.definitions[0].location.line, 1);
        QCOMPARE(info.definitions[0].blockHeader, QByteArray("Host dev"));
        QCOMPARE(info.definitions[1].location.file, root);
        QCOMPARE(info.definitions[1].location.line, 4);
        QCOMPARE(info.definitions[1].blockHeader, QByteArray("Host dev alias2"));

        QCOMPARE(info.conditions.size(), 1);
        QVERIFY(info.conditions[0].raw.contains("Match exec"));

        const auto findAll = [&](const QByteArray& key) {
            QList<EffectiveOption> matches;
            for (const auto& opt : info.options) {
                if (opt.key == key)
                    matches << opt;
            }
            return matches;
        };

        // Top-of-file option has empty blockHeader.
        const auto alive = findAll("serveraliveinterval");
        QCOMPARE(alive.size(), 1);
        QCOMPARE(alive[0].value, QByteArray("60"));
        QCOMPARE(alive[0].location.file, root);
        QCOMPARE(alive[0].location.line, 0);
        QVERIFY(alive[0].blockHeader.isEmpty());

        // Included Host dev wins over later Host dev alias2.
        const auto hostName = findAll("hostname");
        QCOMPARE(hostName.size(), 1);
        QCOMPARE(hostName[0].value, QByteArray("10.0.0.10"));
        QCOMPARE(hostName[0].location.file, inc);
        QCOMPARE(hostName[0].blockHeader, QByteArray("Host dev"));
        QVERIFY(hostName[0].exact);

        // ProxyJump shadows later ProxyCommand.
        QCOMPARE(findAll("proxyjump").size(), 1);
        QCOMPARE(findAll("proxyjump")[0].value, QByteArray("bastion"));
        QCOMPARE(findAll("proxycommand").size(), 0);

        // IdentityFile accumulates across Include + IdentityFile2 rename.
        const auto ids = findAll("identityfile");
        QCOMPARE(ids.size(), 2);
        QCOMPARE(ids[0].value, QByteArray("~/.ssh/dev_ed25519"));
        QCOMPARE(ids[1].value, QByteArray("~/.ssh/second_key"));

        // Wildcard Host * provides User (not shadowed by skipped Match exec).
        const auto user = findAll("user");
        QCOMPARE(user.size(), 1);
        QCOMPARE(user[0].value, QByteArray("deploy"));
        QCOMPARE(user[0].blockHeader, QByteArray("Host *"));
        QVERIFY(!user[0].exact);

        // System config fills unset options (Compression) without overriding user Port.
        const auto portOpt = findAll("port");
        QCOMPARE(portOpt.size(), 1);
        QCOMPARE(portOpt[0].value, QByteArray("2222"));
        const auto comp = findAll("compression");
        QCOMPARE(comp.size(), 1);
        QCOMPARE(comp[0].value, QByteArray("yes"));
        QCOMPARE(comp[0].location.file, sys);

        // Quoted values keep raw value for display while exposing unquoted parsed words.
        save(root, "Host quoted\n  HostName \"%h.example.org\"\n  User \"quoted user\"\n");
        const HostInspection quotedInfo = inspectHost(Documents::read(root), u"quoted"_s);
        QCOMPARE(quotedInfo.options.size(), 2);
        QCOMPARE(quotedInfo.options[0].value, QByteArray("\"%h.example.org\""));
        QCOMPARE(quotedInfo.options[0].words, QStringList{u"%h.example.org"_s});
        QCOMPARE(quotedInfo.options[1].value, QByteArray("\"quoted user\""));
        QCOMPARE(quotedInfo.options[1].words, QStringList{u"quoted user"_s});
    }
};

QTEST_GUILESS_MAIN(SshConfigTest)
#include "ssh_config_test.moc"
