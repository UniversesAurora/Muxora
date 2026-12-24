// SPDX-License-Identifier: MIT
#include "common/watched_files.hpp"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace Qt::StringLiterals;

class WatchedFilesTest : public QObject {
    Q_OBJECT

private slots:
    // Such as a log beside the settings.
    void tellsWhileAnotherFileKeepsChanging()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        muxora::WatchedFiles watched;
        watched.watch({directory.filePath(u"settings"_s)});
        QSignalSpy changed(&watched, &muxora::WatchedFiles::changed);
        QFile other(directory.filePath(u"log"_s));
        QVERIFY(other.open(QIODevice::WriteOnly));
        QTimer writes;
        connect(&writes, &QTimer::timeout, this, [&] {
            other.write("line\n");
            other.flush();
        });
        writes.start(20);
        QTRY_VERIFY(!changed.isEmpty());
    }
};

QTEST_GUILESS_MAIN(WatchedFilesTest)
#include "watched_files_test.moc"
