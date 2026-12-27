// SPDX-License-Identifier: MIT
#include "commands/tab_presentation_commands.hpp"
#include "style/tab_appearance_p.hpp"
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QSet>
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
    void contentSymbolsFollowRegisteredTypesAndTabVisibility();
    void folderIconsRoundTripThroughCommandsLayoutAndRejectUnknownNames();
};

void TabAppearanceTest::defaultsHaveSeparatePlacementAndConservativeFlags()
{
    WindowManager manager;
    const auto appearance = manager.tabAppearance();
    QCOMPARE(appearance.centralPlacement, TabBarPlacement::Top);
    QCOMPARE(appearance.pinnedPlacement, TabBarPlacement::Top);
    QVERIFY(!appearance.multiline); QVERIFY(appearance.showAllRows);
    QCOMPARE(appearance.rowExpansion, TabRowExpansion::Overlay); QVERIFY(!appearance.wheelExpandRows);
    QCOMPARE(appearance.minimumTabWidth, defaultMinimumTabWidth);
    QCOMPARE(appearance.verticalTabWidth, defaultVerticalTabWidth);
    QVERIFY(appearance.showIcons); QVERIFY(appearance.showNewTabButton); QVERIFY(!appearance.showNumbers);
    QVERIFY(appearance.showGroupNames);
    QVERIFY(!appearance.showSidebarIcons); QVERIFY(!appearance.showSidebarNumbers);
    QVERIFY(!appearance.clipSidebarTitles); QCOMPARE(appearance.maximumSidebarTitleWidth, defaultTabTitleWidth);
    QCOMPARE(appearance.maximumStickyTabWidth, defaultMaximumStickyTabWidth);
    QVERIFY(!appearance.stickyTabsOnSeparateRow);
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
    appearance.multiline = true; appearance.wheelExpandRows = true;
    appearance.showAllRows = false; appearance.rowExpansion = TabRowExpansion::Push;
    appearance.minimumTabWidth = 150; appearance.verticalTabWidth = 280;
    appearance.showIcons = false; appearance.showNewTabButton = false; appearance.showNumbers = true;
    appearance.showGroupNames = false;
    appearance.showSidebarIcons = true; appearance.showSidebarNumbers = false;
    appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 251;
    appearance.maximumStickyTabWidth = 240; appearance.stickyTabsOnSeparateRow = true;
    appearance.preventStickyClose = StickyTabCloseGuard::Mouse;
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
    QTest::newRow("row-expansion") << 2;
    QTest::newRow("close-guard") << 3;
    QTest::newRow("duplicate-id") << 4;
    QTest::newRow("invalid-color") << 5;
    QTest::newRow("empty-id") << 6;
    QTest::newRow("empty-name") << 7;
    QTest::newRow("too-many-presets") << 8;
    QTest::newRow("minimum-tab-width-too-small") << 9;
    QTest::newRow("minimum-tab-width-too-large") << 10;
    QTest::newRow("sticky-tab-width-too-small") << 11;
    QTest::newRow("sticky-tab-width-too-large") << 12;
    QTest::newRow("sidebar-title-width-too-small") << 13;
    QTest::newRow("sidebar-title-width-too-large") << 14;
    QTest::newRow("vertical-tab-width-too-small") << 15;
    QTest::newRow("vertical-tab-width-too-large") << 16;
}

void TabAppearanceTest::invalidPublicAppearanceDoesNotEmitOrMutate()
{
    QFETCH(int, fault);
    WindowManager manager; const auto before = manager.saveLayout();
    auto candidate = manager.tabAppearance();
    switch (fault) {
    case 0: candidate.centralPlacement = static_cast<TabBarPlacement>(-1); break;
    case 1: candidate.pinnedPlacement = static_cast<TabBarPlacement>(9); break;
    case 2: candidate.rowExpansion = static_cast<TabRowExpansion>(9); break;
    case 3: candidate.preventStickyClose = static_cast<StickyTabCloseGuard>(9); break;
    case 4: candidate.colors.append(candidate.colors.front()); break;
    case 5: candidate.colors[0].autoHideInactive.icon = QColor{}; break;
    case 6: candidate.colors[0].id.clear(); break;
    case 7: candidate.colors[0].name.clear(); break;
    case 8:
        while (candidate.colors.size() < 129) {
            auto preset = candidate.colors.front(); preset.id = QString("color-%1").arg(candidate.colors.size());
            candidate.colors.append(preset);
        }
        break;
    case 9: candidate.minimumTabWidth = minimumTabWidthLimit - 1; break;
    case 10: candidate.minimumTabWidth = maximumTabWidthLimit + 1; break;
    case 11: candidate.maximumStickyTabWidth = minimumTabWidthLimit - 1; break;
    case 12: candidate.maximumStickyTabWidth = maximumTabWidthLimit + 1; break;
    case 13: candidate.maximumSidebarTitleWidth = minimumTabTitleWidth - 1; break;
    case 14: candidate.maximumSidebarTitleWidth = maximumTabTitleWidth + 1; break;
    case 15: candidate.verticalTabWidth = minimumVerticalTabWidth - 1; break;
    case 16: candidate.verticalTabWidth = maximumVerticalTabWidth + 1; break;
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
    QTest::newRow("minimumTabWidthString") << QString("minimumTabWidth") << QJsonValue("120");
    QTest::newRow("minimumTabWidthBoolean") << QString("minimumTabWidth") << QJsonValue(true);
    QTest::newRow("minimumTabWidthNull") << QString("minimumTabWidth") << QJsonValue(QJsonValue::Null);
    QTest::newRow("minimumTabWidthFraction") << QString("minimumTabWidth") << QJsonValue(120.5);
    QTest::newRow("minimumTabWidthSmall") << QString("minimumTabWidth") << QJsonValue(minimumTabWidthLimit - 1);
    QTest::newRow("minimumTabWidthLarge") << QString("minimumTabWidth") << QJsonValue(maximumTabWidthLimit + 1);
    QTest::newRow("stickyTabWidthFraction") << QString("maximumStickyTabWidth") << QJsonValue(200.5);
    QTest::newRow("stickyTabWidthSmall") << QString("maximumStickyTabWidth") << QJsonValue(minimumTabWidthLimit - 1);
    QTest::newRow("stickyTabWidthLarge") << QString("maximumStickyTabWidth") << QJsonValue(maximumTabWidthLimit + 1);
    QTest::newRow("sidebarTitleWidthSmall") << QString("maximumSidebarTitleWidth") << QJsonValue(minimumTabTitleWidth - 1);
    QTest::newRow("sidebarTitleWidthLarge") << QString("maximumSidebarTitleWidth") << QJsonValue(maximumTabTitleWidth + 1);
    QTest::newRow("verticalTabWidthSmall") << QString("verticalTabWidth") << QJsonValue(minimumVerticalTabWidth - 1);
    QTest::newRow("verticalTabWidthLarge") << QString("verticalTabWidth") << QJsonValue(maximumVerticalTabWidth + 1);
    QTest::newRow("rowExpansion") << QString("rowExpansion") << QJsonValue("unfold");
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
    { auto next = manager.tabAppearance(); next.showAllRows = false; next.rowExpansion = TabRowExpansion::Push; QVERIFY(manager.setTabAppearance(next)); }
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
    for (const auto& [guard, name] : {std::pair{StickyTabCloseGuard::KeyboardAndMouse, "keyboardAndMouse"},
                                     std::pair{StickyTabCloseGuard::Keyboard, "keyboard"}, std::pair{StickyTabCloseGuard::Mouse, "mouse"},
                                     std::pair{StickyTabCloseGuard::Never, "never"}}) {
        TabAppearance appearance; appearance.preventStickyClose = guard;
        QVERIFY(roundTrips(appearance, "preventStickyClose", name));
    }
    for (const auto& [width, field] : {std::pair{&TabAppearance::minimumTabWidth, "minimumTabWidth"},
                                      std::pair{&TabAppearance::maximumStickyTabWidth, "maximumStickyTabWidth"}})
        for (const int limit : {minimumTabWidthLimit, maximumTabWidthLimit}) {
            TabAppearance appearance; appearance.*width = limit;
            QVERIFY(roundTrips(appearance, field, limit));
        }
    for (const int limit : {minimumTabTitleWidth, maximumTabTitleWidth}) {
        TabAppearance appearance; appearance.maximumSidebarTitleWidth = limit;
        QVERIFY(roundTrips(appearance, "maximumSidebarTitleWidth", limit));
    }
    for (const int limit : {minimumVerticalTabWidth, maximumVerticalTabWidth}) {
        TabAppearance appearance; appearance.verticalTabWidth = limit;
        QVERIFY(roundTrips(appearance, "verticalTabWidth", limit));
    }
}

void TabAppearanceTest::omittedFieldsUseTheirOwnDefaults()
{
    TabAppearance changed;
    changed.centralPlacement = TabBarPlacement::Bottom; changed.pinnedPlacement = TabBarPlacement::Left;
    changed.rowExpansion = TabRowExpansion::Push;
    changed.preventStickyClose = StickyTabCloseGuard::Never;
    changed.minimumTabWidth = 150; changed.verticalTabWidth = 280;
    changed.maximumSidebarTitleWidth = 243; changed.maximumStickyTabWidth = 260;
    for (const auto flag : {&TabAppearance::multiline, &TabAppearance::showAllRows,
        &TabAppearance::wheelExpandRows, &TabAppearance::showIcons,
        &TabAppearance::showNewTabButton, &TabAppearance::showNumbers, &TabAppearance::showGroupNames, &TabAppearance::joinToolbars,
        &TabAppearance::showSidebarIcons, &TabAppearance::showSidebarNumbers,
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

void TabAppearanceTest::contentSymbolsFollowRegisteredTypesAndTabVisibility()
{
    WindowManager manager;
    manager.setContentSymbol(QStringLiteral("terminal"), QStringLiteral("terminal"));
    manager.setContentSymbol(QStringLiteral("files"), QStringLiteral("folder"));
    const auto window = manager.createWindow();
    const auto terminal = manager.addTab(window, {QStringLiteral("Shell"), QStringLiteral("terminal"), {}});
    const auto files = manager.addTab(window, {QStringLiteral("Browse"), QStringLiteral("files"), {}});
    const auto unregistered = manager.addTab(window, {QStringLiteral("Notes"), QStringLiteral("notes"), {}});
    const auto hidden = manager.addTab(window, {QStringLiteral("Plain"), QStringLiteral("terminal"), {}, false});
    QCOMPARE(manager.tabSymbol(terminal), QStringLiteral("terminal"));
    QCOMPARE(manager.tabSymbol(files), QStringLiteral("folder"));
    QCOMPARE(manager.tabSymbol(unregistered), QStringLiteral("window"));
    QVERIFY(manager.tabSymbol(hidden).isEmpty());

    QVERIFY(manager.setTabIconVisible(terminal, false));
    QVERIFY(manager.tabSymbol(terminal).isEmpty());
    QVERIFY(manager.setTabIconVisible(terminal, true));
    QCOMPARE(manager.tabSymbol(terminal), QStringLiteral("terminal"));

    manager.setContentSymbol(QStringLiteral("terminal"), QStringLiteral("command"));
    QCOMPARE(manager.tabSymbol(terminal), QStringLiteral("command"));
}

void TabAppearanceTest::folderIconsRoundTripThroughCommandsLayoutAndRejectUnknownNames()
{
    const auto icons = tabFolderIcons();
    QVERIFY(icons.size() > 1);
    QVERIFY(icons.first().first.isEmpty());
    QSet<QString> seen;
    for (const auto& [icon, label] : icons) {
        QVERIFY2(!seen.contains(icon), qPrintable(icon));
        QVERIFY(!label.isEmpty());
        seen.insert(icon);
    }

    WindowManager manager;
    const auto window = manager.createWindow();
    const auto first = manager.addTab(window, {QStringLiteral("First"), QStringLiteral("terminal"), {}});
    const auto second = manager.addTab(window, {QStringLiteral("Second"), QStringLiteral("terminal"), {}});
    const auto outsider = manager.addTab(window, {QStringLiteral("Outsider"), QStringLiteral("terminal"), {}});
    const auto folder = manager.createTabFolder({first, second}, QStringLiteral("Work"), QStringLiteral("blue"));
    QVERIFY(!folder.isNull());
    QVERIFY(manager.model().folder(folder)->icon.isEmpty());
    QVERIFY(manager.activateTab(first));

    for (const auto& [icon, label] : icons) {
        Q_UNUSED(label);
        QVERIFY2(manager.execute(QStringLiteral("tabFolder.setIcon"), {{QStringLiteral("icon"), icon}}, window), qPrintable(icon));
        QCOMPARE(manager.model().folder(folder)->icon, icon);
    }
    QVERIFY(manager.execute(QStringLiteral("tabFolder.setIcon"), {{QStringLiteral("icon"), QStringLiteral("star")}}, window));
    const auto snapshot = manager.saveLayout();

    QVERIFY(!manager.execute(QStringLiteral("tabFolder.setIcon"), {{QStringLiteral("icon"), QStringLiteral("no-such-icon")}}, window));
    auto invalid = *manager.model().folder(folder);
    invalid.icon = QStringLiteral("no-such-icon");
    QVERIFY(!manager.updateTabFolder(invalid));
    QCOMPARE(manager.model().folder(folder)->icon, QStringLiteral("star"));
    QCOMPARE(manager.saveLayout(), snapshot);

    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.model().folder(folder)->icon, QStringLiteral("star"));

    QVERIFY(manager.activateTab(outsider));
    QVERIFY(manager.execute(QStringLiteral("tabFolder.setIcon"),
        {{QStringLiteral("folder"), folder}, {QStringLiteral("icon"), QString()}}, window));
    QVERIFY(manager.model().folder(folder)->icon.isEmpty());
}

WINDOW_SYSTEM_TEST_MAIN(TabAppearanceTest, "tab-appearance", Gui)
#include "tab_appearance_test.moc"
