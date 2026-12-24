#include "files/local_files.hpp"

#include <QDir>
#include <QTest>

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
};

QTEST_GUILESS_MAIN(LocalFilesTest)
#include "local_files_test.moc"
