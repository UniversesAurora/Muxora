// SPDX-License-Identifier: MIT
#include <window_system/color_registry.hpp>

#include "support/test_main.hpp"

#include <QTest>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace {

ColorDefaults uniformDefaults(const QString& expression)
{
    return {expression, expression, expression, expression};
}

using ColorMap = QHash<QString, QColor>;
using EntryList = QVector<std::pair<QString, QString>>;

} // namespace

class ColorRegistryTest final : public QObject {
    Q_OBJECT

private slots:
    void evaluatesExpressions_data()
    {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QColor>("expected");
        const auto row = [](const char* name, const QString& expression, const QColor& expected) {
            QTest::newRow(name) << expression << expected;
        };

        // Literals and none.
        row("hex6", u"#1f1d24"_s, QColor(0x1f, 0x1d, 0x24, 0xff));
        row("hex6 mixed case and outer spaces", u"  #aAbBcC  "_s, QColor(0xaa, 0xbb, 0xcc, 0xff));
        row("hex8 keeps trailing byte as alpha", u"#1f1d2480"_s, QColor(0x1f, 0x1d, 0x24, 0x80));
        row("none is transparent", u"none"_s, QColor(0, 0, 0, 0));

        // Direct reference.
        row("ref to opaque base", u"ref(base)"_s, QColor(51, 102, 153, 255));
        row("ref with spaces", u"ref( translucent )"_s, QColor(51, 102, 153, 128));

        // transparent(id, a): multiplies existing alpha by a.
        row("transparent on opaque", u"transparent(base, 0.4)"_s, QColor(51, 102, 153, 102));
        row("transparent on translucent multiplies alpha", u"transparent(translucent, 0.25)"_s, QColor(51, 102, 153, 32));
        row("transparent leading-dot factor", u"transparent(base, .4)"_s, QColor(51, 102, 153, 102));
        row("transparent zero", u"transparent(base, 0)"_s, QColor(51, 102, 153, 0));
        row("transparent one", u"transparent(translucent, 1)"_s, QColor(51, 102, 153, 128));

        // lighten / darken in HSL: l' = clamp(l +/- l * f, 0, 1).
        row("lighten chromatic", u"lighten(base, 0.25)"_s, QColor(64, 128, 191, 255));
        row("lighten clamps to white and keeps alpha", u"lighten(warmTranslucent, 0.8)"_s, QColor(255, 255, 255, 192));
        row("lighten zero preserves color", u"lighten(violet, 0)"_s, QColor(0x75, 0x45, 0xa7, 0xff));
        row("darken chromatic", u"darken(base, 0.25)"_s, QColor(38, 77, 115, 255));
        row("darken wrapped red hue", u"darken(crimson, 0.2)"_s, QColor(163, 41, 82, 255));
        row("darken one reaches black and keeps alpha", u"darken(warmTranslucent, 1)"_s, QColor(0, 0, 0, 192));

        // mix(id1, id2, t) in linear sRGB: t * L1 + (1 - t) * L2.
        row("mix equal white and black in linear srgb", u"mix(#ffffff, #000000, 0.5)"_s, QColor(188, 188, 188, 255));
        row("mix design accent over dark sidebar", u"mix(darkAccent, darkSidebar, 0.18)"_s, QColor(77, 60, 106, 255));
        row("mix interpolates alpha linearly", u"mix(#ff0000c8, #0000ff64, 0.25)"_s, QColor(137, 0, 225, 125));
        row("mix low srgb linear toe", u"mix(#0a0a0a, #000000, 0.5)"_s, QColor(5, 5, 5, 255));
        row("mix zero picks second", u"mix(darkAccent, darkSidebar, 0)"_s, QColor(0x18, 0x16, 0x1c, 0xff));
        row("mix one picks first", u"mix(darkAccent, darkSidebar, 1)"_s, QColor(0xa4, 0x7f, 0xe0, 0xff));

        // Nested transform syntax tree.
        row("nested transparent over lighten", u"transparent(lighten(base, 0.25), 0.4)"_s, QColor(64, 128, 191, 102));
    }

    void evaluatesExpressions()
    {
        QFETCH(QString, expression);
        QFETCH(QColor, expected);

        ColorRegistry registry;
        QVERIFY(registry.registerColor(u"base"_s, uniformDefaults(u"#336699"_s)).isValid());
        QVERIFY(registry.registerColor(u"translucent"_s, uniformDefaults(u"#33669980"_s)).isValid());
        QVERIFY(registry.registerColor(u"warmTranslucent"_s, uniformDefaults(u"#cc9966c0"_s)).isValid());
        QVERIFY(registry.registerColor(u"violet"_s, uniformDefaults(u"#7545a7"_s)).isValid());
        QVERIFY(registry.registerColor(u"crimson"_s, uniformDefaults(u"#cc3366"_s)).isValid());
        QVERIFY(registry.registerColor(u"darkAccent"_s, uniformDefaults(u"#a47fe0"_s)).isValid());
        QVERIFY(registry.registerColor(u"darkSidebar"_s, uniformDefaults(u"#18161c"_s)).isValid());

        const ColorId target = registry.registerColor(u"target"_s, uniformDefaults(expression));
        QVERIFY(target.isValid());

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(ColorThemeType::Light, {}, diagnostics);
        QCOMPARE(diagnostics, QStringList{});
        const QColor actual = resolved.color(target);
        QVERIFY(actual.isValid());
        QCOMPARE(actual, expected);
        // Resolved colors store 8-bit Rgb channels so hex round-trips do not drift.
        QCOMPARE(actual.spec(), QColor::Rgb);
        QCOMPARE(actual, QColor(actual.red(), actual.green(), actual.blue(), actual.alpha()));
    }

    void rejectsInvalidRegistrations_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<ColorDefaults>("defaults");
        const auto badId = [](const char* name, const QString& id) {
            QTest::newRow(name) << id << uniformDefaults(u"#112233"_s);
        };
        const auto badExpr = [](const char* name, int slot, const QString& expr) {
            ColorDefaults defaults = uniformDefaults(u"#112233"_s);
            switch (slot) {
            case 0: defaults.light = expr; break;
            case 1: defaults.dark = expr; break;
            case 2: defaults.hcDark = expr; break;
            default: defaults.hcLight = expr; break;
            }
            QTest::newRow(name) << u"sample.color"_s << defaults;
        };

        badId("empty id", {});
        badId("keyword none as id", u"none"_s);
        badId("leading dot", u".leading"_s);
        badId("trailing dot", u"trailing."_s);
        badId("double dot", u"a..b"_s);
        badId("digit start", u"1color"_s);
        badId("whitespace in id", u"tab active"_s);
        badId("scope brackets", u"[Muxora Dark]"_s);

        badExpr("empty light default", 0, {});
        badExpr("short hex3 in dark", 1, u"#fff"_s);
        badExpr("short hex4 in hcDark", 2, u"#ffff"_s);
        badExpr("hex7 in hcLight", 3, u"#1122334"_s);
        badExpr("hex prefix", 0, u"#0x1122"_s);
        badExpr("non-hex digit", 0, u"#11223g"_s);
        badExpr("bare id without ref at top level", 1, u"focusBorder"_s);
        badExpr("none called like function", 2, u"none()"_s);
        badExpr("unknown function", 3, u"rgb(1, 2, 3)"_s);
        badExpr("empty ref", 0, u"ref()"_s);
        badExpr("hex inside ref", 1, u"ref(#112233)"_s);
        badExpr("none inside ref", 2, u"ref(none)"_s);
        badExpr("negative transparent factor", 3, u"transparent(other, -0.1)"_s);
        badExpr("transparent factor above one", 0, u"transparent(other, 1.2)"_s);
        badExpr("lighten percentage typo above one", 1, u"lighten(other, 12)"_s);
        badExpr("mix missing third argument", 2, u"mix(a, b)"_s);
        badExpr("unclosed parenthesis", 3, u"darken(other, 0.2"_s);
        badExpr("trailing token", 0, u"#112233 extra"_s);
    }

    void rejectsInvalidRegistrations()
    {
        QFETCH(QString, id);
        QFETCH(ColorDefaults, defaults);

        ColorRegistry registry;
        const ColorId registered = registry.registerColor(id, defaults);
        QVERIFY(!registered.isValid());
        QCOMPARE(registered.index(), -1);
        QCOMPARE(registry.count(), 0);
    }

    void rejectsDuplicateIdWithoutOverwritingExistingColor()
    {
        ColorRegistry registry;
        const ColorId first = registry.registerColor(u"tab.activeBackground"_s,
                                                     uniformDefaults(u"#ead9fa"_s),
                                                     u"Active tab background."_s);
        QVERIFY(first.isValid());
        QCOMPARE(first.index(), 0);
        QCOMPARE(registry.find(u"tab.activeBackground"), first);
        QCOMPARE(registry.idOf(first), u"tab.activeBackground"_s);

        const ColorId duplicate = registry.registerColor(u"tab.activeBackground"_s,
                                                         uniformDefaults(u"#000000"_s));
        QVERIFY(!duplicate.isValid());
        QCOMPARE(registry.count(), 1);
        QCOMPARE(registry.find(u"tab.activeBackground"), first);

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(ColorThemeType::Light, {}, diagnostics);
        QCOMPARE(diagnostics, QStringList{});
        QCOMPARE(resolved.color(first), QColor(0xea, 0xd9, 0xfa));
    }

    void resolvesEachThemeTypeAndExplicitOverrides_data()
    {
        QTest::addColumn<ColorThemeType>("type");
        QTest::addColumn<ColorMap>("explicitColors");
        QTest::addColumn<QColor>("expectedBase");
        QTest::addColumn<QColor>("expectedDerived");

        const auto row = [](const char* name, ColorThemeType type,
                            const ColorMap& explicitColors,
                            const QColor& base, const QColor& derived) {
            QTest::newRow(name) << type << explicitColors << base << derived;
        };

        row("light defaults", ColorThemeType::Light, {},
            QColor(0xea, 0xd9, 0xfa), QColor(0xea, 0xd9, 0xfa, 102));
        row("dark defaults", ColorThemeType::Dark, {},
            QColor(0x1d, 0x1a, 0x22), QColor(0x1d, 0x1a, 0x22, 102));
        row("high contrast dark defaults", ColorThemeType::HighContrastDark, {},
            QColor(0x00, 0x00, 0x00), QColor(0x6f, 0xc3, 0xdf));
        row("high contrast light defaults", ColorThemeType::HighContrastLight, {},
            QColor(0xff, 0xff, 0xff), QColor(0x0f, 0x4a, 0x85));
        row("explicit base updates derived expression", ColorThemeType::Dark,
            {{u"surface.base"_s, QColor::fromRgbF(0.2f, 0.4f, 0.6f, 1.0f)}},
            QColor(51, 102, 153, 255), QColor(51, 102, 153, 102));
        row("explicit derived overrides its own expression", ColorThemeType::Light,
            {{u"surface.derived"_s, QColor(0x12, 0x34, 0x56, 0x78)}},
            QColor(0xea, 0xd9, 0xfa), QColor(0x12, 0x34, 0x56, 0x78));
    }

    void resolvesEachThemeTypeAndExplicitOverrides()
    {
        QFETCH(ColorThemeType, type);
        QFETCH(ColorMap, explicitColors);
        QFETCH(QColor, expectedBase);
        QFETCH(QColor, expectedDerived);

        ColorRegistry registry;
        const ColorId base = registry.registerColor(
            u"surface.base"_s, {u"#ead9fa"_s, u"#1d1a22"_s, u"#000000"_s, u"#ffffff"_s});
        const ColorId derived = registry.registerColor(
            u"surface.derived"_s,
            {u"transparent(surface.base, 0.4)"_s, u"transparent(surface.base, 0.4)"_s,
             u"#6fc3df"_s, u"#0f4a85"_s});

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(type, explicitColors, diagnostics);
        QCOMPARE(diagnostics, QStringList{});
        QCOMPARE(resolved.type(), type);
        QCOMPARE(resolved.color(base), expectedBase);
        QCOMPARE(resolved.color(derived), expectedDerived);
        QCOMPARE(resolved.color(base).spec(), QColor::Rgb);
        QVERIFY(!resolved.color(ColorId{}).isValid());
    }

    void resolvesForwardAndDiamondReferenceChains()
    {
        ColorRegistry registry;
        // Registered before the targets they reference.
        const ColorId top = registry.registerColor(u"chain.top"_s, uniformDefaults(u"mix(chain.left, chain.right, 0.5)"_s));
        const ColorId left = registry.registerColor(u"chain.left"_s, uniformDefaults(u"ref(chain.root)"_s));
        const ColorId right = registry.registerColor(u"chain.right"_s, uniformDefaults(u"lighten(chain.root, 0.25)"_s));
        const ColorId root = registry.registerColor(u"chain.root"_s, uniformDefaults(u"#336699"_s));

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(ColorThemeType::Light, {}, diagnostics);
        QCOMPARE(diagnostics, QStringList{});
        QCOMPARE(resolved.color(root), QColor(51, 102, 153));
        QCOMPARE(resolved.color(left), QColor(51, 102, 153));
        QCOMPARE(resolved.color(right), QColor(64, 128, 191));
        QCOMPARE(resolved.color(top), QColor(58, 116, 173));
    }

    void detectsCyclesAndFallsBackToTransparent_data()
    {
        QTest::addColumn<EntryList>("entries");
        QTest::addColumn<QStringList>("cyclicIds");

        QTest::newRow("self reference")
            << EntryList{{u"a"_s, u"ref(a)"_s}}
            << QStringList{u"a"_s};
        QTest::newRow("two-node cycle")
            << EntryList{{u"a"_s, u"ref(b)"_s}, {u"b"_s, u"ref(a)"_s}}
            << QStringList{u"a"_s, u"b"_s};
        QTest::newRow("three-node cycle")
            << EntryList{{u"a"_s, u"ref(b)"_s}, {u"b"_s, u"transparent(c, 0.5)"_s}, {u"c"_s, u"ref(a)"_s}}
            << QStringList{u"a"_s, u"b"_s, u"c"_s};
        QTest::newRow("transform inside cycle still falls back to transparent")
            << EntryList{{u"a"_s, u"mix(#ffffff, b, 0.5)"_s}, {u"b"_s, u"ref(a)"_s}}
            << QStringList{u"a"_s, u"b"_s};
        QTest::newRow("transform inside cycle reversed registration order")
            << EntryList{{u"b"_s, u"ref(a)"_s}, {u"a"_s, u"mix(#ffffff, b, 0.5)"_s}}
            << QStringList{u"a"_s, u"b"_s};
    }

    void detectsCyclesAndFallsBackToTransparent()
    {
        QFETCH(EntryList, entries);
        QFETCH(QStringList, cyclicIds);

        ColorRegistry registry;
        const ColorId healthy = registry.registerColor(u"healthy"_s, uniformDefaults(u"#224466"_s));
        for (const auto& [id, expr] : entries)
            QVERIFY(registry.registerColor(id, uniformDefaults(expr)).isValid());

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(ColorThemeType::Light, {}, diagnostics);
        QVERIFY(!diagnostics.isEmpty());
        QCOMPARE(resolved.color(healthy), QColor(0x22, 0x44, 0x66));
        for (const QString& id : cyclicIds) {
            const ColorId colorId = registry.find(id);
            QVERIFY(colorId.isValid());
            QCOMPARE(resolved.color(colorId), QColor(0, 0, 0, 0));
        }

        // An explicit override breaks the cycle cleanly.
        QStringList overrideDiagnostics;
        const ResolvedColors broken = registry.resolve(
            ColorThemeType::Light, {{cyclicIds.first(), QColor(0x33, 0x66, 0x99)}}, overrideDiagnostics);
        QCOMPARE(overrideDiagnostics, QStringList{});
        QCOMPARE(broken.color(registry.find(cyclicIds.first())), QColor(0x33, 0x66, 0x99));
    }

    void reportsReferencesToUnregisteredIds_data()
    {
        QTest::addColumn<QString>("expression");
        QTest::newRow("ref") << u"ref(missing.id)"_s;
        QTest::newRow("transparent") << u"transparent(missing.id, 0.4)"_s;
        QTest::newRow("lighten") << u"lighten(missing.id, 0.2)"_s;
        QTest::newRow("darken") << u"darken(missing.id, 0.2)"_s;
    }

    void reportsReferencesToUnregisteredIds()
    {
        QFETCH(QString, expression);

        ColorRegistry registry;
        const ColorId healthy = registry.registerColor(u"healthy"_s, uniformDefaults(u"#112233"_s));
        const ColorId broken = registry.registerColor(u"broken"_s, uniformDefaults(expression));
        QVERIFY(broken.isValid());

        QStringList diagnostics;
        const ResolvedColors resolved = registry.resolve(ColorThemeType::Dark, {}, diagnostics);
        QCOMPARE(diagnostics.size(), 1);
        QVERIFY(diagnostics.first().contains(u"broken"));
        QVERIFY(diagnostics.first().contains(u"missing.id"));
        QCOMPARE(resolved.color(broken), QColor(0, 0, 0, 0));
        QCOMPARE(resolved.color(healthy), QColor(0x11, 0x22, 0x33));
    }
};

WINDOW_SYSTEM_TEST_MAIN(ColorRegistryTest, "color-registry", Core)
#include "color_registry_test.moc"
