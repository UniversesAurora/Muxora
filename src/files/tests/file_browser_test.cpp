#include "files/file_browser.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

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
    }

    void showsFoldersFirstThenByWhatIsAsked()
    {
        FileBrowser browser(place_, {});
        QTRY_COMPARE(names(browser), u"Album docs b File9 file10"_s);
        QCOMPARE(browser.folder(), place_->start);
        browser.sortBy(FileBrowser::Name);
        QCOMPARE(names(browser), u"docs Album file10 File9 b"_s);
        browser.sortBy(FileBrowser::Size);
        QCOMPARE(names(browser), u"Album docs file10 b File9"_s);
        browser.setShowsHidden(true);
        QCOMPARE(names(browser), u"Album docs file10 b File9 .hidden"_s);
        browser.setFilter(u"FILE"_s);
        QCOMPARE(names(browser), u"file10 File9"_s);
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

    void showsWhatWasChanged()
    {
        FileBrowser browser(place_, {});
        QTRY_VERIFY(!browser.busy());
        const auto make = [path = place_->start.child("new")](FileSystem& files, const std::stop_token&, FileError* error) {
            return files.makeDirectory(path, error);
        };
        QSignalSpy failed(&browser, &FileBrowser::changeFailed);
        browser.change(make, "new");
        QTRY_COMPARE(selected(browser), u"new"_s);
        QVERIFY(failed.isEmpty());
        browser.change(make);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(!failed[0][0].toString().isEmpty());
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
        *place_->losses = 1000;
        browser.refresh();
        QTRY_COMPARE(browser.problem(), u"lost"_s);
        *place_->losses = 0;
        browser.refresh();
        QTRY_COMPARE(browser.rowCount(), 5);
        QVERIFY(browser.problem().isEmpty());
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
