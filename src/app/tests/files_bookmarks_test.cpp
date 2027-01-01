// SPDX-License-Identifier: MIT
// Bookmarks, smart path paste, and selection mask commands on FilesPage.
// Nothing here may copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include "../../files/file_bookmarks.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QKeyEvent>
#include <QMimeData>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

// Intercepts QDesktopServices::openUrl("file://...") so Explorer never opens during tests.
class FileUrlCatcher final : public QObject {
    Q_OBJECT

public:
    explicit FileUrlCatcher(QList<QUrl>& opened) : opened_(opened)
    {
        QDesktopServices::setUrlHandler(u"file"_s, this, "take");
    }
    ~FileUrlCatcher() override
    {
        QDesktopServices::unsetUrlHandler(u"file"_s);
    }

public slots:
    void take(const QUrl& url) { opened_ << url; }

private:
    QList<QUrl>& opened_;
};

class FilesBookmarksTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    // Prevents selection commands, mask validation/history, and keypad-only shortcuts from breaking or clashing with typing.
    void selectionCommandsValidateMasksRememberHistoryAndUseKeypadKeys()
    {
        ws_.put(u"here/app.log"_s, "1111");
        ws_.put(u"here/err.log"_s, "2222");
        ws_.put(u"here/notes.txt"_s, "3333");
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_COMPARE(ws_.rows(tab), 4);

        // Main-keyboard '+' must not trigger the keypad-only select-matching dialog.
        QKeyEvent mainPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::ShiftModifier, u"+"_s);
        QCoreApplication::sendEvent(ws_.window(), &mainPlus);
        QVERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));

        // Keypad '+' opens SelectMaskDialog; an invalid mask explains the error and blocks accepting.
        QKeyEvent numPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::KeypadModifier, u"+"_s);
        QCoreApplication::sendEvent(ws_.window(), &numPlus);
        QQuickWindow* maskDialog = nullptr;
        QTRY_VERIFY((maskDialog = FilesWorkspace::dialog(u"SelectMaskDialog"_s)) && maskDialog->activeFocusItem());
        QTest::keyClick(maskDialog, Qt::Key_A, Qt::ControlModifier);
        type(maskDialog, u">bad"_s);
        QTRY_VERIFY(!itemNamed(maskDialog->contentItem(), u"DialogProblem"_s)->property("text").toString().isEmpty());
        QVERIFY(!itemNamed(maskDialog->contentItem(), u"DialogAccept"_s)->isEnabled());

        // Fixing the mask selects matching files and remembers the mask across restarts.
        QTest::keyClick(maskDialog, Qt::Key_A, Qt::ControlModifier);
        type(maskDialog, u"*.log"_s);
        QTRY_VERIFY(itemNamed(maskDialog->contentItem(), u"DialogAccept"_s)->isEnabled());
        QTest::keyClick(maskDialog, Qt::Key_Return);
        QTRY_VERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 2);
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()));

        // Keypad '*' inverts selection; Ctrl+Shift+S restores the previous selection.
        QKeyEvent numStar(QEvent::KeyPress, Qt::Key_Asterisk, Qt::KeypadModifier, u"*"_s);
        QCoreApplication::sendEvent(ws_.window(), &numStar);
        QTRY_COMPARE(ws_.page(tab)->left()->selectedCount(), 2); // b.txt + notes.txt
        QVERIFY(ws_.manager().execute(u"files.selectNone"_s));
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 0);
        QTest::keyClick(ws_.window(), Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(ws_.page(tab)->left()->selectedCount(), 2);

        // Alt+Num+ selects all files with the same extension as the current item.
        ws_.page(tab)->left()->select(ws_.row(tab, u"app.log"_s), FileBrowser::Only);
        QKeyEvent altNumPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::AltModifier | Qt::KeypadModifier, u"+"_s);
        QCoreApplication::sendEvent(ws_.window(), &altNumPlus);
        QTRY_COMPARE(ws_.page(tab)->left()->selectedCount(), 2);

        // Ins toggles the current row and advances focus to the next row.
        ws_.page(tab)->left()->selectNone();
        ws_.page(tab)->left()->select(0, FileBrowser::Only);
        QTest::keyClick(ws_.window(), Qt::Key_Insert);
        QTRY_COMPARE(ws_.page(tab)->left()->current(), 1);
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 0);
        QTest::keyClick(ws_.window(), Qt::Key_Insert);
        QTRY_COMPARE(ws_.page(tab)->left()->current(), 2);
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 1);

        // Recent mask persists after restart.
        ws_.end();
        ws_.start();
        const TabId again = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_COMPARE(ws_.rows(again), 4);
        QVERIFY(ws_.manager().execute(u"files.selectMatching"_s));
        QTRY_VERIFY((maskDialog = FilesWorkspace::dialog(u"SelectMaskDialog"_s)) && maskDialog->activeFocusItem());
        QCOMPARE(itemNamed(maskDialog->contentItem(), u"mask"_s)->property("text").toString(), u"*.log"_s);
        QTest::keyClick(maskDialog, Qt::Key_Escape);
        QTRY_VERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));
    }

    // Prevents home/root/Explorer navigation, smart path pasting, and grouped/paired bookmarks from regressing.
    void navigationPastePathAndGroupedPairedBookmarks()
    {
        QList<QUrl> opened;
        FileUrlCatcher catcher(opened);

        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));

        // Open in File Explorer opens the local folder via QDesktopServices without spawning Explorer.
        QVERIFY(ws_.manager().execute(u"files.openInExplorer"_s));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(LocalFiles::path(opened.first().toLocalFile()), LocalFiles::path(ws_.filePath(u"here"_s)));

        // Smart paste: single-line path jumps (and selects a file); multi-line, plain words, URLs and relative paths are ignored.
        QMimeData folderMime;
        folderMime.setText(QDir::toNativeSeparators(ws_.filePath(u"server"_s)));
        ws_.page(tab)->pasteMime(&folderMime);
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s));

        QMimeData fileMime;
        fileMime.setText(u"\""_s + QDir::toNativeSeparators(ws_.filePath(u"here/b.txt"_s)) + u"\""_s);
        ws_.page(tab)->pasteMime(&fileMime);
        QTRY_COMPARE(ws_.page(tab)->left()->folder(), LocalFiles::path(ws_.filePath(u"here"_s)));
        QTRY_COMPARE(ws_.page(tab)->left()->selectedCount(), 1);
        QCOMPARE(ws_.page(tab)->left()->selected().first().name, QByteArray("b.txt"));

        for (const QString& ignored : {ws_.filePath(u"server"_s) + u"\nsecond line"_s, u"hello world"_s, u"https://example.com/a"_s, u"server/a.txt"_s}) {
            QMimeData data;
            data.setText(ignored);
            ws_.page(tab)->pasteMime(&data);
            QCOMPARE(ws_.page(tab)->left()->folder(), LocalFiles::path(ws_.filePath(u"here"_s)));
        }

        // Root navigation goes to drive root (on Windows, then to "/") or "/".
        QVERIFY(ws_.manager().execute(u"files.goRoot"_s));
        QTRY_VERIFY(ws_.page(tab)->left()->folder() != LocalFiles::path(ws_.filePath(u"here"_s)));
#ifdef Q_OS_WIN
        QVERIFY(ws_.manager().execute(u"files.goRoot"_s));
        QTRY_COMPARE(ws_.page(tab)->left()->folder(), FilePath{"/"});
#endif

        // Home navigation goes to the user's home folder.
        QVERIFY(ws_.manager().execute(u"files.goHome"_s));
        QTRY_COMPARE(ws_.page(tab)->left()->folder(), LocalFiles::path(QDir::homePath()));

        // Paired bookmark: in dual-pane mode, AddBookmarkDialog asks single vs both, opening restores dual-pane, and repeating Ctrl+D removes it.
        ws_.page(tab)->left()->open(LocalFiles::path(ws_.filePath(u"here"_s)));
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        QTRY_VERIFY(ws_.page(tab)->right());
        ws_.page(tab)->right()->open(LocalFiles::path(ws_.filePath(u"server"_s)));
        QTRY_VERIFY(!ws_.page(tab)->left()->busy() && !ws_.page(tab)->right()->busy());

        QVERIFY(ws_.manager().execute(u"files.bookmark"_s));
        QQuickWindow* addDialog = nullptr;
        QTRY_VERIFY((addDialog = FilesWorkspace::dialog(u"AddBookmarkDialog"_s)) && addDialog->activeFocusItem());
        QTest::keyClick(addDialog, Qt::Key_A, Qt::ControlModifier);
        type(addDialog, u"Work/Pair"_s);
        // Pick "Both folders" via the dialog's ComboBox.
        QQuickItem* scopeBox = itemNamed(addDialog->contentItem(), u"scope"_s);
        QVERIFY(scopeBox);
        QVERIFY(QMetaObject::invokeMethod(scopeBox, "activated", Q_ARG(int, 1)));
        QTest::keyClick(addDialog, Qt::Key_Return);
        QTRY_VERIFY(!FilesWorkspace::dialog(u"AddBookmarkDialog"_s));

        // Open a fresh single-pane tab and restore the paired bookmark from BookmarkPicker.
        const TabId fresh = ws_.show(LocalPlace::localId, u"server"_s);
        QVERIFY(!ws_.page(fresh)->right());
        QVERIFY(ws_.manager().execute(u"files.bookmarks"_s));
        QQuickWindow* list = nullptr;
        QTRY_VERIFY((list = picker(u"BookmarkPicker"_s)));
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_VERIFY(ws_.page(fresh)->right());
        QTRY_COMPARE(ws_.page(fresh)->left()->folder(), LocalFiles::path(ws_.filePath(u"here"_s)));
        QTRY_COMPARE(ws_.page(fresh)->right()->folder(), LocalFiles::path(ws_.filePath(u"server"_s)));

        // Triggering files.bookmark again on the bookmarked pair removes it directly without opening a dialog.
        QVERIFY(ws_.manager().execute(u"files.bookmark"_s));
        QVERIFY(!FilesWorkspace::dialog(u"AddBookmarkDialog"_s));
        QVERIFY(ws_.manager().settings().value(u"files.bookmarks"_s).toArray().isEmpty());

        // Open in File Explorer is unavailable on a remote server.
        const TabId remote = ws_.showServer();
        Q_UNUSED(remote);
        QVERIFY(!ws_.manager().execute(u"files.openInExplorer"_s));
    }

    void bookmarkAndMaskCommandsAcceptArgumentsWithoutDialogs()
    {
        ws_.put(u"here/a.txt"_s, "one");
        ws_.put(u"here/b.log"_s, "two");
        ws_.put(u"here/c.log"_s, "three");
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s) && ws_.file(tab, u"b.log"_s) && ws_.file(tab, u"c.log"_s));

        // files.selectMatching / files.unselectMatching reject invalid masks and apply valid ones without SelectMaskDialog.
        for (const QVariant& bad : {QVariant(QString()), QVariant(u"*.txt|*.log|*.md"_s), QVariant(42)}) {
            QVERIFY(!ws_.manager().execute(u"files.selectMatching"_s, {{u"mask"_s, bad}}));
            QVERIFY(!ws_.manager().execute(u"files.unselectMatching"_s, {{u"mask"_s, bad}}));
        }
        QVERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 0);

        QVERIFY(ws_.manager().execute(u"files.selectMatching"_s, {{u"mask"_s, u"*.log"_s}}));
        QVERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 2);

        QVERIFY(ws_.manager().execute(u"files.unselectMatching"_s, {{u"mask"_s, u"b.*"_s}}));
        QVERIFY(!FilesWorkspace::dialog(u"SelectMaskDialog"_s));
        QCOMPARE(ws_.page(tab)->left()->selectedCount(), 1);
        QCOMPARE(ws_.page(tab)->left()->selectedPaths().first().name(), "c.log"_ba);

        // files.bookmarks opens single and paired bookmarks by name without BookmarkPicker and rejects unknown names.
        const FilePath herePath = LocalFiles::path(ws_.filePath(u"here"_s));
        const FilePath serverPath = LocalFiles::path(ws_.filePath(u"server"_s));
        const QList<FileBookmark> saved{
            {.name = u"HereOnly"_s, .place = LocalPlace::localId, .folder = herePath},
            {.name = u"Work/Pair"_s, .place = LocalPlace::localId, .folder = herePath, .otherPlace = LocalPlace::localId, .otherFolder = serverPath},
        };
        QVERIFY(ws_.manager().settings().setValue(u"files.bookmarks"_s, FileBookmark::toJson(saved)));

        const TabId fresh = ws_.show(LocalPlace::localId, u"server"_s);
        QVERIFY(!ws_.page(fresh)->right());
        for (const QVariant& bad : {QVariant(u"NoSuch"_s), QVariant(QString()), QVariant(7)})
            QVERIFY(!ws_.manager().execute(u"files.bookmarks"_s, {{u"bookmark"_s, bad}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QCOMPARE(ws_.page(fresh)->left()->folder(), serverPath);

        QVERIFY(ws_.manager().execute(u"files.bookmarks"_s, {{u"bookmark"_s, u"HereOnly"_s}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QTRY_COMPARE(ws_.page(fresh)->left()->folder(), herePath);
        QVERIFY(!ws_.page(fresh)->right());

        QVERIFY(ws_.manager().execute(u"files.bookmarks"_s, {{u"bookmark"_s, u"Work/Pair"_s}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QTRY_VERIFY(ws_.page(fresh)->right());
        QTRY_COMPARE(ws_.page(fresh)->left()->folder(), herePath);
        QTRY_COMPARE(ws_.page(fresh)->right()->folder(), serverPath);
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesBookmarksTest)
#include "files_bookmarks_test.moc"
