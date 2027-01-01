// SPDX-License-Identifier: MIT
// View modes, columns, sorting, path bar scrolling, and inline rename on
// FilesPage. Nothing here may copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include <QDir>
#include <QSignalSpy>
#include <QWheelEvent>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesViewTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    void renamesInPlaceValidatesCancelsBlursAndSurvivesRefresh()
    {
        QCOMPARE(FilesPage::renameSelectionEnd(u"archive.tar.gz"_s, false), 11);
        QCOMPARE(FilesPage::renameSelectionEnd(u"Makefile"_s, false), 8);
        QCOMPARE(FilesPage::renameSelectionEnd(u".bashrc"_s, false), 7);
        QCOMPARE(FilesPage::renameSelectionEnd(u"folder.d"_s, true), 8);

        ws_.put(u"here/other.txt"_s, "other");
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s) && ws_.file(tab, u"other.txt"_s));
        ws_.page(tab)->left()->select(ws_.row(tab, u"b.txt"_s), 0);
        QTest::keyClick(ws_.window(), Qt::Key_F2);
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = itemNamed(ws_.content(tab), u"FilesRenameField"_s)) && field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), u"b"_s);

        // Duplicate name keeps the editor open and explains why, also when the other is not shown.
        ws_.page(tab)->left()->setFilter(u"b.txt"_s);
        QTRY_COMPARE(ws_.page(tab)->left()->rowCount(), 1);
        type(ws_.window(), u"other"_s);
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QVERIFY(field->isVisible());
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesRenameError"_s)->isVisible());

        // Escape cancels without renaming and returns focus to the list.
        QTest::keyClick(ws_.window(), Qt::Key_Escape);
        QTRY_VERIFY(!field->isVisible());
        QVERIFY(ws_.file(tab, u"b.txt"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesList"_s)->hasActiveFocus());
        ws_.page(tab)->left()->setFilter({});

        // Refreshing the folder mid-rename does not interrupt editing; blur commits it.
        QTest::keyClick(ws_.window(), Qt::Key_F2);
        QTRY_VERIFY(field->isVisible() && field->hasActiveFocus());
        type(ws_.window(), u"renamed"_s);
        QSignalSpy reset(ws_.page(tab)->left(), &QAbstractItemModel::modelReset);
        ws_.page(tab)->left()->refresh();
        QTRY_VERIFY(reset.size() >= 1 && !ws_.page(tab)->left()->busy());
        QVERIFY(field->isVisible());
        QVERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), u"renamed.txt"_s);

        itemNamed(ws_.content(tab), u"FilesFilter"_s)->forceActiveFocus();
        QTRY_VERIFY(!field->isVisible());
        QTRY_VERIFY(ws_.file(tab, u"renamed.txt"_s));
        QCOMPARE(ws_.read(u"here/renamed.txt"_s), "from here");
    }

    void switchesViewsPerSideAndRemembersLastChoice()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        QCOMPARE(ws_.page(tab)->leftView(), u"details"_s);
        QVERIFY(itemNamed(ws_.content(tab), u"FilesTable"_s)->isVisible());
        QVERIFY(!itemNamed(ws_.content(tab), u"FilesGrid"_s)->isVisible());

        QVERIFY(ws_.manager().execute(u"files.viewLargeIcons"_s));
        QCOMPARE(ws_.page(tab)->leftView(), u"largeIcons"_s);
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesGrid"_s)->isVisible());
        QVERIFY(!itemNamed(ws_.content(tab), u"FilesTable"_s)->isVisible());

        QVERIFY(ws_.manager().execute(u"files.nextView"_s));
        QCOMPARE(ws_.page(tab)->leftView(), u"smallIcons"_s);
        QVERIFY(ws_.manager().execute(u"files.viewThumbnails"_s));
        QCOMPARE(ws_.page(tab)->leftView(), u"thumbnails"_s);

        // Each side has its own, which is kept with the pane.
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesRight"_s));
        ws_.page(tab)->setActive(1);
        QVERIFY(ws_.manager().execute(u"files.viewList"_s));
        QCOMPARE(ws_.page(tab)->leftView(), u"thumbnails"_s);
        QCOMPARE(ws_.page(tab)->rightView(), u"list"_s);

        const QVariantMap state = ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state;
        const TabId again = ws_.manager().addTab(ws_.windowId(), {u"Files"_s, u"files"_s, state});
        QTRY_VERIFY(ws_.content(again));
        QCOMPARE(ws_.page(again)->leftView(), u"thumbnails"_s);
        QCOMPARE(ws_.page(again)->rightView(), u"list"_s);

        // A brand-new files page starts in the last chosen view.
        const TabId fresh = ws_.show(LocalPlace::localId, u"here"_s);
        QCOMPARE(ws_.page(fresh)->leftView(), u"list"_s);
    }

    void sharesColumnChoicesAcrossPagesAndRestarts()
    {
        const TabId first = ws_.show(LocalPlace::localId, u"here"_s);
        const TabId second = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(itemNamed(ws_.content(first), u"TableHeading/size"_s));
        QTRY_VERIFY(itemNamed(ws_.content(second), u"TableHeading/size"_s));

        ws_.page(first)->setColumns({
            QVariantMap{{u"role"_s, u"modified"_s}, {u"shown"_s, true}, {u"width"_s, 170}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 220}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, false}, {u"width"_s, 90}},
        });
        // Name stays first and shown; Size is hidden in both tabs.
        QTRY_VERIFY(!itemNamed(ws_.content(second), u"TableHeading/size"_s));
        QVERIFY(itemNamed(ws_.content(second), u"TableHeading/name"_s));
        QVERIFY(QQuickTest::qWaitForPolish(ws_.window()));
        QVERIFY(itemNamed(ws_.content(second), u"TableHeading/name"_s)->x() < itemNamed(ws_.content(second), u"TableHeading/modified"_s)->x());
        QVERIFY(ws_.manager().activateTab(first));
        QTRY_VERIFY(!itemNamed(ws_.content(first), u"TableHeading/size"_s));

        // Persists across restart.
        ws_.end();
        ws_.start();
        const TabId after = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(itemNamed(ws_.content(after), u"TableHeading/modified"_s));
        QVERIFY(!itemNamed(ws_.content(after), u"TableHeading/size"_s));
        QVERIFY(QQuickTest::qWaitForPolish(ws_.window()));
        QVERIFY(itemNamed(ws_.content(after), u"TableHeading/name"_s)->x() < itemNamed(ws_.content(after), u"TableHeading/modified"_s)->x());
    }

    // Widening Name keeps the other columns at their widths, pushes them right,
    // and enables horizontal scrolling once total width exceeds the viewport.
    void aNarrowNameLeavesTheOtherColumns()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        auto* view = ws_.content(tab);
        auto* table = itemNamed(view, u"FilesTable"_s);
        QQuickItem* line = nullptr;
        QTRY_VERIFY((line = itemNamed(view, u"TableLine/size"_s)));
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()) && QQuickTest::qWaitForPolish(ws_.window()));
        const auto* name = itemNamed(view, u"TableHeading/name"_s);
        const auto* size = itemNamed(view, u"TableHeading/size"_s);
        const auto* modified = itemNamed(view, u"TableHeading/modified"_s);
        QVERIFY(table && name && size && modified);
        const double nameBefore = name->width();
        const double sizeBefore = size->width();
        const double modifiedBefore = modified->width();
        const QPoint from = line->mapToScene(line->boundingRect().center()).toPoint();
        const QPoint to(from.x() + 60, from.y());
        QTest::mousePress(ws_.window(), Qt::LeftButton, {}, from);
        QTest::mouseMove(ws_.window(), (from + to) / 2);
        QTest::mouseMove(ws_.window(), to);
        QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, to);
        QTRY_VERIFY(name->width() > nameBefore);
        QCOMPARE(size->width(), sizeBefore);
        QCOMPARE(modified->width(), modifiedBefore);
        QVERIFY(table->property("contentWidth").toDouble() > table->width());
    }

    // Prevents the four new columns from showing by default or files.sizeFormat from failing to update sizes live.
    void detailsColumnsToggleAndSizeFormatUpdatesLive()
    {
        ws_.put(u"here/big.bin"_s, QByteArray(1536, 'a'));
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"big.bin"_s));

        // New columns are off by default.
        QVERIFY(!itemNamed(ws_.content(tab), u"TableHeading/type"_s));
        QVERIFY(!itemNamed(ws_.content(tab), u"TableHeading/extension"_s));
        QVERIFY(!itemNamed(ws_.content(tab), u"TableHeading/group"_s));
        QVERIFY(!itemNamed(ws_.content(tab), u"TableHeading/linkTarget"_s));

        // Enabling Type and Extension displays their headers and lets them sort.
        ws_.page(tab)->setColumns({
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, true}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, true}, {u"width"_s, 80}},
            QVariantMap{{u"role"_s, u"type"_s}, {u"shown"_s, true}, {u"width"_s, 130}},
            QVariantMap{{u"role"_s, u"extension"_s}, {u"shown"_s, true}, {u"width"_s, 80}},
        });
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"TableHeading/type"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"TableHeading/extension"_s));
        ws_.page(tab)->sortByRole(0, u"extension"_s);
        QCOMPARE(ws_.page(tab)->left()->sortedBy(), int(FileBrowser::Extension));

        // Switching files.sizeFormat updates sizeText() and toolbar subtitle live.
        QSignalSpy formatSpy(ws_.page(tab), &FilesPage::sizeFormatChanged);
        QVERIFY(ws_.manager().settings().setValue(u"files.sizeFormat"_s, u"kb"_s));
        QTRY_VERIFY(formatSpy.size() >= 1);
        QCOMPARE(ws_.page(tab)->sizeText(0), u"0 KB"_s);
        QCOMPARE(ws_.page(tab)->sizeText(1), u"1 KB"_s);
        QCOMPARE(ws_.page(tab)->sizeText(1024), u"1 KB"_s);
        QCOMPARE(ws_.page(tab)->sizeText(1536), u"2 KB"_s);
        QQuickItem* toolbar = itemNamed(ws_.content(tab), u"FilesToolbar"_s);
        QVERIFY(toolbar);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"2 KB"_s));

        // Selecting a file switches the subtitle to the selected count and size; filtering appends hidden count.
        ws_.page(tab)->left()->select(ws_.row(tab, u"b.txt"_s), FileBrowser::Only);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"1 selected"_s));
        ws_.page(tab)->left()->selectNone();
        ws_.page(tab)->left()->setFilter(u"big"_s);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"1 hidden"_s));
        ws_.page(tab)->left()->setFilter({});

        QVERIFY(ws_.manager().settings().setValue(u"files.sizeFormat"_s, u"bytes"_s));
        QVERIFY(ws_.page(tab)->sizeText(0).startsWith(u"0 "));
        QVERIFY(ws_.page(tab)->sizeText(1536).endsWith(u" B"_s));
    }

    // Prevents FilesPage sort persistence from dropping across restarts and prevents
    // long path bars from eliding or failing to scroll horizontally from the right end.
    void remembersSortAcrossRestartsAndScrollsLongPathBar()
    {
        const QString deep = u"here/very_long_segment_alpha/very_long_segment_beta/very_long_segment_gamma/very_long_segment_delta/leaf_folder"_s;
        QVERIFY(QDir(ws_.path()).mkpath(deep));
        ws_.put(deep + u"/small.txt"_s, "1");
        ws_.put(deep + u"/large.txt"_s, QByteArray(2048, 'x'));

        ws_.manager().resizeWindow(ws_.windowId(), QSize(480, 600));
        const TabId tab = ws_.show(LocalPlace::localId, deep);
        QTRY_VERIFY(ws_.file(tab, u"large.txt"_s));

        // Long path bar overflows, defaults to the far right (leaf visible), and scrolls left on wheel.
        QQuickItem* pathBar = nullptr;
        QTRY_VERIFY((pathBar = itemNamed(ws_.content(tab), u"FilesPath"_s)) && pathBar->property("contentWidth").toDouble() > pathBar->width());
        QTRY_VERIFY(pathBar->property("contentX").toDouble() > 0);
        QQuickItem* leaf = itemNamed(pathBar, u"FilesFolder/leaf_folder"_s);
        QVERIFY(leaf);
        QCOMPARE(leaf->property("text").toString(), u"leaf_folder"_s);
        const double atEndX = pathBar->property("contentX").toDouble();
        const QPointF barCenter = pathBar->mapToScene({pathBar->width() / 2, pathBar->height() / 2});
        QWheelEvent wheel(barCenter, ws_.window()->mapToGlobal(barCenter.toPoint()), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(ws_.window(), &wheel);
        QTRY_VERIFY(pathBar->property("contentX").toDouble() < atEndX);

        // Sorting by Size (descending first) persists across restarts.
        ws_.page(tab)->sortByRole(0, u"size"_s);
        QCOMPARE(ws_.page(tab)->left()->sortedBy(), int(FileBrowser::Size));
        QVERIFY(ws_.page(tab)->left()->descending());
        ws_.end();
        ws_.start();
        const TabId after = ws_.show(LocalPlace::localId, deep);
        QTRY_VERIFY(ws_.file(after, u"large.txt"_s));
        QCOMPARE(ws_.page(after)->left()->sortedBy(), int(FileBrowser::Size));
        QVERIFY(ws_.page(after)->left()->descending());
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesViewTest)
#include "files_view_test.moc"
