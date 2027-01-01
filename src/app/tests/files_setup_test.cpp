// Files on a test server and of this computer, as the user sees them. Nothing
// here may copy: the clipboard is the user's.
#include "compare_page.hpp"
#include "files_setup.hpp"
#include "page_items.hpp"

#include "../../files/file_bookmarks.hpp"
#include "../../files/local_files.hpp"
#include "../../files/tests/folder_link.hpp"
#include "../../ssh/tests/ssh_test_server.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "transfers_page.hpp"

#include <window_system/window_manager.hpp>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QMimeData>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QWheelEvent>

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

        // Duplicate name keeps the editor open and explains why, also when the other is not shown.
        page(tab)->left()->setFilter(u"b.txt"_s);
        QTRY_COMPARE(page(tab)->left()->rowCount(), 1);
        type(window(), u"other"_s);
        QTest::keyClick(window(), Qt::Key_Return);
        QVERIFY(field->isVisible());
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRenameError"_s)->isVisible());

        // Escape cancels without renaming and returns focus to the list.
        QTest::keyClick(window(), Qt::Key_Escape);
        QTRY_VERIFY(!field->isVisible());
        QVERIFY(file(tab, u"b.txt"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesList"_s)->hasActiveFocus());
        page(tab)->left()->setFilter({});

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

    // Widening Name keeps the other columns at their widths, pushes them right,
    // and enables horizontal scrolling once total width exceeds the viewport.
    void aNarrowNameLeavesTheOtherColumns()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        auto* view = content(tab);
        auto* table = itemNamed(view, u"FilesTable"_s);
        QQuickItem* line = nullptr;
        QTRY_VERIFY((line = itemNamed(view, u"TableLine/size"_s)));
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));
        const auto* name = itemNamed(view, u"TableHeading/name"_s);
        const auto* size = itemNamed(view, u"TableHeading/size"_s);
        const auto* modified = itemNamed(view, u"TableHeading/modified"_s);
        QVERIFY(table && name && size && modified);
        const double nameBefore = name->width();
        const double sizeBefore = size->width();
        const double modifiedBefore = modified->width();
        const QPoint from = line->mapToScene(line->boundingRect().center()).toPoint();
        const QPoint to(from.x() + 60, from.y());
        QTest::mousePress(window(), Qt::LeftButton, {}, from);
        QTest::mouseMove(window(), (from + to) / 2);
        QTest::mouseMove(window(), to);
        QTest::mouseRelease(window(), Qt::LeftButton, {}, to);
        QTRY_VERIFY(name->width() > nameBefore);
        QCOMPARE(size->width(), sizeBefore);
        QCOMPARE(modified->width(), modifiedBefore);
        QVERIFY(table->property("contentWidth").toDouble() > table->width());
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

    // Prevents selection commands, mask validation/history, and keypad-only shortcuts from breaking or clashing with typing.
    void selectionCommandsValidateMasksRememberHistoryAndUseKeypadKeys()
    {
        put(u"here/app.log"_s, "1111");
        put(u"here/err.log"_s, "2222");
        put(u"here/notes.txt"_s, "3333");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_COMPARE(rows(tab), 4);

        // Main-keyboard '+' must not trigger the keypad-only select-matching dialog.
        QKeyEvent mainPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::ShiftModifier, u"+"_s);
        QCoreApplication::sendEvent(window(), &mainPlus);
        QVERIFY(!dialog(u"SelectMaskDialog"_s));

        // Keypad '+' opens SelectMaskDialog; an invalid mask explains the error and blocks accepting.
        QKeyEvent numPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::KeypadModifier, u"+"_s);
        QCoreApplication::sendEvent(window(), &numPlus);
        QQuickWindow* maskDialog = nullptr;
        QTRY_VERIFY((maskDialog = dialog(u"SelectMaskDialog"_s)) && maskDialog->activeFocusItem());
        QTest::keyClick(maskDialog, Qt::Key_A, Qt::ControlModifier);
        type(maskDialog, u">bad"_s);
        QTRY_VERIFY(!itemNamed(maskDialog->contentItem(), u"DialogProblem"_s)->property("text").toString().isEmpty());
        QVERIFY(!itemNamed(maskDialog->contentItem(), u"DialogAccept"_s)->isEnabled());

        // Fixing the mask selects matching files and remembers the mask across restarts.
        QTest::keyClick(maskDialog, Qt::Key_A, Qt::ControlModifier);
        type(maskDialog, u"*.log"_s);
        QTRY_VERIFY(itemNamed(maskDialog->contentItem(), u"DialogAccept"_s)->isEnabled());
        QTest::keyClick(maskDialog, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"SelectMaskDialog"_s));
        QCOMPARE(page(tab)->left()->selectedCount(), 2);
        QVERIFY(QTest::qWaitForWindowActive(window()));

        // Keypad '*' inverts selection; Ctrl+Shift+S restores the previous selection.
        QKeyEvent numStar(QEvent::KeyPress, Qt::Key_Asterisk, Qt::KeypadModifier, u"*"_s);
        QCoreApplication::sendEvent(window(), &numStar);
        QTRY_COMPARE(page(tab)->left()->selectedCount(), 2); // b.txt + notes.txt
        QVERIFY(manager_->execute(u"files.selectNone"_s));
        QCOMPARE(page(tab)->left()->selectedCount(), 0);
        QTest::keyClick(window(), Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(page(tab)->left()->selectedCount(), 2);

        // Alt+Num+ selects all files with the same extension as the current item.
        page(tab)->left()->select(row(tab, u"app.log"_s), FileBrowser::Only);
        QKeyEvent altNumPlus(QEvent::KeyPress, Qt::Key_Plus, Qt::AltModifier | Qt::KeypadModifier, u"+"_s);
        QCoreApplication::sendEvent(window(), &altNumPlus);
        QTRY_COMPARE(page(tab)->left()->selectedCount(), 2);

        // Ins toggles the current row and advances focus to the next row.
        page(tab)->left()->selectNone();
        page(tab)->left()->select(0, FileBrowser::Only);
        QTest::keyClick(window(), Qt::Key_Insert);
        QTRY_COMPARE(page(tab)->left()->current(), 1);
        QCOMPARE(page(tab)->left()->selectedCount(), 0);
        QTest::keyClick(window(), Qt::Key_Insert);
        QTRY_COMPARE(page(tab)->left()->current(), 2);
        QCOMPARE(page(tab)->left()->selectedCount(), 1);

        // Recent mask persists after restart.
        end();
        start();
        const TabId again = show(LocalPlace::localId, u"here"_s);
        QTRY_COMPARE(rows(again), 4);
        QVERIFY(manager_->execute(u"files.selectMatching"_s));
        QTRY_VERIFY((maskDialog = dialog(u"SelectMaskDialog"_s)) && maskDialog->activeFocusItem());
        QCOMPARE(itemNamed(maskDialog->contentItem(), u"mask"_s)->property("text").toString(), u"*.log"_s);
        QTest::keyClick(maskDialog, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"SelectMaskDialog"_s));
    }

    // Prevents the four new columns from showing by default or files.sizeFormat from failing to update sizes live.
    void detailsColumnsToggleAndSizeFormatUpdatesLive()
    {
        put(u"here/big.bin"_s, QByteArray(1536, 'a'));
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"big.bin"_s));

        // New columns are off by default.
        QVERIFY(!itemNamed(content(tab), u"TableHeading/type"_s));
        QVERIFY(!itemNamed(content(tab), u"TableHeading/extension"_s));
        QVERIFY(!itemNamed(content(tab), u"TableHeading/group"_s));
        QVERIFY(!itemNamed(content(tab), u"TableHeading/linkTarget"_s));

        // Enabling Type and Extension displays their headers and lets them sort.
        page(tab)->setColumns({
            QVariantMap{{u"role"_s, u"name"_s}, {u"shown"_s, true}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"shown"_s, true}, {u"width"_s, 80}},
            QVariantMap{{u"role"_s, u"type"_s}, {u"shown"_s, true}, {u"width"_s, 130}},
            QVariantMap{{u"role"_s, u"extension"_s}, {u"shown"_s, true}, {u"width"_s, 80}},
        });
        QTRY_VERIFY(itemNamed(content(tab), u"TableHeading/type"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"TableHeading/extension"_s));
        page(tab)->sortByRole(0, u"extension"_s);
        QCOMPARE(page(tab)->left()->sortedBy(), int(FileBrowser::Extension));

        // Switching files.sizeFormat updates sizeText() and toolbar subtitle live.
        QSignalSpy formatSpy(page(tab), &FilesPage::sizeFormatChanged);
        QVERIFY(manager_->settings().setValue(u"files.sizeFormat"_s, u"kb"_s));
        QTRY_VERIFY(formatSpy.size() >= 1);
        QCOMPARE(page(tab)->sizeText(0), u"0 KB"_s);
        QCOMPARE(page(tab)->sizeText(1), u"1 KB"_s);
        QCOMPARE(page(tab)->sizeText(1024), u"1 KB"_s);
        QCOMPARE(page(tab)->sizeText(1536), u"2 KB"_s);
        QQuickItem* toolbar = itemNamed(content(tab), u"FilesToolbar"_s);
        QVERIFY(toolbar);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"2 KB"_s));

        // Selecting a file switches the subtitle to the selected count and size; filtering appends hidden count.
        page(tab)->left()->select(row(tab, u"b.txt"_s), FileBrowser::Only);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"1 selected"_s));
        page(tab)->left()->selectNone();
        page(tab)->left()->setFilter(u"big"_s);
        QTRY_VERIFY(toolbar->property("subtitle").toString().contains(u"1 hidden"_s));
        page(tab)->left()->setFilter({});

        QVERIFY(manager_->settings().setValue(u"files.sizeFormat"_s, u"bytes"_s));
        QVERIFY(page(tab)->sizeText(0).startsWith(u"0 "));
        QVERIFY(page(tab)->sizeText(1536).endsWith(u" B"_s));
    }

    // Prevents two-pane divider dragging, clamping, reset, state persistence, sync browsing and inline diff from regressing.
    void twoPanesDividerDragsResetsAndCommandsWork()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"left/shared"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"left/onlyLeftDir"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"right/shared"_s));
        put(u"left/same.txt"_s, "same");
        put(u"right/same.txt"_s, "same");
        put(u"left/diff.txt"_s, "a");
        put(u"right/diff.txt"_s, "abcd");
        put(u"left/only-left.txt"_s, "left");
        put(u"right/only-right.txt"_s, "right");
        put(u"left/shared/sub-only.txt"_s, "inside");

        const TabId tab = show(LocalPlace::localId, u"left"_s);
        QTRY_VERIFY(file(tab, u"same.txt"_s));

        // Two-pane commands are disabled in single-pane mode.
        QVERIFY(!manager_->execute(u"files.swapSides"_s));
        QVERIFY(!manager_->execute(u"files.selectDifferent"_s));

        // Open second pane and point it at "right".
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesRight"_s));
        page(tab)->right()->open(LocalFiles::path(directory_->filePath(u"right"_s)));
        QTRY_VERIFY(page(tab)->right()->rowCount() == 4 && !page(tab)->right()->busy());

        // Dragging the divider updates splitRatio, clamps to usable width, persists, and double-click resets to 0.5.
        QQuickItem* divider = nullptr;
        QTRY_VERIFY((divider = itemNamed(content(tab), u"FilesDivider"_s)) && divider->isVisible());
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));
        const QPoint startPos = divider->mapToScene(divider->boundingRect().center()).toPoint();
        const QPoint draggedPos(startPos.x() - 120, startPos.y());
        QTest::mousePress(window(), Qt::LeftButton, {}, startPos);
        QTest::mouseMove(window(), (startPos + draggedPos) / 2);
        QTest::mouseMove(window(), draggedPos);
        QTest::mouseRelease(window(), Qt::LeftButton, {}, draggedPos);
        QTRY_VERIFY(page(tab)->splitRatio() < 0.45);
        QVERIFY(itemNamed(content(tab), u"FilesLeft"_s)->width() >= 199);
        QVERIFY(itemNamed(content(tab), u"FilesRight"_s)->width() >= 199);
        const QVariantMap savedState = manager_->paneOptions(manager_->model().panes(tab).first()).state;
        QVERIFY(savedState.value(u"splitRatio"_s).toDouble() < 0.45);

        QVERIFY(QQuickTest::qWaitForPolish(window()));
        const QPoint resetPos = divider->mapToScene(divider->boundingRect().center()).toPoint();
        QTest::mouseDClick(window(), Qt::LeftButton, {}, resetPos);
        QTRY_COMPARE(page(tab)->splitRatio(), 0.5);

        // Select different files selects unique and conflicting items on both sides without opening ComparePage or entering subdirs.
        const int tabsBefore = int(manager_->model().tabs().size());
        QVERIFY(manager_->execute(u"files.selectDifferent"_s));
        QTRY_COMPARE(page(tab)->left()->selectedCount(), 3); // diff.txt + only-left.txt + onlyLeftDir
        QTRY_COMPARE(page(tab)->right()->selectedCount(), 2); // diff.txt + only-right.txt
        QCOMPARE(int(manager_->model().tabs().size()), tabsBefore);

        // Synchronized browsing follows matching folders; a missing folder on the other side shows an error without turning sync off, and going back recovers.
        QVERIFY(manager_->execute(u"files.syncBrowsing"_s));
        QVERIFY(page(tab)->syncBrowsing());
        page(tab)->left()->open(LocalFiles::path(directory_->filePath(u"left/shared"_s)));
        QTRY_COMPARE(page(tab)->right()->folder(), LocalFiles::path(directory_->filePath(u"right/shared"_s)));
        page(tab)->left()->up();
        QTRY_COMPARE(page(tab)->right()->folder(), LocalFiles::path(directory_->filePath(u"right"_s)));
        page(tab)->left()->open(LocalFiles::path(directory_->filePath(u"left/onlyLeftDir"_s)));
        QTRY_COMPARE(page(tab)->right()->folder(), LocalFiles::path(directory_->filePath(u"right/onlyLeftDir"_s)));
        QTRY_VERIFY(!page(tab)->right()->problem().isEmpty());
        QVERIFY(page(tab)->syncBrowsing());
        page(tab)->left()->up();
        QTRY_COMPARE(page(tab)->right()->folder(), LocalFiles::path(directory_->filePath(u"right"_s)));
        QTRY_VERIFY(page(tab)->right()->problem().isEmpty() && !page(tab)->right()->busy());
        QVERIFY(page(tab)->syncBrowsing());

        // Verify openInOther, swapSides and openOtherFolder.
        QTRY_VERIFY(!page(tab)->left()->busy() && file(tab, u"shared"_s));
        page(tab)->setActive(0);
        page(tab)->left()->select(row(tab, u"shared"_s), FileBrowser::Only);
        QVERIFY(manager_->execute(u"files.openInOther"_s));
        QTRY_COMPARE(page(tab)->right()->folder(), LocalFiles::path(directory_->filePath(u"left/shared"_s)));
        QVERIFY(!page(tab)->syncBrowsing());

        const FilePath beforeLeft = page(tab)->left()->folder();
        const FilePath beforeRight = page(tab)->right()->folder();
        QVERIFY(manager_->execute(u"files.swapSides"_s));
        QCOMPARE(page(tab)->left()->folder(), beforeRight);
        QCOMPARE(page(tab)->right()->folder(), beforeLeft);

        QVERIFY(manager_->execute(u"files.openOtherFolder"_s));
        QTRY_COMPARE(page(tab)->left()->folder(), beforeLeft);
    }

    // Prevents home/root/Explorer navigation, smart path pasting, and grouped/paired bookmarks from regressing.
    void navigationPastePathAndGroupedPairedBookmarks()
    {
        QList<QUrl> opened;
        FileUrlCatcher catcher(opened);

        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));

        // Open in File Explorer opens the local folder via QDesktopServices without spawning Explorer.
        QVERIFY(manager_->execute(u"files.openInExplorer"_s));
        QCOMPARE(opened.size(), 1);
        QCOMPARE(LocalFiles::path(opened.first().toLocalFile()), LocalFiles::path(directory_->filePath(u"here"_s)));

        // Smart paste: single-line path jumps (and selects a file); multi-line, plain words, URLs and relative paths are ignored.
        QMimeData folderMime;
        folderMime.setText(QDir::toNativeSeparators(directory_->filePath(u"server"_s)));
        page(tab)->pasteMime(&folderMime);
        QTRY_VERIFY(file(tab, u"a.txt"_s));

        QMimeData fileMime;
        fileMime.setText(u"\""_s + QDir::toNativeSeparators(directory_->filePath(u"here/b.txt"_s)) + u"\""_s);
        page(tab)->pasteMime(&fileMime);
        QTRY_COMPARE(page(tab)->left()->folder(), LocalFiles::path(directory_->filePath(u"here"_s)));
        QTRY_COMPARE(page(tab)->left()->selectedCount(), 1);
        QCOMPARE(page(tab)->left()->selected().first().name, QByteArray("b.txt"));

        for (const QString& ignored : {directory_->filePath(u"server"_s) + u"\nsecond line"_s, u"hello world"_s, u"https://example.com/a"_s, u"server/a.txt"_s}) {
            QMimeData data;
            data.setText(ignored);
            page(tab)->pasteMime(&data);
            QCOMPARE(page(tab)->left()->folder(), LocalFiles::path(directory_->filePath(u"here"_s)));
        }

        // Root navigation goes to drive root (on Windows, then to "/") or "/".
        QVERIFY(manager_->execute(u"files.goRoot"_s));
        QTRY_VERIFY(page(tab)->left()->folder() != LocalFiles::path(directory_->filePath(u"here"_s)));
#ifdef Q_OS_WIN
        QVERIFY(manager_->execute(u"files.goRoot"_s));
        QTRY_COMPARE(page(tab)->left()->folder(), FilePath{"/"});
#endif

        // Home navigation goes to the user's home folder.
        QVERIFY(manager_->execute(u"files.goHome"_s));
        QTRY_COMPARE(page(tab)->left()->folder(), LocalFiles::path(QDir::homePath()));

        // Paired bookmark: in dual-pane mode, AddBookmarkDialog asks single vs both, opening restores dual-pane, and repeating Ctrl+D removes it.
        page(tab)->left()->open(LocalFiles::path(directory_->filePath(u"here"_s)));
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        QTRY_VERIFY(page(tab)->right());
        page(tab)->right()->open(LocalFiles::path(directory_->filePath(u"server"_s)));
        QTRY_VERIFY(!page(tab)->left()->busy() && !page(tab)->right()->busy());

        QVERIFY(manager_->execute(u"files.bookmark"_s));
        QQuickWindow* addDialog = nullptr;
        QTRY_VERIFY((addDialog = dialog(u"AddBookmarkDialog"_s)) && addDialog->activeFocusItem());
        QTest::keyClick(addDialog, Qt::Key_A, Qt::ControlModifier);
        type(addDialog, u"Work/Pair"_s);
        // Pick "Both folders" via the dialog's ComboBox.
        QQuickItem* scopeBox = itemNamed(addDialog->contentItem(), u"scope"_s);
        QVERIFY(scopeBox);
        QVERIFY(QMetaObject::invokeMethod(scopeBox, "activated", Q_ARG(int, 1)));
        QTest::keyClick(addDialog, Qt::Key_Return);
        QTRY_VERIFY(!dialog(u"AddBookmarkDialog"_s));

        // Open a fresh single-pane tab and restore the paired bookmark from BookmarkPicker.
        const TabId fresh = show(LocalPlace::localId, u"server"_s);
        QVERIFY(!page(fresh)->right());
        QVERIFY(manager_->execute(u"files.bookmarks"_s));
        QQuickWindow* list = nullptr;
        QTRY_VERIFY((list = picker(u"BookmarkPicker"_s)));
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_VERIFY(page(fresh)->right());
        QTRY_COMPARE(page(fresh)->left()->folder(), LocalFiles::path(directory_->filePath(u"here"_s)));
        QTRY_COMPARE(page(fresh)->right()->folder(), LocalFiles::path(directory_->filePath(u"server"_s)));

        // Triggering files.bookmark again on the bookmarked pair removes it directly without opening a dialog.
        QVERIFY(manager_->execute(u"files.bookmark"_s));
        QVERIFY(!dialog(u"AddBookmarkDialog"_s));
        QVERIFY(manager_->settings().value(u"files.bookmarks"_s).toArray().isEmpty());

        // Open in File Explorer is unavailable on a remote server.
        const TabId remote = showServer();
        QVERIFY(!manager_->execute(u"files.openInExplorer"_s));
    }

    // Prevents the folder tree from starting open, failing to persist/collapse when narrow, or breaking click/key/drop navigation.
    void directoryTreeFollowsNavigatesCollapsesWhenNarrowAndTakesDrops()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"a_other/nested"_s));
        put(u"a_other/other.txt"_s, "in other");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));

        // Off by default.
        QVERIFY(!page(tab)->treeVisible());
        QVERIFY(!itemNamed(content(tab), u"FilesTree"_s));

        // Toggling shows the tree, saves it in pane state, and selects the current folder.
        QVERIFY(manager_->execute(u"files.toggleTree"_s));
        QVERIFY(page(tab)->treeVisible());
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTree"_s));
        QTRY_VERIFY(page(tab)->tree()->current() >= 0);
        QCOMPARE(page(tab)->tree()->pathAt(page(tab)->tree()->current()), LocalFiles::path(directory_->filePath(u"here"_s)));
        QVERIFY(manager_->paneOptions(manager_->model().panes(tab).first()).state.value(u"tree"_s).toBool());

        // It gets as wide as it is pulled.
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));
        const double width = itemNamed(content(tab), u"FilesTree"_s)->width();
        const QPointF line = itemNamed(content(tab), u"FilesTreeDivider"_s)->mapToScene({0, 100});
        QTest::mousePress(window(), Qt::LeftButton, {}, line.toPoint());
        QTest::mouseMove(window(), (line + QPointF(60, 0)).toPoint());
        QTest::mouseRelease(window(), Qt::LeftButton, {}, (line + QPointF(60, 0)).toPoint());
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTree"_s)->width() > width + 30);
        QVERIFY(manager_->paneOptions(manager_->model().panes(tab).first()).state.value(u"treeWidth"_s).toDouble() > 200);

        // Clicking an adjacent sibling folder row (immediately above "here") navigates the active pane.
        QQuickItem* otherRow = nullptr;
        QTRY_VERIFY((otherRow = itemNamed(content(tab), u"FilesTreeRow/a_other"_s)));
        clickItem(otherRow);
        QTRY_VERIFY(file(tab, u"other.txt"_s));

        // Right/Left arrow keys on the focused tree expand and collapse the current folder.
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTree"_s)->hasActiveFocus());
        QTest::keyClick(window(), Qt::Key_Right);
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTreeRow/nested"_s));
        QTest::keyClick(window(), Qt::Key_Left);
        QTRY_VERIFY(!itemNamed(content(tab), u"FilesTreeRow/nested"_s));

        // Dropping a file onto a folder row in the tree copies it into that folder.
        const auto* tree = page(tab)->tree();
        int hereRow = -1;
        for (int i = 0; i < tree->rowCount(); ++i) {
            if (tree->pathAt(i) == LocalFiles::path(directory_->filePath(u"here"_s)))
                hereRow = i;
        }
        QVERIFY(hereRow >= 0);
        page(tab)->dropOnTree(hereRow, {QUrl::fromLocalFile(directory_->filePath(u"server/a.txt"_s))}, {});
        QTRY_COMPARE(read(u"here/a.txt"_s), "from the server");

        // Auto-collapses when the window becomes narrow, and returns when widened.
        manager_->resizeWindow(window_, QSize(420, 600));
        QTRY_VERIFY(!itemNamed(content(tab), u"FilesTree"_s));
        QVERIFY(page(tab)->treeVisible()); // Preference stays on.
        manager_->resizeWindow(window_, QSize(900, 600));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTree"_s));

        // Reads nothing while another tab is in front.
        show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(!page(tab)->tree()->active());
        QVERIFY(manager_->activateTab(tab));
        QTRY_VERIFY(page(tab)->tree()->active());
    }

    // Prevents interrupted file-tree or split-divider drags (Escape or window deactivation)
    // from leaving a half-dragged width/ratio or persisting it.
    void dividerDragCancelRestoresWidthAndRatio()
    {
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"b.txt"_s));
        QVERIFY(manager_->execute(u"files.toggleTree"_s));
        QVERIFY(manager_->execute(u"files.toggleOther"_s));
        QTRY_VERIFY(itemNamed(content(tab), u"FilesTreeDivider"_s) && itemNamed(content(tab), u"FilesDivider"_s));
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));

        const auto savedState = [&] { return manager_->paneOptions(manager_->model().panes(tab).first()).state; };

        // Tree divider: Escape and WindowDeactivate both restore treeWidth and leave saved state unchanged.
        auto* treeDivider = itemNamed(content(tab), u"FilesTreeDivider"_s);
        const auto treeWidth = [&] { return page(tab)->property("treeWidth").toDouble(); };
        const double originalTree = treeWidth();
        const QVariant originalSavedTree = savedState().value(u"treeWidth"_s);
        for (const bool byEscape : {true, false}) {
            QVERIFY(QQuickTest::qWaitForPolish(window()));
            const QPoint start = treeDivider->mapToScene({0, 100}).toPoint();
            const QPoint pulled = start + QPoint(70, 0);
            QTest::mousePress(window(), Qt::LeftButton, {}, start);
            QTest::mouseMove(window(), pulled);
            QTRY_VERIFY(treeWidth() > originalTree + 30);
            if (byEscape) {
                QTest::keyClick(window(), Qt::Key_Escape);
                QTest::mouseMove(window(), pulled + QPoint(20, 0));
                QTest::mouseRelease(window(), Qt::LeftButton, {}, pulled + QPoint(20, 0));
            } else {
                QEvent deactivate(QEvent::WindowDeactivate);
                QCoreApplication::sendEvent(window(), &deactivate);
                QTest::mouseRelease(window(), Qt::LeftButton, {}, pulled);
            }
            QTRY_COMPARE(treeWidth(), originalTree);
            QCOMPARE(savedState().value(u"treeWidth"_s), originalSavedTree);
        }

        // Dual-pane split divider: Escape and WindowDeactivate both restore splitRatio without saving.
        auto* splitDivider = itemNamed(content(tab), u"FilesDivider"_s);
        const double originalRatio = page(tab)->splitRatio();
        const QVariant originalSavedRatio = savedState().value(u"splitRatio"_s);
        for (const bool byEscape : {true, false}) {
            QVERIFY(QQuickTest::qWaitForPolish(window()));
            const QPoint start = splitDivider->mapToScene(splitDivider->boundingRect().center()).toPoint();
            const QPoint pulled = start - QPoint(90, 0);
            QTest::mousePress(window(), Qt::LeftButton, {}, start);
            QTest::mouseMove(window(), pulled);
            QTRY_VERIFY(page(tab)->splitRatio() < originalRatio - 0.05);
            if (byEscape) {
                QTest::keyClick(window(), Qt::Key_Escape);
                QTest::mouseMove(window(), pulled - QPoint(20, 0));
                QTest::mouseRelease(window(), Qt::LeftButton, {}, pulled - QPoint(20, 0));
            } else {
                QEvent deactivate(QEvent::WindowDeactivate);
                QCoreApplication::sendEvent(window(), &deactivate);
                QTest::mouseRelease(window(), Qt::LeftButton, {}, pulled);
            }
            QTRY_COMPARE(page(tab)->splitRatio(), originalRatio);
            QCOMPARE(savedState().value(u"splitRatio"_s), originalSavedRatio);
        }
    }

    // Prevents a truncated transfer row from hiding its full source, destination, and status detail.
    void truncatedTransferRowShowsFullToolTip()
    {
        const QString longName = u"very_long_transfer_archive_filename_that_must_elide_in_narrow_window.tar.gz"_s;
        put(u"here/"_s + longName, "payload");
        const TabId tab = showServer();
        page(tab)->drop(0, row(tab, u"docs"_s), {QUrl::fromLocalFile(directory_->filePath(u"here/"_s + longName))}, {});
        QTRY_COMPARE(read(u"server/docs/"_s + longName), "payload");

        const TabId transfers = manager_->addTab(window_, {u"Transfers"_s, u"transfers"_s, {}});
        QTRY_VERIFY(itemNamed(content(transfers), u"TransfersList"_s));
        manager_->resizeWindow(window_, QSize(320, 480));
        QQuickItem* rowItem = nullptr;
        QTRY_VERIFY((rowItem = itemNamed(content(transfers), u"Transfer-"_s + longName)) && rowItem->property("truncated").toBool());
        const QString tipText = rowItem->property("tip").toString();
        QVERIFY(tipText.contains(longName));
        QVERIFY(tipText.contains(u"→"_s));
        QVERIFY(tipText.contains(u'\n'));

        QObject* tip = nullptr;
        for (auto* child : rowItem->findChildren<QObject*>(Qt::FindDirectChildrenOnly))
            if (child->inherits("QQuickToolTip")) tip = child;
        QVERIFY(tip);
        tip->setProperty("delay", 0);
        QVERIFY(QTest::qWaitForWindowActive(window()) && QQuickTest::qWaitForPolish(window()));
        QTRY_VERIFY([&] {
            const QPoint at = rowItem->mapToScene({rowItem->width() / 3, rowItem->height() / 2}).toPoint();
            QTest::mouseMove(window(), at - QPoint(4, 0));
            QTest::mouseMove(window(), at);
            return tip->property("opened").toBool();
        }());
        QCOMPARE(tip->property("text").toString(), tipText);
    }

    // Prevents FilesPage sort persistence from dropping across restarts and prevents
    // long path bars from eliding or failing to scroll horizontally from the right end.
    void remembersSortAcrossRestartsAndScrollsLongPathBar()
    {
        const QString deep = u"here/very_long_segment_alpha/very_long_segment_beta/very_long_segment_gamma/very_long_segment_delta/leaf_folder"_s;
        QVERIFY(QDir(directory_->path()).mkpath(deep));
        put(deep + u"/small.txt"_s, "1");
        put(deep + u"/large.txt"_s, QByteArray(2048, 'x'));

        manager_->resizeWindow(window_, QSize(480, 600));
        const TabId tab = show(LocalPlace::localId, deep);
        QTRY_VERIFY(file(tab, u"large.txt"_s));

        // Long path bar overflows, defaults to the far right (leaf visible), and scrolls left on wheel.
        QQuickItem* pathBar = nullptr;
        QTRY_VERIFY((pathBar = itemNamed(content(tab), u"FilesPath"_s)) && pathBar->property("contentWidth").toDouble() > pathBar->width());
        QTRY_VERIFY(pathBar->property("contentX").toDouble() > 0);
        QQuickItem* leaf = itemNamed(pathBar, u"FilesFolder/leaf_folder"_s);
        QVERIFY(leaf);
        QCOMPARE(leaf->property("text").toString(), u"leaf_folder"_s);
        const double atEndX = pathBar->property("contentX").toDouble();
        const QPointF barCenter = pathBar->mapToScene({pathBar->width() / 2, pathBar->height() / 2});
        QWheelEvent wheel(barCenter, window()->mapToGlobal(barCenter.toPoint()), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window(), &wheel);
        QTRY_VERIFY(pathBar->property("contentX").toDouble() < atEndX);

        // Sorting by Size (descending first) persists across restarts.
        page(tab)->sortByRole(0, u"size"_s);
        QCOMPARE(page(tab)->left()->sortedBy(), int(FileBrowser::Size));
        QVERIFY(page(tab)->left()->descending());
        end();
        start();
        const TabId after = show(LocalPlace::localId, deep);
        QTRY_VERIFY(file(after, u"large.txt"_s));
        QCOMPARE(page(after)->left()->sortedBy(), int(FileBrowser::Size));
        QVERIFY(page(after)->left()->descending());
    }

    // Prevents skipped directory links from disappearing from the TransfersPage detail text.
    void transfersPageListsSkippedFolderLinks()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"outside"_s));
        put(u"outside/nested.txt"_s, "outside");
        QVERIFY(QDir(directory_->path()).mkpath(u"here/pack/sub"_s));
        put(u"here/pack/ok.txt"_s, "ok");
        QVERIFY(linkFolder(directory_->filePath(u"here/pack/sub/loop"_s), directory_->filePath(u"outside"_s)));

        const TabId transfers = manager_->addTab(window_, {u"Transfers"_s, u"transfers"_s, {}});
        auto* model = qobject_cast<TransfersPage*>(content(transfers)->property("transfers").value<QObject*>());
        QVERIFY(model);
        files_->copyHere({directory_->filePath(u"here/pack"_s)}, directory_->filePath(u"server"_s), false);
        QTRY_COMPARE(files_->transfers().list().size(), 1);
        QTRY_COMPARE(files_->transfers().list().first().state, TransferQueue::State::Done);
        QTRY_COMPARE(model->rowCount(), 1);
        const auto roles = model->roleNames();
        const int detailRole = roles.key("detail");
        QTRY_VERIFY(model->data(model->index(0), detailRole).toString().contains(u"sub/loop"_s));
    }

    void bookmarkAndMaskCommandsAcceptArgumentsWithoutDialogs()
    {
        put(u"here/a.txt"_s, "one");
        put(u"here/b.log"_s, "two");
        put(u"here/c.log"_s, "three");
        const TabId tab = show(LocalPlace::localId, u"here"_s);
        QTRY_VERIFY(file(tab, u"a.txt"_s) && file(tab, u"b.log"_s) && file(tab, u"c.log"_s));

        // files.selectMatching / files.unselectMatching reject invalid masks and apply valid ones without SelectMaskDialog.
        for (const QVariant& bad : {QVariant(QString()), QVariant(u"*.txt|*.log|*.md"_s), QVariant(42)}) {
            QVERIFY(!manager_->execute(u"files.selectMatching"_s, {{u"mask"_s, bad}}));
            QVERIFY(!manager_->execute(u"files.unselectMatching"_s, {{u"mask"_s, bad}}));
        }
        QVERIFY(!dialog(u"SelectMaskDialog"_s));
        QCOMPARE(page(tab)->left()->selectedCount(), 0);

        QVERIFY(manager_->execute(u"files.selectMatching"_s, {{u"mask"_s, u"*.log"_s}}));
        QVERIFY(!dialog(u"SelectMaskDialog"_s));
        QCOMPARE(page(tab)->left()->selectedCount(), 2);

        QVERIFY(manager_->execute(u"files.unselectMatching"_s, {{u"mask"_s, u"b.*"_s}}));
        QVERIFY(!dialog(u"SelectMaskDialog"_s));
        QCOMPARE(page(tab)->left()->selectedCount(), 1);
        QCOMPARE(page(tab)->left()->selectedPaths().first().name(), "c.log"_ba);

        // files.bookmarks opens single and paired bookmarks by name without BookmarkPicker and rejects unknown names.
        const FilePath herePath = LocalFiles::path(directory_->filePath(u"here"_s));
        const FilePath serverPath = LocalFiles::path(directory_->filePath(u"server"_s));
        const QList<FileBookmark> saved{
            {.name = u"HereOnly"_s, .place = LocalPlace::localId, .folder = herePath},
            {.name = u"Work/Pair"_s, .place = LocalPlace::localId, .folder = herePath, .otherPlace = LocalPlace::localId, .otherFolder = serverPath},
        };
        QVERIFY(manager_->settings().setValue(u"files.bookmarks"_s, FileBookmark::toJson(saved)));

        const TabId fresh = show(LocalPlace::localId, u"server"_s);
        QVERIFY(!page(fresh)->right());
        for (const QVariant& bad : {QVariant(u"NoSuch"_s), QVariant(QString()), QVariant(7)})
            QVERIFY(!manager_->execute(u"files.bookmarks"_s, {{u"bookmark"_s, bad}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QCOMPARE(page(fresh)->left()->folder(), serverPath);

        QVERIFY(manager_->execute(u"files.bookmarks"_s, {{u"bookmark"_s, u"HereOnly"_s}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QTRY_COMPARE(page(fresh)->left()->folder(), herePath);
        QVERIFY(!page(fresh)->right());

        QVERIFY(manager_->execute(u"files.bookmarks"_s, {{u"bookmark"_s, u"Work/Pair"_s}}));
        QVERIFY(!picker(u"BookmarkPicker"_s));
        QTRY_VERIFY(page(fresh)->right());
        QTRY_COMPARE(page(fresh)->left()->folder(), herePath);
        QTRY_COMPARE(page(fresh)->right()->folder(), serverPath);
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
