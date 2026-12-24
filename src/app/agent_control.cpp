#include "agent_control.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QProcess>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto enabled = u"ssh.agent.enabled"_s;
const auto start = u"ssh.agent.start"_s;
const auto atLogin = u"login"_s;
const auto onDemand = u"onDemand"_s;

} // namespace

void AgentControl::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"ssh"_s,
                  .id = enabled,
                  .title = QCoreApplication::translate("Muxora", "Let other programs use the keys in Muxora"),
                  .description = QCoreApplication::translate("Muxora", "For the sessions that other programs can use. A small program in the background, the Muxora SSH agent, signs their logins and tells you each time. The keys stay in Muxora; those with a passphrase cannot be used."),
                  .defaultValue = false});
    settings.add({.category = u"ssh"_s,
                  .id = start,
                  .title = QCoreApplication::translate("Muxora", "Start the Muxora SSH agent"),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = atLogin,
                  .choices = {{QCoreApplication::translate("Muxora", "When you log in to the computer"), atLogin},
                              {QCoreApplication::translate("Muxora", "When ssh needs a key"), onDemand}}});
}

bool AgentControl::wanted(const SettingsRegistry& settings)
{
    return settings.value(enabled).toBool();
}

AgentControl::AgentControl(WindowManager& windows, const QString& program, const QString& userDirectory, const QString& pipe)
    : windows_(windows), program_(program), pipe_(pipe)
{
    if (!userDirectory.isEmpty())
        arguments_ << u"--user-directory"_s << userDirectory;
    if (pipe != agentPipeName())
        arguments_ << u"--pipe-name"_s << pipe;
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(enabled) || ids.contains(start))
            follow(true);
    });
    follow(false);
}

ssh::KeyAgent AgentControl::agent() const
{
    const auto& settings = windows_.settings();
    return {u"//./pipe/"_s + pipe_, wanted(settings), settings.value(start).toString() == onDemand ? commandForSsh() : QString()};
}

QString AgentControl::commandForSsh() const
{
    // Quotes in such a line make the ssh of Windows refuse the configuration.
    QStringList words{pathWithoutSpaces(program_)};
    for (const QString& argument : arguments_)
        words << pathWithoutSpaces(argument);
    return words.contains(QString()) ? QString() : words.join(u' ').replace(u'%', u"%%"_s);
}

void AgentControl::follow(bool now)
{
    QStringList words{QDir::toNativeSeparators(program_)};
    words << arguments_;
    for (QString& word : words) {
        if (word.contains(u' '))
            word = u'"' + word + u'"';
    }
    const QString command = words.join(u' ');
    const bool on = wanted(windows_.settings());
    const bool always = on && windows_.settings().value(start).toString() == atLogin;
    // One of another copy of Muxora is only replaced, not removed.
    const bool ours = loginCommand() == command;
    if (always != ours && !setLoginCommand(always ? command : QString()))
        report(QCoreApplication::translate("Muxora", "Could not change what starts when you log in to the computer."));

    const bool startable = !commandForSsh().isEmpty();
    if (always || (on && !startable))
        run(u"--ensure-running"_s);
    else if (!on && (now || ours))
        run(u"--quit"_s);
    if (on && !always && !startable)
        report(QCoreApplication::translate("Muxora", "ssh cannot start the Muxora SSH agent, as there are spaces in its path. It runs only once Muxora has started."));
    emit changed();
}

void AgentControl::run(const QString& what)
{
    auto* process = new QProcess(this);
    const auto failed = [this, process] {
        report(QCoreApplication::translate("Muxora", "The Muxora SSH agent does not start or stop."));
        process->deleteLater();
    };
    connect(process, &QProcess::errorOccurred, this, [failed](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            failed();
    });
    connect(process, &QProcess::finished, this, [process, failed](int code) { code ? failed() : process->deleteLater(); });
    process->start(program_, arguments_ + QStringList{what});
}

void AgentControl::report(const QString& problem)
{
    windows_.setStatus(windows_.context().window, problem);
}

} // namespace muxora
