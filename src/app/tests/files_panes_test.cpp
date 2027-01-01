// SPDX-License-Identifier: MIT
// Two-pane file browsing, folder comparison, and live sync. Nothing here may
// copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include "compare_page.hpp"

#include <QDir>
#include <QFile>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesPanesTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    void twoFoldersBesideEachOther()
    {
        const TabId tab = ws_.showServer();
        ws_.page(tab)->setPlace(0, LocalPlace::localId);
        ws_.page(tab)->left()->open(LocalFiles::path(ws_.filePath(u"here"_s)));
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        ws_.page(tab)->setPlace(1, u"box"_s);
        ws_.answer(); // Nothing is connected to it any more.
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesRight"_s));
        QTRY_COMPARE(ws_.page(tab)->right()->rowCount(), 2);
        ws_.page(tab)->setActive(0);
        QTRY_COMPARE(ws_.rows(tab), 1);
        ws_.page(tab)->left()->select(0, 0);
        QVERIFY(ws_.manager().execute(u"files.copyToOther"_s));
        QTRY_COMPARE(ws_.read(u"server/b.txt"_s), "from here");

        // Comes back as it was.
        const QVariantMap state = ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state;
        const TabId again = ws_.manager().addTab(ws_.windowId(), {u"Files"_s, u"files"_s, state});
        QTRY_COMPARE(ws_.page(again)->right()->address(), u"/"_s);
        QCOMPARE(ws_.page(again)->left()->folder(), ws_.page(tab)->left()->folder());
    }

    // The side that stays brings its own filter along.
    void oneOfTwoFoldersKeepsItsFilter()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        ws_.page(tab)->left()->setFilter(u"left"_s);
        ws_.page(tab)->right()->setFilter(u"right"_s);
        ws_.page(tab)->setActive(1);
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        QCOMPARE(ws_.page(tab)->left()->filter(), u"right"_s);
        QTRY_COMPARE(itemNamed(ws_.content(tab), u"FilesFilter"_s)->property("text").toString(), u"right"_s);
    }

    // It is not to be done to this computer instead.
    void comparesNothingWhenASessionIsGone()
    {
        const QString here = LocalFiles::path(ws_.filePath(u"here"_s)).encoded();
        const TabId tab = ws_.manager().addTab(ws_.manager().context().window, {u"Comparison"_s, ComparePage::contentType,
            {{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, here}, {u"rightPlace"_s, SessionCatalog::reference(u"gone"_s)}, {u"rightFolder"_s, here}}});
        auto* comparison = ws_.content(tab)->property("comparison").value<ComparePage*>();
        QVERIFY(comparison);
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"CompareStart"_s)->width() > 0);
        ws_.click(tab, u"CompareStart"_s);
        QTRY_VERIFY(comparison->message().contains(u"session"_s));
        QCOMPARE(comparison->rowCount(), 0);
    }

    void comparesFoldersAndKeepsThemAlike()
    {
        const TabId files = ws_.showServer();
        ws_.page(files)->setPlace(0, LocalPlace::localId);
        ws_.page(files)->left()->open(LocalFiles::path(ws_.filePath(u"here"_s)));
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        ws_.page(files)->setPlace(1, u"box"_s);
        ws_.answer();
        QTRY_COMPARE(ws_.page(files)->right()->rowCount(), 2);
        QVERIFY(ws_.manager().execute(u"files.compare"_s));
        const TabId tab = ws_.manager().context().tab;
        QVERIFY(tab != files);
        auto* comparison = ws_.content(tab)->property("comparison").value<ComparePage*>();
        QVERIFY(comparison);
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"CompareStart"_s)->width() > 0);
        ws_.click(tab, u"CompareRemoveExtra"_s);
        ws_.click(tab, u"CompareStart"_s);
        QTRY_COMPARE(comparison->rowCount(), 3); // a.txt, b.txt, docs
        comparison->change(0); // Leaves a.txt as it is.
        QCOMPARE(comparison->chosen(), 2);
        ws_.click(tab, u"CompareApply"_s);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"SyncDialog"_s)) && question->activeFocusItem()); // docs goes.
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(ws_.read(u"server/b.txt"_s), "from here");
        QTRY_VERIFY(!QFile::exists(ws_.filePath(u"server/docs"_s)));
        QCOMPARE(ws_.read(u"server/a.txt"_s), "from the server");

        ws_.click(tab, u"CompareRemoveExtra"_s);
        ws_.click(tab, u"CompareKeep"_s);
        QTRY_VERIFY((question = FilesWorkspace::dialog(u"SyncDialog"_s)) && question->activeFocusItem());
        QVERIFY(!comparison->keeping());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(comparison->keeping());
        ws_.put(u"here/later.txt"_s, "later");
        QTRY_COMPARE(ws_.read(u"server/later.txt"_s), "later");
    }

    // Prevents two-pane divider dragging, clamping, reset, state persistence, sync browsing and inline diff from regressing.
    void twoPanesDividerDragsResetsAndCommandsWork()
    {
        QVERIFY(QDir(ws_.path()).mkpath(u"left/shared"_s));
        QVERIFY(QDir(ws_.path()).mkpath(u"left/onlyLeftDir"_s));
        QVERIFY(QDir(ws_.path()).mkpath(u"right/shared"_s));
        ws_.put(u"left/same.txt"_s, "same");
        ws_.put(u"right/same.txt"_s, "same");
        ws_.put(u"left/diff.txt"_s, "a");
        ws_.put(u"right/diff.txt"_s, "abcd");
        ws_.put(u"left/only-left.txt"_s, "left");
        ws_.put(u"right/only-right.txt"_s, "right");
        ws_.put(u"left/shared/sub-only.txt"_s, "inside");

        const TabId tab = ws_.show(LocalPlace::localId, u"left"_s);
        QTRY_VERIFY(ws_.file(tab, u"same.txt"_s));

        // Two-pane commands are disabled in single-pane mode.
        QVERIFY(!ws_.manager().execute(u"files.swapSides"_s));
        QVERIFY(!ws_.manager().execute(u"files.selectDifferent"_s));

        // Open second pane and point it at "right".
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesRight"_s));
        ws_.page(tab)->right()->open(LocalFiles::path(ws_.filePath(u"right"_s)));
        QTRY_VERIFY(ws_.page(tab)->right()->rowCount() == 4 && !ws_.page(tab)->right()->busy());

        // Dragging the divider updates splitRatio, clamps to usable width, persists, and double-click resets to 0.5.
        QQuickItem* divider = nullptr;
        QTRY_VERIFY((divider = itemNamed(ws_.content(tab), u"FilesDivider"_s)) && divider->isVisible());
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()) && QQuickTest::qWaitForPolish(ws_.window()));
        const QPoint startPos = divider->mapToScene(divider->boundingRect().center()).toPoint();
        const QPoint draggedPos(startPos.x() - 120, startPos.y());
        QTest::mousePress(ws_.window(), Qt::LeftButton, {}, startPos);
        QTest::mouseMove(ws_.window(), (startPos + draggedPos) / 2);
        QTest::mouseMove(ws_.window(), draggedPos);
        QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, draggedPos);
        QTRY_VERIFY(ws_.page(tab)->splitRatio() < 0.45);
        QVERIFY(itemNamed(ws_.content(tab), u"FilesLeft"_s)->width() >= 199);
        QVERIFY(itemNamed(ws_.content(tab), u"FilesRight"_s)->width() >= 199);
        const QVariantMap savedState = ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state;
        QVERIFY(savedState.value(u"splitRatio"_s).toDouble() < 0.45);

        QVERIFY(QQuickTest::qWaitForPolish(ws_.window()));
        const QPoint resetPos = divider->mapToScene(divider->boundingRect().center()).toPoint();
        QTest::mouseDClick(ws_.window(), Qt::LeftButton, {}, resetPos);
        QTRY_COMPARE(ws_.page(tab)->splitRatio(), 0.5);

        // Select different files selects unique and conflicting items on both sides without opening ComparePage or entering subdirs.
        const int tabsBefore = int(ws_.manager().model().tabs().size());
        QVERIFY(ws_.manager().execute(u"files.selectDifferent"_s));
        QTRY_COMPARE(ws_.page(tab)->left()->selectedCount(), 3); // diff.txt + only-left.txt + onlyLeftDir
        QTRY_COMPARE(ws_.page(tab)->right()->selectedCount(), 2); // diff.txt + only-right.txt
        QCOMPARE(int(ws_.manager().model().tabs().size()), tabsBefore);

        // Synchronized browsing follows matching folders; a missing folder on the other side shows an error without turning sync off, and going back recovers.
        QVERIFY(ws_.manager().execute(u"files.syncBrowsing"_s));
        QVERIFY(ws_.page(tab)->syncBrowsing());
        ws_.page(tab)->left()->open(LocalFiles::path(ws_.filePath(u"left/shared"_s)));
        QTRY_COMPARE(ws_.page(tab)->right()->folder(), LocalFiles::path(ws_.filePath(u"right/shared"_s)));
        ws_.page(tab)->left()->up();
        QTRY_COMPARE(ws_.page(tab)->right()->folder(), LocalFiles::path(ws_.filePath(u"right"_s)));
        ws_.page(tab)->left()->open(LocalFiles::path(ws_.filePath(u"left/onlyLeftDir"_s)));
        QTRY_COMPARE(ws_.page(tab)->right()->folder(), LocalFiles::path(ws_.filePath(u"right/onlyLeftDir"_s)));
        QTRY_VERIFY(!ws_.page(tab)->right()->problem().isEmpty());
        QVERIFY(ws_.page(tab)->syncBrowsing());
        ws_.page(tab)->left()->up();
        QTRY_COMPARE(ws_.page(tab)->right()->folder(), LocalFiles::path(ws_.filePath(u"right"_s)));
        QTRY_VERIFY(ws_.page(tab)->right()->problem().isEmpty() && !ws_.page(tab)->right()->busy());
        QVERIFY(ws_.page(tab)->syncBrowsing());

        // Verify openInOther, swapSides and openOtherFolder.
        QTRY_VERIFY(!ws_.page(tab)->left()->busy() && ws_.file(tab, u"shared"_s));
        ws_.page(tab)->setActive(0);
        ws_.page(tab)->left()->select(ws_.row(tab, u"shared"_s), FileBrowser::Only);
        QVERIFY(ws_.manager().execute(u"files.openInOther"_s));
        QTRY_COMPARE(ws_.page(tab)->right()->folder(), LocalFiles::path(ws_.filePath(u"left/shared"_s)));
        QVERIFY(!ws_.page(tab)->syncBrowsing());

        const FilePath beforeLeft = ws_.page(tab)->left()->folder();
        const FilePath beforeRight = ws_.page(tab)->right()->folder();
        QVERIFY(ws_.manager().execute(u"files.swapSides"_s));
        QCOMPARE(ws_.page(tab)->left()->folder(), beforeRight);
        QCOMPARE(ws_.page(tab)->right()->folder(), beforeLeft);

        QVERIFY(ws_.manager().execute(u"files.openOtherFolder"_s));
        QTRY_COMPARE(ws_.page(tab)->left()->folder(), beforeLeft);
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesPanesTest)
#include "files_panes_test.moc"
