// SPDX-License-Identifier: MIT
#include "common/line_diff.hpp"

#include <QTest>

using namespace Qt::StringLiterals;

class LineDiffTest : public QObject {
    Q_OBJECT

private slots:
    void shows_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<QString>("difference");
        QTest::newRow("nothing") << u"a\nb\n"_s << u"a\nb\n"_s << QString();
        QTest::newRow("a new file") << QString() << u"a\nb\n"_s << u"@@ -1,0 +1,2 @@\n+a\n+b"_s;
        QTest::newRow("all gone") << u"a\n"_s << QString() << u"@@ -1,1 +1,0 @@\n-a"_s;
        QTest::newRow("another value") << u"a\r\nb\r\nc\r\n"_s << u"a\r\nB\r\nc\r\n"_s << u"@@ -1,3 +1,3 @@\n a\n-b\n+B\n c"_s;
        QTest::newRow("a moved line") << u"a\nb\nc\nd\n"_s << u"d\na\nb\nc\n"_s << u"@@ -1,4 +1,4 @@\n+d\n a\n b\n c\n-d"_s;
        QTest::newRow("far from each other") << u"1\n2\n3\n4\n5\n6\n7\n8\n9\n"_s << u"2\n3\n4\n5\n6\n7\n8\n9\n10\n"_s
            << u"@@ -1,4 +1,3 @@\n-1\n 2\n 3\n 4\n@@ -7,3 +6,4 @@\n 7\n 8\n 9\n+10"_s;
    }
    void shows()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        QTEST(muxora::lineDiff(before, after), "difference");
    }

    // It would take gigabytes to compare all with all.
    void comparesLargeFiles()
    {
        const QString lines = u"a line\n"_s.repeated(100'000);
        QCOMPARE(muxora::lineDiff(lines + u"old\n"_s + lines, lines + u"new\n"_s + lines),
                 u"@@ -99998,7 +99998,7 @@\n a line\n a line\n a line\n-old\n+new\n a line\n a line\n a line"_s);
    }
};

QTEST_GUILESS_MAIN(LineDiffTest)
#include "line_diff_test.moc"
