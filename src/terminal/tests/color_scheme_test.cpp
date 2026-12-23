#include "terminal/color_scheme.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class ColorSchemeTest : public QObject {
    Q_OBJECT

private slots:
    void tellsWhatIsWrong_data()
    {
        QTest::addColumn<QString>("schemes");
        QTest::addColumn<bool>("right");
        QTest::newRow("none") << u"[]"_s << true;
        QTest::newRow("some colors") << u"[{'name': 'a', 'background': '#102030', 'brightPurple': '#fff', 'cursorColor': '#000000'}]"_s << true;
        QTest::newRow("no name") << u"[{'background': '#102030'}]"_s << false;
        QTest::newRow("a color that is misspelt") << u"[{'name': 'a', 'brightpurple': '#102030'}]"_s << false;
        QTest::newRow("no color") << u"[{'name': 'a', 'red': '#1020'}]"_s << false;
        QTest::newRow("a number") << u"[{'name': 'a', 'red': 1}]"_s << false;
    }
    void tellsWhatIsWrong()
    {
        QFETCH(QString, schemes);
        QFETCH(bool, right);
        QCOMPARE(ColorScheme::problem(json(schemes)).isEmpty(), right);
    }

    void theUsualOneIsTheFirst()
    {
        // Terminals have these colors before the settings are read.
        const terminal_core::Colors usual;
        const terminal_core::Colors first = ColorScheme::builtIn().first().colors;
        QCOMPARE(first.foreground, usual.foreground);
        QCOMPARE(first.background, usual.background);
        QCOMPARE(first.palette, usual.palette);
    }

    void onesOfTheUserComeFirst()
    {
        const QString known = ColorScheme::builtIn().last().name;
        const auto own = ColorScheme::read(json(u"[{'name': 'a', 'red': '#102030'}, {'name': '%1', 'red': '#405060'}]"_s.arg(known)));
        QCOMPARE(ColorScheme::find(u"a"_s, own).colors.palette[1], 0xff102030);
        QCOMPARE(ColorScheme::find(known, own).colors.palette[1], 0xff405060);
        QCOMPARE(ColorScheme::find(known, {}).name, known);
        QCOMPARE(ColorScheme::find(u"gone"_s, own).name, ColorScheme::builtIn().first().name);
    }

    void selectedTextCanBeRead()
    {
        const auto schemes = ColorScheme::read(json(u"[{'name': 'a', 'background': '#000', 'selectionBackground': '#fff'},"
                                                    " {'name': 'b', 'background': '#000', 'selectionBackground': '#333'},"
                                                    " {'name': 'c', 'background': '#fff', 'selectionBackground': '#333'}]"_s));
        QCOMPARE(schemes.at(0).selectionForeground, 0xff000000);
        QCOMPARE(schemes.at(1).selectionForeground, 0u);
        QCOMPARE(schemes.at(2).selectionForeground, 0xffffffff);
    }

    void namesColors()
    {
        const terminal_core::Colors colors;
        QCOMPARE(colorOf(u"brightRed"_s, colors), colors.palette[9]);
        QCOMPARE(colorOf(u"#1e90ff"_s, colors), 0xff1e90ff);
        QCOMPARE(colorOf(u"orange"_s, colors), 0u);
        QCOMPARE(colorOf({}, colors), 0u);
    }

private:
    static QJsonValue json(QString text) { return QJsonDocument::fromJson(text.replace(u'\'', u'"').toUtf8()).array(); }
};

QTEST_GUILESS_MAIN(ColorSchemeTest)
#include "color_scheme_test.moc"
