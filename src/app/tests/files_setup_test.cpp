// SPDX-License-Identifier: MIT
// Files on a test server, transfers, and remote edits, as the user sees them.
// Nothing here may copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include "../../files/tests/folder_link.hpp"
#include "transfers_page.hpp"

#include <QDir>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesSetupTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    // All views and transfers together ask only once.
    void copiesToAServerAndBack()
    {
        const TabId tab = ws_.showServer();
        ws_.page(tab)->drop(0, ws_.row(tab, u"docs"_s), {QUrl::fromLocalFile(ws_.filePath(u"here/b.txt"_s))}, {});
        QTRY_COMPARE(ws_.read(u"server/docs/b.txt"_s), "from here");
        ws_.page(tab)->left()->select(ws_.row(tab, u"a.txt"_s), 0);
        ws_.page(tab)->downloadTo(QUrl::fromLocalFile(ws_.filePath(u"here"_s)));
        QTRY_COMPARE(ws_.read(u"here/a.txt"_s), "from the server");
        QVERIFY(!FilesWorkspace::dialog(u"SshQuestionDialog"_s));

        // Shows what has arrived without being asked to.
        ws_.page(tab)->drop(0, -1, {QUrl::fromLocalFile(ws_.filePath(u"here/b.txt"_s))}, {});
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));

        const TabId transfers = ws_.manager().addTab(ws_.windowId(), {u"Transfers"_s, u"transfers"_s, {}});
        QTRY_COMPARE(itemNamed(ws_.content(transfers), u"TransfersList"_s)->property("count").toInt(), 3);
        ws_.click(transfers, u"TransfersRemoveDone"_s);
        QTRY_COMPARE(itemNamed(ws_.content(transfers), u"TransfersList"_s)->property("count").toInt(), 0);
    }

    void asksWhatToDoWithFilesThatExist()
    {
        ws_.put(u"server/b.txt"_s, "older");
        const TabId tab = ws_.showServer();
        const auto upload = [&] { ws_.page(tab)->uploadFiles({QUrl::fromLocalFile(ws_.filePath(u"here/b.txt"_s))}); };
        upload();
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Escape); // Decides nothing.
        QTRY_VERIFY(!FilesWorkspace::dialog(u"FileExistsDialog"_s));
        QCOMPARE(ws_.read(u"server/b.txt"_s), "older");
        QTRY_COMPARE(ws_.files().transfers().list().first().state, TransferQueue::State::Paused);
        ws_.files().transfers().resume(ws_.files().transfers().list().first().id);
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(ws_.read(u"server/b.txt"_s), "from here");

        QVERIFY(ws_.manager().settings().setValue(u"files.whenExists"_s, u"keepBoth"_s));
        upload();
        QTRY_VERIFY(ws_.rows(tab) == 4);
        QVERIFY(!FilesWorkspace::dialog(u"FileExistsDialog"_s));
    }

    // What a program in a terminal asks for, which could be any folder.
    void copiesFromATerminalAskWhateverIsSet()
    {
        QVERIFY(QDir(ws_.path()).mkpath(u"here/docs"_s));
        ws_.put(u"here/docs/b.txt"_s, "older");
        QVERIFY(ws_.manager().settings().setValue(u"files.whenExists"_s, u"replace"_s));
        ws_.files().copyHere({ws_.filePath(u"here/b.txt"_s)}, ws_.filePath(u"here/docs"_s), false);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QCOMPARE(ws_.read(u"here/docs/b.txt"_s), "older");
        QTest::keyClick(question, Qt::Key_Escape);
        QTRY_VERIFY(!FilesWorkspace::dialog(u"FileExistsDialog"_s));
    }

    void deletesAndRenamesOnTheServer()
    {
        const TabId other = ws_.showServer();
        const TabId tab = ws_.show(u"box"_s, {});
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s));
        ws_.page(tab)->left()->select(ws_.row(tab, u"a.txt"_s), 0);
        QTest::keyClick(ws_.window(), Qt::Key_F2);
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = itemNamed(ws_.content(tab), u"FilesRenameField"_s)) && field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), u"a"_s);
        for (const char c : {'c', '/'})
            QTest::keyClick(ws_.window(), c);
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QVERIFY(field->isVisible()); // Invalid name stays open with an error below.
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesRenameError"_s)->isVisible());
        QTest::keyClick(ws_.window(), Qt::Key_Backspace);
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QTRY_VERIFY(!field->isVisible());
        QTRY_VERIFY(ws_.file(tab, u"c.txt"_s));
        QCOMPARE(ws_.read(u"server/c.txt"_s), "from the server");
        QTRY_VERIFY(ws_.file(other, u"c.txt"_s));

        ws_.put(u"server/docs/deep"_s, "x");
        ws_.page(tab)->left()->selectAll();
        QTest::keyClick(ws_.window(), Qt::Key_Delete);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"DeleteFilesDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(QDir(ws_.filePath(u"server"_s)).isEmpty());
        QTRY_COMPARE(ws_.rows(tab), 0);
    }

    void sendsBackWhatIsEdited()
    {
        ws_.put(u"edited"_s, "changed here");
        QVERIFY(ws_.manager().settings().setValue(u"files.editor"_s, u"cmd.exe /c copy /y "_s + QDir::toNativeSeparators(ws_.filePath(u"edited"_s))));
        const TabId tab = ws_.showServer();
        ws_.page(tab)->left()->select(ws_.row(tab, u"a.txt"_s), 0);
        QTest::keyClick(ws_.window(), Qt::Key_F4);
        QTRY_COMPARE(ws_.read(u"server/a.txt"_s), "changed here");
    }

    void showsWhereTheTerminalIs()
    {
        const TabId terminal = ws_.manager().addTab(ws_.windowId(), {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}}});
        ws_.answer();
        const PaneId pane = ws_.manager().model().panes(terminal).first();
        QVERIFY(ws_.manager().executeInContext(u"terminal.files"_s, {ws_.windowId(), ws_.manager().model().groupForTab(terminal), terminal, pane}));
        const PaneId beside = ws_.manager().context().pane;
        QVERIFY(beside != pane);
        QTRY_VERIFY(ws_.workspace().content(beside));
        FilesPage* files = FilesWorkspace::page(ws_.workspace().content(beside));
        QTRY_COMPARE(files->left()->address(), u"/docs"_s);
        ws_.manager().setPaneState(pane, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/"_s}});
        QTRY_COMPARE(files->left()->address(), u"/"_s);
        files->setPlace(0, LocalPlace::localId); // Leaves the terminal alone.
        ws_.manager().setPaneState(pane, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}});
        QCOMPARE(files->left()->placeId(), LocalPlace::localId);
        QVERIFY(files->left()->address() != u"/docs"_s);
        QVERIFY(!FilesWorkspace::dialog(u"SshQuestionDialog"_s)); // The terminal has logged in with it.
    }

    void asksNothingForAViewThatIsGone()
    {
        const TabId tab = ws_.show(u"box"_s, {});
        QTRY_VERIFY(FilesWorkspace::dialog(u"SshQuestionDialog"_s));
        QVERIFY(ws_.manager().closeTab(tab));
        QTRY_VERIFY(!FilesWorkspace::dialog(u"SshQuestionDialog"_s));
    }

    void goesOnAfterTheNextStart()
    {
        const TabId tab = ws_.showServer();
        ws_.files().transfers().pauseAll(true);
        ws_.page(tab)->uploadFiles({QUrl::fromLocalFile(ws_.filePath(u"here/b.txt"_s))});
        ws_.files().stop();
        ws_.end();
        ws_.start();
        QCOMPARE(ws_.files().transfers().list().size(), 1);
        QCOMPARE(ws_.files().transfers().list().first().state, TransferQueue::State::Paused); // Until the user wants.
        ws_.files().transfers().resume(ws_.files().transfers().list().first().id);
        ws_.answer();
        QTRY_COMPARE(ws_.read(u"server/b.txt"_s), "from here");
    }

    // Prevents a truncated transfer row from hiding its full source, destination, and status detail.
    void truncatedTransferRowShowsFullToolTip()
    {
        const QString longName = u"very_long_transfer_archive_filename_that_must_elide_in_narrow_window.tar.gz"_s;
        ws_.put(u"here/"_s + longName, "payload");
        const TabId tab = ws_.showServer();
        ws_.page(tab)->drop(0, ws_.row(tab, u"docs"_s), {QUrl::fromLocalFile(ws_.filePath(u"here/"_s + longName))}, {});
        QTRY_COMPARE(ws_.read(u"server/docs/"_s + longName), "payload");

        const TabId transfers = ws_.manager().addTab(ws_.windowId(), {u"Transfers"_s, u"transfers"_s, {}});
        QTRY_VERIFY(itemNamed(ws_.content(transfers), u"TransfersList"_s));
        ws_.manager().resizeWindow(ws_.windowId(), QSize(320, 480));
        QQuickItem* rowItem = nullptr;
        QTRY_VERIFY((rowItem = itemNamed(ws_.content(transfers), u"Transfer-"_s + longName)) && rowItem->property("truncated").toBool());
        const QString tipText = rowItem->property("tip").toString();
        QVERIFY(tipText.contains(longName));
        QVERIFY(tipText.contains(u"→"_s));
        QVERIFY(tipText.contains(u'\n'));

        QObject* tip = nullptr;
        for (auto* child : rowItem->findChildren<QObject*>(Qt::FindDirectChildrenOnly))
            if (child->inherits("QQuickToolTip")) tip = child;
        QVERIFY(tip);
        tip->setProperty("delay", 0);
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()) && QQuickTest::qWaitForPolish(ws_.window()));
        QTRY_VERIFY([&] {
            const QPoint at = rowItem->mapToScene({rowItem->width() / 3, rowItem->height() / 2}).toPoint();
            QTest::mouseMove(ws_.window(), at - QPoint(4, 0));
            QTest::mouseMove(ws_.window(), at);
            return tip->property("opened").toBool();
        }());
        QCOMPARE(tip->property("text").toString(), tipText);
    }

    // Prevents skipped directory links from disappearing from the TransfersPage detail text.
    void transfersPageListsSkippedFolderLinks()
    {
        QVERIFY(QDir(ws_.path()).mkpath(u"outside"_s));
        ws_.put(u"outside/nested.txt"_s, "outside");
        QVERIFY(QDir(ws_.path()).mkpath(u"here/pack/sub"_s));
        ws_.put(u"here/pack/ok.txt"_s, "ok");
        QVERIFY(linkFolder(ws_.filePath(u"here/pack/sub/loop"_s), ws_.filePath(u"outside"_s)));

        const TabId transfers = ws_.manager().addTab(ws_.windowId(), {u"Transfers"_s, u"transfers"_s, {}});
        auto* model = qobject_cast<TransfersPage*>(ws_.content(transfers)->property("transfers").value<QObject*>());
        QVERIFY(model);
        ws_.files().copyHere({ws_.filePath(u"here/pack"_s)}, ws_.filePath(u"server"_s), false);
        QTRY_COMPARE(ws_.files().transfers().list().size(), 1);
        QTRY_COMPARE(ws_.files().transfers().list().first().state, TransferQueue::State::Done);
        QTRY_COMPARE(model->rowCount(), 1);
        const auto roles = model->roleNames();
        const int detailRole = roles.key("detail");
        QTRY_VERIFY(model->data(model->index(0), detailRole).toString().contains(u"sub/loop"_s));
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesSetupTest)
#include "files_setup_test.moc"
