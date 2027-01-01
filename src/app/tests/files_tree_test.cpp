// SPDX-License-Identifier: MIT
// Folder tree sidebar and divider drag cancellation on FilesPage. Nothing here
// may copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include <QDir>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesTreeTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    // Prevents the folder tree from starting open, failing to persist/collapse when narrow, or breaking click/key/drop navigation.
    void directoryTreeFollowsNavigatesCollapsesWhenNarrowAndTakesDrops()
    {
        QVERIFY(QDir(ws_.path()).mkpath(u"a_other/nested"_s));
        ws_.put(u"a_other/other.txt"_s, "in other");
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));

        // Off by default.
        QVERIFY(!ws_.page(tab)->treeVisible());
        QVERIFY(!itemNamed(ws_.content(tab), u"FilesTree"_s));

        // Toggling shows the tree, saves it in pane state, and selects the current folder.
        QVERIFY(ws_.manager().execute(u"files.toggleTree"_s));
        QVERIFY(ws_.page(tab)->treeVisible());
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTree"_s));
        QTRY_VERIFY(ws_.page(tab)->tree()->current() >= 0);
        QCOMPARE(ws_.page(tab)->tree()->pathAt(ws_.page(tab)->tree()->current()), LocalFiles::path(ws_.filePath(u"here"_s)));
        QVERIFY(ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state.value(u"tree"_s).toBool());

        // It gets as wide as it is pulled.
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()) && QQuickTest::qWaitForPolish(ws_.window()));
        const double width = itemNamed(ws_.content(tab), u"FilesTree"_s)->width();
        const QPointF line = itemNamed(ws_.content(tab), u"FilesTreeDivider"_s)->mapToScene({0, 100});
        QTest::mousePress(ws_.window(), Qt::LeftButton, {}, line.toPoint());
        QTest::mouseMove(ws_.window(), (line + QPointF(60, 0)).toPoint());
        QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, (line + QPointF(60, 0)).toPoint());
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTree"_s)->width() > width + 30);
        QVERIFY(ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state.value(u"treeWidth"_s).toDouble() > 200);

        // Clicking an adjacent sibling folder row (immediately above "here") navigates the active pane.
        QQuickItem* otherRow = nullptr;
        QTRY_VERIFY((otherRow = itemNamed(ws_.content(tab), u"FilesTreeRow/a_other"_s)));
        clickItem(otherRow);
        QTRY_VERIFY(ws_.file(tab, u"other.txt"_s));

        // Right/Left arrow keys on the focused tree expand and collapse the current folder.
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTree"_s)->hasActiveFocus());
        QTest::keyClick(ws_.window(), Qt::Key_Right);
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTreeRow/nested"_s));
        QTest::keyClick(ws_.window(), Qt::Key_Left);
        QTRY_VERIFY(!itemNamed(ws_.content(tab), u"FilesTreeRow/nested"_s));

        // Dropping a file onto a folder row in the tree copies it into that folder.
        const auto* tree = ws_.page(tab)->tree();
        int hereRow = -1;
        for (int i = 0; i < tree->rowCount(); ++i) {
            if (tree->pathAt(i) == LocalFiles::path(ws_.filePath(u"here"_s)))
                hereRow = i;
        }
        QVERIFY(hereRow >= 0);
        ws_.page(tab)->dropOnTree(hereRow, {QUrl::fromLocalFile(ws_.filePath(u"server/a.txt"_s))}, {});
        QTRY_COMPARE(ws_.read(u"here/a.txt"_s), "from the server");

        // Auto-collapses when the window becomes narrow, and returns when widened.
        ws_.manager().resizeWindow(ws_.windowId(), QSize(420, 600));
        QTRY_VERIFY(!itemNamed(ws_.content(tab), u"FilesTree"_s));
        QVERIFY(ws_.page(tab)->treeVisible()); // Preference stays on.
        ws_.manager().resizeWindow(ws_.windowId(), QSize(900, 600));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTree"_s));

        // Reads nothing while another tab is in front.
        ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(!ws_.page(tab)->tree()->active());
        QVERIFY(ws_.manager().activateTab(tab));
        QTRY_VERIFY(ws_.page(tab)->tree()->active());
    }

    // Prevents interrupted file-tree or split-divider drags (Escape or window deactivation)
    // from leaving a half-dragged width/ratio or persisting it.
    void dividerDragCancelRestoresWidthAndRatio()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        QVERIFY(ws_.manager().execute(u"files.toggleTree"_s));
        QVERIFY(ws_.manager().execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesTreeDivider"_s) && itemNamed(ws_.content(tab), u"FilesDivider"_s));
        QVERIFY(QTest::qWaitForWindowActive(ws_.window()) && QQuickTest::qWaitForPolish(ws_.window()));

        const auto savedState = [&] { return ws_.manager().paneOptions(ws_.manager().model().panes(tab).first()).state; };

        // Tree divider: Escape and WindowDeactivate both restore treeWidth and leave saved state unchanged.
        auto* treeDivider = itemNamed(ws_.content(tab), u"FilesTreeDivider"_s);
        const auto treeWidth = [&] { return ws_.page(tab)->property("treeWidth").toDouble(); };
        const double originalTree = treeWidth();
        const QVariant originalSavedTree = savedState().value(u"treeWidth"_s);
        for (const bool byEscape : {true, false}) {
            QVERIFY(QQuickTest::qWaitForPolish(ws_.window()));
            const QPoint start = treeDivider->mapToScene({0, 100}).toPoint();
            const QPoint pulled = start + QPoint(70, 0);
            QTest::mousePress(ws_.window(), Qt::LeftButton, {}, start);
            QTest::mouseMove(ws_.window(), pulled);
            QTRY_VERIFY(treeWidth() > originalTree + 30);
            if (byEscape) {
                QTest::keyClick(ws_.window(), Qt::Key_Escape);
                QTest::mouseMove(ws_.window(), pulled + QPoint(20, 0));
                QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, pulled + QPoint(20, 0));
            } else {
                QEvent deactivate(QEvent::WindowDeactivate);
                QCoreApplication::sendEvent(ws_.window(), &deactivate);
                QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, pulled);
            }
            QTRY_COMPARE(treeWidth(), originalTree);
            QCOMPARE(savedState().value(u"treeWidth"_s), originalSavedTree);
        }

        // Dual-pane split divider: Escape and WindowDeactivate both restore splitRatio without saving.
        auto* splitDivider = itemNamed(ws_.content(tab), u"FilesDivider"_s);
        const double originalRatio = ws_.page(tab)->splitRatio();
        const QVariant originalSavedRatio = savedState().value(u"splitRatio"_s);
        for (const bool byEscape : {true, false}) {
            QVERIFY(QQuickTest::qWaitForPolish(ws_.window()));
            const QPoint start = splitDivider->mapToScene(splitDivider->boundingRect().center()).toPoint();
            const QPoint pulled = start - QPoint(90, 0);
            QTest::mousePress(ws_.window(), Qt::LeftButton, {}, start);
            QTest::mouseMove(ws_.window(), pulled);
            QTRY_VERIFY(ws_.page(tab)->splitRatio() < originalRatio - 0.05);
            if (byEscape) {
                QTest::keyClick(ws_.window(), Qt::Key_Escape);
                QTest::mouseMove(ws_.window(), pulled - QPoint(20, 0));
                QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, pulled - QPoint(20, 0));
            } else {
                QEvent deactivate(QEvent::WindowDeactivate);
                QCoreApplication::sendEvent(ws_.window(), &deactivate);
                QTest::mouseRelease(ws_.window(), Qt::LeftButton, {}, pulled);
            }
            QTRY_COMPARE(ws_.page(tab)->splitRatio(), originalRatio);
            QCOMPARE(savedState().value(u"splitRatio"_s), originalSavedRatio);
        }
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesTreeTest)
#include "files_tree_test.moc"
