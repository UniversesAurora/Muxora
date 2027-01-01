#include "config_editor.hpp"

#include "common/line_diff.hpp"
#include "file_actions.hpp"
#include "process_tree.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/session_options.hpp"
#include "ssh/ssh_config.hpp"
#include "text_editor.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto allowEditing = u"ssh.config.allowEditing"_s;
const auto confirmWrites = u"ssh.config.confirmWrites"_s;
const auto protectedFiles = u"ssh.config.protectedFiles"_s;
const auto backupCount = u"ssh.config.backupCount"_s;

const auto nameField = u"name"_s;
const auto fileField = u"file"_s;
const auto portField = u"Port"_s;
const auto jumpsField = u"ProxyJump"_s;
const auto x11Field = u"ForwardX11"_s;
const auto commandOption = u"ProxyCommand"_s;
const auto optionsField = u"options"_s;
const auto choiceField = u"choice"_s;
const auto aliasField = u"alias"_s;
const auto sourceField = u"source"_s;
const auto connectionField = u"connection"_s;
const auto sshGField = u"sshG"_s;
constexpr qsizetype maxSshGOutputBytes = 1024 * 1024;
// Those with a field of their own, which has their name.
const QStringList single{u"HostName"_s, u"User"_s, portField, jumpsField};

using Values = QMap<QString, QStringList>; // As written, by keyword.

QString native(const QString& path)
{
    return QDir::toNativeSeparators(path);
}

QString placeText(const ssh::Location& place)
{
    return QCoreApplication::translate("Muxora", "%1, line %2").arg(native(place.file)).arg(place.line + 1);
}

QString blockText(const QByteArray& header)
{
    return header.isEmpty() ? QCoreApplication::translate("Muxora", "top of file") : QString::fromUtf8(header);
}

QString originText(const ssh::EffectiveOption& option)
{
    return QCoreApplication::translate("Muxora", "%1, line %2 (%3)")
        .arg(native(option.location.file))
        .arg(option.location.line + 1)
        .arg(blockText(option.blockHeader));
}

bool x11From(const ssh::HostInspection& inspection)
{
    for (const ssh::EffectiveOption& opt : inspection.options) {
        if (opt.key == "forwardx11")
            return session_options::parseFlag(opt.words.value(0)).value_or(false);
    }
    return false;
}

// Of what the user can change here. The rest is in `others`.
Values valuesOf(const QList<ssh::Option>& options, QStringList* others)
{
    Values result;
    for (const auto& option : options) {
        const QString written = QString::fromUtf8(option.keyword);
        const auto same = [&](const QString& known) { return known.compare(written, Qt::CaseInsensitive) == 0; };
        const QStringList known = single + session_options::keywords();
        const auto keyword = std::ranges::find_if(known, same);
        if (keyword == known.end()) {
            *others << written;
            continue;
        }
        for (const QByteArray& value : option.values)
            result[*keyword] << QString::fromUtf8(value);
    }
    return result;
}

Values entered(const QVariantMap& fields, const Values& before, bool effectiveX11, bool stillX11WhenRemoved, QString* problem)
{
    Values result;
    for (const QString& keyword : single) {
        QString value = fields.value(keyword).toString().trimmed();
        if (keyword == jumpsField)
            value.remove(u' ');
        if (value.isEmpty())
            continue;
        const ssh::Line line = ssh::Document::parse((keyword + u' ' + value).toUtf8()).lines.first();
        bool number = true;
        if (keyword == portField && (line.args.value(0).text.toUShort(&number) == 0 || !number))
            *problem = QCoreApplication::translate("Muxora", "The port is a number up to 65535.");
        else if (line.args.size() != 1 || line.openQuote)
            *problem = QCoreApplication::translate("Muxora", "ssh cannot read this: %1").arg(value);
        result.insert(keyword, {value});
    }
    if (const auto options = session_options::read(fields.value(optionsField).toString(), problem)) {
        for (auto it = options->begin(); it != options->end(); ++it)
            result.insert(it.key(), it->toVariant().toStringList());
    }
    const bool wantedX11 = fields.value(x11Field).toBool();
    if (wantedX11 == effectiveX11) {
        if (before.contains(x11Field))
            result.insert(x11Field, before.value(x11Field));
    } else if (wantedX11) {
        result.insert(x11Field, {u"yes"_s});
    } else if (stillX11WhenRemoved) {
        result.insert(x11Field, {u"no"_s});
    }
    const auto changed = [&](const QString& keyword) { return result.value(keyword) != before.value(keyword); };
    if (result.contains(jumpsField) && result.contains(commandOption) && (changed(jumpsField) || changed(commandOption)))
        *problem = QCoreApplication::translate("Muxora", "ssh takes only the first of ProxyJump and ProxyCommand. Leave one of them out.");
    return result;
}

ssh::Option option(const QString& keyword, const QStringList& values)
{
    ssh::Option result{keyword.toUtf8(), {}};
    for (const QString& value : values)
        result.values << value.toUtf8();
    return result;
}

QVector<DialogField> fieldsFor(const Values& values, bool forwardX11,
                               const QList<ssh::EffectiveOption>& effectiveOptions = {})
{
    QStringList further;
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (single.contains(it.key()) || it.key() == x11Field)
            continue;
        for (const QString& value : *it)
            further << it.key() + u' ' + value;
    }
    QHash<QByteArray, ssh::EffectiveOption> effective;
    QStringList otherOrigins;
    for (const ssh::EffectiveOption& opt : effectiveOptions) {
        if (!effective.contains(opt.key))
            effective.insert(opt.key, opt);
        if (opt.key != "hostname" && opt.key != "user" && opt.key != "port"
            && opt.key != "proxyjump" && opt.key != "proxycommand" && opt.key != "forwardx11") {
            otherOrigins << QCoreApplication::translate("Muxora", "%1 %2 — from %3")
                                .arg(QString::fromUtf8(opt.keyword), QString::fromUtf8(opt.value), originText(opt));
        }
    }
    const auto detailFor = [&](const QByteArray& key, const QByteArray& altKey = {}) -> QString {
        auto it = effective.constFind(key);
        const bool isAlt = it == effective.cend() && !altKey.isEmpty();
        if (isAlt)
            it = effective.constFind(altKey);
        if (it == effective.cend())
            return {};
        const ssh::EffectiveOption& opt = *it;
        const QString where = originText(opt);
        if (isAlt)
            return QCoreApplication::translate("Muxora", "Current: %1 %2 — from %3")
                .arg(QString::fromUtf8(opt.keyword), QString::fromUtf8(opt.value), where);
        return opt.exact
            ? QCoreApplication::translate("Muxora", "From %1").arg(where)
            : QCoreApplication::translate("Muxora", "Current: %1 — from %2").arg(QString::fromUtf8(opt.value), where);
    };
    const auto text = [&](const QString& keyword, const QString& label, const QByteArray& altKey = {}) {
        DialogField field{keyword, label, DialogField::Kind::Text, values.value(keyword).value(0)};
        field.detail = detailFor(keyword.toLower().toUtf8(), altKey);
        return field;
    };
    DialogField x11{x11Field, QCoreApplication::translate("Muxora", "X11 forwarding"), DialogField::Kind::Check, forwardX11};
    x11.detail = detailFor("forwardx11");
    DialogField options{optionsField, QCoreApplication::translate("Muxora", "Further options as in an OpenSSH configuration, one in each line"),
                        DialogField::Kind::Lines, further.join(u'\n')};
    options.detail = otherOrigins.join(u'\n');
    return {text(single[0], QCoreApplication::translate("Muxora", "Address")),
            text(single[1], QCoreApplication::translate("Muxora", "User")),
            text(portField, QCoreApplication::translate("Muxora", "Port")),
            text(jumpsField, QCoreApplication::translate("Muxora", "Through these servers (user@host:port, separated by commas; none for directly)"), "proxycommand"),
            std::move(x11),
            std::move(options)};
}

QString conflictText(const QList<ssh::Conflict>& conflicts)
{
    QStringList parts;
    for (const ssh::Conflict& conflict : conflicts) {
        if (conflict.keyword.isEmpty())
            continue;
        const QString keyword = QString::fromUtf8(conflict.keyword);
        if (conflict.latest.isEmpty()) {
            parts << QCoreApplication::translate("Muxora", "%1 was removed").arg(keyword);
        } else {
            QStringList values;
            for (const QByteArray& value : conflict.latest)
                values << QString::fromUtf8(value);
            parts << QCoreApplication::translate("Muxora", "%1 is now %2").arg(keyword, values.join(u", "_s));
        }
    }
    return parts.isEmpty()
        ? QCoreApplication::translate("Muxora", "Nothing was written, as the configuration has changed meanwhile.")
        : QCoreApplication::translate("Muxora", "Nothing was written, as the configuration has changed meanwhile: %1.").arg(parts.join(u"; "_s));
}

// Why it cannot be written; empty when that is still to be asked.
QString problemOf(const ssh::Documents& docs, const ssh::Plan& plan)
{
    switch (plan.issue) {
    case ssh::Issue::None:
    case ssh::Issue::NeedsMove:
    case ssh::Issue::ChooseScope:
        return {};
    case ssh::Issue::Missing:
        return QCoreApplication::translate("Muxora", "This host is not in the OpenSSH configuration any more.");
    case ssh::Issue::InvalidAlias:
        return QCoreApplication::translate("Muxora", "ssh cannot use this name.");
    case ssh::Issue::Duplicate:
        return QCoreApplication::translate("Muxora", "There is already a host with this name.");
    case ssh::Issue::Protected:
        return QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(plan.file));
    case ssh::Issue::Unreadable:
        return QCoreApplication::translate("Muxora", "This cannot be read: %1").arg(native(plan.file));
    case ssh::Issue::GlobalValue: {
        const auto& source = plan.occurrences.last();
        const auto& line = docs.files.constFind(source.file)->lines.value(source.line);
        return QCoreApplication::translate("Muxora", "It would have no effect, as ssh takes “%1” from here first: %2")
            .arg(QString::fromUtf8(line.raw).trimmed(), placeText(source));
    }
    case ssh::Issue::Unreached:
        return QCoreApplication::translate("Muxora", "ssh would not find it there, as it reads this file for other hosts only: %1").arg(native(plan.file));
    case ssh::Issue::InvalidValue:
        return QCoreApplication::translate("Muxora", "ssh cannot read one of the values.");
    }
    return {};
}

QString patternsProblem(const QJsonValue& value)
{
    const QJsonArray patterns = value.toArray();
    return std::ranges::all_of(patterns, [](const QJsonValue& pattern) { return pattern.isString(); })
        ? QString() : QCoreApplication::translate("Muxora", "Each has to be a text.");
}

// The one that ssh reads first comes first.
QStringList writableFiles(const ssh::Documents& docs, const QStringList& protectedList)
{
    QStringList files = docs.files.keys();
    files.removeOne(docs.root);
    files.prepend(docs.root);
    files.removeIf([&](const QString& path) { return ssh::protectedFile(docs, path, protectedList); });
    return files;
}

ssh::AddHost newHost(const QString& name, const QString& file, const QVariantMap& fields, QString* problem)
{
    ssh::AddHost add{.alias = name, .file = file};
    const Values values = entered(fields, {}, false, false, problem);
    for (const QString& keyword : single + session_options::keywords()) {
        if (values.contains(keyword))
            add.options << option(keyword, values[keyword]);
    }
    return add;
}

QList<ssh::Operation> changedOptions(const QString& host, const QVariantMap& fields, const Values& before, bool effectiveX11,
                                     bool stillX11WhenRemoved, QString* problem)
{
    const Values now = entered(fields, before, effectiveX11, stillX11WhenRemoved, problem);
    const bool toggledX11 = fields.value(x11Field).toBool() != effectiveX11;
    QList<ssh::Operation> result;
    for (const QString& keyword : single + session_options::keywords()) {
        if (now.value(keyword) != before.value(keyword) || (keyword == x11Field && toggledX11))
            result << ssh::SetOption{host, option(keyword, now.value(keyword))};
    }
    return result;
}

} // namespace

void ConfigEditor::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"ssh/config"_s,
                  .id = allowEditing,
                  .title = QCoreApplication::translate("Muxora", "Change hosts in the OpenSSH configuration"),
                  .description = QCoreApplication::translate("Muxora", "Lets you add, change, rename and delete them in the list of sessions. Only the lines concerned are written, in the file where the host is. Off: Muxora only reads these files."),
                  .defaultValue = false});
    settings.add({.category = u"ssh/config"_s,
                  .id = confirmWrites,
                  .title = QCoreApplication::translate("Muxora", "Show changes to the OpenSSH configuration first"),
                  .description = QCoreApplication::translate("Muxora", "They are written once you have seen them. Deleting and undoing are always shown."),
                  .defaultValue = true});
    settings.add({.category = u"ssh/config"_s,
                  .id = protectedFiles,
                  .title = QCoreApplication::translate("Muxora", "Configuration files that Muxora never writes to"),
                  .description = QCoreApplication::translate("Muxora", "For those that another program makes, for example [\"~/.ssh/ansible/*\"]. * stands for anything."),
                  .kind = SettingDefinition::Kind::Json,
                  .defaultValue = QJsonArray(),
                  .jsonError = patternsProblem});
    settings.add({.category = u"ssh/config"_s,
                  .id = backupCount,
                  .title = QCoreApplication::translate("Muxora", "Backups of an SSH configuration"),
                  .description = QCoreApplication::translate("Muxora", "How many Muxora keeps of each file that it writes to."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 10,
                  .minimum = 1,
                  .maximum = 1000});
}

bool ConfigEditor::allowed(const SettingsRegistry& settings)
{
    return settings.value(allowEditing).toBool();
}

ssh::WriteOptions ConfigEditor::options(const SettingsRegistry& settings, const QString& backupDirectory)
{
    QStringList files;
    for (const QJsonValue pattern : settings.value(protectedFiles).toArray()) {
        const QString text = pattern.toString();
        files << (text.startsWith("~/"_L1) || text.startsWith("~\\"_L1) ? QDir::homePath() + text.mid(1) : text);
    }
    return {backupDirectory, settings.value(backupCount).toInt(), QDateTime::currentDateTimeUtc(), files};
}

struct ConfigEditor::SshGProcess {
    QPointer<WindowManager> windows;
    quint64 dialogId = 0;
    QPointer<QProcess> process;
    QPointer<QTimer> timer;
    std::unique_ptr<ProcessTree> tree;
    QByteArray stdoutData;
    QByteArray stderrData;
    bool truncated = false;

    void setField(const QString& value, const std::optional<QString>& actionText = {}) const
    {
        if (windows && dialogId)
            windows->setDialogField(dialogId, sshGField, value, actionText);
    }

    void stop()
    {
        if (timer) {
            timer->stop();
            timer->deleteLater();
            timer.clear();
        }
        if (tree) {
            tree->terminate();
            tree.reset();
        }
        if (process) {
            QProcess* running = process;
            process.clear();
            running->disconnect();
            running->setParent(nullptr);
            if (running->state() != QProcess::NotRunning) {
                running->kill();
                if (running->waitForFinished(1000))
                    running->deleteLater();
                else
                    QObject::connect(running, &QProcess::finished, running, &QObject::deleteLater);
            } else {
                running->deleteLater();
            }
        }
    }
};

ConfigEditor::ConfigEditor(WindowManager& windows, SessionCatalog& catalog, const QString& backupDirectory,
                           QObject* parent, QString sshProgram, std::chrono::milliseconds sshTimeout,
                           QString systemConfigFile)
    : QObject(parent)
    , windows_(windows)
    , catalog_(catalog)
    , backups_(backupDirectory)
    , sshProgram_(std::move(sshProgram))
    , sshTimeout_(sshTimeout)
    , systemConfigFile_(std::move(systemConfigFile))
{
}

ConfigEditor::~ConfigEditor()
{
    for (const auto& weak : activeQueries_) {
        if (const auto query = weak.lock())
            query->stop();
    }
}

ssh::Documents ConfigEditor::read() const
{
    return ssh::Documents::read(catalog_.configFile());
}

ssh::HostInspection ConfigEditor::inspect(const QString& host, const ssh::Documents& docs) const
{
    const QString sysFile = !systemConfigFile_.isEmpty()
        ? systemConfigFile_
        : (catalog_.usesSystemConfig() ? SshConfig::systemDirectory() + u"/ssh_config"_s : QString());
    if (sysFile.isEmpty())
        return ssh::inspectHost(docs, host);
    const ssh::Documents systemDocs = ssh::Documents::read(sysFile);
    return ssh::inspectHost(docs, host, &systemDocs);
}

void ConfigEditor::openFileAtLine(const QString& file, int line)
{
    const SettingsRegistry& settings = windows_.settings();
    const QJsonArray editors = settings.find(u"files.editors"_s) ? settings.value(u"files.editors"_s).toArray() : QJsonArray();
    const QString fallback = settings.find(u"files.editor"_s) ? settings.value(u"files.editor"_s).toString() : QString();
    const QString command = editorCommandFor(QFileInfo(file).fileName(), editors, fallback);
    const EditorLaunch launch = editorLaunchFor(command, textEditor(), file, line);
    if (launch.program.isEmpty() || !QProcess::startDetached(launch.program, launch.arguments))
        tell(QCoreApplication::translate("Muxora", "The editor could not be started: %1").arg(launch.program));
}

void ConfigEditor::openInEditor(const QString& host)
{
    const ssh::Documents docs = read();
    const auto definitions = ssh::analyze(docs, host, {}).definitions;
    if (definitions.isEmpty()) {
        tell(QCoreApplication::translate("Muxora", "This host is not in the OpenSSH configuration any more."));
        return;
    }
    const ssh::Location& first = definitions.first();
    openFileAtLine(first.file, int(first.line) + 1);
}

void ConfigEditor::details(const QString& host)
{
    const ssh::Documents docs = read();
    const ssh::HostInspection inspection = inspect(host, docs);
    QHash<QByteArray, ssh::EffectiveOption> firstByKey;
    for (const ssh::EffectiveOption& opt : inspection.options) {
        if (!firstByKey.contains(opt.key))
            firstByKey.insert(opt.key, opt);
    }
    bool dynamicHost = false;
    const QString effectiveHost = firstByKey.contains("hostname")
        ? ssh::expandStaticHostName(firstByKey["hostname"].words.value(0), host, &dynamicHost)
        : host;
    const QString effectiveUser = firstByKey.contains("user")
        ? firstByKey["user"].words.value(0)
        : SshConfig::localUser();
    const QString effectivePort = firstByKey.contains("port")
        ? firstByKey["port"].words.value(0)
        : u"22"_s;
    QString connection = effectiveUser.isEmpty()
        ? u"%1:%2"_s.arg(effectiveHost, effectivePort)
        : u"%1@%2:%3"_s.arg(effectiveUser, effectiveHost, effectivePort);
    if (dynamicHost)
        connection = QCoreApplication::translate("Muxora", "%1 (unexpanded tokens)").arg(connection);

    QStringList optionLines;
    if (!firstByKey.contains("hostname"))
        optionLines << QCoreApplication::translate("Muxora", "HostName %1  —  default").arg(effectiveHost);
    if (!firstByKey.contains("user") && !effectiveUser.isEmpty())
        optionLines << QCoreApplication::translate("Muxora", "User %1  —  default").arg(effectiveUser);
    if (!firstByKey.contains("port"))
        optionLines << QCoreApplication::translate("Muxora", "Port %1  —  default").arg(effectivePort);
    for (const ssh::EffectiveOption& opt : inspection.options) {
        optionLines << QCoreApplication::translate("Muxora", "%1 %2  —  %3")
                           .arg(QString::fromUtf8(opt.keyword), QString::fromUtf8(opt.value), originText(opt));
    }
    if (inspection.definitions.size() > 1) {
        optionLines << QString() << QCoreApplication::translate("Muxora", "Defined in:");
        for (const ssh::HostDefinition& def : inspection.definitions)
            optionLines << QCoreApplication::translate("Muxora", "  %1 (%2)").arg(placeText(def.location), blockText(def.blockHeader));
    }
    if (!inspection.conditions.isEmpty()) {
        optionLines << QString()
                    << QCoreApplication::translate("Muxora", "Match blocks (not evaluated statically; run ssh -G to see what OpenSSH applies):");
        for (const ssh::MatchCondition& cond : inspection.conditions)
            optionLines << u"  %1: %2"_s.arg(placeText(cond.location), QString::fromUtf8(cond.raw));
    }
    if (!inspection.unreadable.isEmpty()) {
        optionLines << QString() << QCoreApplication::translate("Muxora", "Unreadable files:");
        for (const QString& file : inspection.unreadable)
            optionLines << u"  "_s + native(file);
    }

    QString sourceValue;
    if (inspection.definitions.isEmpty()) {
        sourceValue = QCoreApplication::translate("Muxora", "Not defined in configuration");
    } else {
        sourceValue = placeText(inspection.definitions.first().location);
        if (inspection.definitions.size() > 1)
            sourceValue += QCoreApplication::translate("Muxora", " (+%n more)", nullptr, int(inspection.definitions.size() - 1));
    }

    const auto state = std::make_shared<SshGProcess>();
    state->windows = &windows_;
    activeQueries_.removeIf([](const auto& weak) { return weak.expired(); });
    activeQueries_.append(state);

    const QString runLabel = QCoreApplication::translate("Muxora", "Run ssh -G");
    const QString cancelLabel = QCoreApplication::translate("Muxora", "Cancel");

    DialogField sourceFieldItem{.id = sourceField, .label = QCoreApplication::translate("Muxora", "Source"),
                                .kind = DialogField::Kind::Info, .value = sourceValue};
    if (!inspection.definitions.isEmpty()) {
        const ssh::Location firstDef = inspection.definitions.first().location;
        sourceFieldItem.actionText = QCoreApplication::translate("Muxora", "Open in editor");
        sourceFieldItem.action = [self = QPointer(this), firstDef](const QVariantMap&) {
            if (self)
                self->openFileAtLine(firstDef.file, int(firstDef.line) + 1);
        };
    }

    DialogField sshGFieldItem{
        .id = sshGField,
        .label = QCoreApplication::translate("Muxora", "Output of ssh -G"),
        .kind = DialogField::Kind::Lines,
        .value = QCoreApplication::translate("Muxora", "Click “Run ssh -G” to query OpenSSH for the final effective configuration."),
        .readOnly = true,
        .actionText = runLabel,
        .action = [self = QPointer(this), state, host, runLabel, cancelLabel](const QVariantMap&) {
            if (!self)
                return;
            if (state->process) {
                state->stop();
                state->setField(QCoreApplication::translate("Muxora", "Cancelled."), runLabel);
                return;
            }
            state->stdoutData.clear();
            state->stderrData.clear();
            state->truncated = false;
            state->setField(QCoreApplication::translate("Muxora", "Running ssh -G…"), cancelLabel);

            auto* proc = new QProcess(self);
            QString treeError;
            auto tree = attachProcessTree(*proc, &treeError);
            if (!tree) {
                proc->deleteLater();
                state->setField(QCoreApplication::translate("Muxora", "Could not start %1: %2").arg(self->sshProgram_, treeError), runLabel);
                return;
            }
            state->process = proc;
            state->tree = std::move(tree);
            proc->setStandardInputFile(QProcess::nullDevice());
            const auto appendBounded = [state](QByteArray& target, const QByteArray& chunk) {
                const qsizetype remaining = maxSshGOutputBytes - (state->stdoutData.size() + state->stderrData.size());
                if (remaining <= 0) {
                    state->truncated = true;
                    return;
                }
                if (chunk.size() > remaining) {
                    target.append(chunk.left(remaining));
                    state->truncated = true;
                } else {
                    target.append(chunk);
                }
            };
            QObject::connect(proc, &QProcess::readyReadStandardOutput, self, [proc, appendBounded, state] {
                appendBounded(state->stdoutData, proc->readAllStandardOutput());
            });
            QObject::connect(proc, &QProcess::readyReadStandardError, self, [proc, appendBounded, state] {
                appendBounded(state->stderrData, proc->readAllStandardError());
            });
            QObject::connect(proc, &QProcess::errorOccurred, self, [proc, state, runLabel, program = self->sshProgram_](QProcess::ProcessError error) {
                if (state->process != proc || error != QProcess::FailedToStart)
                    return;
                const QString detail = proc->errorString();
                state->stop();
                state->setField(QCoreApplication::translate("Muxora", "Could not start %1: %2").arg(program, detail), runLabel);
            });
            QObject::connect(proc, &QProcess::finished, self, [proc, state, appendBounded, runLabel](int exitCode, QProcess::ExitStatus exitStatus) {
                if (state->process != proc)
                    return;
                appendBounded(state->stdoutData, proc->readAllStandardOutput());
                appendBounded(state->stderrData, proc->readAllStandardError());
                state->stop();
                QString text = QString::fromUtf8(state->stdoutData).trimmed();
                const QString err = QString::fromUtf8(state->stderrData).trimmed();
                if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                    QStringList parts{QCoreApplication::translate("Muxora", "ssh -G failed (exit code %1).").arg(exitCode)};
                    if (!err.isEmpty())
                        parts << err;
                    if (!text.isEmpty())
                        parts << text;
                    text = parts.join(u'\n');
                } else {
                    if (!err.isEmpty())
                        text = text.isEmpty() ? err : text + u"\n\n"_s + err;
                    if (state->truncated)
                        text += u"\n\n"_s + QCoreApplication::translate("Muxora", "(Output truncated.)");
                    if (text.isEmpty())
                        text = QCoreApplication::translate("Muxora", "(No output.)");
                }
                state->setField(text, runLabel);
            });

            auto* timer = new QTimer(self);
            state->timer = timer;
            timer->setSingleShot(true);
            QObject::connect(timer, &QTimer::timeout, self, [state, runLabel] {
                if (!state->process)
                    return;
                state->stop();
                state->setField(QCoreApplication::translate("Muxora", "Timed out waiting for ssh -G."), runLabel);
            });
            timer->start(int(self->sshTimeout_.count()));

            QStringList args{u"-G"_s};
            if (!self->catalog_.usesSystemConfig())
                args << u"-F"_s << native(self->catalog_.configFile());
            // Terminate options before the alias so names starting with '-' are never parsed as flags.
            args << u"--"_s << host;
            proc->start(self->sshProgram_, args);
        },
    };

    DialogRequest request;
    request.name = u"HostDetailsDialog"_s;
    request.title = host;
    request.fields = {
        {.id = aliasField, .label = QCoreApplication::translate("Muxora", "Alias"), .kind = DialogField::Kind::Info, .value = host},
        std::move(sourceFieldItem),
        {.id = connectionField, .label = QCoreApplication::translate("Muxora", "Effective connection"), .kind = DialogField::Kind::Info, .value = connection},
        {.id = optionsField, .label = QCoreApplication::translate("Muxora", "Effective configuration (static)"),
         .kind = DialogField::Kind::Lines, .value = optionLines.join(u'\n'), .readOnly = true},
        std::move(sshGFieldItem),
    };
    request.acceptText = QCoreApplication::translate("Muxora", "Close");
    request.cancellable = false;
    request.minimumSize = QSize(580, 480);
    request.finished = [state] {
        state->dialogId = 0;
        state->stop();
    };
    state->dialogId = open(std::move(request));
}

ssh::WriteOptions ConfigEditor::options() const
{
    auto result = options(windows_.settings(), backups_);
    result.protectedFiles << catalog_.managedConfigFile(); // What is in it are sessions, to be changed as such.
    return result;
}

QHash<QString, QString> ConfigEditor::protectedHosts() const
{
    return ssh::protectedHosts(catalog_.hosts().aliasFiles(), catalog_.hosts().targets(), options().protectedFiles);
}

void ConfigEditor::tell(const QString& problem)
{
    windows_.setStatus(windows_.context().window, problem);
}

void ConfigEditor::tellIfFailed(const SaveResult& result)
{
    if (result.outcome == Outcome::Failed && !result.error.isEmpty())
        tell(result.error);
}

ConfigEditor::SaveResult ConfigEditor::askDialog(DialogRequest request)
{
    return open(std::move(request)) != 0 ? SaveResult{Outcome::AskingUser} : SaveResult{Outcome::Failed};
}

quint64 ConfigEditor::open(DialogRequest request)
{
    request.minimumSize = request.minimumSize.expandedTo(QSize(460, 0));
    return windows_.openDialog(windows_.context().window, std::move(request));
}

bool ConfigEditor::stillX11WithoutOwn(const QString& host, const ssh::Documents& docs) const
{
    ssh::Documents withoutOwn = docs;
    if (const auto removed = ssh::plan(docs, {ssh::RemoveOption{host, "ForwardX11"}}); removed.issue == ssh::Issue::None) {
        for (auto it = removed.changes.cbegin(); it != removed.changes.cend(); ++it)
            withoutOwn.files.insert(it.key(), ssh::Document::parse(it.value()));
    }
    return x11From(inspect(host, withoutOwn));
}

void ConfigEditor::create()
{
    const ssh::Documents docs = read();
    DialogRequest request;
    request.name = u"HostDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "New host in the OpenSSH configuration");
    request.text = QCoreApplication::translate("Muxora", "What you leave empty comes from the rest of the configuration, or else is as usual.");
    request.fields = {{nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, QString()}};
    DialogField file{.id = fileField, .label = QCoreApplication::translate("Muxora", "File"), .kind = DialogField::Kind::Choice};
    for (const QString& path : writableFiles(docs, options().protectedFiles))
        file.choices << QPair(native(path), QVariant(path));
    if (file.choices.isEmpty()) {
        tell(QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(docs.root)));
        return;
    }
    file.value = file.choices.first().second;
    if (file.choices.size() > 1)
        request.fields << file;
    request.fields << fieldsFor({}, false);
    request.acceptText = QCoreApplication::translate("Muxora", "Save");
    const auto adding = [file = file.value.toString()](const QVariantMap& fields, QString* problem) {
        return newHost(fields.value(nameField).toString().trimmed(), fields.value(fileField, file).toString(), fields, problem);
    };
    request.acceptable = [](const QVariantMap& fields) { return !fields.value(nameField).toString().trimmed().isEmpty(); };
    const QStringList protectedList = options().protectedFiles;
    request.problem = [docs, protectedList, adding](const QVariantMap& fields) {
        QString problem;
        const auto add = adding(fields, &problem);
        return problem.isEmpty() && !add.alias.isEmpty() ? problemOf(docs, ssh::plan(docs, {add}, protectedList)) : problem;
    };
    request.accepted = [self = QPointer(this), docs, adding](const QVariantMap& fields) {
        QString problem;
        if (self)
            self->tellIfFailed(self->propose({docs, {adding(fields, &problem)}}));
    };
    open(std::move(request));
}

void ConfigEditor::edit(const QString& host)
{
    const ssh::Documents docs = read();
    const QStringList protectedList = options().protectedFiles;
    if (const QString file = ssh::protectedHost(docs, host, protectedList); !file.isEmpty()) {
        tell(QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(file)));
        return;
    }
    QStringList others;
    const Values before = valuesOf(ssh::ownOptions(docs, host), &others);
    const ssh::HostInspection inspection = inspect(host, docs);
    const bool effectiveX11 = x11From(inspection);
    const bool stillX11WhenRemoved = stillX11WithoutOwn(host, docs);
    DialogRequest request;
    request.name = u"HostDialog"_s;
    request.title = host;
    request.text = QCoreApplication::translate("Muxora", "What you leave empty comes from the rest of the configuration, or else is as usual.");
    if (const auto place = ssh::analyze(docs, host, {}).target; !place.file.isEmpty())
        request.text += u"\n"_s + QCoreApplication::translate("Muxora", "This is from %1.").arg(placeText(place));
    if (!others.isEmpty())
        request.text += u"\n"_s + QCoreApplication::translate("Muxora", "It also has these options, which stay as they are: %1").arg(others.join(u", "_s));
    request.fields = fieldsFor(before, effectiveX11, inspection.options);
    request.acceptText = QCoreApplication::translate("Muxora", "Save");
    const auto changes = [host, before, effectiveX11, stillX11WhenRemoved](const QVariantMap& fields, QString* problem) {
        return changedOptions(host, fields, before, effectiveX11, stillX11WhenRemoved, problem);
    };
    request.problem = [docs, protectedList, changes](const QVariantMap& fields) {
        QString problem;
        const auto operations = changes(fields, &problem);
        return problem.isEmpty() ? problemOf(docs, ssh::plan(docs, operations, protectedList)) : problem;
    };
    request.accepted = [self = QPointer(this), docs, changes](const QVariantMap& fields) {
        QString problem;
        if (self)
            self->tellIfFailed(self->propose({docs, changes(fields, &problem)}));
    };
    open(std::move(request));
}

void ConfigEditor::rename(const QString& host)
{
    const ssh::Documents docs = read();
    const QStringList protectedList = options().protectedFiles;
    if (const QString file = ssh::protectedHost(docs, host, protectedList); !file.isEmpty()) {
        tell(QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(file)));
        return;
    }
    DialogRequest request;
    request.name = u"RenameHostDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Rename the host");
    request.text = QCoreApplication::translate("Muxora", "Other programs know it by this name too, and other hosts may name it in ProxyJump.");
    request.fields = {{nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, host}};
    request.acceptText = QCoreApplication::translate("Muxora", "Rename");
    const auto renaming = [host](const QVariantMap& fields) { return ssh::RenameHost{host, fields.value(nameField).toString().trimmed()}; };
    request.acceptable = [host, renaming](const QVariantMap& fields) { return !renaming(fields).to.isEmpty() && renaming(fields).to != host; };
    request.problem = [docs, protectedList, host, renaming](const QVariantMap& fields) {
        const auto rename = renaming(fields);
        return rename.to.isEmpty() || rename.to == host ? QString() : problemOf(docs, ssh::plan(docs, {rename}, protectedList));
    };
    request.accepted = [self = QPointer(this), docs, host, renaming](const QVariantMap& fields) {
        if (!self)
            return;
        const auto rename = renaming(fields);
        self->tellIfFailed(self->propose({.before = docs, .operations = {rename}, .written = [self, host, to = rename.to] {
            if (!self->read().aliases.contains(host)) // Else another block still has it.
                emit self->renamed(host, to);
        }}));
    };
    open(std::move(request));
}

void ConfigEditor::remove(const QString& host)
{
    tellIfFailed(removeHost(host));
}

ConfigEditor::SaveResult ConfigEditor::saveHost(const QString& existingHost, const AppSessionStore::Session& session)
{
    const ssh::Documents docs = read();
    const QStringList protectedList = options().protectedFiles;
    const auto& target = std::get<SshTarget>(session.target);
    QJsonObject further = session.options;
    const QJsonArray x11 = further.take(x11Field).toArray();

    QVariantMap fields{
        {single[0], target.host},
        {single[1], target.user},
        {portField, target.port > 0 ? QString::number(target.port) : QString()},
        {jumpsField, target.jumps ? target.jumps->join(u',') : QString()},
        {x11Field, x11.first().toString() == u"yes"},
        {optionsField, session_options::lines(further).join(u'\n')},
    };
    QString problem;

    if (existingHost.isEmpty()) {
        const QStringList files = writableFiles(docs, protectedList);
        if (files.isEmpty())
            return {Outcome::Failed, QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(docs.root))};
        const ssh::AddHost add = newHost(session.name, files.first(), fields, &problem);
        return problem.isEmpty() ? propose({.before = docs, .operations = {add}}) : SaveResult{Outcome::Failed, problem};
    }

    if (!docs.aliases.contains(existingHost))
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "This host is not in the OpenSSH configuration any more.")};
    if (const QString file = ssh::protectedHost(docs, existingHost, protectedList); !file.isEmpty())
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "Muxora does not write to this file: %1").arg(native(file))};

    QStringList others;
    const Values before = valuesOf(ssh::ownOptions(docs, existingHost), &others);
    const bool effectiveX11 = x11From(inspect(existingHost, docs));
    if (x11.isEmpty())
        fields[x11Field] = effectiveX11;
    if (target.jumps && target.jumps->isEmpty() && before.value(jumpsField).value(0).trimmed() == u"none")
        fields[jumpsField] = u"none"_s;
    QList<ssh::Operation> operations = changedOptions(existingHost, fields, before, effectiveX11, stillX11WithoutOwn(existingHost, docs), &problem);
    if (!problem.isEmpty())
        return {Outcome::Failed, problem};
    std::function<void()> written;
    if (session.name != existingHost) {
        operations << ssh::RenameHost{existingHost, session.name};
        written = [self = QPointer(this), existingHost, to = session.name] {
            if (self && !self->read().aliases.contains(existingHost)) // Else another block still has it.
                emit self->renamed(existingHost, to);
        };
    }
    return propose({.before = docs, .operations = std::move(operations), .written = std::move(written)});
}

ConfigEditor::SaveResult ConfigEditor::removeHost(const QString& host)
{
    return propose({.before = read(), .operations = {ssh::RemoveHost{host, -1}}, .shown = true});
}

ConfigEditor::SaveResult ConfigEditor::propose(const Change& change)
{
    const ssh::Plan plan = ssh::plan(change.before, change.operations, options().protectedFiles);
    if (const QString problem = problemOf(change.before, plan); !problem.isEmpty())
        return {Outcome::Failed, problem};
    if (!plan.shared.isEmpty() && !change.together)
        return askAboutOthers(change, plan);
    if (plan.issue == ssh::Issue::NeedsMove)
        return askToMove(change, plan);
    if (plan.issue == ssh::Issue::ChooseScope)
        return askWhereToRename(change, plan);
    if (plan.changes.isEmpty())
        return {Outcome::Written};
    return confirm(change.before, plan, change.shown || windows_.settings().value(confirmWrites).toBool(),
                   [this, change] { return ssh::write(change.before, change.operations, options()); }, change.written);
}

ConfigEditor::SaveResult ConfigEditor::askAboutOthers(const Change& change, const ssh::Plan& plan)
{
    QList<ssh::Operation> splits;
    QSet<qsizetype> known;
    QString host;
    for (const auto& alternative : plan.alternatives) {
        const auto* split = std::get_if<ssh::SplitAlias>(&alternative);
        if (split && !known.contains(split->occurrence)) {
            known << split->occurrence;
            splits << *split;
            host = split->alias;
        }
    }
    QStringList others = plan.shared;
    others.removeDuplicates();
    DialogRequest request;
    request.name = u"SharedBlockDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Change the other hosts too?");
    request.text = QCoreApplication::translate("Muxora", "%1 shares its options with: %2").arg(host, others.join(u", "_s));
    request.fields = {{.id = choiceField, .label = QCoreApplication::translate("Muxora", "Change"), .kind = DialogField::Kind::Choice, .value = false,
                       .choices = {{QCoreApplication::translate("Muxora", "Only %1, which gets a block of its own").arg(host), false},
                                   {QCoreApplication::translate("Muxora", "All of them"), true}}}};
    request.accepted = [self = QPointer(this), change, splits](const QVariantMap& values) {
        if (!self)
            return;
        Change next = change;
        next.together = values.value(choiceField).toBool();
        if (!next.together)
            next.operations = splits + next.operations;
        self->tellIfFailed(self->propose(next));
    };
    return askDialog(std::move(request));
}

ConfigEditor::SaveResult ConfigEditor::askToMove(const Change& change, const ssh::Plan& plan)
{
    const auto* set = std::get_if<ssh::SetOption>(&change.operations[plan.failed]);
    DialogRequest request;
    request.name = u"MoveHostDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Move the host further up?");
    request.text = QCoreApplication::translate("Muxora", "ssh takes the first value that it finds, and for %1 that is one further up in %2, for several hosts. The new one only counts when %3 comes before it.")
                       .arg(QString::fromUtf8(set->option.keyword), native(plan.file), set->alias);
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.accepted = [self = QPointer(this), change, move = plan.alternatives.last(), at = plan.failed](const QVariantMap&) {
        if (!self)
            return;
        Change next = change;
        next.operations.insert(at, move);
        self->tellIfFailed(self->propose(next));
    };
    return askDialog(std::move(request));
}

ConfigEditor::SaveResult ConfigEditor::askWhereToRename(const Change& change, const ssh::Plan& plan)
{
    DialogRequest request;
    request.name = u"RenameScopeDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Rename the host");
    request.text = QCoreApplication::translate("Muxora", "The configuration has several blocks for this host.");
    request.fields = {{.id = choiceField, .label = QCoreApplication::translate("Muxora", "Rename it"), .kind = DialogField::Kind::Choice, .value = -1,
                       .choices = {{QCoreApplication::translate("Muxora", "In all of them"), -1}}}};
    for (qsizetype i = 0; i < plan.occurrences.size(); ++i)
        request.fields.first().choices << QPair(QCoreApplication::translate("Muxora", "Only here: %1").arg(placeText(plan.occurrences[i])), QVariant(int(i)));
    request.accepted = [self = QPointer(this), change, failed = plan.failed](const QVariantMap& values) {
        if (!self)
            return;
        Change next = change;
        const int only = values.value(choiceField).toInt();
        auto& rename = std::get<ssh::RenameHost>(next.operations[failed >= 0 ? failed : 0]);
        rename.scope = only < 0 ? ssh::Scope::All : ssh::Scope::One;
        rename.occurrence = std::max(only, 0);
        self->tellIfFailed(self->propose(next));
    };
    return askDialog(std::move(request));
}

ConfigEditor::SaveResult ConfigEditor::writeNow(const std::function<ssh::Result()>& write, const std::function<void()>& written)
{
    if (!allowed(windows_.settings())) // The user has just turned it off.
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "Nothing was written, as changing the OpenSSH configuration is turned off.")};
    QDir().mkpath(QFileInfo(catalog_.configFile()).absolutePath());
    const ssh::Result result = write();
    if (result.status == ssh::Status::Written || (result.status == ssh::Status::BackupFailed && !result.written.isEmpty())) {
        if (written)
            written();
        if (result.status == ssh::Status::BackupFailed)
            tell(QCoreApplication::translate("Muxora", "Old backups cannot be deleted in %1.").arg(native(backups_)));
        return {Outcome::Written};
    }
    switch (result.status) {
    case ssh::Status::Written:
        return {Outcome::Written};
    case ssh::Status::Conflict:
        return {Outcome::Failed, conflictText(result.conflicts)};
    case ssh::Status::Blocked:
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "Nothing was written, as the configuration has changed meanwhile.")};
    case ssh::Status::BackupFailed:
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "Nothing was written, as there can be no backup in %1.").arg(native(backups_))};
    case ssh::Status::ReplaceFailed:
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "The OpenSSH configuration cannot be written. It is as it was.")};
    case ssh::Status::RestoreFailed:
        return {Outcome::Failed, QCoreApplication::translate("Muxora", "Only a part of the OpenSSH configuration could be written. What was in it before is in %1.").arg(native(backups_))};
    }
    return {Outcome::Failed};
}

ConfigEditor::SaveResult ConfigEditor::confirm(const ssh::Documents& before, const ssh::Plan& plan, bool ask,
                                               const std::function<ssh::Result()>& write, const std::function<void()>& written)
{
    if (!ask)
        return writeNow(write, written);
    DialogRequest request;
    request.name = u"ConfigChangesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Change the OpenSSH configuration?");
    if (!plan.conditions.isEmpty()) {
        QStringList blocks;
        for (const ssh::MatchCondition& condition : plan.conditions) {
            const QString line = QString::fromUtf8(condition.raw);
            const QString entry = line.isEmpty() ? placeText(condition.location)
                : QCoreApplication::translate("Muxora", "%1: %2").arg(placeText(condition.location), line);
            if (!blocks.contains(entry))
                blocks << entry;
        }
        request.text = QCoreApplication::translate("Muxora", "It has Match blocks, which can set other values. What changes here may then not count.")
            + u"\n"_s + blocks.join(u'\n');
    }
    for (auto it = plan.changes.begin(); it != plan.changes.end(); ++it) {
        request.fields << DialogField{.id = it.key(), .label = native(it.key()), .kind = DialogField::Kind::Lines,
                                      .value = lineDiff(QString::fromUtf8(before.files.value(it.key()).toText()), QString::fromUtf8(*it)),
                                      .readOnly = true};
    }
    request.acceptText = QCoreApplication::translate("Muxora", "Write");
    request.minimumSize = QSize(560, 360);
    request.accepted = [self = QPointer(this), write, written](const QVariantMap&) {
        if (self)
            self->tellIfFailed(self->writeNow(write, written));
    };
    return askDialog(std::move(request));
}

void ConfigEditor::undo()
{
    ssh::Documents docs = read();
    docs.targets.remove(catalog_.managedConfigFile()); // It is written all the time, and has the sessions.
    ssh::Plan plan;
    plan.changes = ssh::beforeLastWrite(docs, backups_);
    if (plan.changes.isEmpty()) {
        tell(QCoreApplication::translate("Muxora", "Muxora has not written to the OpenSSH configuration."));
        return;
    }
    // Always shown: others may have changed the file since.
    tellIfFailed(confirm(docs, plan, true, [this, docs, bytes = plan.changes] { return ssh::replace(docs, bytes, options()); }, [this, docs] {
        // One write renames at most one host.
        QStringList from = docs.aliases, to = read().aliases;
        from.removeIf([&](const QString& name) { return to.contains(name); });
        to.removeIf([&](const QString& name) { return docs.aliases.contains(name); });
        if (from.size() == 1 && to.size() == 1)
            emit renamed(from.first(), to.first());
    }));
}

} // namespace muxora
