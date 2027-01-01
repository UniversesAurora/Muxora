#include "control/session_control.hpp"

#include "control/terminal_control.hpp"
#include "sessions/session_options.hpp"
#include "sessions/session_tree.hpp"
#include "sessions/ssh_config/ssh_config_edit.hpp"
#include "ssh/ssh_config.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/command_registry.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonArray>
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

} // namespace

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

QList<SessionEntry> listSessions(const SessionCatalog& catalog, const ProfileCatalog& profiles)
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
    const TerminalProfile* preferred = profiles.preferred();
    for (const TerminalProfile& profile : profiles.profiles())
        all.append({profile.id, profile.name, {}, u"local"_s, profile.commandLine, false, preferred && profile.id == preferred->id});
    return all;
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

bool validateSessionExtras(WindowManager& windows, const QStringList& allowedIcons, bool allowsSshCategory,
                           bool allowsRemoteTerminalType, const QString& icon, const QString& color,
                           QJsonObject& settings, QString* error)
{
    if (!color.isEmpty() && !windows.tabColorPreset(color)) {
        QStringList ids;
        for (const TabColorPreset& preset : windows.tabAppearance().colors)
            ids << preset.id;
        *error = u"Field \"color\" must be \"\" or one of: %1."_s.arg(ids.join(u", "_s));
        return false;
    }
    if (!icon.isEmpty() && !allowedIcons.contains(icon)) {
        *error = u"Field \"icon\" is not a known icon id (use \"\" for automatic, a symbol such as \"server\", or \"os/ubuntu\")."_s;
        return false;
    }
    const SettingsRegistry& registry = windows.settings();
    for (const QString& key : settings.keys()) {
        const SettingDefinition* def = registry.find(key);
        if (!def) {
            *error = u"Unknown setting \"%1\" in \"settings\". Passwords cannot be saved; the user enters them in the window."_s.arg(key);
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

QString saveSession(SessionCatalog& catalog, WindowManager& windows, const QStringList& allowedIcons,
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

    if (!validateSessionExtras(windows, allowedIcons, std::holds_alternative<SshTarget>(after.target), true,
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

OpenedSessionPane openSessionPane(const SessionCatalog& catalog, const ProfileCatalog& profiles, WindowManager& windows,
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
    if (!SessionCatalog::keepsIcon(wanted) && profiles.find(wanted)) {
        prepared = localTerminalTab(profiles, wanted, directory);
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

    if (place == OpenPlace::Window || place == OpenPlace::Tab) {
        WindowId window = place == OpenPlace::Window ? windows.createWindow() : context.window;
        if (window.isNull() || !windows.model().window(window))
            window = windows.model().windowOrder().value(0);
        if (window.isNull())
            window = windows.createWindow();
        const GroupRecord* record = place == OpenPlace::Tab ? windows.model().group(context.group) : nullptr;
        const GroupId group = (record && record->windowId == window && record->location == GroupLocation::Central) ? context.group : GroupId{};
        const TabId tab = addTerminalTab(windows, window, *prepared, group);
        if (tab.isNull())
            *error = u"Could not open a new terminal tab."_s;
        return {windows.model().panes(tab).value(0), serverRef};
    }

    if (context.tab.isNull() || context.pane.isNull() || !windows.model().tab(context.tab)) {
        *error = u"There is no pane to split there. Give a pane or tab id as target, or use place \"tab\" or \"window\"."_s;
        return {};
    }
    const Placement side = place == OpenPlace::Left ? Placement::Left : place == OpenPlace::Right ? Placement::Right
        : place == OpenPlace::Up ? Placement::Top : Placement::Bottom;
    const PaneId split = windows.splitPane(context.tab, context.pane, side, prepared->options);
    if (split.isNull())
        *error = u"Cannot split that pane. Give a central tab or pane as target, or use place \"tab\"."_s;
    return {split, serverRef};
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

} // namespace muxora
