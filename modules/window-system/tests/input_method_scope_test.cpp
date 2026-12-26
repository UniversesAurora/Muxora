// SPDX-License-Identifier: MIT
#include "input_method_scopes.hpp"
#include "settings/setting_description.hpp"
#include <window_system/window_manager.hpp>
#include <QGuiApplication>
#include <QJsonObject>
#include <QTest>
#include "support/test_main.hpp"
#include <QWindow>
#include <algorithm>

using namespace window_system;
namespace {
class FakeBackend final : public InputMethodBackend {
public:
    int current = 1;
    int reads = 0;
    QVector<int> restored;
    QWindow* capturedFrom = nullptr;
    QWindow* restoredTo = nullptr;
    InputMethodState capture(QWindow* window) override { ++reads; capturedFrom = window; return current; }
    void restore(const InputMethodState& value, QWindow* window) override {
        current = std::any_cast<int>(value); restored.append(current); restoredTo = window;
    }
};
struct ModelFixture {
    LayoutModel model;
    WindowId window = model.createWindow();
    TabId first = model.addTab(window, "First");
    TabId second = model.addTab(window, "Second");
    PaneId firstPane = model.tab(first)->activePane;
    PaneId secondPane = model.tab(second)->activePane;
    FakeBackend* backend = new FakeBackend;
    InputMethodScopes scopes{std::unique_ptr<InputMethodBackend>(backend)};
};
}
class InputMethodScopeTest final : public QObject {
    Q_OBJECT
private slots:
    void scopeKeysMatchHierarchy_data() {
        QTest::addColumn<int>("scope");
        for (int i = 0; i != 6; ++i) QTest::newRow(qPrintable(inputMethodScopeKey(InputMethodScope(i)))) << i;
    }
    void scopeKeysMatchHierarchy() {
        QFETCH(int, scope);
        ModelFixture f;
        const auto kind = InputMethodScope(scope);
        f.scopes.setScope(kind);
        const auto pane = f.model.splitPane(f.first, f.firstPane, Placement::Right);
        const auto other = f.model.addTabToNewGroup(f.window, "Other", f.model.groupForTab(f.first), Placement::Right);
        const auto floating = f.model.createWindow(WindowKind::Floating, f.window);
        const auto floatingTab = f.model.addTab(floating, "Floating");
        const auto independent = f.model.createWindow();
        const auto independentTab = f.model.addTab(independent, "Independent");
        QVERIFY(!pane.isNull() && !other.isNull() && !floatingTab.isNull() && !independentTab.isNull());
        const auto base = f.scopes.key(f.model, f.firstPane);
        QCOMPARE(base == f.scopes.key(f.model, pane), kind != InputMethodScope::Pane);
        QCOMPARE(base == f.scopes.key(f.model, f.secondPane), scope <= int(InputMethodScope::TabGroup));
        QCOMPARE(base == f.scopes.key(f.model, f.model.tab(other)->activePane), scope <= int(InputMethodScope::FloatingWindow));
        QCOMPARE(base == f.scopes.key(f.model, f.model.tab(floatingTab)->activePane), scope <= int(InputMethodScope::Window));
        QCOMPARE(base == f.scopes.key(f.model, f.model.tab(independentTab)->activePane), kind == InputMethodScope::Application);
        QCOMPARE(inputMethodScopeFromKey(inputMethodScopeKey(kind)), std::optional{kind});
        QVERIFY(f.scopes.key(f.model, QUuid::createUuid()).isNull());
    }
    void switchingRestoresWholeOpaqueValues() {
        ModelFixture f;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 17; f.scopes.focus(f.model, f.secondPane, nullptr);
        QCOMPARE(f.backend->current, 1);
        f.backend->current = 42; f.scopes.focus(f.model, f.firstPane, nullptr);
        QCOMPARE(f.backend->current, 17);
        f.scopes.focus(f.model, f.secondPane, nullptr);
        QCOMPARE(f.backend->current, 42);
        QCOMPARE(f.backend->restored, QVector<int>({1, 17, 42}));
    }
    // Temporary UI and other applications report no pane; focusing the
    // active range again in the same window changes nothing.
    void temporaryUiAndSameRangeNeverCallBackend() {
        ModelFixture f;
        QWindow window, dialog;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, &window);
        const auto reads = f.backend->reads;
        f.scopes.focus(f.model, f.firstPane, &window);
        f.scopes.focus(f.model, {}, &dialog); f.scopes.focus(f.model, {}, nullptr);
        f.scopes.focus(f.model, f.firstPane, &window);
        QCOMPARE(f.backend->reads, reads);
        QVERIFY(f.backend->restored.isEmpty());
    }
    // Asking the system connects to a service that all programs share, and
    // waits for it. A layout without a window in use has no need of that.
    void asksTheSystemOnlyOnceSomethingHasTheFocus() {
        ModelFixture f;
        f.scopes.synchronize(f.model);
        f.model.addTab(f.window, "Third"); f.scopes.synchronize(f.model);
        QCOMPARE(f.backend->reads, 0);
        f.scopes.focus(f.model, f.firstPane, nullptr);
        QCOMPARE(f.backend->reads, 1);
    }
    void creationInheritsBeforeItsFirstFocus() {
        ModelFixture f;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 27;
        const auto created = f.model.addTab(f.window, "Created");
        f.scopes.synchronize(f.model);
        f.backend->current = 39; f.scopes.focus(f.model, f.model.tab(created)->activePane, nullptr);
        QCOMPARE(f.backend->current, 27);
        f.scopes.focus(f.model, f.firstPane, nullptr);
        QCOMPARE(f.backend->current, 39);
    }
    void movingPreservesFineScopesAndUsesCoarseDestination_data() { scopeKeysMatchHierarchy_data(); }
    void movingPreservesFineScopesAndUsesCoarseDestination() {
        QFETCH(int, scope);
        ModelFixture f;
        f.scopes.setScope(InputMethodScope(scope));
        const auto otherWindow = f.model.createWindow();
        const auto target = f.model.addTab(otherWindow, "Target");
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.model.tab(target)->activePane, nullptr);
        f.backend->current = 70; f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 80;
        QVERIFY(f.model.moveTab(f.first, f.model.groupForTab(target)));
        f.scopes.synchronize(f.model);
        f.scopes.focus(f.model, f.firstPane, nullptr);
        const auto current = f.backend->current;
        QCOMPARE(current, scope >= int(InputMethodScope::Tab) || scope == 0 ? 80 : 70);
    }
    // A tab moved to another window takes its state there, and leaving it
    // reads that window.
    void aMovedTabsStateFollowsItToItsWindow() {
        ModelFixture f;
        QWindow first, second;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, &first);
        f.backend->current = 77;
        QVERIFY(f.model.moveTabToWindow(f.first, f.model.createWindow()));
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, &second);
        QCOMPARE(f.backend->current, 77);
        QCOMPARE(f.backend->capturedFrom, &first); QCOMPARE(f.backend->restoredTo, &second);
        f.scopes.focus(f.model, f.secondPane, &first);
        QCOMPARE(f.backend->current, 1);
        QCOMPARE(f.backend->capturedFrom, &second); QCOMPARE(f.backend->restoredTo, &first);
    }
    void deletedActiveRangeRestoresSurvivingRange() {
        ModelFixture f;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 12; f.scopes.focus(f.model, f.secondPane, nullptr);
        f.backend->current = 24;
        QVERIFY(f.model.removeTab(f.second)); f.scopes.synchronize(f.model);
        QCOMPARE(f.scopes.count(), 1);
        f.scopes.focus(f.model, f.firstPane, nullptr); QCOMPARE(f.backend->current, 12);
        QVERIFY(f.model.removeTab(f.first)); f.scopes.synchronize(f.model);
        QCOMPARE(f.scopes.count(), 0);
    }
    void mergeDropsOnlyTheDisappearingRange() {
        ModelFixture f;
        f.scopes.setScope(InputMethodScope::TabGroup);
        const auto added = f.model.addTabToNewGroup(f.window, "Added", f.model.groupForTab(f.first), Placement::Right);
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        QCOMPARE(f.scopes.count(), 2);
        QVERIFY(f.model.mergeGroups(f.model.groupForTab(added), f.model.groupForTab(f.first)));
        f.scopes.synchronize(f.model); QCOMPARE(f.scopes.count(), 1);
    }
    void paneMoveUsesItsOwnOrItsNewTabsState_data() {
        QTest::addColumn<bool>("byPane");
        QTest::newRow("pane") << true;
        QTest::newRow("tab") << false;
    }
    void paneMoveUsesItsOwnOrItsNewTabsState() {
        QFETCH(bool, byPane);
        ModelFixture f;
        f.scopes.setScope(byPane ? InputMethodScope::Pane : InputMethodScope::Tab);
        QVERIFY(!f.model.splitPane(f.first, f.firstPane, Placement::Right).isNull());
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.secondPane, nullptr);
        f.backend->current = 9; f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 18;
        QVERIFY(f.model.movePane(f.first, f.firstPane, f.second, f.secondPane, Placement::Right));
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        QCOMPARE(f.backend->current, byPane ? 18 : 9);
    }
    void settingChangesClearStatesAndValidateAtomically() {
        ModelFixture f;
        f.scopes.synchronize(f.model); f.scopes.focus(f.model, f.firstPane, nullptr);
        f.backend->current = 64; f.scopes.setScope(InputMethodScope::Pane);
        QCOMPARE(f.scopes.count(), 0);
        f.scopes.synchronize(f.model);
        f.scopes.focus(f.model, f.firstPane, nullptr); f.scopes.focus(f.model, f.secondPane, nullptr);
        QCOMPARE(f.backend->current, 64);
        QVERIFY(!inputMethodScopeFromKey("unknown"));
        QVERIFY(inputMethodScopeKey(InputMethodScope(-1)).isEmpty());
        WindowManager manager;
        auto behavior = manager.behavior();
        behavior.inputMethodScope = InputMethodScope(99); behavior.closeEmptyWorkbench = true;
        manager.setBehavior(behavior);
        QCOMPARE(manager.behavior().inputMethodScope, InputMethodScope::Tab);
        QVERIFY(!manager.behavior().closeEmptyWorkbench);
    }
    // The settings page offers all six values with Tab marked as the
    // default; each one applies, is saved and restored, and the page reads
    // a change made elsewhere. Invalid saved values change nothing.
    void settingsAndPersistenceShareAllSixValues() {
        WindowManager manager;
        const auto window = manager.createWindow();
        manager.addTab(window, {"Editor", "test.input", {}});
        const auto settings = describeSettings(&manager, [window] { return window; });
        const auto found = std::find_if(settings.cbegin(), settings.cend(),
            [](const SettingDescription& setting) { return setting.id == QStringLiteral("window.inputMethodScope"); });
        QVERIFY(found != settings.cend());
        const auto& setting = *found;
        QCOMPARE(setting.kind, SettingDescription::Kind::Choice);
        QCOMPARE(setting.choices.size(), 6);
        for (int index = 0; index != 6; ++index) QCOMPARE(setting.choices.at(index).value.toString(), inputMethodScopeKey(InputMethodScope(index)));
        QCOMPARE(setting.defaultValue.toString(), inputMethodScopeKey(InputMethodScope::Tab));
        QCOMPARE(setting.read().toString(), inputMethodScopeKey(InputMethodScope::Tab));
        for (int index = 0; index != 6; ++index) {
            QVERIFY(setting.write(setting.choices.at(index).value));
            QCOMPARE(manager.behavior().inputMethodScope, InputMethodScope(index));
            const auto saved = manager.settings().value("window.inputMethodScope");
            QCOMPARE(saved.toString(), inputMethodScopeKey(InputMethodScope(index)));
            WindowManager restored;
            QVERIFY(restored.settings().setValue("window.inputMethodScope", saved));
            QCOMPARE(restored.behavior().inputMethodScope, InputMethodScope(index));
            auto behavior = manager.behavior(); behavior.inputMethodScope = InputMethodScope((index + 1) % 6);
            manager.setBehavior(behavior);
            QCOMPARE(setting.read().toString(), inputMethodScopeKey(InputMethodScope((index + 1) % 6)));
        }
        for (const auto& invalid : {QJsonValue("invalid"), QJsonValue(4), QJsonValue(true), QJsonValue(QJsonObject{})}) {
            const auto previous = manager.behavior().inputMethodScope;
            QVERIFY(!manager.settings().setValue("window.inputMethodScope", invalid));
            QCOMPARE(manager.behavior().inputMethodScope, previous);
        }
    }
};
WINDOW_SYSTEM_TEST_MAIN(InputMethodScopeTest, "input-method-scope", Gui)
#include "input_method_scope_test.moc"
