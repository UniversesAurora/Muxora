#include "config_sync.hpp"

#include "agent_control.hpp"
#include "config_editor.hpp"
#include "sessions/session_catalog.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QPointer>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;
using Use = ssh::ManagedConfigSync::Use;
using Choices = QList<std::pair<ssh::NameClash, ssh::ClashChoice>>;

namespace {

const auto syncing = u"ssh.config.syncAppSessions"_s;
const auto includeField = u"include"_s;
const auto fileField = u"file"_s;
const auto allField = u"all"_s;

QString fieldFor(const ssh::ManagedConflict& conflict)
{
    return conflict.id + u' ' + conflict.key;
}

QString shown(const QJsonValue& value)
{
    if (value.isUndefined())
        return QCoreApplication::translate("Muxora", "nothing");
    if (!value.isArray())
        return value.toString();
    QStringList lines;
    for (const QJsonValue line : value.toArray())
        lines << line.toString();
    return lines.join(u", "_s);
}

} // namespace

void ConfigSync::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"ssh/config"_s,
                  .id = syncing,
                  .title = QCoreApplication::translate("Muxora", "Let other programs use the sessions"),
                  .description = QCoreApplication::translate("Muxora", "Writes them to ~/.ssh/muxora/config, so that ssh, scp, git or VS Code know them by their name. What is changed there comes back to Muxora. Passwords are never written."),
                  .defaultValue = false});
}

bool ConfigSync::wanted(const SettingsRegistry& settings)
{
    return settings.value(syncing).toBool();
}

ConfigSync::ConfigSync(WindowManager& windows, SessionCatalog& catalog, const AgentControl& agent, const QString& backupDirectory)
    : windows_(windows), catalog_(catalog), agent_(agent), backups_(backupDirectory)
{
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(syncing)) // Later, as a dialog may have just changed it.
            QMetaObject::invokeMethod(this, &ConfigSync::follow, Qt::QueuedConnection);
    });
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this] {
        if (sync_)
            sync_->setOptions(syncOptions());
    });
    connect(&agent_, &AgentControl::changed, this, [this] {
        if (sync_)
            sync_->setAgent(agent_.agent());
    });
    QMetaObject::invokeMethod(this, &ConfigSync::follow, Qt::QueuedConnection); // Once there is a window.
}

ssh::WriteOptions ConfigSync::options() const
{
    return ConfigEditor::options(windows_.settings(), backups_);
}

ssh::WriteOptions ConfigSync::syncOptions() const
{
    auto result = options();
    result.now = {}; // The time of each write.
    return result;
}

void ConfigSync::set(bool wanted)
{
    QString error;
    if (!windows_.settings().setValue(syncing, wanted, &error))
        report(error);
}

void ConfigSync::report(const QString& problem)
{
    windows_.setStatus(windows_.context().window, problem);
}

void ConfigSync::open(DialogRequest request, const std::function<void()>& cancelled)
{
    // Accepting one dialog may open the next before the first has finished.
    const auto id = std::make_shared<quint64>();
    const auto accepted = std::make_shared<bool>();
    request.accepted = [accept = std::move(request.accepted), accepted](const QVariantMap& values) {
        *accepted = true;
        accept(values);
    };
    request.finished = [self = QPointer(this), id, accepted, cancelled] {
        if (!self)
            return;
        if (self->dialog_ == *id)
            self->dialog_ = 0;
        if (!*accepted && cancelled)
            cancelled();
        QMetaObject::invokeMethod(self, &ConfigSync::follow, Qt::QueuedConnection);
    };
    askedWhen_ = wanted(windows_.settings());
    dialog_ = *id = windows_.openDialog(windows_.context().window, std::move(request));
}

void ConfigSync::follow()
{
    if (dialog_) {
        // Whether to start or stop is no question any more when the setting
        // was changed elsewhere. Conflicts have to be settled in any case.
        if (!sync_ && wanted(windows_.settings()) != askedWhen_)
            windows_.closeDialog(dialog_);
        return; // Again once it has closed.
    }
    const bool active = ssh::isManaged(catalog_.managedConfigFile());
    if (!wanted(windows_.settings())) {
        sync_.reset(); // Nothing is written while the user is asked.
        if (active)
            askHowToStop();
    } else if (!active && !sync_) {
        askToStart();
    } else if (!sync_) {
        start();
    } else if (!sync_->conflicts().isEmpty()) {
        askAboutConflicts();
    }
}

void ConfigSync::start()
{
    sync_ = std::make_unique<ssh::ManagedConfigSync>(catalog_.sessions(), catalog_.keys().vault(), catalog_.hosts(),
                                                    catalog_.managedConfigFile(), agent_.agent(), syncOptions());
    connect(sync_.get(), &ssh::ManagedConfigSync::failed, this, &ConfigSync::report);
    connect(sync_.get(), &ssh::ManagedConfigSync::synced, this, &ConfigSync::include);
    connect(sync_.get(), &ssh::ManagedConfigSync::conflictsChanged, this, [this] {
        // What was chosen was meant for the values that were shown.
        for (const auto& conflict : std::exchange(shown_, sync_->conflicts())) {
            if (!shown_.contains(conflict))
                picked_.remove(fieldFor(conflict));
        }
        if (dialog_)
            windows_.closeDialog(dialog_); // It is opened again with what there is now.
        else
            follow();
    });
    sync_->sync();
}

// Not before: ssh gives up on all of its configuration when it includes
// something wrong.
void ConfigSync::include()
{
    if (!std::exchange(includes_, false))
        return;
    const QString path = catalog_.managedConfigFile(), config = catalog_.configFile();
    if (const QString error = ssh::include(path, config, options()); !error.isEmpty())
        report(error + u' ' + QCoreApplication::translate("Muxora", "Other programs only know the sessions once this line is in it: %1")
                                  .arg(u"Include muxora/config"_s));
}

void ConfigSync::askToStart()
{
    const auto clashes = ssh::nameClashes(catalog_.sessions(), catalog_.hosts());
    const bool included = ssh::isIncluded(catalog_.managedConfigFile(), catalog_.configFile());
    const bool canInclude = !ssh::protectedFile(ssh::Documents::read(catalog_.configFile()), catalog_.configFile(), options().protectedFiles);
    if (clashes.isEmpty() && included) {
        begin({}, false);
        return;
    }
    DialogRequest request;
    request.name = u"StartSyncDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Let other programs use the sessions?");
    const QString file = QDir::toNativeSeparators(catalog_.managedConfigFile());
    request.text = QCoreApplication::translate("Muxora", "They are written to %1 and kept the same on both sides.").arg(file);
    if (!clashes.isEmpty())
        request.text += u"\n\n"_s + QCoreApplication::translate("Muxora", "Your configuration already has hosts with the names of some sessions.");
    using enum ssh::ClashChoice;
    for (const auto& clash : clashes) {
        request.fields << DialogField{.id = clash.session, .label = clash.alias, .kind = DialogField::Kind::Choice, .value = int(Rename),
                                      .choices = {{QCoreApplication::translate("Muxora", "Give the session another name there"), int(Rename)},
                                                  {QCoreApplication::translate("Muxora", "Leave the session out"), int(LeaveOut)},
                                                  {QCoreApplication::translate("Muxora", "Use the session instead of the host"), int(HideHost)}}};
    }
    if (!included && !canInclude)
        request.text += u"\n\n"_s + QCoreApplication::translate("Muxora", "Muxora does not write to ~/.ssh/config, as the settings say. Add “Include muxora/config” at the top yourself, so that they are found.");
    if (!included && canInclude)
        request.fields << DialogField{includeField, QCoreApplication::translate("Muxora", "Add “Include muxora/config” at the top of ~/.ssh/config, so that they are found"),
                                      DialogField::Kind::Check, true};
    request.minimumSize = QSize(480, 0);
    request.accepted = [self = QPointer(this), clashes](const QVariantMap& values) {
        if (!self)
            return;
        Choices choices;
        for (const auto& clash : clashes)
            choices << std::pair(clash, ssh::ClashChoice(values.value(clash.session).toInt()));
        const bool include = values.value(includeField).toBool();
        const bool hides = std::ranges::any_of(choices, [](const auto& choice) { return choice.second == HideHost; });
        hides ? self->askToHideHosts(choices, include) : self->begin(choices, include);
    };
    open(std::move(request), [this] { set(false); });
}

void ConfigSync::askToHideHosts(const Choices& choices, bool include)
{
    QStringList hidden;
    for (const auto& [clash, choice] : choices) {
        if (choice == ssh::ClashChoice::HideHost)
            hidden << clash.alias;
    }
    DialogRequest request;
    request.name = u"HideHostsDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Use the sessions instead of your hosts?");
    request.text = QCoreApplication::translate("Muxora", "ssh and others will then connect to the session, not to your own host, for: %1").arg(hidden.join(u", "_s));
    request.accepted = [self = QPointer(this), choices, include](const QVariantMap&) {
        if (self)
            self->begin(choices, include);
    };
    open(std::move(request), [this] { set(false); });
}

void ConfigSync::begin(const Choices& choices, bool include)
{
    QString error;
    for (const auto& [clash, choice] : choices) {
        if (!ssh::settle(catalog_.sessions(), clash, choice, &error)) {
            report(error);
            set(false);
            return;
        }
    }
    includes_ = include;
    start();
}

void ConfigSync::askHowToStop()
{
    DialogRequest request;
    request.name = u"StopSyncDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "What about the file with the sessions?");
    const QString file = QDir::toNativeSeparators(catalog_.managedConfigFile());
    request.text = QCoreApplication::translate("Muxora", "Other programs know the sessions from %1. The sessions in Muxora stay in any case.").arg(file);
    if (const QStringList hosts = ssh::Documents::read(catalog_.managedConfigFile()).aliases; !hosts.isEmpty())
        request.text += u"\n\n"_s + QCoreApplication::translate("Muxora", "In it: %1").arg(hosts.join(u", "_s));
    request.fields = {{.id = fileField, .label = QCoreApplication::translate("Muxora", "The file"), .kind = DialogField::Kind::Choice,
                       .choices = {{QCoreApplication::translate("Muxora", "Keep it, but do not update it any more"), true},
                                   {QCoreApplication::translate("Muxora", "Remove it, and what was added to ~/.ssh/config for it"), false}}}};
    request.acceptText = QCoreApplication::translate("Muxora", "Stop");
    request.cancelText = QCoreApplication::translate("Muxora", "Go on synchronizing");
    request.minimumSize = QSize(480, 0);
    request.acceptable = [](const QVariantMap& values) { return values.value(fileField).isValid(); };
    request.accepted = [self = QPointer(this)](const QVariantMap& values) {
        if (!self)
            return;
        const QString path = self->catalog_.managedConfigFile();
        const QString error = values.value(fileField).toBool() ? ssh::stopManaging(path, self->options())
                                                               : ssh::removeManaged(path, self->catalog_.configFile(), self->options());
        if (!error.isEmpty())
            self->report(error);
    };
    open(std::move(request), [this] { set(true); });
}

void ConfigSync::askAboutConflicts()
{
    const auto conflicts = sync_->conflicts();
    DialogRequest request;
    request.name = u"SyncConflictsDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Sessions were changed on both sides");
    request.text = QCoreApplication::translate("Muxora", "In Muxora and in %1. Which should hold?").arg(QDir::toNativeSeparators(catalog_.managedConfigFile()));
    if (conflicts.size() > 1) {
        request.fields << DialogField{.id = allField, .label = QCoreApplication::translate("Muxora", "All of them"), .kind = DialogField::Kind::Choice,
                                      .value = -1,
                                      .choices = {{QCoreApplication::translate("Muxora", "As chosen below"), -1},
                                                  {QCoreApplication::translate("Muxora", "From the file"), int(Use::File)},
                                                  {QCoreApplication::translate("Muxora", "From Muxora"), int(Use::App)}}};
    }
    for (const auto& conflict : conflicts) {
        QString name = catalog_.sessions().sessions().value(conflict.id).name;
        for (const auto& deleted : catalog_.sessions().deleted()) {
            if (name.isEmpty() && deleted.session.id == conflict.id)
                name = deleted.session.name;
        }
        DialogField field{.id = fieldFor(conflict), .kind = DialogField::Kind::Choice, .value = picked_.value(fieldFor(conflict))};
        if (conflict.key.isEmpty()) {
            const bool deletedHere = conflict.app.toObject().isEmpty();
            field.label = deletedHere ? QCoreApplication::translate("Muxora", "%1: deleted in Muxora, changed in the file").arg(name)
                                      : QCoreApplication::translate("Muxora", "%1: deleted in the file, changed in Muxora").arg(name);
            field.choices = {{QCoreApplication::translate("Muxora", "Keep the session"), int(deletedHere ? Use::File : Use::App)},
                             {QCoreApplication::translate("Muxora", "Delete the session"), int(deletedHere ? Use::App : Use::File)}};
        } else {
            field.label = QCoreApplication::translate("Muxora", "%1: %2 (was: %3)").arg(name, conflict.key, shown(conflict.base));
            field.choices = {{QCoreApplication::translate("Muxora", "From the file: %1").arg(shown(conflict.file)), int(Use::File)},
                             {QCoreApplication::translate("Muxora", "From Muxora: %1").arg(shown(conflict.app)), int(Use::App)}};
        }
        request.fields << field;
    }
    request.required = true;
    request.minimumSize = QSize(480, 0);
    const auto choice = [](const QVariantMap& values, const QString& id) {
        const QVariant all = values.value(allField, -1);
        return all.toInt() < 0 ? values.value(id) : all;
    };
    request.acceptable = [self = QPointer(this), conflicts, choice](const QVariantMap& values) {
        if (self)
            self->picked_ = values; // Should another conflict come and the dialog open anew.
        return std::ranges::all_of(conflicts, [&](const auto& conflict) { return choice(values, fieldFor(conflict)).isValid(); });
    };
    request.accepted = [self = QPointer(this), conflicts, choice](const QVariantMap& values) {
        if (!self || !self->sync_)
            return;
        QList<Use> choices;
        for (const auto& conflict : conflicts)
            choices << Use(choice(values, fieldFor(conflict)).toInt());
        self->picked_.clear();
        self->sync_->resolve(choices);
    };
    open(std::move(request));
}

} // namespace muxora
