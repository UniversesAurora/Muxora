// AI file and transfer tools over muxora-mcp, against a temporary folder and
// SshTestServer.
#include "ai_access.hpp"
#include "ai_file_tools.hpp"
#include "ai_program.hpp"
#include "ai_window_tools.hpp"
#include "files_page.hpp"
#include "files_setup.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "transfers_page.hpp"

#include "../../files/local_files.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <thread>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

void purgeTrashedTestFile(const QString& originalPath)
{
    const QString native = QDir::toNativeSeparators(QFileInfo(originalPath).absoluteFilePath());
    if (native.size() < 3 || native[1] != u':')
        return;
    const QByteArray needle(reinterpret_cast<const char*>(native.utf16()), native.size() * 2);
    QDirIterator it(native.first(3) + u"$Recycle.Bin"_s, {u"$I*"_s},
                    QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString metaPath = it.next();
        QFile meta(metaPath);
        if (!meta.open(QIODevice::ReadOnly) || !meta.readAll().contains(needle))
            continue;
        meta.close();
        const QFileInfo info(metaPath);
        const QString dataPath = info.dir().filePath(u"$R"_s + info.fileName().sliced(2));
        QFile::setPermissions(dataPath, QFile::permissions(dataPath) | QFileDevice::WriteOwner | QFileDevice::WriteUser);
        QFile::remove(dataPath);
        QDir(dataPath).removeRecursively();
        QFile::remove(metaPath);
    }
}

QJsonObject entryNamed(const QJsonArray& files, const QString& name)
{
    for (const QJsonValue& item : files) {
        if (item["name"_L1].toString() == name)
            return item.toObject();
    }
    return {};
}

} // namespace

class AiFilesTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        for (const QString& folder : {u"server/docs"_s, u"here/sub"_s, u"state"_s, u"user"_s})
            QVERIFY(QDir(directory_->path()).mkpath(folder));
        put(u"server/a.txt"_s, "from the server\nsecond line\n");
        put(u"server/docs/readme.md"_s, "# Docs\n");
        put(u"here/b.txt"_s, "from here\n");

        sftpRequests_ = 0;
        server_ = std::make_unique<SshTestServer>(
            directory_->filePath(u"host_key"_s),
            SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run,
                                   .files = directory_->filePath(u"server"_s), .posixRename = true, .requests = &sftpRequests_});
        put(u"config"_s,
            "IdentityAgent none\nStrictHostKeyChecking no\nUserKnownHostsFile none\n"
            "Host box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n");

        instance_ = std::make_unique<RunningInstance>(directory_->filePath(u"state"_s));
        QCOMPARE(instance_->start({}), RunningInstance::Start::First);
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        TerminalSetup::declareSettings(windows_->settings());
        SshSetup::declareSettings(windows_->settings());
        FilesSetup::declareSettings(windows_->settings());
        AiAccess::declareSettings(windows_->settings());

        terminals_ = new TerminalSetup(*windows_, *workspace_, {}, directory_->filePath(u"user"_s));
        ssh_ = new SshSetup(*windows_, *workspace_, *terminals_, QuickWorkspace::engine(),
                            directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
        files_ = new FilesSetup(*windows_, *workspace_, *ssh_, QuickWorkspace::engine(), directory_->filePath(u"state"_s));
        workspace_->setContentFactory([this](const TabOptions& tab, PaneId pane) {
            if (QQuickItem* terminal = terminals_->create(tab, pane)) return terminal;
            if (QQuickItem* page = files_->create(tab, pane)) return page;
            return ssh_->create(tab, pane);
        });

        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"full"_s));
        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addWindowTools(*access_, *windows_, *workspace_);
        addFileTools(*access_, *windows_, *workspace_, *files_);

        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        QTRY_VERIFY(workspace_->window(window_));
        program_ = std::make_unique<AiProgram>(directory_->filePath(u"state"_s));
    }

    void cleanup()
    {
        program_.reset();
        access_.reset();
        if (files_)
            files_->stop();
        workspace_.reset();
        windows_.reset();
        instance_.reset();
        server_.reset();
        directory_.reset();
    }

    void waitsForLoginListsFiltersAndContinues()
    {
        const QJsonObject first = program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}});
        QVERIFY(first.contains("asks_user"_L1) && !first.contains("files"_L1));
        QCOMPARE(program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}})["asks_user"_L1], first["asks_user"_L1]);

        answerPassword();

        put(u"server/%"_s + QString::fromLatin1("bad\xfe.txt"_ba.toHex()), "non-utf8");
        QJsonObject listed;
        QVERIFY(QTest::qWaitFor([&] {
            listed = program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}});
            return listed.contains("files"_L1);
        }));
        const QJsonArray items = listed["files"_L1].toArray();
        const QJsonObject aTxt = entryNamed(items, u"a.txt"_s);
        QCOMPARE(aTxt["kind"_L1].toString(), u"file"_s);
        QCOMPARE(aTxt["permissions"_L1].toString(), u"644"_s);
        QVERIFY(QDateTime::fromString(aTxt["modified"_L1].toString(), Qt::ISODate).isValid());
        QVERIFY(std::ranges::any_of(items, [](const QJsonValue& item) { return item["unreadable_name"_L1].toBool(); }));

        const TabId sshTab = windows_->addTab(window_, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}}});
        const QString sshShortId = windows_->model().panes(sshTab).first().toString(QUuid::WithoutBraces).first(8);
        const auto fromPane = program_->ask(u"file_read"_s, {{u"place"_s, sshShortId}, {u"path"_s, u"readme.md"_s}});
        QVERIFY2(fromPane.ok, qPrintable(fromPane.texts.join(u'\n')));
        QCOMPARE(fromPane.facts()["path"_L1].toString(), u"/docs/readme.md"_s);
        QCOMPARE(fromPane.text(), u"# Docs\n"_s);

        QVERIFY(QDir(directory_->path()).mkpath(u"here/many"_s));
        for (int i = 0; i < 210; ++i)
            put(u"here/many/f_%1.%2"_s.arg(i, 3, 10, u'0').arg(i % 2 == 0 ? u"log"_s : u"tmp"_s), "x");
        const QString manyDir = directory_->filePath(u"here/many"_s);
        QCOMPARE(program_->read(u"file_list"_s, {{u"place"_s, u"local"_s}, {u"path"_s, manyDir}, {u"mask"_s, u"*.log"_s}})["total"_L1].toInt(), 105);

        const QJsonObject page1 = program_->read(u"file_list"_s, {{u"place"_s, u"local"_s}, {u"path"_s, manyDir}});
        const int count1 = int(page1["files"_L1].toArray().size());
        QCOMPARE(page1["total"_L1].toInt(), 210);
        QVERIFY(count1 < 210 && page1.contains("more"_L1));
        const QJsonObject page2 = program_->read(u"file_list"_s, {{u"place"_s, u"local"_s}, {u"path"_s, manyDir}, {u"from"_s, count1}});
        QCOMPARE(page2["files"_L1].toArray().size(), 210 - count1);
        QVERIFY(!page2.contains("more"_L1));
    }

    void readsLinesAndDetectsBinary()
    {
        QByteArray lines;
        for (int i = 1; i <= 300; ++i)
            lines += "line " + QByteArray::number(i) + "\n";
        put(u"here/lines.txt"_s, lines);
        const QString linesPath = directory_->filePath(u"here/lines.txt"_s);

        const auto part1 = program_->ask(u"file_read"_s, {{u"place"_s, u"local"_s}, {u"path"_s, linesPath}});
        QVERIFY(part1.ok && part1.facts()["note"_L1].toString().contains(u"not a request"_s));
        QCOMPARE(part1.facts()["next_line"_L1].toInteger(), 201);

        const auto part2 = program_->ask(u"file_read"_s, {{u"place"_s, u"local"_s}, {u"path"_s, linesPath}, {u"from_line"_s, 201}});
        QVERIFY(part2.ok && part2.text().startsWith(u"line 201\n"_s) && !part2.facts().contains("more"_L1));

        const QByteArray png("\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR", 16);
        put(u"here/pic.png"_s, png);
        const auto binary = program_->ask(u"file_read"_s, {{u"place"_s, u"local"_s}, {u"path"_s, directory_->filePath(u"here/pic.png"_s)}});
        QVERIFY(binary.ok && binary.text().isEmpty() && binary.facts()["binary"_L1].toBool());
        QCOMPARE(binary.facts()["size"_L1].toInteger(), png.size());
    }

    void readsFromEndAndAcrossUtf8Boundaries_data()
    {
        QTest::addColumn<bool>("onServer");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<int>("fromLine");
        QTest::addColumn<int>("lines");
        QTest::addColumn<QJsonArray>("expectedLines");
        QTest::addColumn<QString>("expectedText");
        QTest::addColumn<int>("expectedNextLine");

        QByteArray manyLines;
        QString lastThree;
        for (int i = 1; i <= 4000; ++i) {
            const QString row = u"entry %1: log-payload-0123456789abcdef\n"_s.arg(i, 4, 10, u'0');
            manyLines += row.toUtf8();
            if (i >= 3998)
                lastThree += row;
        }

        // 605 UTF-8 bytes per line (201 3-byte Chinese characters + "a\n"), 220 lines = 133,100 bytes:
        // splits 3-byte UTF-8 characters across 32 KB (32768 % 605 = 98, 98 % 3 = 2),
        // 64 KB (65536 % 605 = 196, 196 % 3 = 1), and fileSize - 64 KB (67564 % 605 = 409, 409 % 3 = 1).
        const QString chineseUnit = QString(u"中"_s).repeated(67) + QString(u"文"_s).repeated(67) + QString(u"字"_s).repeated(67) + u"a\n"_s;
        const QByteArray chineseUnitUtf8 = chineseUnit.toUtf8();
        QByteArray chineseFile;
        chineseFile.reserve(220 * int(chineseUnitUtf8.size()));
        for (int i = 0; i < 220; ++i)
            chineseFile += chineseUnitUtf8;

        for (const bool server : {false, true}) {
            const char* where = server ? "server" : "local";
            QTest::addRow("%s: last lines", where)
                << server << manyLines << -3 << 0 << QJsonArray{-3, -1} << lastThree << 0;
            QTest::addRow("%s: without trailing newline", where)
                << server << "alpha\nbeta\ngamma"_ba << -2 << 0 << QJsonArray{-2, -1} << u"beta\ngamma"_s << 0;
            QTest::addRow("%s: fewer lines than requested", where)
                << server << "only one\nonly two\n"_ba << -10 << 0 << QJsonArray{-2, -1} << u"only one\nonly two\n"_s << 0;
            QTest::addRow("%s: chinese across backward and sftp block boundaries", where)
                << server << chineseFile << -110 << 60 << QJsonArray{-110, -51} << chineseUnit.repeated(60) << -50;
            QTest::addRow("%s: chinese across forward block boundaries", where)
                << server << chineseFile << 54 << 56 << QJsonArray{54, 109} << chineseUnit.repeated(56) << 110;
        }
    }

    void readsFromEndAndAcrossUtf8Boundaries()
    {
        QFETCH(bool, onServer);
        QFETCH(QByteArray, content);
        QFETCH(int, fromLine);
        QFETCH(int, lines);
        QFETCH(QJsonArray, expectedLines);
        QFETCH(QString, expectedText);
        QFETCH(int, expectedNextLine);

        const QString place = onServer ? u"box"_s : u"local"_s;
        const QString path = stageFile(onServer, u"tail.txt"_s, content);
        QJsonObject args{{u"place"_s, place}, {u"path"_s, path}, {u"from_line"_s, fromLine}};
        if (lines > 0)
            args.insert("lines"_L1, lines);

        const auto reply = program_->ask(u"file_read"_s, args);
        QVERIFY2(reply.ok, qPrintable(reply.texts.join(u'\n')));
        const QJsonObject facts = reply.facts();
        QCOMPARE(facts["from_end"_L1].toBool(), fromLine < 0);
        QCOMPARE(facts["lines"_L1].toArray(), expectedLines);
        QCOMPARE(facts["next_line"_L1].toInt(0), expectedNextLine);
        QCOMPARE(reply.text(), expectedText);
    }

    void readsServerTailWithoutScanningFromStart()
    {
        logIntoServer();
        QByteArray big;
        big.reserve(1024 * 1024 + 64);
        for (int i = 1; i <= 25000; ++i)
            big += "row " + QByteArray::number(i) + ": 0123456789abcdef0123456789abcdef\n";
        put(u"server/huge.log"_s, big);

        const int before = sftpRequests_.load();
        const auto reply = program_->ask(u"file_read"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/huge.log"_s}, {u"from_line"_s, -2}});
        const int used = sftpRequests_.load() - before;
        QVERIFY2(reply.ok, qPrintable(reply.texts.join(u'\n')));
        QCOMPARE(reply.facts()["lines"_L1].toArray(), (QJsonArray{-2, -1}));
        QVERIFY(reply.text().startsWith(u"row 24999:"_s) && reply.text().contains(u"row 25000:"_s));
        // All of it would take more than 30 requests for its blocks alone.
        QVERIFY2(used < 20, qPrintable(QString::number(used)));
    }

    void findsLinesWithContext_data()
    {
        QTest::addColumn<bool>("onServer");
        QTest::newRow("local") << false;
        QTest::newRow("server") << true;
    }

    void findsLinesWithContext()
    {
        QFETCH(bool, onServer);
        const QString place = onServer ? u"box"_s : u"local"_s;
        const QString path = stageFile(onServer, u"events.log"_s,
                                       "boot\nError 10: disk\nretry 1\nok\nprep\nerror 20: net\ndone\n");

        const QJsonObject all = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                {u"find"_s, u"error\\s+\\d+"_s}, {u"before"_s, 1}, {u"after"_s, 2}});
        const QJsonArray matches = all["matches"_L1].toArray();
        QCOMPARE(matches.size(), 2);
        QCOMPARE(matches[0]["line"_L1].toInt(), 2);
        QCOMPARE(matches[0]["text"_L1].toString(), u"Error 10: disk"_s);
        QCOMPARE(matches[0]["before"_L1].toArray(), (QJsonArray{QJsonObject{{u"line"_s, 1}, {u"text"_s, u"boot"_s}}}));
        QCOMPARE(matches[0]["after"_L1].toArray(), (QJsonArray{QJsonObject{{u"line"_s, 3}, {u"text"_s, u"retry 1"_s}},
                                                               QJsonObject{{u"line"_s, 4}, {u"text"_s, u"ok"_s}}}));
        QCOMPARE(matches[1]["line"_L1].toInt(), 6);
        QCOMPARE(matches[1]["text"_L1].toString(), u"error 20: net"_s);

        const QJsonObject exact = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                  {u"find"_s, u"Error\\s+\\d+"_s}, {u"case_sensitive"_s, true}});
        QCOMPARE(exact["matches"_L1].toArray().size(), 1);
        QCOMPARE(exact["matches"_L1][0]["line"_L1].toInt(), 2);

        const QJsonObject tailFind = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                     {u"from_line"_s, -3}, {u"find"_s, u"error\\s+\\d+"_s},
                                                                     {u"before"_s, 1}, {u"after"_s, 1}});
        QVERIFY(tailFind["from_end"_L1].toBool());
        const QJsonArray tailMatches = tailFind["matches"_L1].toArray();
        QCOMPARE(tailMatches.size(), 1);
        QCOMPARE(tailMatches[0]["line"_L1].toInt(), -2);
        QCOMPARE(tailMatches[0]["text"_L1].toString(), u"error 20: net"_s);
        QCOMPARE(tailMatches[0]["before"_L1][0]["line"_L1].toInt(), -3);
        QCOMPARE(tailMatches[0]["before"_L1][0]["text"_L1].toString(), u"prep"_s);
        QCOMPARE(tailMatches[0]["after"_L1][0]["line"_L1].toInt(), -1);
        QCOMPARE(tailMatches[0]["after"_L1][0]["text"_L1].toString(), u"done"_s);
    }

    void continuesFindAfterLimit_data()
    {
        QTest::addColumn<bool>("onServer");
        QTest::newRow("local") << false;
        QTest::newRow("server") << true;
    }

    void continuesFindAfterLimit()
    {
        QFETCH(bool, onServer);
        const QString place = onServer ? u"box"_s : u"local"_s;
        const QString path = stageFile(onServer, u"hits.log"_s,
                                       "skip\nhit-1\nhit-2\nhit-3\nskip\nhit-4\nhit-5\n");

        const QJsonObject page1 = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                  {u"find"_s, u"^hit-\\d+$"_s}, {u"after"_s, 1}, {u"most"_s, 2}});
        const QJsonArray m1 = page1["matches"_L1].toArray();
        QCOMPARE(m1.size(), 2);
        QCOMPARE(m1[0]["text"_L1].toString(), u"hit-1"_s);
        QCOMPARE(m1[1]["text"_L1].toString(), u"hit-2"_s);
        QCOMPARE(m1[1]["after"_L1][0]["text"_L1].toString(), u"hit-3"_s);
        QCOMPARE(page1["next_line"_L1].toInt(), 4);
        QVERIFY(page1.contains("more"_L1));

        const QJsonObject page2 = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                  {u"find"_s, u"^hit-\\d+$"_s}, {u"from_line"_s, page1["next_line"_L1]},
                                                                  {u"after"_s, 1}, {u"most"_s, 2}});
        const QJsonArray m2 = page2["matches"_L1].toArray();
        QCOMPARE(m2.size(), 2);
        QCOMPARE(m2[0]["text"_L1].toString(), u"hit-3"_s);
        QCOMPARE(m2[1]["text"_L1].toString(), u"hit-4"_s);
        QCOMPARE(page2["next_line"_L1].toInt(), 7);

        const QJsonObject page3 = program_->read(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                                  {u"find"_s, u"^hit-\\d+$"_s}, {u"from_line"_s, page2["next_line"_L1]},
                                                                  {u"after"_s, 1}, {u"most"_s, 2}});
        const QJsonArray m3 = page3["matches"_L1].toArray();
        QCOMPARE(m3.size(), 1);
        QCOMPARE(m3[0]["text"_L1].toString(), u"hit-5"_s);
        QVERIFY(!page3.contains("next_line"_L1) && !page3.contains("more"_L1));
    }

    void continuesLongLineByColumn_data()
    {
        QTest::addColumn<bool>("onServer");
        QTest::newRow("local") << false;
        QTest::newRow("server") << true;
    }

    void continuesLongLineByColumn()
    {
        QFETCH(bool, onServer);
        const QString place = onServer ? u"box"_s : u"local"_s;

        // 4,500 chunks of 10 characters = 45,000 characters (81,000 UTF-8 bytes, splitting Chinese characters at 32 KB and 64 KB).
        QString longLine;
        longLine.reserve(45'000);
        for (int i = 0; i < 4500; ++i)
            longLine += u"%1中文汉字"_s.arg(i, 6, 10, u'0');
        QCOMPARE(longLine.size(), 45'000);
        const QString path = stageFile(onServer, u"bundle.min.js"_s, longLine.toUtf8() + "\ntrailer\n");

        const auto part1 = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path}});
        QVERIFY2(part1.ok, qPrintable(part1.texts.join(u'\n')));
        QCOMPARE(part1.text().size(), mostAiText);
        QCOMPARE(part1.facts()["line_length"_L1].toInteger(), 45'000);
        QCOMPARE(part1.facts()["column"_L1].toInteger(), 0);
        QCOMPARE(part1.facts()["next_column"_L1].toInteger(), mostAiText);
        QCOMPARE(part1.facts()["next_line"_L1].toInteger(), 2);

        const auto part2 = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                          {u"from_line"_s, 1}, {u"column"_s, part1.facts()["next_column"_L1]}});
        QVERIFY2(part2.ok, qPrintable(part2.texts.join(u'\n')));
        QCOMPARE(part2.text().size(), mostAiText);
        QCOMPARE(part2.facts()["column"_L1].toInteger(), mostAiText);
        QCOMPARE(part2.facts()["line_length"_L1].toInteger(), 45'000);
        QCOMPARE(part2.facts()["next_column"_L1].toInteger(), mostAiText * 2);

        const auto part3 = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, path},
                                                          {u"from_line"_s, 1}, {u"column"_s, part2.facts()["next_column"_L1]},
                                                          {u"lines"_s, 1}});
        QVERIFY2(part3.ok, qPrintable(part3.texts.join(u'\n')));
        QVERIFY(!part3.facts().contains("next_column"_L1));
        QCOMPARE(part3.facts()["next_line"_L1].toInteger(), 2);
        QCOMPARE(part1.text() + part2.text() + part3.text(), longLine + u'\n');

        // One whose break no longer fits is whole all the same.
        const QString full = longLine.first(mostAiText - 1);
        const auto exact = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, stageFile(onServer, u"full.txt"_s, full.toUtf8() + "\r\nlast")}});
        QCOMPARE(exact.text(), full);
        QVERIFY(!exact.facts().contains("next_column"_L1));
        QCOMPARE(exact.facts()["next_line"_L1].toInteger(), 2);

        // A long line after a short header line is shown in part rather than dropped.
        const QString secondLine = longLine.first(25'000);
        const QString prefixed = stageFile(onServer, u"header_bundle.js"_s, "/* header */\n"_ba + secondLine.toUtf8());
        const auto head = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, prefixed}});
        QVERIFY2(head.ok, qPrintable(head.texts.join(u'\n')));
        QCOMPARE(head.facts()["lines"_L1].toArray(), (QJsonArray{1, 2}));
        QCOMPARE(head.facts()["line_length"_L1].toInteger(), 25'000);
        const qint64 nextCol = head.facts()["next_column"_L1].toInteger();
        QVERIFY(nextCol > 0);
        const auto rest = program_->ask(u"file_read"_s, {{u"place"_s, place}, {u"path"_s, prefixed},
                                                         {u"from_line"_s, 2}, {u"column"_s, nextCol}});
        QVERIFY2(rest.ok, qPrintable(rest.texts.join(u'\n')));
        QCOMPARE(head.text() + rest.text(), u"/* header */\n"_s + secondLine);
    }

    void writesEditsChangesPermissionsAndDeletes()
    {
        logIntoServer();
        const TabId tab = openFilesTab(u"box"_s);
        QTRY_VERIFY(hasRow(tab, u"a.txt"_s));

        QVERIFY(program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/run.sh"_s}, {u"text"_s, u"echo 1\necho 2\necho 1\n"_s}}).second);
        QTRY_VERIFY(hasRow(tab, u"run.sh"_s));

        QVERIFY(!program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/run.sh"_s}, {u"text"_s, u"nope"_s}}).second);
        QVERIFY(!program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/run.sh"_s}, {u"old_text"_s, u"echo 1"_s}, {u"text"_s, u"x"_s}}).second);
        QCOMPARE(read(u"server/run.sh"_s), "echo 1\necho 2\necho 1\n");

        QVERIFY(program_->call(u"file_change"_s, {{u"place"_s, u"box"_s}, {u"what"_s, u"chmod"_s}, {u"path"_s, u"/run.sh"_s}, {u"permissions"_s, u"750"_s}}).second);
        QVERIFY(program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/run.sh"_s}, {u"old_text"_s, u"echo 2"_s}, {u"text"_s, u"echo two"_s}}).second);
        QCOMPARE(read(u"server/run.sh"_s), "echo 1\necho two\necho 1\n");
        put(u"server/marked.txt"_s, "\xef\xbb\xbf" "one\r\ntwo\r\nthree\r\n");
        QVERIFY(program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/marked.txt"_s}, {u"old_text"_s, u"one\ntwo"_s}, {u"text"_s, u"1\n2"_s}}).second);
        QCOMPARE(read(u"server/marked.txt"_s), "\xef\xbb\xbf" "1\r\n2\r\nthree\r\n");
        QVERIFY(program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/run.sh"_s}, {u"text"_s, u"#!/bin/sh\n"_s}, {u"overwrite"_s, true}}).second);
        QCOMPARE(read(u"server/run.sh"_s), "#!/bin/sh\n");
        const QJsonArray afterWrite = program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}})["files"_L1].toArray();
        QCOMPARE(entryNamed(afterWrite, u"run.sh"_s)["permissions"_L1].toString(), u"750"_s);

        QVERIFY(program_->call(u"file_change"_s, {{u"place"_s, u"box"_s}, {u"what"_s, u"mkdir"_s}, {u"path"_s, u"/dir/sub"_s}}).second);
        QVERIFY(program_->call(u"file_change"_s, {{u"place"_s, u"box"_s}, {u"what"_s, u"move"_s}, {u"path"_s, u"/run.sh"_s}, {u"to"_s, u"/dir/sub/moved.sh"_s}}).second);
        QCOMPARE(read(u"server/dir/sub/moved.sh"_s), "#!/bin/sh\n");
        QCOMPARE(program_->read(u"file_change"_s, {{u"place"_s, u"box"_s}, {u"what"_s, u"delete"_s}, {u"path"_s, u"/dir"_s}})["recoverable"_L1].toBool(), false);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/dir"_s)));

        const QString trashRel = u"here/muxora-trash-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces) + u".txt"_s;
        const QString trashPath = directory_->filePath(trashRel);
        const auto cleanTrash = qScopeGuard([&] { purgeTrashedTestFile(trashPath); });
        put(trashRel, "bye");
        QCOMPARE(program_->read(u"file_change"_s, {{u"place"_s, u"local"_s}, {u"what"_s, u"delete"_s}, {u"path"_s, trashPath}})["recoverable"_L1].toBool(), true);
        QVERIFY(!QFileInfo::exists(trashPath));
    }

    void transfersBothWaysAndAsksOnConflict()
    {
        logIntoServer();
        const TabId transfersTab = windows_->addTab(window_, {u"Transfers"_s, TransfersPage::contentType, {}});
        const PaneId transfersPane = windows_->model().panes(transfersTab).first();
        QTRY_VERIFY(workspace_->content(transfersPane));
        auto* transfersPage = qobject_cast<TransfersPage*>(workspace_->content(transfersPane)->property("transfers").value<QObject*>());
        QVERIFY(transfersPage);

        const QString localB = directory_->filePath(u"here/b.txt"_s);
        const QJsonObject up = program_->read(u"transfer_start"_s, {{u"from_place"_s, u"local"_s}, {u"from"_s, QJsonArray{localB}}, {u"to_place"_s, u"box"_s}, {u"to"_s, u"/docs"_s}});
        QCOMPARE(program_->read(u"transfer_list"_s, {{u"id"_s, up["id"_L1].toInteger()}, {u"wait"_s, true}})["state"_L1].toString(), u"done"_s);
        QCOMPARE(read(u"server/docs/b.txt"_s), "from here\n");

        const QJsonObject down = program_->read(u"transfer_start"_s, {{u"from_place"_s, u"box"_s}, {u"from"_s, QJsonArray{u"/a.txt"_s}}, {u"to_place"_s, u"local"_s}, {u"to"_s, directory_->filePath(u"here"_s)}});
        QCOMPARE(program_->read(u"transfer_list"_s, {{u"id"_s, down["id"_L1].toInteger()}, {u"wait"_s, true}})["state"_L1].toString(), u"done"_s);
        QCOMPARE(read(u"here/a.txt"_s), "from the server\nsecond line\n");
        QTRY_COMPARE(transfersPage->rowCount(), 2);

        put(u"here/b.txt"_s, "updated\n");
        const QJsonObject skip = program_->read(u"transfer_start"_s, {{u"from_place"_s, u"local"_s}, {u"from"_s, QJsonArray{localB}}, {u"to_place"_s, u"box"_s}, {u"to"_s, u"/docs"_s}, {u"when_exists"_s, u"skip"_s}});
        QCOMPARE(program_->read(u"transfer_list"_s, {{u"id"_s, skip["id"_L1].toInteger()}, {u"wait"_s, true}})["skipped"_L1].toInt(), 1);
        QCOMPARE(read(u"server/docs/b.txt"_s), "from here\n");

        const QJsonObject conflict = program_->read(u"transfer_start"_s, {{u"from_place"_s, u"local"_s}, {u"from"_s, QJsonArray{localB}}, {u"to_place"_s, u"box"_s}, {u"to"_s, u"/docs"_s}});
        const qint64 askId = conflict["id"_L1].toInteger();
        const QJsonObject asking = program_->read(u"transfer_list"_s, {{u"id"_s, askId}, {u"wait"_s, true}});
        QCOMPARE(asking["state"_L1].toString(), u"asking"_s);
        QVERIFY(asking.contains("asks_user"_L1));

        QQuickWindow* existsDialog = nullptr;
        QTRY_VERIFY((existsDialog = dialogNamed(u"FileExistsDialog"_s)));
        clickItem(itemNamed(existsDialog->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialogNamed(u"FileExistsDialog"_s));

        QCOMPARE(program_->read(u"transfer_list"_s, {{u"id"_s, askId}, {u"wait"_s, true}})["state"_L1].toString(), u"done"_s);
        QCOMPARE(read(u"server/docs/b.txt"_s), "updated\n");
    }

    void handlesErrorsAndDisconnectWithoutCorruptingTarget()
    {
        logIntoServer();

        const auto missing = program_->call(u"file_read"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/missing.txt"_s}});
        QVERIFY(!missing.second && missing.first.contains("exist"_L1));

        put(u"server/readonly.txt"_s, "keep");
        const QString roPath = directory_->filePath(u"server/readonly.txt"_s);
        QVERIFY(QFile::setPermissions(roPath, QFileDevice::ReadOwner | QFileDevice::ReadUser));
        const auto restore = qScopeGuard([&] {
            QFile::setPermissions(roPath, QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::WriteOwner | QFileDevice::WriteUser);
        });
        const auto denied = program_->call(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/readonly.txt"_s}, {u"text"_s, u"no"_s}, {u"overwrite"_s, true}});
        QVERIFY(!denied.second && denied.first.contains("permit"_L1));
        QCOMPARE(read(u"server/readonly.txt"_s), "keep");

        QVERIFY(!writesUntilTheServerIsGone());
        QCOMPARE(read(u"server/a.txt"_s), "from the server\nsecond line\n");
    }

    // A new file in its place would not belong to them, so it is written itself.
    void keepsTheFileOfSomebodyElseWhenWritingFails()
    {
        logIntoServer();
        FileError error;
        QVERIFY(ssh_->existingFiles(u"box"_s)->setOwner(FilePath{"/a.txt"}, u"7"_s, u"7"_s, &error));
        QVERIFY(!writesUntilTheServerIsGone());
        QVERIFY(QFileInfo::exists(directory_->filePath(u"server/a.txt"_s)));
    }

    void changesNothingWithoutAPath()
    {
        logIntoServer();
        for (const QString& path : {u""_s, u"  "_s})
            QVERIFY(!program_->call(u"file_change"_s, {{u"place"_s, u"box"_s}, {u"what"_s, u"delete"_s}, {u"path"_s, path}}).second);
        QCOMPARE(read(u"server/docs/readme.md"_s), "# Docs\n");
    }

    void endsALoginWhenTheUserTurnsItOff()
    {
        QVERIFY(program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}}).contains("asks_user"_L1));
        QVERIFY(dialogNamed(u"SshQuestionDialog"_s));
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"off"_s));
        QTRY_VERIFY(!dialogNamed(u"SshQuestionDialog"_s));
    }

    void leavesTheConnectionOfTheFilesPage()
    {
        logIntoServer();
        const TabId tab = openFilesTab(u"box"_s);
        QTRY_VERIFY(hasRow(tab, u"a.txt"_s));
        const auto shared = ssh_->existingFiles(u"box"_s);
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"off"_s));
        QTRY_VERIFY(!program_->call(u"state_read"_s).second);
        QCOMPARE(ssh_->existingFiles(u"box"_s), shared);
    }

    void waitsOnWhileTheUserIsAskedSomethingElse()
    {
        logIntoServer();
        const int call = program_->start(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/new.txt"_s}, {u"text"_s, u"new"_s}});
        QVERIFY(windows_->openDialog(window_, {.name = u"Other"_s, .title = u"Something else"_s}) != 0);
        QVERIFY(!program_->reply(call).facts().contains("asks_user"_L1));
        QCOMPARE(read(u"server/new.txt"_s), "new");
    }

private:
    bool writesUntilTheServerIsGone()
    {
        server_->stopAnsweringWritesFrom(128 * 1024);
        const int call = program_->start(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/a.txt"_s}, {u"text"_s, QString(512 * 1024, u'x')}, {u"overwrite"_s, true}});
        [&] { QTRY_VERIFY(server_->silent()); }();
        server_.reset();
        return program_->reply(call).ok;
    }

    void logIntoServer()
    {
        if (program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}}).contains("asks_user"_L1)) {
            answerPassword();
            QVERIFY(QTest::qWaitFor([&] {
                return program_->read(u"file_list"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/"_s}}).contains("files"_L1);
            }));
        }
    }

    void answerPassword()
    {
        QQuickWindow* question = nullptr;
        [&] { QTRY_VERIFY((question = dialogNamed(u"SshQuestionDialog"_s))); }();
        QQuickItem* field = itemNamed(question->contentItem(), u"0"_s);
        QVERIFY(field);
        field->forceActiveFocus();
        type(question, u"secret"_s);
        clickItem(itemNamed(question->contentItem(), u"DialogAccept"_s));
        [&] { QTRY_VERIFY(!dialogNamed(u"SshQuestionDialog"_s)); }();
    }

    TabId openFilesTab(const QString& place)
    {
        const TabId tab = windows_->addTab(window_, {u"Files"_s, FilesPage::contentType, FilesPage::stateFor(place, {})});
        const PaneId pane = windows_->model().panes(tab).first();
        [&] { QTRY_VERIFY(workspace_->content(pane)); }();
        return tab;
    }

    bool hasRow(TabId tab, const QString& name) const
    {
        QQuickItem* item = workspace_->content(windows_->model().panes(tab).first());
        const auto* page = item ? qobject_cast<const FilesPage*>(item->property("files").value<QObject*>()) : nullptr;
        if (!page)
            return false;
        const FileBrowser& browser = *page->left();
        for (int i = 0; i < browser.rowCount(); ++i) {
            if (browser.data(browser.index(i), FileBrowser::NameRole).toString() == name)
                return true;
        }
        return false;
    }

    QString stageFile(bool onServer, const QString& name, const QByteArray& content)
    {
        if (onServer) {
            logIntoServer();
            put(u"server/"_s + name, content);
            return u"/"_s + name;
        }
        const QString relative = u"here/"_s + name;
        put(relative, content);
        return directory_->filePath(relative);
    }

    void put(const QString& name, const QByteArray& content)
    {
        QSaveFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
        QVERIFY(file.commit());
    }

    QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::atomic<int> sftpRequests_ = 0;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    TerminalSetup* terminals_ = nullptr;
    SshSetup* ssh_ = nullptr;
    FilesSetup* files_ = nullptr;
    std::unique_ptr<AiAccess> access_;
    std::unique_ptr<AiProgram> program_;
    WindowId window_;
};

QTEST_MAIN(AiFilesTest)
#include "ai_files_test.moc"
