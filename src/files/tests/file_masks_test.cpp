#include "files/file_masks.hpp"

#include <QTest>
#include <QTimeZone>

using namespace muxora;
using namespace Qt::StringLiterals;

// What users type to filter, select and leave out files means what it does in WinSCP.
class FileMasksTest final : public QObject {
    Q_OBJECT

private slots:
    void names_data()
    {
        QTest::addColumn<QString>("mask");
        QTest::addColumn<QString>("path"); // Folders end with "/".
        QTest::addColumn<bool>("meant");
        const auto row = [](const char* what, const QString& mask, const QString& path, bool meant) { QTest::newRow(what) << mask << path << meant; };
        row("nothing", u" ; , | "_s, u"a.md"_s, true);
        row("any case", u"*.log"_s, u"app.LOG"_s, true);
        row("another extension", u"*.log"_s, u"app.txt"_s, false);
        row("one character", u"file?.txt"_s, u"file10.txt"_s, false);
        row("one of some", u"log_[0-9].txt"_s, u"log_7.txt"_s, true);
        row("none of some", u"log_[!0-9].txt"_s, u"log_7.txt"_s, false);
        row("no regular expression", u"a(1)+$2^3{4}.txt"_s, u"a(1)+$2^3{4}.txt"_s, true);
        row("all as on Windows", u"*.*"_s, u"Makefile"_s, true);
        row("no extension", u"*."_s, u"notes.txt"_s, false);
        row("second of a list", u"*.jpg; *.png"_s, u"a.png"_s, true);
        row("list with commas", u"*.jpg, *.png"_s, u"a.png"_s, true);
        row("separator in the name", u"a;;b,,c||d.txt"_s, u"a;b,c|d.txt"_s, true);
        row("space in the name", u"my report.pdf"_s, u"my report.pdf"_s, true);
        row("left out", u"*.log; *.txt | debug*"_s, u"debug.log"_s, false);
        row("only leaves out", u"| *.tmp"_s, u"a.txt"_s, true);
        row("folder beside a mask for files", u"*.log"_s, u"docs/"_s, true);
        row("folder left out", u"| build/"_s, u"build/"_s, false);
        row("file named as a folder", u"| build/"_s, u"build"_s, true);
        row("another folder", u"docs/"_s, u"other/"_s, false);
        row("no folder", u"*.log | */"_s, u"docs/"_s, false);
        row("folder anywhere", u"build/"_s, u"sub/build/"_s, true);
        row("folder at the top", u"/build/"_s, u"sub/build/"_s, false);
        row("path", u"docs/*.txt"_s, u"docs/a.txt"_s, true);
        row("path with backslashes", u"docs\\*.txt"_s, u"docs/a.txt"_s, true);
        row("below the path", u"docs/*.txt"_s, u"docs/sub/a.txt"_s, false);
        row("path elsewhere", u"docs/*.txt"_s, u"other/docs/a.txt"_s, false);
        row("at the top", u"./*.txt"_s, u"a.txt"_s, true);
        row("not at the top", u"./*.txt"_s, u"sub/a.txt"_s, false);
        row("path anywhere", u"*/docs/*.txt"_s, u"a/b/docs/a.txt"_s, true);
        row("path anywhere, also at the top", u"*/docs/*.txt"_s, u"docs/a.txt"_s, true);
        row("whole folder names", u"*/docs/*.txt"_s, u"mydocs/a.txt"_s, false);
    }
    void names()
    {
        QFETCH(QString, mask);
        QFETCH(QString, path);
        const bool folder = path.endsWith(u'/');
        if (folder)
            path.chop(1);
        const qsizetype slash = path.lastIndexOf(u'/');
        QString error;
        const auto masks = FileMasks::parse(mask, &error);
        QVERIFY2(masks, qPrintable(error));
        QTEST(masks->matches({.name = path.sliced(slash + 1), .folder = path.first(std::max(slash, qsizetype(0))), .isFolder = folder}), "meant");
    }

    void sizesAndTimes_data()
    {
        QTest::addColumn<QString>("mask");
        QTest::addColumn<quint64>("size");
        QTest::addColumn<QString>("modified"); // Eight hours east; empty: not known.
        QTest::addColumn<bool>("meant");
        const auto size = [](const char* mask, quint64 size, bool meant) { QTest::addRow("%s, %llu", mask, size) << QString::fromLatin1(mask) << size << QString() << meant; };
        size(">1M", 1024 * 1024, false);
        size(">=1m", 1024 * 1024, true);
        size("<10K", 10 * 1024 - 1, true);
        size(">0", 0, false);
        size("<=500B", 500, true);
        size(">=2G", 2ull << 30, true);
        size("*.log>1K <10K", 5 * 1024, true);
        size("*.log>1K <10K", 10 * 1024, false);
        size("*.txt >1K", 5 * 1024, false);
        size("| >1M", 2 << 20, false);
        const auto time = [](const char* mask, const char* modified, bool meant) { QTest::addRow("%s, %s", mask, modified) << QString::fromLatin1(mask) << quint64(0) << QString::fromLatin1(modified) << meant; };
        time(">=2026-01-01", "2026-01-01 00:00:00", true);
        time(">=2026-01-01", "2025-12-31 23:59:59", false);
        time(">=2026-06-15 14:30", "2026-06-15 14:30:00", true);
        time(">=2026-01-01 <2026-07-01", "2026-07-01 00:00:00", false);
        time(">1D", "2026-06-14 14:30:46", true);
        time("<1D", "2026-06-14 14:30:44", true);
        time(">2H", "2026-06-15 12:00:00", false);
        time(">30N", "2026-06-15 14:01:00", true);
        time(">1Y", "2025-06-15 14:30:44", false);
        time(">=today", "2026-06-15 00:00:00", true);
        time(">=today", "2026-06-14 23:59:59", false);
        time(">=yesterday", "2026-06-14 00:00:00", true);
        time("<2026-01-01", "", false);
    }
    void sizesAndTimes()
    {
        QFETCH(QString, mask);
        QFETCH(quint64, size);
        QFETCH(QString, modified);
        const QTimeZone zone = QTimeZone::fromSecondsAheadOfUtc(8 * 3600);
        const QDateTime now(QDate(2026, 6, 15), QTime(14, 30, 45), zone);
        QString error;
        const auto masks = FileMasks::parse(mask, &error);
        QVERIFY2(masks, qPrintable(error));
        FileMasks::Item item{.name = u"a.log"_s, .size = size};
        if (!modified.isEmpty())
            item.modified = QDateTime::fromString(modified + u"+08:00"_s, Qt::ISODate).toSecsSinceEpoch();
        QTEST(masks->matches(item, now), "meant");
        item.isFolder = true;
        QVERIFY(masks->matches(item, now)); // They have neither.
    }

    void saysWhatIsWrong_data()
    {
        QTest::addColumn<QString>("mask");
        for (const char* mask : {"*.txt | *.bak | *.tmp", "a[bc", "a[z-a]b", "docs/>1M", ">", "*.log>=", ">abc", ">10X", ">-5K", ">1.5M", ">99999999999999999999G",
                                 ">=2026-13-01", ">=2026-01-01 25:00", ">=2026-1-5"})
            QTest::newRow(mask) << QString::fromLatin1(mask);
    }
    void saysWhatIsWrong()
    {
        QFETCH(QString, mask);
        QString error;
        QVERIFY(!FileMasks::parse(mask, &error));
        QVERIFY(!error.isEmpty());
    }

    // Exclude-only settings prepend "|" unless an unescaped "|" is already present;
    // includesAny/excludes distinguish include-scoped masks from pure exclusions.
    void asExcludeAndIncludesExcludesHelpers()
    {
        QCOMPARE(FileMasks::asExclude(u"  "_s), QString());
        QCOMPARE(FileMasks::asExclude(u"*.tmp; .git/"_s), u"| *.tmp; .git/"_s);
        QCOMPARE(FileMasks::asExclude(u"*.txt | *.bak"_s), u"*.txt | *.bak"_s);
        QCOMPARE(FileMasks::asExclude(u"a||b.tmp"_s), u"| a||b.tmp"_s);

        QString error;
        const auto filesOnly = FileMasks::parse(u"*.cpp | debug/"_s, &error);
        QVERIFY2(filesOnly, qPrintable(error));
        QVERIFY(filesOnly->includesAny(false));
        QVERIFY(!filesOnly->includesAny(true));
        QVERIFY(filesOnly->excludes({.name = u"debug"_s, .isFolder = true}));
        QVERIFY(!filesOnly->excludes({.name = u"src"_s, .isFolder = true}));

        const auto excludeOnly = FileMasks::parse(FileMasks::asExclude(u"*.tmp; .git/"_s), &error);
        QVERIFY2(excludeOnly, qPrintable(error));
        QVERIFY(!excludeOnly->includesAny(false));
        QVERIFY(!excludeOnly->includesAny(true));
        QVERIFY(excludeOnly->excludes({.name = u"a.tmp"_s, .isFolder = false}));
        QVERIFY(excludeOnly->excludes({.name = u".git"_s, .isFolder = true}));
        QVERIFY(!excludeOnly->excludes({.name = u"main.cpp"_s, .isFolder = false}));
    }
};

QTEST_GUILESS_MAIN(FileMasksTest)
#include "file_masks_test.moc"
