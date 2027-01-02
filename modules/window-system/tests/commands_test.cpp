// SPDX-License-Identifier: MIT
// The command catalog and running commands, without windows: adding,
// removing and binding commands, what a command is told, sequences of
// commands, the values conditions see, and callbacks that remove their
// command, the catalog or the manager.
#include "fake_window_presenter.hpp"

#include <QPointer>
#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>
#include <utility>

using namespace window_system;

namespace {
Command command(const QString& id, std::function<bool(const CommandContext&)> run = [](const CommandContext&) { return true; },
                const QKeySequence& shortcut = {})
{
    return {id, id, QStringLiteral("Test"), shortcut, {}, std::move(run)};
}
struct Fixture {
    WindowId window;
    TabId tab;
};
Fixture createFixture(WindowManager& manager)
{
    Fixture fixture;
    fixture.window = manager.createWindow();
    fixture.tab = manager.addTab(fixture.window, {"Editor", "test.editor", {}});
    return fixture;
}
// What runCommands takes.
QVariantMap batch(QVariantList commands) { return {{"commands", std::move(commands)}}; }
QVariant step(const QString& id, QVariantMap args = {}) { return QVariantMap{{"command", id}, {"args", std::move(args)}}; }
} // namespace

class CommandsTest final : public QObject {
    Q_OBJECT
private slots:
    void extractingPaneAllowsManagerDestructionDuringLayoutChange()
    {
        auto manager = std::make_unique<WindowManager>();
        const auto [window, tab] = createFixture(*manager);
        const auto pane = manager->splitPane(tab, manager->model().tab(tab)->activePane, Placement::Right);
        QVERIFY(!pane.isNull());
        connect(manager.get(), &WindowManager::layoutChanged, this, [&] { manager.reset(); });
        manager->execute(QStringLiteral("pane.extractFloating"), {}, window);
        QVERIFY(!manager);
    }

    void builtInCommandsCanBeBoundAndTheirDefaultsDoNotCollide()
    {
        WindowManager manager;
        const auto catalog = manager.commands().commands();
        QVERIFY(!catalog.isEmpty());
        QSet<QString> ids, defaults;
        for (const auto& entry : catalog) {
            QVERIFY2(!entry.id.isEmpty() && bool(entry.execute) && !ids.contains(entry.id), qPrintable(entry.id));
            for (const auto& argument : entry.arguments)
                QVERIFY2(!argument.description.trimmed().isEmpty(), qPrintable(entry.id + "." + argument.name));
            ids.insert(entry.id);
            if (!entry.shortcut.isEmpty()) {
                const auto shortcut = entry.shortcut.toString(QKeySequence::PortableText);
                QVERIFY2(!defaults.contains(shortcut), qPrintable(entry.id + " / " + shortcut));
                defaults.insert(shortcut);
            }
            const QKeySequence chosen("Ctrl+Alt+Shift+F24");
            QVERIFY(manager.commands().setShortcut(entry.id, chosen));
            QCOMPARE(manager.commands().find(entry.id)->shortcut, chosen);
            QVERIFY(manager.commands().setShortcut(entry.id, {}));
        }
        QVERIFY(!manager.commands().setShortcut("missing.command", QKeySequence("Ctrl+F24")));
        QVERIFY(!manager.commands().add(Command(catalog.first())));
        QCOMPARE(manager.commands().commands().size(), catalog.size());
    }

    void runsOnlyWithArgumentsThatFit_data()
    {
        QTest::addColumn<QVariantMap>("args");
        QTest::addColumn<bool>("runs");
        const QVariantMap needed{{"name", "a"}};
        const auto with = [needed](const QString& name, const QVariant& value) { auto args = needed; args.insert(name, value); return args; };
        QTest::newRow("needed one") << needed << true;
        QTest::newRow("without it") << QVariantMap{} << false;
        QTest::newRow("number for text") << QVariantMap{{"name", 42}} << false;
        QTest::newRow("whole") << with("count", 3) << true;
        QTest::newRow("whole, written as JSON") << with("count", 3.0) << true;
        QTest::newRow("not whole") << with("count", 3.5) << false;
        QTest::newRow("too big") << with("count", 1e12) << false;
        QTest::newRow("text for a whole one") << with("count", "3") << false;
        QTest::newRow("true for a whole one") << with("count", true) << false;
        QTest::newRow("number") << with("ratio", 0.5) << true;
        QTest::newRow("yes") << with("on", true) << true;
        QTest::newRow("number for yes") << with("on", 1) << false;
        QTest::newRow("id") << with("tab", QUuid::createUuid()) << true;
        QTest::newRow("id as text") << with("tab", "files") << true;
        QTest::newRow("list") << with("tabs", QVariantList{1}) << true;
        QTest::newRow("text for a list") << with("tabs", "1") << false;
        QTest::newRow("one of its values") << with("side", "top") << true;
        QTest::newRow("another value") << with("side", "middle") << false;
    }
    void runsOnlyWithArgumentsThatFit()
    {
        QFETCH(QVariantMap, args);
        QFETCH(bool, runs);
        using Type = CommandArgument::Type;
        CommandRegistry registry;
        int ran = 0;
        QVERIFY(registry.add({.id = "test", .execute = [&ran](const CommandContext&) { ++ran; return true; },
                              .arguments = {{"name", Type::Text, {}, {}, true}, {"count", Type::Integer}, {"ratio", Type::Number},
                                            {"on", Type::Boolean}, {"tab", Type::Id}, {"tabs", Type::List},
                                            {"side", Type::Text, {}, {"top", "bottom"}}}}));
        CommandContext context;
        context.args = args;
        QCOMPARE(registry.execute("test", context), runs);
        QCOMPARE(ran, runs ? 1 : 0);
    }

    void addRefusesEmptyOrRepeatedArgumentNames()
    {
        CommandRegistry registry;
        auto make = [](const QString& id, QVector<CommandArgument> arguments) {
            Command entry = command(id);
            entry.arguments = std::move(arguments);
            return entry;
        };
        QVERIFY(!registry.add(make(QStringLiteral("bad.empty"), {{QString(), CommandArgument::Type::Text, QStringLiteral("Missing name.")}})));
        QVERIFY(!registry.add(make(QStringLiteral("bad.blank"), {{QStringLiteral("  "), CommandArgument::Type::Text, QStringLiteral("Blank name.")}})));
        QVERIFY(!registry.add(make(QStringLiteral("bad.duplicate"),
            {{QStringLiteral("mode"), CommandArgument::Type::Text, QStringLiteral("First.")},
             {QStringLiteral("mode"), CommandArgument::Type::Text, QStringLiteral("Second.")}})));
        QVERIFY(!registry.find(QStringLiteral("bad.empty")));
        QVERIFY(!registry.find(QStringLiteral("bad.blank")));
        QVERIFY(!registry.find(QStringLiteral("bad.duplicate")));

        QVERIFY(registry.add(make(QStringLiteral("good.args"),
            {{QStringLiteral("mode"), CommandArgument::Type::Text, QStringLiteral("Mode.")},
             {QStringLiteral("count"), CommandArgument::Type::Integer, QStringLiteral("Count.")}})));
        const auto* stored = registry.find(QStringLiteral("good.args"));
        QVERIFY(stored);
        QCOMPARE(stored->arguments.size(), 2);
    }

    void aCommandGetsItsArgumentsAndRunsOnlyWhenEnabled()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {"Context", "test", {}});
        QVector<CommandContext> calls;
        auto own = command("test.host", [&](const CommandContext& context) { calls.append(context); return true; });
        own.enabled = [](const CommandContext& context) { return context.args.value("allowed").toBool(); };
        QVERIFY(manager.commands().add(own));
        QVERIFY(!manager.execute("test.host", {{"allowed", false}}, window));
        QVERIFY(!manager.execute("test.missing", {}, window));
        QCOMPARE(calls.size(), 0);
        QVERIFY(manager.execute("test.host", {{"allowed", true}, {"value", 42}}, window));
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first().window, window);
        QCOMPARE(calls.first().tab, tab);
        QCOMPARE(calls.first().pane, manager.model().tab(tab)->activePane);
        QCOMPARE(calls.first().args.value("value").toInt(), 42);
    }

    void aCommandThatSaysWhyItDidNothingIsNotTalkedOver()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        QVERIFY(manager.commands().add(command("test.silent", [](const CommandContext&) { return false; })));
        QVERIFY(manager.commands().add(command("test.explains", [&](const CommandContext& context) {
            manager.setStatus(context.window, "No snippet has this name");
            return false;
        })));
        QSignalSpy failure(&manager, &WindowManager::commandFailed);
        QVERIFY(!manager.execute("test.explains", {}, window));
        QCOMPARE(failure.size(), 0);
        QVERIFY(!manager.execute("test.silent", {}, window));
        QCOMPARE(failure.size(), 1);
    }

    // A tab named in the arguments is the only one a command may act on.
    void anUnknownTabArgumentDoesNotFallBackToTheActiveTab()
    {
        WindowManager manager;
        const auto source = manager.createWindow(), target = manager.createWindow();
        manager.addTab(source, {"Retained", "test", {}});
        const auto before = manager.model().toJson();
        QSignalSpy failure(&manager, &WindowManager::commandFailed);
        QVERIFY(!manager.execute("workspace.moveTabToEdge",
            {{"tab", QUuid::createUuid()}, {"targetWindow", target}, {"edge", int(Edge::Left)}}, source));
        QCOMPARE(failure.count(), 1);
        QCOMPARE(manager.model().toJson(), before);
    }

    // A captured context runs only while its window, group, tab and pane
    // still belong together, also after the command's own state query.
    void staleContextsRunNothing()
    {
        auto manager = std::make_unique<WindowManager>();
        const auto window = manager->createWindow();
        manager->addTab(window, {"Original", "test", {}});
        const auto target = manager->context(window);
        int executions = 0;
        QVERIFY(manager->commands().add(command("test.context", [&](const CommandContext&) { ++executions; return true; })));
        auto invalid = target; invalid.pane = QUuid::createUuid(); QVERIFY(!manager->executeInContext("test.context", invalid));
        invalid = target; invalid.window = manager->createWindow(); QVERIFY(!manager->executeInContext("test.context", invalid));
        invalid.group = GroupId{}; QVERIFY(!manager->executeInContext("test.context", invalid)); QCOMPARE(executions, 0);
        QVERIFY(manager->executeInContext("test.context", target)); QCOMPARE(executions, 1);
        auto destroying = command("test.destroy", [&](const CommandContext&) { ++executions; return true; });
        destroying.enabled = [&](const CommandContext&) { manager.reset(); return true; };
        QVERIFY(manager->commands().add(destroying));
        auto* raw = manager.get(); QVERIFY(!raw->executeInContext("test.destroy", target));
        QVERIFY(!manager); QCOMPARE(executions, 1);
    }

    void aCommandMayRemoveItself()
    {
        CommandRegistry registry;
        int changes = 0, bindings = 0, calls = 0;
        registry.setCatalogChangedHandler([&] { ++changes; });
        registry.setBindingsChangedHandler([&] { ++bindings; });
        QVERIFY(registry.add(command("test.remove", [&](const CommandContext&) { ++calls; return registry.remove("test.remove"); })));
        QCOMPARE(changes, 1);
        QVERIFY(registry.execute("test.remove", {}));
        QCOMPARE(calls, 1); QCOMPARE(changes, 2);
        QVERIFY(!registry.find("test.remove") && !registry.execute("test.remove", {}) && !registry.remove("test.remove"));
        // The built-in sequence command stays.
        QVERIFY(!registry.remove("runCommands")); QVERIFY(registry.find("runCommands"));
        QCOMPARE(changes, 2); QCOMPARE(bindings, 0);
        QVERIFY(registry.add(command("test.title", [](const CommandContext&) { return true; })));
        QVERIFY(registry.setTitle("test.title", "New") && registry.setTitle("test.title", "New"));
        QCOMPARE(registry.find("test.title")->title, QString("New"));
        QCOMPARE(changes, 4);
        QVERIFY(!registry.setTitle("missing", "New"));
    }

    void aCatalogObserverMayDestroyTheRegistry()
    {
        auto registry = std::make_unique<CommandRegistry>();
        registry->setCatalogChangedHandler([&] { registry.reset(); });
        QVERIFY(!registry->add(command("test.owner"))); QVERIFY(!registry);
        registry = std::make_unique<CommandRegistry>();
        QVERIFY(registry->add(command("test.owner")));
        registry->setCatalogChangedHandler([&] { registry.reset(); });
        QVERIFY(!registry->remove("test.owner")); QVERIFY(!registry);
    }

    // Several bindings change together, seen once and complete, or not.
    void bindingsChangeAsABatch()
    {
        CommandRegistry registry;
        QVERIFY(registry.add(command("one", [](const CommandContext&) { return true; }, QKeySequence("Ctrl+1"))));
        QVERIFY(registry.add(command("two", [](const CommandContext&) { return true; }, QKeySequence("Ctrl+2"))));
        int notifications = 0;
        bool complete = false;
        registry.setBindingsChangedHandler([&] {
            ++notifications;
            complete = registry.bindings("one")[0].sequence == QKeySequence("Ctrl+3")
                && registry.bindings("two")[0].sequence == QKeySequence("Ctrl+4");
        });
        QVERIFY(!registry.setBindingsBatch({{"one", {{QKeySequence("Ctrl+3"), {}}}}, {"two", {{QKeySequence("Ctrl"), {}}}}}));
        QCOMPARE(notifications, 0); QCOMPARE(registry.bindings("one")[0].sequence, QKeySequence("Ctrl+1"));
        QVERIFY(registry.setBindingsBatch({{"one", {{QKeySequence("Ctrl+3"), {}}}}, {"two", {{QKeySequence("Ctrl+4"), {}}}}}));
        QCOMPARE(notifications, 1); QVERIFY(complete);
    }

    void aCommandMayDestroyItsManager()
    {
        auto manager = std::make_unique<WindowManager>();
        const auto window = manager->createWindow();
        QVERIFY(manager->commands().add(command("test.destroy", [&](const CommandContext&) { manager.reset(); return false; })));
        auto* raw = manager.get();
        QVERIFY(!raw->execute("test.destroy", {}, window)); QVERIFY(!manager);
    }

    void defaultBindingsComeBack()
    {
        CommandRegistry registry;
        const auto nothing = [](const CommandContext&) { return true; };
        QVERIFY(registry.add(command("one", nothing, QKeySequence("Ctrl+1"))));
        QVERIFY(registry.add(command("two", nothing, QKeySequence("Ctrl+2"))));
        QVERIFY(registry.setBindings("one", {}));
        QCOMPARE(registry.defaultBindings("one"), (QVector<CommandBinding>{{QKeySequence("Ctrl+1"), {}}}));
        QVERIFY(registry.restoreDefaultBindings());
        QCOMPARE(registry.bindings("one"), registry.defaultBindings("one"));

        // What a host's scripts leave behind is the default from then on.
        QVERIFY(registry.setBindings("one", {{QKeySequence("Ctrl+3"), {}}}));
        registry.captureDefaultBindings();
        QVERIFY(registry.setBindings("one", {}));
        QVERIFY(registry.remove("two"));
        QVERIFY(registry.defaultBindings("two").isEmpty());
        QVERIFY(registry.restoreDefaultBindings());
        QCOMPARE(registry.bindings("one").first().sequence, QKeySequence("Ctrl+3"));
    }

    void conditionsAreCheckedAndStoredInOneSpelling()
    {
        CommandRegistry registry;
        for (const auto& id : {QStringLiteral("one"), QStringLiteral("two")})
            QVERIFY(registry.add({id, id, "Test", {}, {}, [](const CommandContext&) { return true; }}));
        const QKeySequence key("Ctrl+K");
        QVERIFY(!registry.setBindingsBatch({{"one", {{key}}}, {"two", {{key, {}, "a &&"}}}}));
        QVERIFY(registry.bindings("one").isEmpty());
        QString error;
        QVERIFY(!normalizedWhen("a &&", &error));
        QVERIFY(!error.isEmpty());
        // The same keys under another condition are another binding; the same
        // condition written differently is not.
        QVERIFY(registry.setBindings("one", {{key, {}, "a&&b"}, {key, {}, " (a) &&  b"}, {key, {}, "c"}}));
        QCOMPARE(registry.bindings("one").size(), 2);
        QCOMPARE(registry.bindings("one").first().when, QString("a && b"));
        QVERIFY(!registry.setBindings("one", {{key, {}, "a"}, {key, {{"n", 1}}, "a"}}));
    }

    void findSurvivesRemovalInTheMiddle()
    {
        CommandRegistry registry;
        const auto add = [&registry](const QString& id) {
            return registry.add({id, id, "Test", {}, {}, [](const CommandContext&) { return true; }});
        };
        QVERIFY(add(QStringLiteral("custom.a")));
        QVERIFY(add(QStringLiteral("custom.b")));
        QVERIFY(add(QStringLiteral("custom.c")));
        QVERIFY(registry.remove(QStringLiteral("custom.b")));

        const auto* command = registry.find(QStringLiteral("custom.c"));
        QVERIFY(command);
        QCOMPARE(command->id, QStringLiteral("custom.c"));
        QCOMPARE(command->title, QStringLiteral("custom.c"));
        QVERIFY(!registry.find(QStringLiteral("custom.b")));

        QStringList ids;
        for (const auto& entry : registry.commands()) ids.append(entry.id);
        QCOMPARE(ids, (QStringList{QStringLiteral("runCommands"), QStringLiteral("custom.a"),
                                   QStringLiteral("custom.c")}));
    }

    void multipleBindingsRetainArgumentsAndPrimaryCompatibility()
    {
        CommandRegistry registry;
        QVariantMap received;
        QVERIFY(registry.add({"host", "Host", "Test", QKeySequence("Ctrl+Q"), {},
                              [&](const CommandContext& context) { received = context.args; return true; }}));
        QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{{QKeySequence("Ctrl+Q"), {}}}));
        QVERIFY(registry.addBinding("host", {QKeySequence("Ctrl+K, A, 1"), {{"mode", "second"}}}));
        QCOMPARE(registry.bindings("host").size(), 2);
        QCOMPARE(registry.find("host")->shortcut, QKeySequence("Ctrl+Q"));
        QVERIFY(registry.removeBinding("host", 0));
        QCOMPARE(registry.find("host")->shortcut, QKeySequence("Ctrl+K, A, 1"));
        CommandContext context;
        context.args = registry.bindings("host").first().args;
        QVERIFY(registry.execute("host", context));
        QCOMPARE(received, (QVariantMap{{"mode", "second"}}));
        QVERIFY(registry.setShortcut("host", QKeySequence("Ctrl+W")));
        QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{{QKeySequence("Ctrl+W"), {}}}));
        QVERIFY(registry.setShortcut("host", {}));
        QVERIFY(registry.bindings("host").isEmpty());
        QVERIFY(registry.find("host")->shortcut.isEmpty());
    }

    void bindingValidationIsAtomicAndNotifiesOnlyChanges()
    {
        CommandRegistry registry;
        QVERIFY(registry.add({"host", "Host", "Test", {}, {}, [](const CommandContext&) { return true; }}));
        int changes = 0;
        registry.setBindingsChangedHandler([&] { ++changes; });
        const CommandBinding binding{QKeySequence("Ctrl+K, 2"), {{"number", 2}}};
        QVERIFY(registry.setBindings("host", {binding, binding}));
        QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{binding}));
        QCOMPARE(changes, 1);
        QVERIFY(registry.setBindings("host", {binding}));
        QCOMPARE(changes, 1);
        QVERIFY(!registry.addBinding("host", {binding.sequence, {{"number", 3}}}));
        QVERIFY(!registry.addBinding("host", {{}, {}}));
        QVERIFY(!registry.setBindings("missing", {binding}));
        QVERIFY(!registry.removeBinding("host", 1));
        QCOMPARE(registry.bindings("host"), (QVector<CommandBinding>{binding}));
        QCOMPARE(changes, 1);
    }

    void bindingSignalsCanDestroyTheManager()
    {
        auto manager = std::make_unique<WindowManager>();
        QPointer<WindowManager> guarded(manager.get());
        connect(manager.get(), &WindowManager::commandsChanged, this, [&] { manager.reset(); });
        QVERIFY(!manager->commands().setShortcut("runCommands", QKeySequence("Ctrl+Alt+7")));
        QVERIFY(!guarded);
    }

    void callbacksCanMutateOrDestroyTheRegistry()
    {
        auto registry = std::make_unique<CommandRegistry>();
        QVERIFY(registry->add({"grow", "Grow", "Test", {}, [&](const CommandContext&) {
            for (int i = 0; i < 100; ++i) registry->add({QString::number(i), "Added", "Test", {}, {}, [](const CommandContext&) { return true; }});
            return true;
        }, [](const CommandContext&) { return true; }}));
        QVERIFY(registry->execute("grow", {}));
        QVERIFY(registry->add({"destroy", "Destroy", "Test", {}, [&](const CommandContext&) { registry.reset(); return true; },
                              [](const CommandContext&) { QTest::qFail("Execution after registry destruction", __FILE__, __LINE__); return true; }}));
        QVERIFY(!registry->execute("destroy", {})); QVERIFY(!registry);
        registry = std::make_unique<CommandRegistry>();
        QVERIFY(registry->add({"destroy", "Destroy", "Test", {}, {}, [&](const CommandContext&) { registry.reset(); return true; }}));
        QVERIFY(!registry->execute("destroy", {})); QVERIFY(!registry);
    }

    void capturedContextIsRecheckedAfterEnabledCallbacks()
    {
        WindowManager manager;
        const auto fixture = createFixture(manager);
        const auto captured = manager.context(fixture.window);
        const auto remaining = manager.addTab(fixture.window, {"Remaining", "test.editor", {}});
        int executions = 0;
        int closedTargets = 0;
        QVERIFY(manager.commands().add({"host.closeDuringValidation", "Close during validation", "Test", {},
            [&](const CommandContext& target) {
                // Closing refreshes menus, which may query this predicate again
                // for another active tab. Mutate only the captured target once.
                if (target.tab == captured.tab && closedTargets == 0) {
                    ++closedTargets;
                    return manager.closeTab(target.tab);
                }
                return true;
            },
            [&](const CommandContext&) { ++executions; return true; }}));
        QVERIFY(!manager.executeInContext("host.closeDuringValidation", captured));
        QCOMPARE(executions, 0);
        QCOMPARE(closedTargets, 1);
        QVERIFY(!manager.model().tab(fixture.tab));
        QVERIFY(manager.model().tab(remaining));
    }

    void directTabCommandsKeepTheirOwnContextContract()
    {
        WindowManager manager;
        const auto fixture = createFixture(manager);
        auto selected = manager.context(fixture.window);
        const auto other = manager.addTab(fixture.window, {"Other", "test.editor", {}});
        selected.tab = other;
        int executions = 0;
        TabId target;
        QVERIFY(manager.commands().add({"host.tabOnly", "Tab only", "Test", {},
            [&](const CommandContext& context) { return manager.model().tab(context.tab) != nullptr; },
            [&](const CommandContext& context) { target = context.tab; ++executions; return true; }}));
        QVERIFY(manager.commands().execute("host.tabOnly", selected));
        QCOMPARE(target, other);
        QCOMPARE(executions, 1);
        // An old pane from another tab is invalid for captured UI execution even
        // though this direct, tab-scoped command deliberately does not use it.
        QVERIFY(!manager.executeInContext("host.tabOnly", selected));
        QCOMPARE(executions, 1);
    }

    void compositeCommandsRetainTargetsAndUseIndividualArguments()
    {
        CommandRegistry registry;
        CommandContext original{QUuid::createUuid(), QUuid::createUuid(), QUuid::createUuid(), QUuid::createUuid(), {}};
        QVector<CommandContext> received;
        for (const auto& id : {QStringLiteral("one"), QStringLiteral("two")})
            QVERIFY(registry.add({id, id, "Test", {}, {}, [&](const CommandContext& context) { received.append(context); return true; }}));
        original.args = batch({"one", step("runCommands", batch({step("two", {{"value", 42}})}))});
        QVERIFY(registry.execute("runCommands", original));
        QCOMPARE(received.size(), 2);
        for (const auto& context : received) {
            QCOMPARE(context.window, original.window); QCOMPARE(context.group, original.group);
            QCOMPARE(context.tab, original.tab); QCOMPARE(context.pane, original.pane);
        }
        QVERIFY(received[0].args.isEmpty());
        QCOMPARE(received[1].args, (QVariantMap{{"value", 42}}));
    }

    void malformedCompositeDescriptionsHaveNoSideEffects()
    {
        CommandRegistry registry;
        int calls = 0;
        QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { ++calls; return true; }}));
        for (const auto& args : {QVariantMap{}, batch({}), QVariantMap{{"commands", "one"}},
                                batch({"one", 42}), batch({"one", QVariantMap{{"command", "one"}, {"args", 42}}}),
                                batch({"one", QVariantMap{{"command", 42}}}), batch({"one", ""})}) {
            CommandContext context; context.args = args;
            QVERIFY(!registry.execute("runCommands", context));
            QCOMPARE(calls, 0);
        }
    }

    void compositeFailureAndDisabledCommandsStopTheSequence()
    {
        CommandRegistry registry;
        QStringList seen;
        QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { seen << "one"; return true; }}));
        QVERIFY(registry.add({"fail", "Fail", "Test", {}, {}, [&](const CommandContext&) { seen << "fail"; return false; }}));
        QVERIFY(registry.add({"disabled", "Disabled", "Test", {}, [](const CommandContext&) { return false; },
                              [&](const CommandContext&) { seen << "disabled"; return true; }}));
        for (const auto& middle : {QStringLiteral("fail"), QStringLiteral("disabled"), QStringLiteral("missing")}) {
            seen.clear(); CommandContext context; context.args = batch({"one", middle, "one"});
            QVERIFY(!registry.execute("runCommands", context));
            QCOMPARE(seen, middle == "fail" ? QStringList({"one", "fail"}) : QStringList({"one"}));
        }
    }

    void compositeDepthCapacityAndReentrantCyclesAreBounded()
    {
        CommandRegistry registry;
        int calls = 0;
        QVERIFY(registry.add({"one", "One", "Test", {}, {}, [&](const CommandContext&) { ++calls; return true; }}));
        QVariantMap args = batch({"one"});
        for (int i = 0; i < 17; ++i) args = batch({step("runCommands", args)});
        CommandContext context; context.args = args;
        QVERIFY(!registry.execute("runCommands", context)); QCOMPARE(calls, 0);
        QVariantList bounded;
        for (int i = 0; i < 256; ++i) bounded.append("one");
        context.args = batch(bounded);
        QVERIFY(registry.execute("runCommands", context)); QCOMPARE(calls, 256);
        calls = 0;
        QVariantList oversized;
        for (int i = 0; i < 257; ++i) oversized.append("one");
        context.args = batch(oversized);
        QVERIFY(!registry.execute("runCommands", context)); QCOMPARE(calls, 0);
        QVERIFY(registry.add({"cycle", "Cycle", "Test", {}, {}, [&](const CommandContext& target) {
            ++calls; return registry.execute("cycle", target);
        }}));
        QVERIFY(!registry.execute("cycle", {})); QCOMPARE(calls, 1);
        // Failure unwinds the invocation, so an independent later call still works.
        QVERIFY(registry.execute("one", {})); QCOMPARE(calls, 2);
    }

    void compositeFirstStepRespectsItsCapturedContext()
    {
        WindowManager manager;
        const auto fixture = createFixture(manager);
        auto captured = manager.context(fixture.window);
        const auto other = manager.addTab(fixture.window, {"Other", "test.editor", {}});
        QVector<TabId> received;
        QVERIFY(manager.commands().add({"record", "Record", "Test", {}, {}, [&](const CommandContext& target) {
            received.append(target.tab); return true;
        }}));
        captured.args = batch({"record", "record"});
        QVERIFY(manager.executeInContext("runCommands", captured));
        QCOMPARE(received, (QVector<TabId>{fixture.tab, other}));
    }

    void compositeCommandsAbortWhenTheirSourceWindowDisappears()
    {
        WindowManager manager;
        const auto fixture = createFixture(manager), other = createFixture(manager);
        int secondCalls = 0;
        QVERIFY(manager.commands().add({"remove", "Remove", "Test", {}, {}, [&](const CommandContext& target) {
            return manager.requestCloseWindow(target.window);
        }}));
        QVERIFY(manager.commands().add({"second", "Second", "Test", {}, {}, [&](const CommandContext&) { ++secondCalls; return true; }}));
        QVERIFY(!manager.execute("runCommands", batch({"remove", "second"}), fixture.window));
        QCOMPARE(secondCalls, 0); QVERIFY(!manager.model().window(fixture.window));
        QVERIFY(manager.model().window(other.window));
    }

    void compositesCloseTheNewlyFocusedGroup()
    {
        FakeWindowPresenter presenter;
        WindowManager manager;
        manager.setPresenter(&presenter);
        const auto fixture = createFixture(manager);
        const auto group = manager.model().groupForTab(fixture.tab);
        const auto next = manager.addTab(fixture.window, {"Right", "test.editor", {}});
        QVERIFY(!next.isNull());
        QVERIFY(manager.moveTab(next, group, Placement::Right));
        presenter.groups = {{group, QRect(0, 0, 100, 100)}, {manager.model().groupForTab(next), QRect(100, 0, 100, 100)}};
        QVERIFY(manager.activateTab(fixture.tab));
        QVERIFY(manager.execute("runCommands", batch({"workspace.focusGroup.right", "workspace.closeTab"}), fixture.window));
        QVERIFY(manager.model().tab(fixture.tab));
        QVERIFY(!manager.model().tab(next));
        manager.setPresenter(nullptr);
    }

    void splitsOffOtherContent()
    {
        WindowManager manager;
        const auto [window, tab] = createFixture(manager);
        const auto first = manager.model().tab(tab)->activePane;
        const auto content = manager.paneOptions(first).contentType;
        const auto files = manager.splitPane(tab, first, Placement::Right, {"Files", "files", {{"folder", "/"}}});
        QCOMPARE(manager.paneOptions(files).contentType, QString("files"));
        QCOMPARE(manager.paneOptions(files).state.value("folder").toString(), QString("/"));
        QCOMPARE(manager.paneOptions(first).contentType, content);
    }

    void contextKeysDescribeTheTarget()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {"One", "terminal", {}});
        const auto second = manager.addTab(window, {"Two", "files", {}});
        QVERIFY(!manager.splitPane(second, manager.model().tab(second)->activePane, Placement::Right).isNull());
        const auto floating = manager.createWindow(WindowKind::Floating);
        manager.addTab(floating, {"Four", "terminal", {}});

        CommandContext target = manager.context(window);
        auto keys = manager.contextKeys(target);
        QCOMPARE(keys.value("windowKind").toString(), QString("workbench"));
        QCOMPARE(keys.value("groupLocation").toString(), QString("central"));
        QCOMPARE(keys.value("viewMode").toString(), QString("normal"));
        QCOMPARE(keys.value("tabCount").toInt(), 2);
        QCOMPARE(keys.value("paneCount").toInt(), 2);
        QCOMPARE(keys.value("groupCount").toInt(), 1);
        QCOMPARE(keys.value("contentType").toString(), manager.paneOptions(target.pane).contentType);
        QCOMPARE(keys.value("zenMode"), QVariant(false));
        QCOMPARE(keys.value("keybindingSequencePending"), QVariant(false));

        target.tab = first; target.pane = manager.model().tab(first)->activePane;
        keys = manager.contextKeys(target);
        QCOMPARE(keys.value("contentType").toString(), QString("terminal"));
        QCOMPARE(keys.value("paneCount").toInt(), 1);
        QCOMPARE(manager.contextKeys(manager.context(floating)).value("windowKind").toString(), QString("floating"));
        QVERIFY(!manager.contextKeys({}).contains("windowKind"));
    }

    void onlyNamedPlainContextValuesUpToTheLimitAreKept()
    {
        WindowManager manager;
        for (const auto& name : {QString(), QString("1a"), QString("a b"), QString("a\n"), QString("ä"), QString(65, 'a')})
            QVERIFY2(!manager.setContextKey(name, true), qPrintable(name));
        QVERIFY(manager.setContextKey(QString(64, 'a'), true));
        QVERIFY(!manager.setContextKey("map", QVariantMap{}));
        QVERIFY(manager.setContextKey("list", QStringList{"x"}));
        for (int i = 2; i < 256; ++i) QVERIFY(manager.setContextKey(QString("k%1").arg(i), i));
        QVERIFY(!manager.setContextKey("more", 1));
        QVERIFY(manager.setContextKey("k2", 0));
        QVERIFY(manager.setContextKey("k2", {}));
        QVERIFY(!manager.contextKeys({}).contains("k2"));
        QVERIFY(manager.setContextKey("more", 1));
    }
};

WINDOW_SYSTEM_TEST_MAIN(CommandsTest, "commands", Gui)
#include "commands_test.moc"
