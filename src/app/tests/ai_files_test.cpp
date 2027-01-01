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

    void readsLinesTruncatesLongLinesAndDetectsBinary()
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

        put(u"here/long.txt"_s, QByteArray(25'000, 'x') + "\nafter\n");
        const auto truncated = program_->ask(u"file_read"_s, {{u"place"_s, u"local"_s}, {u"path"_s, directory_->filePath(u"here/long.txt"_s)}});
        QVERIFY(truncated.ok && truncated.facts()["more"_L1].toString().contains(u"terminal"_s));
        QCOMPARE(truncated.text().size(), mostAiText);
        QCOMPARE(truncated.facts()["truncated_line_bytes"_L1].toInteger(), 25'000);
        QCOMPARE(truncated.facts()["next_line"_L1].toInteger(), 2);

        const QByteArray png("\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR", 16);
        put(u"here/pic.png"_s, png);
        const auto binary = program_->ask(u"file_read"_s, {{u"place"_s, u"local"_s}, {u"path"_s, directory_->filePath(u"here/pic.png"_s)}});
        QVERIFY(binary.ok && binary.text().isEmpty() && binary.facts()["binary"_L1].toBool());
        QCOMPARE(binary.facts()["size"_L1].toInteger(), png.size());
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

        const int before = sftpRequests_.load();
        std::atomic<bool> froze = false;
        std::jthread trap([this, before, &froze](const std::stop_token& stop) {
            while (!stop.stop_requested() && sftpRequests_.load() <= before + 6)
                std::this_thread::yield();
            if (!stop.stop_requested()) {
                server_->stopAnswering();
                froze = true;
            }
        });
        const int call = program_->start(u"file_write"_s, {{u"place"_s, u"box"_s}, {u"path"_s, u"/a.txt"_s}, {u"text"_s, QString(512 * 1024, u'x')}, {u"overwrite"_s, true}});
        QTRY_VERIFY(froze.load());
        trap.join();
        server_.reset();
        QVERIFY(!program_->reply(call).ok);
        QCOMPARE(read(u"server/a.txt"_s), "from the server\nsecond line\n");
    }

private:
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
