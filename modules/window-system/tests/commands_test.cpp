// SPDX-License-Identifier: MIT
// The command catalog and running commands, without windows: adding,
// removing and binding commands, what a command is told, and callbacks that
// remove their command, the catalog or the manager.
#include "fake_window_presenter.hpp"

#include <QSet>
#include <QSignalSpy>
#include <QTest>
#include <memory>

using namespace window_system;

namespace {
Command command(const QString& id, std::function<bool(const CommandContext&)> run = [](const CommandContext&) { return true; },
                const QKeySequence& shortcut = {})
{
    return {id, id, QStringLiteral("Test"), shortcut, {}, std::move(run)};
}
} // namespace

class CommandsTest final : public QObject {
    Q_OBJECT
private slots:
    void builtInCommandsCanBeBoundAndTheirDefaultsDoNotCollide()
    {
        WindowManager manager;
        const auto catalog = manager.commands().commands();
        QVERIFY(!catalog.isEmpty());
        QSet<QString> ids, defaults;
        for (const auto& entry : catalog) {
            QVERIFY2(!entry.id.isEmpty() && bool(entry.execute) && !ids.contains(entry.id), qPrintable(entry.id));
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
};

QTEST_MAIN(CommandsTest)
#include "commands_test.moc"
