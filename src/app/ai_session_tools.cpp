#include "ai_session_tools.hpp"

#include "ai_access.hpp"
#include "ai_search.hpp"
#include "ai_targets.hpp"
#include "config_editor.hpp"
#include "control/session_control.hpp"
#include "control/terminal_info.hpp"
#include "icon_picker.hpp"
#include "sessions/session_options.hpp"
#include "sessions/ssh_config/ssh_config_edit.hpp"
#include "ssh_setup.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_setup.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <QSet>
#include <algorithm>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype mostListed = 100;
constexpr int usualSeconds = 30;

QString allowEditingError()
{
    return u"Changing hosts in the OpenSSH configuration is turned off (ssh.config.allowEditing). Only the user can turn that on in the settings of Muxora."_s;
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
           "passwords cannot be saved (the user enters them in the window)."_s;
}

QJsonObject toJson(const AppSessionStore::Session& session, const QString& reference,
                   const QString& folder, bool forwardX11, const SshHost* host = nullptr)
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

AppSessionStore::Session readSession(const QJsonObject& given, const QJsonObject& base = {},
                                     QString* folder = nullptr, QString* kindOut = nullptr)
{
    static const QSet<QString> readOnly{u"reference"_s, u"address"_s, u"file"_s, u"read_only"_s, u"otherOptions"_s};
    static const QSet<QString> common{u"name"_s, u"kind"_s, u"folder"_s, u"favorite"_s, u"icon"_s, u"color"_s, u"settings"_s};
    static const QSet<QString> sshFields{u"host"_s, u"port"_s, u"user"_s, u"jumps"_s, u"proxy"_s, u"forwardX11"_s, u"options"_s, u"alias"_s, u"synced"_s};
    static const QSet<QString> tcpFields{u"host"_s, u"port"_s};
    static const QSet<QString> serialFields{u"serialPort"_s, u"baudRate"_s, u"dataBits"_s, u"parity"_s, u"stopBits"_s, u"flowControl"_s};
    static const QSet<QString> hostFields{u"name"_s, u"kind"_s, u"favorite"_s, u"icon"_s, u"color"_s, u"settings"_s,
                                          u"host"_s, u"port"_s, u"user"_s, u"jumps"_s, u"forwardX11"_s, u"options"_s};
    static const QSet<QString> allFields = common | sshFields | serialFields | readOnly;

    if (given.isEmpty())
        throw AiError{u"Give at least one field in \"session\"."_s};
    QJsonObject json = base;
    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!allFields.contains(it.key()))
            throw AiError{u"Unknown field \"%1\". Passwords cannot be saved; the user enters them in the window."_s.arg(it.key())};
        if (readOnly.contains(it.key())) {
            if (*it != base[it.key()])
                throw AiError{u"Field \"%1\" is read-only."_s.arg(it.key())};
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
        throw AiError{u"Field \"kind\" must be a string."_s};
    const QString kind = json["kind"_L1].toString(u"ssh"_s);
    const QSet<QString> allowed = kind == u"ssh" ? (common | sshFields)
        : (kind == u"telnet" || kind == u"raw")  ? (common | tcpFields)
        : kind == u"serial"                      ? (common | serialFields)
        : kind == u"ssh_config"                  ? hostFields
                                                 : QSet<QString>{};
    if (allowed.isEmpty())
        throw AiError{u"Field \"kind\" must be \"ssh\", \"telnet\", \"raw\", \"serial\" or \"ssh_config\"."_s};

    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!readOnly.contains(it.key()) && !allowed.contains(it.key()))
            throw AiError{u"Field \"%1\" is not used for kind \"%2\"."_s.arg(it.key(), kind)};
    }
    for (const QString& key : json.keys()) {
        if (!allowed.contains(key))
            json.remove(key);
    }

    const auto str = [&](QLatin1StringView key) {
        if (!json.contains(key)) return QString();
        if (!json[key].isString()) throw AiError{u"Field \"%1\" must be a string."_s.arg(key)};
        return json[key].toString();
    };
    const auto flag = [&](QLatin1StringView key, bool fallback = false) {
        if (!json.contains(key)) return fallback;
        if (!json[key].isBool()) throw AiError{u"Field \"%1\" must be a boolean."_s.arg(key)};
        return json[key].toBool();
    };
    const auto strs = [&](QLatin1StringView key) {
        if (!json[key].isArray())
            throw AiError{u"Field \"%1\" must be an array of strings."_s.arg(key)};
        QStringList out;
        for (const QJsonValue& item : json[key].toArray()) {
            if (!item.isString())
                throw AiError{u"Every item in \"%1\" must be a string."_s.arg(key)};
            out << item.toString();
        }
        return out;
    };

    AppSessionStore::Session session;
    session.name = str("name"_L1).trimmed();
    if (session.name.isEmpty())
        throw AiError{u"Field \"name\" is required."_s};
    if (folder) *folder = str("folder"_L1);
    if (kindOut) *kindOut = kind;

    for (const auto key : {"host"_L1, "user"_L1, "proxy"_L1, "serialPort"_L1}) {
        if (json.contains(key))
            json.insert(key, str(key).trimmed());
    }
    const auto jumps = json.contains("jumps"_L1) ? std::optional(strs("jumps"_L1)) : std::nullopt;
    if (jumps)
        json.insert(u"jumps"_s, QJsonArray::fromStringList(*jumps));

    if (kind == u"ssh_config") {
        const int port = json["port"_L1].toInt(json.contains("port"_L1) ? -1 : 0);
        if (port < 0 || port > 65535)
            throw AiError{u"Field \"port\" must be an integer in 0..65535."_s};
        // Only what is given now: some bastions want user names with a colon,
        // and those that the user has written stay as they are.
        const bool password = (given.contains("user"_L1) && json["user"_L1].toString().contains(u':'))
            || (given.contains("host"_L1) && json["host"_L1].toString().contains(u'@'))
            || (given.contains("jumps"_L1) && jumps && std::ranges::any_of(*jumps, [](QString jump) {
                   return jump.remove("ssh://"_L1).section(u'@', 0, -2).contains(u':');
               }));
        if (password)
            throw AiError{targetRules(u"ssh"_s)};
        session.target = SshTarget{.host = json["host"_L1].toString(), .user = json["user"_L1].toString(), .port = port, .jumps = jumps};
    } else {
        QJsonObject targetJson = json;
        if (kind == u"ssh") targetJson.remove("kind"_L1);
        else if (kind == u"serial") targetJson.insert(u"port"_s, targetJson.take("serialPort"_L1));
        const auto target = session_target::fromJson(targetJson);
        if (!target)
            throw AiError{targetRules(kind)};
        session.target = *target;
    }

    if (kind == u"ssh" || kind == u"ssh_config") {
        if (json.contains("options"_L1)) {
            QString optError;
            const auto parsed = session_options::read(strs("options"_L1).join(u'\n'), &optError);
            if (!parsed)
                throw AiError{u"Invalid \"options\": %1 (use \"forwardX11\" for ForwardX11; passwords cannot be saved, the user enters them in the window)."_s.arg(optError)};
            session.options = *parsed;
        }
        if (json.contains("forwardX11"_L1))
            session.options.insert(u"ForwardX11"_s, QJsonArray{flag("forwardX11"_L1) ? u"yes"_s : u"no"_s});
        session.alias = str("alias"_L1).trimmed();
        session.synced = flag("synced"_L1, true);
    } else {
        session.synced = false;
    }

    session.icon = str("icon"_L1);
    session.color = str("color"_L1);
    session.favorite = flag("favorite"_L1, false);
    if (json.contains("settings"_L1)) {
        if (!json["settings"_L1].isObject())
            throw AiError{u"Field \"settings\" must be an object."_s};
        session.settings = json["settings"_L1].toObject();
    }
    return session;
}

std::optional<SshHost> inspectConfiguredHost(const QString& reference, WindowManager& windows, SshSetup& ssh)
{
    const SessionCatalog& catalog = ssh.catalog();
    const QString alias = catalog.configuredHost(reference);
    if (alias.isEmpty())
        return std::nullopt;
    auto writeOpts = ConfigEditor::options(windows.settings(), ssh.configBackups());
    writeOpts.protectedFiles << catalog.managedConfigFile();
    return inspectSshHost(catalog, writeOpts.protectedFiles, ConfigEditor::allowed(windows.settings()), alias);
}

QJsonObject listOrReadSession(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    SessionCatalog& catalog = ssh.catalog();
    const ProfileCatalog& profiles = terminals.profiles();
    const QString reference = call.arguments["reference"_L1].toString().trimmed();
    if (!reference.isEmpty()) {
        if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
            const auto found = catalog.sessions().sessions().constFind(id);
            if (found == catalog.sessions().sessions().constEnd())
                throw AiError{missingSessionError(catalog.sessions(), id, reference)};
            const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
            return toJson(*found, reference, sessionFolder(catalog.sessions().tree(), id),
                          session_options::effectiveX11(*found, docs));
        }
        if (reference.startsWith("host::"_L1)) {
            const auto host = inspectConfiguredHost(reference, windows, ssh);
            if (!host)
                throw AiError{u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6))};
            return toJson(host->session, reference, {}, host->forwardX11, &*host);
        }
        if (const TerminalProfile* p = profiles.find(reference)) {
            const TerminalProfile* preferred = profiles.preferred();
            QJsonObject out{{u"reference"_s, p->id}, {u"name"_s, p->name}, {u"kind"_s, u"local"_s},
                            {u"command"_s, p->commandLine}, {u"default"_s, preferred && preferred->id == p->id}};
            if (!p->directory.isEmpty()) out.insert("startingDirectory"_L1, p->directory);
            if (!p->icon.isEmpty()) out.insert("icon"_L1, p->icon);
            if (!p->color.isEmpty()) out.insert("color"_L1, p->color);
            if (!p->settings.isEmpty()) out.insert("settings"_L1, p->settings);
            return out;
        }
        throw AiError{u"There is no session, OpenSSH host or local profile \"%1\". session_list without reference lists them."_s.arg(reference)};
    }

    const QList<SessionEntry> all = listSessions(catalog, profiles);
    const QStringList words = searchWords(call.arguments["query"_L1].toString());
    const auto found = words.isEmpty()
        ? AiMatches<SessionEntry>{all, true}
        : bestMatches(all, words, [](const SessionEntry& e) {
              return e.reference + u' ' + e.name + u' ' + e.folder + u' ' + e.kind + u' ' + e.address;
          });

    QJsonArray items;
    for (const SessionEntry& entry : found.items.first(std::min(found.items.size(), mostListed))) {
        QJsonObject shown{{u"reference"_s, entry.reference}, {u"name"_s, entry.name}, {u"kind"_s, entry.kind}};
        if (!entry.folder.isEmpty()) shown.insert("folder"_L1, entry.folder);
        if (entry.kind == u"local") {
            shown.insert("command"_L1, entry.address);
            if (entry.defaultLocal) shown.insert("default"_L1, true);
        } else {
            shown.insert("address"_L1, entry.address);
        }
        if (entry.favorite) shown.insert("favorite"_L1, true);
        items.append(shown);
    }
    QJsonObject result{{u"sessions"_s, items}};
    if (!found.all)
        result.insert("note"_L1, notAllWords);
    if (found.items.size() > mostListed)
        result.insert("more"_L1, u"%1 others match. Use more words."_s.arg(found.items.size() - mostListed));
    return result;
}

void openSession(const AiCall& call, AiAnswer& answer, WindowManager& windows, const QuickWorkspace& workspace,
                 TerminalSetup& terminals, SshSetup& ssh)
{
    const QString placeText = call.arguments["place"_L1].toString();
    const OpenPlace place = (placeText.isEmpty() || placeText == u"tab") ? OpenPlace::Tab
        : placeText == u"window" ? OpenPlace::Window : placeText == u"left" ? OpenPlace::Left
        : placeText == u"right" ? OpenPlace::Right : placeText == u"up" ? OpenPlace::Up : OpenPlace::Down;
    CommandContext context;
    if (call.arguments.contains("target"_L1) || (place != OpenPlace::Window && !windows.model().windows().isEmpty()))
        context = targetOf(call, windows);

    QString error;
    const OpenedSessionPane opened = openSessionPane(ssh.catalog(), terminals.profiles(), windows,
                                                     call.arguments["reference"_L1].toString(), place, context,
                                                     call.arguments["directory"_L1].toString(), &error);
    if (opened.pane.isNull())
        throw AiError{error};

    const auto waitTime = std::clamp(std::chrono::seconds(call.arguments["seconds"_L1].toInt(usualSeconds)), 1s, mostAiTime);
    auto* wait = new SessionOpenWait(opened.pane, windows, workspace, waitTime,
                                     [&windows, &workspace, &answer, paneId = opened.pane](const SessionOpenWait::Result& result) {
        using End = SessionOpenWait::End;
        const TabId tabId = windows.model().tabForPane(paneId);
        if (result.end == End::Closed || tabId.isNull())
            return answer.fail(u"The terminal was closed."_s);
        QJsonObject facts{{u"pane"_s, shortId(paneId)}, {u"tab"_s, shortId(tabId)}};
        if (const GroupRecord* group = windows.model().group(windows.model().groupForTab(tabId)))
            facts.insert("window"_L1, shortId(group->windowId));
        const auto* pane = qobject_cast<const TerminalPane*>(workspace.content(paneId));
        if (result.end == End::Connected) {
            facts.insert("status"_L1, u"connected"_s);
            if (const QString dir = pane ? pane->session().reportedDirectory() : QString(); !dir.isEmpty())
                facts.insert("directory"_L1, dir);
        } else if (result.end == End::WaitingForLogin) {
            facts.insert("status"_L1, u"waiting_for_login"_s);
            facts.insert("note"_L1, u"Waiting for the user to log in in the Muxora window."_s);
        } else if (result.end == End::Failed) {
            facts.insert("status"_L1, pane ? terminalInfo(*pane, windows.paneOptions(paneId)).status : u"disconnected"_s);
            facts.insert("error"_L1, result.error);
        } else {
            facts.insert("status"_L1, u"connecting"_s);
            facts.insert("note"_L1, u"Still connecting; state_read shows its status."_s);
        }
        answer.give(facts);
    }, &answer);

    QObject::connect(&terminals, &TerminalSetup::terminalCreated, wait, [wait, paneId = opened.pane](TerminalPane* terminal, PaneId id) {
        if (id == paneId) wait->attach(*terminal);
    });
    QObject::connect(&ssh, &SshSetup::loginWaits, wait, &SessionOpenWait::loginWaits);
    if (!opened.serverReference.isEmpty())
        ssh.remember(opened.serverReference);
}

QJsonObject saveOpenSshHost(const SshHost* before, AppSessionStore::Session after,
                            WindowManager& windows, SshSetup& ssh)
{
    QString error;
    if (!validateSessionExtras(windows, connectionIconIds(), true, true, after.icon, after.color, after.settings, &error))
        throw AiError{error};

    AppSessionStore::Session beforeConfig;
    if (before) {
        beforeConfig = before->session;
        beforeConfig.options.insert(u"ForwardX11"_s, QJsonArray{before->forwardX11 ? u"yes"_s : u"no"_s});
    }
    const bool hasConfigEdit = !before || after.name != beforeConfig.name
        || after.target != beforeConfig.target || after.options != beforeConfig.options;
    if (hasConfigEdit && !ConfigEditor::allowed(windows.settings()))
        throw AiError{allowEditingError()};

    ConfigEditor::SaveResult configResult{ConfigEditor::Outcome::Written};
    if (hasConfigEdit) {
        configResult = ssh.configEditor().saveHost(before ? before->session.name : QString(), after);
        if (configResult.outcome == ConfigEditor::Outcome::Failed)
            throw AiError{configResult.error.isEmpty() ? u"Could not update the OpenSSH configuration."_s : configResult.error};
    }

    const QString targetAlias = (!before || configResult.outcome == ConfigEditor::Outcome::Written) ? after.name : before->session.name;
    const QString hostRef = SessionCatalog::hostReference(targetAlias);

    if (before || configResult.outcome == ConfigEditor::Outcome::Written) {
        SessionCatalog& catalog = ssh.catalog();
        const AppSessionStore::Session prev = before ? before->session : AppSessionStore::Session{};
        if (after.favorite != prev.favorite && !catalog.setFavorite(hostRef, after.favorite, &error)) throw AiError{error};
        if (after.color != prev.color && !catalog.setColor(hostRef, after.color, &error)) throw AiError{error};
        if (after.icon != prev.icon && !catalog.setIcon(hostRef, after.icon, &error)) throw AiError{error};
        QStringList keys = prev.settings.keys() + after.settings.keys();
        keys.removeDuplicates();
        for (const QString& key : std::as_const(keys)) {
            if (prev.settings[key] != after.settings[key] && !catalog.setSetting(hostRef, key, after.settings[key], &error))
                throw AiError{error};
        }
    }

    if (configResult.outcome == ConfigEditor::Outcome::AskingUser) {
        return {{u"reference"_s, hostRef}, {u"saved"_s, false}, {u"status"_s, u"waiting_for_confirmation"_s},
                {u"note"_s, u"Waiting for the user to confirm the OpenSSH configuration change in the Muxora window."_s}};
    }
    return {{u"reference"_s, hostRef}, {u"saved"_s, true}};
}

QJsonObject saveSessionTool(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    const QString reference = call.arguments["reference"_L1].toString().trimmed();
    const QJsonObject given = call.arguments["session"_L1].toObject();
    SessionCatalog& catalog = ssh.catalog();
    QString folder, kind, error;

    if (reference.isEmpty()) {
        AppSessionStore::Session parsed = readSession(given, {}, &folder, &kind);
        if (kind == u"ssh_config")
            return saveOpenSshHost(nullptr, std::move(parsed), windows, ssh);
        const QString savedRef = saveSession(catalog, windows, connectionIconIds(), std::move(parsed), folder, &error);
        if (savedRef.isEmpty())
            throw AiError{error};
        return {{u"reference"_s, savedRef}, {u"saved"_s, true}};
    }

    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        const auto found = catalog.sessions().sessions().constFind(id);
        if (found == catalog.sessions().sessions().constEnd())
            throw AiError{missingSessionError(catalog.sessions(), id, reference)};
        const ssh::Documents docs = ssh::Documents::read(catalog.configFile());
        const QJsonObject base = toJson(*found, reference, sessionFolder(catalog.sessions().tree(), id),
                                        session_options::effectiveX11(*found, docs));
        AppSessionStore::Session after = readSession(given, base, &folder, &kind);
        if (kind == u"ssh_config")
            throw AiError{u"A saved session cannot be changed to \"ssh_config\"."_s};
        after.id = id;
        if (saveSession(catalog, windows, connectionIconIds(), std::move(after), folder, &error).isEmpty())
            throw AiError{error};
        return {{u"reference"_s, reference}, {u"saved"_s, true}};
    }

    if (reference.startsWith("host::"_L1)) {
        const auto host = inspectConfiguredHost(reference, windows, ssh);
        if (!host)
            throw AiError{u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6))};
        const QJsonObject base = toJson(host->session, reference, {}, host->forwardX11, &*host);
        AppSessionStore::Session after = readSession(given, base, nullptr, &kind);
        if (kind != u"ssh_config")
            throw AiError{u"An OpenSSH configuration host cannot be changed to another kind."_s};
        return saveOpenSshHost(&*host, std::move(after), windows, ssh);
    }

    if (terminals.profiles().find(reference))
        throw AiError{u"Local terminal profiles are read-only here; use setting_write for settings."_s};
    throw AiError{u"There is no session or OpenSSH host \"%1\". session_list lists them."_s.arg(reference)};
}

QJsonObject deleteSession(const AiCall& call, WindowManager& windows, TerminalSetup& terminals, SshSetup& ssh)
{
    const QString reference = call.arguments["reference"_L1].toString().trimmed();
    SessionCatalog& catalog = ssh.catalog();

    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        if (!catalog.sessions().sessions().contains(id))
            throw AiError{missingSessionError(catalog.sessions(), id, reference, true)};
        if (QString error; !catalog.sessions().remove(id, &error))
            throw AiError{error};
        return {{u"deleted"_s, reference}, {u"restorable"_s, true},
                {u"note"_s, u"The session was moved to \"Deleted sessions\" and can be restored there."_s}};
    }

    if (reference.startsWith("host::"_L1)) {
        if (catalog.configuredHost(reference).isEmpty())
            throw AiError{u"There is no OpenSSH host \"%1\" in the configuration."_s.arg(reference.mid(6))};
        if (!ConfigEditor::allowed(windows.settings()))
            throw AiError{allowEditingError()};
        const ConfigEditor::SaveResult removed = ssh.configEditor().removeHost(catalog.configuredHost(reference));
        if (removed.outcome == ConfigEditor::Outcome::Failed)
            throw AiError{removed.error.isEmpty() ? u"This OpenSSH host cannot be deleted."_s : removed.error};
        if (removed.outcome == ConfigEditor::Outcome::AskingUser) {
            return {{u"reference"_s, reference}, {u"deleted"_s, false}, {u"status"_s, u"waiting_for_confirmation"_s},
                    {u"note"_s, u"Waiting for the user to confirm deleting the host from the OpenSSH configuration in the Muxora window."_s}};
        }
        return {{u"deleted"_s, reference}};
    }

    if (terminals.profiles().find(reference))
        throw AiError{u"Local terminal profiles cannot be deleted in Muxora: detected shells and Windows Terminal settings are read-only, and profiles can only be hidden."_s};
    throw AiError{u"There is no session, OpenSSH host or local profile \"%1\". session_list lists them."_s.arg(reference)};
}

} // namespace

void addSessionTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace,
                     TerminalSetup& terminals, SshSetup& ssh)
{
    access.addTool(u"session_list"_s, [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(listOrReadSession(call, windows, terminals, ssh));
    });
    access.addTool(u"session_open"_s, QCoreApplication::translate("Muxora", "Open a terminal or connect to a server"),
                   [&windows, &workspace, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        openSession(call, answer, windows, workspace, terminals, ssh);
    });
    access.addTool(u"session_save"_s, QCoreApplication::translate("Muxora", "Create or change a session"),
                   [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(saveSessionTool(call, windows, terminals, ssh));
    });
    access.addTool(u"session_delete"_s, QCoreApplication::translate("Muxora", "Delete a session"),
                   [&windows, &terminals, &ssh](const AiCall& call, AiAnswer& answer) {
        answer.give(deleteSession(call, windows, terminals, ssh));
    });
}

} // namespace muxora
