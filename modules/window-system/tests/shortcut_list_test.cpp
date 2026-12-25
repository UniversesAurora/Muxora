// SPDX-License-Identifier: MIT
// What a search of the shortcuts finds, and which edits of one are refused
// or commented on.
#include "settings/shortcut_list.hpp"

#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class ShortcutListTest final : public QObject {
    Q_OBJECT
private slots:
    void init();
    void searchFindsRows_data();
    void searchFindsRows();
    void rowsTellWhatWasChanged();
    void ruleTextIsThatOfTheFile();
    void argumentsAreChecked_data();
    void argumentsAreChecked();
    void sharedKeysAreNotedUnderTheSameCondition();
    void aDraftNeedsKeysAndTheBindingItBeganWith();

private:
    // "command shortcut" of every row found.
    QStringList found(const QString& query) const
    {
        QStringList result;
        for (const auto& row : shortcutRows(*registry_, query)) result.append(QStringList{row.command, row.shortcut}.join(QLatin1Char(' ')).trimmed());
        return result;
    }
    ShortcutDraft draft(const char* keys) const
    {
        return {.command = QStringLiteral("draft"), .original = {}, .sequence = QKeySequence(QString::fromLatin1(keys))};
    }
    std::unique_ptr<CommandRegistry> registry_;
};

void ShortcutListTest::init()
{
    registry_ = std::make_unique<CommandRegistry>();
    const auto add = [&](const char* id, const char* title, QVector<CommandBinding> bindings) {
        const bool added = registry_->add({.id = QString::fromLatin1(id), .title = QString::fromLatin1(title), .category = QStringLiteral("tools"),
            .execute = [](const CommandContext&) { return true; }, .bindings = std::move(bindings)});
        Q_ASSERT(added);
    };
    add("split", "Split", {{QKeySequence("Ctrl+K, S")}, {QKeySequence("Ctrl+K, Ctrl+S"), {}, "paneCount > 1", BindingSource::User}});
    add("save", "Save Layout", {{QKeySequence("Ctrl+S")}});
    add("draft", "Draft", {});
}

void ShortcutListTest::searchFindsRows_data()
{
    QTest::addColumn<QString>("query");
    QTest::addColumn<QStringList>("expected");
    const auto native = [](const char* keys) { return QKeySequence(QString::fromLatin1(keys)).toString(QKeySequence::NativeText); };
    const auto s = QStringLiteral("split ") + native("Ctrl+K, S"), ctrlS = QStringLiteral("split ") + native("Ctrl+K, Ctrl+S");
    const auto save = QStringLiteral("save ") + native("Ctrl+S");
    QTest::newRow("words in any order") << QStringLiteral("LAYOUT save") << QStringList{save};
    QTest::newRow("a command without a shortcut") << QStringLiteral("draft") << QStringList{QStringLiteral("draft")};
    QTest::newRow("its first keys") << QLatin1Char('"') + native("Ctrl+K") + QLatin1Char('"') << QStringList{s, ctrlS};
    QTest::newRow("all its keys") << QLatin1Char('"') + native("Ctrl+K, Ctrl+S") + QLatin1Char('"') << QStringList{ctrlS};
    QTest::newRow("keys that begin none") << QLatin1Char('"') + native("Ctrl+Shift+S") + QLatin1Char('"') << QStringList{};
    QTest::newRow("a command") << QStringLiteral("@command:split") << QStringList{s, ctrlS};
    QTest::newRow("a condition") << QStringLiteral("@when:\"paneCount >\"") << QStringList{ctrlS};
    QTest::newRow("a source") << QStringLiteral("@source:default") << QStringList{s, save};
    QTest::newRow("a source and a word") << QStringLiteral("@source:default split") << QStringList{s};
}

void ShortcutListTest::searchFindsRows()
{
    QFETCH(QString, query);
    QFETCH(QStringList, expected);
    auto rows = found(query);
    rows.sort();
    expected.sort();
    QCOMPARE(rows, expected);
}

void ShortcutListTest::rowsTellWhatWasChanged()
{
    QVERIFY(!shortcutRows(*registry_, "@command:save").first().changed);
    QVERIFY(registry_->setBindings("save", {}));
    const auto rows = shortcutRows(*registry_, "@command:save");
    QCOMPARE(rows.size(), 1);
    QVERIFY(rows.first().changed && rows.first().binding < 0);
}

void ShortcutListTest::ruleTextIsThatOfTheFile()
{
    // Outside the macros: moc does not read raw strings within their arguments.
    const QString split = R"({ "key": "ctrl+k ctrl+s", "command": "split", "when": "paneCount > 1" })";
    QCOMPARE(shortcutRuleText("split", registry_->bindings("split").last()), split);
    const CommandBinding binding{QKeySequence("Ctrl+\\"), {{"name", "a \"b\""}}};
    const QString save = R"({ "key": "ctrl+\\", "command": "save", "args": {"name":"a \"b\""} })";
    QCOMPARE(shortcutRuleText("save", binding), save);
}

void ShortcutListTest::argumentsAreChecked_data()
{
    QTest::addColumn<QString>("command");
    QTest::addColumn<QString>("arguments");
    QTest::addColumn<bool>("valid");
    const auto draft = QStringLiteral("draft"), steps = QStringLiteral("runCommands");
    QTest::newRow("none") << draft << QString() << true;
    QTest::newRow("object") << draft << QStringLiteral(R"({"a": 1})") << true;
    QTest::newRow("cut off") << draft << QStringLiteral("{") << false;
    QTest::newRow("array") << draft << QStringLiteral("[]") << false;
    QTest::newRow("steps") << steps << QStringLiteral(R"({"commands": ["save", {"command": "split", "args": {"a": 1}}]})") << true;
    QTest::newRow("no steps") << steps << QString() << false;
    QTest::newRow("sequence among the steps") << steps << QStringLiteral(R"({"commands": [{"command": "runCommands", "args": {"commands": ["save"]}}]})") << true;
    QTest::newRow("sequence without steps") << steps << QStringLiteral(R"({"commands": ["runCommands"]})") << false;
    QTest::newRow("unknown in a sequence") << steps << QStringLiteral(R"({"commands": [{"command": "runCommands", "args": {"commands": ["nothing"]}}]})") << false;
    QTest::newRow("empty steps") << steps << QStringLiteral(R"({"commands": []})") << false;
    QTest::newRow("unknown step") << steps << QStringLiteral(R"({"commands": ["missing.command"]})") << false;
    QTest::newRow("arguments of a step") << steps << QStringLiteral(R"({"commands": [{"command": "save", "args": []}]})") << false;
}

void ShortcutListTest::argumentsAreChecked()
{
    QFETCH(QString, command);
    QFETCH(QString, arguments);
    QFETCH(bool, valid);
    auto edited = draft("Ctrl+F9");
    edited.command = command;
    edited.arguments = arguments;
    const auto check = checkShortcut(*registry_, edited);
    QCOMPARE(check.binding.has_value(), valid);
    QCOMPARE(check.problem.isEmpty(), valid);
}

void ShortcutListTest::sharedKeysAreNotedUnderTheSameCondition()
{
    auto edited = draft("Ctrl+S");
    QVERIFY(checkShortcut(*registry_, edited).note.contains("Save Layout"));
    QVERIFY(checkShortcut(*registry_, edited).binding);
    edited.when = "paneCount>1";
    QVERIFY(checkShortcut(*registry_, edited).note.isEmpty());

    // These keys would have to wait for the rest of the longer ones.
    QVERIFY(checkShortcut(*registry_, draft("Ctrl+K")).note.contains("Split"));

    // Twice the same for one command says nothing.
    edited = draft("Ctrl+S");
    edited.command = "save";
    QVERIFY(!checkShortcut(*registry_, edited).problem.isEmpty());
}

void ShortcutListTest::aDraftNeedsKeysAndTheBindingItBeganWith()
{
    auto check = checkShortcut(*registry_, draft(""));
    QVERIFY(!check.binding && check.problem.isEmpty());
    auto edited = draft("Ctrl+F9");
    edited.when = "a &&";
    QVERIFY(!checkShortcut(*registry_, edited).problem.isEmpty());

    edited = {.command = "save", .binding = 0, .original = registry_->bindings("save").first(), .sequence = QKeySequence("Ctrl+S")};
    // Accepted without a change it is still the default.
    QCOMPARE(checkShortcut(*registry_, edited).binding->source, BindingSource::Default);
    edited.sequence = QKeySequence("Ctrl+F9");
    QCOMPARE(checkShortcut(*registry_, edited).binding->source, BindingSource::User);
    // Edited back to it, it is the default again.
    QVERIFY(registry_->setBindings("save", {{QKeySequence("Ctrl+S"), {}, {}, BindingSource::User}}));
    QCOMPARE(registry_->bindings("save").first().source, BindingSource::Default);
    QVERIFY(registry_->setBindings("save", {{QKeySequence("Ctrl+F10")}}));
    check = checkShortcut(*registry_, edited);
    QVERIFY(!check.binding && !check.problem.isEmpty());
}

WINDOW_SYSTEM_TEST_MAIN(ShortcutListTest, "shortcut-list", Gui)
#include "shortcut_list_test.moc"
