#include "config_editor.hpp"

#include "common/line_diff.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/session_options.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>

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
// Those with a field of their own, which has their name.
const QStringList single{u"HostName"_s, u"User"_s, portField, jumpsField};

using Values = QMap<QString, QStringList>; // As written, by keyword.

QString native(const QString& path)
{
    return QDir::toNativeSeparators(path);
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

QVector<DialogField> fieldsFor(const Values& values, bool forwardX11)
{
    QStringList further;
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (single.contains(it.key()) || it.key() == x11Field)
            continue;
        for (const QString& value : *it)
            further << it.key() + u' ' + value;
    }
    const auto text = [&](const QString& keyword, const QString& label) {
        return DialogField{keyword, label, DialogField::Kind::Text, values.value(keyword).value(0)};
    };
    return {text(single[0], QCoreApplication::translate("Muxora", "Address")),
            text(single[1], QCoreApplication::translate("Muxora", "User")),
            text(portField, QCoreApplication::translate("Muxora", "Port")),
            text(jumpsField, QCoreApplication::translate("Muxora", "Through these servers (user@host:port, separated by commas; none for directly)")),
            {x11Field, QCoreApplication::translate("Muxora", "X11 forwarding"), DialogField::Kind::Check, forwardX11},
            {optionsField, QCoreApplication::translate("Muxora", "Further options as in an OpenSSH configuration, one in each line"),
             DialogField::Kind::Lines, further.join(u'\n')}};
}

QString placeText(const ssh::Location& place)
{
    return QCoreApplication::translate("Muxora", "%1, line %2").arg(native(place.file)).arg(place.line + 1);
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

ConfigEditor::ConfigEditor(WindowManager& windows, SessionCatalog& catalog, const QString& backupDirectory, QObject* parent)
    : QObject(parent), windows_(windows), catalog_(catalog), backups_(backupDirectory)
{
}

ssh::Documents ConfigEditor::read() const
{
    return ssh::Documents::read(catalog_.configFile());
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

void ConfigEditor::open(DialogRequest request)
{
    request.minimumSize = request.minimumSize.expandedTo(QSize(460, 0));
    windows_.openDialog(windows_.context().window, std::move(request));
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
    QStringList files = docs.files.keys();
    files.removeOne(docs.root);
    files.prepend(docs.root);
    for (const QString& path : std::as_const(files)) {
        if (!ssh::protectedFile(docs, path, options().protectedFiles))
            file.choices << QPair(native(path), QVariant(path));
    }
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
        ssh::AddHost add{.alias = fields.value(nameField).toString().trimmed(), .file = fields.value(fileField, file).toString()};
        const Values values = entered(fields, {}, false, false, problem);
        for (const QString& keyword : single + session_options::keywords()) {
            if (values.contains(keyword))
                add.options << option(keyword, values[keyword]);
        }
        return add;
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
            self->propose({docs, {adding(fields, &problem)}});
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
    const bool effectiveX11 = session_options::parseFlag(
        QString::fromUtf8(ssh::analyze(docs, host, "ForwardX11").value)).value_or(false);
    ssh::Documents withoutOwnX11 = docs;
    if (const auto removed = ssh::plan(docs, {ssh::RemoveOption{host, "ForwardX11"}}); removed.issue == ssh::Issue::None) {
        for (auto it = removed.changes.cbegin(); it != removed.changes.cend(); ++it)
            withoutOwnX11.files.insert(it.key(), ssh::Document::parse(it.value()));
    }
    const bool stillX11WhenRemoved = session_options::parseFlag(
        QString::fromUtf8(ssh::analyze(withoutOwnX11, host, "ForwardX11").value)).value_or(false);
    DialogRequest request;
    request.name = u"HostDialog"_s;
    request.title = host;
    request.text = QCoreApplication::translate("Muxora", "What you leave empty comes from the rest of the configuration, or else is as usual.");
    if (const auto place = ssh::analyze(docs, host, {}).target; !place.file.isEmpty())
        request.text += u"\n"_s + QCoreApplication::translate("Muxora", "This is from %1.").arg(native(place.file));
    if (!others.isEmpty())
        request.text += u"\n"_s + QCoreApplication::translate("Muxora", "It also has these options, which stay as they are: %1").arg(others.join(u", "_s));
    request.fields = fieldsFor(before, effectiveX11);
    request.acceptText = QCoreApplication::translate("Muxora", "Save");
    const auto changes = [host, before, effectiveX11, stillX11WhenRemoved](const QVariantMap& fields, QString* problem) {
        const Values now = entered(fields, before, effectiveX11, stillX11WhenRemoved, problem);
        const bool toggledX11 = fields.value(x11Field).toBool() != effectiveX11;
        QList<ssh::Operation> result;
        for (const QString& keyword : single + session_options::keywords()) {
            if (now.value(keyword) != before.value(keyword) || (keyword == x11Field && toggledX11))
                result << ssh::SetOption{host, option(keyword, now.value(keyword))};
        }
        return result;
    };
    request.problem = [docs, protectedList, changes](const QVariantMap& fields) {
        QString problem;
        const auto operations = changes(fields, &problem);
        return problem.isEmpty() ? problemOf(docs, ssh::plan(docs, operations, protectedList)) : problem;
    };
    request.accepted = [self = QPointer(this), docs, changes](const QVariantMap& fields) {
        QString problem;
        if (self)
            self->propose({docs, changes(fields, &problem)});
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
        self->propose({.before = docs, .operations = {rename}, .written = [self, host, to = rename.to] {
            if (!self->read().aliases.contains(host)) // Else another block still has it.
                emit self->renamed(host, to);
        }});
    };
    open(std::move(request));
}

void ConfigEditor::remove(const QString& host)
{
    propose({.before = read(), .operations = {ssh::RemoveHost{host, -1}}, .shown = true});
}

void ConfigEditor::propose(const Change& change)
{
    const ssh::Plan plan = ssh::plan(change.before, change.operations, options().protectedFiles);
    if (const QString problem = problemOf(change.before, plan); !problem.isEmpty())
        tell(problem);
    else if (!plan.shared.isEmpty() && !change.together)
        askAboutOthers(change, plan);
    else if (plan.issue == ssh::Issue::NeedsMove)
        askToMove(change, plan);
    else if (plan.issue == ssh::Issue::ChooseScope)
        askWhereToRename(change, plan);
    else if (!plan.changes.isEmpty())
        confirm(change.before, plan, change.shown || windows_.settings().value(confirmWrites).toBool(),
                [this, change] { return ssh::write(change.before, change.operations, options()); }, change.written);
}

void ConfigEditor::askAboutOthers(const Change& change, const ssh::Plan& plan)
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
        self->propose(next);
    };
    open(std::move(request));
}

void ConfigEditor::askToMove(const Change& change, const ssh::Plan& plan)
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
        self->propose(next);
    };
    open(std::move(request));
}

void ConfigEditor::askWhereToRename(const Change& change, const ssh::Plan& plan)
{
    DialogRequest request;
    request.name = u"RenameScopeDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Rename the host");
    request.text = QCoreApplication::translate("Muxora", "The configuration has several blocks for this host.");
    request.fields = {{.id = choiceField, .label = QCoreApplication::translate("Muxora", "Rename it"), .kind = DialogField::Kind::Choice, .value = -1,
                       .choices = {{QCoreApplication::translate("Muxora", "In all of them"), -1}}}};
    for (qsizetype i = 0; i < plan.occurrences.size(); ++i)
        request.fields.first().choices << QPair(QCoreApplication::translate("Muxora", "Only here: %1").arg(placeText(plan.occurrences[i])), QVariant(int(i)));
    request.accepted = [self = QPointer(this), change](const QVariantMap& values) {
        if (!self)
            return;
        Change next = change;
        const int only = values.value(choiceField).toInt();
        auto& rename = std::get<ssh::RenameHost>(next.operations.first());
        rename.scope = only < 0 ? ssh::Scope::All : ssh::Scope::One;
        rename.occurrence = std::max(only, 0);
        self->propose(next);
    };
    open(std::move(request));
}

void ConfigEditor::confirm(const ssh::Documents& before, const ssh::Plan& plan, bool ask, const std::function<ssh::Result()>& write,
                           const std::function<void()>& written)
{
    const auto proceed = [self = QPointer(this), write, written](const QVariantMap&) {
        if (!self)
            return;
        if (!allowed(self->windows_.settings())) { // The user has just turned it off.
            self->tell(QCoreApplication::translate("Muxora", "Nothing was written, as changing the OpenSSH configuration is turned off."));
            return;
        }
        QDir().mkpath(QFileInfo(self->catalog_.configFile()).absolutePath());
        const ssh::Result result = write();
        const bool done = result.status == ssh::Status::Written || (result.status == ssh::Status::BackupFailed && !result.written.isEmpty());
        if (done && written)
            written();
        switch (result.status) {
        case ssh::Status::Written:
            break;
        case ssh::Status::Conflict:
            self->tell(conflictText(result.conflicts));
            break;
        case ssh::Status::Blocked:
            self->tell(QCoreApplication::translate("Muxora", "Nothing was written, as the configuration has changed meanwhile."));
            break;
        case ssh::Status::BackupFailed:
            self->tell(done ? QCoreApplication::translate("Muxora", "Old backups cannot be deleted in %1.").arg(native(self->backups_))
                            : QCoreApplication::translate("Muxora", "Nothing was written, as there can be no backup in %1.").arg(native(self->backups_)));
            break;
        case ssh::Status::ReplaceFailed:
            self->tell(QCoreApplication::translate("Muxora", "The OpenSSH configuration cannot be written. It is as it was."));
            break;
        case ssh::Status::RestoreFailed:
            self->tell(QCoreApplication::translate("Muxora", "Only a part of the OpenSSH configuration could be written. What was in it before is in %1.").arg(native(self->backups_)));
            break;
        }
    };
    if (!ask) {
        proceed({});
        return;
    }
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
    request.accepted = proceed;
    open(std::move(request));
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
    confirm(docs, plan, true, [this, docs, bytes = plan.changes] { return ssh::replace(docs, bytes, options()); }, [this, docs] {
        // One write renames at most one host.
        QStringList from = docs.aliases, to = read().aliases;
        from.removeIf([&](const QString& name) { return to.contains(name); });
        to.removeIf([&](const QString& name) { return docs.aliases.contains(name); });
        if (from.size() == 1 && to.size() == 1)
            emit renamed(from.first(), to.first());
    });
}

} // namespace muxora
