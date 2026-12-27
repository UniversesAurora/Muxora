// Files on a test server and of this computer, as the user sees them. Nothing
// here may copy: the clipboard is the user's.
#include "compare_page.hpp"
#include "files_setup.hpp"
#include "page_items.hpp"

#include "../../files/local_files.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"

#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class FilesSetupTest : public QObject {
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
        put(u"config"_s, "IdentityAgent none\nStrictHostKeyChecking no\nHost box\n  HostName 127.0.0.1\n  User me\n  Port " + QByteArray::number(server_->port()) + "\n");
        start();
    }
    void cleanup()
    {
        end();
        server_.reset();
        directory_.reset();
    }

    void looksAtFoldersOfThisComputer()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        click(tab, u"FilesUp"_s);
        QTRY_VERIFY(file(tab, u"here"_s));
        page(tab)->left()->select(row(tab, u"server"_s), 0);
        QTest::keyClick(window(), Qt::Key_Return);
        QTRY_VERIFY(file(tab, u"a.txt"_s));
        QTest::keyClick(window(), Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(file(tab, u"here"_s));

        QTest::keyClick(window(), Qt::Key_L, Qt::ControlModifier);
        type(window(), u"server"_s);
        QTest::keyClick(window(), Qt::Key_Return);
        QTRY_VERIFY(file(tab, u"a.txt"_s));
        click(tab, u"FilesFolder/"_s + QDir(directory_->path()).dirName());
        QTRY_VERIFY(file(tab, u"here"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesList"_s)->hasActiveFocus()); // For the next keys.
    }

    void theMarkBeforeAFolderLeadsToThoseBesideIt()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        click(tab, u"FilesBeside/here"_s);
        const auto* menu = itemNamed(content(tab), u"FilesBeside"_s)->property("popup").value<QObject*>();
        QTRY_VERIFY(menu->property("opened").toBool());
        // At the arrow, whatever the length of the list.
        const QPointF arrow = itemNamed(content(tab), u"FilesBeside/here"_s)->mapToGlobal(QPointF());
        const auto* list = menu->property("contentItem").value<QQuickItem*>();
        QTRY_VERIFY(list->height() > 40);
        QTRY_COMPARE_LE(list->mapToGlobal(QPointF(0, list->height())).y(), arrow.y());
        QCOMPARE_GT(list->mapToGlobal(QPointF(0, list->height())).y(), arrow.y() - 20);
        QCOMPARE_LT(qAbs(list->mapToGlobal(QPointF()).x() - arrow.x()), 20.0);
        QTest::keyClick(window(), Qt::Key_Down); // From this one to the next.
        QTest::keyClick(window(), Qt::Key_Return);
        QTRY_VERIFY(file(tab, u"a.txt"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesList"_s)->hasActiveFocus());
    }

    void aRightClickOffersWhatCanBeDoneWithTheFile()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        const auto menu = [this]() -> QWindow* {
            for (auto* other : QGuiApplication::topLevelWindows()) {
                if (other != window() && other->isVisible() && other->type() == Qt::Popup)
                    return other;
            }
            return nullptr;
        };
        for (const auto button : {Qt::RightButton, Qt::LeftButton, Qt::RightButton}) {
            QQuickItem* row = itemNamed(content(tab), u"TableRow/b.txt"_s);
            QTest::mouseClick(window(), button, {}, row->mapToScene(row->boundingRect().center()).toPoint());
            QCOMPARE(page(tab)->left()->selectedCount(), 1);
            if (button == Qt::RightButton) {
                QTRY_VERIFY(menu());
                QTest::keyClick(menu(), Qt::Key_Escape);
                QTRY_VERIFY(!menu());
            }
        }
    }

    void buttonsAtTheSideOfTheMouseGoBackAndForward()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        page(tab)->left()->up(1);
        QTRY_VERIFY(!file(tab, u"b.txt"_s));
        const auto press = [&](Qt::MouseButton button) {
            const QQuickItem* list = itemNamed(content(tab), u"FilesList"_s);
            QTest::mouseClick(window(), button, {}, list->mapToScene(list->boundingRect().center()).toPoint());
        };
        press(Qt::BackButton);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        press(Qt::ForwardButton);
        QTRY_VERIFY(!file(tab, u"b.txt"_s));
    }

    void showsTheSameFolderAfterARestart()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        const QJsonObject layout = manager_->saveLayout();
        end();
        start();
        QVERIFY(manager_->restoreLayout(layout).ok);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
    }

    // All views and transfers together ask only once.
    void copiesToAServerAndBack()
    {
        const TabId tab = showServer();
        page(tab)->drop(0, row(tab, u"docs"_s), {QUrl::fromLocalFile(directory_->filePath(u"here/b.txt"_s))}, {});
        QTRY_COMPARE(read(u"server/docs/b.txt"_s), "from here");
        page(tab)->left()->select(row(tab, u"a.txt"_s), 0);
        page(tab)->downloadTo(QUrl::fromLocalFile(directory_->filePath(u"here"_s)));
        QTRY_COMPARE(read(u"here/a.txt"_s), "from the server");
        QVERIFY(!dialog(u"SshQuestionDialog"_s));

        // Shows what has arrived without being asked to.
        page(tab)->drop(0, -1, {QUrl::fromLocalFile(directory_->filePath(u"here/b.txt"_s))}, {});
        QTRY_VERIFY(file(tab, u"b.txt"_s));

        const TabId transfers = manager_->addTab(window_, {u"Transfers"_s, u"transfers"_s, {}});
        QTRY_COMPARE(itemNamed(content(transfers), u"TransfersList"_s)->property("count").toInt(), 3);
        click(transfers, u"TransfersRemoveDone"_s);
        QTRY_COMPARE(itemNamed(content(transfers), u"TransfersList"_s)->property("count").toInt(), 0);
    }

    void asksWhatToDoWithFilesThatExist()
    {
        put(u"server/b.txt"_s, "older");
        const TabId tab = showServer();
        const auto upload = [&] { page(tab)->uploadFiles({QUrl::fromLocalFile(directory_->filePath(u"here/b.txt"_s))}); };
        upload();
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Escape); // Decides nothing.
        QTRY_VERIFY(!dialog(u"FileExistsDialog"_s));
        QCOMPARE(read(u"server/b.txt"_s), "older");
        QTRY_COMPARE(files_->transfers().list().first().state, TransferQueue::State::Paused);
        files_->transfers().resume(files_->transfers().list().first().id);
        QTRY_VERIFY((question = dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(read(u"server/b.txt"_s), "from here");

        QVERIFY(manager_->settings().setValue(u"files.whenExists"_s, u"keepBoth"_s));
        upload();
        QTRY_VERIFY(rows(tab) == 4);
        QVERIFY(!dialog(u"FileExistsDialog"_s));
    }

    // What a program in a terminal asks for, which could be any folder.
    void copiesFromATerminalAskWhateverIsSet()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"here/docs"_s));
        put(u"here/docs/b.txt"_s, "older");
        QVERIFY(manager_->settings().setValue(u"files.whenExists"_s, u"replace"_s));
        files_->copyHere({directory_->filePath(u"here/b.txt"_s)}, directory_->filePath(u"here/docs"_s), false);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"FileExistsDialog"_s)) && question->activeFocusItem());
        QCOMPARE(read(u"here/docs/b.txt"_s), "older");
        QTest::keyClick(question, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"FileExistsDialog"_s));
    }

    void deletesAndRenamesOnTheServer()
    {
        const TabId other = showServer();
        const TabId tab = show(u"box"_s, {});
        QTRY_VERIFY(file(tab, u"a.txt"_s));
        page(tab)->left()->select(row(tab, u"a.txt"_s), 0);
        QTest::keyClick(window(), Qt::Key_F2);
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = itemNamed(content(tab), u"FilesRenameField"_s)) && field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), u"a"_s);
        for (const char c : {'c', '/'})
            QTest::keyClick(window(), c);
        QTest::keyClick(window(), Qt::Key_Return);
        QVERIFY(field->isVisible()); // Invalid name stays open with an error below.
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRenameError"_s)->isVisible());
        QTest::keyClick(window(), Qt::Key_Backspace);
        QTest::keyClick(window(), Qt::Key_Return);
        QTRY_VERIFY(!field->isVisible());
        QTRY_VERIFY(file(tab, u"c.txt"_s));
        QCOMPARE(read(u"server/c.txt"_s), "from the server");
        QTRY_VERIFY(file(other, u"c.txt"_s));

        put(u"server/docs/deep"_s, "x");
        page(tab)->left()->selectAll();
        QTest::keyClick(window(), Qt::Key_Delete);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"DeleteFilesDialog"_s)) && question->activeFocusItem());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(QDir(directory_->filePath(u"server"_s)).isEmpty());
        QTRY_COMPARE(rows(tab), 0);
    }

    void renamesInPlaceValidatesCancelsBlursAndSurvivesRefresh()
    {
        QCOMPARE(FilesPage::renameSelectionEnd(u"archive.tar.gz"_s, false), 11);
        QCOMPARE(FilesPage::renameSelectionEnd(u"Makefile"_s, false), 8);
        QCOMPARE(FilesPage::renameSelectionEnd(u".bashrc"_s, false), 7);
        QCOMPARE(FilesPage::renameSelectionEnd(u"folder.d"_s, true), 8);

        put(u"here/other.txt"_s, "other");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s) && file(tab, u"other.txt"_s));
        page(tab)->left()->select(row(tab, u"b.txt"_s), 0);
        QTest::keyClick(window(), Qt::Key_F2);
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = itemNamed(content(tab), u"FilesRenameField"_s)) && field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), u"b"_s);

        // Duplicate name keeps the editor open and explains why.
        type(window(), u"other"_s);
        QTest::keyClick(window(), Qt::Key_Return);
        QVERIFY(field->isVisible());
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRenameError"_s)->isVisible());

        // Escape cancels without renaming and returns focus to the list.
        QTest::keyClick(window(), Qt::Key_Escape);
        QTRY_VERIFY(!field->isVisible());
        QVERIFY(file(tab, u"b.txt"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesList"_s)->hasActiveFocus());

        // Refreshing the folder mid-rename does not interrupt editing; blur commits it.
        QTest::keyClick(window(), Qt::Key_F2);
        QTRY_VERIFY(field->isVisible() && field->hasActiveFocus());
        type(window(), u"renamed"_s);
        QSignalSpy reset(page(tab)->left(), &QAbstractItemModel::modelReset);
        page(tab)->left()->refresh();
        QTRY_VERIFY(reset.size() >= 1 && !page(tab)->left()->busy());
        QVERIFY(field->isVisible());
        QVERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), u"renamed.txt"_s);

        itemNamed(content(tab), u"FilesFilter"_s)->forceActiveFocus();
        QTRY_VERIFY(!field->isVisible());
        QTRY_VERIFY(file(tab, u"renamed.txt"_s));
        QCOMPARE(read(u"here/renamed.txt"_s), "from here");
    }

    void switchesViewsPerSideAndRemembersLastChoice()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        QCOMPARE(page(tab)->leftView(), u"details"_s);
        QVERIFY(itemNamed(content(tab), u"FilesTable"_s)->isVisible());
        QVERIFY(!itemNamed(content(tab), u"FilesGrid"_s)->isVisible());

        QVERIFY(manager_->execute(u"files.viewLargeIcons"_s));
        QCOMPARE(page(tab)->leftView(), u"largeIcons"_s);
        QTRY_VERIFY(itemNamed(content(tab), u"FilesGrid"_s)->isVisible());
        QVERIFY(!itemNamed(content(tab), u"FilesTable"_s)->isVisible());

        QVERIFY(manager_->execute(u"files.nextView"_s));
        QCOMPARE(page(tab)->leftView(), u"smallIcons"_s);
        QVERIFY(manager_->execute(u"files.viewThumbnails"_s));
        QCOMPARE(page(tab)->leftView(), u"thumbnails"_s);

        // Each side has its own, which is kept with the pane.
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRight"_s));
        page(tab)->setActive(1);
        QVERIFY(manager_->execute(u"files.viewList"_s));
        QCOMPARE(page(tab)->leftView(), u"thumbnails"_s);
        QCOMPARE(page(tab)->rightView(), u"list"_s);

        const QVariantMap state = manager_->paneOptions(manager_->model().panes(tab).first()).state;
        const TabId again = manager_->addTab(window_, {u"Files"_s, u"files"_s, state});
        QTRY_VERIFY(content(again));
        QCOMPARE(page(again)->leftView(), u"thumbnails"_s);
        QCOMPARE(page(again)->rightView(), u"list"_s);

        // A brand-new files page starts in the last chosen view.
        const TabId fresh = show(LocalPlace::localId, u"here"_s);
        QCOMPARE(page(fresh)->leftView(), u"list"_s);
    }

    void sharesColumnChoicesAcrossPagesAndRestarts()
    {
        const TabId first = show(LocalPlace::localId, u"here"_s);
        const TabId second = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(itemNamed(content(first), u"TableHeading/size"_s));
        QTRY_VERIFY(itemNamed(content(second), u"TableHeading/size"_s));

        page(first)->setColumns({
            QVariantMap{{u"role"_s, u"modified"_s}, {u"shown"_s, true}, {u"width"_s, 170}},
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, false}, {u"width"_s, 220}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, false}, {u"width"_s, 90}},
        });
        // Name stays first and shown; Size is hidden in both tabs.
        QTRY_VERIFY(!itemNamed(content(second), u"TableHeading/size"_s));
        QVERIFY(itemNamed(content(second), u"TableHeading/name"_s));
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        QVERIFY(itemNamed(content(second), u"TableHeading/name"_s)->x() < itemNamed(content(second), u"TableHeading/modified"_s)->x());
        QVERIFY(manager_->activateTab(first));
        QTRY_VERIFY(!itemNamed(content(first), u"TableHeading/size"_s));

        // Persists across restart.
        end();
        start();
        const TabId after = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(itemNamed(content(after), u"TableHeading/modified"_s));
        QVERIFY(!itemNamed(content(after), u"TableHeading/size"_s));
        QVERIFY(QQuickTest::qWaitForPolish(window()));
        QVERIFY(itemNamed(content(after), u"TableHeading/name"_s)->x() < itemNamed(content(after), u"TableHeading/modified"_s)->x());
    }

    void sendsBackWhatIsEdited()
    {
        put(u"edited"_s, "changed here");
        QVERIFY(manager_->settings().setValue(u"files.editor"_s, u"cmd.exe /c copy /y "_s + QDir::toNativeSeparators(directory_->filePath(u"edited"_s))));
        const TabId tab = showServer();
        page(tab)->left()->select(row(tab, u"a.txt"_s), 0);
        QTest::keyClick(window(), Qt::Key_F4);
        QTRY_COMPARE(read(u"server/a.txt"_s), "changed here");
    }

    void showsWhereTheTerminalIs()
    {
        const TabId terminal = manager_->addTab(window_, {u"box"_s, u"terminal.ssh"_s, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}}});
        answer();
        const PaneId pane = manager_->model().panes(terminal).first();
        QVERIFY(manager_->executeInContext(u"terminal.files"_s, {window_, manager_->model().groupForTab(terminal), terminal, pane}));
        const PaneId beside = manager_->context().pane;
        QVERIFY(beside != pane);
        QTRY_VERIFY(workspace_->content(beside));
        FilesPage* files = page(workspace_->content(beside));
        QTRY_COMPARE(files->left()->address(), u"/docs"_s);
        manager_->setPaneState(pane, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/"_s}});
        QTRY_COMPARE(files->left()->address(), u"/"_s);
        files->setPlace(0, LocalPlace::localId); // Leaves the terminal alone.
        manager_->setPaneState(pane, {{u"target"_s, u"box"_s}, {u"directory"_s, u"/docs"_s}});
        QCOMPARE(files->left()->placeId(), LocalPlace::localId);
        QVERIFY(files->left()->address() != u"/docs"_s);
        QVERIFY(!dialog(u"SshQuestionDialog"_s)); // The terminal has logged in with it.
    }

    void asksNothingForAViewThatIsGone()
    {
        const TabId tab = show(u"box"_s, {});
        QTRY_VERIFY(dialog(u"SshQuestionDialog"_s));
        QVERIFY(manager_->closeTab(tab));
        QTRY_VERIFY(!dialog(u"SshQuestionDialog"_s));
    }

    void goesOnAfterTheNextStart()
    {
        const TabId tab = showServer();
        files_->transfers().pauseAll(true);
        page(tab)->uploadFiles({QUrl::fromLocalFile(directory_->filePath(u"here/b.txt"_s))});
        files_->stop();
        end();
        start();
        QCOMPARE(files_->transfers().list().size(), 1);
        QCOMPARE(files_->transfers().list().first().state, TransferQueue::State::Paused); // Until the user wants.
        files_->transfers().resume(files_->transfers().list().first().id);
        answer();
        QTRY_COMPARE(read(u"server/b.txt"_s), "from here");
    }

    void twoFoldersBesideEachOther()
    {
        const TabId tab = showServer();
        page(tab)->setPlace(0, LocalPlace::localId);
        page(tab)->left()->open(LocalFiles::path(directory_->filePath(u"here"_s)));
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        page(tab)->setPlace(1, u"box"_s);
        answer(); // Nothing is connected to it any more.
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRight"_s));
        QTRY_COMPARE(page(tab)->right()->rowCount(), 2);
        page(tab)->setActive(0);
        QTRY_COMPARE(rows(tab), 1);
        page(tab)->left()->select(0, 0);
        QVERIFY(manager_->execute(u"files.copyToOther"_s));
        QTRY_COMPARE(read(u"server/b.txt"_s), "from here");

        // Comes back as it was.
        const QVariantMap state = manager_->paneOptions(manager_->model().panes(tab).first()).state;
        const TabId again = manager_->addTab(window_, {u"Files"_s, u"files"_s, state});
        QTRY_COMPARE(page(again)->right()->address(), u"/"_s);
        QCOMPARE(page(again)->left()->folder(), page(tab)->left()->folder());
    }

    // The side that stays brings its own filter along.
    void oneOfTwoFoldersKeepsItsFilter()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        page(tab)->left()->setFilter(u"left"_s);
        page(tab)->right()->setFilter(u"right"_s);
        page(tab)->setActive(1);
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        QCOMPARE(page(tab)->left()->filter(), u"right"_s);
        QTRY_COMPARE(itemNamed(content(tab), u"FilesFilter"_s)->property("text").toString(), u"right"_s);
    }

    // The room it gives up is what the next one gets.
    void aNarrowNameLeavesTheOtherColumns()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        auto* view = content(tab);
        auto* list = itemNamed(view, u"FilesList"_s);
        QQuickItem* line = nullptr;
        QTRY_VERIFY((line = itemNamed(view, u"TableLine/size"_s)));
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));
        const QPoint from = line->mapToScene(line->boundingRect().center()).toPoint();
        const QPoint to(list->mapToScene({}).toPoint().x() + 1, from.y()); // Further than it can go.
        QTest::mousePress(window(), Qt::LeftButton, {}, from);
        QTest::mouseMove(window(), (from + to) / 2);
        QTest::mouseMove(window(), to);
        QTest::mouseRelease(window(), Qt::LeftButton, {}, to);
        const auto* name = itemNamed(view, u"TableHeading/name"_s);
        const auto* size = itemNamed(view, u"TableHeading/size"_s);
        QVERIFY(name && size && itemNamed(view, u"TableHeading/modified"_s));
        QVERIFY(size->width() > name->width());
    }

    // It is not to be done to this computer instead.
    void comparesNothingWhenASessionIsGone()
    {
        const QString here = LocalFiles::path(directory_->filePath(u"here"_s)).encoded();
        const TabId tab = manager_->addTab(manager_->context().window, {u"Comparison"_s, ComparePage::contentType,
            {{u"leftPlace"_s, LocalPlace::localId}, {u"leftFolder"_s, here}, {u"rightPlace"_s, SessionCatalog::reference(u"gone"_s)}, {u"rightFolder"_s, here}}});
        auto* comparison = content(tab)->property("comparison").value<ComparePage*>();
        QVERIFY(comparison);
        QTRY_VERIFY(itemNamed(content(tab), u"CompareStart"_s)->width() > 0);
        click(tab, u"CompareStart"_s);
        QTRY_VERIFY(comparison->message().contains(u"session"_s));
        QCOMPARE(comparison->rowCount(), 0);
    }

    void comparesFoldersAndKeepsThemAlike()
    {
        const TabId files = showServer();
        page(files)->setPlace(0, LocalPlace::localId);
        page(files)->left()->open(LocalFiles::path(directory_->filePath(u"here"_s)));
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        page(files)->setPlace(1, u"box"_s);
        answer();
        QTRY_COMPARE(page(files)->right()->rowCount(), 2);
        QVERIFY(manager_->execute(u"files.compare"_s));
        const TabId tab = manager_->context().tab;
        QVERIFY(tab != files);
        auto* comparison = content(tab)->property("comparison").value<ComparePage*>();
        QVERIFY(comparison);
        QTRY_VERIFY(itemNamed(content(tab), u"CompareStart"_s)->width() > 0);
        click(tab, u"CompareRemoveExtra"_s);
        click(tab, u"CompareStart"_s);
        QTRY_COMPARE(comparison->rowCount(), 3); // a.txt, b.txt, docs
        comparison->change(0); // Leaves a.txt as it is.
        QCOMPARE(comparison->chosen(), 2);
        click(tab, u"CompareApply"_s);
        QQuickWindow* question = nullptr;
        QTRY_VERIFY((question = dialog(u"SyncDialog"_s)) && question->activeFocusItem()); // docs goes.
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_COMPARE(read(u"server/b.txt"_s), "from here");
        QTRY_VERIFY(!QFile::exists(directory_->filePath(u"server/docs"_s)));
        QCOMPARE(read(u"server/a.txt"_s), "from the server");

        click(tab, u"CompareRemoveExtra"_s);
        click(tab, u"CompareKeep"_s);
        QTRY_VERIFY((question = dialog(u"SyncDialog"_s)) && question->activeFocusItem());
        QVERIFY(!comparison->keeping());
        QTest::keyClick(question, Qt::Key_Return);
        QTRY_VERIFY(comparison->keeping());
        put(u"here/later.txt"_s, "later");
        QTRY_COMPARE(read(u"server/later.txt"_s), "later");
    }

private:
    void start()
    {
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalSetup::declareSettings(manager_->settings());
        SshSetup::declareSettings(manager_->settings());
        FilesSetup::declareSettings(manager_->settings());
        auto* terminals = new TerminalSetup(*manager_, *workspace_, {}, {});
        auto* ssh = new SshSetup(*manager_, *workspace_, *terminals, QuickWorkspace::engine(), directory_->filePath(u"user"_s), directory_->filePath(u"state"_s), directory_->path());
        files_ = new FilesSetup(*manager_, *workspace_, *ssh, QuickWorkspace::engine(), directory_->filePath(u"state"_s));
        workspace_->setContentFactory([this, ssh](const TabOptions& tab, PaneId pane) {
            QQuickItem* page = files_->create(tab, pane);
            return page ? page : ssh->create(tab, pane);
        });
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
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
    void click(TabId tab, const QString& name)
    {
        QQuickItem* target = nullptr;
        QTRY_VERIFY((target = itemNamed(content(tab), name)) && target->isVisible());
        clickItem(target);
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
    // Of a tab that has just been opened it takes a moment.
    QQuickItem* content(TabId tab) const
    {
        const PaneId pane = manager_->model().panes(tab).first();
        [&] { QTRY_VERIFY(workspace_->content(pane)); }();
        return workspace_->content(pane);
    }
    static FilesPage* page(QQuickItem* content) { return qobject_cast<FilesPage*>(content->property("files").value<QObject*>()); }
    FilesPage* page(TabId tab) const { return page(content(tab)); }
    int rows(TabId tab) const { return page(tab)->left()->rowCount(); }
    int row(TabId tab, const QString& name) const
    {
        const FileBrowser& files = *page(tab)->left();
        for (int row = 0; row < files.rowCount(); ++row) {
            if (files.data(files.index(row), FileBrowser::NameRole) == name)
                return row;
        }
        return -1;
    }
    bool file(TabId tab, const QString& name) const { return row(tab, name) >= 0; }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SshTestServer> server_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    FilesSetup* files_ = nullptr;
    WindowId window_;
};

QTEST_MAIN(FilesSetupTest)
#include "files_setup_test.moc"
