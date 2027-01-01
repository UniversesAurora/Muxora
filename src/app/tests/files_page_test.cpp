// SPDX-License-Identifier: MIT
// Local folder navigation, breadcrumbs, context menu, mouse buttons, and layout
// restore on FilesPage. Nothing here may copy: the clipboard is the user's.
#include "files_workspace.hpp"

#include <QDir>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesPageTest : public QObject {
    Q_OBJECT

private slots:
    void init() { ws_.prepare(); }
    void cleanup() { ws_.finishCase(); }
    void cleanupTestCase() { ws_.shutdown(); }

    void looksAtFoldersOfThisComputer()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        ws_.click(tab, u"FilesUp"_s);
        QTRY_VERIFY(ws_.file(tab, u"here"_s));
        ws_.page(tab)->left()->select(ws_.row(tab, u"server"_s), 0);
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s));
        QTest::keyClick(ws_.window(), Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(ws_.file(tab, u"here"_s));

        QTest::keyClick(ws_.window(), Qt::Key_L, Qt::ControlModifier);
        type(ws_.window(), u"server"_s);
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s));
        ws_.click(tab, u"FilesFolder/"_s + QDir(ws_.path()).dirName());
        QTRY_VERIFY(ws_.file(tab, u"here"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesList"_s)->hasActiveFocus()); // For the next keys.
    }

    void theMarkBeforeAFolderLeadsToThoseBesideIt()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        ws_.click(tab, u"FilesBeside/here"_s);
        const auto* menu = itemNamed(ws_.content(tab), u"FilesBeside"_s)->property("popup").value<QObject*>();
        QTRY_VERIFY(menu->property("opened").toBool());
        // At the arrow, whatever the length of the list.
        const QPointF arrow = itemNamed(ws_.content(tab), u"FilesBeside/here"_s)->mapToGlobal(QPointF());
        const auto* list = menu->property("contentItem").value<QQuickItem*>();
        QTRY_VERIFY(list->height() > 40);
        QTRY_COMPARE_LE(list->mapToGlobal(QPointF(0, list->height())).y(), arrow.y());
        QCOMPARE_GT(list->mapToGlobal(QPointF(0, list->height())).y(), arrow.y() - 20);
        QCOMPARE_LT(qAbs(list->mapToGlobal(QPointF()).x() - arrow.x()), 20.0);
        QTest::keyClick(ws_.window(), Qt::Key_Down); // From this one to the next.
        QTest::keyClick(ws_.window(), Qt::Key_Return);
        QTRY_VERIFY(ws_.file(tab, u"a.txt"_s));
        QTRY_VERIFY(itemNamed(ws_.content(tab), u"FilesList"_s)->hasActiveFocus());
    }

    void aRightClickOffersWhatCanBeDoneWithTheFile()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        const auto menu = [this]() -> QWindow* {
            for (auto* other : QGuiApplication::topLevelWindows()) {
                if (other != ws_.window() && other->isVisible() && other->type() == Qt::Popup)
                    return other;
            }
            return nullptr;
        };
        for (const auto button : {Qt::RightButton, Qt::LeftButton, Qt::RightButton}) {
            QQuickItem* rowItem = itemNamed(ws_.content(tab), u"TableRow/b.txt"_s);
            QTest::mouseClick(ws_.window(), button, {}, rowItem->mapToScene(rowItem->boundingRect().center()).toPoint());
            QCOMPARE(ws_.page(tab)->left()->selectedCount(), 1);
            if (button == Qt::RightButton) {
                QTRY_VERIFY(menu());
                QTest::keyClick(menu(), Qt::Key_Escape);
                QTRY_VERIFY(!menu());
            }
        }
    }

    void buttonsAtTheSideOfTheMouseGoBackAndForward()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        ws_.page(tab)->left()->up(1);
        QTRY_VERIFY(!ws_.file(tab, u"b.txt"_s));
        const auto press = [&](Qt::MouseButton button) {
            const QQuickItem* list = itemNamed(ws_.content(tab), u"FilesList"_s);
            QTest::mouseClick(ws_.window(), button, {}, list->mapToScene(list->boundingRect().center()).toPoint());
        };
        press(Qt::BackButton);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
        press(Qt::ForwardButton);
        QTRY_VERIFY(!ws_.file(tab, u"b.txt"_s));
    }

    void showsTheSameFolderAfterARestart()
    {
        const TabId tab = ws_.show(LocalPlace::localId, u"here"_s);
        const QJsonObject layout = ws_.manager().saveLayout();
        ws_.end();
        ws_.start();
        QVERIFY(ws_.manager().restoreLayout(layout).ok);
        QTRY_VERIFY(ws_.file(tab, u"b.txt"_s));
    }

private:
    FilesWorkspace ws_;
};

QTEST_MAIN(FilesPageTest)
#include "files_page_test.moc"
