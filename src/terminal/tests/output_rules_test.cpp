#include "terminal/output_rules.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class OutputRulesTest : public QObject {
    Q_OBJECT

private slots:
    void tellsWhatIsWrong_data()
    {
        QTest::addColumn<QString>("rules");
        QTest::addColumn<bool>("right");
        QTest::newRow("none") << u"[]"_s << true;
        QTest::newRow("one of each") << u"[{'match': 'a', 'notify': 'b'}, {'match': 'a', 'send': 'b'}, {'match': 'a', 'command': 'b'}]"_s << true;
        QTest::newRow("colors") << u"[{'match': 'a', 'foreground': 'brightRed'}, {'match': 'a', 'background': '#1e90ff'}]"_s << true;
        QTest::newRow("no color") << u"[{'match': 'a', 'foreground': 'reddish'}]"_s << false;
        QTest::newRow("nothing to do") << u"[{'match': 'a'}]"_s << false;
        QTest::newRow("matches nothing") << u"[{'send': 'a'}]"_s << false;
        QTest::newRow("no regular expression") << u"[{'match': '(', 'send': 'a'}]"_s << false;
        QTest::newRow("a word that is misspelt") << u"[{'match': 'a', 'send': 'a', 'comand': 'b'}]"_s << false;
        QTest::newRow("a number for a text") << u"[{'match': 'a', 'send': 1}]"_s << false;
        QTest::newRow("no object") << u"['a']"_s << false;
    }
    void tellsWhatIsWrong()
    {
        QFETCH(QString, rules);
        QFETCH(bool, right);
        QCOMPARE(Trigger::problem(json(rules)).isEmpty(), right);
    }

    void fillsInWhatMatched()
    {
        QCOMPARE(filledIn(u"$1: $0 ($2) costs $"_s, {u"ab"_s, u"a"_s}), u"a: ab () costs $"_s);
        QCOMPARE(filledIn(u"$1"_s, {u"x"_s, u"$0"_s}), u"$0"_s); // What the output says is not looked at again.
    }

    void answersOneAfterTheOther()
    {
        LoginScript script(json(u"[{'expect': 'host', 'send': '2'}, {'expect': 'sure', 'send': 'y', 'optional': true},"
                                " {'expect': '\\\\$ $', 'send': 'ls'}, {'expect': 'host', 'send': 'again'}]"_s));
        using Answer = std::optional<QString>;
        QCOMPARE(script.answer(u"$ "_s, false), Answer()); // Not yet its turn.
        QCOMPARE(script.answer(u"Which host? "_s, false), u"2"_s);
        // The answer behind the question, then the line once more as finished.
        QCOMPARE(script.answer(u"Which host? 2"_s, false), Answer());
        QCOMPARE(script.answer(u"Which host? 2"_s, true), Answer());
        QCOMPARE(script.answer(u"$ "_s, false), u"ls"_s); // Nobody asked whether that is sure.
        QCOMPARE(script.answer(u"$ ls"_s, true), Answer());
        QVERIFY(!script.finished());
        QCOMPARE(script.answer(u"host"_s, true), u"again"_s);
        QVERIFY(script.finished());
        QCOMPARE(script.answer(u"host"_s, true), Answer());
    }

private:
    static QJsonValue json(QString text) { return QJsonDocument::fromJson(text.replace(u'\'', u'"').toUtf8()).array(); }
};

QTEST_GUILESS_MAIN(OutputRulesTest)
#include "output_rules_test.moc"
