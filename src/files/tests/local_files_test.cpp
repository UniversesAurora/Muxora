#include "files/local_files.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QtGlobal>
#include <map>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace muxora;
using namespace Qt::StringLiterals;

// What only the files of this computer have. The rest is in file_system_test.
class LocalFilesTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
#ifndef Q_OS_WIN
        QSKIP("There are neither drives nor names that are not allowed.");
#endif
    }

    void namesOfOtherSystems_data()
    {
        QTest::addColumn<QByteArray>("name");
        QTest::addColumn<QByteArray>("here");
        QTest::newRow("usual") << "a b.中文"_ba << "a b.中文"_ba;
        QTest::newRow("characters") << "a:b?\\"_ba << "a%3Ab%3F%5C"_ba;
        QTest::newRow("end") << "a."_ba << "a%2E"_ba;
        QTest::newRow("device") << "Con.txt"_ba << "%43on.txt"_ba;
        QTest::newRow("not a device") << "console"_ba << "console"_ba;
        QTest::newRow("no text") << "\xe4\xff"_ba << "%E4%FF"_ba;
    }
    void namesOfOtherSystems()
    {
        QFETCH(QByteArray, name);
        QFETCH(QByteArray, here);
        QCOMPARE(LocalFiles().nameFor(name), here);
    }

    void drivesHaveAPlace()
    {
        LocalFiles files;
        FileError error;
        const QString home = QDir::toNativeSeparators(QDir::homePath());
        FilePath path = LocalFiles::path(home);
        QCOMPARE(LocalFiles::native(path), home);
        while (path.parent().bytes != "/")
            path = path.parent();
        QCOMPARE(LocalFiles::native(path), home.first(3));
        QByteArrayList drives;
        QVERIFY(files.list(path.parent(), [&](const QList<FileInfo>& found) {
            for (const FileInfo& drive : found)
                drives << drive.name;
            return true;
        }, &error));
        QVERIFY(drives.contains(path.name()));
        QVERIFY(files.list(path, [](const QList<FileInfo>&) { return false; }, &error));
    }

    void hidesWhatWindowsHides()
    {
#ifdef Q_OS_WIN
        QTemporaryDir directory;
        for (const QString& name : {u"shown"_s, u".shown"_s, u"hidden"_s})
            QVERIFY(QDir(directory.path()).mkdir(name));
        QVERIFY(SetFileAttributesW(reinterpret_cast<const wchar_t*>(directory.filePath(u"hidden"_s).utf16()), FILE_ATTRIBUTE_HIDDEN));
        LocalFiles files;
        FileError error;
        std::map<QByteArray, bool> hidden;
        QVERIFY(files.list(LocalFiles::path(directory.path()), [&](const QList<FileInfo>& part) {
            for (const FileInfo& info : part)
                hidden[info.name] = info.hidden;
            return true;
        }, &error));
        QCOMPARE(hidden, (std::map<QByteArray, bool>{{"shown", false}, {".shown", false}, {"hidden", true}}));
#endif
    }

    void checksumsMatchStandardDigests_data()
    {
        QTest::addColumn<FileSystem::Checksum>("algorithm");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("md5-empty") << QCryptographicHash::Md5 << ""_ba << "d41d8cd98f00b204e9800998ecf8427e"_ba;
        QTest::newRow("sha1-abc") << QCryptographicHash::Sha1 << "abc"_ba << "a9993e364706816aba3e25717850c26c9cd0d89d"_ba;
        QTest::newRow("sha256-crlf") << QCryptographicHash::Sha256 << "a\r\nb"_ba
                                     << "18745f36a05e29072709042d6062ce54f1b08ff36c27ba80c39f81fb010c8ce2"_ba;
        QTest::newRow("sha512-abc") << QCryptographicHash::Sha512 << "abc"_ba
                                    << "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                                       "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"_ba;
        QTest::newRow("sha256-multichunk") << QCryptographicHash::Sha256 << QByteArray(150'000, 'z')
                                           << "82d7c3408941ca2a1bd0df86386e6c9a10a848953caabbf8c0e54de48d5e94ff"_ba;
    }

    void checksumsMatchStandardDigests()
    {
        QFETCH(FileSystem::Checksum, algorithm);
        QFETCH(QByteArray, content);
        QFETCH(QByteArray, expected);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(u"sample"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
        file.close();

        LocalFiles files;
        FileError error;
        const FilePath path = LocalFiles::path(file.fileName());
        const auto digest = files.checksum(path, algorithm, {}, &error);
        QVERIFY2(digest, qPrintable(error.text));
        QCOMPARE(*digest, expected);
    }

    void checksumRejectsDirectoryMissingAndStopped()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(u"sample"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("abc"), 3);
        file.close();

        LocalFiles files;
        FileError error;
        QVERIFY(!files.checksum(LocalFiles::path(dir.path()), QCryptographicHash::Sha256, {}, &error));

        QVERIFY(!files.checksum(LocalFiles::path(dir.filePath(u"missing"_s)), QCryptographicHash::Sha256, {}, &error));
        QCOMPARE(error.kind, FileError::Kind::NotFound);

        std::stop_source stop;
        stop.request_stop();
        QVERIFY(!files.checksum(LocalFiles::path(file.fileName()), QCryptographicHash::Sha256, stop.get_token(), &error));
    }

};

QTEST_GUILESS_MAIN(LocalFilesTest)
#include "local_files_test.moc"
