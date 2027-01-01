#include "agent_control.hpp"

#include "agent/key_approvals.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QProcess>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto enabled = u"ssh.agent.enabled"_s;
const auto startSetting = u"ssh.agent.start"_s;
const auto statusAction = u"ssh.agent.status"_s;
const auto atLogin = u"login"_s;
const auto onDemand = u"onDemand"_s;

} // namespace

void AgentControl::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"ssh/keys"_s,
                  .id = enabled,
                  .title = QCoreApplication::translate("Muxora", "Let other programs use the keys in Muxora"),
                  .description = QCoreApplication::translate("Muxora", "For the sessions that other programs can use. A small program in the background, the Muxora SSH agent, signs their logins once you allow it. The keys stay in Muxora; those with a passphrase cannot be used."),
                  .defaultValue = false});
    settings.add({.category = u"ssh/keys"_s,
                  .id = startSetting,
                  .title = QCoreApplication::translate("Muxora", "Start the Muxora SSH agent"),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = atLogin,
                  .choices = {{QCoreApplication::translate("Muxora", "When you log in to the computer"), atLogin},
                              {QCoreApplication::translate("Muxora", "When ssh needs a key"), onDemand}}});
    settings.add({.category = u"ssh/keys"_s,
                  .id = KeyApprovals::askSetting,
                  .title = QCoreApplication::translate("Muxora", "Before other programs use a key in Muxora"),
                  .description = QCoreApplication::translate("Muxora", "A program is the terminal or the editor that ssh runs in. A server that uses your keys through agent forwarding is asked about by itself, and only for that connection."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = QString(KeyApprovals::forApplication),
                  .choices = {{QCoreApplication::translate("Muxora", "Ask once for each program and key"), QString(KeyApprovals::forApplication)},
                              {QCoreApplication::translate("Muxora", "Ask once for each key"), QString(KeyApprovals::forKey)},
                              {QCoreApplication::translate("Muxora", "Ask every time"), QString(KeyApprovals::always)},
                              {QCoreApplication::translate("Muxora", "Don't ask, notify me afterwards"), QString(KeyApprovals::never)}}});
    settings.add({.category = u"ssh/keys"_s,
                  .id = KeyApprovals::durationSetting,
                  .title = QCoreApplication::translate("Muxora", "Once allowed, don't ask again"),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = QString(KeyApprovals::untilLock),
                  .choices = {{QCoreApplication::translate("Muxora", "Until the screen is locked"), QString(KeyApprovals::untilLock)},
                              {QCoreApplication::translate("Muxora", "For 8 hours"), QString(KeyApprovals::hours8)},
                              {QCoreApplication::translate("Muxora", "For 24 hours"), QString(KeyApprovals::hours24)},
                              {QCoreApplication::translate("Muxora", "Until you log out or shut down"), QString(KeyApprovals::untilLogout)}}});
}

bool AgentControl::wanted(const SettingsRegistry& settings)
{
    return settings.value(enabled).toBool();
}

AgentControl::AgentControl(WindowManager& windows, const QString& program, const QStringList& arguments, const QString& pipe)
    : windows_(windows), program_(program), arguments_(arguments), pipe_(pipe)
{
    watch_ = watchAgent(pipe_, [this](bool running) {
        running_ = running;
        windows_.settings().refreshActions();
    });
    windows_.settings().addAction({.category = u"ssh/keys"_s,
                                   .id = statusAction,
                                   .title = QCoreApplication::translate("Muxora", "Muxora SSH agent"),
                                   .description = [this] { return statusText(); },
                                   .button = QCoreApplication::translate("Muxora", "Start"),
                                   .run = [this] { start(); },
                                   .enabled = [this] { return wanted(windows_.settings()) && !running_; }});
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(enabled) || ids.contains(startSetting))
            follow();
    });
    follow();
}

AgentControl::~AgentControl()
{
    windows_.settings().removeAction(statusAction);
}

QString AgentControl::statusText() const
{
    if (running_)
        return QCoreApplication::translate("Muxora", "Running");
    if (wanted(windows_.settings()))
        return QCoreApplication::translate("Muxora", "Not running");
    return QCoreApplication::translate("Muxora", "Not running. Turn on “Let other programs use the keys in Muxora” first.");
}

ssh::KeyAgent AgentControl::agent() const
{
    const auto& settings = windows_.settings();
    return {u"//./pipe/"_s + pipe_, wanted(settings), settings.value(startSetting).toString() == onDemand ? commandForSsh() : QString()};
}

QString AgentControl::commandForSsh() const
{
    // Quotes in such a line make the ssh of Windows refuse the configuration.
    QStringList words{pathWithoutSpaces(program_)};
    for (const QString& argument : arguments_)
        words << pathWithoutSpaces(argument);
    return words.contains(QString()) ? QString() : words.join(u' ').replace(u'%', u"%%"_s);
}

void AgentControl::follow()
{
    QStringList words{QDir::toNativeSeparators(program_)};
    words << arguments_;
    for (QString& word : words) {
        if (word.contains(u' '))
            word = u'"' + word + u'"';
    }
    const QString command = words.join(u' ');
    const bool on = wanted(windows_.settings());
    const bool always = on && windows_.settings().value(startSetting).toString() == atLogin;
    // One of another copy of Muxora is only replaced, not removed.
    const bool ours = loginCommand() == command;
    if (always != ours && !setLoginCommand(always ? command : QString()))
        report(QCoreApplication::translate("Muxora", "Could not change what starts when you log in to the computer."));

    const bool startable = !commandForSsh().isEmpty();
    if (always || (on && !startable))
        start();
    if (on && !always && !startable)
        report(QCoreApplication::translate("Muxora", "ssh cannot start the Muxora SSH agent, as there are spaces in its path. It runs only once Muxora has started."));
    emit changed();
}

void AgentControl::turnOn()
{
    windows_.settings().setValue(enabled, true);
    start(); // Now, whenever it starts otherwise. One that runs already stays the only one.
}

void AgentControl::start()
{
    auto* process = new QProcess(this);
    const auto failed = [this, process] {
        if (wanted(windows_.settings())) // Else the user was faster.
            report(QCoreApplication::translate("Muxora", "The Muxora SSH agent does not start."));
        process->deleteLater();
    };
    connect(process, &QProcess::errorOccurred, this, [failed](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            failed();
    });
    connect(process, &QProcess::finished, this, [process, failed](int code) { code ? failed() : process->deleteLater(); });
    process->start(program_, arguments_ + QStringList{u"--ensure-running"_s});
}

void AgentControl::report(const QString& problem)
{
    windows_.setStatus(windows_.context().window, problem);
}

} // namespace muxora
