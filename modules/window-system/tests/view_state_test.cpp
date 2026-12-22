// SPDX-License-Identifier: MIT
// Full screen scopes, zen and the four bars as the manager keeps them,
// without windows. Dimensions: scope, bar, two windows, targets that move or
// close, saved layouts and handlers that destroy the manager. What windows
// show is in focus-mode, and where they return to in window-placement.
#include "fake_window_presenter.hpp"

#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QSignalSpy>
#include <QTest>
#include <functional>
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
    void unknownToolbarRowsSurviveARestore();
    void viewNotificationAllowsManagerDestruction();
    void zenFromNormalEntersTheConfiguredScopeAtomically_data() { modeRows(); }
    void zenFromNormalEntersTheConfiguredScopeAtomically();
    void zenKeepsAnExistingScopeAndRequiresValidContent();
    void zenDefaultScopePersistsAndRejectsInvalidValues();
    void zenEntryNotificationAllowsManagerDestruction();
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
    QCOMPARE(manager.saveLayout(), before); QVERIFY(changes.isEmpty());
}

void ViewStateTest::omittedOptionalDisplayFlagsUseDefaults()
{
    WindowManager original;
    const auto fixture = createModelFixture(original);
    QVERIFY(original.setToolbarsVisible(fixture.window, false)); QVERIFY(original.setStatusBarVisible(fixture.window, false));
    auto snapshot = original.saveLayout();
    changeWindowRecord(snapshot, fixture.window, [](QJsonObject& record) {
        record.remove("toolbarsVisible"); record.remove("statusBarVisible"); record.remove("barLayouts");
    });
    WindowManager restored;
    QVERIFY(restored.restoreLayout(snapshot));
    QCOMPARE(restored.viewMode(fixture.window), ViewMode::Normal); QVERIFY(!restored.zenMode(fixture.window));
    QCOMPARE(restored.barVisibility(fixture.window), BarVisibility{});
}

void ViewStateTest::malformedDisplaySnapshotsFailBeforeMakingContent_data()
{
    QTest::addColumn<QString>("kind");
    for (const auto* kind : {"toolbar-flag", "status-flag", "unknown-field", "toolbar-rows", "duplicate-toolbar",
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

void ViewStateTest::viewNotificationAllowsManagerDestruction()
{
    auto manager = std::make_unique<WindowManager>();
    const auto fixture = createModelFixture(*manager);
    QPointer<WindowManager> observer(manager.get());
    QObject::connect(manager.get(), &WindowManager::layoutChanged, qApp, [&] { manager.reset(); });
    auto* raw = manager.get();
    QVERIFY(raw->setViewMode(fixture.window, ViewMode::WindowFullscreen));
    QVERIFY(!observer);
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

void ViewStateTest::zenEntryNotificationAllowsManagerDestruction()
{
    auto manager = std::make_unique<WindowManager>(); const auto fixture = createModelFixture(*manager);
    QPointer<WindowManager> retained(manager.get());
    connect(manager.get(), &WindowManager::layoutChanged, qApp, [&] { manager.reset(); });
    auto* raw = manager.get(); QVERIFY(raw->setZenMode(fixture.window, true)); QVERIFY(!retained);
}

QTEST_MAIN(ViewStateTest)
#include "view_state_test.moc"
