#include "completion/fuzzy_match.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using muxora::FuzzyRange;
using muxora::fuzzyMatch;

class FuzzyMatchTest final : public QObject {
    Q_OBJECT

private slots:
    void matchesAndRanges_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("query");
        QTest::addColumn<bool>("matched");
        QTest::addColumn<QList<FuzzyRange>>("ranges");

        QTest::newRow("empty query") << u"git status"_s << QString() << true << QList<FuzzyRange>{};
        QTest::newRow("spaces-only query") << u"git status"_s << u"   "_s << true << QList<FuzzyRange>{};
        QTest::newRow("missing character") << u"git status"_s << u"gitz"_s << false << QList<FuzzyRange>{};
        QTest::newRow("wrong order") << u"abc"_s << u"acb"_s << false << QList<FuzzyRange>{};
        QTest::newRow("case insensitive") << u"git Status"_s << u"GIT"_s << true << QList<FuzzyRange>{{0, 3}};
        QTest::newRow("subsequence across words") << u"git status"_s << u"gits"_s
            << true << QList<FuzzyRange>{{0, 3}, {4, 1}};
        QTest::newRow("prefers contiguous word over earlier stray letter") << u"Install ABKit"_s << u"abkit"_s
            << true << QList<FuzzyRange>{{8, 5}};
        QTest::newRow("space-separated words in order") << u"sudo docker compose ps"_s << u"docker ps"_s
            << true << QList<FuzzyRange>{{5, 6}, {20, 2}};
        QTest::newRow("space-separated words out of order") << u"docker compose ps"_s << u"ps docker"_s
            << true << QList<FuzzyRange>{{0, 6}, {15, 2}};
        QTest::newRow("one of multiple words missing") << u"docker compose"_s << u"docker logs"_s
            << false << QList<FuzzyRange>{};
        const QString pasted(100, u'a');
        QTest::newRow("a long word as it is") << u"echo "_s + pasted << pasted << true << QList<FuzzyRange>{{5, 100}};
        QTest::newRow("a long word in pieces") << QString(50, u'a') + u'-' + QString(50, u'a') << pasted << false << QList<FuzzyRange>{};
        QTest::newRow("chinese characters") << u"echo 部署生产服务器"_s << u"生产"_s
            << true << QList<FuzzyRange>{{7, 2}};
    }

    void matchesAndRanges()
    {
        QFETCH(QString, text);
        QFETCH(QString, query);
        QFETCH(bool, matched);
        QFETCH(QList<FuzzyRange>, ranges);

        const auto result = fuzzyMatch(text, query);
        QCOMPARE(result.has_value(), matched);
        if (matched)
            QCOMPARE(result->ranges, ranges);
    }

    void scoresBetterPlacementsHigher_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("better");
        QTest::addColumn<QString>("worse");

        QTest::newRow("contiguous beats gapped") << u"ab"_s << u"x ab"_s << u"x a---b"_s;
        QTest::newRow("start of text beats interior") << u"git"_s << u"git log"_s << u"my-git"_s;
        QTest::newRow("word start beats mid-word") << u"st"_s << u"git status"_s << u"git fast"_s;
        QTest::newRow("camel case boundary beats interior") << u"ch"_s << u"CommandHistory"_s << u"archive"_s;
        QTest::newRow("han boundary beats gapped") << u"数据"_s << u"同步数据库"_s << u"同步数---据库"_s;
        QTest::newRow("shorter gap beats longer gap") << u"gp"_s << u"git push"_s << u"git remote prune"_s;
        QTest::newRow("words in order beat reversed words") << u"docker ps"_s
            << u"sudo docker ps"_s << u"ps aux | grep docker"_s;
    }

    void scoresBetterPlacementsHigher()
    {
        QFETCH(QString, query);
        QFETCH(QString, better);
        QFETCH(QString, worse);

        const auto betterMatch = fuzzyMatch(better, query);
        const auto worseMatch = fuzzyMatch(worse, query);
        QVERIFY(betterMatch.has_value());
        QVERIFY(worseMatch.has_value());
        QVERIFY2(betterMatch->score > worseMatch->score,
                 qPrintable(u"%1 (%2) vs %3 (%4)"_s
                                .arg(better).arg(betterMatch->score)
                                .arg(worse).arg(worseMatch->score)));
    }
};

QTEST_GUILESS_MAIN(FuzzyMatchTest)
#include "fuzzy_match_test.moc"
