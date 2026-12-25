// SPDX-License-Identifier: MIT
// The built-in settings without a page: which settings can be edited with
// which others, and their defaults.
#include "settings/setting_description.hpp"
#include "style/tab_appearance_p.hpp"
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
};

WINDOW_SYSTEM_TEST_MAIN(SettingDescriptionsTest, "setting-descriptions", Gui)
#include "setting_descriptions_test.moc"
