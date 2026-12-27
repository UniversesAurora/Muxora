#include "files/file_operations.hpp"
#include "files/file_search.hpp"
#include "files/local_files.hpp"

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
            *info = asHere(*info, path);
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
    FileInfo asHere(FileInfo info, const FilePath& path)
    {
        if (path.name() == "link") {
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
        // The link has none.
        QCOMPARE(files.permissions, (std::map<QByteArray, quint32>{{"top", 0750}, {"below", 0750}, {"a", 0640}, {"b", 0755}}));
    }

    void searchesEverythingBelow()
    {
        Files files;
        FileError error;
        QByteArrayList found;
        const auto take = [&](const QByteArray& path, const FileInfo&) { found << path; };
        QCOMPARE(searchFiles(files, top_, take, [] {}, {}, &error), 0u);
        std::ranges::sort(found);
        QCOMPARE(found, (QByteArrayList{"a", "below", "below/b", "below/link"}));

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

private:
    std::unique_ptr<QTemporaryDir> directory_;
    FilePath top_;
};

QTEST_GUILESS_MAIN(FileOperationsTest)
#include "file_operations_test.moc"
