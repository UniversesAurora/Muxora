// SPDX-License-Identifier: MIT
#include "user_preferences.hpp"
#include <window_system/window_manager.hpp>
#include <QJsonArray>

#include "common/user_directory.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace window_system;

namespace {
bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
void registerCommands(CommandRegistry& commands)
{
    commands.add({"test.first", "First", "Tests", QKeySequence("Ctrl+Alt+A"), {}, [](const CommandContext&) { return true; }});
    commands.add({"test.second", "Second", "Tests", QKeySequence("Ctrl+Alt+B"), {}, [](const CommandContext&) { return true; }});
}
}

class UserPreferencesTest final : public QObject {
    Q_OBJECT
private slots:
    void windowSettings_data();
    void windowSettings();
    void invalidWindowSettingsUseDefaults();
    void languageIsIndependentAndPreservesOtherSettings();
    void interfaceChoicesPersistIndependentlyOfLayouts();
    void malformedSettingsAreNotOverwritten();
    void declaredSettingsFollowTheFileAndGoBackToIt();
    void aBrokenFileLeavesSettingsAsTheyWere();
    void portableAndExplicitStateKeepUserFilesIsolated();
    void bindingsAndCompositeArgumentsSurviveRestart();
    void invalidRulesKeepAllBindings_data();
    void invalidRulesKeepAllBindings();
    void unknownCommandsSurviveEditingKnownBindings();
    void aCommandThatComesBackHasItsNewDefaults();
    void externalChangesAreNotOverwritten();
    void commentsSurviveSaving();
    void newFileExplainsItself();
    void errorsTellWhere();
    void writeFailureIsReported();
    void everyOneOfManyChangesIsSaved();
    void portableAndVsCodeChordSpellingsAreAccepted();
    void removalRulesMatchExplicitArguments_data();
    void removalRulesMatchExplicitArguments();
};

void UserPreferencesTest::windowSettings_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QJsonValue>("stored");
    using Check = std::function<bool(const WindowManager&)>;
    QTest::addColumn<Check>("matches");
    const auto row = [](const char* id, QJsonValue stored, auto field, auto expected) {
        QTest::newRow(id) << QString::fromLatin1(id) << stored << Check([=](const WindowManager& manager) {
            if constexpr (std::is_invocable_v<decltype(field), WindowBehavior>) return manager.behavior().*field == expected;
            else return manager.tabAppearance().*field == expected;
        });
    };
    row("window.inputMethodScope", "pane", &WindowBehavior::inputMethodScope, InputMethodScope::Pane);
    row("window.newTabPosition", "beginning", &WindowBehavior::newTabPosition, NewTabPosition::Beginning);
    row("window.dragOutsideKind", "workbench", &WindowBehavior::dragOutsideKind, WindowKind::Workbench);
    row("window.closeEmptyWorkbench", true, &WindowBehavior::closeEmptyWorkbench, true);
    row("window.revealDuringDrag", false, &WindowBehavior::revealDuringDrag, false);
    row("window.revealDelayMs", 900, &WindowBehavior::revealDelayMs, 900);
    row("window.hideSingleTabWorkbench", true, &WindowBehavior::hideSingleTabWorkbench, true);
    row("window.hideSingleTabFloating", false, &WindowBehavior::hideSingleTabFloating, false);
    row("window.hideToolbarOptionsWhenLocked", true, &WindowBehavior::hideToolbarOptionsWhenLocked, true);
    row("window.captionButtonOrder", "macos", &WindowBehavior::captionButtonOrder, CaptionButtonOrder::MacOS);
    row("window.zenFullscreenMode", "group", &WindowBehavior::zenFullscreenMode, ViewMode::GroupFullscreen);
    row("tabs.centralPlacement", "left", &TabAppearance::centralPlacement, TabBarPlacement::Left);
    row("tabs.pinnedPlacement", "right", &TabAppearance::pinnedPlacement, TabBarPlacement::Right);
    row("tabs.verticalTabWidth", 201, &TabAppearance::verticalTabWidth, 201);
    row("tabs.multiline", true, &TabAppearance::multiline, true);
    row("tabs.showAllRows", false, &TabAppearance::showAllRows, false);
    row("tabs.stickyMultiline", true, &TabAppearance::stickyMultiline, true);
    row("tabs.stickyShowAllRows", false, &TabAppearance::stickyShowAllRows, false);
    row("tabs.rowExpansion", "push", &TabAppearance::rowExpansion, TabRowExpansion::Push);
    row("tabs.wheelExpandRows", true, &TabAppearance::wheelExpandRows, true);
    row("tabs.showIcons", false, &TabAppearance::showIcons, false);
    row("tabs.showNewTabButton", false, &TabAppearance::showNewTabButton, false);
    row("tabs.showNumbers", true, &TabAppearance::showNumbers, true);
    row("tabs.showGroupNames", false, &TabAppearance::showGroupNames, false);
    row("tabs.showSidebarIcons", true, &TabAppearance::showSidebarIcons, true);
    row("tabs.showSidebarNumbers", true, &TabAppearance::showSidebarNumbers, true);
    row("tabs.clipTitles", true, &TabAppearance::clipTitles, true);
    row("tabs.maximumTitleWidth", 137, &TabAppearance::maximumTitleWidth, 137);
    row("tabs.clipSidebarTitles", true, &TabAppearance::clipSidebarTitles, true);
    row("tabs.maximumSidebarTitleWidth", 243, &TabAppearance::maximumSidebarTitleWidth, 243);
    row("tabs.stickySizing", "shrink", &TabAppearance::stickySizing, StickyTabSizing::Shrink);
    row("tabs.shrinkStickyTitleWidth", 91, &TabAppearance::shrinkStickyTitleWidth, 91);
    row("tabs.stickyTabsOnSeparateRow", true, &TabAppearance::stickyTabsOnSeparateRow, true);
    row("tabs.preventStickyClose", "mouse", &TabAppearance::preventStickyClose, StickyTabCloseGuard::Mouse);
    row("tabs.colors", QJsonArray{}, &TabAppearance::colors, QVector<TabColorPreset>{});
}

void UserPreferencesTest::windowSettings()
{
    QFETCH(QString, id);
    QFETCH(QJsonValue, stored);
    using Check = std::function<bool(const WindowManager&)>;
    QFETCH(Check, matches);
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("settings.json");
    QVERIFY(write(path, QJsonDocument(QJsonObject{{id, stored}}).toJson()));
    {
        WindowManager manager;
        QVERIFY(!matches(manager));
        muxora::UserPreferences preferences(root.path());
        preferences.keep(manager.settings());
        QVERIFY2(matches(manager), qPrintable(preferences.diagnostic()));
        manager.setBehavior({});
        QVERIFY(manager.setTabAppearance({}));
        QVERIFY(!matches(manager));
        QVERIFY(!read(path).contains(id.toUtf8()));
        QVERIFY(manager.settings().setValue(id, stored));
    }
    WindowManager restarted;
    muxora::UserPreferences preferences(root.path());
    preferences.keep(restarted.settings());
    QVERIFY2(matches(restarted), qPrintable(preferences.diagnostic()));
}

void UserPreferencesTest::invalidWindowSettingsUseDefaults()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    QVERIFY(write(root.filePath("settings.json"), R"({"window.revealDelayMs":199,"tabs.showIcons":0,"tabs.colors":[{}],"tabs.stickySizing":"small"})"));
    WindowManager manager;
    muxora::UserPreferences preferences(root.path());
    preferences.keep(manager.settings());
    QCOMPARE(manager.behavior().revealDelayMs, WindowBehavior{}.revealDelayMs);
    QCOMPARE(manager.tabAppearance(), TabAppearance{});
    for (const auto* id : {"window.revealDelayMs", "tabs.showIcons", "tabs.colors", "tabs.stickySizing"})
        QVERIFY2(preferences.diagnostic().contains(id), id);
}

void UserPreferencesTest::languageIsIndependentAndPreservesOtherSettings()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("settings.json");
    QVERIFY(write(path, R"({"unrelated":{"fontSize":14},"workbench.language":"zh_CN"})"));
    muxora::UserPreferences preferences(root.path());
    QCOMPARE(preferences.language(), "zh_CN");
    QVERIFY2(preferences.saveLanguage("en"), qPrintable(preferences.diagnostic()));
    const auto object = QJsonDocument::fromJson(read(path)).object();
    QCOMPARE(object.value("unrelated").toObject().value("fontSize").toInt(), 14);
    muxora::UserPreferences restarted(root.path());
    QCOMPARE(restarted.language(), "en");
    const auto previous = read(path);
    QVERIFY(!preferences.saveLanguage("unknown"));
    QCOMPARE(read(path), previous);
    QVERIFY(!QFileInfo::exists(root.filePath("window-layout.json")));
}

// Watching the file for changes by others must not get in the way of saving it.
void UserPreferencesTest::everyOneOfManyChangesIsSaved()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    muxora::UserPreferences preferences(root.path());
    for (int i = 0; i < 100; ++i) {
        for (const auto& language : {QStringLiteral("en"), QStringLiteral("zh_CN")})
            QVERIFY2(preferences.saveLanguage(language), qPrintable(preferences.diagnostic()));
    }
}

void UserPreferencesTest::interfaceChoicesPersistIndependentlyOfLayouts()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("settings.json");
    QVERIFY(write(path, R"({"unrelated":true,"workbench.language":"zh_CN"})"));
    muxora::UserPreferences preferences(root.path());
    InterfaceAppearance value{"'First Font', Second Font, sans-serif", 17, 0.75};
    QVERIFY2(preferences.saveInterfaceAppearance(value), qPrintable(preferences.diagnostic()));
    muxora::UserPreferences restarted(root.path());
    QVERIFY(restarted.interfaceAppearance() == value); QCOMPARE(restarted.language(), "zh_CN");
    QVERIFY(QJsonDocument::fromJson(read(path)).object().value("unrelated").toBool());
    const auto original = read(path); value.zoomLevel = 9;
    QVERIFY(!preferences.saveInterfaceAppearance(value)); QCOMPARE(read(path), original);
    QVERIFY(!QFileInfo::exists(root.filePath("window-layout.json")));
}

void UserPreferencesTest::malformedSettingsAreNotOverwritten()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("settings.json");
    const QByteArray malformed = "{ incomplete user input";
    QVERIFY(write(path, malformed));
    muxora::UserPreferences preferences(root.path());
    QCOMPARE(preferences.language(), "system");
    QVERIFY(!preferences.diagnostic().isEmpty());
    QVERIFY(!preferences.saveLanguage("en"));
    QCOMPARE(read(path), malformed);
}

namespace {
void declareSize(window_system::SettingsRegistry& settings)
{
    settings.add({.id = QStringLiteral("test.size"), .kind = window_system::SettingDefinition::Kind::Integer,
                  .defaultValue = 5, .minimum = 1, .maximum = 10});
}
}

void UserPreferencesTest::declaredSettingsFollowTheFileAndGoBackToIt()
{
    QTemporaryDir root;
    const auto path = root.filePath(QStringLiteral("settings.json"));
    QVERIFY(write(path, "{\n  // Mine.\n  \"test.size\": 7,\n  \"other\": 1\n}\n"));
    window_system::SettingsRegistry settings;
    declareSize(settings);
    muxora::UserPreferences preferences(root.path());
    preferences.keep(settings);
    QCOMPARE(settings.value(QStringLiteral("test.size")).toInt(), 7);

    QVERIFY(settings.setValue(QStringLiteral("test.size"), 8));
    QVERIFY(read(path).contains("// Mine.\n  \"test.size\": 8"));
    QVERIFY(settings.setValue(QStringLiteral("test.size"), 5)); // The default need not be written.
    QVERIFY(!read(path).contains("test.size"));
    QVERIFY(read(path).contains("\"other\": 1"));

    // An editor saves it while the program runs.
    QVERIFY(write(path, "{\"test.size\": 9, \"workbench.fontSize\": 20}"));
    QTRY_COMPARE(settings.value(QStringLiteral("test.size")).toInt(), 9);
    QCOMPARE(preferences.interfaceAppearance().fontSize, 20);
}

void UserPreferencesTest::aBrokenFileLeavesSettingsAsTheyWere()
{
    QTemporaryDir root;
    const auto path = root.filePath(QStringLiteral("settings.json"));
    QVERIFY(write(path, "{\"test.size\": 7}"));
    window_system::SettingsRegistry settings;
    declareSize(settings);
    muxora::UserPreferences preferences(root.path());
    preferences.keep(settings);
    for (const QByteArray& broken : {QByteArray("{\"test.size\": "), QByteArray("{\"test.size\": 99}")}) {
        QVERIFY(write(path, broken));
        QTRY_VERIFY(!preferences.diagnostic().isEmpty());
        QCOMPARE(settings.value(QStringLiteral("test.size")).toInt(), 7);
        QCOMPARE(read(path), broken);
        QVERIFY(write(path, "{\"test.size\": 7}"));
        QTRY_VERIFY(preferences.diagnostic().isEmpty());
    }
}

void UserPreferencesTest::portableAndExplicitStateKeepUserFilesIsolated()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.filePath("data")));
    QCOMPARE(muxora::resolveUserDirectory({}, root.path()), root.filePath("data/User"));
    QCOMPARE(muxora::resolveUserDirectory(root.filePath("isolated"), root.path()), root.filePath("isolated/User"));
}

void UserPreferencesTest::bindingsAndCompositeArgumentsSurviveRestart()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    muxora::UserPreferences preferences(root.path());
    CommandRegistry commands; registerCommands(commands);
    QVERIFY(preferences.loadKeybindings(commands));
    const auto user = window_system::BindingSource::User; // What the shortcut page writes.
    const QVector<CommandBinding> first{{QKeySequence("Ctrl+K, 1"), {{"value", 7}}, {}, user}, {QKeySequence("Ctrl+Alt+F9"), {}, "a && b == 'c'", user}};
    QVERIFY(commands.setBindings("test.first", first));
    QVERIFY(commands.setBindings("test.second", {}));
    const QVariantMap composite{{"commands", QVariantList{QString("test.first"), QVariantMap{{"command", "test.second"}, {"args", QVariantMap{{"enabled", true}}}}}}};
    QVERIFY(commands.addBinding("runCommands", {QKeySequence("Ctrl+K, R"), composite, {}, user}));
    const QVariantMap secondComposite{{"commands", QVariantList{QVariantMap{{"command", "test.first"}, {"args", QVariantMap{{"value", 42}}}}, QString("test.second")}}};
    QVERIFY(commands.addBinding("runCommands", {QKeySequence("Ctrl+K, S"), secondComposite, {}, user}));
    const auto compositeBindings = commands.bindings("runCommands");
    QVERIFY(preferences.saveKeybindings(commands));
    QVERIFY(!read(root.filePath("keybindings.json")).contains("window-layout"));
    muxora::UserPreferences restarted(root.path());
    CommandRegistry restored; registerCommands(restored);
    QVERIFY(restarted.loadKeybindings(restored));
    QCOMPARE(restored.bindings("test.first"), first);
    QVERIFY(restored.bindings("test.second").isEmpty());
    QCOMPARE(restored.bindings("runCommands"), compositeBindings);
    QCOMPARE(restored.bindings("runCommands").first().args, composite);
    QCOMPARE(restored.bindings("runCommands").last().args, secondComposite);
}

void UserPreferencesTest::invalidRulesKeepAllBindings_data()
{
    QTest::addColumn<QByteArray>("input");
    QTest::newRow("syntax") << QByteArray("[{invalid]");
    QTest::newRow("root") << QByteArray("{}");
    QTest::newRow("item") << QByteArray("[1]");
    QTest::newRow("unknown-key") << QByteArray(R"([{"command":"test.first","key":"ctrl+k z","where":"editor"}])");
    QTest::newRow("bad-key") << QByteArray(R"([{"command":"test.first","key":"NoSuchKey"}])");
    QTest::newRow("too-many-strokes") << QByteArray(R"([{"command":"test.first","key":"Ctrl+K, A, B, C, D"}])");
    QTest::newRow("bad-when") << QByteArray(R"([{"command":"test.first","key":"ctrl+k z","when":"a &&"}])");
    QTest::newRow("bad-args") << QByteArray(R"([{"command":"test.first","key":"ctrl+k z","args":false}])");
    QTest::newRow("partly-valid") << QByteArray(R"([{"command":"-test.first","key":"ctrl+alt+a"},{"command":"test.second","key":"NoSuchKey"}])");
    QTest::newRow("oversized") << QByteArray(1024 * 1024 + 1, ' ');
}

void UserPreferencesTest::invalidRulesKeepAllBindings()
{
    QFETCH(QByteArray, input);
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("keybindings.json");
    QVERIFY(write(path, input));
    CommandRegistry commands; registerCommands(commands);
    const auto first = commands.bindings("test.first");
    const auto second = commands.bindings("test.second");
    muxora::UserPreferences preferences(root.path());
    QVERIFY(!preferences.loadKeybindings(commands));
    QCOMPARE(commands.bindings("test.first"), first);
    QCOMPARE(commands.bindings("test.second"), second);
    QVERIFY(!preferences.saveKeybindings(commands));
    QCOMPARE(read(path), input);
}

void UserPreferencesTest::unknownCommandsSurviveEditingKnownBindings()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("keybindings.json");
    const QJsonObject unknown{{"key", "ctrl+k x"}, {"command", "extension.future"}, {"args", QJsonObject{{"value", 3}}}};
    QVERIFY(write(path, QJsonDocument(QJsonArray{unknown}).toJson()));
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.loadKeybindings(commands));
    QVERIFY(commands.addBinding("test.second", {QKeySequence("Ctrl+K, Y"), {}}));
    QVERIFY(preferences.saveKeybindings(commands));
    const auto rules = QJsonDocument::fromJson(read(path)).array();
    QVERIFY(rules.contains(unknown));
}

// Scripts take their commands away and add them again. What they had before
// is no choice of the user's.
void UserPreferencesTest::aCommandThatComesBackHasItsNewDefaults()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.loadKeybindings(commands));
    for (const auto* shortcut : {"Ctrl+Alt+F1", "Ctrl+Alt+F2"}) {
        commands.remove("user.script");
        QVERIFY(preferences.stageKeybindings(commands));
        QVERIFY(commands.add({"user.script", "Script", "Tests", QKeySequence(shortcut), {}, [](const CommandContext&) { return true; }}));
        QVERIFY(preferences.stageKeybindings(commands));
        QVERIFY(!preferences.hasPendingKeybindingChanges());
    }
    QVERIFY(commands.setBindings("user.script", {{QKeySequence("Ctrl+Alt+F7"), {}}}));
    QVERIFY(preferences.stageKeybindings(commands));
    QVERIFY(preferences.hasPendingKeybindingChanges());
    // The user's own rules stay without the command.
    QVERIFY(commands.remove("user.script"));
    QVERIFY(preferences.saveKeybindings(commands));
    const auto saved = read(root.filePath("keybindings.json")).toLower();
    QVERIFY2(saved.contains("ctrl+alt+f7") && saved.contains("ctrl+alt+f2") && !saved.contains("ctrl+alt+f1"), saved.constData());
}

void UserPreferencesTest::externalChangesAreNotOverwritten()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("keybindings.json");
    muxora::UserPreferences preferences(root.path());
    CommandRegistry commands; registerCommands(commands);
    QVERIFY(preferences.loadKeybindings(commands));
    QVERIFY(commands.addBinding("test.first", {QKeySequence("Ctrl+K, A"), {}}));
    QVERIFY(preferences.saveKeybindings(commands));
    const QByteArray external = R"([{"key":"ctrl+k b","command":"test.second"}])";
    QVERIFY(write(path, external));
    QVERIFY(commands.setBindings("test.second", {}));
    QVERIFY(!preferences.saveKeybindings(commands));
    QCOMPARE(read(path), external);
}

void UserPreferencesTest::commentsSurviveSaving()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto settings = root.filePath("settings.json");
    QVERIFY(write(settings, "{\n  // Mine.\n  \"workbench.language\": \"en\", // for now\n  \"other\": [1, 2,],\n}\n"));
    const auto path = root.filePath("keybindings.json");
    QVERIFY(write(path, R"([
    // The first one.
    { "key": "ctrl+k a", "command": "test.first" }, // here
    /* Not there yet. */
    { "key": "ctrl+k x", "command": "extension.future", "args": {"value": 3} },
    { "key": "ctrl+k b", "command": "test.second" }, // and there
    // The end.
]
)"));
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.saveLanguage("zh_CN"));
    QCOMPARE(read(settings), QByteArray("{\n  // Mine.\n  \"workbench.language\": \"zh_CN\", // for now\n  \"other\": [1, 2,],\n}\n"));

    QVERIFY(preferences.loadKeybindings(commands));
    const auto original = read(path);
    QVERIFY(preferences.saveKeybindings(commands));
    QCOMPARE(read(path), original);
    auto bindings = commands.bindings("test.second");
    bindings.last().sequence = QKeySequence("Ctrl+K, C");
    QVERIFY(commands.setBindings("test.second", bindings));
    QVERIFY(preferences.saveKeybindings(commands));
    const auto saved = read(path);
    // Everything up to the rule that changed.
    const auto kept = original.indexOf("    { \"key\": \"ctrl+k b\"");
    QCOMPARE(saved.first(kept), original.first(kept));
    QVERIFY(saved.contains("// and there"));
    QVERIFY(saved.contains("// The end."));
    QVERIFY(!saved.contains("ctrl+k b"));
    CommandRegistry restored; registerCommands(restored);
    muxora::UserPreferences restarted(root.path());
    QVERIFY2(restarted.loadKeybindings(restored), qPrintable(restarted.diagnostic()));
    QCOMPARE(restored.bindings("test.second").last().sequence, QKeySequence("Ctrl+K, C"));
    QCOMPARE(restored.bindings("test.first"), commands.bindings("test.first"));
}

void UserPreferencesTest::newFileExplainsItself()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.loadKeybindings(commands));
    QVERIFY(commands.addBinding("test.first", {QKeySequence("Ctrl+K, A"), {}}));
    QVERIFY(preferences.saveKeybindings(commands));
    QVERIFY(read(root.filePath("keybindings.json")).startsWith("// "));
    CommandRegistry restored; registerCommands(restored);
    muxora::UserPreferences restarted(root.path());
    QVERIFY(restarted.loadKeybindings(restored));
    QCOMPARE(restored.bindings("test.first").last().sequence, QKeySequence("Ctrl+K, A"));
}

void UserPreferencesTest::errorsTellWhere()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("keybindings.json");
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(write(path, "[\n  // A comment.\n  {\"key\" \"ctrl+a\"}\n]"));
    QVERIFY(!preferences.loadKeybindings(commands));
    QCOMPARE(preferences.diagnostic(), QString("Invalid JSON at line 3, column 10."));
    QVERIFY(write(path, "[ /* \xff */ ]"));
    QVERIFY(!preferences.loadKeybindings(commands));
    QVERIFY(preferences.diagnostic().contains("UTF-8"));
}

void UserPreferencesTest::writeFailureIsReported()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto blockedDirectory = root.filePath("file-not-directory");
    QVERIFY(write(blockedDirectory, "user file"));
    muxora::UserPreferences preferences(blockedDirectory);
    CommandRegistry commands; registerCommands(commands);
    QVERIFY(preferences.loadKeybindings(commands));
    QVERIFY(commands.setBindings("test.first", {}));
    QVERIFY(!preferences.saveKeybindings(commands));
    QVERIFY(!preferences.diagnostic().isEmpty());
    QCOMPARE(read(blockedDirectory), QByteArray("user file"));
}

void UserPreferencesTest::portableAndVsCodeChordSpellingsAreAccepted()
{
    QTemporaryDir root; QVERIFY(root.isValid());
    QVERIFY(write(root.filePath("keybindings.json"), R"([
      {"key":"ctrl+k z","command":"test.first"},
      {"key":"Ctrl+K, 1","command":"test.first"},
      {"key":"ctrl+,","command":"test.second"}
    ])"));
    CommandRegistry commands; registerCommands(commands);
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.loadKeybindings(commands));
    const auto bindings = commands.bindings("test.first");
    QCOMPARE(bindings.size(), 3);
    QCOMPARE(bindings[1].sequence, QKeySequence("Ctrl+K, Z"));
    QCOMPARE(bindings[2].sequence, QKeySequence("Ctrl+K, 1"));
    QCOMPARE(commands.bindings("test.second").last().sequence, QKeySequence("Ctrl+,"));
}

void UserPreferencesTest::removalRulesMatchExplicitArguments_data()
{
    QTest::addColumn<QByteArray>("rule");
    QTest::addColumn<bool>("removed");
    QTest::newRow("without-args-removes-by-key")
        << QByteArray(R"({"key":"ctrl+alt+a","command":"-test.first"})") << true;
    QTest::newRow("matching-args-remove")
        << QByteArray(R"({"key":"ctrl+alt+a","command":"-test.first","args":{"mode":"left","options":{"count":2}}})") << true;
    QTest::newRow("different-args-preserve")
        << QByteArray(R"({"key":"ctrl+alt+a","command":"-test.first","args":{"mode":"right","options":{"count":2}}})") << false;
    QTest::newRow("explicit-empty-args-do-not-match-nonempty")
        << QByteArray(R"({"key":"ctrl+alt+a","command":"-test.first","args":{}})") << false;
    QTest::newRow("nested-difference-preserves")
        << QByteArray(R"({"key":"ctrl+alt+a","command":"-test.first","args":{"mode":"left","options":{"count":3}}})") << false;
}

void UserPreferencesTest::removalRulesMatchExplicitArguments()
{
    QFETCH(QByteArray, rule);
    QFETCH(bool, removed);
    QTemporaryDir root; QVERIFY(root.isValid());
    const auto path = root.filePath("keybindings.json");
    QVERIFY(write(path, QByteArray("[") + rule + QByteArray("]")));
    CommandRegistry commands; registerCommands(commands);
    const QVector<CommandBinding> original{
        {QKeySequence("Ctrl+Alt+A"), {{"mode", "left"}, {"options", QVariantMap{{"count", 2}}}}},
        {QKeySequence("Ctrl+Alt+F9"), {{"mode", "other"}}}
    };
    QVERIFY(commands.setBindings("test.first", original));
    commands.captureDefaultBindings();
    muxora::UserPreferences preferences(root.path());
    QVERIFY(preferences.loadKeybindings(commands));
    const auto expected = removed ? QVector<CommandBinding>{original.last()} : original;
    QCOMPARE(commands.bindings("test.first"), expected);
    // Applying/removing one key must preserve the command's second key. A UI
    // save canonicalizes the rules; the effective result must survive reload.
    QVERIFY(preferences.saveKeybindings(commands));
    CommandRegistry restored; registerCommands(restored);
    QVERIFY(restored.setBindings("test.first", original));
    restored.captureDefaultBindings();
    muxora::UserPreferences restarted(root.path());
    QVERIFY(restarted.loadKeybindings(restored));
    QCOMPARE(restored.bindings("test.first"), expected);
}

QTEST_MAIN(UserPreferencesTest)
#include "user_preferences_test.moc"
