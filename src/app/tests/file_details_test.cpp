// End-to-end and unit tests for file modification, properties, search,
// transfer options, per-mask editors, read-only viewing and completion alerts.
// Nothing here may touch the clipboard: it is shared with the user.
#include "compare_page.hpp"
#include "file_actions.hpp"
#include "file_properties.hpp"
#include "file_search_page.hpp"
#include "files_setup.hpp"
#include "page_items.hpp"
#include "transfers_page.hpp"

#include "../../files/local_files.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"

#include <window_system/window_manager.hpp>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <memory>
#include <semaphore>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FileDetailsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        for (const QString& folder : {u"server/docs"_s, u"here"_s, u"state"_s})
            QVERIFY(QDir(directory_->path()).mkpath(folder));
        put(u"server/a.txt"_s, "from the server");
        put(u"here/b.txt"_s, "from here");
        server_ = std::make_unique<SshTestServer>(directory_->filePath(u"host_key"_s),
                                                  SshTestServer::Accepts{.password = "secret", .commands = SshTestServer::Commands::Run, .files = directory_->filePath(u"server"_s), .posixRename = true});
        put(u"config"_s, "IdentityAgent none\nStrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port "
                             + QByteArray::number(server_->port()) + "\n");
        notifications_.clear();
        start();
    }

    void cleanup()
    {
        end();
        server_.reset();
        directory_.reset();
    }

    // Finder-style duplicate naming handles extensions, leading dots, folders,
    // incrementing numbers on collisions, and raw non-UTF-8 filename bytes.
    void duplicateNameMatchesFinderRulesAndPreservesBytes()
    {
        QSet<QByteArray> taken;
        const auto isTaken = [&](const QByteArray& name) { return taken.contains(name); };

        QCOMPARE(duplicateName("report.txt", false, isTaken), QByteArray("report copy.txt"));
        taken.insert("report copy.txt");
        QCOMPARE(duplicateName("report.txt", false, isTaken), QByteArray("report copy 2.txt"));
        taken.insert("report copy 2.txt");
        QCOMPARE(duplicateName("report.txt", false, isTaken), QByteArray("report copy 3.txt"));

        QCOMPARE(duplicateName("Makefile", false, {}), QByteArray("Makefile copy"));
        QCOMPARE(duplicateName(".bashrc", false, {}), QByteArray(".bashrc copy"));
        QCOMPARE(duplicateName("archive.tar.gz", false, {}), QByteArray("archive.tar copy.gz"));
        QCOMPARE(duplicateName("folder.d", true, {}), QByteArray("folder.d copy"));

        const QByteArray raw = QByteArrayLiteral("data_\xFF\xFE.bin");
        QCOMPARE(duplicateName(raw, false, {}), QByteArrayLiteral("data_\xFF\xFE copy.bin"));
    }

    // files.editors validates JSON shape and masks, picks the first matching rule,
    // and falls back to files.editor when nothing matches.
    void editorsRulesMatchInOrderAndValidateJson()
    {
        QVERIFY(!editorsProblem(QJsonArray{u"bad"_s}).isEmpty());
        QVERIFY(!editorsProblem(QJsonArray{QJsonObject{{u"mask"_s, u"*.md"_s}}}).isEmpty());
        QVERIFY(!editorsProblem(QJsonArray{QJsonObject{{u"mask"_s, u"a[bc"_s}, {u"command"_s, u"code"_s}}}).isEmpty());

        const QJsonArray rules{
            QJsonObject{{u"mask"_s, u"*.md; *.txt"_s}, {u"command"_s, u"first-editor --wait"_s}},
            QJsonObject{{u"mask"_s, u"*.txt"_s}, {u"command"_s, u"second-editor"_s}},
        };
        QCOMPARE(editorsProblem(rules), QString());
        QCOMPARE(editorCommandFor(u"notes.txt"_s, rules, u"fallback"_s), u"first-editor --wait"_s);
        QCOMPARE(editorCommandFor(u"README.MD"_s, rules, u"fallback"_s), u"first-editor --wait"_s);
        QCOMPARE(editorCommandFor(u"main.cpp"_s, rules, u"fallback"_s), u"fallback"_s);
    }

    // Prevents Open-in-editor from passing broken line-number flags to Notepad
    // or misformatting arguments for common editors and {file}/{line} templates.
    void editorLaunchForFormatsLineNumbersAndPlaceholders()
    {
        const QString file = u"C:/work/config"_s;
        const QString native = QDir::toNativeSeparators(file);

        QCOMPARE(editorLaunchFor(u"code"_s, {}, file, 12),
                 (EditorLaunch{u"code"_s, {u"--goto"_s, native + u":12"_s}}));
        QCOMPARE(editorLaunchFor(u"\"C:/Program Files/Notepad++/notepad++.exe\""_s, {}, file, 7),
                 (EditorLaunch{u"C:/Program Files/Notepad++/notepad++.exe"_s, {u"-n7"_s, native}}));
        QCOMPARE(editorLaunchFor(u"subl"_s, {}, file, 3),
                 (EditorLaunch{u"subl"_s, {native + u":3"_s}}));
        QCOMPARE(editorLaunchFor(u"nvim.exe"_s, {}, file, 9),
                 (EditorLaunch{u"nvim.exe"_s, {u"+9"_s, native}}));
        QCOMPARE(editorLaunchFor(u"kate"_s, {}, file, 5),
                 (EditorLaunch{u"kate"_s, {u"-l"_s, u"5"_s, native}}));
        QCOMPARE(editorLaunchFor(u"clion64.exe"_s, {}, file, 18),
                 (EditorLaunch{u"clion64.exe"_s, {u"--line"_s, u"18"_s, native}}));
        QCOMPARE(editorLaunchFor(u"notepad.exe"_s, {}, file, 12),
                 (EditorLaunch{u"notepad.exe"_s, {native}}));
        QCOMPARE(editorLaunchFor(u"cmd.exe /c open.cmd {file} {line}"_s, {}, file, 4),
                 (EditorLaunch{u"cmd.exe"_s, {u"/c"_s, u"open.cmd"_s, native, u"4"_s}}));
        QCOMPARE(editorLaunchFor({}, u"notepad.exe"_s, file, 0),
                 (EditorLaunch{u"notepad.exe"_s, {native}}));
    }

    // Search mask treats plain text without mask metacharacters as substring match
    // for both files and folders, while preserving explicit mask syntax.
    void searchMaskTreatsPlainTextAsSubstringAndParsesMasks()
    {
        QString error;
        const auto all = FileSearchPage::parseMask(u"*"_s, &error);
        QVERIFY2(all, qPrintable(error));
        QVERIFY(all->matches({.name = u"anything.bin"_s, .isFolder = false}));
        QVERIFY(all->matches({.name = u"subdir"_s, .isFolder = true}));

        const auto plain = FileSearchPage::parseMask(u"report"_s, &error);
        QVERIFY2(plain, qPrintable(error));
        QVERIFY(plain->matches({.name = u"q1_report_2026.pdf"_s, .isFolder = false}));
        QVERIFY(plain->matches({.name = u"my_reports"_s, .isFolder = true}));
        QVERIFY(!plain->matches({.name = u"notes.txt"_s, .isFolder = false}));

        const auto filesOnly = FileSearchPage::parseMask(u"*.log | build/"_s, &error);
        QVERIFY2(filesOnly, qPrintable(error));
        QVERIFY(filesOnly->includesAny(false));
        QVERIFY(!filesOnly->includesAny(true));
        QVERIFY(filesOnly->excludes({.name = u"build"_s, .isFolder = true}));

        QVERIFY(!FileSearchPage::parseMask(u"a[bc"_s, &error));
        QVERIFY(!error.isEmpty());
    }

    // Single duplicate prompts with Finder-style default name; multiple duplicate
    // copies directly with collision-free default names.
    void duplicatesSingleWithDialogAndMultipleDirectly()
    {
        put(u"here/other.txt"_s, "other");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s) && file(tab, u"other.txt"_s));

        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.duplicate"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"DuplicateFileDialog"_s)) && dlg->activeFocusItem());
        auto* nameField = itemNamed(dlg->contentItem(), u"name"_s);
        QVERIFY(nameField);
        QCOMPARE(nameField->property("text").toString(), u"b copy.txt"_s);
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"DuplicateFileDialog"_s));
        QTRY_VERIFY(file(tab, u"b copy.txt"_s));
        QCOMPARE(read(u"here/b copy.txt"_s), "from here");

        // Multi-select duplicates directly without opening a dialog, incrementing numbers on collisions.
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        page(tab)->left()->select(row(tab, u"other.txt"_s), FileBrowser::Toggle);
        QVERIFY(manager_->execute(u"files.duplicate"_s));
        QVERIFY(!dialog(u"DuplicateFileDialog"_s));
        QTRY_COMPARE(read(u"here/b copy 2.txt"_s), "from here");
        QTRY_COMPARE(read(u"here/other copy.txt"_s), "other");
    }

    // Move to reports missing destination folders unless creation is enabled,
    // creates nested folders when checked, and refuses overwriting existing targets.
    void movesToDestinationCreatingMissingFoldersAndRefusingCollisions()
    {
        put(u"here/existing/b.txt"_s, "do not overwrite");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);

        // Missing folder without "Create missing folders" fails and keeps the source.
        QVERIFY(manager_->execute(u"files.moveTo"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"MoveToDialog"_s)) && dlg->activeFocusItem());
        replaceText(dlg, u"destination"_s, u"missing/deep"_s);
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"MoveToDialog"_s));
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"here/missing"_s)));
        QCOMPARE(read(u"here/b.txt"_s), "from here");

        // Collision in an existing folder must never overwrite the target.
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.moveTo"_s));
        QTRY_VERIFY((dlg = dialog(u"MoveToDialog"_s)) && dlg->activeFocusItem());
        replaceText(dlg, u"destination"_s, u"existing"_s);
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"MoveToDialog"_s));
        QTRY_COMPARE(read(u"here/existing/b.txt"_s), "do not overwrite");
        QCOMPARE(read(u"here/b.txt"_s), "from here");

        // Enabling "Create missing folders" creates nested parents and moves the file.
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.moveTo"_s));
        QTRY_VERIFY((dlg = dialog(u"MoveToDialog"_s)) && dlg->activeFocusItem());
        replaceText(dlg, u"destination"_s, u"created/sub"_s);
        clickItem(itemNamed(dlg->contentItem(), u"createFolders"_s));
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"MoveToDialog"_s));
        QTRY_COMPARE(read(u"here/created/sub/b.txt"_s), "from here");
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"here/b.txt"_s)));
    }

    // Move to the other folder renames on the same computer, copies+deletes across
    // server and local; downloadAndDelete is server-only and warns before deleting.
    void movesToOtherPaneAndGuardsDownloadAndDelete()
    {
        const TabId localTab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(localTab, u"b.txt"_s));
        page(localTab)->left()->select(row(localTab, u"b.txt"_s), 0);
        QVERIFY(!commandEnabled(u"files.downloadAndDelete"_s));

        const TabId tab = showServer();
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        page(tab)->setPlace(1, LocalPlace::localId, LocalFiles::path(directory_->filePath(u"here"_s)));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRight"_s));
        QTRY_COMPARE(page(tab)->right()->rowCount(), 1);
        page(tab)->setActive(0);
        page(tab)->left()->select(row(tab, u"a.txt"_s), 0);

        // Download and delete is enabled on server and asks destructive confirmation.
        QVERIFY(commandEnabled(u"files.downloadAndDelete"_s));
        QVERIFY(manager_->execute(u"files.downloadAndDelete"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"DownloadAndDeleteDialog"_s)) && dlg->activeFocusItem());
        QTest::keyClick(dlg, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"DownloadAndDeleteDialog"_s));
        QCOMPARE(read(u"server/a.txt"_s), "from the server");

        // Move from server to local pane deletes the server original after verified copy.
        QVERIFY(manager_->execute(u"files.moveToOther"_s));
        QTRY_VERIFY((dlg = dialog(u"MoveToOtherDialog"_s)) && dlg->activeFocusItem());
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"MoveToOtherDialog"_s));
        QTRY_COMPARE(read(u"here/a.txt"_s), "from the server");
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"server/a.txt"_s)));
    }

    // Creating a new file opens it in the matching per-mask editor rule;
    // files.editLink stays disabled for regular files.
    void newFileOpensInMatchedEditorAndEditLinkOnlyForLinks()
    {
        put(u"from_rule"_s, "opened by rule");
        put(u"from_fallback"_s, "opened by fallback");
        const QJsonArray rules{
            QJsonObject{{u"mask"_s, u"*.md"_s},
                        {u"command"_s, u"cmd.exe /c copy /y "_s + QDir::toNativeSeparators(directory_->filePath(u"from_rule"_s))}},
        };
        QVERIFY(manager_->settings().setValue(u"files.editors"_s, rules));
        QVERIFY(manager_->settings().setValue(u"files.editor"_s,
                                              u"cmd.exe /c copy /y "_s + QDir::toNativeSeparators(directory_->filePath(u"from_fallback"_s))));

        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        QVERIFY(!commandEnabled(u"files.editLink"_s));

        QVERIFY(manager_->execute(u"files.newFile"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"FileNameDialog"_s)) && dlg->activeFocusItem());
        type(dlg, u"notes.md"_s);
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"FileNameDialog"_s));
        QTRY_COMPARE(read(u"here/notes.md"_s), "opened by rule");
    }

    // Read-only view downloads into a view-* copy and never uploads back to the server.
    void viewsServerFileReadOnlyWithoutUploading()
    {
        const QString marker = QDir::toNativeSeparators(directory_->filePath(u"viewed.txt"_s));
        put(u"record_view.cmd"_s, ("@echo %~1>\"" + marker + "\"\r\n").toUtf8());
        QVERIFY(manager_->settings().setValue(u"files.editor"_s,
                                              u"cmd.exe /c "_s + QDir::toNativeSeparators(directory_->filePath(u"record_view.cmd"_s))));
        const TabId tab = showServer();
        page(tab)->left()->select(row(tab, u"a.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.view"_s));
        QTRY_VERIFY(!read(u"viewed.txt"_s).trimmed().isEmpty());
        const QString viewFile = QString::fromUtf8(read(u"viewed.txt"_s).trimmed());
        QVERIFY(QFileInfo(QFileInfo(viewFile).absolutePath()).fileName().startsWith(u"view-"_s));
        QVERIFY(QFileInfo::exists(viewFile));
        QVERIFY(!(QFile::permissions(viewFile) & (QFileDevice::WriteOwner | QFileDevice::WriteUser)));
        QCOMPARE(read(u"server/a.txt"_s), "from the server");
    }

    // Properties calculates local folder sizes & checksums, hides owner/group on
    // Windows local files, syncs special bits & owner/group on SFTP, and explains
    // when the server does not support checksums.
    void propertiesShowsInfoFolderSizeSpecialBitsOwnerAndChecksum()
    {
        put(u"here/sub/item.txt"_s, "hello");
        const TabId localTab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(localTab, u"sub"_s) && file(localTab, u"b.txt"_s));

        // Local directory: calculates tree size live, hides owner/group on Windows.
        page(localTab)->left()->select(row(localTab, u"sub"_s), 0);
        QVERIFY(manager_->execute(u"files.properties"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"FilePropertiesDialog"_s)) && dlg->activeFocusItem());
        QVERIFY(!itemNamed(dlg->contentItem(), u"owner"_s));
        QVERIFY(!itemNamed(dlg->contentItem(), u"group"_s));
        auto* sizeLabel = itemNamed(dlg->contentItem(), u"size"_s);
        auto* calcSize = itemNamed(dlg->contentItem(), u"sizeAction"_s);
        QVERIFY(sizeLabel && calcSize);
        clickItem(calcSize);
        QTRY_VERIFY(sizeLabel->property("text").toString().contains(u"5"_s));
        QTest::keyClick(dlg, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"FilePropertiesDialog"_s));

        // Local file: computes SHA-256 checksum cleanly.
        page(localTab)->left()->select(row(localTab, u"b.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.properties"_s));
        QTRY_VERIFY((dlg = dialog(u"FilePropertiesDialog"_s)) && dlg->activeFocusItem());
        clickItem(itemNamed(dlg->contentItem(), u"checksumAlgorithmAction"_s));
        const QString expectedHash = QString::fromLatin1(QCryptographicHash::hash("from here", QCryptographicHash::Sha256).toHex());
        auto* result = itemNamed(dlg->contentItem(), u"checksumResult"_s);
        QVERIFY(result);
        QTRY_COMPARE(result->property("text").toString(), expectedHash);
        QVERIFY(itemNamed(dlg->contentItem(), u"checksumResultAction"_s)->isVisible());
        QTest::keyClick(dlg, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"FilePropertiesDialog"_s));

        // Server file: special bits sync with octal, owner/group apply, unsupported checksum explains why.
        const TabId serverTab = showServer();
        page(serverTab)->left()->select(row(serverTab, u"a.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.properties"_s));
        QTRY_VERIFY((dlg = dialog(u"FilePropertiesDialog"_s)) && dlg->activeFocusItem());
        auto* perms = itemNamed(dlg->contentItem(), u"permissions"_s);
        auto* setuid = itemNamed(dlg->contentItem(), u"setuid"_s);
        auto* owner = itemNamed(dlg->contentItem(), u"owner"_s);
        QVERIFY(perms && setuid && owner);
        QCOMPARE(perms->property("text").toString(), u"644"_s);

        // Toggle setuid updates octal to 4644.
        clickItem(setuid);
        QTRY_COMPARE(perms->property("text").toString(), u"4644"_s);

        // Unsupported server checksum displays a clear explanation rather than empty or Copy.
        clickItem(itemNamed(dlg->contentItem(), u"checksumAlgorithmAction"_s));
        auto* serverChecksum = itemNamed(dlg->contentItem(), u"checksumResult"_s);
        QVERIFY(serverChecksum);
        QTRY_VERIFY(!serverChecksum->property("text").toString().isEmpty()
                    && serverChecksum->property("text").toString() != u"Calculating…"_s);
        QVERIFY(!itemNamed(dlg->contentItem(), u"checksumResultAction"_s)->isVisible());

        // Edit owner UID and accept -> updates server permissions and owner.
        replaceText(dlg, u"owner"_s, u"2000"_s);
        clickItem(itemNamed(dlg->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"FilePropertiesDialog"_s));
        QTRY_COMPARE(page(serverTab)->left()->data(page(serverTab)->left()->index(row(serverTab, u"a.txt"_s)), FileBrowser::PermissionsRole).toUInt(), 04644u);
        QTRY_COMPARE(page(serverTab)->left()->data(page(serverTab)->left()->index(row(serverTab, u"a.txt"_s)), FileBrowser::OwnerRole).toString(), u"2000"_s);

        // With several, what differs stays unless it is changed.
        FileBrowser* files = page(serverTab)->left();
        const auto permissions = [&](const QString& name) {
            return files->data(files->index(row(serverTab, name)), FileBrowser::PermissionsRole).toUInt();
        };
        const quint32 folder = permissions(u"docs"_s);
        QVERIFY(folder != 04644u);
        files->select(row(serverTab, u"a.txt"_s), FileBrowser::Only);
        files->select(row(serverTab, u"docs"_s), FileBrowser::Toggle);
        QVERIFY(manager_->execute(u"files.properties"_s));
        QTRY_VERIFY((dlg = dialog(u"FilePropertiesDialog"_s)) && dlg->activeFocusItem());
        QCOMPARE(itemNamed(dlg->contentItem(), u"permissions"_s)->property("text").toString(), QString());
        clickItem(itemNamed(dlg->contentItem(), u"setgid"_s));
        clickItem(itemNamed(dlg->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"FilePropertiesDialog"_s));
        QTRY_COMPARE(permissions(u"a.txt"_s), 06644u);
        QCOMPARE(permissions(u"docs"_s), folder | 02000u);
    }

    // Transfer with options applies one-off mask and deleteSource without changing defaults.
    void transferWithOptionsAppliesMaskAndDeleteSource()
    {
        put(u"server/docs/keep.txt"_s, "keep");
        put(u"server/docs/skip.tmp"_s, "skip");
        const TabId tab = showServer();
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        page(tab)->setPlace(1, LocalPlace::localId, LocalFiles::path(directory_->filePath(u"here"_s)));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRight"_s));
        QTRY_COMPARE(page(tab)->right()->rowCount(), 1);
        page(tab)->setActive(0);
        page(tab)->left()->select(row(tab, u"docs"_s), 0);

        QVERIFY(manager_->execute(u"files.transferWith"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"TransferWithDialog"_s)) && dlg->activeFocusItem());
        replaceText(dlg, u"mask"_s, u"| *.tmp"_s);
        clickItem(itemNamed(dlg->contentItem(), u"deleteSource"_s));
        clickItem(itemNamed(dlg->contentItem(), u"DialogAccept"_s));
        QTRY_VERIFY(!dialog(u"TransferWithDialog"_s));

        QTRY_COMPARE(read(u"here/docs/keep.txt"_s), "keep");
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"server/docs/keep.txt"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"here/docs/skip.tmp"_s)));
        QCOMPARE(read(u"server/docs/skip.tmp"_s), "skip");
    }

    // Find files opens from the active pane with focus in the mask field, streams
    // matches, sorts cleanly, locates a match (including hidden files) in FilesPage,
    // and deletes selected folders along with their nested entries.
    void searchPageFindsLocatesAndDeletes()
    {
        put(u"here/nested/special_note.txt"_s, "found me");
        put(u"here/nested/b_note.txt"_s, "longer content");
        put(u"here/nested/other.bin"_s, "skip");
        const TabId filesTab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(filesTab, u"nested"_s));

        QVERIFY(manager_->execute(u"files.search"_s));
        const TabId searchTab = manager_->context().tab;
        QVERIFY(searchTab != filesTab);
        auto* searchPage = qobject_cast<FileSearchPage*>(content(searchTab)->property("search").value<QObject*>());
        QVERIFY(searchPage);
        QCOMPARE(searchPage->placeId(), LocalPlace::localId);
        QTRY_VERIFY(itemNamed(content(searchTab), u"SearchMask"_s)->hasActiveFocus());

        searchPage->setMask(u"note"_s);
        searchPage->start();
        searchPage->sortBy(u"name"_s);
        searchPage->sortBy(u"name"_s); // From the end.
        QTRY_VERIFY(!searchPage->busy() && searchPage->foundCount() == 2);
        QCOMPARE(searchPage->data(searchPage->index(0), FileSearchPage::NameRole).toString(), u"special_note.txt"_s); // Those found afterwards, too.
        searchPage->sortBy(u"name"_s);
        QCOMPARE(searchPage->data(searchPage->index(0), FileSearchPage::NameRole).toString(), u"b_note.txt"_s);
        QCOMPARE(searchPage->data(searchPage->index(1), FileSearchPage::NameRole).toString(), u"special_note.txt"_s);

        // Locate switches back to FilesPage, navigates to parent folder, and selects the item.
        searchPage->select(1, FileBrowser::Only);
        searchPage->locate();
        QTRY_COMPARE(manager_->context().tab, filesTab);
        QTRY_VERIFY(file(filesTab, u"special_note.txt"_s));
        QTRY_COMPARE(page(filesTab)->left()->selectedCount(), 1);
        QCOMPARE(page(filesTab)->left()->selected().first().name, QByteArray("special_note.txt"));

        // Delete from search results removes the file on disk and from the table.
        QVERIFY(manager_->activateTab(searchTab));
        searchPage->select(1, FileBrowser::Only);
        searchPage->removeForGood();
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"DeleteFilesDialog"_s)) && dlg->activeFocusItem());
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"DeleteFilesDialog"_s));
        QTRY_COMPARE(searchPage->foundCount(), 1);
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"here/nested/special_note.txt"_s)));

        // Deleting a parent folder from search results also drops its nested entries.
        searchPage->setMask(u"*"_s);
        searchPage->start();
        QTRY_VERIFY(!searchPage->busy() && searchPage->foundCount() >= 3);
        int nestedRow = -1;
        for (int i = 0; i < searchPage->rowCount(); ++i) {
            if (searchPage->data(searchPage->index(i), FileSearchPage::NameRole).toString() == u"nested"_s)
                nestedRow = i;
        }
        QVERIFY(nestedRow >= 0);
        searchPage->select(nestedRow, FileBrowser::Only);
        searchPage->removeForGood();
        QTRY_VERIFY((dlg = dialog(u"DeleteFilesDialog"_s)) && dlg->activeFocusItem());
        QTest::keyClick(dlg, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"DeleteFilesDialog"_s));
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"here/nested"_s)));
        const auto below = [&] {
            for (int i = 0; i < searchPage->rowCount(); ++i) {
                if (searchPage->data(searchPage->index(i), FileSearchPage::FolderRole).toString().contains(u"nested"_s))
                    return true;
            }
            return false;
        };
        QTRY_VERIFY(!below());
    }

    // files.exclude applies to both folder transfers and folder comparisons.
    void excludeSettingAppliesToTransfersAndCompare()
    {
        QVERIFY(manager_->settings().setValue(u"files.exclude"_s, u"*.tmp; skipdir/"_s));
        put(u"here/bundle/good.txt"_s, "good");
        put(u"here/bundle/drop.tmp"_s, "drop");
        put(u"here/bundle/skipdir/no.txt"_s, "no");

        const TabId tab = showServer();
        page(tab)->drop(0, -1, {QUrl::fromLocalFile(directory_->filePath(u"here/bundle"_s))}, {});
        QTRY_VERIFY(!files_->transfers().list().isEmpty() && files_->transfers().list().last().state == TransferQueue::State::Done);
        QCOMPARE(read(u"server/bundle/good.txt"_s), "good");
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/bundle/drop.tmp"_s)));
        QVERIFY(!QFileInfo::exists(directory_->filePath(u"server/bundle/skipdir"_s)));

        // Compare skips the same excluded entries so bundle/ matches with 0 differences.
        const TabId cmpTab = manager_->addTab(window_, {u"Comparison"_s, ComparePage::contentType, {{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, LocalFiles::path(directory_->filePath(u"here/bundle"_s)).encoded()}, {u"rightPlace"_s, u"box"_s}, {u"rightFolder"_s, FilePath{"/bundle"}.encoded()}}});
        auto* cmp = content(cmpTab)->property("comparison").value<ComparePage*>();
        QVERIFY(cmp);
        cmp->compare();
        QTRY_VERIFY(!cmp->busy() && cmp->rowCount() == 0);

        // Changing a folder Copy to Delete in ComparePage still preserves files matched by files.exclude.
        QVERIFY(QDir(directory_->path()).mkpath(u"here/empty_left"_s));
        put(u"server/pair_right/proj/main.cpp"_s, "code");
        put(u"server/pair_right/proj/keep.tmp"_s, "keep-excluded");
        const TabId deleteTab = manager_->addTab(window_, {u"Comparison"_s, ComparePage::contentType,
            {{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, LocalFiles::path(directory_->filePath(u"here/empty_left"_s)).encoded()},
             {u"rightPlace"_s, u"box"_s}, {u"rightFolder"_s, FilePath{"/pair_right"}.encoded()}}});
        auto* deleteCmp = content(deleteTab)->property("comparison").value<ComparePage*>();
        QVERIFY(deleteCmp);
        deleteCmp->setDirection(int(CompareOptions::Direction::ToLeft));
        deleteCmp->compare();
        QTRY_VERIFY(!deleteCmp->busy() && deleteCmp->rowCount() == 1);
        deleteCmp->change(0); // CopyLeft -> RemoveRight.
        deleteCmp->apply();
        QQuickWindow* confirm = nullptr;
        QTRY_VERIFY((confirm = dialog(u"SyncDialog"_s)) && confirm->activeFocusItem());
        QTest::keyClick(confirm, Qt::Key_Return);
        QTRY_VERIFY(!QFileInfo::exists(directory_->filePath(u"server/pair_right/proj/main.cpp"_s)));
        QCOMPARE(read(u"server/pair_right/proj/keep.tmp"_s), "keep-excluded");
    }

    // The result is of the way that is chosen, never of the one before.
    void otherWayOfTheChecksumClearsItsResult()
    {
        const TabId localTab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(localTab, u"b.txt"_s));
        page(localTab)->left()->select(row(localTab, u"b.txt"_s), 0);
        QVERIFY(manager_->execute(u"files.properties"_s));
        QQuickWindow* dlg = nullptr;
        QTRY_VERIFY((dlg = dialog(u"FilePropertiesDialog"_s)) && dlg->activeFocusItem());

        clickItem(itemNamed(dlg->contentItem(), u"checksumAlgorithmAction"_s));
        const QString sha256 = QString::fromLatin1(QCryptographicHash::hash("from here", QCryptographicHash::Sha256).toHex());
        auto* result = itemNamed(dlg->contentItem(), u"checksumResult"_s);
        QVERIFY(result);
        QTRY_COMPARE(result->property("text").toString(), sha256);
        QVERIFY(itemNamed(dlg->contentItem(), u"checksumResultAction"_s)->isVisible());

        // Switching to MD5 clears the previous SHA-256 result and hides Copy.
        QQuickItem* algo = itemNamed(dlg->contentItem(), u"checksumAlgorithm"_s);
        QVERIFY(algo);
        QVERIFY(QMetaObject::invokeMethod(algo, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(result->property("text").toString(), QString());
        QVERIFY(!itemNamed(dlg->contentItem(), u"checksumResultAction"_s)->isVisible());

        clickItem(itemNamed(dlg->contentItem(), u"checksumAlgorithmAction"_s));
        const QString md5 = QString::fromLatin1(QCryptographicHash::hash("from here", QCryptographicHash::Md5).toHex());
        QTRY_COMPARE(result->property("text").toString(), md5);
        QTest::keyClick(dlg, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"FilePropertiesDialog"_s));
    }

    // Which machines a transfer is between, and whether it deletes the source. While
    // all are paused, a single one cannot go on.
    void transfersSayWhereTheyGoAndWaitWhileAllArePaused()
    {
        struct NamedPlace final : FilePlace {
            QString name;
            bool server = false;
            NamedPlace(QString name, bool server) : name(std::move(name)), server(server) {}
            QString id() const override { return name; }
            bool isServer() const override { return server; }
            std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override { return std::make_shared<LocalFiles>(); }
        };
        auto local = std::make_shared<LocalPlace>();
        auto alpha = std::make_shared<NamedPlace>(u"alpha"_s, true);

        TransferQueue queue;
        queue.add({.source = local, .target = local, .from = {FilePath{"/a"}}, .to = FilePath{"/dst"}});
        queue.add({.source = alpha, .target = alpha, .from = {FilePath{"/a"}}, .to = FilePath{"/dst"}});
        queue.add({.source = alpha, .target = local, .from = {FilePath{"/a"}}, .to = FilePath{"/dst"}, .deleteSource = true});
        queue.add({.source = alpha, .target = local, .from = {FilePath{"/a"}}, .to = FilePath{"/dst"}, .deleteSource = false});

        const TransfersPage model(*manager_, queue, [](const QString& id) { return id; });
        const int detail = model.roleNames().key("detail");
        const auto detailOf = [&](int row) { return model.data(model.index(row), detail).toString(); };
        QVERIFY(!detailOf(0).contains(LocalPlace::localId));
        QVERIFY(detailOf(1).contains(u"alpha"_s) && !detailOf(1).contains(u"→"_s));
        QVERIFY(detailOf(2).contains(u"alpha → "_s + LocalPlace::localId));
        QVERIFY(detailOf(3).contains(u"alpha → "_s) && detailOf(2) != detailOf(3));

        // When the whole queue is paused, per-row toggle button and command are disabled until resumed.
        files_->transfers().pauseAll(true);
        QVERIFY(QDir(directory_->path()).mkpath(u"here/out_pause"_s));
        files_->copyHere({directory_->filePath(u"here/b.txt"_s)}, directory_->filePath(u"here/out_pause"_s), true);
        QTRY_COMPARE(files_->transfers().list().size(), 1);
        const quint64 id = files_->transfers().list().first().id;
        files_->transfers().pause(id); // Keep this item paused once allPaused turns off.

        const TabId transfersTab = manager_->addTab(window_, {u"Transfers"_s, TransfersPage::contentType, {}});
        auto* pageObj = qobject_cast<TransfersPage*>(content(transfersTab)->property("transfers").value<QObject*>());
        QVERIFY(pageObj);
        QTRY_COMPARE(pageObj->rowCount(), 1);
        pageObj->setCurrent(0);
        QQuickItem* toggle = nullptr;
        QTRY_VERIFY((toggle = itemNamed(content(transfersTab), u"TransferToggle"_s)));
        QVERIFY(!toggle->isEnabled());
        QVERIFY(!commandEnabled(u"transfers.toggle"_s));

        clickItem(itemNamed(content(transfersTab), u"TransfersPauseAll"_s));
        QTRY_VERIFY(!pageObj->allPaused());
        QTRY_VERIFY(toggle->isEnabled());
        QVERIFY(commandEnabled(u"transfers.toggle"_s));
        files_->transfers().cancel(id);
    }

    // A folder typed while the search begins stays, and a search that was
    // stopped does not say that there is nothing.
    void searchKeepsWhatIsTypedMeanwhileAndTellsWhenItWasStopped()
    {
        struct Gate {
            std::atomic<bool> blockOpen{true};
            std::atomic<bool> blockList{true};
            std::binary_semaphore inOpen{0};
            std::binary_semaphore allowOpen{0};
            std::binary_semaphore inList{0};
            std::binary_semaphore allowList{0};
        };
        auto gate = std::make_shared<Gate>();
        struct SlowSearchFiles final : LocalFiles {
            std::shared_ptr<Gate> gate;
            std::optional<FilePath> home(FileError*) override { return FilePath{"/root"}; }
            std::optional<FilePath> resolve(const FilePath& p, FileError*) override { return p; }
            bool list(const FilePath& dir, const std::function<bool(QList<FileInfo>)>& take, FileError*) override
            {
                if (gate->blockList.exchange(false)) {
                    gate->inList.release();
                    gate->allowList.acquire();
                }
                if (dir != FilePath{"/root"})
                    return true;
                QList<FileInfo> items;
                for (int i = 1; i <= 5; ++i)
                    items << FileInfo{.name = "f" + QByteArray::number(i) + ".txt", .kind = FileInfo::Kind::File, .size = 10};
                return take(std::move(items));
            }
        };
        struct SlowSearchPlace final : FilePlace {
            std::shared_ptr<Gate> gate;
            QString id() const override { return u"slow-search"_s; }
            bool isServer() const override { return true; }
            QString text(const FilePath& p) const override { return p.text(); }
            FilePath path(const QString& t) const override { return {t.toUtf8()}; }
            std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
            {
                if (gate->blockOpen.exchange(false)) {
                    gate->inOpen.release();
                    gate->allowOpen.acquire();
                }
                auto files = std::make_shared<SlowSearchFiles>();
                files->gate = gate;
                return files;
            }
        };
        auto place = std::make_shared<SlowSearchPlace>();
        place->gate = gate;

        WindowManager localManager;
        const WindowId localWindow = localManager.createWindow();
        const TabId tab = localManager.addTab(localWindow, {u"Find"_s, FileSearchPage::contentType,
                                                            FileSearchPage::stateFor(u"slow-search"_s, {})});
        const PaneId pane = localManager.model().panes(tab).first();
        FileServices services{.windows = localManager, .workspace = *workspace_,
                              .place = [place](const QString&) -> std::shared_ptr<FilePlace> { return place; }};
        FileSearchPage searchPage(services, pane);

        bool openReleased = false, listReleased = false;
        const auto cleanup = qScopeGuard([&] {
            if (!std::exchange(openReleased, true))
                gate->allowOpen.release();
            if (!std::exchange(listReleased, true))
                gate->allowList.release();
        });

        searchPage.start();
        gate->inOpen.acquire();
        searchPage.setFolder(u"/edited/by/user"_s);
        openReleased = true;
        gate->allowOpen.release();
        gate->inList.acquire();

        // Wait until the folder-resolution UI callback has updated saved pane state.
        QTRY_COMPARE(FilePath::decoded(localManager.paneOptions(pane).state.value(u"folder"_s).toString()), FilePath{"/root"});
        QCOMPARE(searchPage.folder(), u"/edited/by/user"_s);

        searchPage.stop();
        listReleased = true;
        gate->allowList.release();
        QVERIFY(!searchPage.busy());
        QVERIFY(searchPage.stopped());
        QVERIFY(searchPage.error().isEmpty());
        QCOMPARE(searchPage.foundCount(), 0);

        // Completing normally with 0 matches is not stopped and not an error.
        searchPage.setFolder(u"/root"_s);
        searchPage.setMask(u"nomatch*"_s);
        searchPage.start();
        QTRY_VERIFY(!searchPage.busy());
        QVERIFY(!searchPage.stopped());
        QVERIFY(searchPage.searched());
        QVERIFY(searchPage.error().isEmpty());
        QCOMPARE(searchPage.foundCount(), 0);
    }

    // Batch transfer completion sends one system notification only when Muxora is
    // inactive and files.notifyWhenDone is enabled.
    void notifiesOncePerBatchOnlyWhenInactiveAndEnabled()
    {
        put(u"here/one.txt"_s, "1");
        put(u"here/two.txt"_s, "2");
        QVERIFY(QDir(directory_->path()).mkpath(u"here/out"_s));

        // While the window is active, no system notification is emitted.
        QVERIFY(QTest::qWaitForWindowActive(window()));
        files_->copyHere({directory_->filePath(u"here/one.txt"_s)}, directory_->filePath(u"here/out"_s), true);
        QTRY_COMPARE(read(u"here/out/one.txt"_s), "1");
        allDone();
        QVERIFY(notifications_.isEmpty());

        // When Muxora is hidden/inactive, two queued transfers produce a single batch notification.
        window()->hide();
        QTRY_VERIFY(!QGuiApplication::focusWindow() && QGuiApplication::applicationState() != Qt::ApplicationActive);
        files_->transfers().pauseAll(true);
        files_->copyHere({directory_->filePath(u"here/one.txt"_s)}, directory_->filePath(u"here/out"_s), true);
        files_->copyHere({directory_->filePath(u"here/two.txt"_s)}, directory_->filePath(u"here/out"_s), true);
        files_->transfers().pauseAll(false);
        QTRY_COMPARE(read(u"here/out/two.txt"_s), "2");
        QTRY_COMPARE(notifications_.size(), 1);

        // Turning files.notifyWhenDone off suppresses notifications.
        notifications_.clear();
        QVERIFY(manager_->settings().setValue(u"files.notifyWhenDone"_s, false));
        files_->copyHere({directory_->filePath(u"here/one.txt"_s)}, directory_->filePath(u"here/out"_s), true);
        QTRY_VERIFY(QFileInfo::exists(directory_->filePath(u"here/out/one (3).txt"_s)));
        allDone();
        QVERIFY(notifications_.isEmpty());
    }

    // Prevents FileSearchPage and ComparePage from forgetting column order/visibility/widths
    // or sort order, or letting two open tabs of the same type diverge/overwrite each other.
    void searchAndCompareTablesRememberColumnsAndSort()
    {
        const TabId filesTab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(filesTab, u"b.txt"_s));

        // Open two FileSearchPage tabs simultaneously; edit columns via real UI on tab 1
        // and verify tab 2 syncs live, then sort tab 2 and verify tab 1 syncs live.
        QVERIFY(manager_->execute(u"files.search"_s));
        const TabId searchTab1 = manager_->context().tab;
        const TabId searchTab2 = manager_->addTab(window_, {u"Find 2"_s, FileSearchPage::contentType,
            FileSearchPage::stateFor(LocalPlace::localId, LocalFiles::path(directory_->filePath(u"here"_s)))});
        QVERIFY(manager_->activateTab(searchTab1));
        auto* search1 = qobject_cast<FileSearchPage*>(content(searchTab1)->property("search").value<QObject*>());
        auto* search2 = qobject_cast<FileSearchPage*>(content(searchTab2)->property("search").value<QObject*>());
        QVERIFY(search1 && search2);
        search1->setMask(u"*"_s);
        search1->start();
        QTRY_VERIFY(!search1->busy() && search1->foundCount() >= 1);
        search2->setMask(u"*"_s);
        search2->start();
        QTRY_VERIFY(!search2->busy() && search2->foundCount() >= 1);

        // Real header drag: move Modified before Folder on searchTab1.
        QQuickItem* modHeading = nullptr;
        QQuickItem* folderHeading = nullptr;
        QTRY_VERIFY((modHeading = itemNamed(content(searchTab1), u"TableHeading/modified"_s))
                    && (folderHeading = itemNamed(content(searchTab1), u"TableHeading/folder"_s)));
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        const QPoint fromMod = modHeading->mapToScene(modHeading->boundingRect().center()).toPoint();
        const QPoint overFolder = folderHeading->mapToScene(folderHeading->boundingRect().center()).toPoint();
        QTest::mousePress(window(), Qt::LeftButton, Qt::NoModifier, fromMod);
        QTest::mouseMove(window(), (fromMod + overFolder) / 2);
        QTest::mouseMove(window(), overFolder);
        QTest::mouseRelease(window(), Qt::LeftButton, Qt::NoModifier, overFolder);
        QTRY_VERIFY(itemNamed(content(searchTab1), u"TableHeading/modified"_s)->x()
                    < itemNamed(content(searchTab1), u"TableHeading/folder"_s)->x());

        // Real divider resize: widen Modified by 40px on searchTab1.
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        const double modBefore = itemNamed(content(searchTab1), u"TableHeading/modified"_s)->width();
        QQuickItem* modDivider = itemNamed(content(searchTab1), u"TableLine/folder"_s);
        QVERIFY(modDivider);
        const QPoint divStart = modDivider->mapToScene(modDivider->boundingRect().center()).toPoint();
        QTest::mousePress(window(), Qt::LeftButton, Qt::NoModifier, divStart);
        QTest::mouseMove(window(), divStart + QPoint(40, 0));
        QTest::mouseRelease(window(), Qt::LeftButton, Qt::NoModifier, divStart + QPoint(40, 0));
        QTRY_VERIFY(itemNamed(content(searchTab1), u"TableHeading/modified"_s)->width() >= modBefore + 30.0);
        const double resizedMod = itemNamed(content(searchTab1), u"TableHeading/modified"_s)->width();

        // Real header menu hide: hide Size on searchTab1.
        QQuickItem* sizeHeading = itemNamed(content(searchTab1), u"TableHeading/size"_s);
        auto* headerMenu = itemNamed(content(searchTab1), u"SearchResults"_s)->findChild<QObject*>(u"TableHeaderMenu"_s);
        QVERIFY(sizeHeading && headerMenu && QQuickTest::qWaitForPolish(window()));
        QTest::mouseClick(window(), Qt::RightButton, Qt::NoModifier, sizeHeading->mapToScene(sizeHeading->boundingRect().center()).toPoint());
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QQuickItem* sizeItem = itemNamed(menuContent, u"TableColumnItem/size"_s);
        QTRY_VERIFY(sizeItem && sizeItem->window());
        QVERIFY(QQuickTest::qWaitForPolish(sizeItem->window()));
        QTest::mouseClick(sizeItem->window(), Qt::LeftButton, Qt::NoModifier,
                          sizeItem->mapToScene(sizeItem->boundingRect().center()).toPoint());
        QTRY_VERIFY(!itemNamed(content(searchTab1), u"TableHeading/size"_s));

        // Tab 2 reflects the hidden column and reordered headings live; sorting tab 2 updates tab 1 live.
        QVERIFY(manager_->activateTab(searchTab2));
        QTRY_VERIFY(!itemNamed(content(searchTab2), u"TableHeading/size"_s));
        QTRY_VERIFY(itemNamed(content(searchTab2), u"TableHeading/modified"_s)->x()
                    < itemNamed(content(searchTab2), u"TableHeading/folder"_s)->x());
        search2->sortBy(u"modified"_s);
        QCOMPARE(search1->sortRole(), u"modified"_s);
        QVERIFY(search1->sortDescending());

        // Open two ComparePage tabs simultaneously: column edit on tab 1 syncs to tab 2,
        // sort on tab 2 syncs to tab 1, and neither overwrites the other.
        put(u"here/a_first.txt"_s, "a");
        put(u"here/z_last.txt"_s, "z");
        const QString here = LocalFiles::path(directory_->filePath(u"here"_s)).encoded();
        const QString serverDir = LocalFiles::path(directory_->filePath(u"server"_s)).encoded();
        const QVariantMap cmpState{{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, here},
                                   {u"rightPlace"_s, LocalPlace::localId}, {u"rightFolder"_s, serverDir}};
        const TabId cmpTab1 = manager_->addTab(window_, {u"Comparison 1"_s, ComparePage::contentType, cmpState});
        const TabId cmpTab2 = manager_->addTab(window_, {u"Comparison 2"_s, ComparePage::contentType, cmpState});
        auto* cmp1 = content(cmpTab1)->property("comparison").value<ComparePage*>();
        auto* cmp2 = content(cmpTab2)->property("comparison").value<ComparePage*>();
        QVERIFY(cmp1 && cmp2);
        cmp1->compare();
        cmp2->compare();
        QTRY_VERIFY(!cmp1->busy() && cmp1->rowCount() >= 2);
        QTRY_VERIFY(!cmp2->busy() && cmp2->rowCount() >= 2);

        cmp1->setColumns({
            QVariantMap{{u"role"_s, u"right"_s}, {u"shown"_s, false}, {u"width"_s, 160}},
            QVariantMap{{u"role"_s, u"path"_s}, {u"shown"_s, false}, {u"width"_s, 240}},
            QVariantMap{{u"role"_s, u"action"_s}, {u"shown"_s, true}, {u"width"_s, 140}},
            QVariantMap{{u"role"_s, u"left"_s}, {u"shown"_s, true}, {u"width"_s, 175}},
        });
        QTRY_VERIFY(!itemNamed(content(cmpTab2), u"TableHeading/right"_s));
        QTRY_VERIFY(itemNamed(content(cmpTab2), u"TableHeading/action"_s)->x()
                    < itemNamed(content(cmpTab2), u"TableHeading/left"_s)->x());
        cmp2->sortBy(u"path"_s, true);
        QCOMPARE(cmp1->sortRole(), u"path"_s);
        QVERIFY(cmp1->sortDescending());
        const QString firstDesc = cmp1->data(cmp1->index(0), Qt::UserRole).toString();
        const QString lastDesc = cmp1->data(cmp1->index(cmp1->rowCount() - 1), Qt::UserRole).toString();
        QVERIFY(firstDesc.compare(lastDesc, Qt::CaseInsensitive) > 0);

        // Restart and verify both pages restore order, non-first column width, visibility, and sort.
        end();
        start();
        const TabId searchAfter = manager_->addTab(window_, {u"Find"_s, FileSearchPage::contentType,
            FileSearchPage::stateFor(LocalPlace::localId, LocalFiles::path(directory_->filePath(u"here"_s)))});
        auto* searchRestored = qobject_cast<FileSearchPage*>(content(searchAfter)->property("search").value<QObject*>());
        QVERIFY(searchRestored);
        searchRestored->setMask(u"*"_s);
        searchRestored->start();
        QTRY_VERIFY(!searchRestored->busy() && searchRestored->foundCount() >= 1);
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        QCOMPARE(searchRestored->sortRole(), u"modified"_s);
        QVERIFY(searchRestored->sortDescending());
        QTRY_VERIFY(!itemNamed(content(searchAfter), u"TableHeading/size"_s));
        QQuickItem* restoredMod = itemNamed(content(searchAfter), u"TableHeading/modified"_s);
        QQuickItem* restoredFolder = itemNamed(content(searchAfter), u"TableHeading/folder"_s);
        QVERIFY(restoredMod && restoredFolder);
        QVERIFY(restoredMod->x() < restoredFolder->x());
        QVERIFY(qAbs(restoredMod->width() - resizedMod) < 2.0);

        const TabId cmpAfter = manager_->addTab(window_, {u"Comparison"_s, ComparePage::contentType, cmpState});
        auto* cmpRestored = content(cmpAfter)->property("comparison").value<ComparePage*>();
        QVERIFY(cmpRestored);
        cmpRestored->compare();
        QTRY_VERIFY(!cmpRestored->busy() && cmpRestored->rowCount() >= 2);
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        QCOMPARE(cmpRestored->sortRole(), u"path"_s);
        QVERIFY(cmpRestored->sortDescending());
        QTRY_VERIFY(!itemNamed(content(cmpAfter), u"TableHeading/right"_s));
        QQuickItem* restoredAction = itemNamed(content(cmpAfter), u"TableHeading/action"_s);
        QQuickItem* restoredLeft = itemNamed(content(cmpAfter), u"TableHeading/left"_s);
        QVERIFY(restoredAction && restoredLeft);
        QVERIFY(restoredAction->x() < restoredLeft->x());
        QCOMPARE(restoredAction->width(), 140.0);
        QCOMPARE(restoredLeft->width(), 175.0);
    }

    // Prevents FileSearchPage rubber-band cancellation from restoring stale row
    // indices after the model resorts mid-band.
    void searchBandSelectionRemapsAcrossSortAndClearsOnDelete()
    {
        put(u"here/band/a_item.txt"_s, "a");
        put(u"here/band/b_item.txt"_s, "b");
        put(u"here/band/c_item.txt"_s, "c");
        const TabId searchTab = manager_->addTab(window_, {u"Find"_s, FileSearchPage::contentType,
            FileSearchPage::stateFor(LocalPlace::localId, LocalFiles::path(directory_->filePath(u"here/band"_s)))});
        auto* search = qobject_cast<FileSearchPage*>(content(searchTab)->property("search").value<QObject*>());
        QVERIFY(search);
        search->setMask(u"*"_s);
        search->start();
        QTRY_VERIFY(!search->busy() && search->foundCount() == 3);

        // Sort ascending: 0=a_item, 1=b_item, 2=c_item.
        if (search->sortRole() != u"name"_s)
            search->sortBy(u"name"_s);
        if (search->sortDescending())
            search->sortBy(u"name"_s);
        QCOMPARE(search->data(search->index(0), FileSearchPage::NameRole).toString(), u"a_item.txt"_s);
        QCOMPARE(search->data(search->index(2), FileSearchPage::NameRole).toString(), u"c_item.txt"_s);

        // Select a_item.txt, start a Ctrl rubber band covering c_item.txt, then reverse sort mid-band.
        search->select(0, FileBrowser::Only);
        search->selectBand({2, 2}, int(Qt::ControlModifier), true, 2);
        QCOMPARE(search->selectedCount(), 2);
        search->sortBy(u"name"_s); // Now descending: 0=c_item, 1=b_item, 2=a_item.
        QCOMPARE(search->data(search->index(0), FileSearchPage::NameRole).toString(), u"c_item.txt"_s);
        QCOMPARE(search->data(search->index(2), FileSearchPage::NameRole).toString(), u"a_item.txt"_s);

        // Canceling the band restores a_item.txt (now row 2), not c_item.txt (now row 0).
        search->cancelBand();
        QCOMPARE(search->selectedCount(), 1);
        QVERIFY(!search->data(search->index(0), FileSearchPage::SelectedRole).toBool());
        QVERIFY(search->data(search->index(2), FileSearchPage::SelectedRole).toBool());
    }

    // Prevents ComparePage from sorting left/right columns by formatted display
    // strings instead of raw modification time and file size, or placing missing entries first.
    void comparePageSortsSidesByTimeAndSizeNotFormattedText()
    {
        const auto putTimed = [&](const QString& rel, const QByteArray& bytes, const QDateTime& when) {
            put(rel, bytes);
            QFile file(directory_->filePath(rel));
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(when, QFileDevice::FileModificationTime));
        };
        const QDateTime oldTime = QDateTime(QDate(2024, 6, 1), QTime(10, 0), QTimeZone::utc());
        const QDateTime sameTime = QDateTime(QDate(2025, 5, 1), QTime(12, 0), QTimeZone::utc());
        const QDateTime midTime = QDateTime(QDate(2025, 12, 20), QTime(8, 0), QTimeZone::utc());
        const QDateTime newTime = QDateTime(QDate(2026, 1, 5), QTime(9, 0), QTimeZone::utc());

        putTimed(u"here/cmp_l/old_big.txt"_s, QByteArray(2048, 'a'), oldTime);
        putTimed(u"here/cmp_l/same_small.txt"_s, QByteArray(900, 'b'), sameTime);
        putTimed(u"here/cmp_l/same_big.txt"_s, QByteArray(1536, 'c'), sameTime);
        putTimed(u"here/cmp_l/mid_small.txt"_s, QByteArray(50, 'd'), midTime);
        putTimed(u"here/cmp_l/new_tiny.txt"_s, QByteArray(10, 'e'), newTime);
        putTimed(u"here/cmp_r/only_right.txt"_s, QByteArray(20, 'f'), newTime);

        const QString leftDir = LocalFiles::path(directory_->filePath(u"here/cmp_l"_s)).encoded();
        const QString rightDir = LocalFiles::path(directory_->filePath(u"here/cmp_r"_s)).encoded();
        const TabId cmpTab = manager_->addTab(window_, {u"Comparison"_s, ComparePage::contentType,
            {{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, leftDir},
             {u"rightPlace"_s, LocalPlace::localId}, {u"rightFolder"_s, rightDir}}});
        auto* cmp = content(cmpTab)->property("comparison").value<ComparePage*>();
        QVERIFY(cmp);
        cmp->setDirection(int(CompareOptions::Direction::Both));
        cmp->compare();
        QTRY_VERIFY(!cmp->busy() && cmp->rowCount() == 6);

        const auto paths = [&] {
            QStringList out;
            for (int i = 0; i < cmp->rowCount(); ++i)
                out << cmp->data(cmp->index(i), Qt::UserRole).toString();
            return out;
        };

        cmp->sortBy(u"left"_s, false);
        QCOMPARE(paths(), (QStringList{u"old_big.txt"_s, u"same_small.txt"_s, u"same_big.txt"_s,
                                       u"mid_small.txt"_s, u"new_tiny.txt"_s, u"only_right.txt"_s}));

        cmp->sortBy(u"left"_s, true);
        QCOMPARE(paths(), (QStringList{u"new_tiny.txt"_s, u"mid_small.txt"_s, u"same_big.txt"_s,
                                       u"same_small.txt"_s, u"old_big.txt"_s, u"only_right.txt"_s}));
    }

    // Prevents transfers.show from opening a duplicate Transfers tab when
    // Transfers already lives in an inactive split pane.
    void transfersShowFocusesInactiveSplitPane()
    {
        const TabId tab = manager_->addTab(window_, {u"Transfers"_s, TransfersPage::contentType, {}});
        const PaneId transfersPane = manager_->model().tab(tab)->activePane;
        const PaneId sibling = manager_->splitPane(tab, transfersPane, Placement::Right, {u"Notes"_s, u"notes"_s, {}});
        QVERIFY(manager_->focusPane(tab, sibling));
        QCOMPARE(manager_->context(window_).pane, sibling);
        const int tabsBefore = manager_->model().tabs().size();

        QVERIFY(manager_->execute(u"transfers.show"_s, {}, window_));
        QCOMPARE(manager_->model().tabs().size(), tabsBefore);
        QCOMPARE(manager_->context(window_).pane, transfersPane);
    }

private:
    // With what follows from the end of the last one.
    void allDone()
    {
        QTRY_VERIFY(std::ranges::all_of(files_->transfers().list(), [](const auto& item) { return item.state == TransferQueue::State::Done; }));
        QCoreApplication::processEvents();
    }

    void start()
    {
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        SshSetup::declareSettings(manager_->settings());
        FilesSetup::declareSettings(manager_->settings());
        auto* terminals = new TerminalSetup(*manager_, *workspace_, {}, {});
        auto* ssh = new SshSetup(*manager_, *workspace_, *terminals, QuickWorkspace::engine(),
                                 directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
        files_ = new FilesSetup(*manager_, *workspace_, *ssh, QuickWorkspace::engine(), directory_->filePath(u"state"_s),
                                [this](const SystemNotification& notice) {
                                    notifications_.append(notice);
                                    return true;
                                });
        workspace_->setContentFactory([this, ssh](const TabOptions& tab, PaneId pane) {
            QQuickItem* page = files_->create(tab, pane);
            return page ? page : ssh->create(tab, pane);
        });
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(960, 720)});
        QTRY_VERIFY(window());
    }

    void end()
    {
        workspace_.reset();
        manager_.reset();
    }

    TabId show(const QString& place, const QString& folder)
    {
        const TabId tab = manager_->addTab(window_, {u"Files"_s, u"files"_s,
                                                     FilesPage::stateFor(place, folder.isEmpty() ? FilePath() : LocalFiles::path(directory_->filePath(folder)))});
        [&] { QVERIFY(QTest::qWaitForWindowActive(window())); }();
        itemNamed(content(tab), u"FilesList"_s)->forceActiveFocus();
        return tab;
    }

    TabId showServer()
    {
        const TabId tab = show(u"box"_s, {});
        answer();
        [&] { QTRY_VERIFY(file(tab, u"a.txt"_s)); }();
        window()->requestActivate();
        itemNamed(content(tab), u"FilesList"_s)->forceActiveFocus();
        return tab;
    }

    void answer()
    {
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SshQuestionDialog"_s)) && question->activeFocusItem());
        for (const char c : {'s', 'e', 'c', 'r', 'e', 't'})
            QTest::keyClick(question, c);
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));
    }

    void replaceText(QQuickWindow* dlg, const QString& fieldName, const QString& text)
    {
        auto* field = itemNamed(dlg->contentItem(), fieldName);
        QVERIFY(field);
        field->forceActiveFocus();
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(dlg, Qt::Key_A, Qt::ControlModifier);
        type(dlg, text);
    }

    void put(const QString& name, const QByteArray& content)
    {
        const QString full = directory_->filePath(name);
        QVERIFY(QDir().mkpath(QFileInfo(full).absolutePath()));
        QSaveFile file(full);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(content);
        QVERIFY(file.commit());
    }

    QByteArray read(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static QQuickWindow* dialog(const QString& name)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }

    QQuickWindow* window() const { return workspace_->window(window_); }

    QQuickItem* content(TabId tab) const
    {
        const PaneId pane = manager_->model().panes(tab).first();
        [&] { QTRY_VERIFY(workspace_->content(pane)); }();
        return workspace_->content(pane);
    }

    FilesPage* page(TabId tab) const { return qobject_cast<FilesPage*>(content(tab)->property("files").value<QObject*>()); }

    int row(TabId tab, const QString& name) const
    {
        const FileBrowser& files = *page(tab)->left();
        for (int i = 0; i < files.rowCount(); ++i) {
            if (files.data(files.index(i), FileBrowser::NameRole) == name)
                return i;
        }
        return -1;
    }

    bool file(TabId tab, const QString& name) const { return row(tab, name) >= 0; }

    bool commandEnabled(const QString& id) const
    {
        const Command* cmd = manager_->commands().find(id);
        return cmd && (!cmd->enabled || cmd->enabled(manager_->context(window_)));
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    FilesSetup* files_ = nullptr;
    WindowId window_;
    QList<SystemNotification> notifications_;
};

QTEST_MAIN(FileDetailsTest)
#include "file_details_test.moc"
