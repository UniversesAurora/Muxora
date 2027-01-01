#include "control/session_control.hpp"

#include "control/terminal_control.hpp"
#include "control/terminal_info.hpp"
#include "sessions/session_options.hpp"
#include "sessions/session_tree.hpp"
#include "sessions/ssh_config/ssh_config_edit.hpp"
#include "ssh/ssh_config.hpp"
#include "terminal/connection_icons.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/command_registry.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QDir>
#include <QJsonArray>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto localTerminalType = u"terminal.local"_s;
const auto remoteTerminalType = u"terminal.ssh"_s;
const auto profileKey = u"profile"_s;
const auto targetKey = u"target"_s;
const auto directoryKey = u"directory"_s;
const auto x11Option = u"ForwardX11"_s;
const auto allowEditingSetting = u"ssh.config.allowEditing"_s;
const auto protectedFilesSetting = u"ssh.config.protectedFiles"_s;

QString allowEditingError()
{
    return u"Changing hosts in the OpenSSH configuration is turned off. The setting ssh.config.allowEditing turns it on."_s;
}

QString missingSessionError(const AppSessionStore& store, const QString& id, const QString& reference, bool deleting = false)
{
    const bool wasDeleted = std::ranges::any_of(store.deleted(), [&](const AppSessionStore::Deleted& d) { return d.session.id == id; });
    return wasDeleted
        ? u"\"%1\" %2 deleted. It can be restored from \"Deleted sessions\"."_s.arg(reference, deleting ? u"is already"_s : u"was"_s)
        : u"There is no saved session \"%1\". session_list lists them."_s.arg(reference);
}

QString targetRules(const QString& kind)
{
    if (kind == u"telnet" || kind == u"raw")
        return u"Invalid %1 target: \"host\" is a hostname or IP without user, port or spaces, and \"port\" is 1..65535."_s.arg(kind);
    if (kind == u"serial") {
        return u"Invalid serial target: \"serialPort\" is a port name without spaces (such as \"COM3\"), \"baudRate\" > 0, "
               "\"dataBits\" 5..8, \"parity\" none/even/odd/space/mark, \"stopBits\" 1/1.5/2, \"flowControl\" none/hardware/software."_s;
    }
    return u"Invalid SSH target: \"host\" is a hostname or IP without user, port or spaces; \"port\" is 1..65535 (or 0 for default); "
           "\"user\" has no spaces or \":\"; \"jumps\" are \"[user@]host[:port]\"; \"proxy\" is \"socks5://[user@]host:port\" (or socks4/http); "
           "a password is not part of a session: it is given at the login."_s;
}

std::optional<ssh::Documents> systemSshDocuments(const SessionCatalog& catalog)
{
    return catalog.usesSystemConfig() ? std::optional(ssh::Documents::read(SshConfig::systemDirectory() + u"/ssh_config"_s)) : std::nullopt;
}

QString effectiveHostAddress(const ssh::HostInspection& inspection, const QString& alias)
{
    QString host, user;
    int port = 0;
    for (const ssh::EffectiveOption& option : inspection.options) {
        if (option.key == "hostname" && host.isEmpty()) host = ssh::expandStaticHostName(option.words.value(0), alias);
        else if (option.key == "user" && user.isEmpty()) user = option.words.value(0);
        else if (option.key == "port" && port == 0) port = option.words.value(0).toInt();
    }
    return SshTarget{.host = host.isEmpty() ? alias : host, .user = user, .port = port == 22 ? 0 : port}.text();
}

bool effectiveHostX11(const ssh::HostInspection& inspection)
{
    for (const ssh::EffectiveOption& option : inspection.options) {
        if (option.key == "forwardx11")
            return session_options::parseFlag(option.words.value(0)).value_or(false);
    }
    return false;
}

void collectTreeSessions(const QList<AppSessionStore::Node>& nodes,
                         const QMap<QString, AppSessionStore::Session>& sessions,
                         const QStringList& folders,
                         QList<SessionEntry>& out)
{
    const QString folder = folders.join(u'/');
    for (const AppSessionStore::Node& node : nodes) {
        if (node.id.isEmpty()) {
            collectTreeSessions(node.children, sessions, folders + QStringList{node.name}, out);
        } else if (const auto found = sessions.constFind(node.id); found != sessions.constEnd()) {
            out.append({SessionCatalog::reference(found->id), found->name, folder, sessionKind(found->target),
                        session_target::text(found->target), found->favorite});
        }
    }
}

session_tree::Path ensureFolderPath(QList<AppSessionStore::Node>& tree, const QStringList& parts)
{
    session_tree::Path current;
    for (const QString& raw : parts) {
        const QString name = raw.trimmed();
        const auto* siblings = current.isEmpty() ? &tree : &session_tree::at(tree, current)->children;
        int at = -1;
        for (int i = 0; i < siblings->size(); ++i) {
            if (siblings->at(i).id.isEmpty() && siblings->at(i).name == name) {
                at = i;
                break;
            }
        }
        if (at < 0) {
            session_tree::append(tree, current, {.name = name});
            siblings = current.isEmpty() ? &tree : &session_tree::at(tree, current)->children;
            at = int(siblings->size()) - 1;
        }
        current.append(at);
    }
    return current;
}

std::optional<SavedSessionResult> saveOpenSshHost(const SshHost* before,
                                                  AppSessionStore::Session after,
                                                  SessionCatalog& catalog,
                                                  WindowManager& windows,
                                                  const SaveHostCallback& saveHost,
                                                  QString* error)
{
    if (!validateSessionExtras(windows, true, true, after.icon, after.color, after.settings, error))
        return std::nullopt;

    AppSessionStore::Session beforeConfig;
    if (before) {
        beforeConfig = before->session;
        beforeConfig.options.insert(x11Option, QJsonArray{before->forwardX11 ? u"yes"_s : u"no"_s});
    }
    const bool hasConfigEdit = !before || after.name != beforeConfig.name
        || after.target != beforeConfig.target || after.options != beforeConfig.options;
    if (hasConfigEdit && !allowEditingSshConfig(windows.settings())) {
        *error = allowEditingError();
        return std::nullopt;
    }

    HostEditResult configResult{HostEditResult::Outcome::Written};
    if (hasConfigEdit) {
        configResult = saveHost ? saveHost(before ? before->session.name : QString(), after)
                                : HostEditResult{HostEditResult::Outcome::Failed};
        if (configResult.outcome == HostEditResult::Outcome::Failed) {
            *error = configResult.error.isEmpty() ? u"Could not update the OpenSSH configuration."_s : configResult.error;
            return std::nullopt;
        }
    }

    const QString targetAlias = (!before || configResult.outcome == HostEditResult::Outcome::Written) ? after.name : before->session.name;
    const QString hostRef = SessionCatalog::hostReference(targetAlias);

    if (before || configResult.outcome == HostEditResult::Outcome::Written) {
        const AppSessionStore::Session prev = before ? before->session : AppSessionStore::Session{};
        if (after.favorite != prev.favorite && !catalog.setFavorite(hostRef, after.favorite, error)) return std::nullopt;
        if (after.color != prev.color && !catalog.setColor(hostRef, after.color, error)) return std::nullopt;
        if (after.icon != prev.icon && !catalog.setIcon(hostRef, after.icon, error)) return std::nullopt;
        QStringList keys = prev.settings.keys() + after.settings.keys();
        keys.removeDuplicates();
        for (const QString& key : std::as_const(keys)) {
            if (prev.settings[key] != after.settings[key] && !catalog.setSetting(hostRef, key, after.settings[key], error))
                return std::nullopt;
        }
    }
    return SavedSessionResult{hostRef, configResult.outcome == HostEditResult::Outcome::Written};
}

} // namespace

QString remoteSessionReference(const TabOptions& options)
{
    return options.contentType == remoteTerminalType ? options.state.value(targetKey).toString() : QString();
}

bool allowEditingSshConfig(const SettingsRegistry& settings)
{
    return settings.value(allowEditingSetting).toBool();
}

QStringList protectedSshConfigFiles(const SettingsRegistry& settings)
{
    QStringList files;
    for (const QJsonValue pattern : settings.value(protectedFilesSetting).toArray()) {
        const QString text = pattern.toString();
        files << (text.startsWith("~/"_L1) || text.startsWith("~\\"_L1) ? QDir::homePath() + text.mid(1) : text);
    }
    return files;
}

QString sessionKind(const SessionTarget& target)
{
    if (std::holds_alternative<TelnetTarget>(target)) return u"telnet"_s;
    if (std::holds_alternative<RawTarget>(target)) return u"raw"_s;
    if (std::holds_alternative<SerialTarget>(target)) return u"serial"_s;
    return u"ssh"_s;
}

QString sessionFolder(const QList<AppSessionStore::Node>& tree, const QString& sessionId)
{
    const session_tree::Path path = session_tree::find(tree, sessionId);
    return path.size() <= 1 ? QString() : session_tree::names(tree, path.first(path.size() - 1)).join(u'/');
}

QList<SessionEntry> listSessions(const SessionCatalog& catalog, const ProfileCatalog* profiles)
{
    QList<SessionEntry> all;
    collectTreeSessions(catalog.sessions().tree(), catalog.sessions().sessions(), {}, all);
    if (!catalog.hosts().names().isEmpty()) {
        const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
        const auto sysDocs = systemSshDocuments(catalog);
        for (const QString& host : catalog.hosts().names()) {
            const ssh::HostInspection inspection = ssh::inspectHost(docs, host, sysDocs ? &*sysDocs : nullptr);
            all.append({SessionCatalog::hostReference(host), host, {}, u"ssh_config"_s,
                        effectiveHostAddress(inspection, host), catalog.hostFavorite(host)});
        }
    }
    if (profiles) {
        const TerminalProfile* preferred = profiles->preferred();
        for (const TerminalProfile& profile : profiles->profiles())
            all.append({profile.id, profile.name, {}, u"local"_s, profile.commandLine, false, preferred && profile.id == preferred->id});
    }
    return all;
}

QJsonObject sessionEntryToJson(const SessionEntry& entry)
{
    QJsonObject shown{{u"reference"_s, entry.reference}, {u"name"_s, entry.name}, {u"kind"_s, entry.kind}};
    if (!entry.folder.isEmpty()) shown.insert("folder"_L1, entry.folder);
    if (entry.kind == u"local") {
        shown.insert("command"_L1, entry.address);
        if (entry.defaultLocal) shown.insert("default"_L1, true);
    } else {
        shown.insert("address"_L1, entry.address);
    }
    if (entry.favorite) shown.insert("favorite"_L1, true);
    return shown;
}

QJsonObject localProfileToJson(const TerminalProfile& profile, bool isDefault, QLatin1StringView idKey)
{
    QJsonObject out{{idKey, profile.id}, {u"name"_s, profile.name}, {u"kind"_s, u"local"_s},
                    {u"command"_s, profile.commandLine}, {u"default"_s, isDefault}};
    if (!profile.directory.isEmpty()) out.insert("startingDirectory"_L1, profile.directory);
    if (!profile.icon.isEmpty()) out.insert("icon"_L1, profile.icon);
    if (!profile.color.isEmpty()) out.insert("color"_L1, profile.color);
    if (!profile.settings.isEmpty()) out.insert("settings"_L1, profile.settings);
    return out;
}

std::optional<SshHost> inspectSshHost(const SessionCatalog& catalog, const QStringList& protectedPatterns,
                                      bool allowEditing, const QString& alias)
{
    if (!catalog.hosts().names().contains(alias))
        return std::nullopt;
    const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
    const auto sysDocs = systemSshDocuments(catalog);
    const ssh::HostInspection inspection = ssh::inspectHost(docs, alias, sysDocs ? &*sysDocs : nullptr);

    SshHost result;
    result.session.name = alias;
    result.address = effectiveHostAddress(inspection, alias);
    if (!inspection.definitions.isEmpty())
        result.file = inspection.definitions.first().location.file;
    result.readOnly = !allowEditing || !ssh::protectedHost(docs, alias, protectedPatterns).isEmpty();
    result.forwardX11 = effectiveHostX11(inspection);

    SshTarget target;
    const QStringList known = QStringList{u"HostName"_s, u"User"_s, u"Port"_s, u"ProxyJump"_s} + session_options::keywords();
    for (const ssh::Option& option : ssh::ownOptions(docs, alias)) {
        const QString written = QString::fromUtf8(option.keyword);
        const auto match = std::ranges::find_if(known, [&](const QString& k) { return k.compare(written, Qt::CaseInsensitive) == 0; });
        if (match == known.end()) {
            result.otherOptions << written;
            continue;
        }
        const QString first = QString::fromUtf8(option.values.value(0));
        if (*match == u"HostName") target.host = first;
        else if (*match == u"User") target.user = first;
        else if (*match == u"Port") target.port = first.toInt();
        else if (*match == u"ProxyJump") {
            const QString trimmed = first.trimmed();
            target.jumps = (trimmed.isEmpty() || trimmed == u"none") ? QStringList{} : QString(trimmed).remove(u' ').split(u',', Qt::SkipEmptyParts);
        } else if (*match != x11Option) {
            QJsonArray values = result.session.options[*match].toArray();
            for (const QByteArray& raw : option.values)
                values.append(QString::fromUtf8(raw));
            result.session.options.insert(*match, values);
        }
    }
    result.session.target = std::move(target);
    result.session.icon = catalog.hostIcon(alias);
    result.session.color = catalog.hostColor(alias);
    result.session.favorite = catalog.hostFavorite(alias);
    result.session.settings = catalog.hostSettings(alias);
    return result;
}

std::optional<SshHost> inspectConfiguredHost(const SessionCatalog& catalog, const SettingsRegistry& settings,
                                             const QString& reference)
{
    const QString alias = catalog.configuredHost(reference);
    if (alias.isEmpty())
        return std::nullopt;
    QStringList protectedList = protectedSshConfigFiles(settings);
    protectedList << catalog.managedConfigFile();
    return inspectSshHost(catalog, protectedList, allowEditingSshConfig(settings), alias);
}

QJsonObject sessionToJson(const AppSessionStore::Session& session, const QString& reference,
                          const QString& folder, bool forwardX11, const SshHost* host)
{
    const QString kind = host ? u"ssh_config"_s : sessionKind(session.target);
    QJsonObject out = session_target::toJson(session.target);
    if (kind == u"serial")
        out.insert(u"serialPort"_s, out.take(u"port"_s));
    if (host && out["host"_L1].toString().isEmpty())
        out.remove("host"_L1);
    out.insert(u"reference"_s, reference);
    out.insert(u"name"_s, session.name);
    out.insert(u"kind"_s, kind);
    if (host) {
        out.insert(u"address"_s, host->address);
        out.insert(u"read_only"_s, host->readOnly);
        if (!host->file.isEmpty()) out.insert(u"file"_s, host->file);
        if (!host->otherOptions.isEmpty()) out.insert(u"otherOptions"_s, QJsonArray::fromStringList(host->otherOptions));
    } else {
        out.insert(u"folder"_s, folder);
    }
    out.insert(u"favorite"_s, session.favorite);
    if (std::holds_alternative<SshTarget>(session.target)) {
        out.insert(u"forwardX11"_s, forwardX11);
        QJsonObject further = session.options;
        further.remove("ForwardX11"_L1);
        if (const QStringList lines = session_options::lines(further); !lines.isEmpty())
            out.insert(u"options"_s, QJsonArray::fromStringList(lines));
        if (!host) {
            if (!session.alias.isEmpty()) out.insert(u"alias"_s, session.alias);
            out.insert(u"synced"_s, session.synced);
        }
    }
    if (!session.icon.isEmpty()) out.insert(u"icon"_s, session.icon);
    if (!session.color.isEmpty()) out.insert(u"color"_s, session.color);
    if (!session.settings.isEmpty()) out.insert(u"settings"_s, session.settings);
    return out;
}

std::optional<QJsonObject> readSessionDetails(const SessionCatalog& catalog, const ProfileCatalog* profiles,
                                              const SettingsRegistry& settings, const QString& rawReference,
                                              QString* error)
{
    const QString reference = rawReference.trimmed();
    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        const auto found = catalog.sessions().sessions().constFind(id);
        if (found == catalog.sessions().sessions().constEnd()) {
            *error = missingSessionError(catalog.sessions(), id, reference);
            return std::nullopt;
        }
        const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
        return sessionToJson(*found, reference, sessionFolder(catalog.sessions().tree(), id),
                             session_options::effectiveX11(*found, docs));
    }
    if (reference.startsWith("host::"_L1)) {
        const auto host = inspectConfiguredHost(catalog, settings, reference);
        if (!host) {
            *error = u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6));
            return std::nullopt;
        }
        return sessionToJson(host->session, reference, {}, host->forwardX11, &*host);
    }
    if (profiles) {
        if (const TerminalProfile* p = profiles->find(reference)) {
            const TerminalProfile* preferred = profiles->preferred();
            return localProfileToJson(*p, preferred && preferred->id == p->id);
        }
    }
    *error = profiles
        ? u"There is no session, OpenSSH host or local profile \"%1\". session_list without reference lists them."_s.arg(reference)
        : u"There is no session or OpenSSH host \"%1\"."_s.arg(reference);
    return std::nullopt;
}

std::optional<AppSessionStore::Session> parseSessionFields(const QJsonObject& given, const QJsonObject& base,
                                                           QString* folder, QString* kindOut, QString* error)
{
    static const QSet<QString> readOnly{u"reference"_s, u"address"_s, u"file"_s, u"read_only"_s, u"otherOptions"_s};
    static const QSet<QString> common{u"name"_s, u"kind"_s, u"folder"_s, u"favorite"_s, u"icon"_s, u"color"_s, u"settings"_s};
    static const QSet<QString> sshFields{u"host"_s, u"port"_s, u"user"_s, u"jumps"_s, u"proxy"_s, u"forwardX11"_s, u"options"_s, u"alias"_s, u"synced"_s};
    static const QSet<QString> tcpFields{u"host"_s, u"port"_s};
    static const QSet<QString> serialFields{u"serialPort"_s, u"baudRate"_s, u"dataBits"_s, u"parity"_s, u"stopBits"_s, u"flowControl"_s};
    static const QSet<QString> hostFields{u"name"_s, u"kind"_s, u"favorite"_s, u"icon"_s, u"color"_s, u"settings"_s,
                                          u"host"_s, u"port"_s, u"user"_s, u"jumps"_s, u"forwardX11"_s, u"options"_s};
    static const QSet<QString> allFields = common | sshFields | serialFields | readOnly;

    const auto fail = [&](QString message) -> std::optional<AppSessionStore::Session> {
        *error = std::move(message);
        return std::nullopt;
    };

    if (given.isEmpty())
        return fail(u"Give at least one field in \"session\"."_s);
    QJsonObject json = base;
    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!allFields.contains(it.key()))
            return fail(u"Unknown field \"%1\". A password is not part of a session: it is given at the login."_s.arg(it.key()));
        if (readOnly.contains(it.key())) {
            if (*it != base[it.key()])
                return fail(u"Field \"%1\" is read-only."_s.arg(it.key()));
        } else if (it->isNull()) {
            json.remove(it.key());
        } else if (it->isObject() && (json[it.key()].isObject() || !json.contains(it.key()))) {
            QJsonObject sub = json[it.key()].toObject();
            const QJsonObject patch = it->toObject();
            for (auto sit = patch.begin(); sit != patch.end(); ++sit) {
                if (sit->isNull()) sub.remove(sit.key());
                else sub.insert(sit.key(), *sit);
            }
            json.insert(it.key(), sub);
        } else {
            json.insert(it.key(), *it);
        }
    }

    if (json.contains("kind"_L1) && !json["kind"_L1].isString())
        return fail(u"Field \"kind\" must be a string."_s);
    const QString kind = json["kind"_L1].toString(u"ssh"_s);
    const QSet<QString> allowed = kind == u"ssh" ? (common | sshFields)
        : (kind == u"telnet" || kind == u"raw")  ? (common | tcpFields)
        : kind == u"serial"                      ? (common | serialFields)
        : kind == u"ssh_config"                  ? hostFields
                                                 : QSet<QString>{};
    if (allowed.isEmpty())
        return fail(u"Field \"kind\" must be \"ssh\", \"telnet\", \"raw\", \"serial\" or \"ssh_config\"."_s);

    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!readOnly.contains(it.key()) && !allowed.contains(it.key()))
            return fail(u"Field \"%1\" is not used for kind \"%2\"."_s.arg(it.key(), kind));
    }
    for (const QString& key : json.keys()) {
        if (!allowed.contains(key))
            json.remove(key);
    }

    const auto str = [&](QLatin1StringView key, QString* out) {
        if (!json.contains(key)) {
            *out = {};
            return true;
        }
        if (!json[key].isString()) {
            *error = u"Field \"%1\" must be a string."_s.arg(key);
            return false;
        }
        *out = json[key].toString();
        return true;
    };
    const auto flag = [&](QLatin1StringView key, bool fallback, bool* out) {
        if (!json.contains(key)) {
            *out = fallback;
            return true;
        }
        if (!json[key].isBool()) {
            *error = u"Field \"%1\" must be a boolean."_s.arg(key);
            return false;
        }
        *out = json[key].toBool();
        return true;
    };
    const auto strs = [&](QLatin1StringView key, QStringList* out) {
        if (!json[key].isArray()) {
            *error = u"Field \"%1\" must be an array of strings."_s.arg(key);
            return false;
        }
        out->clear();
        for (const QJsonValue& item : json[key].toArray()) {
            if (!item.isString()) {
                *error = u"Every item in \"%1\" must be a string."_s.arg(key);
                return false;
            }
            *out << item.toString();
        }
        return true;
    };

    AppSessionStore::Session session;
    QString rawName;
    if (!str("name"_L1, &rawName))
        return std::nullopt;
    session.name = rawName.trimmed();
    if (session.name.isEmpty())
        return fail(u"Field \"name\" is required."_s);
    if (folder) {
        if (!str("folder"_L1, folder))
            return std::nullopt;
    } else if (json.contains("folder"_L1)) {
        QString unused;
        if (!str("folder"_L1, &unused))
            return std::nullopt;
    }
    if (kindOut)
        *kindOut = kind;

    for (const auto key : {"host"_L1, "user"_L1, "proxy"_L1, "serialPort"_L1}) {
        if (json.contains(key)) {
            QString text;
            if (!str(key, &text))
                return std::nullopt;
            json.insert(key, text.trimmed());
        }
    }
    std::optional<QStringList> jumps;
    if (json.contains("jumps"_L1)) {
        QStringList parsedJumps;
        if (!strs("jumps"_L1, &parsedJumps))
            return std::nullopt;
        jumps = std::move(parsedJumps);
        json.insert(u"jumps"_s, QJsonArray::fromStringList(*jumps));
    }

    if (kind == u"ssh_config") {
        const int port = json["port"_L1].toInt(json.contains("port"_L1) ? -1 : 0);
        if (port < 0 || port > 65535)
            return fail(u"Field \"port\" must be an integer in 0..65535."_s);
        session.target = SshTarget{.host = json["host"_L1].toString(), .user = json["user"_L1].toString(), .port = port, .jumps = jumps};
    } else {
        QJsonObject targetJson = json;
        if (kind == u"ssh") targetJson.remove("kind"_L1);
        else if (kind == u"serial") targetJson.insert(u"port"_s, targetJson.take("serialPort"_L1));
        const auto target = session_target::fromJson(targetJson);
        if (!target)
            return fail(targetRules(kind));
        session.target = *target;
    }

    if (kind == u"ssh" || kind == u"ssh_config") {
        if (json.contains("options"_L1)) {
            QStringList optionLines;
            if (!strs("options"_L1, &optionLines))
                return std::nullopt;
            QString optError;
            const auto parsed = session_options::read(optionLines.join(u'\n'), &optError);
            if (!parsed)
                return fail(u"Invalid \"options\": %1 (use \"forwardX11\" for ForwardX11)."_s.arg(optError));
            session.options = *parsed;
        }
        if (json.contains("forwardX11"_L1)) {
            bool forward = false;
            if (!flag("forwardX11"_L1, false, &forward))
                return std::nullopt;
            session.options.insert(x11Option, QJsonArray{forward ? u"yes"_s : u"no"_s});
        }
        QString rawAlias;
        if (!str("alias"_L1, &rawAlias) || !flag("synced"_L1, true, &session.synced))
            return std::nullopt;
        session.alias = rawAlias.trimmed();
    } else {
        session.synced = false;
    }

    if (!str("icon"_L1, &session.icon) || !str("color"_L1, &session.color) || !flag("favorite"_L1, false, &session.favorite))
        return std::nullopt;
    if (json.contains("settings"_L1)) {
        if (!json["settings"_L1].isObject())
            return fail(u"Field \"settings\" must be an object."_s);
        session.settings = json["settings"_L1].toObject();
    }
    return session;
}

bool validateSessionExtras(WindowManager& windows, bool allowsSshCategory, bool allowsRemoteTerminalType,
                           const QString& icon, const QString& color, QJsonObject& settings, QString* error)
{
    if (!color.isEmpty() && !windows.tabColorPreset(color)) {
        QStringList ids;
        for (const TabColorPreset& preset : windows.tabAppearance().colors)
            ids << preset.id;
        *error = u"Field \"color\" must be \"\" or one of: %1."_s.arg(ids.join(u", "_s));
        return false;
    }
    if (!icon.isEmpty() && !connectionIconIds().contains(icon)) {
        *error = u"Field \"icon\" is not a known icon id (use \"\" for automatic, a symbol such as \"server\", or \"os/ubuntu\")."_s;
        return false;
    }
    const SettingsRegistry& registry = windows.settings();
    for (const QString& key : settings.keys()) {
        const SettingDefinition* def = registry.find(key);
        if (!def) {
            *error = u"Unknown setting \"%1\" in \"settings\"."_s.arg(key);
            return false;
        }
        if (!def->perContent
            || (!allowsSshCategory && (def->category == "ssh"_L1 || def->category.startsWith("ssh/"_L1)))
            || (!allowsRemoteTerminalType && def->id == "terminal.type"_L1)) {
            *error = u"Setting \"%1\" cannot be set per session of this kind."_s.arg(key);
            return false;
        }
        if (QString detail; !SettingsRegistry::valid(*def, settings[key], &detail)) {
            *error = u"Setting \"%1\" is invalid: %2"_s.arg(key, detail);
            return false;
        }
        if (settings[key] == registry.value(key))
            settings.remove(key);
    }
    return true;
}

QString saveSession(SessionCatalog& catalog, WindowManager& windows,
                    AppSessionStore::Session after, const QString& folder, QString* error)
{
    AppSessionStore& store = catalog.sessions();
    const bool isNew = after.id.isEmpty();
    AppSessionStore::Session before;
    if (!isNew) {
        const auto found = store.sessions().constFind(after.id);
        if (found == store.sessions().constEnd()) {
            *error = u"There is no saved session \"%1\". session_list lists them."_s.arg(SessionCatalog::reference(after.id));
            return {};
        }
        before = *found;
        after.bytes = before.bytes;
        after.syncSnapshot = before.syncSnapshot;
        after.syncConflict = before.syncConflict;
    }

    if (const auto* ssh = std::get_if<SshTarget>(&after.target)) {
        const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
        if (const QJsonArray x11 = after.options.take(x11Option).toArray(); !x11.isEmpty()) {
            const bool effectiveBefore = isNew ? session_options::inheritedX11(docs, ssh->host) : session_options::effectiveX11(before, docs);
            session_options::applyX11(after.options, before.options, x11.first().toString() == u"yes", effectiveBefore, docs, ssh->host);
        }
        if (!after.alias.isEmpty() && !ssh::isAlias(after.alias)) {
            *error = u"Field \"alias\" cannot be used as an OpenSSH host alias: \"%1\"."_s.arg(after.alias);
            return {};
        }
        if (!after.alias.isEmpty() && after.alias != before.alias && catalog.aliasTaken(after.alias, before.id)) {
            *error = u"Field \"alias\" is already used by another session or OpenSSH host: \"%1\"."_s.arg(after.alias);
            return {};
        }
    }

    if (!validateSessionExtras(windows, std::holds_alternative<SshTarget>(after.target), true,
                               after.icon, after.color, after.settings, error))
        return {};

    const QString trimmedFolder = folder.trimmed();
    const QStringList folderParts = trimmedFolder.isEmpty() ? QStringList{} : trimmedFolder.split(u'/');
    if (std::ranges::any_of(folderParts, [](const QString& part) { return part.trimmed().isEmpty(); })) {
        *error = u"Field \"folder\" cannot have empty names around \"/\"."_s;
        return {};
    }

    if (isNew) {
        after.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!store.insert({after}, error))
            return {};
    } else if (after != before && !store.update(before, after, error)) {
        return {};
    }

    if (!isNew || !folderParts.isEmpty()) {
        QList<AppSessionStore::Node> tree = store.tree();
        const session_tree::Path folderPath = ensureFolderPath(tree, folderParts);
        const session_tree::Path current = session_tree::find(tree, after.id);
        if (!current.isEmpty() && current.first(current.size() - 1) != folderPath)
            session_tree::move(tree, current, folderPath);
        if (tree != store.tree() && !store.setTree(tree, error))
            return {};
    }
    return SessionCatalog::reference(after.id);
}

std::optional<SavedSessionResult> createOrUpdateSession(SessionCatalog& catalog, const ProfileCatalog* profiles,
                                                        WindowManager& windows, const QString& rawReference,
                                                        const QJsonObject& given, const SaveHostCallback& saveHost,
                                                        QString* error)
{
    const QString reference = rawReference.trimmed();
    QString folder, kind;

    if (reference.isEmpty()) {
        auto parsed = parseSessionFields(given, {}, &folder, &kind, error);
        if (!parsed)
            return std::nullopt;
        if (kind == u"ssh_config")
            return saveOpenSshHost(nullptr, std::move(*parsed), catalog, windows, saveHost, error);
        const QString savedRef = saveSession(catalog, windows, std::move(*parsed), folder, error);
        if (savedRef.isEmpty())
            return std::nullopt;
        return SavedSessionResult{savedRef, true};
    }

    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        const auto found = catalog.sessions().sessions().constFind(id);
        if (found == catalog.sessions().sessions().constEnd()) {
            *error = missingSessionError(catalog.sessions(), id, reference);
            return std::nullopt;
        }
        const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
        const QJsonObject base = sessionToJson(*found, reference, sessionFolder(catalog.sessions().tree(), id),
                                               session_options::effectiveX11(*found, docs));
        auto after = parseSessionFields(given, base, &folder, &kind, error);
        if (!after)
            return std::nullopt;
        if (kind == u"ssh_config") {
            *error = u"A saved session cannot be changed to \"ssh_config\"."_s;
            return std::nullopt;
        }
        after->id = id;
        if (saveSession(catalog, windows, std::move(*after), folder, error).isEmpty())
            return std::nullopt;
        return SavedSessionResult{reference, true};
    }

    if (reference.startsWith("host::"_L1)) {
        const auto host = inspectConfiguredHost(catalog, windows.settings(), reference);
        if (!host) {
            *error = u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6));
            return std::nullopt;
        }
        const QJsonObject base = sessionToJson(host->session, reference, {}, host->forwardX11, &*host);
        auto after = parseSessionFields(given, base, nullptr, &kind, error);
        if (!after)
            return std::nullopt;
        if (kind != u"ssh_config") {
            *error = u"An OpenSSH configuration host cannot be changed to another kind."_s;
            return std::nullopt;
        }
        return saveOpenSshHost(&*host, std::move(*after), catalog, windows, saveHost, error);
    }

    if (profiles && profiles->find(reference)) {
        *error = u"Local terminal profiles are read-only here; use setting_write for settings."_s;
        return std::nullopt;
    }
    *error = u"There is no session or OpenSSH host \"%1\". session_list lists them."_s.arg(reference);
    return std::nullopt;
}

std::optional<DeletedSessionResult> removeSessionOrHost(SessionCatalog& catalog, const ProfileCatalog* profiles,
                                                        const SettingsRegistry& settings, const QString& rawReference,
                                                        const RemoveHostCallback& removeHost, QString* error)
{
    const QString reference = rawReference.trimmed();
    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        if (!catalog.sessions().sessions().contains(id)) {
            *error = missingSessionError(catalog.sessions(), id, reference, true);
            return std::nullopt;
        }
        if (!catalog.sessions().remove(id, error))
            return std::nullopt;
        return DeletedSessionResult{reference, true, true};
    }

    if (reference.startsWith("host::"_L1)) {
        if (catalog.configuredHost(reference).isEmpty()) {
            *error = u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6));
            return std::nullopt;
        }
        if (!allowEditingSshConfig(settings)) {
            *error = allowEditingError();
            return std::nullopt;
        }
        const HostEditResult removed = removeHost ? removeHost(catalog.configuredHost(reference))
                                                  : HostEditResult{HostEditResult::Outcome::Failed};
        if (removed.outcome == HostEditResult::Outcome::Failed) {
            *error = removed.error.isEmpty() ? u"This OpenSSH host cannot be deleted."_s : removed.error;
            return std::nullopt;
        }
        return DeletedSessionResult{reference, removed.outcome == HostEditResult::Outcome::Written, false};
    }

    if (profiles && profiles->find(reference)) {
        *error = u"Local terminal profiles cannot be deleted in Muxora: detected shells and Windows Terminal settings are read-only, and profiles can only be hidden."_s;
        return std::nullopt;
    }
    *error = profiles ? u"There is no session, OpenSSH host or local profile \"%1\". session_list lists them."_s.arg(reference)
                      : u"There is no session or OpenSSH host \"%1\"."_s.arg(reference);
    return std::nullopt;
}

std::optional<PreparedTerminalTab> remoteTerminalTab(const SessionCatalog& catalog, const QString& reference, const QString& directory)
{
    const auto server = catalog.find(reference);
    if (!server)
        return std::nullopt;
    const bool isSsh = std::holds_alternative<SshTarget>(server->target);
    QVariantMap state{{targetKey, reference}};
    if (!directory.isEmpty() && isSsh)
        state.insert(directoryKey, directory);
    return PreparedTerminalTab{{server->name, remoteTerminalType, state}, catalog.effectiveColor(reference), isSsh};
}

const TerminalProfile* findLocalProfile(const ProfileCatalog& profiles, const QString& idOrName)
{
    const QString wanted = idOrName.trimmed();
    if (wanted.isEmpty())
        return profiles.preferred();
    if (const TerminalProfile* byId = profiles.find(wanted))
        return byId;
    const auto named = std::ranges::find_if(profiles.profiles(), [&](const TerminalProfile& each) {
        return each.name.compare(wanted, Qt::CaseInsensitive) == 0;
    });
    return named == profiles.profiles().end() ? nullptr : &*named;
}

std::optional<PreparedTerminalTab> localTerminalTab(const ProfileCatalog& profiles, const QString& profileId, const QString& directory)
{
    const TerminalProfile* profile = profiles.find(profileId);
    if (!profile)
        return std::nullopt;
    QVariantMap state{{profileKey, profile->id}};
    if (!directory.isEmpty())
        state.insert(directoryKey, directory);
    return PreparedTerminalTab{{profile->name, localTerminalType, state}, profile->color, true};
}

TabId addTerminalTab(WindowManager& windows, WindowId window, const PreparedTerminalTab& prepared, GroupId group)
{
    const TabId tab = windows.addTab(window, prepared.options, group);
    if (!tab.isNull() && !prepared.color.isEmpty() && windows.tabColorPreset(prepared.color))
        windows.setTabColor(tab, prepared.color);
    return tab;
}

std::optional<OpenPlace> parseOpenPlace(const QString& text, bool allowTopBottom, QString* error)
{
    if (text.isEmpty() || text == u"tab") return OpenPlace::Tab;
    if (text == u"window") return OpenPlace::Window;
    if (text == u"left") return OpenPlace::Left;
    if (text == u"right") return OpenPlace::Right;
    if (text == u"up" || (allowTopBottom && text == u"top")) return OpenPlace::Up;
    if (text == u"down" || (allowTopBottom && text == u"bottom")) return OpenPlace::Down;
    if (error)
        *error = u"Field \"place\" must be \"tab\", \"window\", \"left\", \"right\", \"up\" or \"down\"."_s;
    return std::nullopt;
}

std::optional<CommandContext> resolveOpenContext(const WindowManager& windows, const QString& sourceWindow,
                                                 const QString& window, const QString& group,
                                                 const QString& tab, const QString& pane, QString* error)
{
    const LayoutModel& model = windows.model();
    const auto contextFor = [&](GroupId gid, TabId tid = {}, PaneId pid = {}) {
        CommandContext ctx;
        ctx.group = gid;
        ctx.window = model.group(gid)->windowId;
        ctx.tab = tid.isNull() ? model.group(gid)->activeTab : tid;
        if (const auto* record = model.tab(ctx.tab))
            ctx.pane = pid.isNull() ? record->activePane : pid;
        return ctx;
    };
    if (!pane.isEmpty()) {
        const PaneId pid(pane);
        const TabId tid = model.tabForPane(pid);
        if (pid.isNull() || tid.isNull()) {
            *error = u"There is no pane \"%1\"."_s.arg(pane);
            return std::nullopt;
        }
        return contextFor(model.groupForTab(tid), tid, pid);
    }
    if (!tab.isEmpty()) {
        const TabId tid(tab);
        if (tid.isNull() || !model.tab(tid)) {
            *error = u"There is no tab \"%1\"."_s.arg(tab);
            return std::nullopt;
        }
        return contextFor(model.groupForTab(tid), tid);
    }
    if (!group.isEmpty()) {
        const GroupId gid(group);
        if (gid.isNull() || !model.group(gid)) {
            *error = u"There is no group \"%1\"."_s.arg(group);
            return std::nullopt;
        }
        return contextFor(gid);
    }
    if (!window.isEmpty()) {
        const WindowId wid(window);
        if (wid.isNull() || !model.window(wid)) {
            *error = u"There is no window \"%1\"."_s.arg(window);
            return std::nullopt;
        }
        return windows.context(wid);
    }
    const WindowId source(sourceWindow);
    if (!sourceWindow.isEmpty() && (source.isNull() || !model.window(source))) {
        *error = u"Source window no longer exists."_s;
        return std::nullopt;
    }
    return windows.context(source);
}

PaneId placeTerminalPane(WindowManager& windows, const PreparedTerminalTab& prepared,
                         OpenPlace place, const CommandContext& context, QString* error)
{
    if (place == OpenPlace::Window || place == OpenPlace::Tab) {
        WindowId window = place == OpenPlace::Window ? windows.createWindow() : context.window;
        if (window.isNull() || !windows.model().window(window))
            window = windows.model().windowOrder().value(0);
        if (window.isNull())
            window = windows.createWindow();
        const GroupRecord* record = place == OpenPlace::Tab ? windows.model().group(context.group) : nullptr;
        const GroupId group = (record && record->windowId == window && record->location == GroupLocation::Central) ? context.group : GroupId{};
        const TabId tab = addTerminalTab(windows, window, prepared, group);
        if (tab.isNull())
            *error = u"Could not open a new terminal tab."_s;
        return windows.model().panes(tab).value(0);
    }

    if (context.tab.isNull() || context.pane.isNull() || !windows.model().tab(context.tab)) {
        *error = u"There is no pane to split there. Give a pane or tab id as target, or use place \"tab\" or \"window\"."_s;
        return {};
    }
    const Placement side = place == OpenPlace::Left ? Placement::Left : place == OpenPlace::Right ? Placement::Right
        : place == OpenPlace::Up ? Placement::Top : Placement::Bottom;
    const PaneId split = windows.splitPane(context.tab, context.pane, side, prepared.options);
    if (split.isNull())
        *error = u"Cannot split that pane. Give a central tab or pane as target, or use place \"tab\"."_s;
    return split;
}

PaneId openLocalTerminalPane(const ProfileCatalog& profiles, WindowManager& windows, const QString& profileIdOrName,
                             OpenPlace place, const CommandContext& context, const QString& directory, QString* error)
{
    const TerminalProfile* profile = findLocalProfile(profiles, profileIdOrName);
    if (!profile) {
        *error = profileIdOrName.trimmed().isEmpty()
            ? u"There are no local terminal profiles."_s
            : u"There is no local terminal profile \"%1\"."_s.arg(profileIdOrName.trimmed());
        return {};
    }
    const auto prepared = localTerminalTab(profiles, profile->id, directory);
    return prepared ? placeTerminalPane(windows, *prepared, place, context, error) : PaneId{};
}

bool isRemoteSessionActive(const TerminalPane& pane)
{
    return pane.session().running() || pane.session().retrying() || pane.session().waiting();
}

TerminalPane* remoteSessionPane(const WindowManager& windows, const QuickWorkspace& workspace,
                                PaneId pane, QString* error)
{
    auto* terminal = pane.isNull() ? nullptr : qobject_cast<TerminalPane*>(workspace.content(pane));
    if (!terminal || remoteSessionReference(windows.paneOptions(pane)).isEmpty()) {
        *error = pane.isNull() ? u"There is no active remote session pane."_s
                               : u"There is no remote session in pane \"%1\"."_s.arg(pane.toString(QUuid::WithoutBraces));
        return nullptr;
    }
    return terminal;
}

bool disconnectRemoteSession(const WindowManager& windows, const QuickWorkspace& workspace,
                             PaneId pane, bool* disconnected, QString* error)
{
    TerminalPane* terminal = remoteSessionPane(windows, workspace, pane, error);
    if (!terminal)
        return false;
    *disconnected = isRemoteSessionActive(*terminal);
    if (*disconnected)
        terminal->session().hangUp();
    return true;
}

OpenedSessionPane openSessionPane(const SessionCatalog& catalog, const ProfileCatalog* profiles, WindowManager& windows,
                                  const QString& referenceOrAddress, OpenPlace place, const CommandContext& context,
                                  const QString& directory, QString* error)
{
    const QString wanted = referenceOrAddress.trimmed();
    if (wanted.isEmpty()) {
        *error = u"Give a session reference from session_list or a server address."_s;
        return {};
    }

    std::optional<PreparedTerminalTab> prepared;
    QString serverRef;
    if (profiles && !SessionCatalog::keepsIcon(wanted) && profiles->find(wanted)) {
        prepared = localTerminalTab(*profiles, wanted, directory);
    } else {
        serverRef = SessionCatalog::keepsIcon(wanted) ? wanted : catalog.referenceTo(wanted);
        if (!serverRef.isEmpty())
            prepared = remoteTerminalTab(catalog, serverRef, directory);
        if (!prepared) {
            const QString badHost = catalog.configuredHost(serverRef);
            *error = !SessionCatalog::sessionId(wanted).isEmpty() ? u"There is no saved session \"%1\". session_list lists what is there."_s.arg(wanted)
                : !badHost.isEmpty()                              ? u"The OpenSSH host \"%1\" cannot be connected to."_s.arg(badHost)
                : wanted.startsWith("host::"_L1)                  ? u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(wanted.mid(6))
                                                                  : u"\"%1\" is neither a reference from session_list nor a valid server or device address."_s.arg(wanted);
            return {};
        }
        if (!directory.isEmpty() && !prepared->takesDirectory) {
            *error = u"Starting in a directory only works for local and SSH terminals."_s;
            return {};
        }
    }
    return {placeTerminalPane(windows, *prepared, place, context, error), serverRef};
}

SessionOpenWait::SessionOpenWait(PaneId pane, const WindowManager& windows, const QuickWorkspace& workspace,
                                 std::chrono::milliseconds time, std::function<void(const Result&)> over, QObject* parent)
    : QObject(parent), paneId_(pane), windows_(windows), over_(std::move(over))
{
    connect(&windows_, &WindowManager::layoutChanged, this, [this] {
        if (windows_.model().tabForPane(paneId_).isNull())
            later({End::Closed});
    });
    timer_.setSingleShot(true);
    timer_.callOnTimeout(this, [this] { later({End::Time}); });
    timer_.start(time);
    if (auto* existing = qobject_cast<TerminalPane*>(workspace.content(paneId_)))
        attach(*existing);
}

void SessionOpenWait::later(const Result& result)
{
    QMetaObject::invokeMethod(this, [this, result] { finish(result); }, Qt::QueuedConnection);
}

void SessionOpenWait::attach(TerminalPane& terminal)
{
    if (pane_)
        return;
    pane_ = &terminal;
    TerminalSession& session = terminal.session();
    connect(&terminal, &QObject::destroyed, this, [this] { later({End::Closed}); });
    connect(&session, &TerminalSession::opened, this, [this] { later({End::Connected}); });
    connect(&session, &TerminalSession::ended, this, [this](const TransportEnd& end) { later({End::Failed, end.text()}); });
    connect(&session, &TerminalSession::retryScheduled, this, [this](const TransportEnd& end) { later({End::Failed, end.text()}); });
    connect(&session, &TerminalSession::started, this, &SessionOpenWait::tryStart, Qt::QueuedConnection);
    connect(&terminal, &TerminalPane::startDeferredChanged, this, &SessionOpenWait::tryStart);
    QMetaObject::invokeMethod(this, &SessionOpenWait::tryStart, Qt::QueuedConnection);
}

void SessionOpenWait::loginWaits(PaneId pane)
{
    if (pane == paneId_)
        later({End::WaitingForLogin});
}

void SessionOpenWait::tryStart()
{
    if (!pane_ || pane_->startDeferred())
        return;
    if (!pane_->started())
        startTerminal(*pane_);
    if (pane_->session().running() && !pane_->session().connecting())
        finish({End::Connected});
}

void SessionOpenWait::finish(const Result& result)
{
    if (const auto over = std::exchange(over_, nullptr)) {
        timer_.stop();
        over(result);
        deleteLater();
    }
}

std::optional<QJsonObject> sessionOpenFacts(PaneId paneId, const SessionOpenWait::Result& result,
                                            const WindowManager& windows, const QuickWorkspace& workspace,
                                            const std::function<QString(const QUuid&)>& formatId)
{
    using End = SessionOpenWait::End;
    const TabId tabId = windows.model().tabForPane(paneId);
    if (result.end == End::Closed || tabId.isNull())
        return std::nullopt;
    const auto id = [&](const QUuid& uuid) { return formatId ? formatId(uuid) : uuid.toString(QUuid::WithoutBraces); };
    QJsonObject facts{{u"pane"_s, id(paneId)}, {u"tab"_s, id(tabId)}};
    if (const GroupRecord* group = windows.model().group(windows.model().groupForTab(tabId)))
        facts.insert(u"window"_s, id(group->windowId));
    const auto* pane = qobject_cast<const TerminalPane*>(workspace.content(paneId));
    if (result.end == End::Connected) {
        facts.insert(u"status"_s, u"connected"_s);
        if (const QString dir = pane ? pane->session().reportedDirectory() : QString(); !dir.isEmpty())
            facts.insert(u"directory"_s, dir);
    } else if (result.end == End::WaitingForLogin) {
        facts.insert(u"status"_s, u"waiting_for_login"_s);
    } else if (result.end == End::Failed) {
        facts.insert(u"status"_s, pane ? terminalInfo(*pane, windows.paneOptions(paneId)).status : u"disconnected"_s);
        facts.insert(u"error"_s, result.error);
    } else {
        facts.insert(u"status"_s, u"connecting"_s);
    }
    return facts;
}

} // namespace muxora
