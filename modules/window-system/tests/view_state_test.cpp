// SPDX-License-Identifier: MIT
// Full screen scopes, zen, the four bars, status entries, toolbar widths, the
// caption button order, pane bar sharing and the sizes of sidebar panels as
// the manager keeps them, without windows.
// Dimensions: scope, bar, two windows, targets that move or close, saved
// layouts, invalid requests and handlers that destroy the manager. What windows
// show is in focus-mode, and where they return to in window-placement.
#include "commands/menu_description.hpp"
#include "fake_window_presenter.hpp"

#include <QGuiApplication>
#include <QJsonArray>
#include <QMap>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

using namespace window_system;

namespace {

struct Fixture {
    WindowId window;
    TabId tab;
    PaneId pane;
    PaneId otherPane;
    TabId otherTab;
};

Fixture createModelFixture(WindowManager& manager, const WindowOptions& options = {})
{
    Fixture result;
    result.window = manager.createWindow(WindowKind::Workbench, options);
    result.tab = manager.addTab(result.window, {"First", "test.edit", {}});
    result.pane = manager.model().tab(result.tab)->activePane;
    result.otherPane = manager.splitPane(result.tab, result.pane, Placement::Right);
    result.otherTab = manager.addTab(result.window, {"Other", "test.edit", {}});
    manager.moveTab(result.otherTab, manager.model().groupForTab(result.tab), Placement::Right);
    manager.focusPane(result.tab, result.pane);
    return result;
}

// One past the largest size a window may take.
constexpr int tooLarge = 1 << 24;

TabId addSideTab(WindowManager& manager, WindowId window, Edge edge)
{
    const auto tab = manager.addTab(window, {"Side", "label", {}});
    return manager.moveTabToEdge(tab, edge) ? tab : TabId{};
}

void modeRows()
{
    QTest::addColumn<ViewMode>("mode");
    QTest::newRow("window") << ViewMode::WindowFullscreen;
    QTest::newRow("group") << ViewMode::GroupFullscreen;
    QTest::newRow("pane") << ViewMode::PaneFullscreen;
}

void modeAndBarRows()
{
    QTest::addColumn<ViewMode>("mode"); QTest::addColumn<WindowBar>("bar");
    QTest::newRow("window-toolbars") << ViewMode::WindowFullscreen << WindowBar::Toolbars;
    QTest::newRow("group-status") << ViewMode::GroupFullscreen << WindowBar::StatusBar;
    QTest::newRow("pane-tabs") << ViewMode::PaneFullscreen << WindowBar::TabBars;
    QTest::newRow("window-sidebars") << ViewMode::WindowFullscreen << WindowBar::SideBars;
}

bool setBar(WindowManager& manager, WindowId window, WindowBar bar, bool visible)
{
    switch (bar) {
    case WindowBar::Toolbars: return manager.setToolbarsVisible(window, visible);
    case WindowBar::StatusBar: return manager.setStatusBarVisible(window, visible);
    case WindowBar::TabBars: return manager.setTabBarsVisible(window, visible);
    case WindowBar::SideBars: return manager.setSideBarsVisible(window, visible);
    }
    return false;
}

bool visible(const BarVisibility& bars, WindowBar bar)
{
    switch (bar) {
    case WindowBar::Toolbars: return bars.toolbars;
    case WindowBar::StatusBar: return bars.statusBar;
    case WindowBar::TabBars: return bars.tabBars;
    case WindowBar::SideBars: return bars.sideBars;
    }
    return false;
}

QJsonObject windowRecord(const QJsonObject& snapshot, WindowId id)
{
    for (const auto& value : snapshot.value("windows").toArray())
        if (value.toObject().value("id").toString() == id.toString(QUuid::WithoutBraces)) return value.toObject();
    return {};
}

void changeWindowRecord(QJsonObject& snapshot, WindowId id, const std::function<void(QJsonObject&)>& change)
{
    auto windows = snapshot.value("windows").toArray();
    for (qsizetype index = 0; index < windows.size(); ++index) {
        auto record = windows[index].toObject();
        if (WindowId(record.value("id").toString()) != id) continue;
        change(record); windows[index] = record;
    }
    snapshot.insert("windows", windows);
}

// A complete toolbar layout of a workbench.
QJsonObject workbenchStrips()
{
    return {{"locked", true}, {"rows", QJsonArray{QJsonArray{"menu", "title", "caption-controls"}, QJsonArray{"workspace"}}},
        {"strips", QJsonObject{{"menu", QJsonObject{}}, {"workspace", QJsonObject{}}, {"title", QJsonObject{}}, {"caption-controls", QJsonObject{}}}}};
}

} // namespace

class ViewStateTest final : public QObject {
    Q_OBJECT
private slots:
    void fullscreenScopesPreserveWindowVisibility_data() { modeRows(); }
    void fullscreenScopesPreserveWindowVisibility();
    void explicitBarChangesApplyAcrossScopesOnlyInThisWindow_data() { modeAndBarRows(); }
    void explicitBarChangesApplyAcrossScopesOnlyInThisWindow();
    void zenPreservesPreferencesAndShowRestoresThem_data() { modeAndBarRows(); }
    void zenPreservesPreferencesAndShowRestoresThem();
    void changingScopeKeepsTheLayoutAndExitingRestoresNormalBars();
    void focusedTargetNavigationLeavesOnlyTheFocusedScope();
    void groupScopeFollowsItsSelectedTab();
    void paneScopeFollowsItsStablePaneWithinTheWindow();
    void removingFocusedTargetsRestoresNormalView_data();
    void removingFocusedTargetsRestoresNormalView();
    void invalidOperationsLeaveStateUnchanged();
    void omittedOptionalDisplayFlagsUseDefaults();
    void malformedDisplaySnapshotsFailBeforeMakingContent_data();
    void malformedDisplaySnapshotsFailBeforeMakingContent();
    void unknownPaneBarSharingIsRefused();
    void unknownToolbarRowsSurviveARestore();
    void statusItemPreferencesRestorePerWindow();
    void invalidStatusItemRequestsLeaveTheLayoutUnchanged();
    void invalidToolbarResetsLeaveTheLayoutUnchanged();
    void captionButtonOrderIsSavedWithTheBehavior();
    void viewCommandsShowTheirState();
    void invalidPaneBarSharingCallsChangeNothing();
    void invalidPanelSizesChangeNothing();
    void invalidPanelSizeArgumentsAreAtomic_data();
    void invalidPanelSizeArgumentsAreAtomic();
    void panelSizeCommandsUseTheirTabOnly();
    void aPanelSizeNotificationCanSaveAndDeleteTheManager();
    void viewNotificationsAllowManagerDestruction_data();
    void viewNotificationsAllowManagerDestruction();
    void zenFromNormalEntersTheConfiguredScopeAtomically_data() { modeRows(); }
    void zenFromNormalEntersTheConfiguredScopeAtomically();
    void zenKeepsAnExistingScopeAndRequiresValidContent();
    void zenDefaultScopePersistsAndRejectsInvalidValues();
};

void ViewStateTest::fullscreenScopesPreserveWindowVisibility()
{
    QFETCH(ViewMode, mode);
    WindowManager manager;
    WindowOptions options; options.toolbarsVisible = options.statusBarVisible = options.tabBarsVisible = options.sideBarsVisible = false;
    const auto fixture = createModelFixture(manager, options);
    const BarVisibility hidden{false, false, false, false};
    QCOMPARE(manager.barVisibility(fixture.window), hidden);
    const auto model = manager.model().toJson();
    QVERIFY(manager.setViewMode(fixture.window, mode));
    const auto state = manager.windowViewState(fixture.window);
    QCOMPARE(state.effective, hidden);
    QCOMPARE(manager.preferredBarVisibility(fixture.window), hidden);
    QCOMPARE(manager.model().toJson(), model);
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::Normal));
    QCOMPARE(manager.barVisibility(fixture.window), hidden);
    QVERIFY(!manager.zenMode(fixture.window));
}

void ViewStateTest::explicitBarChangesApplyAcrossScopesOnlyInThisWindow()
{
    QFETCH(ViewMode, mode); QFETCH(WindowBar, bar);
    WindowManager manager;
    const auto first = createModelFixture(manager);
    const auto second = createModelFixture(manager);
    const auto preferences = manager.preferredBarVisibility(first.window);
    const auto otherBefore = manager.barVisibility(second.window);
    QVERIFY(manager.setViewMode(first.window, mode));
    QVERIFY(manager.setViewMode(second.window, mode));
    QVERIFY(setBar(manager, first.window, bar, false));
    QVERIFY(!visible(manager.barVisibility(first.window), bar));
    QCOMPARE(manager.barVisibility(second.window), otherBefore);
    QVERIFY(!visible(manager.preferredBarVisibility(first.window), bar));
    QVERIFY(setBar(manager, first.window, bar, true));
    QVERIFY(visible(manager.barVisibility(first.window), bar));
    QCOMPARE(manager.barVisibility(second.window), otherBefore);
    QCOMPARE(manager.preferredBarVisibility(first.window), preferences);
    QVERIFY(manager.setViewMode(first.window, ViewMode::Normal));
    QCOMPARE(manager.barVisibility(first.window), preferences);
    QVERIFY(setBar(manager, first.window, bar, false));
    QVERIFY(manager.setViewMode(first.window, mode));
    QVERIFY(!visible(manager.barVisibility(first.window), bar));
    QVERIFY(manager.setViewMode(first.window, ViewMode::Normal));
    QVERIFY(!visible(manager.barVisibility(first.window), bar));
}

void ViewStateTest::zenPreservesPreferencesAndShowRestoresThem()
{
    QFETCH(ViewMode, mode); QFETCH(WindowBar, bar);
    WindowManager manager;
    const auto first = createModelFixture(manager);
    const auto second = createModelFixture(manager);
    QVERIFY(manager.setViewMode(first.window, mode));
    QVERIFY(manager.setViewMode(second.window, mode));
    QVERIFY(setBar(manager, first.window, bar, false));
    const auto behavior = manager.saveLayout().value("behavior");
    const auto preferences = manager.preferredBarVisibility(first.window);
    const auto before = manager.barVisibility(first.window);
    const auto otherBefore = manager.barVisibility(second.window);
    QVERIFY(manager.setZenMode(first.window, true));
    QCOMPARE(manager.barVisibility(first.window), (BarVisibility{false, false, false, false}));
    QVERIFY(!manager.tabBarsVisible(first.window)); QVERIFY(!manager.sideBarsVisible(first.window));
    QVERIFY(!manager.toolbarsVisible(first.window)); QVERIFY(!manager.statusBarVisible(first.window));
    QVERIFY(setBar(manager, first.window, bar, false));
    QVERIFY(manager.zenMode(first.window));
    QCOMPARE(manager.saveLayout().value("behavior"), behavior);
    QCOMPARE(manager.preferredBarVisibility(first.window), preferences);
    QCOMPARE(manager.barVisibility(second.window), otherBefore);
    QVERIFY(manager.setZenMode(first.window, false));
    QCOMPARE(manager.barVisibility(first.window), before);
    QVERIFY(manager.setZenMode(first.window, true));
    QVERIFY(setBar(manager, first.window, bar, true));
    QVERIFY(!manager.zenMode(first.window));
    auto expected = before;
    switch (bar) {
    case WindowBar::Toolbars: expected.toolbars = true; break;
    case WindowBar::StatusBar: expected.statusBar = true; break;
    case WindowBar::TabBars: expected.tabBars = true; break;
    case WindowBar::SideBars: expected.sideBars = true; break;
    }
    QCOMPARE(manager.barVisibility(first.window), expected);
    QCOMPARE(manager.preferredBarVisibility(first.window), expected);
}

void ViewStateTest::changingScopeKeepsTheLayoutAndExitingRestoresNormalBars()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QVERIFY(manager.setToolbarsVisible(fixture.window, false));
    const auto preferences = manager.preferredBarVisibility(fixture.window);
    const auto model = manager.model().toJson();
    for (const auto mode : {ViewMode::WindowFullscreen, ViewMode::GroupFullscreen, ViewMode::PaneFullscreen}) {
        QVERIFY(manager.setViewMode(fixture.window, mode));
        QCOMPARE(manager.viewMode(fixture.window), mode);
        QCOMPARE(manager.model().toJson(), model);
    }
    QVERIFY(manager.setZenMode(fixture.window, true));
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::Normal));
    QCOMPARE(manager.barVisibility(fixture.window), preferences);
    const auto state = manager.windowViewState(fixture.window);
    QVERIFY(!state.zen); QVERIFY(state.group.isNull() && state.tab.isNull() && state.pane.isNull());
}

void ViewStateTest::focusedTargetNavigationLeavesOnlyTheFocusedScope()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::GroupFullscreen));
    QVERIFY(manager.activateTab(fixture.otherTab));
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::WindowFullscreen);
    QVERIFY(manager.focusPane(fixture.tab, fixture.pane));
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::PaneFullscreen));
    QVERIFY(manager.focusPane(fixture.tab, fixture.pane));
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::PaneFullscreen);
    QVERIFY(manager.focusPane(fixture.tab, fixture.otherPane));
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::WindowFullscreen);
}

void ViewStateTest::groupScopeFollowsItsSelectedTab()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QVERIFY(manager.moveTab(fixture.otherTab, manager.model().groupForTab(fixture.tab)));
    QVERIFY(manager.activateTab(fixture.tab));
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::GroupFullscreen));
    QVERIFY(manager.activateTab(fixture.otherTab));
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::GroupFullscreen);
    QCOMPARE(manager.windowViewState(fixture.window).tab, fixture.otherTab);
}

void ViewStateTest::paneScopeFollowsItsStablePaneWithinTheWindow()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::PaneFullscreen));
    const auto targetPane = manager.model().tab(fixture.otherTab)->activePane;
    QVERIFY(manager.movePane(fixture.tab, fixture.pane, fixture.otherTab, targetPane, Placement::Left));
    const auto state = manager.windowViewState(fixture.window);
    QCOMPARE(state.mode, ViewMode::PaneFullscreen); QCOMPARE(state.pane, fixture.pane);
    QCOMPARE(state.tab, fixture.otherTab); QCOMPARE(state.group, manager.model().groupForTab(fixture.otherTab));
    QCOMPARE(manager.context(fixture.window).pane, fixture.pane);
}

void ViewStateTest::removingFocusedTargetsRestoresNormalView_data()
{
    QTest::addColumn<bool>("pane"); QTest::newRow("group") << false; QTest::newRow("pane") << true;
}

void ViewStateTest::removingFocusedTargetsRestoresNormalView()
{
    QFETCH(bool, pane);
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QVERIFY(manager.setViewMode(fixture.window, pane ? ViewMode::PaneFullscreen : ViewMode::GroupFullscreen));
    QVERIFY(manager.setZenMode(fixture.window, true));
    QVERIFY(pane ? manager.closePane(fixture.tab, fixture.pane) : manager.closeTab(fixture.tab));
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::Normal);
    QVERIFY(!manager.zenMode(fixture.window));
    QCOMPARE(manager.barVisibility(fixture.window), manager.preferredBarVisibility(fixture.window));
}

void ViewStateTest::invalidOperationsLeaveStateUnchanged()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    const auto before = manager.saveLayout();
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.setViewMode(fixture.window, ViewMode(99))); QVERIFY(!manager.setViewMode({}, ViewMode::WindowFullscreen));
    QVERIFY(!manager.setZenMode({}, true)); QVERIFY(!manager.setToolbarsVisible({}, false));
    QVERIFY(!manager.setStatusBarVisible(QUuid::createUuid(), false));
    QVERIFY(!manager.setSideBarsVisible({}, true)); QVERIFY(!manager.sideBarsVisible({}));
    QCOMPARE(manager.saveLayout(), before); QVERIFY(changes.isEmpty());
}

void ViewStateTest::omittedOptionalDisplayFlagsUseDefaults()
{
    WindowManager original;
    const auto fixture = createModelFixture(original);
    QVERIFY(original.setToolbarsVisible(fixture.window, false)); QVERIFY(original.setStatusBarVisible(fixture.window, false));
    QVERIFY(original.setSideBarsVisible(fixture.window, false));
    auto snapshot = original.saveLayout();
    changeWindowRecord(snapshot, fixture.window, [](QJsonObject& record) {
        record.remove("toolbarsVisible"); record.remove("statusBarVisible");
        record.remove("sideBarsVisible"); record.remove("barLayouts");
    });
    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.viewMode(fixture.window), ViewMode::Normal); QVERIFY(!restored.zenMode(fixture.window));
    QCOMPARE(restored.barVisibility(fixture.window), BarVisibility{});
}

void ViewStateTest::malformedDisplaySnapshotsFailBeforeMakingContent_data()
{
    QTest::addColumn<QString>("kind");
    for (const auto* kind : {"toolbar-flag", "status-flag", "sidebar-flag", "unknown-field", "toolbar-rows", "duplicate-toolbar",
                            "bottom-rows", "unknown-toolbar-item", "width-priority", "too-narrow", "missing-caption-controls", "unplaced-title"})
        QTest::newRow(kind) << QString::fromLatin1(kind);
}

// A layout with a wrong value or a field the format does not have is refused
// before any content is made for it, and nothing changes.
void ViewStateTest::malformedDisplaySnapshotsFailBeforeMakingContent()
{
    QFETCH(QString, kind);
    FakeWindowPresenter presenter;
    WindowManager manager;
    manager.setPresenter(&presenter);
    const auto fixture = createModelFixture(manager);
    auto snapshot = manager.saveLayout();
    changeWindowRecord(snapshot, fixture.window, [&](QJsonObject& record) { record.insert("strips", workbenchStrips()); });
    QVERIFY(manager.restoreLayout(snapshot)); // Whole, it restores.
    QCOMPARE(presenter.restores, 1);
    changeWindowRecord(snapshot, fixture.window, [&](QJsonObject& record) {
        auto strips = workbenchStrips();
        auto settings = strips.value("strips").toObject();
        if (kind == "toolbar-flag") record.insert("toolbarsVisible", "invalid");
        // Full screen and zen are not saved.
        if (kind == "unknown-field") record.insert("viewState", QJsonObject{{"mode", "windowFullscreen"}, {"zen", true}});
        if (kind == "status-flag") record.insert("statusBarVisible", 1);
        if (kind == "sidebar-flag") record.insert("sideBarsVisible", "false");
        if (kind == "toolbar-rows") strips.insert("rows", QJsonArray{QJsonArray{42, "menu", "title", "caption-controls"}, QJsonArray{"workspace"}});
        if (kind == "duplicate-toolbar") {
            QJsonArray rows; // Braces around one array would copy it.
            rows.append(QJsonArray{"menu"});
            strips.insert("bottomRows", rows);
        }
        if (kind == "bottom-rows") strips.insert("bottomRows", "invalid");
        if (kind == "unknown-toolbar-item") settings.insert("future-tool", QJsonObject{{"excluded", QJsonArray{42}}});
        if (kind == "width-priority") settings.insert("workspace", QJsonObject{{"naturalWidthPriority", "invalid"}});
        // Toolbars a user could not find or grab again.
        if (kind == "too-narrow") settings.insert("title", QJsonObject{{"width", 11}});
        if (kind == "missing-caption-controls") settings.remove("caption-controls");
        if (kind == "unplaced-title") strips.insert("rows", QJsonArray{QJsonArray{"menu", "caption-controls"}, QJsonArray{"workspace"}});
        strips.insert("strips", settings);
        record.insert("strips", strips);
    });
    const auto before = manager.saveLayout();
    QVERIFY(!manager.restoreLayout(snapshot));
    QCOMPARE(presenter.restores, 1); QCOMPARE(manager.saveLayout(), before);
    manager.setPresenter(nullptr);
}

void ViewStateTest::unknownPaneBarSharingIsRefused()
{
    FakeWindowPresenter presenter;
    WindowManager manager;
    manager.setPresenter(&presenter);
    const auto fixture = createModelFixture(manager);
    const auto before = manager.saveLayout();
    TabOptions invalid{"Invalid", "test.edit", {}}; invalid.topBarSharing = PaneBarSharing(42);
    QVERIFY(manager.addTab(fixture.window, invalid).isNull());
    QVERIFY(!manager.execute("tab.topBar.setSharing", {{"sharing", "invalid"}}, fixture.window));
    auto malformed = before; auto panes = malformed.value("panes").toArray();
    auto descriptor = panes.first().toObject(); descriptor.insert("topBarSharing", 42); panes[0] = descriptor;
    malformed.insert("panes", panes);
    QVERIFY(!manager.restoreLayout(malformed));
    QCOMPARE(presenter.restores, 0); QCOMPARE(manager.saveLayout(), before);
    QVERIFY(manager.execute("tab.topBar.setSharing", {{"sharing", "perPane"}}, fixture.window));
    QCOMPARE(manager.tabOptions(fixture.tab).topBarSharing, PaneBarSharing::PerPane);
    QCOMPARE(manager.tabOptions(fixture.tab).bottomBarSharing, PaneBarSharing::Shared);
    manager.setPresenter(nullptr);
}

// Toolbars this program does not have, from a script or a later version,
// keep their rows and settings through a restore.
void ViewStateTest::unknownToolbarRowsSurviveARestore()
{
    WindowManager original;
    const auto fixture = createModelFixture(original);
    auto snapshot = original.saveLayout();
    auto strips = workbenchStrips();
    strips.insert("bottomRows", QJsonArray{QJsonArray{"future-one"}, QJsonArray{"future-two"}});
    auto settings = strips.value("strips").toObject();
    settings.insert("future-one", QJsonObject{{"visible", true}, {"width", -1}, {"excluded", QJsonArray{"future-action"}}});
    strips.insert("strips", settings);
    changeWindowRecord(snapshot, fixture.window, [&](QJsonObject& record) { record.insert("strips", strips); });
    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(windowRecord(restored.saveLayout(), fixture.window).value("strips").toObject(), strips);
}

void ViewStateTest::statusItemPreferencesRestorePerWindow()
{
    WindowManager manager;
    const auto first = manager.createWindow(); const auto second = manager.createWindow();
    manager.addTab(first, {"One", "label", {}});
    manager.addTab(second, {"Two", "label", {}});
    QVERIFY(manager.setStatusItemVisible(first, "message", false));
    QVERIFY(manager.setStatusItemVisible(second, "workspace", false));
    const auto snapshot = manager.saveLayout(); WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QVERIFY(!restored.statusItemVisible(first, "message")); QVERIFY(restored.statusItemVisible(first, "workspace"));
    QVERIFY(restored.statusItemVisible(second, "message")); QVERIFY(!restored.statusItemVisible(second, "workspace"));
    QCOMPARE(restored.model().toJson(), manager.model().toJson());
}

void ViewStateTest::invalidStatusItemRequestsLeaveTheLayoutUnchanged()
{
    WindowManager manager; const auto window = manager.createWindow();
    const auto before = manager.saveLayout();
    QVERIFY(!manager.setStatusItemVisible(window, "unknown", false));
    QVERIFY(!manager.setStatusItemVisible(QUuid::createUuid(), "message", false));
    QVERIFY(!manager.execute("window.statusItem.setVisible", {{"item", "message"}, {"visible", 1}}, window));
    QVERIFY(!manager.execute("window.statusItem.setVisible", {{"item", "unknown"}, {"visible", false}}, window));
    QCOMPARE(manager.saveLayout(), before);
}

void ViewStateTest::invalidToolbarResetsLeaveTheLayoutUnchanged()
{
    WindowManager manager;
    const auto id = manager.createWindow();
    const auto before = manager.saveLayout();
    QVERIFY(!manager.resetToolbarWidth({}, "title"));
    QVERIFY(!manager.resetToolbarWidth(id, ""));
    QVERIFY(!manager.resetToolbarWidth(id, "missing"));
    QVERIFY(!manager.execute("window.toolbar.resetSize", {{"strip", "missing"}}, id));
    QCOMPARE(manager.saveLayout(), before);
}

// The order is saved with the other window behavior and restored exactly;
// unknown values are rejected, and a layout without it keeps the default.
void ViewStateTest::captionButtonOrderIsSavedWithTheBehavior()
{
    WindowManager manager;
    manager.createWindow();
    QCOMPARE(manager.behavior().captionButtonOrder, CaptionButtonOrder::Windows);
    const struct { CaptionButtonOrder order; const char* key; } orders[] = {
        {CaptionButtonOrder::Reversed, "reversed"}, {CaptionButtonOrder::MacOS, "macos"}, {CaptionButtonOrder::Windows, "windows"}};
    for (const auto& expected : orders) {
        auto behavior = manager.behavior(); behavior.captionButtonOrder = expected.order; manager.setBehavior(behavior);
        const auto snapshot = manager.saveLayout();
        QCOMPARE(snapshot.value("behavior").toObject().value("captionButtonOrder").toString(), QString::fromLatin1(expected.key));
        WindowManager restored;
        QVERIFY(restored.restoreLayout(snapshot).ok);
        QCOMPARE(restored.behavior().captionButtonOrder, expected.order);
    }
    for (const QJsonValue& value : {QJsonValue("mac"), QJsonValue(true), QJsonValue(2)}) {
        auto invalid = manager.saveLayout(); auto settings = invalid.value("behavior").toObject();
        settings.insert("captionButtonOrder", value); invalid.insert("behavior", settings);
        WindowManager rejected;
        QVERIFY(!rejected.restoreLayout(invalid).ok);
    }
    auto missing = manager.saveLayout(); auto settings = missing.value("behavior").toObject();
    settings.remove("captionButtonOrder"); missing.insert("behavior", settings);
    WindowManager restored;
    QVERIFY(restored.restoreLayout(missing).ok);
    QCOMPARE(restored.behavior().captionButtonOrder, CaptionButtonOrder::Windows);
}

// Full screen, zen and the four bars show their state; zen and Exit are
// offered in full screen, and a bar chosen in zen leaves zen with the
// preferences and that bar shown.
void ViewStateTest::viewCommandsShowTheirState()
{
    WindowManager manager;
    const auto window = createModelFixture(manager).window;
    const auto item = [&](const QString& id) { return describeCommandAction(&manager, id, manager.context(window)).value_or(CommandActionDescription{}); };
    const auto checked = [&](const QString& id) { return item(id).checked.value_or(false); };
    const QStringList bars{"window.toolbars.toggle", "window.statusBar.toggle", "window.tabBars.toggle", "window.sideBars.toggle"};
    const QMap<ViewMode, QString> modes{{ViewMode::WindowFullscreen, "window.fullscreen.toggle"},
        {ViewMode::GroupFullscreen, "window.fullscreen.group"}, {ViewMode::PaneFullscreen, "window.fullscreen.pane"}};
    for (const auto& id : bars) { QVERIFY(item(id).checkable); QVERIFY(checked(id)); }
    QVERIFY(item("window.zen.toggle").enabled); QVERIFY(!checked("window.zen.toggle"));
    QVERIFY(!item("window.fullscreen.exit").enabled);
    QVERIFY(manager.setToolbarsVisible(window, false)); QVERIFY(manager.setTabBarsVisible(window, false));
    for (const auto mode : modes.keys()) {
        QVERIFY(manager.setViewMode(window, mode));
        for (const auto candidate : modes.keys()) QCOMPARE(checked(modes[candidate]), mode == candidate);
        QVERIFY(item("window.zen.toggle").enabled); QVERIFY(item("window.fullscreen.exit").enabled);
    }
    QVERIFY(!checked(bars[0])); QVERIFY(checked(bars[1])); QVERIFY(!checked(bars[2])); QVERIFY(checked(bars[3]));
    QVERIFY(manager.setZenMode(window, true));
    QVERIFY(checked("window.zen.toggle"));
    for (const auto& id : bars) QVERIFY(!checked(id));
    QVERIFY(manager.execute(bars[0], {}, window));
    QVERIFY(!manager.zenMode(window));
    QCOMPARE(manager.barVisibility(window), (BarVisibility{true, true, false, true}));
    QVERIFY(checked(bars[0])); QVERIFY(checked(bars[1])); QVERIFY(!checked(bars[2])); QVERIFY(checked(bars[3]));
    QVERIFY(!checked("window.zen.toggle"));
}

void ViewStateTest::invalidPaneBarSharingCallsChangeNothing()
{
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("invalid"), {}, {}});
    const auto snapshot = manager.saveLayout();
    QVERIFY(!manager.setTabTopBarSharing(QUuid::createUuid(), PaneBarSharing::PerPane));
    QVERIFY(!manager.setTabBottomBarSharing(QUuid::createUuid(), PaneBarSharing::PerPane));
    QVERIFY(!manager.setTabTopBarSharing(tab, static_cast<PaneBarSharing>(-1)));
    QVERIFY(!manager.setTabBottomBarSharing(tab, static_cast<PaneBarSharing>(42)));
    QCOMPARE(manager.tabOptions(tab).topBarSharing, PaneBarSharing::Shared);
    QCOMPARE(manager.tabOptions(tab).bottomBarSharing, PaneBarSharing::Shared);
    QCOMPARE(manager.saveLayout(), snapshot);
}

// Sizes below the minimum, past the largest, on an unknown edge or tab
// change nothing and send no notice; nor does the same size again.
void ViewStateTest::invalidPanelSizesChangeNothing()
{
    WindowManager manager;
    const auto tab = addSideTab(manager, manager.createWindow(), Edge::Left);
    QVERIFY(manager.setPeekSize(tab, Edge::Left, QSize(345, 235)));
    const auto before = manager.saveLayout();
    QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    for (const auto size : {QSize(139, 170), QSize(250, 99), QSize(-1, -1), QSize(tooLarge, 170)})
        QVERIFY(!manager.setPeekSize(tab, Edge::Left, size));
    QVERIFY(!manager.setPeekSize(tab, Edge::Right, QSize(139, 170)));
    QVERIFY(!manager.setPeekSizePolicy(tab, Edge::Left, {250, 99}));
    QVERIFY(!manager.setPeekSizePolicy(tab, Edge(-1), {}));
    const auto unknown = TabId(QUuid::createUuid());
    QVERIFY(!manager.setPeekSize(unknown, Edge::Left, QSize(300, 200))); QVERIFY(!manager.resetPeekSize(unknown, Edge::Left));
    QCOMPARE(manager.peekSize(unknown, Edge::Left), QSize());
    QVERIFY(manager.setPeekSizePolicy(tab, Edge::Left, {345, 235}));
    QCOMPARE(changes.size(), 0); QCOMPARE(manager.saveLayout(), before);
}

void ViewStateTest::invalidPanelSizeArgumentsAreAtomic_data()
{
    QTest::addColumn<QVariantMap>("args");
    QTest::newRow("missing-width") << QVariantMap{{"height", 180}};
    QTest::newRow("missing-height") << QVariantMap{{"width", 320}};
    QTest::newRow("fraction") << QVariantMap{{"width", 320.5}, {"height", 180}};
    QTest::newRow("boolean") << QVariantMap{{"width", true}, {"height", 180}};
    QTest::newRow("numeric-text") << QVariantMap{{"width", "320"}, {"height", 180}};
    QTest::newRow("null") << QVariantMap{{"width", QVariant()}, {"height", 180}};
    QTest::newRow("nonfinite") << QVariantMap{{"width", std::numeric_limits<double>::infinity()}, {"height", 180}};
    QTest::newRow("small-width") << QVariantMap{{"width", 139}, {"height", 180}};
    QTest::newRow("small-height") << QVariantMap{{"width", 320}, {"height", 99}};
    QTest::newRow("too-large") << QVariantMap{{"width", tooLarge}, {"height", 180}};
}

void ViewStateTest::invalidPanelSizeArgumentsAreAtomic()
{
    QFETCH(QVariantMap, args);
    WindowManager manager; const auto window = manager.createWindow();
    const auto tab = addSideTab(manager, window, Edge::Right); QVERIFY(manager.activateTab(tab));
    const auto before = manager.saveLayout(); QSignalSpy changes(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.execute("tab.peek.setSize", args, window)); QCOMPARE(manager.saveLayout(), before);
    QCOMPARE(changes.size(), 0); QCOMPARE(manager.peekSize(tab, Edge::Right), QSize(250, 170));
}

// The size commands act on the tab they were opened on, not the active
// one, and are offered only for sidebar tabs.
void ViewStateTest::panelSizeCommandsUseTheirTabOnly()
{
    WindowManager manager;
    const auto window = manager.createWindow();
    const auto central = manager.addTab(window, {"Central", "label", {}});
    const auto first = addSideTab(manager, window, Edge::Left), second = addSideTab(manager, window, Edge::Left);
    QVERIFY(manager.activateTab(first));
    auto captured = manager.context(window); captured.group = manager.model().groupForTab(second); captured.tab = second;
    const auto offered = [&](const QString& id) {
        const auto action = describeCommandAction(&manager, id, captured);
        return action && action->visible && action->enabled;
    };
    QVERIFY(offered(QStringLiteral("tab.peek.setSize"))); QVERIFY(offered(QStringLiteral("tab.peek.resetSize")));
    captured.args = {{"width", 335}, {"height", 195}};
    QVERIFY(manager.commands().execute(QStringLiteral("tab.peek.setSize"), captured));
    QCOMPARE(manager.peekSize(second, Edge::Left), QSize(335, 195)); QCOMPARE(manager.peekSize(first, Edge::Left), QSize(250, 170));
    captured.args.clear();
    QVERIFY(manager.commands().execute(QStringLiteral("tab.peek.resetSize"), captured));
    QCOMPARE(manager.peekSize(second, Edge::Left), QSize(250, 170)); QCOMPARE(manager.peekSizePolicy(second, Edge::Left), PeekSizePolicy{});
    QVERIFY(manager.pinTab(second, true));
    captured.group = manager.model().groupForTab(second);
    QVERIFY(!offered(QStringLiteral("tab.peek.setSize")));
    captured.args = {{"width", 335}, {"height", 195}};
    QVERIFY(!manager.commands().execute(QStringLiteral("tab.peek.setSize"), captured));
    captured.tab = central; captured.group = manager.model().groupForTab(central); captured.args.clear();
    QVERIFY(!offered(QStringLiteral("tab.peek.setSize")));
    QVERIFY(!manager.commands().execute(QStringLiteral("tab.peek.resetSize"), captured));
}

void ViewStateTest::aPanelSizeNotificationCanSaveAndDeleteTheManager()
{
    auto* manager = new WindowManager; QPointer<WindowManager> retained(manager);
    const auto window = manager->createWindow();
    const auto tab = manager->addTab(window, {"Side", "label", {}});
    QVERIFY(manager->moveTabToEdge(tab, Edge::Left));
    QJsonObject saved;
    connect(manager, &WindowManager::layoutChanged, this, [&] { saved = manager->saveLayout(); delete manager; });
    QVERIFY(manager->setPeekSizePolicy(tab, Edge::Left, {330, std::nullopt})); QVERIFY(!retained);
    LayoutModel model; QVERIFY(model.fromJson(saved.value("model").toObject()));
    QCOMPARE(model.tab(tab)->verticalPeekSize, (std::optional<PeekSizePolicy>{PeekSizePolicy{330, std::nullopt}}));
    QVERIFY(!model.tab(tab)->horizontalPeekSize);
}

void ViewStateTest::viewNotificationsAllowManagerDestruction_data()
{
    QTest::addColumn<bool>("zen");
    QTest::newRow("full screen") << false; QTest::newRow("zen") << true;
}

void ViewStateTest::viewNotificationsAllowManagerDestruction()
{
    QFETCH(bool, zen);
    auto manager = std::make_unique<WindowManager>();
    const auto fixture = createModelFixture(*manager);
    connect(manager.get(), &WindowManager::layoutChanged, qApp, [&] { manager.reset(); });
    auto* raw = manager.get();
    QVERIFY(zen ? raw->setZenMode(fixture.window, true) : raw->setViewMode(fixture.window, ViewMode::WindowFullscreen));
    QVERIFY(!manager);
}

void ViewStateTest::zenFromNormalEntersTheConfiguredScopeAtomically()
{
    QFETCH(ViewMode, mode);
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    auto behavior = manager.behavior(); behavior.zenFullscreenMode = mode; manager.setBehavior(behavior);
    QVERIFY(manager.setToolbarsVisible(fixture.window, false));
    const auto preferred = manager.preferredBarVisibility(fixture.window); const auto model = manager.model().toJson();
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    QVector<WindowViewState> observed;
    connect(&manager, &WindowManager::layoutChanged, this, [&] { observed.append(manager.windowViewState(fixture.window)); });
    QCOMPARE(manager.viewMode(fixture.window), ViewMode::Normal); QVERIFY(manager.setZenMode(fixture.window, true));
    QCOMPARE(changed.size(), 1); QCOMPARE(observed.size(), 1);
    QCOMPARE(observed[0].mode, mode); QVERIFY(observed[0].zen);
    QCOMPARE(observed[0].effective, (BarVisibility{false, false, false, false}));
    if (mode != ViewMode::WindowFullscreen) {
        QCOMPARE(observed[0].group, manager.model().groupForTab(fixture.tab));
        QCOMPARE(observed[0].tab, fixture.tab); QCOMPARE(observed[0].pane, fixture.pane);
    }
    QCOMPARE(manager.model().toJson(), model);
    QCOMPARE(manager.preferredBarVisibility(fixture.window), preferred);
    QVERIFY(manager.setZenMode(fixture.window, false)); QCOMPARE(manager.viewMode(fixture.window), mode);
    QCOMPARE(manager.barVisibility(fixture.window), preferred);
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::Normal)); QCOMPARE(manager.barVisibility(fixture.window), preferred);
}

void ViewStateTest::zenKeepsAnExistingScopeAndRequiresValidContent()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    auto behavior = manager.behavior(); behavior.zenFullscreenMode = ViewMode::PaneFullscreen; manager.setBehavior(behavior);
    QVERIFY(manager.setViewMode(fixture.window, ViewMode::GroupFullscreen));
    QVERIFY(manager.setZenMode(fixture.window, true)); QCOMPARE(manager.viewMode(fixture.window), ViewMode::GroupFullscreen);
    QVERIFY(manager.setZenMode(fixture.window, false));
    const auto empty = manager.createWindow(); const auto before = manager.saveLayout();
    QSignalSpy changed(&manager, &WindowManager::layoutChanged);
    QVERIFY(!manager.setZenMode(empty, true)); QCOMPARE(manager.saveLayout(), before); QCOMPARE(changed.size(), 0);
    behavior.zenFullscreenMode = ViewMode::WindowFullscreen; manager.setBehavior(behavior);
    QVERIFY(manager.setZenMode(empty, true)); QCOMPARE(manager.viewMode(empty), ViewMode::WindowFullscreen);
    QVERIFY(manager.zenMode(empty));
}

void ViewStateTest::zenDefaultScopePersistsAndRejectsInvalidValues()
{
    WindowManager manager;
    const auto fixture = createModelFixture(manager);
    QCOMPARE(manager.behavior().zenFullscreenMode, ViewMode::WindowFullscreen);
    auto behavior = manager.behavior(); behavior.zenFullscreenMode = ViewMode::PaneFullscreen; manager.setBehavior(behavior);
    auto snapshot = manager.saveLayout();
    QCOMPARE(snapshot.value("behavior").toObject().value("zenFullscreenMode"), QJsonValue(int(ViewMode::PaneFullscreen)));
    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.behavior().zenFullscreenMode, ViewMode::PaneFullscreen);
    const auto valid = restored.saveLayout();
    for (const auto& value : {QJsonValue(0), QJsonValue(99), QJsonValue(-1), QJsonValue(1.5), QJsonValue(true), QJsonValue("paneFullscreen"), QJsonValue(QJsonValue::Null)}) {
        auto invalid = snapshot; auto settings = invalid.value("behavior").toObject();
        settings.insert("zenFullscreenMode", value); invalid.insert("behavior", settings);
        QVERIFY(!restored.restoreLayout(invalid));
        QCOMPARE(restored.saveLayout(), valid);
    }
    for (const auto mode : {ViewMode::Normal, ViewMode(99)}) {
        auto invalid = manager.behavior(); invalid.zenFullscreenMode = mode; const auto before = manager.saveLayout();
        manager.setBehavior(invalid); QCOMPARE(manager.saveLayout(), before);
    }
    auto settings = snapshot.value("behavior").toObject(); settings.remove("zenFullscreenMode"); snapshot.insert("behavior", settings);
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.behavior().zenFullscreenMode, ViewMode::WindowFullscreen);
    QVERIFY(restored.model().tab(fixture.tab));
}

QTEST_MAIN(ViewStateTest)
#include "view_state_test.moc"
