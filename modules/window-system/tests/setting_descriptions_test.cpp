// SPDX-License-Identifier: MIT
// The built-in settings without a page: which settings can be edited with
// which others, and their defaults.
#include "settings/setting_description.hpp"
#include <window_system/window_manager.hpp>
#include <QJsonObject>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>

using namespace window_system;

class SettingDescriptionsTest final : public QObject {
    Q_OBJECT
private slots:
    void aSettingAppliesOnlyWithTheOnesItNeeds_data()
    {
        QTest::addColumn<QString>("id"); QTest::addColumn<QJsonObject>("appearance"); QTest::addColumn<bool>("enabled");
        const auto row = [](const char* name, const char* id, const QJsonObject& appearance, bool enabled) {
            QTest::newRow(name) << QString::fromLatin1(id) << appearance << enabled;
        };
        const auto* wheel = "tabs.wheelExpandRows";
        row("wheel-one-row", wheel, {{"multiline", false}}, false);
        row("wheel-all-rows-shown", wheel, {{"multiline", true}, {"showAllRows", true}}, false);
        row("wheel-rows-folded", wheel, {{"multiline", true}, {"showAllRows", false}}, true);
        row("wheel-vertical-bars", wheel, {{"multiline", true}, {"showAllRows", false},
            {"centralPlacement", "left"}, {"pinnedPlacement", "right"}}, false);
        row("all-rows-one-row", "tabs.showAllRows", {{"multiline", false}}, false);
        row("all-rows-multiline", "tabs.showAllRows", {{"multiline", true}}, true);
        row("sidebar-width-clipped", "tabs.maximumSidebarTitleWidth", {{"clipSidebarTitles", true}}, true);
        row("sidebar-width-unclipped", "tabs.maximumSidebarTitleWidth", {{"clipSidebarTitles", false}}, false);
    }
    void aSettingAppliesOnlyWithTheOnesItNeeds()
    {
        QFETCH(QString, id); QFETCH(QJsonObject, appearance); QFETCH(bool, enabled);
        WindowManager manager;
        for (auto it = appearance.begin(); it != appearance.end(); ++it)
            QVERIFY(manager.settings().setValue("tabs." + it.key(), it.value()));
        const auto settings = describeSettings(&manager, [] { return WindowId{}; });
        const auto setting = std::find_if(settings.cbegin(), settings.cend(), [&](const auto& value) { return value.id == id; });
        QVERIFY(setting != settings.cend());
        QCOMPARE(setting->enabled(), enabled);
    }

    // The default that a setting goes back to is the value of a fresh manager.
    // The text of a choice does not name it as one.
    void eachSettingKnowsItsDefault()
    {
        WindowManager manager;
        for (const auto& setting : describeSettings(&manager, [] { return WindowId{}; })) {
            QVERIFY2(setting.defaultValue.isValid(), qPrintable(setting.id));
            // The bars are those of a window, and there is none.
            if (!setting.id.startsWith("window.visibility.")) QVERIFY2(setting.read() == setting.defaultValue, qPrintable(setting.id));
            for (const auto& choice : setting.choices)
                QVERIFY2(!choice.label.contains(QStringLiteral("default"), Qt::CaseInsensitive), qPrintable(choice.label));
        }
    }

    void tabWidthSettingsExposeTheirDefaultsLimitsAndValidateWrites()
    {
        WindowManager manager;
        const auto settings = describeSettings(&manager, [] { return WindowId{}; });
        for (const auto& [id, expectedDefault, field] : {
                 std::tuple{QStringLiteral("tabs.minimumTabWidth"), defaultMinimumTabWidth, &TabAppearance::minimumTabWidth},
                 std::tuple{QStringLiteral("tabs.maximumStickyTabWidth"), defaultMaximumStickyTabWidth, &TabAppearance::maximumStickyTabWidth}}) {
            const auto setting = std::find_if(settings.cbegin(), settings.cend(), [&](const auto& value) { return value.id == id; });
            QVERIFY2(setting != settings.cend(), qPrintable(id));
            QCOMPARE(setting->defaultValue.toInt(), expectedDefault);
            QCOMPARE(int(setting->minimum), minimumTabWidthLimit);
            QCOMPARE(int(setting->maximum), maximumTabWidthLimit);
            QVERIFY(setting->write(minimumTabWidthLimit));
            QCOMPARE(manager.tabAppearance().*field, minimumTabWidthLimit);
            QVERIFY(setting->write(maximumTabWidthLimit));
            QCOMPARE(manager.tabAppearance().*field, maximumTabWidthLimit);
            QVERIFY(!setting->write(minimumTabWidthLimit - 1));
            QVERIFY(!setting->write(maximumTabWidthLimit + 1));
            QCOMPARE(setting->read().toInt(), maximumTabWidthLimit);
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(SettingDescriptionsTest, "setting-descriptions", Gui)
#include "setting_descriptions_test.moc"
