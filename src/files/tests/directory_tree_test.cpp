#include "files/directory_tree.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <mutex>

using namespace muxora;
using namespace Qt::StringLiterals;

namespace {

struct TreeMemoryState {
    std::mutex mutex;
    QHash<FilePath, QList<FileInfo>> folders;
    QSet<FilePath> denied;
    std::atomic_int listCalls = 0;
};

struct TreeMemoryFiles : LocalFiles {
    std::shared_ptr<TreeMemoryState> state;

    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
    {
        state->listCalls.fetch_add(1);
        QList<FileInfo> items;
        {
            std::scoped_lock lock(state->mutex);
            if (state->denied.contains(directory)) {
                *error = {FileError::Kind::Denied, u"denied"_s};
                return false;
            }
            items = state->folders.value(directory);
        }
        take(std::move(items));
        return true;
    }
};

struct TreeMemoryPlace : FilePlace {
    std::shared_ptr<TreeMemoryState> state = std::make_shared<TreeMemoryState>();
    QString placeId = u"server"_s;

    void setEntries(const FilePath& folder, QList<FileInfo> entries)
    {
        std::scoped_lock lock(state->mutex);
        state->folders.insert(folder, std::move(entries));
    }
    void deny(const FilePath& folder)
    {
        std::scoped_lock lock(state->mutex);
        state->denied.insert(folder);
    }

    QString id() const override { return placeId; }
    bool isServer() const override { return true; }
    QString text(const FilePath& path) const override { return path.text(); }
    FilePath path(const QString& text) const override { return {text.toUtf8()}; }
    std::shared_ptr<FileSystem> open(const std::stop_token&, FileError*) override
    {
        auto files = std::make_shared<TreeMemoryFiles>();
        files->state = state;
        return files;
    }
};

FileInfo dirInfo(QByteArray name, bool hidden = false)
{
    return FileInfo{.name = std::move(name), .kind = FileInfo::Kind::Directory, .hidden = hidden};
}

FileInfo fileInfo(QByteArray name)
{
    return FileInfo{.name = std::move(name), .kind = FileInfo::Kind::File};
}

QStringList rowNames(const DirectoryTreeModel& model)
{
    QStringList out;
    for (int i = 0; i < model.rowCount(); ++i)
        out << model.data(model.index(i), DirectoryTreeModel::NameRole).toString();
    return out;
}

} // namespace

class DirectoryTreeTest : public QObject {
    Q_OBJECT

private slots:
    // Prevents a closed or auto-collapsed tree from issuing background directory listings.
    void doesNoWorkWhileInactive()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("home"), dirInfo("var")});
        place->setEntries(FilePath{"/home"}, {dirInfo("me")});

        DirectoryTreeModel tree;
        tree.setLocation(place, FilePath{"/home/me"}, false);
        QCOMPARE(tree.rowCount(), 0);
        QCOMPARE(place->state->listCalls.load(), 0);

        tree.setActive(true);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"home"_s, u"me"_s, u"var"_s}));
        QCOMPARE(tree.current(), 2);
        QCOMPARE(tree.pathAt(tree.current()), FilePath{"/home/me"});
    }

    // Prevents files from appearing in the tree and ensures children are loaded lazily on demand.
    void listsOnlyDirectoriesAndLoadsChildrenLazily()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("etc"), dirInfo("srv"), fileInfo("readme.txt")});
        place->setEntries(FilePath{"/etc"}, {fileInfo("hosts")}); // Empty of subdirectories.
        place->setEntries(FilePath{"/srv"}, {dirInfo("app"), dirInfo(".secret", true), fileInfo("index.html")});
        place->setEntries(FilePath{"/srv/app"}, {dirInfo("bin")});

        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"/"}, false);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"etc"_s, u"srv"_s}));
        // Only "/" was listed so far; neither /etc nor /srv was touched.
        QCOMPARE(place->state->listCalls.load(), 1);

        // Expanding /etc reveals it has no child folders and clears hasChildren.
        tree.toggle(1);
        QTRY_VERIFY(!tree.data(tree.index(1), DirectoryTreeModel::HasChildrenRole).toBool());
        QCOMPARE(rowNames(tree), (QStringList{u"/"_s, u"etc"_s, u"srv"_s}));

        // Expanding /srv lists only visible subdirectories, skipping files and hidden folders.
        tree.toggle(2);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"etc"_s, u"srv"_s, u"app"_s}));
        QCOMPARE(tree.data(tree.index(3), DirectoryTreeModel::DepthRole).toInt(), 2);

        // Navigating to a hidden folder still shows that path in the tree.
        tree.setLocation(place, FilePath{"/srv/.secret"}, false);
        QTRY_COMPARE(tree.pathAt(tree.current()), FilePath{"/srv/.secret"});
    }

    // Prevents Left/Right keyboard tree navigation from breaking expand, child descent, collapse or parent ascent.
    void keyboardExpandCollapseAndParentNavigation()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("a"), dirInfo("b")});
        place->setEntries(FilePath{"/a"}, {dirInfo("sub")});
        place->setEntries(FilePath{"/a/sub"}, {dirInfo("leaf")});

        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"/"}, false);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"a"_s, u"b"_s}));

        // Right on closed "a" expands it in place.
        QCOMPARE(tree.expandOrChild(1), 1);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"a"_s, u"sub"_s, u"b"_s}));

        // Right on open "a" moves down to its first child "sub".
        QCOMPARE(tree.expandOrChild(1), 2);

        // Left on closed "sub" jumps up to parent "a".
        QCOMPARE(tree.collapseOrParent(2), 1);

        // Left on open "a" collapses it in place.
        QCOMPARE(tree.collapseOrParent(1), 1);
        QCOMPARE(rowNames(tree), (QStringList{u"/"_s, u"a"_s, u"b"_s}));
    }

    // What is typed for a bookmark need not start at the top.
    void showsTheTopForAFolderThatIsNoWhole()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("home")});
        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"projects/one"}, false);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"home"_s}));
        QCOMPARE(tree.current(), -1);
    }

    void readsAgainWhatChangedWhileItWasHidden()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("home")});
        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"/"}, false);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"home"_s}));

        tree.setActive(false);
        place->setEntries(FilePath{"/"}, {dirInfo("home"), dirInfo("new")});
        tree.refresh(place->id(), {});
        QCOMPARE(place->state->listCalls.load(), 1);
        tree.setActive(true);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"home"_s, u"new"_s}));
    }

    // Prevents a permission-denied parent directory from hiding a readable child folder in the tree.
    void followsFolderBelowUnlistableParent()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("home")});
        place->deny(FilePath{"/home"});
        place->setEntries(FilePath{"/home/me"}, {dirInfo("docs")});

        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"/home/me/docs"}, false);
        QTRY_COMPARE(tree.pathAt(tree.current()), FilePath{"/home/me/docs"});
        QCOMPARE(rowNames(tree), (QStringList{u"/"_s, u"home"_s, u"me"_s, u"docs"_s}));
    }

    // Prevents refreshing a folder after creation/deletion from collapsing expanded sibling subtrees.
    void refreshUpdatesChildrenWhilePreservingExpandedSubtrees()
    {
        auto place = std::make_shared<TreeMemoryPlace>();
        place->setEntries(FilePath{"/"}, {dirInfo("a")});
        place->setEntries(FilePath{"/a"}, {dirInfo("keep")});
        place->setEntries(FilePath{"/a/keep"}, {dirInfo("deep")});

        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(place, FilePath{"/a/keep/deep"}, false);
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"a"_s, u"keep"_s, u"deep"_s}));

        place->setEntries(FilePath{"/a"}, {dirInfo("added"), dirInfo("keep")});
        tree.refresh(place->id(), FilePath{"/a"});
        QTRY_COMPARE(rowNames(tree), (QStringList{u"/"_s, u"a"_s, u"added"_s, u"keep"_s, u"deep"_s}));
    }

    // Prevents Windows local drive roots from breaking ancestor expansion and selection.
    void followsRealLocalFolder()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkpath(u"alpha/beta"_s));
        QVERIFY(QDir(dir.path()).mkpath(u"alpha/other"_s));
        QFile file(dir.filePath(u"alpha/ignore.txt"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();

        auto local = std::make_shared<LocalPlace>();
        const FilePath target = LocalFiles::path(dir.filePath(u"alpha/beta"_s));
        DirectoryTreeModel tree;
        tree.setActive(true);
        tree.setLocation(local, target, false);
        QTRY_VERIFY(rowNames(tree).contains(u"other"_s));
        QVERIFY(tree.current() >= 0);
        QCOMPARE(tree.pathAt(tree.current()), target);
        // The file inside alpha must not appear as a tree row.
        QVERIFY(!rowNames(tree).contains(u"ignore.txt"_s));
    }
};

QTEST_GUILESS_MAIN(DirectoryTreeTest)
#include "directory_tree_test.moc"
