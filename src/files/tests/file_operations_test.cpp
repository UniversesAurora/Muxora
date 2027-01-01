#include "files/file_operations.hpp"
#include "files/file_search.hpp"
#include "files/local_files.hpp"
#include "folder_link.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <map>
#include <utility>

using namespace muxora;
using namespace Qt::StringLiterals;

namespace {

// With permissions and ownership, which Windows does not have, and with what
// is called "link" being a link to a directory.
struct Files : LocalFiles {
    std::map<QByteArray, quint32> permissions;
    std::map<QByteArray, std::pair<QString, QString>> owners;
    std::map<QByteArray, FileError> permissionErrors;
    std::map<QByteArray, FileError> ownerErrors;
    std::map<QByteArray, FileError> listErrors;
    QByteArrayList operations;
    QByteArrayList listed;

    std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override
    {
        auto info = LocalFiles::stat(path, follow, error);
        if (info)
            *info = asHere(*info, path, follow);
        return info;
    }
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
    {
        listed << directory.name();
        if (const auto failed = listErrors.find(directory.name()); failed != listErrors.end()) {
            *error = failed->second;
            return false;
        }
        return LocalFiles::list(directory, [&](QList<FileInfo> infos) {
            for (FileInfo& info : infos)
                info = asHere(info, directory.child(info.name));
            return take(infos);
        }, error);
    }
    bool setPermissions(const FilePath& path, quint32 wanted, FileError* error) override
    {
        operations << "perm:" + path.name();
        if (const auto failed = permissionErrors.find(path.name()); failed != permissionErrors.end()) {
            *error = failed->second;
            return false;
        }
        permissions[path.name()] = wanted;
        return true;
    }
    bool setOwner(const FilePath& path, const QString& user, const QString& group, FileError* error) override
    {
        operations << "owner:" + path.name();
        if (const auto failed = ownerErrors.find(path.name()); failed != ownerErrors.end()) {
            *error = failed->second;
            return false;
        }
        owners[path.name()] = {user, group};
        return true;
    }

private:
    FileInfo asHere(FileInfo info, const FilePath& path, bool follow = false)
    {
        if (path.name() == "link" && !follow) {
            info.kind = FileInfo::Kind::Link;
            info.leadsToDirectory = true;
        }
        const auto known = permissions.find(path.name());
        info.permissions = known == permissions.end() ? 0 : known->second;
        return info;
    }
};

} // namespace

class FileOperationsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(QDir(directory_->path()).mkpath(u"top/below/link"_s));
        const std::pair<QString, QByteArray> contents[] = {
            {u"top/a"_s, "123"},
            {u"top/below/b"_s, "12345"},
            {u"top/below/link/inside"_s, QByteArray(100, 'x')},
        };
        for (const auto& [name, data] : contents) {
            QFile file(directory_->filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(data), data.size());
        }
        top_ = LocalFiles::path(directory_->filePath(u"top"_s));
    }

    void removesFoldersWithAllThatIsInThem()
    {
        LocalFiles files;
        FileError error;
        QVERIFY2(removeTree(files, top_, {}, &error), qPrintable(error.text));
        QVERIFY(QDir(directory_->path()).isEmpty());
        QVERIFY(removeTree(files, top_, {}, &error)); // It is gone, which is what was wanted.
    }

    void calculatesTreeSizeWithoutEnteringLinks()
    {
        Files files;
        FileError error;
        QList<TreeSize> updates;
        const auto total = sizeOfTree(files, top_, {}, [&](const TreeSize& current) { updates << current; }, &error);
        QVERIFY2(total, qPrintable(error.text));
        QCOMPARE(total->bytes, 8u);
        QCOMPARE(total->files, 3u); // With the link.
        QCOMPARE(total->folders, 2u);
        QCOMPARE(total->skipped, 0u);
        QVERIFY(!files.listed.contains("link"));
        QVERIFY(!updates.isEmpty());
        QCOMPARE(updates.last().bytes, total->bytes);

        const auto file = sizeOfTree(files, top_.child("a"), {}, {}, &error);
        QVERIFY(file);
        QCOMPARE(file->bytes, 3u);
    }

    void sizeOfTreeStopsAndHandlesDeniedDirectories()
    {
        Files files;
        FileError error;
        std::stop_source stop;
        QVERIFY(!sizeOfTree(files, top_, stop.get_token(), [&](const TreeSize&) { stop.request_stop(); }, &error));

        files.listErrors["below"] = {FileError::Kind::Denied, u"denied"_s};
        const auto partial = sizeOfTree(files, top_, {}, [](const TreeSize&) {}, &error);
        QVERIFY2(partial, qPrintable(error.text));
        QCOMPARE(partial->bytes, 3u);
        QCOMPARE(partial->files, 1u);
        QCOMPARE(partial->folders, 2u);
        QCOMPARE(partial->skipped, 1u);

        files.listErrors["top"] = {FileError::Kind::Denied, u"root denied"_s};
        QVERIFY(!sizeOfTree(files, top_, {}, [](const TreeSize&) {}, &error));
        QCOMPARE(error.kind, FileError::Kind::Denied);
    }

    void changesOnlyTheGivenPermissions()
    {
        Files files;
        files.permissions = {{"top", 0711}, {"below", 0700}, {"a", 0600}, {"b", 0755}};
        FileError error;
        QVERIFY(changePermissions(files, top_, {.set = 040, .clear = 01}, {}, &error));
        QCOMPARE(files.permissions, (std::map<QByteArray, quint32>{{"top", 0750}, {"below", 0700}, {"a", 0600}, {"b", 0755}}));
        QVERIFY(changePermissions(files, top_, {.set = 040, .below = true, .entersFolders = true}, {}, &error));
        // Not the link, nor what it leads to, also when the user chose it.
        QVERIFY(changePermissions(files, top_.child("below").child("link"), {.set = 07, .user = u"alice"_s}, {}, &error));
        QCOMPARE(files.permissions, (std::map<QByteArray, quint32>{{"top", 0750}, {"below", 0750}, {"a", 0640}, {"b", 0755}}));
        QVERIFY(files.owners.empty());
    }

    void goesOnWithTheOthersAfterAnError()
    {
        const QList<FilePath> paths{{"/a"}, {"/b"}, {"/c"}};
        QByteArrayList done;
        FileError::Kind kind = FileError::Kind::Denied;
        const auto work = [&](const FilePath& path, FileError* error) {
            done << path.name();
            *error = {kind, path.text()};
            return path.name() == "c";
        };
        FileError error;
        QVERIFY(!forEach(paths, {}, &error, work));
        QCOMPARE(done, (QByteArrayList{"a", "b", "c"}));
        QCOMPARE(error.text, u"/a"_s);

        done.clear();
        kind = FileError::Kind::Lost; // Would only fail again, for every one.
        QVERIFY(!forEach(paths, {}, &error, work));
        QCOMPARE(done, QByteArrayList{"a"});
    }

    void searchesEverythingBelow()
    {
        Files files;
        FileError error;
        QByteArrayList found;
        const auto take = [&](const QByteArray& path, const FileInfo&) {
            found << path;
            return true;
        };
        QCOMPARE(searchFiles(files, top_, take, [] {}, {}, &error), 0u);
        std::ranges::sort(found);
        QCOMPARE(found, (QByteArrayList{"a", "below", "below/b", "below/link"}));

        files.listed.clear();
        QCOMPARE(searchFiles(files, top_, [](const QByteArray&, const FileInfo&) { return false; }, [] {}, {}, &error), 0u);
        QCOMPARE(files.listed, QByteArrayList{"top"}); // Goes only where it is told to.

        files.listErrors["below"] = {FileError::Kind::Lost, u"lost"_s};
        QVERIFY(!searchFiles(files, top_, take, [] {}, {}, &error));
        QCOMPARE(error.kind, FileError::Kind::Lost);
    }

    void changesOwnerAndGroupBeforePermissions()
    {
        Files files;
        files.permissions = {{"top", 0755}, {"below", 0755}, {"a", 0644}, {"b", 0644}};
        FileError error;
        QVERIFY(changePermissions(files, top_,
                                  {.set = 04000, .below = true, .user = u"alice"_s, .group = u"staff"_s},
                                  {}, &error));
        const std::pair<QString, QString> expectedOwner{u"alice"_s, u"staff"_s};
        QCOMPARE(files.owners, (std::map<QByteArray, std::pair<QString, QString>>{
                                   {"top", expectedOwner}, {"below", expectedOwner}, {"a", expectedOwner}, {"b", expectedOwner}}));
        QCOMPARE(files.permissions, (std::map<QByteArray, quint32>{{"top", 04755}, {"below", 04755}, {"a", 04644}, {"b", 04644}}));
        // On every entry, ownership is set before permissions so chown cannot strip SUID/SGID.
        for (const QByteArray& name : {"top", "below", "a", "b"}) {
            const qsizetype ownerAt = files.operations.indexOf("owner:" + name);
            const qsizetype permAt = files.operations.indexOf("perm:" + name);
            QVERIFY(ownerAt >= 0 && permAt > ownerAt);
        }

        // Changing owner alone must not invoke setPermissions.
        files.operations.clear();
        QVERIFY(changePermissions(files, top_, {.below = true, .user = u"bob"_s}, {}, &error));
        QVERIFY(std::ranges::none_of(files.operations, [](const QByteArray& op) { return op.startsWith("perm:"); }));
        QCOMPARE(files.owners["a"], (std::pair<QString, QString>{u"bob"_s, QString()}));
    }

    void continuesAfterPartialFailureKeepingFirstError()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"top/locked"_s));
        Files files;
        files.permissions = {{"top", 0700}, {"below", 0700}, {"locked", 0700}, {"a", 0600}, {"b", 0600}};
        files.ownerErrors["top"] = {FileError::Kind::Denied, u"first failure"_s};
        files.permissionErrors["a"] = {FileError::Kind::Other, u"later failure"_s};
        files.listErrors["locked"] = {FileError::Kind::Denied, u"locked dir"_s};

        FileError error;
        QVERIFY(!changePermissions(files, top_, {.set = 040, .below = true, .user = u"alice"_s}, {}, &error));
        QCOMPARE(error.kind, FileError::Kind::Denied);
        QCOMPARE(error.text, u"first failure"_s);
        // The rest of the tree was still updated despite earlier failures.
        QCOMPARE(files.permissions["top"], 0740u);
        QCOMPARE(files.permissions["below"], 0740u);
        QCOMPARE(files.permissions["b"], 0640u);
        QCOMPARE(files.owners["below"].first, u"alice"_s);
        QCOMPARE(files.owners["b"].first, u"alice"_s);

        // A lost connection stops immediately rather than hammering the rest of the tree.
        Files dropped;
        dropped.ownerErrors["top"] = {FileError::Kind::Lost, u"connection lost"_s};
        QVERIFY(!changePermissions(dropped, top_, {.set = 040, .below = true, .user = u"alice"_s}, {}, &error));
        QCOMPARE(error.kind, FileError::Kind::Lost);
        QCOMPARE(dropped.operations, QByteArrayList{"owner:top"});
    }

    // Multi-level creation succeeds on missing or existing folders and refuses regular files.
    void makeDirectoriesCreatesParentsAndRefusesExistingFile()
    {
        LocalFiles files;
        FileError error;
        const FilePath nested = top_.child("new").child("deeper").child("leaf");
        QVERIFY2(makeDirectories(files, nested, &error), qPrintable(error.text));
        QVERIFY(QFileInfo(LocalFiles::native(nested)).isDir());
        QVERIFY2(makeDirectories(files, nested, &error), qPrintable(error.text));

        // Existing regular file at the destination or an intermediate segment must fail cleanly.
        QVERIFY(!makeDirectories(files, top_.child("a"), &error));
        QCOMPARE(error.kind, FileError::Kind::Exists);
        QVERIFY(!makeDirectories(files, top_.child("a").child("under"), &error));
        QCOMPARE(error.kind, FileError::Kind::Exists);
    }

    // Changing a link creates the replacement first and atomically swaps (or aside-swaps),
    // never losing the original link if creation or replacement fails.
    void replaceLinkAtomicallyAndWithFallback()
    {
        struct LinkFiles : LocalFiles {
            std::map<QByteArray, FilePath> links;
            bool allowAtomicReplace = true;
            bool failMakeLink = false;
            bool failFinalRename = false;

            std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override
            {
                if (links.contains(path.bytes))
                    return FileInfo{.name = path.name(), .kind = FileInfo::Kind::Link};
                return LocalFiles::stat(path, follow, error);
            }
            bool makeLink(const FilePath& link, const FilePath& target, FileError* error) override
            {
                if (failMakeLink) {
                    *error = {FileError::Kind::Denied, u"cannot link"_s};
                    return false;
                }
                if (links.contains(link.bytes)) {
                    *error = {FileError::Kind::Exists, u"exists"_s};
                    return false;
                }
                links[link.bytes] = target;
                return true;
            }
            std::optional<FilePath> linkTarget(const FilePath& link, FileError* error) override
            {
                if (const auto it = links.find(link.bytes); it != links.end())
                    return it->second;
                *error = {FileError::Kind::NotFound, u"missing"_s};
                return {};
            }
            bool rename(const FilePath& from, const FilePath& to, bool replace, FileError* error) override
            {
                if (replace && !allowAtomicReplace) {
                    *error = {FileError::Kind::Unsupported, u"no atomic replace"_s};
                    return false;
                }
                if (failFinalRename && from.name().contains(".linktmp")) {
                    *error = {FileError::Kind::Denied, u"rename refused"_s};
                    return false;
                }
                const auto it = links.find(from.bytes);
                if (it == links.end())
                    return LocalFiles::rename(from, to, replace, error);
                if (!replace && links.contains(to.bytes)) {
                    *error = {FileError::Kind::Exists, u"exists"_s};
                    return false;
                }
                const FilePath target = it->second;
                links.erase(it);
                links[to.bytes] = target;
                return true;
            }
            bool remove(const FilePath& path, bool directory, FileError* error) override
            {
                if (links.erase(path.bytes) > 0)
                    return true;
                return LocalFiles::remove(path, directory, error);
            }
        };

        LinkFiles files;
        const FilePath link = top_.child("current");
        files.links[link.bytes] = FilePath{"/old/target"};
        FileError error;

        // Atomic replace updates target and leaves no temporary link behind.
        QVERIFY2(replaceLink(files, link, FilePath{"/new/target"}, &error), qPrintable(error.text));
        QCOMPARE(files.links.size(), size_t(1));
        QCOMPARE(files.links.at(link.bytes), FilePath{"/new/target"});

        // Fallback aside-swap when atomic replace is unsupported.
        files.allowAtomicReplace = false;
        QVERIFY2(replaceLink(files, link, FilePath{"/fallback/target"}, &error), qPrintable(error.text));
        QCOMPARE(files.links.size(), size_t(1));
        QCOMPARE(files.links.at(link.bytes), FilePath{"/fallback/target"});

        // Creation failure keeps the original link untouched.
        files.failMakeLink = true;
        QVERIFY(!replaceLink(files, link, FilePath{"/never"}, &error));
        QCOMPARE(files.links.size(), size_t(1));
        QCOMPARE(files.links.at(link.bytes), FilePath{"/fallback/target"});

        // Final rename failure during aside-swap restores the original link and removes the temp link.
        files.failMakeLink = false;
        files.failFinalRename = true;
        QVERIFY(!replaceLink(files, link, FilePath{"/broken"}, &error));
        QCOMPARE(files.links.size(), size_t(1));
        QCOMPARE(files.links.at(link.bytes), FilePath{"/fallback/target"});
    }

    // Shared path resolution handles relative paths, "~", and mustExist vs missing destinations.
    void resolvesTypedPaths()
    {
        LocalPlace place;
        LocalFiles files;
        FileError error;
        const auto rel = resolvePath(place, files, u"below"_s, top_, true, &error);
        QVERIFY2(rel, qPrintable(error.text));
        QCOMPARE(*rel, top_.child("below"));

        const auto home = resolvePath(place, files, u"~"_s, top_, true, &error);
        QVERIFY2(home, qPrintable(error.text));
        QCOMPARE(*home, *files.home(&error));

        QVERIFY(!resolvePath(place, files, u"missing/sub"_s, top_, true, &error));
        const auto allowMissing = resolvePath(place, files, u"missing/sub"_s, top_, false, &error);
        QVERIFY(allowMissing);
        QCOMPARE(*allowMissing, top_.child("missing").child("sub"));
    }

    // Deleting or moving a link by its path must not reach what it points to,
    // in folders with a dot in front of their name too.
    void keepsALinkThatIsToBeMovedOrDeleted()
    {
        LocalPlace place;
        LocalFiles files;
        FileError error;
        QVERIFY(QDir(LocalFiles::native(top_)).mkpath(u".config/real"_s));
        const auto folder = files.resolve(top_.child(".config"), &error);
        QVERIFY2(folder, qPrintable(error.text));
        const FilePath link = folder->child("link");
        QVERIFY(linkFolder(LocalFiles::native(link), LocalFiles::native(folder->child("real"))));
        for (const QString& typed : {u".config/link"_s, u".config/link/"_s, u"./.config/link"_s}) {
            const auto entry = resolveEntry(place, files, typed, top_, &error);
            QVERIFY2(entry, qPrintable(error.text));
            QCOMPARE(*entry, link);
        }
        QVERIFY2(removeTree(files, link, {}, &error), qPrintable(error.text));
        QVERIFY(!files.stat(link, false, &error));
        QVERIFY(files.stat(folder->child("real"), false, &error));
    }

private:
    std::unique_ptr<QTemporaryDir> directory_;
    FilePath top_;
};

QTEST_GUILESS_MAIN(FileOperationsTest)
#include "file_operations_test.moc"
