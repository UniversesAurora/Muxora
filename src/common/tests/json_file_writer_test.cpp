#include "common/json_file_writer.hpp"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using muxora::JsonFileWriter;

namespace {
QJsonObject read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// Big enough that a write is still running when the next one arrives.
QJsonObject numbered(int number) { return {{"number", number}, {"filling", QString(1 << 16, QLatin1Char('x'))}}; }
}

class JsonFileWriterTest final : public QObject {
    Q_OBJECT
private slots:
    // Reading while a write may run would keep it from replacing the file.
    void theNewestContentsStay()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("new/state.json");
        {
            JsonFileWriter writer(path);
            QSignalSpy failures(&writer, &JsonFileWriter::failed);
            for (int number = 1; number <= 100; ++number) writer.writeLater(numbered(number));
            QVERIFY(writer.writeNow(numbered(101)));
            QCOMPARE(read(path).value("number").toInt(), 101);
            QTest::qWait(50); // An older write finishing late would show here.
            QCOMPARE(read(path).value("number").toInt(), 101);
            QCOMPARE(failures.count(), 0);
            for (int number = 102; number <= 200; ++number) writer.writeLater(numbered(number));
        }
        QCOMPARE(read(path).value("number").toInt(), 200);

        {
            JsonFileWriter writer(path);
            for (int number = 201; number <= 250; ++number) writer.writeLater(numbered(number));
            writer.removeLater();
        }
        QVERIFY(!QFileInfo::exists(path));
    }

    void failuresAreReportedAndKeepTheFile()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("state.json");
        JsonFileWriter writer(path);
        QVERIFY(writer.writeNow(numbered(1)));
        QFile held(path);
        // Read-only: the finished file cannot replace it.
        QVERIFY(held.setPermissions(QFile::ReadOwner | QFile::ReadUser));
        QSignalSpy failures(&writer, &JsonFileWriter::failed);
        QVERIFY(!writer.writeNow(numbered(2)));
        writer.writeLater(numbered(3));
        QTRY_COMPARE(failures.count(), 1);
        QVERIFY(!failures.first().first().toString().isEmpty());
        QVERIFY(!writer.lastError().isEmpty());
        QCOMPARE(read(path).value("number").toInt(), 1);
        QVERIFY(held.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser));
    }
};

QTEST_GUILESS_MAIN(JsonFileWriterTest)
#include "json_file_writer_test.moc"
