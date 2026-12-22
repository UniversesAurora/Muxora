// SPDX-License-Identifier: MIT
#include <jsonc/jsonc.hpp>

#include <QJsonArray>
#include <QJsonObject>
#include <QTest>

using namespace Qt::StringLiterals;
using jsonc::Path;

namespace {
const QJsonObject rule{{"key", "a"}};
}

class JsoncTest : public QObject {
    Q_OBJECT

private slots:
    void reads()
    {
        const auto result = jsonc::parse(u"// Settings\n"
                                         "{\n"
                                         "    \"text\": \"a // \\\"b\\\" /* c \\u00e9 \\\\\", // not a comment inside\n"
                                         "    /* several\n"
                                         "       lines */\n"
                                         "    \"numbers\": [1, -2.5e3, /* none */ 0,],\n"
                                         "    \"words\": [true, false, null],\n"
                                         "    \"nested\": {\"empty\": {}, \"list\": []},\n"
                                         "}\n"
                                         "// end");
        QVERIFY(result.ok());
        QCOMPARE(result.value, QJsonValue(QJsonObject{{"text", u"a // \"b\" /* c \u00e9 \\"_s},
                                                      {"numbers", QJsonArray{1, -2500, 0}},
                                                      {"words", QJsonArray{true, false, QJsonValue()}},
                                                      {"nested", QJsonObject{{"empty", QJsonObject()}, {"list", QJsonArray()}}}}));
        QCOMPARE(jsonc::parse(u"7").value, QJsonValue(7));
        QCOMPARE(jsonc::parse(u"{\"a\": 1, \"a\": 2}").value.toObject().value("a").toInt(), 2);
    }

    void saysWhereItIsWrong_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("line");
        QTest::addColumn<int>("column");
        QTest::newRow("nothing") << u""_s << 1 << 1;
        QTest::newRow("only a comment") << u"// a"_s << 1 << 5;
        QTest::newRow("a word") << u"[\n  1,\n  nul\n]"_s << 3 << 3;
        QTest::newRow("no comma") << u"[1 2]"_s << 1 << 4;
        QTest::newRow("only a comma") << u"[,]"_s << 1 << 2;
        QTest::newRow("no colon") << u"{\"a\" 1}"_s << 1 << 6;
        QTest::newRow("name without quotes") << u"{a: 1}"_s << 1 << 2;
        QTest::newRow("open string") << u"[\"a]"_s << 1 << 2;
        QTest::newRow("open string at a backslash") << u"[\"a\\"_s << 1 << 2;
        QTest::newRow("open comment") << u"[1, /* a]"_s << 1 << 5;
        QTest::newRow("open list") << u"[1"_s << 1 << 3;
        QTest::newRow("too much") << u"[1] 2"_s << 1 << 5;
        QTest::newRow("a slash") << u"/"_s << 1 << 1;
        QTest::newRow("wrong bracket") << u"[1}"_s << 1 << 3;
        QTest::newRow("too deep") << QString(100'000, u'[') << 1 << 129;
    }
    void saysWhereItIsWrong()
    {
        QFETCH(QString, text);
        const auto result = jsonc::parse(text);
        QVERIFY(!result.ok());
        QTEST(result.errorLine, "line");
        QTEST(result.errorColumn, "column");
        QVERIFY(!jsonc::setValue(text, {}, 1));
        QVERIFY(!jsonc::append(text, {}, 1));
        QVERIFY(!jsonc::remove(text, {0}));
    }

    void sets_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<Path>("path");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("after");
        const QJsonValue list = QJsonArray{1, rule};
        QTest::newRow("a value") << u"{\"a\": 1, /* b */ \"b\":  2 } // c"_s << Path{u"b"_s} << QJsonValue(u"x\"y"_s)
                                 << u"{\"a\": 1, /* b */ \"b\":  \"x\\\"y\" } // c"_s;
        QTest::newRow("inside") << u"[0, {\"a\": [1, 2]}]"_s << Path{1, u"a"_s, 0} << QJsonValue(true) << u"[0, {\"a\": [true, 2]}]"_s;
        QTest::newRow("everything") << u"1 // one"_s << Path{} << QJsonValue(2) << u"2 // one"_s;
        QTest::newRow("the name that counts") << u"{\"a\": 1, \"a\": 2}"_s << Path{u"a"_s} << QJsonValue(3) << u"{\"a\": 1, \"a\": 3}"_s;
        QTest::newRow("several lines") << u"{\n  \"a\": 1\n}"_s << Path{u"a"_s} << list
                                       << u"{\n  \"a\": [\n      1,\n      {\n          \"key\": \"a\"\n      }\n  ]\n}"_s;
        QTest::newRow("empty value") << u"{\"a\": 1}"_s << Path{u"a"_s} << QJsonValue(QJsonObject()) << u"{\"a\": {}}"_s;
        QTest::newRow("first name") << u"{}\n"_s << Path{u"a"_s} << QJsonValue(1) << u"{\n    \"a\": 1\n}\n"_s;
        QTest::newRow("below a comment") << u"{\r\n    // Yours.\r\n}\r\n"_s << Path{u"a"_s} << QJsonValue(1)
                                         << u"{\r\n    // Yours.\r\n    \"a\": 1\r\n}\r\n"_s;
        QTest::newRow("new name") << u"{\n  \"a\": 1 // one\n  // two\n}"_s << Path{u"b"_s} << QJsonValue(2)
                                  << u"{\n  \"a\": 1, // one\n  \"b\": 2\n  // two\n}"_s;
        QTest::newRow("new name after a comma") << u"{\n\t\"a\": 1, // one\n}"_s << Path{u"b"_s} << QJsonValue(2)
                                                << u"{\n\t\"a\": 1, // one\n\t\"b\": 2\n}"_s;
        QTest::newRow("new name in a line") << u"{\"a\": 1 /* one */}"_s << Path{u"b"_s} << QJsonValue(2)
                                            << u"{\"a\": 1, /* one */ \"b\": 2}"_s;
        QTest::newRow("after a comment that takes the line") << u"{ \"a\": 1 // one\n}"_s << Path{u"b"_s} << QJsonValue(2)
                                                             << u"{ \"a\": 1, // one\n    \"b\": 2\n}"_s;
        QTest::newRow("new name inside") << u"{\n    \"a\": {}\n}"_s << Path{u"a"_s, u"b"_s} << QJsonValue(2)
                                         << u"{\n    \"a\": {\n        \"b\": 2\n    }\n}"_s;
    }
    void sets()
    {
        QFETCH(QString, before);
        QFETCH(Path, path);
        QFETCH(QJsonValue, value);
        const auto after = jsonc::setValue(before, path, value);
        QVERIFY(after);
        QTEST(*after, "after");
        QVERIFY(jsonc::parse(*after).ok());
    }

    void appends_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::newRow("empty") << u"[]"_s << u"[\n    {\n        \"key\": \"a\"\n    }\n]"_s;
        QTest::newRow("lines") << u"[\n    1, // one\n    2 // two\n]"_s
                               << u"[\n    1, // one\n    2, // two\n    {\n        \"key\": \"a\"\n    }\n]"_s;
        QTest::newRow("one line") << u"[1, 2]"_s << u"[1, 2, {\n    \"key\": \"a\"\n}]"_s;
        QTest::newRow("a comment of several lines") << u"[\n    1 /* a\n    b */\n]"_s
                                                    << u"[\n    1,\n    {\n        \"key\": \"a\"\n    } /* a\n    b */\n]"_s;
    }
    void appends()
    {
        QFETCH(QString, before);
        const auto after = jsonc::append(before, {}, rule);
        QVERIFY(after);
        QTEST(*after, "after");
        QCOMPARE(jsonc::parse(*after).value.toArray().last(), QJsonValue(rule));
    }

    void removes_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<Path>("path");
        QTest::addColumn<QString>("after");
        const QString lines = u"[\n    1, // one\n    2,\n    3\n]"_s;
        QTest::newRow("first, keeping its comment") << lines << Path{0} << u"[\n    // one\n    2,\n    3\n]"_s;
        QTest::newRow("middle") << lines << Path{1} << u"[\n    1, // one\n    3\n]"_s;
        QTest::newRow("last") << lines << Path{2} << u"[\n    1, // one\n    2\n]"_s;
        QTest::newRow("last with a comma") << u"[\r\n  1,\r\n  2,\r\n]"_s << Path{1} << u"[\r\n  1,\r\n]"_s;
        QTest::newRow("only") << u"[\n  1\n]"_s << Path{0} << u"[\n]"_s;
        QTest::newRow("first in a line") << u"[1, 2]"_s << Path{0} << u"[2]"_s;
        QTest::newRow("last in a line") << u"[1, 2]"_s << Path{1} << u"[1]"_s;
        QTest::newRow("last after a comment") << u"[1, // one\n 2 ]"_s << Path{1} << u"[1 // one\n ]"_s;
        QTest::newRow("a name") << u"{\n  \"a\": {\n    \"b\": 1\n  },\n  \"c\": 2\n}"_s << Path{u"a"_s} << u"{\n  \"c\": 2\n}"_s;
        QTest::newRow("inside") << u"{\"a\": [1, 2]}"_s << Path{u"a"_s, 1} << u"{\"a\": [1]}"_s;
    }
    void removes()
    {
        QFETCH(QString, before);
        QFETCH(Path, path);
        const auto after = jsonc::remove(before, path);
        QVERIFY(after);
        QTEST(*after, "after");
        QVERIFY(jsonc::parse(*after).ok());
    }

    void refusesPathsThatLeadNowhere()
    {
        const QString text = u"{\"a\": [1], \"b\": 2}"_s;
        QVERIFY(!jsonc::setValue(text, {u"a"_s, 1}, 1));
        QVERIFY(!jsonc::setValue(text, {u"b"_s, u"c"_s}, 1));
        QVERIFY(!jsonc::setValue(text, {u"c"_s, u"d"_s}, 1));
        QVERIFY(!jsonc::append(text, {u"b"_s}, 1));
        QVERIFY(!jsonc::append(text, {}, 1));
        QVERIFY(!jsonc::remove(text, {u"c"_s}));
        QVERIFY(!jsonc::remove(text, {0}));
        QVERIFY(!jsonc::remove(text, {u"a"_s, -1}));
        QVERIFY(!jsonc::remove(text, {}));
    }
};

QTEST_APPLESS_MAIN(JsoncTest)
#include "jsonc_test.moc"
