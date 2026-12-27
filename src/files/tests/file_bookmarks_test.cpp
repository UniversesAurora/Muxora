#include "files/file_bookmarks.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace muxora;
using namespace Qt::StringLiterals;

class FileBookmarksTest : public QObject {
    Q_OBJECT

private slots:
    // Prevents single and paired bookmarks from losing paths or raw non-UTF-8 bytes across JSON save/load.
    void roundTripsSingleAndPairedBookmarks()
    {
        const QList<FileBookmark> input = {
            {u"Home"_s, u"local"_s, FilePath{"/C:/Users/me"}, {}, {}},
            {u"Work/Deploy"_s, u"local"_s, FilePath{"/C:/app"}, u"box"_s, FilePath{"/var/www/\x80""app"}},
        };
        const QJsonArray json = FileBookmark::toJson(input);
        const QList<FileBookmark> restored = FileBookmark::fromJson(json);
        QCOMPARE(restored, input);
        QVERIFY(!restored[0].isPaired());
        QVERIFY(restored[1].isPaired());
        QCOMPARE(restored[1].otherFolder.bytes, QByteArray("/var/www/\x80""app"));
    }

    // Prevents malformed entries in user-edited settings.json from breaking bookmark loading.
    void skipsMalformedJsonEntries()
    {
        QJsonArray raw;
        raw.append(u"not-an-object"_s);
        raw.append(QJsonObject{{u"name"_s, u"NoPlace"_s}, {u"folder"_s, u"/tmp"_s}});
        raw.append(QJsonObject{{u"name"_s, u"  Valid  "_s}, {u"place"_s, u"local"_s}, {u"folder"_s, u"/tmp"_s}});
        const QList<FileBookmark> loaded = FileBookmark::fromJson(raw);
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(loaded.first().name, u"Valid"_s);
    }
};

QTEST_GUILESS_MAIN(FileBookmarksTest)
#include "file_bookmarks_test.moc"
