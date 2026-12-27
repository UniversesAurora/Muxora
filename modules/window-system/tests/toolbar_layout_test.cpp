// SPDX-License-Identifier: MIT
// How a row shares its width out among its strips (window-system-design
// section 6), and what of an arrangement is saved and read again.
#include "chrome/strip_layout.hpp"
#include "chrome/strip_layout_state.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;
Q_DECLARE_METATYPE(QVector<StripWish>)

namespace {

constexpr int gap = 8;

StripWish tools(QVector<int> steps, int keep = 0, int width = -1)
{
    return {.size = {.natural = steps.last(), .steps = steps, .keep = keep}, .width = width};
}
StripWish title(int width = -1)
{
    return {.size = {.minimum = 50, .natural = 100, .maximum = 160, .stretch = StripSize::Stretch::First}, .width = width};
}
StripWish tabs() { return {.size = {.minimum = 60, .natural = 100, .stretch = StripSize::Stretch::All}}; }
StripWish blank(int width = -1) { return {.size = {.blank = true}, .width = width}; }

QJsonObject json(const char* text) { return QJsonDocument::fromJson(text).object(); }

} // namespace

class ToolbarLayoutTest final : public QObject {
    Q_OBJECT
private slots:
    void aRowIsSharedOut_data()
    {
        QTest::addColumn<QVector<StripWish>>("strips");
        QTest::addColumn<int>("width");
        QTest::addColumn<QVector<int>>("expected"); // The width of each.
        using Strips = QVector<StripWish>;
        QTest::newRow("empty") << Strips{} << 100 << QVector<int>{};
        QTest::newRow("only as wide as its buttons") << Strips{tools({30, 60})} << 500 << QVector<int>{60};
        QTest::newRow("a given width is that of whole buttons") << Strips{tools({30, 60, 90}, 0, 68)} << 500 << QVector<int>{60};
        QTest::newRow("the title grows as far as it may") << Strips{title(), blank(), tools({30, 60})} << 500 << QVector<int>{160, 272, 60};
        QTest::newRow("no further with a given width") << Strips{title(120), blank()} << 500 << QVector<int>{120, 372};
        QTest::newRow("tabs leave nothing to blanks") << Strips{blank(), tabs(), blank()} << 500 << QVector<int>{0, 500, 0};
        QTest::newRow("a blank with a width at the end") << Strips{tabs(), blank(40)} << 500 << QVector<int>{452, 40};
        QTest::newRow("a blank with a width") << Strips{tools({30}), blank(40), tools({30})} << 500 << QVector<int>{30, 40, 30};
        QTest::newRow("the title gives way before buttons") << Strips{title(), tools({30, 60})} << 130 << QVector<int>{62, 60};
        QTest::newRow("buttons go where less is lost first") << Strips{tools({30, 60}, 2), title(), tools({30, 60}, 1)} << 160 << QVector<int>{60, 54, 30};
        QTest::newRow("what a folded menu leaves goes to the tabs") << Strips{tools({30, 300}), blank(), tabs(), blank()} << 338 << QVector<int>{30, 0, 300, 0};
        QTest::newRow("never narrower than the least") << Strips{tools({30, 60}), title()} << 10 << QVector<int>{30, 50};
    }
    void aRowIsSharedOut()
    {
        QFETCH(QVector<StripWish>, strips); QFETCH(int, width); QFETCH(QVector<int>, expected);
        const auto places = layoutStripRow(strips, 0, width, width, gap);
        QVector<int> widths;
        for (const auto& place : places) widths.append(place.width);
        QCOMPARE(widths, expected);
        // One after the other. A blank is the gap itself.
        int x = 0;
        for (int index = 0; index < strips.size(); ++index) {
            QCOMPARE(places.at(index).x, x);
            x += places.at(index).width + (strips.at(index).size.blank ? 0 : gap);
        }
    }

    // Between two blanks, the title is in the middle of the window, not of
    // what is left beside the window buttons; as far as there is room.
    void blanksCentreInTheWindow()
    {
        const QVector<StripWish> strips{tools({100}), blank(), title(160), blank(), tools({40})};
        auto places = layoutStripRow(strips, 10, 700, 800, gap);
        QCOMPARE(places.at(2).x + places.at(2).width / 2, 400);
        QCOMPARE(places.at(4).x + places.at(4).width, 700);
        places = layoutStripRow(strips, 10, 340, 800, gap);
        QCOMPARE(places.at(2).x, 132); // As far to the middle as it can be.
        QCOMPARE(places.at(4).x + places.at(4).width, 340);
    }

    void aRowKnowsItsLeastWidth()
    {
        QCOMPARE(minimumRowWidth(QVector<StripWish>{tools({30, 60}), blank(40), title(150), blank()}, gap), 30 + gap + 50);
        QCOMPARE(minimumRowWidth({}, gap), 0);
    }

    void aLayoutIsSavedAndRead()
    {
        StripLayoutSnapshot layout;
        layout.rows = {{ToolbarArea::Top, {"menu", blankStrip(1)}}, {ToolbarArea::Bottom, {"tools"}}, {ToolbarArea::Top, {"title"}}};
        layout.strips = {{"menu", {.excluded = {"help"}}}, {blankStrip(1), {.width = 40}}, {"tools", {.visible = false}}};
        layout.locked = true;
        const auto saved = encodeStripLayout(layout);
        QCOMPARE(saved, json(R"({"locked": true, "top": [["menu", "blank-1"], ["title"]], "bottom": [["tools"]], "strips": {
            "menu": {"visible": true, "width": -1, "excluded": ["help"]}, "blank-1": {"visible": true, "width": 40, "excluded": []},
            "tools": {"visible": false, "width": -1, "excluded": []}, "title": {"visible": true, "width": -1, "excluded": []}}})"));
        const auto read = decodeStripLayout(saved, layout);
        QVERIFY(read);
        QCOMPARE(encodeStripLayout(*read), saved);
    }

    // A strip that is new since then is where it is by default, with the
    // buttons it has there; one that is not there now is left out.
    void newStripsKeepTheirRow()
    {
        StripLayoutSnapshot defaults;
        defaults.rows = {{ToolbarArea::Top, {"menu", blankStrip(1), "new"}}, {ToolbarArea::Bottom, {"below"}}};
        defaults.strips = {{"new", {.excluded = {"rare"}}}};
        const auto read = decodeStripLayout(json(R"({"top": [["gone", "menu"]], "bottom": []})"), defaults);
        QVERIFY(read);
        QCOMPARE(read->rows, (QVector<StripRow>{{ToolbarArea::Top, {"menu", "new"}}, {ToolbarArea::Bottom, {"below"}}}));
        QCOMPARE(read->strips.value("new").excluded, QStringList{"rare"});
    }

    void brokenLayoutsAreRefused_data()
    {
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("no rows") << QByteArray(R"({"top": [["menu"]]})");
        QTest::newRow("a row that is none") << QByteArray(R"({"top": ["menu"], "bottom": []})");
        QTest::newRow("a strip that is none") << QByteArray(R"({"top": [[42]], "bottom": []})");
        QTest::newRow("a strip twice") << QByteArray(R"({"top": [["menu"]], "bottom": [["menu"]]})");
        QTest::newRow("too narrow") << QByteArray(R"({"top": [["menu"]], "bottom": [], "strips": {"menu": {"width": 3}}})");
    }
    void brokenLayoutsAreRefused()
    {
        QFETCH(QByteArray, text);
        QVERIFY(!decodeStripLayout(json(text), {.rows = {{ToolbarArea::Top, {"menu"}}}, .strips = {}}));
    }

    // While what a strip belongs to is not loaded, it keeps its place and
    // settings. A blank that is gone was taken away.
    void stripsNotThereNowKeepTheirPlace()
    {
        const auto cached = json(R"({"top": [["menu", "gone", "blank-1", "title"]], "bottom": [], "strips": {"menu": {}, "gone": {"width": 40}, "blank-1": {}, "title": {}}})");
        const auto shown = json(R"({"locked": true, "top": [["title", "menu"]], "bottom": [], "strips": {"menu": {}, "title": {}}})");
        const auto merged = mergeRenderedStripLayout(cached, shown);
        QCOMPARE(merged.value("top").toArray().size(), 1);
        QCOMPARE(merged.value("top").toArray().first(), (QJsonValue(QJsonArray{"title", "gone", "menu"})));
        QCOMPARE(merged.value("strips"), json(R"({"menu": {}, "gone": {"width": 40}, "title": {}})"));
        QCOMPARE(merged.value("locked"), QJsonValue(true));
    }
};

WINDOW_SYSTEM_TEST_MAIN(ToolbarLayoutTest, "toolbar-layout", Core)
#include "toolbar_layout_test.moc"
