// SPDX-License-Identifier: MIT
#include "docking/tab_group_controller.hpp"
#include "style/tab_appearance_p.hpp"
#include "tab_strip_harness.hpp"
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QScopedValueRollback>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

static QJsonObject tabSettings(WindowManager& manager)
{
    QJsonObject values;
    for (const auto& setting : manager.settings().definitions())
        if (setting.id.startsWith("tabs.")) values.insert(setting.id, manager.settings().value(setting.id));
    return values;
}
class TabAppearanceTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultsHaveSeparatePlacementAndConservativeFlags();
    void appearanceAndEveryPaletteStateRoundTrip();
    void invalidPublicAppearanceDoesNotEmitOrMutate_data();
    void invalidPublicAppearanceDoesNotEmitOrMutate();
    void invalidAppearanceIsAtomic_data();
    void invalidAppearanceIsAtomic();
    void flagCommandsUseSameAppearanceAndValidateArguments();
    void namedChoicesAndWidthLimitsRoundTrip();
    void omittedFieldsUseTheirOwnDefaults();
    void verticalColumnUsesScaledWidthAndSavesAnAllowedWidth_data();
    void verticalColumnUsesScaledWidthAndSavesAnAllowedWidth();
};

void TabAppearanceTest::verticalColumnUsesScaledWidthAndSavesAnAllowedWidth_data()
{
    QTest::addColumn<double>("scale");
    QTest::newRow("80-percent") << 0.8;
    QTest::newRow("150-percent") << 1.5;
    QTest::newRow("67-percent-rounds-past-the-saved-limit") << 0.67;
}

void TabAppearanceTest::verticalColumnUsesScaledWidthAndSavesAnAllowedWidth()
{
    QFETCH(double, scale);
    const QScopedValueRollback uiScale(detail::interfaceScaleValue, scale);
    const auto theme = defaultTheme();
    TabStripController strip(theme, stripEnvironment());
    TabGroupController column(theme, strip);
    column.setEnvironment({.size = {1600, 600}});
    TabAppearance appearance;
    appearance.centralPlacement = TabBarPlacement::Left;
    appearance.verticalTabWidth = 400;
    column.setAppearance(appearance, false);
    QCOMPARE(column.columnWidth(), uiPixels(appearance.verticalTabWidth));
    QCOMPARE(strip.reservedSize(strip.availableSize()).width(), uiPixels(appearance.verticalTabWidth));

    column.beginColumnResize(0);
    column.moveColumnResize(column.environment().size.width());
    column.endColumnResize();
    const auto saved = column.takeChanges().columnState;
    QVERIFY(saved);
    QCOMPARE(saved->first, maximumVerticalTabWidth);
    column.setVerticalState(saved->first, saved->second);
    QCOMPARE(column.columnWidth(), uiPixels(maximumVerticalTabWidth));
}

void TabAppearanceTest::defaultsHaveSeparatePlacementAndConservativeFlags()
{
    WindowManager manager;
    const auto appearance = manager.tabAppearance();
    QCOMPARE(appearance.centralPlacement, TabBarPlacement::Top);
    QCOMPARE(appearance.pinnedPlacement, TabBarPlacement::Top);
    QVERIFY(!appearance.multiline); QVERIFY(!appearance.wheelExpandRows);
    QVERIFY(appearance.showIcons); QVERIFY(appearance.showNewTabButton); QVERIFY(!appearance.showNumbers);
    QVERIFY(!appearance.clipTitles); QCOMPARE(appearance.maximumTitleWidth, defaultTabTitleWidth);
    QVERIFY(!appearance.clipSidebarTitles); QCOMPARE(appearance.maximumSidebarTitleWidth, defaultTabTitleWidth);
    QCOMPARE(appearance.stickySizing, StickyTabSizing::Normal); QVERIFY(!appearance.stickyTabsOnSeparateRow);
    QCOMPARE(appearance.preventStickyClose, StickyTabCloseGuard::KeyboardAndMouse);
    QCOMPARE(appearance.colors.size(), 9);
    for (const auto& preset : appearance.colors) {
        QVERIFY(manager.tabColorPreset(preset.id).has_value());
        QCOMPARE(*manager.tabColorPreset(preset.id), preset);
        QVERIFY(preset.autoHideInactive.background != preset.autoHideActive.background);
        QCOMPARE(preset.autoHideActive, preset.groupInactive);
    }
    QVERIFY(!manager.tabColorPreset("missing")); QVERIFY(!manager.tabColorPreset({}));
}

void TabAppearanceTest::appearanceAndEveryPaletteStateRoundTrip()
{
    WindowManager manager;
    auto appearance = manager.tabAppearance();
    appearance.centralPlacement = TabBarPlacement::Bottom;
    appearance.pinnedPlacement = TabBarPlacement::Top;
    appearance.multiline = true; appearance.stickyMultiline = false; appearance.wheelExpandRows = true;
    appearance.showAllRows = false; appearance.stickyShowAllRows = true; appearance.rowExpansion = TabRowExpansion::Push;
    appearance.showIcons = false; appearance.showNewTabButton = false; appearance.showNumbers = true;
    appearance.showSidebarIcons = true; appearance.showSidebarNumbers = false;
    appearance.clipTitles = true; appearance.maximumTitleWidth = 173;
    appearance.clipSidebarTitles = false; appearance.maximumSidebarTitleWidth = 251;
    appearance.colors = {{"custom", "自定义", {QColor("#104050"), QColor("#fafafa"), QColor("#123456"), QColor("#345678")},
        {QColor("#203040"), QColor("#abcdef"), QColor("#777777"), QColor("#333333")},
        {QColor("#667788"), QColor("#ffffff"), QColor("#8899aa"), QColor("#aabbcc")},
        {QColor("#445566"), QColor("#bbbbbb"), QColor("#223344"), QColor("#778899")}}};
    // A built-in ID keeps the stored colors, not the built-in ones.
    auto customized = defaultTabColorPresets().at(1); customized.groupInactive.text = QColor("#123456");
    appearance.colors.append(customized);
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    QVERIFY(manager.setTabAppearance(appearance)); QCOMPARE(manager.tabAppearance(), appearance);
    QCOMPARE(changed.size(), 1);
    QVERIFY(manager.setTabAppearance(appearance)); QCOMPARE(changed.size(), 1);
    const auto json = tabSettings(manager);
    const auto palette = json.value("tabs.colors").toArray(); QCOMPARE(palette.size(), 2);
    const auto definition = palette.first().toObject(); QCOMPARE(definition.size(), 6);
    QCOMPARE(definition.value("id").toString(), QStringLiteral("custom"));
    const QStringList states{"groupActive", "groupInactive", "autoHideActive", "autoHideInactive"};
    for (const auto& state : states) {
        const auto colors = definition.value(state).toObject(); QCOMPARE(colors.size(), 4);
        for (const auto* channel : {"background", "text", "line", "icon"})
            QVERIFY(QColor(colors.value(channel).toString()).isValid());
    }
    WindowManager restored;
    QVERIFY(restored.settings().load(json).isEmpty()); QCOMPARE(restored.tabAppearance(), appearance);
    QCOMPARE(tabSettings(restored), json);
    QVERIFY(restored.settings().load({}).isEmpty()); QCOMPARE(restored.tabAppearance(), TabAppearance{});
}

void TabAppearanceTest::invalidPublicAppearanceDoesNotEmitOrMutate_data()
{
    QTest::addColumn<int>("fault");
    QTest::newRow("central-placement") << 0;
    QTest::newRow("pinned-placement") << 1;
    QTest::newRow("sticky-sizing") << 2;
    QTest::newRow("duplicate-id") << 3;
    QTest::newRow("invalid-color") << 4;
    QTest::newRow("empty-id") << 5;
    QTest::newRow("empty-name") << 6;
    QTest::newRow("too-many-presets") << 7;
    QTest::newRow("title-width-too-small") << 8;
    QTest::newRow("title-width-too-large") << 9;
    QTest::newRow("sidebar-title-width-too-small") << 10;
    QTest::newRow("sidebar-title-width-too-large") << 11;
    QTest::newRow("shrink-width-too-small") << 12;
    QTest::newRow("shrink-width-too-large") << 13;
}

void TabAppearanceTest::invalidPublicAppearanceDoesNotEmitOrMutate()
{
    QFETCH(int, fault);
    WindowManager manager; const auto before = manager.saveLayout();
    auto candidate = manager.tabAppearance();
    switch (fault) {
    case 0: candidate.centralPlacement = static_cast<TabBarPlacement>(-1); break;
    case 1: candidate.pinnedPlacement = static_cast<TabBarPlacement>(9); break;
    case 2: candidate.stickySizing = static_cast<StickyTabSizing>(9); break;
    case 3: candidate.colors.append(candidate.colors.front()); break;
    case 4: candidate.colors[0].autoHideInactive.icon = QColor{}; break;
    case 5: candidate.colors[0].id.clear(); break;
    case 6: candidate.colors[0].name.clear(); break;
    case 7:
        while (candidate.colors.size() < 129) {
            auto preset = candidate.colors.front(); preset.id = QString("color-%1").arg(candidate.colors.size());
            candidate.colors.append(preset);
        }
        break;
    case 8: candidate.maximumTitleWidth = minimumTabTitleWidth - 1; break;
    case 9: candidate.maximumTitleWidth = maximumTabTitleWidth + 1; break;
    case 10: candidate.maximumSidebarTitleWidth = minimumTabTitleWidth - 1; break;
    case 11: candidate.maximumSidebarTitleWidth = maximumTabTitleWidth + 1; break;
    case 12: candidate.shrinkStickyTitleWidth = minimumTabTitleWidth - 1; break;
    case 13: candidate.shrinkStickyTitleWidth = maximumTabTitleWidth + 1; break;
    }
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.setTabAppearance(candidate)); QCOMPARE(manager.saveLayout(), before); QCOMPARE(changed.size(), 0);
    QCOMPARE(manager.tabAppearance(), TabAppearance{});
}

void TabAppearanceTest::invalidAppearanceIsAtomic_data()
{
    QTest::addColumn<QString>("field"); QTest::addColumn<QJsonValue>("value");
    QTest::newRow("wrongPlacement") << QString("centralPlacement") << QJsonValue("middle");
    QTest::newRow("wrongPinnedPlacement") << QString("pinnedPlacement") << QJsonValue(false);
    QTest::newRow("wrongFlag") << QString("showIcons") << QJsonValue("false");
    QTest::newRow("titleWidthString") << QString("maximumTitleWidth") << QJsonValue("160");
    QTest::newRow("titleWidthBoolean") << QString("maximumTitleWidth") << QJsonValue(true);
    QTest::newRow("titleWidthNull") << QString("maximumTitleWidth") << QJsonValue(QJsonValue::Null);
    QTest::newRow("titleWidthFraction") << QString("maximumTitleWidth") << QJsonValue(160.5);
    QTest::newRow("titleWidthSmall") << QString("maximumTitleWidth") << QJsonValue(minimumTabTitleWidth - 1);
    QTest::newRow("titleWidthLarge") << QString("maximumTitleWidth") << QJsonValue(maximumTabTitleWidth + 1);
    QTest::newRow("sidebarTitleWidth") << QString("maximumSidebarTitleWidth") << QJsonValue(maximumTabTitleWidth + 1);
    QTest::newRow("shrinkWidth") << QString("shrinkStickyTitleWidth") << QJsonValue(minimumTabTitleWidth - 1);
    QTest::newRow("verticalTabWidth") << QString("verticalTabWidth") << QJsonValue(minimumVerticalTabWidth - 1);
    QTest::newRow("rowExpansion") << QString("rowExpansion") << QJsonValue("unfold");
    QTest::newRow("unknownStickySizing") << QString("stickySizing") << QJsonValue("tiny");
    QTest::newRow("stickySizingNumber") << QString("stickySizing") << QJsonValue(1);
    QTest::newRow("unknownCloseGuard") << QString("preventStickyClose") << QJsonValue("always");
    QTest::newRow("closeGuardLuaName") << QString("preventStickyClose") << QJsonValue("keyboard_and_mouse");
    QTest::newRow("paletteObject") << QString("colors") << QJsonValue(QJsonObject{});
    QTest::newRow("incompletePreset") << QString("colors") << QJsonValue(QJsonArray{QJsonObject{{"id", "blue"}, {"name", "蓝色"}}});
    auto palette = tabColorsToJson(TabAppearance{}.colors);
    auto duplicate = palette; duplicate.append(palette.at(0));
    QTest::newRow("duplicatePaletteId") << QString("colors") << QJsonValue(duplicate);
    auto preset = palette.at(0).toObject(); auto active = preset.value("groupActive").toObject();
    active.insert("text", "not-a-color"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("invalidStateColor") << QString("colors") << QJsonValue(palette);
    palette = tabColorsToJson(TabAppearance{}.colors);
    preset = palette.at(0).toObject(); preset.insert("unexpected", "value"); palette[0] = preset;
    QTest::newRow("unexpectedPresetField") << QString("colors") << QJsonValue(palette);
    palette = tabColorsToJson(TabAppearance{}.colors);
    preset = palette.at(0).toObject(); active = preset.value("groupActive").toObject();
    active.insert("text", "#ffff"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("shortStateColor") << QString("colors") << QJsonValue(palette);
    palette = tabColorsToJson(TabAppearance{}.colors);
    preset = palette.at(0).toObject(); active = preset.value("groupActive").toObject();
    active.insert("extra", "#ffffff"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("unexpectedStateChannel") << QString("colors") << QJsonValue(palette);
}

void TabAppearanceTest::invalidAppearanceIsAtomic()
{
    QFETCH(QString, field); QFETCH(QJsonValue, value);
    WindowManager manager;
    const auto before = manager.tabAppearance();
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.settings().setValue("tabs." + field, value));
    QCOMPARE(manager.tabAppearance(), before); QCOMPARE(changes.size(), 0);
}

void TabAppearanceTest::flagCommandsUseSameAppearanceAndValidateArguments()
{
    WindowManager manager;
    for (const auto& item : {std::pair{"presentation.toggleIcons", &TabAppearance::showIcons},
        std::pair{"presentation.toggleNewTabButton", &TabAppearance::showNewTabButton},
        std::pair{"presentation.toggleNumbers", &TabAppearance::showNumbers},
        std::pair{"presentation.toggleSidebarIcons", &TabAppearance::showSidebarIcons},
        std::pair{"presentation.toggleSidebarNumbers", &TabAppearance::showSidebarNumbers},
        std::pair{"presentation.toggleTitleClipping", &TabAppearance::clipTitles},
        std::pair{"presentation.toggleSidebarTitleClipping", &TabAppearance::clipSidebarTitles}}) {
        // Each command changes its own flag and nothing else.
        auto expected = manager.tabAppearance();
        for (const bool visible : {false, true}) {
            expected.*item.second = visible;
            QVERIFY(manager.execute(item.first, {{"visible", visible}})); QCOMPARE(manager.tabAppearance(), expected);
        }
        QVERIFY(!manager.execute(item.first, {{"visible", "false"}})); QCOMPARE(manager.tabAppearance(), expected);
        expected.*item.second = false;
        QVERIFY(manager.execute(item.first)); QCOMPARE(manager.tabAppearance(), expected);
    }
    QVERIFY(!manager.execute("presentation.toggleWheelExpandRows"));
    QVERIFY(manager.execute("presentation.toggleMultiline"));
    // Wheel expansion needs collapsed rows as well.
    QVERIFY(!manager.execute("presentation.toggleWheelExpandRows"));
    { auto next = manager.tabAppearance(); next.showAllRows = false; next.stickyShowAllRows = false; next.rowExpansion = TabRowExpansion::Push; QVERIFY(manager.setTabAppearance(next)); }
    QVERIFY(manager.execute("presentation.toggleWheelExpandRows")); QVERIFY(manager.tabAppearance().wheelExpandRows);
    // Turning several rows off keeps wheel expansion for when they return.
    QVERIFY(manager.execute("presentation.toggleMultiline")); QVERIFY(manager.tabAppearance().wheelExpandRows);
    QVERIFY(!manager.execute("presentation.toggleWheelExpandRows")); QVERIFY(manager.tabAppearance().wheelExpandRows);
    QVERIFY(manager.execute("presentation.toggleMultiline")); QVERIFY(manager.tabAppearance().wheelExpandRows);
    QVERIFY(manager.execute("presentation.toggleMultiline"));
    WindowManager restored; QVERIFY(restored.settings().load(tabSettings(manager)).isEmpty());
    const auto parsed = restored.tabAppearance();
    QVERIFY(!parsed.multiline); QVERIFY(parsed.wheelExpandRows);
    QVERIFY(manager.execute("presentation.setCentralPlacement", {{"position", "bottom"}}));
    QCOMPARE(manager.tabAppearance().centralPlacement, TabBarPlacement::Bottom);
    QCOMPARE(manager.tabAppearance().pinnedPlacement, TabBarPlacement::Top);
    QVERIFY(!manager.execute("presentation.setPinnedPlacement", {{"position", "middle"}}));
}

void TabAppearanceTest::namedChoicesAndWidthLimitsRoundTrip()
{
    const auto roundTrips = [](const TabAppearance& appearance, const char* field, const QJsonValue& stored) {
        WindowManager manager, restored;
        return manager.setTabAppearance(appearance) && manager.settings().value(QStringLiteral("tabs.") + field) == stored
            && restored.settings().load(tabSettings(manager)).isEmpty() && restored.tabAppearance() == appearance;
    };
    for (const auto& [sizing, name] : {std::pair{StickyTabSizing::Normal, "normal"}, std::pair{StickyTabSizing::Compact, "compact"},
                                      std::pair{StickyTabSizing::Shrink, "shrink"}}) {
        TabAppearance appearance; appearance.stickySizing = sizing;
        QVERIFY(roundTrips(appearance, "stickySizing", name));
    }
    for (const auto& [guard, name] : {std::pair{StickyTabCloseGuard::KeyboardAndMouse, "keyboardAndMouse"},
                                     std::pair{StickyTabCloseGuard::Keyboard, "keyboard"}, std::pair{StickyTabCloseGuard::Mouse, "mouse"},
                                     std::pair{StickyTabCloseGuard::Never, "never"}}) {
        TabAppearance appearance; appearance.preventStickyClose = guard;
        QVERIFY(roundTrips(appearance, "preventStickyClose", name));
    }
    for (const auto& [width, field] : {std::pair{&TabAppearance::maximumTitleWidth, "maximumTitleWidth"},
                                      std::pair{&TabAppearance::maximumSidebarTitleWidth, "maximumSidebarTitleWidth"},
                                      std::pair{&TabAppearance::shrinkStickyTitleWidth, "shrinkStickyTitleWidth"}})
        for (const int limit : {minimumTabTitleWidth, maximumTabTitleWidth}) {
            TabAppearance appearance; appearance.*width = limit;
            QVERIFY(roundTrips(appearance, field, limit));
        }
}

void TabAppearanceTest::omittedFieldsUseTheirOwnDefaults()
{
    TabAppearance changed;
    changed.centralPlacement = TabBarPlacement::Bottom; changed.pinnedPlacement = TabBarPlacement::Left;
    changed.rowExpansion = TabRowExpansion::Push; changed.stickySizing = StickyTabSizing::Shrink;
    changed.preventStickyClose = StickyTabCloseGuard::Never;
    changed.verticalTabWidth = 201; changed.maximumTitleWidth = 137;
    changed.maximumSidebarTitleWidth = 243; changed.shrinkStickyTitleWidth = 91;
    for (const auto flag : {&TabAppearance::multiline, &TabAppearance::showAllRows, &TabAppearance::stickyMultiline,
        &TabAppearance::stickyShowAllRows, &TabAppearance::wheelExpandRows, &TabAppearance::showIcons,
        &TabAppearance::showNewTabButton, &TabAppearance::showNumbers, &TabAppearance::showGroupNames,
        &TabAppearance::showSidebarIcons, &TabAppearance::showSidebarNumbers, &TabAppearance::clipTitles,
        &TabAppearance::clipSidebarTitles, &TabAppearance::stickyTabsOnSeparateRow})
        changed.*flag = !(changed.*flag);
    changed.colors.removeLast();
    WindowManager manager;
    const auto defaults = tabSettings(manager);
    QVERIFY(manager.setTabAppearance(changed));
    const auto complete = tabSettings(manager);
    for (const auto& field : complete.keys()) {
        QVERIFY2(complete.value(field) != defaults.value(field), qPrintable(field));
        auto omitted = complete; omitted.remove(field);
        auto expected = complete; expected.insert(field, defaults.value(field));
        QVERIFY2(manager.settings().load(omitted).isEmpty(), qPrintable(field));
        QCOMPARE(tabSettings(manager), expected);
    }
    QVERIFY(manager.settings().load({}).isEmpty()); QCOMPARE(manager.tabAppearance(), TabAppearance{});
}

WINDOW_SYSTEM_TEST_MAIN(TabAppearanceTest, "tab-appearance", Gui)
#include "tab_appearance_test.moc"
