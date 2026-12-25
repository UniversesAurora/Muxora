// SPDX-License-Identifier: MIT
// Family lists, validation and alias fallbacks. Live changes in windows are
// checked by the Quick suites that show them.
#include <window_system/interface_appearance.hpp>
#include "platform/font_families.hpp"
#include <QGuiApplication>
#include <QTest>
#include "support/test_main.hpp"
#include <limits>

using namespace window_system;
class InterfaceAppearanceTest final : public QObject {
    Q_OBJECT
private slots:
    void familyListsAndValidation();
    void familyAliasesPreserveFallbacks();
};
void InterfaceAppearanceTest::familyListsAndValidation()
{
    QCOMPARE(interfaceFontFamilies("'First Family', \"Second, Family\", sans-serif, first family"),
        QStringList({"First Family", "Second, Family", "sans-serif"}));
    InterfaceAppearanceController controller;
    const auto original = controller.appearance();
    for (auto bad : {InterfaceAppearance{"'unclosed", 13, 0}, InterfaceAppearance{{}, 0, 0},
         InterfaceAppearance{{}, 97, 0}, InterfaceAppearance{{}, 13, 9},
         InterfaceAppearance{{}, 13, std::numeric_limits<double>::quiet_NaN()}}) {
        QVERIFY(!controller.setAppearance(bad)); QVERIFY(controller.appearance() == original);
    }
    auto value = original; value.fontFamily = "Missing Family, sans-serif";
    QVERIFY(controller.setAppearance(value)); QCOMPARE(controller.font().families(), interfaceFontFamilies(value.fontFamily));
    value.zoomLevel = InterfaceAppearance::maximumZoomLevel; QVERIFY(controller.setAppearance(value));
    QCOMPARE(uiPixels(std::numeric_limits<int>::max()), std::numeric_limits<int>::max());
}
void InterfaceAppearanceTest::familyAliasesPreserveFallbacks()
{
    QStringList lookedUp;
    const auto mapped = mapFontFamilyAliases({"Legacy Family", "Typographic Family", "Missing Family", "SECOND"},
        {"Typographic Family", "Second"}, [&](const QString& name) {
            lookedUp.append(name);
            return name == "Legacy Family" ? QStringLiteral("Typographic Family") : QStringLiteral("Unavailable Target");
        });
    QCOMPARE(mapped, QStringList({"Typographic Family", "Typographic Family", "Missing Family", "SECOND"}));
    QCOMPARE(lookedUp, QStringList({"Legacy Family", "Missing Family"}));
}
WINDOW_SYSTEM_TEST_MAIN(InterfaceAppearanceTest, "interface-appearance", Gui)
#include "interface_appearance_test.moc"
