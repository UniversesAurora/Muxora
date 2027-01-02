#include "ssh_setup.hpp"

#include "agent_control.hpp"
#include "common/json_file.hpp"
#include "common/shell_quote.hpp"
#include "config_sync.hpp"
#include "control/session_control.hpp"
#include "devices/serial_transport.hpp"
#include "files/local_files.hpp"
#include "files_page.hpp"
#include "icon_picker.hpp"
#include "keys_page.hpp"
#include "sessions_page.hpp"
#include "ssh/remote_completion.hpp"
#include "ssh/remote_system.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "terminal/shell_integration/unix_shell.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_autocomplete.hpp"
#include "terminal_setup.hpp"
#include "tunnels_page.hpp"
#include "workspace_host/quick_placeholder.hpp"
#include "x11/x11_server.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto terminalType = u"terminal.ssh"_s; // Also of those that are reached in another way.
const auto listType = u"sessions"_s;
const auto tunnelsType = u"tunnels"_s;
const auto keysType = u"keys"_s;
const auto targetKey = u"target"_s;
const auto askForNewHosts = u"ssh.askForNewHosts"_s;
const auto reconnect = u"ssh.reconnect.enabled"_s;
const auto reconnectLimit = u"ssh.reconnect.limit"_s;
const auto rememberField = u"remember"_s;
const auto recentCount = u"ssh.recentServers"_s;
const auto inTmux = u"ssh.tmux"_s;
const auto sftpCommand = u"ssh.sftpCommand"_s;
const auto detectSystem = u"ssh.detectSystem"_s;
const auto display = u"x11.display"_s;
const auto displayProgram = u"x11.program"_s;
const auto sessionsStateKey = u"sessions"_s;
const auto sortOrderStateKey = u"sortOrder"_s;
const auto passwordSecretPrefix = u"password/"_s;

void wipeBytes(QByteArray& bytes) noexcept
{
    if (bytes.isEmpty())
        return;
    volatile char* data = bytes.data();
    for (qsizetype i = 0; i < bytes.size(); ++i)
        data[i] = 0;
    bytes.clear();
}

void wipeString(QString& text) noexcept
{
    if (text.isEmpty())
        return;
    volatile ushort* data = reinterpret_cast<volatile ushort*>(text.data());
    for (qsizetype i = 0; i < text.size(); ++i)
        data[i] = 0;
    text.clear();
}

} // namespace

void SshSetup::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ssh"_s;
    const auto graphical = u"ssh/x11"_s;
    settings.addCategory({.id = category, .title = u"SSH"_s, .symbol = u"server"_s, .color = QColor(0x34c759)});
    settings.addCategory({.id = u"ssh/keys"_s, .title = QCoreApplication::translate("Muxora", "Keys and agent")});
    settings.addCategory({.id = u"ssh/config"_s, .title = QCoreApplication::translate("Muxora", "OpenSSH configuration")});
    settings.addCategory({.id = graphical, .title = QCoreApplication::translate("Muxora", "Graphical programs")});
    settings.add({.category = category,
                  .id = askForNewHosts,
                  .title = QCoreApplication::translate("Muxora", "Ask before trusting a new server"),
                  .description = QCoreApplication::translate("Muxora", "Shows the key of a server at the first connection. Turned off, the key is remembered without asking. A server whose key has changed is refused in any case."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = reconnect,
                  .title = QCoreApplication::translate("Muxora", "Connect again when the network fails"),
                  .description = QCoreApplication::translate("Muxora", "Tries again and again, with longer waits in between. The server starts a new shell; what ran in the old one is lost. A refused login is not tried again."),
                  .defaultValue = true});
    settings.add({.category = category,
                  .id = reconnectLimit,
                  .title = QCoreApplication::translate("Muxora", "Most tries to connect again"),
                  .description = QCoreApplication::translate("Muxora", "0 for no limit."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 9999});
    settings.add({.category = category,
                  .id = recentCount,
                  .title = QCoreApplication::translate("Muxora", "Servers used last in the menu beside “+”"),
                  .description = QCoreApplication::translate("Muxora", "“Connect to a server” lists more of them. 0: they are not remembered."),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 3,
                  .minimum = 0,
                  .maximum = 20});
    settings.add({.category = category,
                  .id = inTmux,
                  .title = QCoreApplication::translate("Muxora", "Run terminals in tmux"),
                  .description = QCoreApplication::translate("Muxora", "Programs on the server then go on when the connection is lost or Muxora is closed, and the terminal comes back to them. Closing a terminal leaves them running too; leave the shell with “exit” to end them. The server needs tmux. The files beside a terminal do not follow the directory in tmux."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = category,
                  .id = sftpCommand,
                  .title = QCoreApplication::translate("Muxora", "Command for files"),
                  .description = QCoreApplication::translate("Muxora", "Started on the server to read and change its files, instead of the one the server has for this. For example “sudo -n /usr/lib/openssh/sftp-server” for the files of root."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString(),
                  .perContent = true});
    settings.add({.category = category,
                  .id = detectSystem,
                  .title = QCoreApplication::translate("Muxora", "Detect the operating system of a server"),
                  .description = QCoreApplication::translate("Muxora", "After the login, runs a short command beside your shell that only reads, to show the icon of the system. Not on network devices and Windows, which say what they are."),
                  .defaultValue = true,
                  .perContent = true});
    KeysPage::declareSettings(settings);
    ConfigSync::declareSettings(settings);
    ConfigEditor::declareSettings(settings);
    AgentControl::declareSettings(settings);
    settings.add({.category = graphical,
                  .id = display,
                  .title = QCoreApplication::translate("Muxora", "X server for graphical programs"),
                  .description = QCoreApplication::translate("Muxora", "Its address, such as “localhost:0”. Empty: one that is running, or else VcXsrv, which is started when a program needs it. Used by servers with ForwardX11 in their configuration."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString()});
    settings.add({.category = graphical,
                  .id = displayProgram,
                  .title = QCoreApplication::translate("Muxora", "Path of VcXsrv"),
                  .description = QCoreApplication::translate("Muxora", "Empty: where it is usually installed. When it starts, Windows may ask whether others in the network may reach it; it works without that."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString()});
}

SshSetup::SshSetup(WindowManager& windows, QuickWorkspace& workspace, TerminalSetup& terminals, QQmlEngine& engine,
                   const QString& userDirectory, const QString& stateDirectory, const QString& directory, AgentControl* agent)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , terminals_(terminals)
    , engine_(engine)
    , stateDirectory_(stateDirectory)
    , tunnelsTable_(stateDirectory + u"/runtime.json"_s, u"tunnels"_s, u"name"_s,
                    {u"name"_s, u"kind"_s, u"listen"_s, u"to"_s, u"server"_s, u"connections"_s, u"status"_s}, u"name"_s)
    , keysTable_(stateDirectory + u"/runtime.json"_s, u"keys"_s, u"name"_s,
                 {u"name"_s, u"type"_s, u"fingerprint"_s, u"where"_s, u"sessions"_s, u"used"_s}, u"name"_s)
    , catalog_(userDirectory, directory)
    , configEditor_(windows, catalog_, configBackups())
    , recent_(stateDirectory + u"/runtime.json"_s)
    , sessionsSortOrder_(SessionsPage::normalizedSortOrder(
          readRuntimeJson(stateDirectory + u"/runtime.json"_s).value(sessionsStateKey).toObject().value(sortOrderStateKey).toString()))
    , systems_(stateDirectory + u"/remote-systems.json"_s)
    , secrets_(std::make_unique<SystemSecretStore>())
    , tunnels_(userDirectory, std::make_unique<SystemSecretStore>(),
               {.ask = [self = QPointer(this)](const QString& id, const SshQuestion& question, const auto& reply) {
                    askLater(self, {{}, id, question, reply, {}});
                },
                .retries = [this](const QString& server, int attempt) { return mayRetry(server, attempt); },
                .find = [this](const QString& server) {
                    const auto found = catalog_.find(server);
                    const auto* target = found ? std::get_if<SshTarget>(&found->target) : nullptr;
                    return target ? std::optional(*target) : std::nullopt;
                }})
    , devices_(new DeviceConnections(windows, workspace, terminalType, this))
    , agent_(agent)
{
    windows_.setContentSymbol(terminalType, u"terminal"_s);
    windows_.setContentSymbol(listType, u"server"_s);
    windows_.setContentSymbol(tunnelsType, u"tunnel"_s);
    windows_.setContentSymbol(keysType, u"key"_s);
    connect(&catalog_, &SessionCatalog::changed, this, [this] {
        reportProblems();
        refreshPlaces();
        offerRecent();
        forgetSystems();
        emit terminals_.viewSettingsChanged();
        if (autocomplete_)
            autocomplete_->refreshSettings();
    });
    connect(this, &SshSetup::systemChanged, this, &SshSetup::offerRecent);
    connect(&configEditor_, &ConfigEditor::renamed, this, &SshSetup::hostRenamed);
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(sftpCommand))
            refreshPlaces();
        if (ids.contains(display) || ids.contains(displayProgram))
            setUpX11();
        if (ids.contains(recentCount))
            offerRecent();
        if (ids.contains(KeysPage::storage))
            KeysPage::offerToMove(windows_, catalog_);
    });
    setUpX11();
    offerRecent();
    forgetSystems();
    QMetaObject::invokeMethod(this, &SshSetup::reportProblems, Qt::QueuedConnection); // Once there is a window.
    connect(&tunnels_, &Tunnels::changed, this, [this](const QString& id) {
        const Tunnels::State state = tunnels_.state(id);
        if (state.step == Tunnels::State::Step::Stopped || state.step == Tunnels::State::Step::Failed)
            tunnelSecrets_.remove(id);
        if (state.step == Tunnels::State::Step::Failed)
            windows_.setStatus(windows_.context().window, tunnels_.store().tunnels()[id].name + u": "_s + state.text);
    });
    terminals_.setEnvironment([self = QPointer(this)] { return self ? self->tunnels_.environment({}) : QStringList(); });
    QMetaObject::invokeMethod(this, [this] { tunnels_.startOwn(); }, Qt::QueuedConnection); // Once there is a window.
    windows_.commands().addMenu({{u"server"_s}, QCoreApplication::translate("Muxora", "&Server"), 50});
    windows_.commands().addMenu({{u"server"_s, u"recent"_s}, QCoreApplication::translate("Muxora", "Recent servers"), 20});
    windows_.commands().addMenu({{u"server"_s, u"recent"_s}, {}, 90});
    windows_.commands().addMenu({{u"server"_s}, {}, 30});
    windows_.commands().addMenu({{u"server"_s}, {}, 80});
    windows_.commands().add({.id = u"ssh.connect"_s, .title = QCoreApplication::translate("Muxora", "Connect…"), .category = u"ssh"_s,
                             .execute = [this](const CommandContext& context) {
                                 if (context.args.contains(targetKey)) {
                                     const QString text = context.args.value(targetKey).toString().trimmed();
                                     if (text.isEmpty())
                                         return false;
                                     const QString reference = SessionCatalog::keepsIcon(text) ? text : catalog_.referenceTo(text);
                                     return !reference.isEmpty() && openIn(context.window, reference);
                                 }
                                 connectQuickly(context.window);
                                 return true;
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 10, .icon = u"connect"_s, .label = QCoreApplication::translate("Muxora", "Connect"),
                             .arguments = {{targetKey, CommandArgument::Type::Text,
                                            QCoreApplication::translate("Muxora", "Server reference (session:ID, host::alias, saved name, or address); asks when omitted.")}}});
    windows_.commands().add({.id = u"ssh.clearRecentServers"_s, .title = QCoreApplication::translate("Muxora", "Clear recent servers"), .category = u"ssh"_s,
                             .enabled = [this](const CommandContext&) { return !recent_.references().isEmpty(); },
                             .execute = [this](const CommandContext&) {
                                 if (recent_.clear()) {
                                     offerRecent();
                                     emit recentChanged();
                                 }
                                 return true;
                             },
                             .menuPath = {u"server"_s, u"recent"_s}, .menuOrder = 100});
    windows_.commands().add({.id = u"sessions.show"_s, .title = QCoreApplication::translate("Muxora", "Sessions"), .category = u"ssh"_s,
                             .execute = [this](const CommandContext& context) {
                                 if (const PaneId existing = findContentPane(windows_, listType); !existing.isNull())
                                     return windows_.goToPane(existing);
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Sessions"), listType, {}}, context.group).isNull();
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 40, .icon = u"server"_s});
    windows_.commands().add({.id = u"ssh.tunnels"_s, .title = QCoreApplication::translate("Muxora", "Tunnels"), .category = u"ssh"_s,
                             .execute = [this](const CommandContext& context) {
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Tunnels"), tunnelsType, {}}, context.group).isNull();
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 50, .icon = u"tunnel"_s});
    windows_.commands().add({.id = u"ssh.keys"_s, .title = QCoreApplication::translate("Muxora", "Private keys"), .category = u"ssh"_s,
                             .execute = [this](const CommandContext& context) {
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Private keys"), keysType, {}}, context.group).isNull();
                             },
                             .menuPath = {u"server"_s}, .menuOrder = 60, .icon = u"key"_s, .label = QCoreApplication::translate("Muxora", "Keys")});
    const auto serverAt = [this](const CommandContext& context) { return serverOf(windows_.paneOptions(context.pane)); };
    windows_.commands().add({.id = u"ssh.icon"_s, .title = QCoreApplication::translate("Muxora", "Change icon…"), .category = u"ssh"_s,
                             .enabled = [serverAt](const CommandContext& context) { return SessionCatalog::keepsIcon(serverAt(context)); },
                             .execute = [this, serverAt](const CommandContext& context) {
                                 const QString reference = serverAt(context);
                                 if (context.args.contains(u"icon"_s))
                                     return SessionsPage::applyIcon(windows_, catalog_, reference, context.args.value(u"icon"_s).toString());
                                 SessionsPage::chooseIcon(windows_, workspace_, catalog_, reference, systemOf(reference));
                                 return true;
                             },
                             .contextMenus = {{ContextMenuTarget::Tab, {}, terminalType, 5}},
                             .arguments = {{u"icon"_s, CommandArgument::Type::Text,
                                            QCoreApplication::translate("Muxora", "Icon ID (empty for automatic); asks when omitted."),
                                            connectionIconIds()}}});
    windows_.commands().add({.id = u"ssh.settings"_s, .title = QCoreApplication::translate("Muxora", "Settings…"), .category = u"ssh"_s,
                             .enabled = [serverAt](const CommandContext& context) { return SessionCatalog::keepsIcon(serverAt(context)); },
                             .execute = [this, serverAt](const CommandContext& context) {
                                 return openSettings(context.window, serverAt(context), context.group);
                             },
                             .contextMenus = {{ContextMenuTarget::Tab, {}, terminalType, 6}}});
    connect(devices_, &DeviceConnections::baudRateChanged, this, [this](PaneId pane, const SerialTarget& now) {
        QVariantMap state = windows_.paneOptions(pane).state;
        if (!SessionCatalog::sessionId(state.value(targetKey).toString()).isEmpty())
            return; // A session stays as the user has saved it.
        state.insert(targetKey, now.text());
        windows_.setPaneState(pane, state);
        remember(now.text());
        emit terminals_.viewSettingsChanged(); // Its name.
    });
    SessionsPage::addCommands(windows_, catalog_, configEditor_, listType, [this](const CommandContext& context) {
        const QQuickItem* item = workspace_.content(context.pane);
        return item ? qobject_cast<SessionsPage*>(item->property("sessions").value<QObject*>()) : nullptr;
    }, agent_);
    windows_.setCloseGuard([self = QPointer(this), terminals = QPointer(&terminals_)](const QVector<TabId>&) {
        return (!self || self->mayClose()) && (!terminals || terminals->mayClose());
    });
}

SshSetup::~SshSetup() = default;

PaneId SshSetup::findContentPane(const WindowManager& windows, QStringView contentType)
{
    const LayoutModel& model = windows.model();
    for (const TabId& tab : model.tabs().keys()) {
        for (const PaneId& pane : model.panes(tab)) {
            if (windows.paneOptions(pane).contentType == contentType)
                return pane;
        }
    }
    return {};
}

bool SshSetup::mayClose()
{
    const auto pending = windows_.pendingClose();
    for (const PaneId pane : pending.panes) {
        const QQuickItem* item = workspace_.content(pane);
        auto* page = item ? qobject_cast<TunnelsPage*>(item->property("tunnels").value<QObject*>()) : nullptr;
        if (!page || !page->dirty())
            continue;
        page->askToLeave(pending.repeat, [self = QPointer(this), pane] {
            if (self)
                self->windows_.goToPane(pane);
        });
        return false;
    }
    return true;
}

QQuickItem* SshSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType == listType) {
        auto* page = new SessionsPage(
            windows_, workspace_, catalog_, configEditor_, terminals_, recent_,
            [this](const QString& reference, bool window) {
                openIn(window ? windows_.createWindow() : windows_.context().window, reference);
            },
            [this](const QString& reference) { return systemOf(reference); },
            [this](const QString& reference) { openSettings(windows_.context().window, reference); },
            sessionsSortOrder_,
            [this](const QString& order) { setSessionsSortOrder(order); },
            agent_);
        connect(this, &SshSetup::systemChanged, page, &SessionsPage::read);
        connect(this, &SshSetup::recentChanged, page, [page] {
            if (page->sortOrder() == u"recent"_s)
                page->read();
        });
        connect(this, &SshSetup::sessionsSortOrderChanged, page, &SessionsPage::setSortOrder);
        QQuickItem* item = createPage(engine_, u"SessionsPage"_s, {{u"sessions"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == TerminalSetup::contentSettingsType) {
        const QString initialTarget = options.state.value(targetKey).toString();
        if (!SessionCatalog::keepsIcon(initialTarget))
            return nullptr;
        const auto currentTarget = [this, pane] { return windows_.paneOptions(pane).state.value(targetKey).toString(); };
        ContentSettingsOptions settings;
        settings.read = [this, currentTarget] {
            const QString target = currentTarget();
            if (const QString id = SessionCatalog::sessionId(target); !id.isEmpty()) {
                const auto it = catalog_.sessions().sessions().constFind(id);
                return it != catalog_.sessions().sessions().constEnd() ? it->settings : QJsonObject{};
            }
            if (const QString alias = catalog_.configuredHost(target); !alias.isEmpty())
                return catalog_.hostSettings(alias);
            const auto server = catalog_.find(target);
            return server ? server->settings : QJsonObject{};
        };
        settings.write = [this, currentTarget, pane](const QString& id, const QJsonValue& value) {
            QString error;
            if (catalog_.setSetting(currentTarget(), id, value, &error))
                return true;
            const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
            windows_.setStatus(group ? group->windowId : windows_.context().window, error);
            return false;
        };
        settings.includes = [this, currentTarget](const SettingDefinition& definition) {
            const QString target = currentTarget();
            if (const QString id = SessionCatalog::sessionId(target); !id.isEmpty()) {
                const auto it = catalog_.sessions().sessions().constFind(id);
                if (it != catalog_.sessions().sessions().constEnd() && !std::holds_alternative<SshTarget>(it->target))
                    return definition.category != "ssh"_L1 && !definition.category.startsWith("ssh/"_L1);
            }
            return true;
        };
        settings.exists = [this, currentTarget] {
            const QString target = currentTarget();
            if (const QString id = SessionCatalog::sessionId(target); !id.isEmpty())
                return catalog_.sessions().sessions().contains(id);
            if (const QString alias = catalog_.configuredHost(target); !alias.isEmpty())
                return true;
            return catalog_.find(target).has_value();
        };
        const ContentSettingsPage page = workspace_.createContentSettingsPage(pane, std::move(settings));
        connect(&catalog_, &SessionCatalog::changed, page.item, [this, pane, currentTarget, refresh = page.refresh] {
            refresh();
            const QString target = currentTarget();
            if (const QString id = SessionCatalog::sessionId(target); !id.isEmpty()) {
                if (const auto it = catalog_.sessions().sessions().constFind(id); it != catalog_.sessions().sessions().constEnd())
                    windows_.setPaneTitle(pane, TerminalSetup::settingsTabTitle(it->name));
            } else if (const QString alias = catalog_.configuredHost(target); !alias.isEmpty()) {
                windows_.setPaneTitle(pane, TerminalSetup::settingsTabTitle(alias));
            } else if (const auto server = catalog_.find(target)) {
                windows_.setPaneTitle(pane, TerminalSetup::settingsTabTitle(server->name));
            }
        });
        return page.item;
    }
    if (options.contentType == tunnelsType) {
        auto* page = new TunnelsPage(windows_, tunnels_, catalog_, tunnelsTable_, pane);
        QQuickItem* item = createPage(engine_, u"TunnelsPage"_s, {{u"tunnels"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == keysType) {
        auto* page = new KeysPage(windows_, catalog_, keysTable_);
        QQuickItem* item = createPage(engine_, u"KeysPage"_s, {{u"keys"_s, QVariant::fromValue<QObject*>(page)}});
        page->setParent(item);
        return item;
    }
    if (options.contentType != terminalType)
        return nullptr;
    // It changes when the user renames the host.
    const auto reference = [this, pane] { return serverOf(windows_.paneOptions(pane)); };
    const auto held = std::make_shared<LoginSecrets::Held>();
    const auto waits = [self = QPointer(this), pane] {
        QMetaObject::invokeMethod(qApp, [self, pane] {
            if (self)
                emit self->loginWaits(pane);
        });
    };
    const auto host = std::make_shared<QString>(); // As the shell calls it.
    const auto use = std::make_shared<std::shared_ptr<void>>(); // Of the tunnels for terminals of the server.
    const auto connectionOf = std::make_shared<std::function<std::shared_ptr<SshConnection>()>>();
    const auto serverOf = std::make_shared<std::function<QString()>>();
    const auto endpointOf = std::make_shared<std::function<std::optional<SshShellTransport::Endpoint>()>>();
    const auto lastServer = std::make_shared<QString>();
    const auto skipNext = std::make_shared<bool>(false);
    const auto connectTo = [this, serverNow = reference, held, waits, pane, host, use, connectionOf, serverOf, endpointOf, lastServer, skipNext](
                               const terminal_core::Size& size, TerminalTransport::Callbacks callbacks,
                               QString* error) -> std::unique_ptr<TerminalTransport> {
        const QString reference = serverNow();
        const auto server = catalog_.find(reference);
        if (!server) {
            *error = !SessionCatalog::isSshReference(reference)
                ? QCoreApplication::translate("Muxora", "This is not the address of a server: %1").arg(reference)
                : !SessionCatalog::sessionId(reference).isEmpty()
                ? QCoreApplication::translate("Muxora", "This session was deleted.")
                : QCoreApplication::translate("Muxora", "This host is not in the OpenSSH configuration any more.");
            return nullptr;
        }
        host->clear();
        *connectionOf = {};
        *serverOf = {};
        *endpointOf = {};
        *use = tunnels_.terminalOpens(reference);
        if (const auto* target = std::get_if<SerialTarget>(&server->target)) {
            lastServer->clear();
            return devices_->open(pane, *target, std::move(callbacks));
        }
        if (const auto* target = std::get_if<RawTarget>(&server->target)) {
            lastServer->clear();
            return devices_->open(pane, *target, std::move(callbacks));
        }
        const QByteArray terminalName = terminals_.terminalType(server->settings).toUtf8();
        if (const auto* target = std::get_if<TelnetTarget>(&server->target)) {
            lastServer->clear();
            return devices_->open(pane, *target, terminalName.isEmpty() ? "xterm-256color"_ba : terminalName, size, std::move(callbacks));
        }
        devices_->forget(pane);
        SshShellCommand command{.terminal = terminalName};
        const QString directory = windows_.paneOptions(pane).state.value(TerminalSetup::directoryKey).toString();
        const bool reports = terminals_.integratesShells(server->settings);
        const bool lasts = windows_.settings().value(inTmux, server->settings).toBool();
        if (reports || lasts || !directory.isEmpty()) {
            command.asks = tunnels_.lendsTo(reference);
            const RemoteShell shell = remoteShell({.directory = directory,
                                                   .asksForVariables = command.asks,
                                                   .reports = reports,
                                                   .tmuxSession = lasts ? u"muxora-"_s + pane.toString(QUuid::WithoutBraces).first(8) : QString(),
                                                   .withoutTmux = QCoreApplication::translate("Muxora", "There is no tmux 1.8 or later on this server, so what runs here ends with the connection.")});
            command.command = shell.command;
            command.mark = shell.mark;
            if (!directory.isEmpty())
                command.withoutCommand = QCoreApplication::translate("Muxora", "Could not start in %1: the server did not run the startup command.").arg(directory);
        }
        const quint64 loginId = std::exchange(*skipNext, false) ? skipThrough_ : ++nextLogin_;
        // Called on the thread that logs in.
        const auto askUser = [self = QPointer(this), pane, held, loginId](const SshQuestion& question, const auto& reply) {
            askLater(self, {pane, {}, question, reply, held, false, loginId});
        };
        auto transport = std::make_unique<SshShellTransport>(std::get<SshTarget>(server->target), command, askUser, size, std::move(callbacks), waits);
        *connectionOf = transport->connectionLater();
        *serverOf = transport->serverLater();
        *endpointOf = transport->endpointLater();
        if (command.asks)
            tunnels_.whenKnown(reference, [tell = transport->teller()](const QStringList& variables) { tell(remoteVariables(variables)); });
        return transport;
    };
    TerminalPane* item = terminals_.createPane({}, connectTo, pane, [this, reference, name = options.title]() -> TerminalSetup::Description {
        const auto server = catalog_.find(reference());
        if (!server)
            return {.name = name, .remote = true};
        const auto host = std::visit([]<class T>(const T& target) {
            if constexpr (std::is_same_v<T, SerialTarget>)
                return target.port;
            else
                return target.host;
        }, server->target);
        return {server->name, host, server->settings, true, symbolOf(reference(), *server)};
    });
    item->setDropFormatter(&SshSetup::formatDroppedFiles);
    sshPanes_.insert(item, {pane, connectionOf, serverOf, endpointOf, lastServer, skipNext});
    connect(item, &QObject::destroyed, this, [this, item] { sshPanes_.remove(item); });
    connect(item, &QObject::destroyed, devices_, [devices = devices_, pane] { devices->forget(pane); });
    connect(this, &SshSetup::systemChanged, item, [this, pane, reference](const QString& changed) {
        if (const auto server = changed == reference() ? catalog_.find(changed) : std::nullopt)
            windows_.setPaneSymbol(pane, symbolOf(changed, *server));
    });
    connect(&item->session(), &TerminalSession::opened, this, [this, reference, connectionOf] {
        if (*connectionOf) {
            if (const auto connection = (*connectionOf)())
                findSystem(reference(), connection);
        }
    });
    connect(&item->session(), &TerminalSession::ended, this, [use, connectionOf, serverOf, endpointOf, lastServer, skipNext] {
        *skipNext = false;
        if (*serverOf) {
            if (const QString resolved = (*serverOf)(); !resolved.isEmpty())
                *lastServer = resolved;
        }
        use->reset();
        *connectionOf = {};
        *serverOf = {};
        *endpointOf = {};
    });
    if (autocomplete_)
        autocomplete_->syncPane(item, pane);
    item->session().setRetry([this, reference](int attempt) { return mayRetry(reference(), attempt); });
    connect(&item->session(), &TerminalSession::directoryReported, this, [this, pane, host](const QString& report) {
        const auto directory = ReportedDirectory::parse(report);
        if (!directory)
            return;
        if (host->isEmpty())
            *host = directory->host;
        if (*host != directory->host)
            return; // Of a server the user went on to from there.
        QVariantMap state = windows_.paneOptions(pane).state;
        state.insert(TerminalSetup::directoryKey, directory->path);
        windows_.setPaneState(pane, state);
    });
    return item;
}

void SshSetup::hostRenamed(const QString& from, const QString& to)
{
    const auto renamed = [&](const QString& reference) { return SessionCatalog::withHost(reference, from, to); };
    if (QString error; !catalog_.renameHost(from, to, &error))
        windows_.setStatus(windows_.context().window, error);
    const auto tunnels = tunnels_.store().tunnels();
    for (Tunnel tunnel : tunnels) {
        QString error;
        if (const QString server = renamed(tunnel.server); server != std::exchange(tunnel.server, server) && !tunnels_.store().save(tunnel, &error))
            windows_.setStatus(windows_.context().window, error);
    }
    for (const TabId tab : windows_.model().tabs().keys()) {
        for (const PaneId pane : windows_.model().panes(tab)) {
            const TabOptions options = windows_.paneOptions(pane);
            const bool isSettings = options.contentType == TerminalSetup::contentSettingsType;
            const QString before = isSettings ? options.state.value(targetKey).toString() : serverOf(options);
            const QString server = renamed(before);
            if (server == before)
                continue;
            QVariantMap state = options.state;
            state.insert(targetKey, server);
            windows_.setPaneState(pane, state);
            if (isSettings)
                windows_.setPaneTitle(pane, TerminalSetup::settingsTabTitle(to));
        }
    }
    changeSystems(renamed);
}

void SshSetup::findSystem(const QString& reference, const std::shared_ptr<SshConnection>& connection)
{
    const auto server = catalog_.find(reference);
    if (!server || !windows_.settings().value(detectSystem, server->settings).toBool())
        return;
    findRemoteSystem(connection, [self = QPointer(this), reference](const QString& system) {
        QMetaObject::invokeMethod(qApp, [self, reference, system] {
            // One that does not tell it this time may still be the same.
            if (self && !system.isEmpty() && self->catalog_.find(reference) && self->systems_.set(reference, system))
                emit self->systemChanged(reference);
        });
    });
}

void SshSetup::changeSystems(const std::function<QString(const QString&)>& changed)
{
    const QStringList others = systems_.change(changed);
    for (const QString& reference : others)
        emit systemChanged(reference);
}

void SshSetup::forgetSystems()
{
    // While a file cannot be read, what is in it is not gone.
    if (catalog_.sessions().problems().isEmpty() && catalog_.hosts().unreadable().isEmpty())
        changeSystems([this](const QString& reference) { return catalog_.find(reference) ? reference : QString(); });
}

void SshSetup::setUpX11()
{
    const SettingsRegistry& settings = windows_.settings();
    X11Server::setUp({settings.value(display).toString().trimmed(), settings.value(displayProgram).toString().trimmed()});
}

void SshSetup::reportProblems()
{
    if (const QStringList problems = catalog_.problems(); !problems.isEmpty())
        windows_.setStatus(windows_.context().window, problems.join(u'\n'));
    for (const QString& host : catalog_.hosts().names())
        terminals_.reportSettings(host, catalog_.hostSettings(host));
    for (const auto& session : catalog_.sessions().sessions())
        terminals_.reportSettings(session.name, session.settings);
}

bool SshSetup::open(const QString& reference, const QString& directory)
{
    return openIn(windows_.context().window, reference, directory);
}

bool SshSetup::openIn(WindowId window, const QString& reference, const QString& directory)
{
    const auto prepared = remoteTerminalTab(catalog_, reference, directory);
    if (!prepared) {
        if (const QString alias = catalog_.configuredHost(reference); !alias.isEmpty())
            windows_.setStatus(window, QCoreApplication::translate("Muxora", "This host cannot be connected to: %1").arg(alias));
        return false;
    }
    if (addTerminalTab(windows_, window, *prepared).isNull())
        return false;
    if (!directory.isEmpty() && !prepared->takesDirectory)
        windows_.setStatus(window, QCoreApplication::translate("Muxora", "Starting in a folder only works for local and SSH terminals."));
    remember(reference);
    return true;
}

bool SshSetup::openSettings(WindowId window, const QString& reference, GroupId group)
{
    if (!SessionCatalog::keepsIcon(reference))
        return false;
    QString title;
    if (const QString id = SessionCatalog::sessionId(reference); !id.isEmpty()) {
        const auto it = catalog_.sessions().sessions().constFind(id);
        if (it == catalog_.sessions().sessions().constEnd())
            return false;
        title = it->name;
    } else if (const QString alias = catalog_.configuredHost(reference); !alias.isEmpty()) {
        title = alias;
    } else if (const auto server = catalog_.find(reference)) {
        title = server->name;
    } else {
        return false;
    }
    return TerminalSetup::openContentSettingsTab(windows_, window, group, TerminalSetup::settingsTabTitle(title), reference);
}

void SshSetup::setSessionsSortOrder(const QString& order)
{
    const QString normalized = SessionsPage::normalizedSortOrder(order);
    if (std::exchange(sessionsSortOrder_, normalized) == normalized)
        return;
    const QString runtimeFile = stateDirectory_ + u"/runtime.json"_s;
    QJsonObject all = readRuntimeJson(runtimeFile);
    QJsonObject state = all.value(sessionsStateKey).toObject();
    state.insert(sortOrderStateKey, sessionsSortOrder_);
    all.insert(sessionsStateKey, state);
    QString error;
    if (!JsonFile::write(runtimeFile, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
    emit sessionsSortOrderChanged(sessionsSortOrder_);
}

void SshSetup::remember(const QString& reference)
{
    if (windows_.settings().value(recentCount).toInt() <= 0)
        return;
    if (!recent_.add(reference))
        return;
    offerRecent();
    emit recentChanged();
}

QStringList SshSetup::recentServers() const
{
    QStringList servers = recent_.references();
    servers.removeIf([this](const QString& reference) { return !catalog_.find(reference); });
    return servers;
}

QString SshSetup::symbolOf(const QString& reference, const SessionCatalog::Server& server) const
{
    return SessionsPage::symbol(server.target, server.icon, systemOf(reference));
}

QStringList SshSetup::creationMenu() const
{
    return recentCommands_;
}

void SshSetup::offerRecent()
{
    const int count = windows_.settings().value(recentCount).toInt();
    if (!count && recent_.clear())
        emit recentChanged();
    QStringList servers = recentServers();
    servers.resize(std::min<qsizetype>(count, servers.size()));
    CommandRegistry& commands = windows_.commands();
    while (recentCommands_.size() > servers.size())
        commands.remove(recentCommands_.takeLast());
    for (qsizetype i = 0; i < servers.size(); ++i) {
        const auto server = *catalog_.find(servers.at(i));
        const QString title = QCoreApplication::translate("Muxora", "Connect to %1").arg(server.name);
        const QString symbol = symbolOf(servers.at(i), server);
        if (i < recentCommands_.size()) {
            commands.setTitle(recentCommands_.at(i), title);
            commands.setIcon(recentCommands_.at(i), symbol);
            continue;
        }
        const QString id = u"ssh.openRecent.%1"_s.arg(i + 1);
        commands.add({.id = id, .title = title, .category = u"ssh"_s,
                      .execute = [this, i](const CommandContext& context) { return openIn(context.window, recentServers().value(i)); },
                      .menuPath = {u"server"_s, u"recent"_s}, .menuOrder = 10 + int(i), .icon = symbol});
        recentCommands_ << id;
    }
    emit creationCommandsChanged();
}

bool SshSetup::hasFiles(const QString& reference) const
{
    const auto server = catalog_.find(reference);
    return server && std::holds_alternative<SshTarget>(server->target);
}

ServerFiles::Server SshSetup::filesOf(const SessionCatalog::Server& server) const
{
    return {std::get<SshTarget>(server.target), windows_.settings().value(sftpCommand, server.settings).toString()};
}

std::shared_ptr<FileSystem> SshSetup::existingFiles(const QString& reference) const
{
    const auto place = places_.value(reference).lock();
    return place ? place->existing() : nullptr;
}

void SshSetup::setAutocomplete(TerminalAutocomplete* autocomplete)
{
    if (autocomplete_)
        disconnect(autocomplete_, &TerminalAutocomplete::released, this, nullptr);
    autocomplete_ = autocomplete;
    if (!autocomplete_)
        return;
    // Releasing idle channels preserves completionRefusals_ for the process lifetime (design §3.5).
    connect(autocomplete_, &TerminalAutocomplete::released, this, [this] { remoteCompletion_.reset(); });
    autocomplete_->registerProvider(terminalType, [this](TerminalPane* pane, PaneId paneId) -> TerminalAutocomplete::PaneBinding {
        const auto reference = [this, paneId] { return serverOf(windows_.paneOptions(paneId)); };
        const QString ref = reference();
        const auto server = catalog_.find(ref);
        if (!server)
            return {};
        if (!std::holds_alternative<SshTarget>(server->target))
            return {.ownSettings = server->settings};

        const ActiveSshPane active = sshPanes_.value(pane);
        const auto sshHost = [this, reference, serverOf = active.server, lastServer = active.lastServer]() -> QString {
            const QString currentRef = reference();
            const auto currentServer = catalog_.find(currentRef);
            if (!currentServer || !std::holds_alternative<SshTarget>(currentServer->target))
                return {};
            if (serverOf && *serverOf) {
                if (const QString resolved = (*serverOf)(); !resolved.isEmpty()) {
                    if (lastServer)
                        *lastServer = resolved;
                    return u"ssh:"_s + resolved;
                }
            }
            return u"ssh:"_s + (lastServer && !lastServer->isEmpty() ? *lastServer : currentRef);
        };
        const QString host = sshHost();
        if (!windows_.settings().value(u"terminal.autocomplete.enabled"_s, server->settings).toBool())
            return {.ownSettings = server->settings, .host = host};
        return {
            .ownSettings = server->settings,
            .host = host,
            .makeSession = [this, reference, sshHost, connectionOf = active.connection] {
                if (!completionRefusals_)
                    completionRefusals_ = RemoteCompletion::createRefusals();
                if (!remoteCompletion_) {
                    remoteCompletion_ = std::make_unique<RemoteCompletion>(
                        RemoteCompletion::defaultIdleTimeout,
                        CommandCompletion::defaultCommandTimeout,
                        completionRefusals_);
                }
                const auto connection = [connectionOf]() -> std::shared_ptr<SshConnection> {
                    return connectionOf && *connectionOf ? (*connectionOf)() : nullptr;
                };
                return remoteCompletion_->sessionFor(
                    sshHost, connection, [this, reference] { return existingFiles(reference()); });
            },
            .listCredentials = [this, endpointOf = active.endpoint]() -> QList<TerminalAutocomplete::SavedCredential> {
                const auto endpoint = endpointOf && *endpointOf ? (*endpointOf)() : std::nullopt;
                if (!endpoint)
                    return {};
                return savedCredentialsForHost(
                    secrets_.listSaved(passwordSecretPrefix), endpoint->hostKey, endpoint->port, endpoint->user);
            },
            .sendCredential = [this, pane = QPointer(pane), endpointOf = active.endpoint](const QString& credId) -> bool {
                const auto endpoint = endpointOf && *endpointOf ? (*endpointOf)() : std::nullopt;
                if (!endpoint || !pane)
                    return false;
                if (!credentialMatchesHost(credId, endpoint->hostKey, endpoint->port))
                    return false;
                std::optional<QString> secret = secrets_.readSaved(credId);
                if (!secret || secret->isEmpty())
                    return false;
                QByteArray utf8 = secret->toUtf8();
                wipeString(*secret);
                const bool sent = pane->session().sendSecret(utf8);
                wipeBytes(utf8);
                return sent;
            },
        };
    });
}

std::shared_ptr<FilePlace> SshSetup::files(const QString& reference)
{
    std::weak_ptr<ServerFiles>& known = places_[reference];
    if (const auto place = known.lock())
        return place;
    if (!hasFiles(reference))
        return nullptr;
    const auto server = catalog_.find(reference);
    const auto held = std::make_shared<LoginSecrets::Held>();
    const auto ask = [self = QPointer(this), held, reference](bool onlyKnown) {
        return [=](const SshQuestion& question, const SshReply& reply) {
            askLater(self, {{}, {}, question, reply, held, onlyKnown, 0, reference});
        };
    };
    const auto place = std::make_shared<ServerFiles>(reference, filesOf(*server), ServerFiles::Questions{
        .ask = ask(false),
        .known = ask(true),
        .notice = [self = QPointer(this)](const QString& text) {
            QMetaObject::invokeMethod(qApp, [self, text] {
                if (self)
                    self->windows_.setStatus(self->windows_.context().window, text);
            });
        }});
    known = place;
    return place;
}

void SshSetup::refreshPlaces()
{
    places_.removeIf([](const auto& place) { return place.value().expired(); });
    for (auto it = places_.cbegin(); it != places_.cend(); ++it) {
        if (hasFiles(it.key()))
            it.value().lock()->setServer(filesOf(*catalog_.find(it.key())));
    }
}

void SshSetup::connectQuickly(WindowId window)
{
    PickRequest request;
    request.name = u"ConnectPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Connect to a server");
    request.placeholder = QCoreApplication::translate("Muxora", "Search, or type user@host:port, telnet://host:port or raw://host:port…");
    const auto offer = [&](const QString& reference) {
        if (std::ranges::any_of(request.items, [&](const auto& item) { return item.id == reference; }))
            return;
        const auto server = catalog_.find(reference);
        if (!server)
            return;
        // Others have themselves for an address, or what OpenSSH makes of them.
        const QString address = SessionCatalog::sessionId(reference).isEmpty() ? QString() : session_target::text(server->target);
        request.items.append({reference, server->name, address, symbolOf(reference, *server)});
    };
    for (const QString& reference : recentServers())
        offer(reference);
    for (const auto& session : catalog_.sessions().sessions())
        offer(SessionCatalog::reference(session.id));
    for (const QString& host : catalog_.hosts().names())
        offer(SessionCatalog::hostReference(host));
    static const auto portPrefix = u"port:"_s; // Not an address: the speed is still to be asked for.
    for (const auto& [name, description] : serialPorts())
        request.items.append({portPrefix + name, name, description, SessionsPage::symbol(SerialTarget())});
    request.typed = [this, items = request.items](const QString& text) -> std::optional<PickRequest::Typed> {
        const QString reference = catalog_.referenceTo(text);
        if (reference.isEmpty())
            return {};
        const auto known = std::ranges::find(items, reference, &PickRequest::Item::id);
        if (known != items.end())
            return PickRequest::Typed{*known, true};
        // Not the start of a longer one that is known, once it is whole.
        static const QRegularExpression whole(u"[@:]|^\\d+(\\.\\d+){3}$"_s);
        return PickRequest::Typed{{reference, QCoreApplication::translate("Muxora", "Connect to “%1”").arg(reference), {}, u"connect"_s}, reference.contains(whole)};
    };
    request.picked = [self = QPointer(this), window](const QString& reference) {
        if (self && reference.startsWith(portPrefix))
            self->connectToPort(window, reference.mid(portPrefix.size()));
        else if (self)
            self->openIn(window, reference);
    };
    workspace_.pick(window, std::move(request));
}

void SshSetup::connectToPort(WindowId window, const QString& port)
{
    SerialTarget target{.port = port};
    // As the last time.
    for (const QString& reference : recentServers()) {
        const auto server = catalog_.find(reference);
        if (const auto* known = std::get_if<SerialTarget>(&server->target); known && known->port == port) {
            target.baudRate = known->baudRate;
            break;
        }
    }
    devices_->chooseBaudRate(window, port, target.baudRate, [self = QPointer(this), window, target](int rate) mutable {
        target.baudRate = rate;
        if (self)
            self->openIn(window, target.text());
    });
}

bool SshSetup::mayRetry(const QString& reference, int attempt) const
{
    if (!catalog_.find(reference))
        return false;
    const auto [again, limit] = retries();
    return again && (limit == 0 || attempt <= limit);
}

std::pair<bool, int> SshSetup::retries() const
{
    return {windows_.settings().value(reconnect).toBool(), windows_.settings().value(reconnectLimit).toInt()};
}

QString SshSetup::serverOf(const TabOptions& terminal)
{
    return remoteSessionReference(terminal);
}

bool SshSetup::credentialMatchesHost(const QString& secretName, const QString& hostKey, int port)
{
    if (hostKey.isEmpty() || hostKey.contains(u'@') || port <= 0 || !secretName.startsWith(passwordSecretPrefix))
        return false;
    const QString suffix = u"@%1:%2"_s.arg(hostKey).arg(port);
    return secretName.size() > passwordSecretPrefix.size() + suffix.size()
        && secretName.endsWith(suffix, Qt::CaseInsensitive);
}

QList<TerminalAutocomplete::SavedCredential> SshSetup::savedCredentialsForHost(
    const QStringList& secretNames, const QString& hostKey, int port, const QString& currentUser)
{
    if (hostKey.isEmpty() || port <= 0)
        return {};
    const QString suffix = u"@%1:%2"_s.arg(hostKey).arg(port);
    const QString detail = QCoreApplication::translate("Muxora", "Saved password");
    struct Entry {
        TerminalAutocomplete::SavedCredential credential;
        bool isCurrentUser = false;
    };
    QList<Entry> matched;
    QSet<QString> seen;
    for (const QString& name : secretNames) {
        if (!credentialMatchesHost(name, hostKey, port) || seen.contains(name))
            continue;
        seen.insert(name);
        const QString user = name.sliced(
            passwordSecretPrefix.size(), name.size() - passwordSecretPrefix.size() - suffix.size());
        const QString label = port == 22 ? u"%1@%2"_s.arg(user, hostKey) : u"%1@%2:%3"_s.arg(user, hostKey).arg(port);
        matched.append({
            .credential = {.id = name, .label = label, .detail = detail},
            .isCurrentUser = !currentUser.isEmpty() && user == currentUser,
        });
    }
    std::ranges::sort(matched, [](const Entry& a, const Entry& b) {
        if (a.isCurrentUser != b.isCurrentUser)
            return a.isCurrentUser;
        const int cmp = a.credential.label.compare(b.credential.label, Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a.credential.label < b.credential.label;
    });
    QList<TerminalAutocomplete::SavedCredential> out;
    out.reserve(matched.size());
    for (Entry& entry : matched)
        out.append(std::move(entry.credential));
    return out;
}

TerminalPane::DropResult SshSetup::formatDroppedFiles(const QMimeData& mime)
{
    QStringList paths;
    // Remote files from the SFTP browser carry their remote POSIX paths;
    // local drops keep the local path POSIX-quoted without uploading.
    if (const QByteArray ours = mime.data(FilesPage::dragType); !ours.isEmpty()) {
        const QJsonObject object = QJsonDocument::fromJson(ours).object();
        const QString place = object.value(u"place"_s).toString();
        if (!place.isEmpty() && place != LocalPlace::localId) {
            for (const QJsonValue& value : object.value(u"paths"_s).toArray()) {
                if (const QString path = FilePath::decoded(value.toString()).text(); !path.isEmpty())
                    paths.append(path);
            }
            return TerminalPane::formatDroppedPaths(paths, [](const QString& path) {
                return shell_quote::quotePosix(path);
            });
        }
    }
    for (const QUrl& url : mime.urls()) {
        if (url.isLocalFile())
            paths.append(QDir::toNativeSeparators(url.toLocalFile()));
    }
    return TerminalPane::formatDroppedPaths(paths, [](const QString& path) {
        return shell_quote::quotePosix(path);
    });
}

WindowId SshSetup::windowFor(const Question& question) const
{
    if (question.pane.isNull())
        return windows_.context().window;
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(question.pane)));
    return group ? group->windowId : WindowId();
}

void SshSetup::askLater(const QPointer<SshSetup>& self, Question question)
{
    QMetaObject::invokeMethod(qApp, [self, question = std::move(question)] {
        if (!self || question.question.over.stop_requested())
            return;
        if (question.question.newHost && !self->windows_.settings().value(askForNewHosts).toBool()) {
            question.reply(QStringList());
            return;
        }
        if (self->isSkipped(question)) {
            self->handleSkipped(question);
            return;
        }
        self->ask(question);
    });
}

void SshSetup::ask(Question question)
{
    if (!question.held) {
        auto& held = tunnelSecrets_[question.tunnel];
        if (!held)
            held = std::make_shared<LoginSecrets::Held>();
        question.held = held;
    }
    if (answers(question))
        return;
    if (question.onlyKnown) {
        question.reply(std::nullopt);
        return;
    }
    if (!question.pane.isNull())
        emit loginWaits(question.pane);
    const QString files = question.files;
    questions_.push_back(std::move(question));
    askNext();
    if (!filesQuestion(files).isEmpty())
        emit filesAsk(files);
}

QString SshSetup::filesQuestion(const QString& reference) const
{
    if (reference.isEmpty())
        return {};
    if (turn_ && turn_->dialog && turn_->files == reference)
        return turn_->title;
    const auto waiting = std::ranges::find_if(questions_, [&](const Question& question) {
        return question.files == reference && !question.question.over.stop_requested();
    });
    return waiting == questions_.end() ? QString() : waiting->question.title;
}

QString SshSetup::terminalQuestion(PaneId pane) const
{
    if (turn_ && turn_->dialog && turn_->pane == pane)
        return turn_->title;
    const auto waiting = std::ranges::find_if(questions_, [&](const Question& question) {
        return question.pane == pane && !question.question.over.stop_requested();
    });
    return waiting == questions_.end() ? QString() : waiting->question.title;
}

bool SshSetup::answers(const Question& question)
{
    const QString& secret = question.question.secret;
    if (secret.isEmpty() || !question.held)
        return false;
    const auto known = secrets_.find(secret, *question.held);
    if (known)
        question.reply(SshAnswer({*known}, judge(secret, *known)));
    return known.has_value();
}

bool SshSetup::isSkipped(const Question& question) const
{
    return isTerminalLogin(question) && question.loginId <= skipThrough_;
}

void SshSetup::handleSkipped(const Question& question)
{
    if (question.question.over.stop_requested())
        return;
    if (!answers(question))
        question.reply(std::nullopt);
}

std::function<void(bool)> SshSetup::judge(const QString& secret, const QString& text)
{
    return [self = QPointer(this), secret, text](bool right) {
        QMetaObject::invokeMethod(qApp, [=] {
            if (!self)
                return;
            QString error;
            if (!right)
                self->secrets_.refuse(secret, text);
            else if (!self->secrets_.accept(secret, text, &error))
                self->windows_.setStatus(self->windows_.context().window,
                                         QCoreApplication::translate("Muxora", "The password was not saved: %1").arg(error));
        });
    };
}

bool SshSetup::hasOtherLogins(const Question& current) const
{
    if (!isTerminalLogin(current))
        return false;
    if (std::ranges::any_of(questions_, [](const Question& q) {
            return isTerminalLogin(q) && !q.question.over.stop_requested();
        }))
        return true;
    for (auto it = sshPanes_.cbegin(); it != sshPanes_.cend(); ++it) {
        if (it->pane == current.pane)
            continue;
        const TerminalSession& session = it.key()->session();
        if (session.connecting() || session.waiting())
            return true;
    }
    return false;
}

void SshSetup::skipAll()
{
    skipThrough_ = ++nextLogin_;
    for (auto it = sshPanes_.cbegin(); it != sshPanes_.cend(); ++it) {
        if (it.key()->session().waiting())
            *it->skipNext = true;
    }
    std::deque<Question> kept;
    std::deque<Question> skipped;
    for (Question& question : questions_) {
        if (isSkipped(question))
            skipped.push_back(std::move(question));
        else
            kept.push_back(std::move(question));
    }
    questions_ = std::move(kept);
    for (const Question& question : skipped)
        handleSkipped(question);
}

void SshSetup::askNext()
{
    if (turn_ && turn_->dialog)
        return;
    if (turn_ && turn_->login.stop_requested()) {
        turnEnds_.reset();
        turn_.reset();
    }
    for (;;) {
        const auto found = std::ranges::find_if(questions_, [this](const Question& question) { return !turn_ || question.question.over == turn_->login; });
        if (found == questions_.end())
            return;
        const Question next = std::move(*found);
        questions_.erase(found);
        const WindowId window = windowFor(next);
        if (window.isNull() || next.question.over.stop_requested())
            continue;
        if (answers(next)) // By what the user has just typed for another one.
            continue;
        DialogRequest request;
        request.name = u"SshQuestionDialog"_s;
        request.title = next.question.title;
        request.text = next.question.text;
        request.acceptText = next.question.acceptText;
        if (hasOtherLogins(next)) {
            request.cancelText = QCoreApplication::translate("Muxora", "Skip");
            request.discardText = QCoreApplication::translate("Muxora", "Skip all");
            request.discarded = [self = QPointer(this)] {
                if (self)
                    self->skipAll();
            };
        }
        request.minimumSize = QSize(380, 0);
        for (const SshQuestion::Prompt& prompt : next.question.prompts)
            request.fields << DialogField{QString::number(request.fields.size()), prompt.label,
                                          prompt.hidden ? DialogField::Kind::Password : DialogField::Kind::Text, QString()};
        const auto prompts = request.fields.size();
        const QString secret = next.question.secret;
        if (!secret.isEmpty())
            request.fields << DialogField{rememberField, next.question.rememberText, DialogField::Kind::Check, secrets_.saved(secret)};
        const auto answer = std::make_shared<std::optional<SshAnswer>>();
        request.accepted = [this, answer, prompts, secret, held = next.held](const QVariantMap& values) {
            QStringList texts;
            for (qsizetype i = 0; i < prompts; ++i)
                texts << values.value(QString::number(i)).toString();
            answer->emplace(texts);
            if (secret.isEmpty())
                return;
            secrets_.hold(secret, texts.first(), values.value(rememberField).toBool(), *held);
            (*answer)->judged = judge(secret, texts.first());
        };
        // An open dialog goes with the workspace, after this object.
        request.finished = [self = QPointer(this), answer, reply = next.reply] {
            reply(*answer);
            if (!self)
                return;
            self->turn_->dialog = 0;
            QMetaObject::invokeMethod(self, &SshSetup::askNext, Qt::QueuedConnection);
        };
        if (!next.pane.isNull())
            windows_.activateTab(windows_.model().tabForPane(next.pane)); // So that the user sees what asks.
        const quint64 dialog = windows_.openDialog(window, std::move(request));
        if (!dialog) {
            next.reply(std::nullopt);
            continue;
        }
        const std::stop_token login = next.question.over;
        turn_ = {login, dialog, next.pane, next.files, next.question.title};
        turnEnds_.emplace(login, [self = QPointer(this), login] {
            QMetaObject::invokeMethod(qApp, [self, login] {
                if (self)
                    self->loginOver(login);
            });
        });
        return;
    }
}

void SshSetup::loginOver(const std::stop_token& login)
{
    if (turn_ && turn_->login == login && turn_->dialog)
        windows_.closeDialog(turn_->dialog); // Then the next one asks.
    else
        askNext();
}

} // namespace muxora
