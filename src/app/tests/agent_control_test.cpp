// SPDX-License-Identifier: MIT
// The settings, the program that runs then and what the system starts.
#include "agent_control.hpp"
#include "user_preferences.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QFile>
#include <QJsonValue>
#include <QLocalSocket>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <qt_windows.h>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class AgentControlTest : public QObject {
    Q_OBJECT

private slots:
    // What the user has there is neither seen nor changed.
    void initTestCase()
    {
        HKEY key = nullptr;
        QCOMPARE(RegCreateKeyExW(HKEY_CURRENT_USER, registry_.toStdWString().c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr,
                                 &key, nullptr), ERROR_SUCCESS);
        QCOMPARE(RegOverridePredefKey(HKEY_CURRENT_USER, key), ERROR_SUCCESS);
        RegCloseKey(key);
    }
    void cleanupTestCase()
    {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        QCOMPARE(RegDeleteTreeW(HKEY_CURRENT_USER, registry_.toStdWString().c_str()), ERROR_SUCCESS);
    }
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        pipe_ = u"muxora-test-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
        manager_ = std::make_unique<WindowManager>();
        manager_->settings().addCategory({u"ssh"_s, u"SSH"_s});
        AgentControl::declareSettings(manager_->settings());
        preferences_ = std::make_unique<UserPreferences>(directory_->path());
        preferences_->keep(manager_->settings());
        QVERIFY(setLoginCommand({}));
    }
    void cleanup()
    {
        QProcess::execute(agent_, {u"--quit"_s, u"--pipe-name"_s, pipe_});
        preferences_.reset();
        manager_.reset();
    }

    void runsWhileWanted()
    {
        const auto control = make();
        QVERIFY(!control->agent().enabled);
        QVERIFY(!runs());
        set(u"ssh.agent.enabled"_s, true);
        QTRY_VERIFY(runs());
        QVERIFY(control->agent().enabled);
        QVERIFY(control->agent().program.isEmpty()); // ssh need not start it.
        QVERIFY(loginCommand().contains(u"muxora-agent.exe"_s) && loginCommand().contains(pipe_));

        set(u"ssh.agent.enabled"_s, false);
        QTRY_VERIFY(!runs());
        QCOMPARE(loginCommand(), QString());
    }

    void whatTheSystemStartsWorks()
    {
        set(u"ssh.agent.enabled"_s, true);
        const auto control = make();
        QTRY_VERIFY(runs());
        QCOMPARE(QProcess::execute(agent_, {u"--quit"_s, u"--pipe-name"_s, pipe_}), 0);
        QTRY_VERIFY(!runs());
        QProcess process;
        auto words = QProcess::splitCommand(loginCommand());
        QVERIFY(process.startDetached(words.takeFirst(), words));
        QTRY_VERIFY(runs());
    }

    void sshStartsItWhenNeeded()
    {
        set(u"ssh.agent.start"_s, u"onDemand"_s);
        set(u"ssh.agent.enabled"_s, true);
        const auto control = make();
        const QString command = control->agent().program;
        QVERIFY(!command.isEmpty());
        QCOMPARE(loginCommand(), QString());
        QVERIFY(!runs());
        // As ssh has it run.
        QCOMPARE(QProcess::execute(u"cmd.exe"_s, {u"/c"_s, command + u" --ensure-running"_s}), 0);
        QVERIFY(runs());
    }

    // Another copy of Muxora may have put its own there.
    void leavesWhatOthersStart()
    {
        QVERIFY(setLoginCommand(u"other.exe"_s));
        const auto control = make();
        QCOMPARE(loginCommand(), u"other.exe"_s);
    }

    // Whatever it was started by, and also without Muxora.
    void endsWithTheSetting()
    {
        set(u"ssh.agent.enabled"_s, true);
        auto control = make();
        QTRY_VERIFY(runs());
        control.reset();
        set(u"ssh.agent.enabled"_s, false);
        QTRY_VERIFY(!runs());
        control = make();
        QCOMPARE(loginCommand(), QString());
        QCOMPARE(QProcess::execute(agent_, arguments() + QStringList{u"--ensure-running"_s}), 1);
    }

    void settingsActionShowsStateAndStartsAgent()
    {
        int refreshes = 0;
        connect(&manager_->settings(), &SettingsRegistry::actionsChanged, this, [&refreshes] { ++refreshes; });
        const auto control = make();
        const auto& actions = manager_->settings().actions();
        const auto action = std::ranges::find(actions, u"ssh.agent.status"_s, &SettingAction::id);
        QVERIFY(action != actions.end());
        QVERIFY(!action->enabled());
        QVERIFY(action->description().contains(u"Let other programs use the keys in Muxora"_s));

        set(u"ssh.agent.start"_s, u"onDemand"_s);
        set(u"ssh.agent.enabled"_s, true);
        QVERIFY(!control->running());
        QVERIFY(action->enabled());
        QCOMPARE(action->description(), u"Not running"_s);

        const int beforeStart = refreshes;
        action->run();
        QTRY_VERIFY(control->running());
        QVERIFY(refreshes > beforeStart);
        QCOMPARE(action->description(), u"Running"_s);
        QVERIFY(!action->enabled());

        const int beforeStop = refreshes;
        QCOMPARE(QProcess::execute(agent_, {u"--quit"_s, u"--pipe-name"_s, pipe_}), 0);
        QTRY_VERIFY(!control->running());
        QVERIFY(refreshes > beforeStop);
        QCOMPARE(action->description(), u"Not running"_s);
        QVERIFY(action->enabled());

        set(u"ssh.agent.enabled"_s, false);
        control->turnOn();
        QVERIFY(AgentControl::wanted(manager_->settings()));
        QTRY_VERIFY(control->running());
    }

private:
    std::unique_ptr<AgentControl> make() { return std::make_unique<AgentControl>(*manager_, agent_, arguments(), pipe_); }
    QStringList arguments() const { return {u"--user-directory"_s, directory_->path(), u"--pipe-name"_s, pipe_}; }
    void set(const QString& id, const QJsonValue& value) { QVERIFY(manager_->settings().setValue(id, value)); }
    bool runs() const
    {
        QLocalSocket socket;
        socket.connectToServer(pipe_);
        return socket.waitForConnected(1000);
    }

    const QString agent_ = QString::fromUtf8(MUXORA_AGENT_PATH);
    const QString registry_ = u"Software\\MuxoraTest-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<UserPreferences> preferences_;
    QString pipe_;
};

QTEST_MAIN(AgentControlTest)
#include "agent_control_test.moc"
