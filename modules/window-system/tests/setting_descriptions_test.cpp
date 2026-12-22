// SPDX-License-Identifier: MIT
// The built-in settings without a page: which settings can be edited with
// which others, and the default each drop-down marks.
#include "settings/setting_description.hpp"
#include "style/tab_appearance_p.hpp"
#include <window_system/window_manager.hpp>
#include <QJsonObject>
#include <QTest>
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
        row("wheel-sticky-rows-folded", wheel, {{"multiline", false}, {"stickyTabsOnSeparateRow", true},
            {"stickyMultiline", true}, {"stickyShowAllRows", false}}, true);
        row("wheel-vertical-bars", wheel, {{"multiline", true}, {"showAllRows", false},
            {"centralPlacement", "left"}, {"pinnedPlacement", "right"}}, false);
        row("title-width-clipped", "tabs.maximumTitleWidth", {{"clipTitles", true}, {"clipSidebarTitles", false}}, true);
        row("title-width-sidebar-clipped", "tabs.maximumTitleWidth", {{"clipTitles", false}, {"clipSidebarTitles", true}}, false);
        row("sidebar-width-clipped", "tabs.maximumSidebarTitleWidth", {{"clipTitles", false}, {"clipSidebarTitles", true}}, true);
        row("sidebar-width-title-clipped", "tabs.maximumSidebarTitleWidth", {{"clipTitles", true}, {"clipSidebarTitles", false}}, false);
        row("shrunk-width-shrinking", "tabs.shrinkStickyTitleWidth", {{"stickySizing", "shrink"}}, true);
        row("shrunk-width-compact", "tabs.shrinkStickyTitleWidth", {{"stickySizing", "compact"}}, false);
    }
    void aSettingAppliesOnlyWithTheOnesItNeeds()
    {
        QFETCH(QString, id); QFETCH(QJsonObject, appearance); QFETCH(bool, enabled);
        WindowManager manager;
        auto json = tabAppearanceToJson(manager.tabAppearance());
        for (auto it = appearance.begin(); it != appearance.end(); ++it) json.insert(it.key(), it.value());
        TabAppearance next;
        QVERIFY(parseTabAppearance(json, next));
        QVERIFY(manager.setTabAppearance(next));
        const auto settings = describeSettings(&manager, [] { return WindowId{}; });
        const auto setting = std::find_if(settings.cbegin(), settings.cend(), [&](const auto& value) { return value.id == id; });
        QVERIFY(setting != settings.cend());
        QCOMPARE(setting->enabled(), enabled);
    }

    // The marked default is the value of a fresh manager, and the choice's
    // text does not name it as one.
    void eachDropDownMarksItsDefault()
    {
        WindowManager manager;
        for (const auto& setting : describeSettings(&manager, [] { return WindowId{}; })) {
            if (setting.kind != SettingDescription::Kind::Choice) continue;
            QVERIFY2(setting.read() == setting.defaultValue, qPrintable(setting.id));
            QCOMPARE(std::count_if(setting.choices.cbegin(), setting.choices.cend(),
                                   [&](const auto& choice) { return choice.value == setting.defaultValue; }), 1);
            for (const auto& choice : setting.choices)
                QVERIFY2(!choice.label.contains(QStringLiteral("default"), Qt::CaseInsensitive), qPrintable(choice.label));
        }
    }
};

QTEST_MAIN(SettingDescriptionsTest)
#include "setting_descriptions_test.moc"
