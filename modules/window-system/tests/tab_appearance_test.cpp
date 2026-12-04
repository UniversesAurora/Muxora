// SPDX-License-Identifier: MIT
#include <window_system/window_manager.hpp>
#include "style/tab_appearance_p.hpp"

#include <QJsonArray>
#include <QSignalSpy>
#include <QTest>
#include <limits>

using namespace window_system;

class TabAppearanceTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultsHaveSeparatePlacementAndConservativeFlags();
    void explicitPaletteValuesRoundTripWithBuiltinIds();
    void appearanceAndEveryPaletteStateRoundTrip();
    void invalidPublicAppearanceDoesNotEmitOrMutate_data();
    void invalidPublicAppearanceDoesNotEmitOrMutate();
    void invalidAppearanceIsAtomic_data();
    void invalidAppearanceIsAtomic();
    void flagCommandsUseSameAppearanceAndValidateArguments();
    void sidebarFlagsHaveIndependentDefaultsPersistenceAndCommands();
    void titleClippingRetainsWidthAndDefaultsOmittedFields();
    void sidebarTitleClippingIsIndependentInLayoutSnapshots();
    void stickySizingRoundTripsThroughJsonAndLayout();
};

void TabAppearanceTest::defaultsHaveSeparatePlacementAndConservativeFlags()
{
    WindowManager manager(WindowManager::Presentation::External);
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

void TabAppearanceTest::stickySizingRoundTripsThroughJsonAndLayout()
{
    for (const auto& [sizing, name] : {std::pair{StickyTabSizing::Normal, "normal"}, std::pair{StickyTabSizing::Compact, "compact"},
                                      std::pair{StickyTabSizing::Shrink, "shrink"}}) {
        TabAppearance appearance; appearance.stickySizing = sizing;
        const auto json = tabAppearanceToJson(appearance);
        QCOMPARE(json.value("stickySizing").toString(), QString::fromLatin1(name));
        TabAppearance parsed; QVERIFY(parseTabAppearance(json, parsed)); QCOMPARE(parsed, appearance);
    }
    for (const auto& [guard, name] : {std::pair{StickyTabCloseGuard::KeyboardAndMouse, "keyboardAndMouse"},
                                     std::pair{StickyTabCloseGuard::Keyboard, "keyboard"}, std::pair{StickyTabCloseGuard::Mouse, "mouse"},
                                     std::pair{StickyTabCloseGuard::Never, "never"}}) {
        TabAppearance appearance; appearance.preventStickyClose = guard;
        const auto json = tabAppearanceToJson(appearance);
        QCOMPARE(json.value("preventStickyClose").toString(), QString::fromLatin1(name));
        TabAppearance parsed; QVERIFY(parseTabAppearance(json, parsed)); QCOMPARE(parsed, appearance);
    }
    for (const int width : {minimumTabTitleWidth, 137, maximumTabTitleWidth}) {
        TabAppearance appearance; appearance.shrinkStickyTitleWidth = width;
        const auto json = tabAppearanceToJson(appearance);
        QCOMPARE(json.value("shrinkStickyTitleWidth").toInt(), width);
        TabAppearance parsed; QVERIFY(parseTabAppearance(json, parsed)); QCOMPARE(parsed, appearance);
    }
    auto json = tabAppearanceToJson(TabAppearance{}); json.remove("stickySizing"); json.remove("shrinkStickyTitleWidth");
    TabAppearance parsed; parsed.stickySizing = StickyTabSizing::Shrink; parsed.shrinkStickyTitleWidth = 200;
    QVERIFY(parseTabAppearance(json, parsed)); QCOMPARE(parsed.stickySizing, StickyTabSizing::Normal);
    QCOMPARE(parsed.shrinkStickyTitleWidth, defaultShrinkStickyTitleWidth); QCOMPARE(defaultShrinkStickyTitleWidth, 40);
    WindowManager manager(WindowManager::Presentation::External); manager.createWindow();
    auto appearance = manager.tabAppearance(); appearance.stickySizing = StickyTabSizing::Compact;
    QVERIFY(manager.setTabAppearance(appearance));
    WindowManager restored(WindowManager::Presentation::External); QVERIFY(restored.restoreLayout(manager.saveLayout()));
    QCOMPARE(restored.tabAppearance().stickySizing, StickyTabSizing::Compact);
    appearance.stickySizing = StickyTabSizing(7);
    QVERIFY(!manager.setTabAppearance(appearance)); QCOMPARE(manager.tabAppearance().stickySizing, StickyTabSizing::Compact);
}

void TabAppearanceTest::explicitPaletteValuesRoundTripWithBuiltinIds()
{
    auto saved = TabAppearance{};
    for (auto& preset : saved.colors) {
        const auto accent = preset.groupActive.line;
        preset.groupActive.icon = accent;
        preset.groupInactive = {QColor("#f7f7f8"), QColor("#3c4043"), accent, QColor("#5f6368")};
        preset.autoHideActive = {accent, QColor(Qt::white), accent, QColor(Qt::white)};
        preset.autoHideInactive = {QColor("#6A568C"), QColor(Qt::white), accent, QColor(Qt::white)};
    }
    auto customized = saved.colors[1]; customized.groupInactive.text = QColor("#123456");
    saved.colors[1] = customized;
    TabAppearance restored;
    QVERIFY(parseTabAppearance(tabAppearanceToJson(saved), restored));
    QCOMPARE(restored, saved);
    TabAppearance again;
    QVERIFY(parseTabAppearance(tabAppearanceToJson(restored), again)); QCOMPARE(again, restored);
    WindowManager manager(WindowManager::Presentation::External);
    QVERIFY(manager.setTabAppearance(saved));
    const auto snapshot = manager.saveLayout();
    WindowManager restoredManager(WindowManager::Presentation::External);
    QVERIFY(restoredManager.restoreLayout(snapshot));
    QCOMPARE(restoredManager.tabAppearance(), saved);
    QCOMPARE(restoredManager.saveLayout().value("tabAppearance"), snapshot.value("tabAppearance"));
}

void TabAppearanceTest::appearanceAndEveryPaletteStateRoundTrip()
{
    WindowManager manager(WindowManager::Presentation::External);
    auto appearance = manager.tabAppearance();
    appearance.centralPlacement = TabBarPlacement::Bottom;
    appearance.pinnedPlacement = TabBarPlacement::Top;
    appearance.multiline = true; appearance.stickyMultiline = true; appearance.wheelExpandRows = true;
    appearance.showIcons = false; appearance.showNewTabButton = false; appearance.showNumbers = true;
    appearance.clipTitles = true; appearance.maximumTitleWidth = 173;
    appearance.clipSidebarTitles = false; appearance.maximumSidebarTitleWidth = 251;
    appearance.colors = {{"custom", "自定义", {QColor("#104050"), QColor("#fafafa"), QColor("#123456"), QColor("#345678")},
        {QColor("#203040"), QColor("#abcdef"), QColor("#777777"), QColor("#333333")},
        {QColor("#667788"), QColor("#ffffff"), QColor("#8899aa"), QColor("#aabbcc")},
        {QColor("#445566"), QColor("#bbbbbb"), QColor("#223344"), QColor("#778899")}}};
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    QVERIFY(manager.setTabAppearance(appearance)); QCOMPARE(manager.tabAppearance(), appearance);
    QCOMPARE(changed.size(), 1);
    QVERIFY(manager.setTabAppearance(appearance)); QCOMPARE(changed.size(), 1);
    const auto snapshot = manager.saveLayout();
    const auto json = snapshot.value("tabAppearance").toObject();
    const auto palette = json.value("colors").toArray(); QCOMPARE(palette.size(), 1);
    const auto definition = palette.first().toObject(); QCOMPARE(definition.size(), 6);
    QCOMPARE(definition.value("id").toString(), QStringLiteral("custom"));
    const QStringList states{"groupActive", "groupInactive", "autoHideActive", "autoHideInactive"};
    for (const auto& state : states) {
        const auto colors = definition.value(state).toObject(); QCOMPARE(colors.size(), 4);
        for (const auto* channel : {"background", "text", "line", "icon"})
            QVERIFY(QColor(colors.value(channel).toString()).isValid());
    }
    WindowManager restored(WindowManager::Presentation::External);
    QVERIFY(restored.restoreLayout(snapshot)); QCOMPARE(restored.tabAppearance(), appearance);
    QCOMPARE(restored.saveLayout().value("tabAppearance"), snapshot.value("tabAppearance"));
    auto omittedAppearance = snapshot; omittedAppearance.remove("tabAppearance");
    QVERIFY(restored.restoreLayout(omittedAppearance)); QCOMPARE(restored.tabAppearance(), TabAppearance{});
}

void TabAppearanceTest::invalidPublicAppearanceDoesNotEmitOrMutate_data()
{
    QTest::addColumn<int>("fault");
    QTest::newRow("central-placement") << 0;
    QTest::newRow("pinned-placement") << 1;
    QTest::newRow("wheel-needs-multiline") << 2;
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
    WindowManager manager(WindowManager::Presentation::External); const auto before = manager.saveLayout();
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
}

void TabAppearanceTest::invalidAppearanceIsAtomic_data()
{
    QTest::addColumn<QString>("field"); QTest::addColumn<QJsonValue>("value");
    QTest::newRow("nonobject") << QString() << QJsonValue(3);
    QTest::newRow("wrongPlacement") << QString("centralPlacement") << QJsonValue("middle");
    QTest::newRow("wrongPinnedPlacement") << QString("pinnedPlacement") << QJsonValue(false);
    QTest::newRow("wrongFlag") << QString("showIcons") << QJsonValue("false");
    QTest::newRow("wrongClippingFlag") << QString("clipTitles") << QJsonValue("true");
    QTest::newRow("titleWidthString") << QString("maximumTitleWidth") << QJsonValue("160");
    QTest::newRow("titleWidthBoolean") << QString("maximumTitleWidth") << QJsonValue(true);
    QTest::newRow("titleWidthNull") << QString("maximumTitleWidth") << QJsonValue(QJsonValue::Null);
    QTest::newRow("titleWidthFraction") << QString("maximumTitleWidth") << QJsonValue(160.5);
    QTest::newRow("titleWidthSmall") << QString("maximumTitleWidth") << QJsonValue(minimumTabTitleWidth - 1);
    QTest::newRow("titleWidthLarge") << QString("maximumTitleWidth") << QJsonValue(maximumTabTitleWidth + 1);
    QTest::newRow("titleWidthInfinity") << QString("maximumTitleWidth") << QJsonValue(std::numeric_limits<double>::infinity());
    QTest::newRow("titleWidthNaN") << QString("maximumTitleWidth") << QJsonValue(std::numeric_limits<double>::quiet_NaN());
    QTest::newRow("wrongSidebarClippingFlag") << QString("clipSidebarTitles") << QJsonValue("true");
    for (const auto& item : {std::pair{"String", QJsonValue("160")}, std::pair{"Boolean", QJsonValue(true)},
        std::pair{"Null", QJsonValue(QJsonValue::Null)}, std::pair{"Fraction", QJsonValue(160.5)},
        std::pair{"Small", QJsonValue(minimumTabTitleWidth - 1)}, std::pair{"Large", QJsonValue(maximumTabTitleWidth + 1)},
        std::pair{"Infinity", QJsonValue(std::numeric_limits<double>::infinity())},
        std::pair{"NaN", QJsonValue(std::numeric_limits<double>::quiet_NaN())}})
        QTest::newRow(qPrintable(QStringLiteral("sidebarTitleWidth") + QLatin1String(item.first)))
            << QString("maximumSidebarTitleWidth") << item.second;
    QTest::newRow("unknownStickySizing") << QString("stickySizing") << QJsonValue("tiny");
    QTest::newRow("stickySizingCase") << QString("stickySizing") << QJsonValue("Compact");
    QTest::newRow("stickySizingNumber") << QString("stickySizing") << QJsonValue(1);
    for (const auto& item : {std::pair{"String", QJsonValue("80")}, std::pair{"Null", QJsonValue(QJsonValue::Null)},
        std::pair{"Fraction", QJsonValue(80.5)}, std::pair{"Small", QJsonValue(minimumTabTitleWidth - 1)},
        std::pair{"Large", QJsonValue(maximumTabTitleWidth + 1)},
        std::pair{"Infinity", QJsonValue(std::numeric_limits<double>::infinity())}})
        QTest::newRow(qPrintable(QStringLiteral("shrinkWidth") + QLatin1String(item.first)))
            << QString("shrinkStickyTitleWidth") << item.second;
    QTest::newRow("stickyRowString") << QString("stickyTabsOnSeparateRow") << QJsonValue("true");
    QTest::newRow("unknownCloseGuard") << QString("preventStickyClose") << QJsonValue("always");
    QTest::newRow("closeGuardLuaName") << QString("preventStickyClose") << QJsonValue("keyboard_and_mouse");
    QTest::newRow("closeGuardBoolean") << QString("preventStickyClose") << QJsonValue(true);
    QTest::newRow("paletteObject") << QString("colors") << QJsonValue(QJsonObject{});
    QTest::newRow("incompletePreset") << QString("colors") << QJsonValue(QJsonArray{QJsonObject{{"id", "blue"}, {"name", "蓝色"}}});
    auto palette = tabAppearanceToJson(TabAppearance{}).value("colors").toArray();
    auto duplicate = palette; duplicate.append(palette.at(0));
    QTest::newRow("duplicatePaletteId") << QString("colors") << QJsonValue(duplicate);
    auto preset = palette.at(0).toObject(); auto active = preset.value("groupActive").toObject();
    active.insert("text", "not-a-color"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("invalidStateColor") << QString("colors") << QJsonValue(palette);
    palette = tabAppearanceToJson(TabAppearance{}).value("colors").toArray();
    preset = palette.at(0).toObject(); preset.insert("unexpected", "value"); palette[0] = preset;
    QTest::newRow("unexpectedPresetField") << QString("colors") << QJsonValue(palette);
    palette = tabAppearanceToJson(TabAppearance{}).value("colors").toArray();
    preset = palette.at(0).toObject(); active = preset.value("groupActive").toObject();
    active.insert("text", "#ffff"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("shortStateColor") << QString("colors") << QJsonValue(palette);
    palette = tabAppearanceToJson(TabAppearance{}).value("colors").toArray();
    preset = palette.at(0).toObject(); active = preset.value("groupActive").toObject();
    active.insert("extra", "#ffffff"); preset.insert("groupActive", active); palette[0] = preset;
    QTest::newRow("unexpectedStateChannel") << QString("colors") << QJsonValue(palette);
}

void TabAppearanceTest::invalidAppearanceIsAtomic()
{
    QFETCH(QString, field); QFETCH(QJsonValue, value);
    WindowManager manager(WindowManager::Presentation::External);
    const auto before = manager.saveLayout(); auto invalid = before;
    if (field.isEmpty()) invalid.insert("tabAppearance", value);
    else { auto appearance = invalid.value("tabAppearance").toObject(); appearance.insert(field, value); invalid.insert("tabAppearance", appearance); }
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.restoreLayout(invalid)); QCOMPARE(manager.saveLayout(), before); QCOMPARE(changes.size(), 0);
}

void TabAppearanceTest::flagCommandsUseSameAppearanceAndValidateArguments()
{
    WindowManager manager(WindowManager::Presentation::External);
    for (const auto& item : {std::pair{"presentation.toggleIcons", &TabAppearance::showIcons},
        std::pair{"presentation.toggleNewTabButton", &TabAppearance::showNewTabButton},
        std::pair{"presentation.toggleNumbers", &TabAppearance::showNumbers},
        std::pair{"presentation.toggleTitleClipping", &TabAppearance::clipTitles},
        std::pair{"presentation.toggleSidebarTitleClipping", &TabAppearance::clipSidebarTitles}}) {
        QVERIFY(manager.execute(item.first, {{"visible", false}})); QVERIFY(!(manager.tabAppearance().*item.second));
        QVERIFY(manager.execute(item.first, {{"visible", true}})); QVERIFY(manager.tabAppearance().*item.second);
        const auto before = manager.tabAppearance();
        QVERIFY(!manager.execute(item.first, {{"visible", "false"}})); QCOMPARE(manager.tabAppearance(), before);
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
    TabAppearance parsed; QVERIFY(parseTabAppearance(tabAppearanceToJson(manager.tabAppearance()), parsed));
    QVERIFY(!parsed.multiline); QVERIFY(parsed.wheelExpandRows);
    QVERIFY(manager.execute("presentation.setCentralPlacement", {{"position", "bottom"}}));
    QCOMPARE(manager.tabAppearance().centralPlacement, TabBarPlacement::Bottom);
    QCOMPARE(manager.tabAppearance().pinnedPlacement, TabBarPlacement::Top);
    QVERIFY(!manager.execute("presentation.setPinnedPlacement", {{"position", "middle"}}));
}

void TabAppearanceTest::sidebarFlagsHaveIndependentDefaultsPersistenceAndCommands()
{
    WindowManager manager(WindowManager::Presentation::External);
    QVERIFY(manager.tabAppearance().showIcons);
    QVERIFY(!manager.tabAppearance().showSidebarIcons);
    QVERIFY(!manager.tabAppearance().showSidebarNumbers);
    QVERIFY(manager.execute("presentation.toggleIcons", {{"visible", false}}));
    QVERIFY(manager.execute("presentation.toggleNumbers", {{"visible", true}}));
    QVERIFY(!manager.tabAppearance().showSidebarIcons); QVERIFY(!manager.tabAppearance().showSidebarNumbers);
    QVERIFY(manager.execute("presentation.toggleSidebarIcons", {{"visible", true}}));
    QVERIFY(manager.execute("presentation.toggleSidebarNumbers", {{"visible", true}}));
    QVERIFY(manager.tabAppearance().showSidebarIcons); QVERIFY(manager.tabAppearance().showSidebarNumbers);
    QVERIFY(!manager.tabAppearance().showIcons); QVERIFY(manager.tabAppearance().showNumbers);
    const auto snapshot = manager.saveLayout();
    const auto saved = snapshot.value("tabAppearance").toObject();
    QCOMPARE(saved.value("showSidebarIcons"), QJsonValue(true));
    QCOMPARE(saved.value("showSidebarNumbers"), QJsonValue(true));
    WindowManager restored(WindowManager::Presentation::External); QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.tabAppearance(), manager.tabAppearance());
    auto omittedSidebarFlags = snapshot; auto flags = saved; flags.remove("showSidebarIcons"); flags.remove("showSidebarNumbers");
    omittedSidebarFlags.insert("tabAppearance", flags); QVERIFY(restored.restoreLayout(omittedSidebarFlags));
    QVERIFY(!restored.tabAppearance().showSidebarIcons); QVERIFY(!restored.tabAppearance().showSidebarNumbers);
    QVERIFY(!restored.tabAppearance().showIcons); QVERIFY(restored.tabAppearance().showNumbers);
    for (const auto& item : {std::pair{"presentation.toggleSidebarIcons", &TabAppearance::showSidebarIcons},
        std::pair{"presentation.toggleSidebarNumbers", &TabAppearance::showSidebarNumbers}}) {
        const auto before = manager.tabAppearance();
        QVERIFY(!manager.execute(item.first, {{"visible", "false"}})); QCOMPARE(manager.tabAppearance(), before);
        QVERIFY(manager.execute(item.first, {{"visible", false}})); QVERIFY(!(manager.tabAppearance().*item.second));
        QVERIFY(manager.execute(item.first)); QVERIFY(manager.tabAppearance().*item.second);
    }
    for (const auto* field : {"showSidebarIcons", "showSidebarNumbers"}) {
        auto invalid = snapshot; auto flags = saved; flags.insert(field, "true"); invalid.insert("tabAppearance", flags);
        const auto before = restored.saveLayout(); QVERIFY(!restored.restoreLayout(invalid)); QCOMPARE(restored.saveLayout(), before);
    }
}

void TabAppearanceTest::titleClippingRetainsWidthAndDefaultsOmittedFields()
{
    WindowManager manager(WindowManager::Presentation::External);
    QVERIFY(!manager.tabAppearance().clipTitles); QCOMPARE(manager.tabAppearance().maximumTitleWidth, defaultTabTitleWidth);
    auto next = manager.tabAppearance(); next.clipTitles = true; next.maximumTitleWidth = 137;
    QVERIFY(manager.setTabAppearance(next));
    QVERIFY(manager.execute("presentation.toggleTitleClipping", {{"visible", false}}));
    QVERIFY(!manager.tabAppearance().clipTitles); QCOMPARE(manager.tabAppearance().maximumTitleWidth, 137);
    const auto saved = manager.saveLayout();
    WindowManager restored(WindowManager::Presentation::External); QVERIFY(restored.restoreLayout(saved));
    QVERIFY(!restored.tabAppearance().clipTitles); QCOMPARE(restored.tabAppearance().maximumTitleWidth, 137);
    QVERIFY(manager.execute("presentation.toggleTitleClipping"));
    QVERIFY(manager.tabAppearance().clipTitles); QCOMPARE(manager.tabAppearance().maximumTitleWidth, 137);
    auto omittedClippingSettings = saved; auto appearance = omittedClippingSettings.value("tabAppearance").toObject();
    appearance.remove("clipTitles"); appearance.remove("maximumTitleWidth"); omittedClippingSettings.insert("tabAppearance", appearance);
    QVERIFY(manager.restoreLayout(omittedClippingSettings));
    QVERIFY(!manager.tabAppearance().clipTitles); QCOMPARE(manager.tabAppearance().maximumTitleWidth, defaultTabTitleWidth);
}

void TabAppearanceTest::sidebarTitleClippingIsIndependentInLayoutSnapshots()
{
    WindowManager manager(WindowManager::Presentation::External);
    auto appearance = manager.tabAppearance();
    appearance.clipTitles = true; appearance.maximumTitleWidth = 91;
    appearance.clipSidebarTitles = false; appearance.maximumSidebarTitleWidth = 243;
    QVERIFY(manager.setTabAppearance(appearance));
    const auto snapshot = manager.saveLayout();
    WindowManager restored(WindowManager::Presentation::External); QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.tabAppearance(), appearance);
    const auto json = snapshot.value("tabAppearance").toObject();
    QCOMPARE(json.value("clipSidebarTitles"), QJsonValue(false));
    QCOMPARE(json.value("maximumSidebarTitleWidth"), QJsonValue(243));

    appearance.clipTitles = false; appearance.maximumTitleWidth = 111;
    QVERIFY(manager.setTabAppearance(appearance));
    QVERIFY(!manager.tabAppearance().clipSidebarTitles);
    QCOMPARE(manager.tabAppearance().maximumSidebarTitleWidth, 243);
    appearance.clipSidebarTitles = true; appearance.maximumSidebarTitleWidth = 345;
    QVERIFY(manager.setTabAppearance(appearance));
    QVERIFY(!manager.tabAppearance().clipTitles);
    QCOMPARE(manager.tabAppearance().maximumTitleWidth, 111);
    for (const int boundary : {minimumTabTitleWidth, maximumTabTitleWidth}) {
        appearance.maximumSidebarTitleWidth = boundary;
        QVERIFY(manager.setTabAppearance(appearance));
        QCOMPARE(manager.tabAppearance().maximumSidebarTitleWidth, boundary);
        QCOMPARE(manager.tabAppearance().maximumTitleWidth, 111);
    }

    // The sidebar command leaves the regular policy; an invalid argument changes nothing.
    appearance.clipTitles = true;
    QVERIFY(manager.setTabAppearance(appearance));
    QVERIFY(manager.execute("presentation.toggleSidebarTitleClipping", {{"visible", false}}));
    QVERIFY(!manager.tabAppearance().clipSidebarTitles); QVERIFY(manager.tabAppearance().clipTitles);
    QCOMPARE(manager.tabAppearance().maximumSidebarTitleWidth, maximumTabTitleWidth);
    QCOMPARE(manager.tabAppearance().maximumTitleWidth, 111);
    const auto unchanged = manager.saveLayout();
    QVERIFY(!manager.execute("presentation.toggleSidebarTitleClipping", {{"visible", "false"}}));
    QCOMPARE(manager.saveLayout(), unchanged);

    // Missing optional fields use their own defaults, never another policy.
    TabAppearance parsed;
    auto missingFlag = json; missingFlag.remove("clipSidebarTitles");
    QVERIFY(parseTabAppearance(missingFlag, parsed));
    QVERIFY(!parsed.clipSidebarTitles); QCOMPARE(parsed.maximumSidebarTitleWidth, 243);
    auto missingWidth = json; missingWidth.remove("maximumSidebarTitleWidth");
    QVERIFY(parseTabAppearance(missingWidth, parsed));
    QVERIFY(!parsed.clipSidebarTitles); QCOMPARE(parsed.maximumSidebarTitleWidth, defaultTabTitleWidth);
    QVERIFY(parseTabAppearance(QJsonObject{}, parsed));
    QCOMPARE(parsed, TabAppearance{});
}

QTEST_MAIN(TabAppearanceTest)
#include "tab_appearance_test.moc"
