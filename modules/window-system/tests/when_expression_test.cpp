// SPDX-License-Identifier: MIT
#include "commands/when_expression.hpp"

#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

namespace {
QVariant value(const QString& key)
{
    static const QVariantMap keys{{"yes", true}, {"no", false}, {"zero", 0}, {"three", 3}, {"half", 0.5}, {"digits", "42"},
        {"empty", ""}, {"mode", "remoteInput"}, {"file.name", "Notes.txt"}, {"part", "Input"}, {"one", "b"},
        {"list", QStringList{"a", "b"}}, {"none", QStringList{}}};
    return keys.value(key);
}
}

class WhenExpressionTest final : public QObject {
    Q_OBJECT
private slots:
    void evaluates_data()
    {
        QTest::addColumn<QString>("text"); QTest::addColumn<bool>("holds");
        const auto row = [](const char* text, bool holds) { QTest::newRow(text) << QString::fromUtf8(text) << holds; };
        // A key alone holds unless false, zero, empty or missing.
        row("yes", true); row("no", false); row("zero", false); row("three", true); row("half", true); row("empty", false);
        row("mode", true); row("missing", false); row("list", true); row("none", false); row("file.name", true);
        row("!yes", false); row("!missing", true); row("!!yes", true); row("! yes", false);
        // Combination and precedence.
        row("yes && three", true); row("yes && no", false); row("no || yes", true); row("no || zero", false);
        row("yes || no && no", true); row("(yes || no) && no", false); row("no && no || yes", true);
        row("!no && yes", true); row("!(no || yes)", false); row("  yes&&!no  ", true); row("((yes))", true);
        // Equality with booleans, numbers and text.
        row("yes == true", true); row("yes == false", false); row("missing == false", true); row("missing != true", true);
        row("three == 3", true); row("three == 3.0", true); row("three != 3", false); row("digits == 42", true);
        row("three == '3'", true); row("mode == 'remoteInput'", true); row("mode == remoteInput", true);
        row("mode == 'remoteinput'", false); row("mode != 'other'", true); row("missing == 'x'", false);
        row("missing == ''", false); row("empty == ''", true); row("mode == 3", false); row("mode != 3", true);
        row("file.name == Notes.txt", true); row("!mode == 'other'", true);
        // Order compares numbers only.
        row("three > 2", true); row("three >= 3", true); row("three < 3", false); row("three <= 3", true);
        row("half < 1", true); row("three > -1", true); row("digits > 41", true); row("mode > 1", false);
        row("missing < 1", false);
        // Regular expressions.
        row("file.name =~ /\\.txt$/", true); row("file.name =~ /^notes/", false); row("file.name =~ /^notes/i", true);
        row("mode =~ /a\\/b/", false); row("missing =~ /x/", false); row("mode =~ /Input/ && yes", true);
        // Membership in a list, or in text.
        row("one in list", true); row("mode in list", false); row("mode not in list", true); row("one not in list", false);
        row("part in mode", true); row("missing in mode", false); row("one in missing", false);
        // Words that only begin like an operator.
        row("yes && index", false); row("notable || yes", true);
    }
    void evaluates()
    {
        QFETCH(QString, text); QFETCH(bool, holds);
        const auto parsed = WhenExpression::parse(text);
        const auto* expression = std::get_if<WhenExpression>(&parsed);
        QVERIFY2(expression, qPrintable(expression ? QString() : std::get<WhenError>(parsed).message));
        QCOMPARE(expression->evaluate(value), holds);
        // The normal spelling means the same and is its own normal spelling.
        const auto again = WhenExpression::parse(expression->normalized());
        QVERIFY(std::holds_alternative<WhenExpression>(again));
        QCOMPARE(std::get<WhenExpression>(again).evaluate(value), holds);
        QCOMPARE(std::get<WhenExpression>(again).normalized(), expression->normalized());
    }

    void reportsWhereItFails_data()
    {
        QTest::addColumn<QString>("text"); QTest::addColumn<int>("offset");
        const auto row = [](const char* name, const QString& text, int offset) { QTest::newRow(name) << text << offset; };
        row("empty", "", 0); row("spaces", "  ", 2); row("operator only", "&&", 0); row("missing right", "a &&", 4);
        row("missing left", "|| a", 0); row("two keys", "a b", 2); row("digit first", "1a", 0); row("lone not", "!", 1);
        row("unclosed parenthesis", "(a", 2); row("extra parenthesis", "a)", 1); row("missing value", "a ==", 4);
        row("unclosed quote", "a == 'x", 5); row("order needs a number", "a < 'x'", 4); row("not without in", "a not b", 2);
        row("in without key", "a in", 4); row("in a literal", "a in 'x'", 5); row("no slash", "a =~ x", 5);
        row("unclosed pattern", "a =~ /x", 5); row("escaped end", "a =~ /x\\", 5); row("flag", "a =~ /x/g", 8);
        row("bad pattern", "a =~ /x(/", 8); row("single and", "a & b", 2); row("assignment", "a = b", 2);
        row("too long", QString(1025, u'a'), 1024);
        row("pattern too long", "a =~ /" + QString(257, u'x') + "/", 5);
        row("too deep", QString(33, u'(') + "a" + QString(33, u')'), 32);
        row("too many", QStringList(257, "a").join("||"), 256 * 3);
    }
    void reportsWhereItFails()
    {
        QFETCH(QString, text); QFETCH(int, offset);
        const auto parsed = WhenExpression::parse(text);
        const auto* error = std::get_if<WhenError>(&parsed);
        QVERIFY(error);
        QVERIFY(!error->message.isEmpty());
        QCOMPARE(error->offset, offset);
    }

    void acceptsItsLimits()
    {
        for (const auto& text : {QString(1024, u'a'), "a =~ /" + QString(256, u'x') + "/", QString(31, u'(') + "a" + QString(31, u')'),
                                 QStringList(256, "a").join("||")})
            QVERIFY(std::holds_alternative<WhenExpression>(WhenExpression::parse(text)));
    }

    void normalizesSpelling_data()
    {
        QTest::addColumn<QString>("text"); QTest::addColumn<QString>("normal");
        const auto row = [](const char* text, const char* normal) { QTest::newRow(text) << QString(text) << QString(normal); };
        row("a&&(b)", "a && b"); row("(a||b)||c", "a || b || c"); row("(a||b)&&c", "(a || b) && c"); row("a||(b&&c)", "a || b && c");
        row("a==b", "a == 'b'"); row("a == 3.0", "a == 3"); row("!(a)", "!a"); row("!(a==true)", "!(a == true)");
        row("a  not   in b", "a not in b"); row("a=~/x/i", "a =~ /x/i");
    }
    void normalizesSpelling()
    {
        QFETCH(QString, text); QFETCH(QString, normal);
        QCOMPARE(std::get<WhenExpression>(WhenExpression::parse(text)).normalized(), normal);
    }
};

WINDOW_SYSTEM_TEST_MAIN(WhenExpressionTest, "when-expression", Core)
#include "when_expression_test.moc"
