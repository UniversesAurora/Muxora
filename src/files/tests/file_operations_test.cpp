#include "files/file_operations.hpp"
#include "files/local_files.hpp"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>
#include <map>

using namespace muxora;
using namespace Qt::StringLiterals;

namespace {

// With permissions, which Windows does not have, and with what is called
// "link" being one to its content.
struct Files : LocalFiles {
    std::map<QByteArray, quint32> permissions;

    std::optional<FileInfo> stat(const FilePath& path, bool follow, FileError* error) override
    {
        auto info = LocalFiles::stat(path, follow, error);
        if (info)
            *info = asHere(*info, path);
        return info;
    }
    bool list(const FilePath& directory, const std::function<bool(QList<FileInfo>)>& take, FileError* error) override
    {
        return LocalFiles::list(directory, [&](QList<FileInfo> infos) {
            for (FileInfo& info : infos)
                info = asHere(info, directory.child(info.name));
            return take(infos);
        }, error);
    }
    bool setPermissions(const FilePath& path, quint32 wanted, FileError*) override
    {
        permissions[path.name()] = wanted;
        return true;
    }

private:
    FileInfo asHere(FileInfo info, const FilePath& path)
    {
        if (path.name() == "link")
            info.kind = FileInfo::Kind::Link;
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
        for (const QString& name : {u"top/a"_s, u"top/below/b"_s}) {
            QFile file(directory_->filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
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

private:
    std::unique_ptr<QTemporaryDir> directory_;
    FilePath top_;
};

QTEST_GUILESS_MAIN(FileOperationsTest)
#include "file_operations_test.moc"
