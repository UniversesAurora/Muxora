#include "files/file_browser.hpp"
#include "files/local_files.hpp"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QHash>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTime>
#include <QTimeZone>
#include <atomic>
#include <mutex>
#include <semaphore>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace muxora;
using namespace Qt::StringLiterals;

namespace {

// Starts in the directory of the test, and loses its connection as often as told.
struct Files : LocalFiles {
    FilePath start;
    std::shared_ptr<std::atomic_int> losses;

    std::optional<FilePath> home(FileError*) override { return start; }
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
    {
        if (losses->fetch_sub(1) > 0) {
            LocalFiles::list(directory, take, error); // It got as far as this.
            *error = {FileError::Kind::Lost, u"lost"_s};
            return false;
        }
        return LocalFiles::list(directory, take, error);
    }
};

struct Place : FilePlace {
    FilePath start;
    bool server = false;
    std::shared_ptr<std::atomic_int> losses = std::make_shared<std::atomic_int>(0);

    QString id() const override { return u"test"_s; }
    bool isServer() const override { return server; }
    QString text(const FilePath& path) const override { return LocalFiles::native(path); }
    FilePath path(const QString& text) const override { return LocalFiles::path(text); }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
    {
        auto files = std::make_shared<Files>();
        files->start = start;
        files->losses = losses;
        return files;
    }
};

// In-memory directory listing so tests can fix metadata (group, modified, size)
// without depending on host filesystem support or clock.
struct MemoryState {
    std::mutex mutex;
    FilePath homePath{"/root"};
    QHash<FilePath, QList<FileInfo>> folders;
    QHash<FilePath, FilePath> linkTargets;
    std::atomic_int linkTargetCalls = 0;
};

struct MemoryFiles : LocalFiles {
    std::shared_ptr<MemoryState> state;

    std::optional<FilePath> home(FileError*) override
    {
        std::scoped_lock lock(state->mutex);
        return state->homePath;
    }
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError*) override
    {
        QList<FileInfo> items;
        {
            std::scoped_lock lock(state->mutex);
            items = state->folders.value(directory);
        }
        take(std::move(items));
        return true;
    }
    std::optional<FileInfo> stat(const FilePath&, bool, FileError* error) override
    {
        *error = {FileError::Kind::NotFound, {}};
        return {};
    }
    std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) override
    {
        state->linkTargetCalls.fetch_add(1);
        std::scoped_lock lock(state->mutex);
        if (const auto it = state->linkTargets.constFind(link); it != state->linkTargets.cend())
            return *it;
        *error = {FileError::Kind::NotFound, {}};
        return {};
    }
};

struct MemoryPlace : FilePlace {
    std::shared_ptr<MemoryState> state = std::make_shared<MemoryState>();

    void setEntries(const FilePath& folder, QList<FileInfo> entries)
    {
        std::scoped_lock lock(state->mutex);
        state->folders.insert(folder, std::move(entries));
    }

    QString id() const override { return u"memory"_s; }
    bool isServer() const override { return true; }
    QString text(const FilePath& path) const override { return path.text(); }
    FilePath path(const QString& text) const override { return {text.toUtf8()}; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
    {
        auto files = std::make_shared<MemoryFiles>();
        files->state = state;
        return files;
    }
};

qint64 localDate(int year, int month, int day)
{
    return QDateTime(QDate(year, month, day), QTime(0, 0, 0), QTimeZone::LocalTime).toSecsSinceEpoch();
}

FileInfo makeFile(QByteArray name, quint64 size = 0, std::optional<qint64> modified = {},
                  std::optional<quint32> permissions = {}, QString userName = {}, std::optional<quint32> user = {},
                  QString groupName = {}, std::optional<quint32> group = {})
{
    const bool hidden = name.startsWith('.');
    return FileInfo{
        .name = std::move(name),
        .kind = FileInfo::Kind::File,
        .hidden = hidden,
        .size = size,
        .modified = modified,
        .permissions = permissions,
        .user = user,
        .group = group,
        .userName = std::move(userName),
        .groupName = std::move(groupName),
    };
}

FileInfo makeFolder(QByteArray name, std::optional<qint64> modified = {})
{
    return FileInfo{
        .name = std::move(name),
        .kind = FileInfo::Kind::Directory,
        .modified = modified,
    };
}

} // namespace

class FileBrowserTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        place_ = std::make_shared<Place>();
        place_->start = LocalFiles::path(directory_->path());
        const QDir directory(directory_->path());
        for (const QString& folder : {u"docs/deep"_s, u"Album"_s})
            QVERIFY(directory.mkpath(folder));
        put(u"file10"_s, 1);
        put(u"File9"_s, 3);
        put(u"b"_s, 2);
        put(u".hidden"_s, 4);
#ifdef Q_OS_WIN
        QVERIFY(SetFileAttributesW(reinterpret_cast<const wchar_t*>(directory.filePath(u".hidden"_s).utf16()), FILE_ATTRIBUTE_HIDDEN));
#endif
    }

    void showsFoldersFirstThenByWhatIsAsked()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(names(browser), u"Album docs b File9 file10"_s);
        QCOMPARE(browser.folder(), place_->start);
        browser.sortBy(FileBrowser::Name);
        QCOMPARE(names(browser), u"docs Album file10 File9 b"_s);
        browser.sortBy(FileBrowser::Size); // Size starts largest first.
        QCOMPARE(names(browser), u"Album docs File9 b file10"_s);
        browser.setShowsHidden(true);
        QCOMPARE(names(browser), u"Album docs .hidden File9 b file10"_s);
        browser.setFilter(u"FILE"_s);
        QCOMPARE(names(browser), u"File9 file10"_s);
    }

    // What is current and selected is told again, as the rows are others.
    void theSelectionFollowsTheFiles()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        browser.select(rowOf(browser, u"b"_s), FileBrowser::Only);
        browser.select(rowOf(browser, u"File9"_s), FileBrowser::Toggle);
        QSignalSpy told(&browser, &FileBrowser::selectionChanged);
        browser.sortBy(FileBrowser::Name);
        QCOMPARE(told.size(), 1);
        QCOMPARE(browser.current(), rowOf(browser, u"File9"_s));
        QCOMPARE(browser.selectedCount(), 2);
        browser.setFilter(u"b"_s); // Nothing is done to those that are not seen.
        QCOMPARE(told.size(), 2);
        QCOMPARE(browser.current(), -1);
        QCOMPARE(selected(browser), u"b"_s);
        QCOMPARE(browser.selectedCount(), 1);
        browser.setFilter({});
        QCOMPARE(browser.selectedCount(), 1);
    }

    void goesToAFolderBesideOneOfTheWay()
    {
        FileBrowser browser(place_, place_->start.child("docs").child("deep"));
        QSignalSpy found(&browser, &FileBrowser::besideFound);
        browser.findBeside(1);
        QTRY_COMPARE(found.size(), 1);
        QCOMPARE(found[0][0].toStringList(), QStringList({u"Album"_s, u"docs"_s}));
        QCOMPARE(found[0][1].toInt(), 1);
        browser.openBeside(0);
        QCOMPARE(browser.folder(), place_->start.child("Album"));
    }

    // Only the last findBeside() request emits besideFound() and populates openBeside().
    void findBesideAcceptsOnlyTheLastRequest()
    {
        struct Gate {
            std::atomic<bool> blockFirst{true};
            std::binary_semaphore entered{0};
            std::binary_semaphore proceed{0};
            std::shared_ptr<MemoryState> memory = std::make_shared<MemoryState>();
        };
        auto gate = std::make_shared<Gate>();
        gate->memory->folders.insert(FilePath{"/"}, {makeFolder("a"), makeFolder("b")});
        gate->memory->folders.insert(FilePath{"/a"}, {makeFolder("x"), makeFolder("y")});
        gate->memory->folders.insert(FilePath{"/a/x"}, {makeFolder("leaf")});
        gate->memory->folders.insert(FilePath{"/a/x/leaf"}, {});
        gate->memory->folders.insert(FilePath{"/b"}, {});

        struct SlowBesideFiles final : MemoryFiles {
            std::shared_ptr<Gate> gate;
            bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
            {
                if (directory == FilePath{"/a"} && gate->blockFirst.exchange(false)) {
                    gate->entered.release();
                    gate->proceed.acquire();
                }
                return MemoryFiles::list(directory, take, error);
            }
        };
        struct SlowBesidePlace final : FilePlace {
            std::shared_ptr<Gate> gate;
            QString id() const override { return u"slow-beside"_s; }
            bool isServer() const override { return true; }
            QString text(const FilePath& path) const override { return path.text(); }
            FilePath path(const QString& text) const override { return {text.toUtf8()}; }
            std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
            {
                auto files = std::make_shared<SlowBesideFiles>();
                files->state = gate->memory;
                files->gate = gate;
                return files;
            }
        };
        auto place = std::make_shared<SlowBesidePlace>();
        place->gate = gate;
        FileBrowser browser(place, FilePath{"/a/x/leaf"});
        QTRY_VERIFY(!browser.busy());

        bool released = false;
        const auto release = qScopeGuard([&] {
            if (!std::exchange(released, true))
                gate->proceed.release();
        });
        QSignalSpy found(&browser, &FileBrowser::besideFound);
        browser.findBeside(1); // Lists /a (blocks).
        gate->entered.acquire();
        browser.findBeside(2); // Supersedes with /.
        released = true;
        gate->proceed.release();

        QTRY_COMPARE(found.size(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0][0].toStringList(), QStringList({u"a"_s, u"b"_s}));
        QCOMPARE(found[0][1].toInt(), 0);
        browser.openBeside(1);
        QCOMPARE(browser.folder(), FilePath{"/b"});
    }

    void findsTheWayBack()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        browser.activate(rowOf(browser, u"docs"_s));
        QTRY_COMPARE(names(browser), u"deep"_s);
        QVERIFY(browser.canGoBack() && !browser.canGoForward());

        browser.up(); // Shows where one comes from.
        QTRY_COMPARE(selected(browser), u"docs"_s);
        browser.back();
        QTRY_COMPARE(names(browser), u"deep"_s);
        browser.back();
        QTRY_COMPARE(selected(browser), u"docs"_s);
        QVERIFY(!browser.canGoBack() && browser.canGoForward());
        browser.forward();
        QTRY_COMPARE(names(browser), u"deep"_s);

        browser.openAddress(u".."_s); // Another way from here.
        QTRY_COMPARE(browser.rowCount(), 5);
        QVERIFY(!browser.canGoForward());
    }

    void goesUpSeveralFoldersAtOnce()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        browser.openAddress(u"docs/deep"_s);
        QTRY_COMPARE(browser.names().last(), u"deep"_s);
        QCOMPARE(browser.names().at(browser.names().size() - 2), u"docs"_s);
        browser.up(2);
        QTRY_COMPARE(selected(browser), u"docs"_s);
        QCOMPARE(browser.folder(), place_->start);
    }

    void takesAddressesAsPeopleTypeThem_data()
    {
        QTest::addColumn<QString>("typed"); // {}: the directory of the test.
        QTest::addColumn<QString>("folder");
        QTest::addColumn<QString>("selected");
        QTest::newRow("home") << u"~"_s << u""_s << u""_s;
        QTest::newRow("below home") << u"~/docs/deep"_s << u"/docs/deep"_s << u""_s;
        QTest::newRow("relative") << u"docs"_s << u"/docs"_s << u""_s;
        QTest::newRow("whole, with a slash and spaces") << u" {}/docs/ "_s << u"/docs"_s << u""_s;
        QTest::newRow("dots") << u"{}/docs/../Album"_s << u"/Album"_s << u""_s;
        QTest::newRow("a file") << u"{}/file10"_s << u""_s << u"file10"_s;
    }
    void takesAddressesAsPeopleTypeThem()
    {
        QFETCH(QString, typed);
        QFETCH(QString, folder);
        QFETCH(QString, selected);
        FileBrowser browser(place_, {});
        QTRY_VERIFY(!browser.busy());
        browser.openAddress(typed.replace(u"{}"_s, directory_->path()));
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(browser.folder().text(), place_->start.text() + folder);
        QCOMPARE(this->selected(browser), selected);
    }

    void staysWhereItIsWhenThereIsNoSuchAddress()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        QSignalSpy failed(&browser, &FileBrowser::changeFailed);
        browser.openAddress(u"nothing"_s);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(browser.rowCount(), 5);
        QCOMPARE(browser.folder(), place_->start);
    }

    void aLateAddressDoesNotLeadAwayFromWhereTheUserWent()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        QSignalSpy failed(&browser, &FileBrowser::changeFailed);
        browser.openAddress(u"docs/deep"_s);
        browser.openAddress(u"not there"_s);
        browser.open(place_->start.child("Album"));
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(browser.folder(), place_->start.child("Album"));
        QVERIFY(failed.isEmpty());
    }

    void selectsAsListsDo()
    {
        FileBrowser browser(place_, {});
        QTRY_VERIFY(!browser.busy());
        browser.select(1, FileBrowser::Only);
        browser.select(3, FileBrowser::Range);
        QCOMPARE(selected(browser), u"docs b File9"_s);
        browser.select(0, FileBrowser::Range); // From where it began.
        QCOMPARE(selected(browser), u"Album docs"_s);
        browser.select(4, FileBrowser::Toggle);
        browser.select(0, FileBrowser::Toggle);
        QCOMPARE(selected(browser), u"docs file10"_s);
        browser.find(u"f"_s);
        QCOMPARE(selected(browser), u"File9"_s);
        browser.find(u"file1"_s);
        QCOMPARE(selected(browser), u"file10"_s);

        QVERIFY(QFile::remove(directory_->filePath(u"b"_s)));
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 4);
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(selected(browser), u"file10"_s);
    }

    void bandSelectionReplacesAddsAndInvertsCleanly()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        // Order: Album(0), docs(1), b(2), File9(3), file10(4)
        browser.selectBand({1, 2}, Qt::NoModifier, true);
        QCOMPARE(selected(browser), u"docs b"_s);
        // Shrinking band updates live without leaving earlier hits selected.
        browser.selectBand({2, 2}, Qt::NoModifier, false);
        QCOMPARE(selected(browser), u"b"_s);

        // Shift adds to the snapshot taken at the start of the drag.
        browser.selectBand({0, 0, 4, 4}, Qt::ShiftModifier, true);
        QCOMPARE(selected(browser), u"Album b file10"_s);
        browser.selectBand({4, 4}, Qt::ShiftModifier, false);
        QCOMPARE(selected(browser), u"b file10"_s);

        // Ctrl inverts against the snapshot; leaving an item restores its original state.
        browser.selectBand({2, 3}, Qt::ControlModifier, true);
        QCOMPARE(selected(browser), u"File9 file10"_s);
        browser.selectBand({3, 3}, Qt::ControlModifier, false);
        QCOMPARE(selected(browser), u"b File9 file10"_s);

        // Band current follows the dragged end, and cancelling restores selection, current and anchor.
        browser.select(1, FileBrowser::Only);
        QCOMPARE(browser.current(), 1);
        browser.selectBand({2, 4}, Qt::NoModifier, true, 2);
        QCOMPARE(selected(browser), u"b File9 file10"_s);
        QCOMPARE(browser.current(), 2);
        browser.cancelBand();
        QCOMPARE(selected(browser), u"docs"_s);
        QCOMPARE(browser.current(), 1);
        browser.select(3, FileBrowser::Range);
        QCOMPARE(selected(browser), u"docs b File9"_s);
    }

    void showsWhatWasChanged()
    {
        FileBrowser browser(place_, {});
        QTRY_VERIFY(!browser.busy());
        const auto make = [path = place_->start.child("new")](FileSystem& files, const std::stop_token&, FileError* error) {
            return files.makeDirectory(path, error);
        };
        QSignalSpy failed(&browser, &FileBrowser::changeFailed);
        browser.change(place_, make, "new");
        QTRY_COMPARE(selected(browser), u"new"_s);
        QVERIFY(failed.isEmpty());
        browser.change(place_, make);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(!failed[0][0].toString().isEmpty());

        // A question may be answered when another computer is shown already.
        browser.setPlace(std::make_shared<MemoryPlace>());
        QSignalSpy changed(&browser, &FileBrowser::changed);
        browser.change(place_, [path = place_->start.child("late")](FileSystem& files, const std::stop_token&, FileError* error) {
            return files.makeDirectory(path, error);
        });
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(changed[0][0].toString(), place_->id());
        QVERIFY(QFileInfo(directory_->filePath(u"late"_s)).isDir());
    }

    // What is done with a file takes its path from the folder.
    void knowsTheFolderBeforeItShowsFiles()
    {
        const auto place = std::make_shared<MemoryPlace>();
        place->setEntries(FilePath{"/root"}, {makeFile("a")});
        FileBrowser browser(place, {});
        QList<FilePath> folders;
        connect(&browser, &FileBrowser::modelReset, this, [&] {
            if (browser.rowCount() > 0)
                folders << browser.folder();
        });
        QTRY_VERIFY(!browser.busy());
        QVERIFY(!folders.isEmpty());
        QCOMPARE(folders.first(), FilePath{"/root"});
    }

    void localPathRoleIsOnlyPopulatedForLocalPlaces()
    {
        FileBrowser localBrowser(place_, {});
        QTRY_COMPARE(localBrowser.rowCount(), 5);
        const int row = rowOf(localBrowser, u"file10"_s);
        QCOMPARE(localBrowser.data(localBrowser.index(row), FileBrowser::LocalPathRole).toString(),
                 LocalFiles::native(place_->start.child("file10")));

        auto remotePlace = std::make_shared<Place>();
        remotePlace->start = place_->start;
        remotePlace->server = true;
        FileBrowser remoteBrowser(remotePlace, {});
        QTRY_COMPARE(remoteBrowser.rowCount(), 5);
        QVERIFY(remoteBrowser.data(remoteBrowser.index(rowOf(remoteBrowser, u"file10"_s)), FileBrowser::LocalPathRole).toString().isEmpty());
    }

    void connectsAgainWhenTheConnectionWasLost()
    {
        *place_->losses = 1;
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        *place_->losses = 1;
        browser.refresh();
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(browser.rowCount(), 5); // Each once.
        *place_->losses = 1000;
        browser.refresh();
        QTRY_COMPARE(browser.problem(), u"lost"_s);
        *place_->losses = 0;
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 5);
        QVERIFY(browser.problem().isEmpty());
    }

    void filtersByPlainTextOrMask_data()
    {
        QTest::addColumn<QString>("filter");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("expectProblem");

        QTest::newRow("plain substring") << u"log"_s << u"app.log debug.log"_s << false;
        QTest::newRow("comma stays plain substring") << u"note,1"_s << u"note,1.txt"_s << false;
        QTest::newRow("brackets stay plain substring") << u"[tag]"_s << u"z[tag].txt"_s << false;
        QTest::newRow("wildcard star keeps folders") << u"*.log"_s << u"build docs app.log debug.log"_s << false;
        QTest::newRow("wildcard question mark") << u"???.log"_s << u"build docs app.log"_s << false;
        QTest::newRow("semicolon list with escaped comma") << u"app.log; note,,1.txt"_s << u"build docs app.log note,1.txt"_s << false;
        QTest::newRow("exclude file and folder") << u"*.log | debug*; build/"_s << u"docs app.log"_s << false;
        QTest::newRow("size mask leaves folders visible") << u">1K"_s << u"build docs app.log"_s << false;
        QTest::newRow("time mask leaves folders visible") << u">=2026-01-01"_s << u"build docs app.log"_s << false;
        QTest::newRow("invalid mask reports problem without hiding") << u">bad"_s << u"build docs app.log debug.log note,1.txt z[tag].txt"_s << true;
    }

    void filtersByPlainTextOrMask()
    {
        QFETCH(QString, filter);
        QFETCH(QString, expected);
        QFETCH(bool, expectProblem);

        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("build", localDate(2020, 1, 1)),
            makeFolder("docs", localDate(2020, 1, 1)),
            makeFile("app.log", 2'048, localDate(2026, 6, 1)),
            makeFile("debug.log", 100, localDate(2024, 1, 1)),
            makeFile("note,1.txt", 200, localDate(2024, 1, 1)),
            makeFile("z[tag].txt", 300, localDate(2024, 1, 1)),
        });
        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 6);

        browser.setFilter(filter);
        QCOMPARE(names(browser), expected);
        QCOMPARE(!browser.filterProblem().isEmpty(), expectProblem);
        if (expectProblem) {
            browser.setFilter({});
            QVERIFY(browser.filterProblem().isEmpty());
        }
    }

    void exposesAndSortsExtensionAndGroupColumns()
    {
        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("dir.ext"),
            makeFile("Makefile", 10, {}, {}, {}, {}, u"wheel"_s, 10),
            makeFile(".bashrc", 10, {}, {}, {}, {}, u"staff"_s, 20),
            makeFile(".config.json", 10, {}, {}, {}, {}, u"admin"_s, 5),
            makeFile("archive.tar.gz", 10, {}, {}, {}, {}, {}, 100),
            makeFile("notes.TXT", 10, {}, {}, {}, {}, {}, 20),
            makeFile("trailing.", 10, {}, {}, {}, {}, {}, {}),
        });
        FileBrowser browser(memory, {});
        browser.setShowsHidden(true);
        QTRY_COMPARE(browser.rowCount(), 7);

        const auto extOf = [&](const QString& name) {
            return browser.data(browser.index(rowOf(browser, name)), FileBrowser::ExtensionRole).toString();
        };
        const auto groupOf = [&](const QString& name) {
            return browser.data(browser.index(rowOf(browser, name)), FileBrowser::GroupRole).toString();
        };
        QCOMPARE(extOf(u"dir.ext"_s), u""_s);
        QCOMPARE(extOf(u"Makefile"_s), u""_s);
        QCOMPARE(extOf(u".bashrc"_s), u""_s);
        QCOMPARE(extOf(u".config.json"_s), u"json"_s);
        QCOMPARE(extOf(u"archive.tar.gz"_s), u"gz"_s);
        QCOMPARE(extOf(u"notes.TXT"_s), u"TXT"_s);
        QCOMPARE(extOf(u"trailing."_s), u""_s);

        QCOMPARE(groupOf(u"Makefile"_s), u"wheel"_s);
        QCOMPARE(groupOf(u"archive.tar.gz"_s), u"100"_s);
        QCOMPARE(groupOf(u"trailing."_s), u""_s);

        browser.sortBy(FileBrowser::Extension);
        QVERIFY(!browser.descending());
        QCOMPARE(names(browser), u"dir.ext .bashrc Makefile trailing. archive.tar.gz .config.json notes.TXT"_s);
        browser.sortBy(FileBrowser::Extension);
        QVERIFY(browser.descending());
        QCOMPARE(names(browser), u"dir.ext notes.TXT .config.json archive.tar.gz .bashrc Makefile trailing."_s);

        // Named groups sort alphabetically; numeric-only groups sort numerically.
        memory->setEntries(FilePath{"/root"}, {
            makeFile("fWheel", 1, {}, {}, {}, {}, u"wheel"_s, 10),
            makeFile("fAdmin", 1, {}, {}, {}, {}, u"admin"_s, 20),
            makeFile("fStaff", 1, {}, {}, {}, {}, u"staff"_s, 5),
        });
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 3);
        QTRY_VERIFY(!browser.busy());
        browser.sortBy(FileBrowser::Group);
        QVERIFY(!browser.descending());
        QCOMPARE(names(browser), u"fAdmin fStaff fWheel"_s);

        memory->setEntries(FilePath{"/root"}, {
            makeFile("g100", 1, {}, {}, {}, {}, {}, 100),
            makeFile("g20", 1, {}, {}, {}, {}, {}, 20),
            makeFile("gNone", 1),
        });
        browser.refresh();
        QTRY_COMPARE(names(browser), u"gNone g20 g100"_s);
        QTRY_VERIFY(!browser.busy());
        browser.sortBy(FileBrowser::Group);
        QCOMPARE(names(browser), u"g100 g20 gNone"_s);
    }

    void firstSortDirectionDependsOnColumn_data()
    {
        QTest::addColumn<int>("column");
        QTest::addColumn<bool>("firstDescending");

        QTest::newRow("Size") << int(FileBrowser::Size) << true;
        QTest::newRow("Modified") << int(FileBrowser::Modified) << true;
        QTest::newRow("Name") << int(FileBrowser::Name) << false;
        QTest::newRow("Permissions") << int(FileBrowser::Permissions) << false;
        QTest::newRow("Owner") << int(FileBrowser::Owner) << false;
        QTest::newRow("Extension") << int(FileBrowser::Extension) << false;
        QTest::newRow("Group") << int(FileBrowser::Group) << false;
        QTest::newRow("Type") << int(FileBrowser::Type) << false;
        QTest::newRow("LinkTarget") << int(FileBrowser::LinkTarget) << false;
    }

    void firstSortDirectionDependsOnColumn()
    {
        QFETCH(int, column);
        QFETCH(bool, firstDescending);

        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        // Move off the target column first so the tested call is always a first click.
        if (column == FileBrowser::Name)
            browser.sortBy(FileBrowser::Size);
        browser.sortBy(column);
        QCOMPARE(browser.sortedBy(), column);
        QCOMPARE(browser.descending(), firstDescending);
        browser.sortBy(column);
        QCOMPARE(browser.descending(), !firstDescending);
    }

    void selectsByMaskInvertsAndMatchesExtension()
    {
        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("docs"),
            makeFolder("logs.log"),
            makeFile("app.log", 10),
            makeFile("debug.LOG", 20),
            makeFile("Makefile", 30),
            makeFile("README", 40),
        });
        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 6);

        // Mask selection: file mask selects only files, folder mask adds folders.
        QCOMPARE(browser.selectMatching(u"*.log"_s, true), QString());
        QCOMPARE(selected(browser), u"app.log debug.LOG"_s);
        QCOMPARE(browser.selectMatching(u"docs/"_s, true), QString());
        QCOMPARE(selected(browser), u"docs app.log debug.LOG"_s);
        QCOMPARE(browser.selectMatching(u"debug*"_s, false), QString());
        QCOMPARE(selected(browser), u"docs app.log"_s);

        // Invalid mask returns a reason and leaves selection unchanged.
        const QString reason = browser.selectMatching(u"*.log | a | b"_s, true);
        QVERIFY(!reason.isEmpty());
        QCOMPARE(selected(browser), u"docs app.log"_s);

        // Invert selection flips every shown item.
        browser.invertSelection();
        QCOMPARE(selected(browser), u"logs.log debug.LOG Makefile README"_s);

        // Same extension: case-insensitive, skips folders, works for extensionless files.
        browser.selectNone();
        browser.select(rowOf(browser, u"logs.log"_s), FileBrowser::Only);
        browser.selectSameExtension(true); // Current is a folder: no-op.
        QCOMPARE(selected(browser), u"logs.log"_s);

        browser.select(rowOf(browser, u"app.log"_s), FileBrowser::Only);
        browser.selectSameExtension(true);
        QCOMPARE(selected(browser), u"app.log debug.LOG"_s);
        browser.selectSameExtension(false);
        QCOMPARE(selected(browser), u""_s);

        browser.select(rowOf(browser, u"Makefile"_s), FileBrowser::Only);
        browser.selectSameExtension(true);
        QCOMPARE(selected(browser), u"Makefile README"_s);

        // Toggle current and advance: starts at row 0 when none, advances to next, stops at end.
        browser.selectNone();
        FileBrowser fresh(memory, {});
        QTRY_COMPARE(fresh.rowCount(), 6);
        QCOMPARE(fresh.current(), -1);
        fresh.toggleCurrentAndAdvance();
        QCOMPARE(selected(fresh), u"docs"_s);
        QCOMPARE(fresh.current(), 1);
        fresh.toggleCurrentAndAdvance();
        QCOMPARE(selected(fresh), u"docs logs.log"_s);
        QCOMPARE(fresh.current(), 2);
        fresh.select(5, FileBrowser::Only);
        fresh.toggleCurrentAndAdvance(); // Already selected at last row: unselects and stays at last row.
        QCOMPARE(selected(fresh), u""_s);
        QCOMPARE(fresh.current(), 5);
    }

    void restoresSelectionInSameFolderOnly()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(browser.rowCount(), 5);

        browser.select(rowOf(browser, u"b"_s), FileBrowser::Only);
        browser.select(rowOf(browser, u"File9"_s), FileBrowser::Toggle);

        // After clearing selection.
        browser.selectNone();
        QVERIFY(browser.canRestoreSelection());
        QCOMPARE(browser.selectedCount(), 0);
        browser.restoreSelection();
        QCOMPARE(selected(browser), u"b File9"_s);

        // After a file operation replaces selection and one of the saved files is gone.
        QVERIFY(QFile::remove(directory_->filePath(u"b"_s)));
        browser.change(place_, [path = place_->start.child("created")](FileSystem& files, const std::stop_token&, FileError* error) {
            return files.makeDirectory(path, error);
        }, "created");
        QTRY_COMPARE(selected(browser), u"created"_s);
        browser.restoreSelection(); // Only surviving names are restored.
        QCOMPARE(selected(browser), u"File9"_s);

        // After refresh removes the whole selection and the file later returns.
        QVERIFY(QFile::remove(directory_->filePath(u"File9"_s)));
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 4);
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(browser.selectedCount(), 0);
        put(u"File9"_s, 3);
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 5);
        QTRY_VERIFY(!browser.busy());
        browser.restoreSelection();
        QCOMPARE(selected(browser), u"File9"_s);

        // Leaving the folder clears the saved selection.
        browser.activate(rowOf(browser, u"docs"_s));
        QTRY_COMPARE(names(browser), u"deep"_s);
        QVERIFY(!browser.canRestoreSelection());
        browser.restoreSelection();
        QCOMPARE(browser.selectedCount(), 0);
    }

    void tracksCountsAndSizesAcrossFilterHideAndSelection()
    {
        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("docs"),
            makeFile("a.txt", 100),
            makeFile("b.txt", 250),
            makeFile("c.log", 400),
            makeFile(".secret", 500),
            makeFile(".env", 50),
        });
        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 4);

        QCOMPARE(browser.hiddenCount(), 2);
        QCOMPARE(browser.filteredCount(), 0);
        QCOMPARE(browser.shownSize(), quint64(750));
        QCOMPARE(browser.selectedSize(), quint64(0));

        // Selection operations keep selectedSize accurate incrementally.
        browser.select(rowOf(browser, u"docs"_s), FileBrowser::Only);
        QCOMPARE(browser.selectedSize(), quint64(0)); // Folders do not add to file size.
        browser.select(rowOf(browser, u"a.txt"_s), FileBrowser::Toggle);
        QCOMPARE(browser.selectedSize(), quint64(100));
        browser.select(rowOf(browser, u"c.log"_s), FileBrowser::Range);
        QCOMPARE(browser.selectedSize(), quint64(750));
        browser.toggleCurrentAndAdvance();
        QCOMPARE(browser.selectedSize(), quint64(350));
        browser.invertSelection();
        QCOMPARE(browser.selectedSize(), quint64(400));
        browser.selectAll();
        QCOMPARE(browser.selectedSize(), browser.shownSize());

        // Filter hides c.log and updates filteredCount, shownSize, selectedSize.
        browser.setFilter(u"*.txt"_s);
        QCOMPARE(browser.hiddenCount(), 2);
        QCOMPARE(browser.filteredCount(), 1);
        QCOMPARE(browser.shownSize(), quint64(350));
        QCOMPARE(browser.selectedSize(), quint64(350));

        // Showing hidden files moves them out of hiddenCount (and into filteredCount if filtered).
        browser.setShowsHidden(true);
        QCOMPARE(browser.hiddenCount(), 0);
        QCOMPARE(browser.filteredCount(), 3);
        browser.setFilter({});
        QCOMPARE(browser.filteredCount(), 0);
        QCOMPARE(browser.shownSize(), quint64(1'300));

        // Refreshing when a selected file grows updates both shownSize and selectedSize.
        browser.select(rowOf(browser, u"a.txt"_s), FileBrowser::Only);
        QCOMPARE(browser.selectedSize(), quint64(100));
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("docs"),
            makeFile("a.txt", 900),
            makeFile("b.txt", 250),
        });
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 3);
        QTRY_VERIFY(!browser.busy());
        QCOMPARE(browser.shownSize(), quint64(1'150));
        QCOMPARE(browser.selectedSize(), quint64(900));
    }

    void fallsBackToClosestSurvivingItemAfterRefresh_data()
    {
        QTest::addColumn<QString>("initialCurrent");
        QTest::addColumn<QStringList>("remaining");
        QTest::addColumn<QString>("expectedCurrent");

        QTest::newRow("surviving current stays") << u"c"_s << QStringList{u"a"_s, u"b"_s, u"c"_s, u"d"_s, u"e"_s} << u"c"_s;
        QTest::newRow("middle removed prefers next") << u"c"_s << QStringList{u"a"_s, u"b"_s, u"d"_s, u"e"_s} << u"d"_s;
        QTest::newRow("block around current removed prefers next at equal distance") << u"c"_s << QStringList{u"a"_s, u"e"_s} << u"e"_s;
        QTest::newRow("tail removed falls back to previous") << u"c"_s << QStringList{u"a"_s, u"b"_s} << u"b"_s;
        QTest::newRow("last item removed falls back to previous") << u"e"_s << QStringList{u"a"_s, u"b"_s, u"c"_s, u"d"_s} << u"d"_s;
        QTest::newRow("all removed leaves no current") << u"c"_s << QStringList{} << u""_s;
    }

    void fallsBackToClosestSurvivingItemAfterRefresh()
    {
        QFETCH(QString, initialCurrent);
        QFETCH(QStringList, remaining);
        QFETCH(QString, expectedCurrent);

        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFile("a"), makeFile("b"), makeFile("c"), makeFile("d"), makeFile("e"),
        });
        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 5);
        browser.select(rowOf(browser, initialCurrent), FileBrowser::Only);

        QList<FileInfo> next;
        for (const QString& name : remaining)
            next << makeFile(name.toUtf8());
        memory->setEntries(FilePath{"/root"}, next);
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), int(remaining.size()));
        QTRY_VERIFY(!browser.busy());

        if (expectedCurrent.isEmpty()) {
            QCOMPARE(browser.current(), -1);
        } else {
            QCOMPARE(browser.current(), rowOf(browser, expectedCurrent));
            if (expectedCurrent != initialCurrent)
                QCOMPARE(browser.selectedCount(), 0); // Fallback moves focus without selecting an unselected item.
        }
    }

    // Prevents Type and LinkTarget columns from failing to classify/sort entries or fetching link targets while hidden.
    void exposesTypeAndLazilyLoadsLinkTargetColumns()
    {
        auto memory = std::make_shared<MemoryPlace>();
        FileInfo linkA{.name = "linkA", .kind = FileInfo::Kind::Link};
        FileInfo linkB{.name = "linkB", .kind = FileInfo::Kind::Link};
        memory->setEntries(FilePath{"/root"}, {
            makeFolder("docs"),
            makeFile("notes.txt", 10),
            makeFile("photo.png", 20),
            makeFile("custom.qxz9", 30),
            linkA,
            linkB,
        });
        {
            std::scoped_lock lock(memory->state->mutex);
            memory->state->linkTargets.insert(FilePath{"/root/linkA"}, FilePath{"/z/target"});
            memory->state->linkTargets.insert(FilePath{"/root/linkB"}, FilePath{"/a/target"});
        }

        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 6);
        QTRY_VERIFY(!browser.busy());

        // Hidden LinkTarget column must not issue linkTarget() calls.
        QCOMPARE(memory->state->linkTargetCalls.load(), 0);
        QCOMPARE(browser.data(browser.index(rowOf(browser, u"linkA"_s)), FileBrowser::LinkTargetRole).toString(), QString());

        const auto typeOf = [&](const QString& name) {
            return browser.data(browser.index(rowOf(browser, name)), FileBrowser::TypeRole).toString();
        };
        QVERIFY(!typeOf(u"docs"_s).isEmpty());
        QVERIFY(!typeOf(u"notes.txt"_s).isEmpty());
        QVERIFY(!typeOf(u"photo.png"_s).isEmpty());
        QVERIFY(typeOf(u"custom.qxz9"_s).contains(u"QXZ9"_s));
        QVERIFY(typeOf(u"docs"_s) != typeOf(u"notes.txt"_s));
        QVERIFY(typeOf(u"linkA"_s) != typeOf(u"docs"_s));
        QVERIFY(typeOf(u"notes.txt"_s) != typeOf(u"photo.png"_s));

        // Enabling link targets loads them asynchronously and allows sorting by target.
        browser.setWantsLinkTargets(true);
        QTRY_COMPARE(browser.data(browser.index(rowOf(browser, u"linkA"_s)), FileBrowser::LinkTargetRole).toString(), u"/z/target"_s);
        QCOMPARE(browser.data(browser.index(rowOf(browser, u"linkB"_s)), FileBrowser::LinkTargetRole).toString(), u"/a/target"_s);

        browser.sortBy(FileBrowser::LinkTarget);
        QVERIFY(!browser.descending());
        QVERIFY(rowOf(browser, u"linkB"_s) < rowOf(browser, u"linkA"_s));
    }

    // Prevents selectNames() from selecting hidden/filtered files or losing saved selection for restoreSelection().
    void selectNamesFiltersToShownAndPreservesRestore()
    {
        auto memory = std::make_shared<MemoryPlace>();
        memory->setEntries(FilePath{"/root"}, {
            makeFile("a.txt", 10),
            makeFile("b.txt", 20),
            makeFile(".secret", 30),
        });
        FileBrowser browser(memory, {});
        QTRY_COMPARE(browser.rowCount(), 2);

        browser.selectAll();
        QCOMPARE(selected(browser), u"a.txt b.txt"_s);
        browser.selectNames({"a.txt", ".secret", "missing"});
        QCOMPARE(selected(browser), u"a.txt"_s);
        QVERIFY(browser.canRestoreSelection());
        browser.restoreSelection();
        QCOMPARE(selected(browser), u"a.txt b.txt"_s);
    }

private:
    void put(const QString& name, int size)
    {
        QFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(QByteArray(size, 'x')) == size);
    }
    static QString names(const FileBrowser& browser)
    {
        QStringList names;
        for (int row = 0; row < browser.rowCount(); ++row)
            names << browser.data(browser.index(row), FileBrowser::NameRole).toString();
        return names.join(u' ');
    }
    static int rowOf(const FileBrowser& browser, const QString& name) { return int(names(browser).split(u' ').indexOf(name)); }
    static QString selected(const FileBrowser& browser)
    {
        QStringList names;
        for (const FileInfo& info : browser.selected())
            names << QString::fromUtf8(info.name);
        return names.join(u' ');
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::shared_ptr<Place> place_;
};

QTEST_GUILESS_MAIN(FileBrowserTest)
#include "file_browser_test.moc"
