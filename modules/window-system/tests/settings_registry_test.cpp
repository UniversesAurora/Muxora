// SPDX-License-Identifier: MIT
// Settings that a host declares: which values they take, whom they tell, and
// that the settings page can change each kind.
#include "settings/setting_description.hpp"
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace window_system;
using Kind = SettingDefinition::Kind;

class SettingsRegistryTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        manager_ = std::make_unique<WindowManager>();
        auto& settings = manager_->settings();
        settings.addCategory({u"host"_s, u"Host"_s});
        const auto add = [&](const QString& id, Kind kind, const QJsonValue& usual, auto... more) {
            SettingDefinition definition{.category = u"host"_s, .id = id, .title = id, .kind = kind, .defaultValue = usual,
                                         .choices = {{u"One"_s, u"one"_s}, {u"Two"_s, u"two"_s}}, .minimum = 1, .maximum = 10, .decimals = 1};
            (more(definition), ...);
            settings.add(definition);
        };
        add(u"toggle"_s, Kind::Toggle, false);
        add(u"choice"_s, Kind::Choice, u"one"_s);
        add(u"open"_s, Kind::Choice, u"one"_s, [](SettingDefinition& definition) { definition.otherText = true; });
        add(u"integer"_s, Kind::Integer, 5);
        add(u"real"_s, Kind::Real, 5);
        add(u"text"_s, Kind::Text, QString());
        add(u"strings"_s, Kind::StringList, QJsonArray());
        add(u"json"_s, Kind::Json, QJsonObject());
    }

    void takesOnlyWhatTheSettingCanBe_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<bool>("taken");
        const auto row = [](const char* name, const QString& id, const QJsonValue& value, bool taken) {
            QTest::newRow(name) << id << value << taken;
        };
        row("toggle", u"toggle"_s, true, true);
        row("toggle as text", u"toggle"_s, u"true"_s, false);
        row("choice", u"choice"_s, u"two"_s, true);
        row("another choice", u"choice"_s, u"three"_s, false);
        row("a choice that is not there now", u"open"_s, u"three"_s, true);
        row("integer", u"integer"_s, 10, true);
        row("too large", u"integer"_s, 11, false);
        row("half", u"integer"_s, 5.5, false);
        row("real", u"real"_s, 5.5, true);
        row("too small", u"real"_s, 0.5, false);
        row("number as text", u"real"_s, u"5"_s, false);
        row("text", u"text"_s, u"any"_s, true);
        row("string list", u"strings"_s, QJsonArray{u"first"_s, u"second"_s}, true);
        row("empty string list", u"strings"_s, QJsonArray(), true);
        row("number in string list", u"strings"_s, QJsonArray{u"first"_s, 2}, false);
        row("text for string list", u"strings"_s, u"first"_s, false);
        row("object", u"json"_s, QJsonObject{{u"a"_s, 1}}, true);
        row("array for an object", u"json"_s, QJsonArray{1}, false);
        row("unknown", u"nobody"_s, 1, false);
    }
    void takesOnlyWhatTheSettingCanBe()
    {
        QFETCH(QString, id);
        QFETCH(QJsonValue, value);
        QFETCH(bool, taken);
        auto& settings = manager_->settings();
        const QJsonValue before = settings.find(id) ? settings.value(id) : QJsonValue();
        QCOMPARE(settings.setValue(id, value), taken);
        if (settings.find(id))
            QCOMPARE(settings.value(id), taken ? value : before);
    }

    // As when the user edits the file while the program runs.
    void loadingChangesWhatIsDifferentAndValid()
    {
        auto& settings = manager_->settings();
        QVERIFY(settings.setValue(u"text"_s, u"mine"_s));
        QVERIFY(settings.setValue(u"real"_s, 7));
        QSignalSpy changed(&settings, &SettingsRegistry::changed);
        QStringList whenTold;
        connect(&settings, &SettingsRegistry::changed, this,
                [&] { whenTold << settings.value(u"text"_s).toString() << settings.value(u"choice"_s).toString(); });
        const QStringList invalid = settings.load({{u"choice"_s, u"two"_s}, {u"integer"_s, 5}, {u"real"_s, 99}, {u"someone's"_s, 1}});
        QCOMPARE(invalid, QStringList(u"real"_s));
        QCOMPARE(settings.value(u"real"_s), QJsonValue(7)); // As it was.
        QCOMPARE(settings.value(u"text"_s), QJsonValue(QString())); // Left out.
        QCOMPARE(changed.size(), 1);
        const QStringList ids = changed.first().first().toStringList();
        QCOMPARE(QSet<QString>(ids.begin(), ids.end()), (QSet<QString>{u"choice"_s, u"text"_s}));
        QCOMPARE(whenTold, (QStringList{QString(), u"two"_s}));
    }

    void behaviorApiAndRegistryStayInSync()
    {
        auto& settings = manager_->settings();
        auto behavior = manager_->behavior();
        behavior.revealDelayMs = 3000;
        behavior.closeEmptyWorkbench = true;
        QSignalSpy changed(manager_.get(), &WindowManager::layoutChanged);
        manager_->setBehavior(behavior);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(settings.value("window.revealDelayMs"), QJsonValue(2000));
        QCOMPARE(settings.value("window.closeEmptyWorkbench"), QJsonValue(true));
        QVERIFY(!settings.setValue("window.revealDelayMs", 3000));
        QVERIFY(settings.setValue("window.revealDelayMs", 200));
        QCOMPARE(manager_->behavior().revealDelayMs, 200);
        QCOMPARE(changed.size(), 2);
    }

    void aContentCanHaveItsOwnValue()
    {
        auto& settings = manager_->settings();
        settings.add({.category = u"host"_s, .id = u"size"_s, .title = u"size"_s, .kind = Kind::Integer, .defaultValue = 5,
                      .minimum = 1, .maximum = 10, .perContent = true});
        QCOMPARE(settings.value(u"size"_s, {{u"size"_s, 7}}), QJsonValue(7));
        QCOMPARE(settings.value(u"size"_s, {}), QJsonValue(5));
        const QJsonObject wrong{{u"size"_s, 99}, {u"integer"_s, 7}, {u"someone's"_s, 1}};
        QCOMPARE(settings.value(u"size"_s, wrong), QJsonValue(5));
        QCOMPARE(settings.value(u"integer"_s, wrong), QJsonValue(5)); // The same for all.
        QCOMPARE(settings.invalid(wrong), (QStringList{u"integer"_s, u"size"_s}));
    }

    void theSettingsPageChangesEachKind()
    {
        const auto descriptions = describeSettings(manager_.get(), [] { return WindowId{}; });
        const auto described = [&](const QString& id) {
            return *std::find_if(descriptions.begin(), descriptions.end(), [&](const auto& setting) { return setting.id == id; });
        };
        const auto change = [&](const QString& id, const QVariant& value) {
            const auto setting = described(id);
            return setting.write(value) && setting.read() == value;
        };
        QVERIFY(change(u"toggle"_s, true));
        QVERIFY(change(u"choice"_s, u"two"_s));
        QVERIFY(change(u"integer"_s, 6));
        QVERIFY(change(u"real"_s, 6.5));
        QVERIFY(change(u"text"_s, u"mine"_s));
        const auto strings = described(u"strings"_s);
        QVERIFY(strings.problem(u"[\"first\", \"second\"]"_s).isEmpty());
        QVERIFY(strings.write(u"[\"first\", \"second\"]"_s));
        QCOMPARE(manager_->settings().value(u"strings"_s), QJsonValue(QJsonArray{u"first"_s, u"second"_s}));
        QVERIFY(!strings.problem(u"[1]"_s).isEmpty());
        QVERIFY(!strings.write(u"[1]"_s));
        QCOMPARE(manager_->settings().value(u"strings"_s), QJsonValue(QJsonArray{u"first"_s, u"second"_s}));
        const auto json = described(u"json"_s);
        QVERIFY(json.problem(u"{\"a\": 1}"_s).isEmpty());
        QVERIFY(json.write(u"{\"a\": 1}"_s));
        QCOMPARE(manager_->settings().value(u"json"_s), QJsonValue(QJsonObject{{u"a"_s, 1}}));
        QVERIFY(!json.problem(u"{\"a\": "_s).isEmpty());
        QVERIFY(!json.write(u"{\"a\": "_s));
        QCOMPARE(manager_->settings().value(u"json"_s), QJsonValue(QJsonObject{{u"a"_s, 1}}));
    }

    void unregisteredSettingsKeepTheirValuesUntilDeclaredAgain()
    {
        auto& settings = manager_->settings();
        settings.load({{u"user.early"_s, u"from-file"_s}, {u"user.wrong"_s, 99}});

        settings.add({.category = u"host"_s, .id = u"user.early"_s, .title = u"Early"_s, .kind = Kind::Text, .defaultValue = u"usual"_s});
        QCOMPARE(settings.value(u"user.early"_s), QJsonValue(u"from-file"_s));

        settings.add({.category = u"host"_s, .id = u"user.wrong"_s, .title = u"Wrong"_s, .kind = Kind::Text, .defaultValue = u"usual"_s});
        QCOMPARE(settings.value(u"user.wrong"_s), QJsonValue(u"usual"_s));
        settings.remove(u"user.wrong"_s);
        QVERIFY(!settings.find(u"user.wrong"_s));

        QVERIFY(settings.setValue(u"user.early"_s, u"edited"_s));
        settings.remove(u"user.early"_s);
        QVERIFY(!settings.find(u"user.early"_s));
        QVERIFY(!settings.setValue(u"user.early"_s, u"later"_s));

        settings.add({.category = u"host"_s, .id = u"user.early"_s, .title = u"Early"_s, .kind = Kind::Text, .defaultValue = u"usual"_s});
        QCOMPARE(settings.value(u"user.early"_s), QJsonValue(u"edited"_s));
    }

    void commandsToSkipContentSettingAddsAndRemovesCommands()
    {
        auto& settings = manager_->settings();
        manager_->setCommandsToSkipContent({u"builtIn.keep"_s, u"builtIn.drop"_s});
        QVERIFY(settings.setValue(u"keyboard.commandsToSkipContent"_s, QJsonArray{u"user.added"_s, u"-builtIn.drop"_s}));
        QCOMPARE(manager_->commandsToSkipContent(), (QStringList{u"builtIn.keep"_s, u"user.added"_s}));

        manager_->addCommandsToSkipContent({u"host.keep"_s, u"host.drop"_s});
        QCOMPARE(manager_->commandsToSkipContent(), (QStringList{u"builtIn.keep"_s, u"host.drop"_s, u"host.keep"_s, u"user.added"_s}));

        QVERIFY(settings.setValue(u"keyboard.commandsToSkipContent"_s, QJsonArray{u"-host.drop"_s}));
        QCOMPARE(manager_->commandsToSkipContent(), (QStringList{u"builtIn.drop"_s, u"builtIn.keep"_s, u"host.keep"_s}));
    }

private:
    std::unique_ptr<WindowManager> manager_;
};

WINDOW_SYSTEM_TEST_MAIN(SettingsRegistryTest, "settings-registry", Gui)
#include "settings_registry_test.moc"
