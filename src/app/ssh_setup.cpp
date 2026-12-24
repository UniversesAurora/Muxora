#include "ssh_setup.hpp"

#include "agent_control.hpp"
#include "config_sync.hpp"
#include "keys_page.hpp"
#include "sessions_page.hpp"
#include "ssh/ssh_shell_transport.hpp"
#include "terminal/shell_integration/unix_shell.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_setup.hpp"
#include "tunnels_page.hpp"
#include "workspace_host/quick_placeholder.hpp"
#include "x11/x11_server.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto terminalType = u"terminal.ssh"_s;
const auto listType = u"sessions"_s;
const auto tunnelsType = u"tunnels"_s;
const auto keysType = u"keys"_s;
const auto targetKey = u"target"_s;
const auto askForNewHosts = u"ssh.askForNewHosts"_s;
const auto reconnect = u"ssh.reconnect.enabled"_s;
const auto reconnectLimit = u"ssh.reconnect.limit"_s;
const auto rememberField = u"remember"_s;
const auto inTmux = u"ssh.tmux"_s;
const auto sftpCommand = u"ssh.sftpCommand"_s;
const auto display = u"x11.display"_s;
const auto displayProgram = u"x11.program"_s;

} // namespace

void SshSetup::declareSettings(SettingsRegistry& settings)
{
    const auto category = u"ssh"_s;
    settings.addCategory({category, u"SSH"_s});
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
    KeysPage::declareSettings(settings);
    ConfigSync::declareSettings(settings);
    AgentControl::declareSettings(settings);
    settings.add({.category = category,
                  .id = display,
                  .title = QCoreApplication::translate("Muxora", "X server for graphical programs"),
                  .description = QCoreApplication::translate("Muxora", "Its address, such as “localhost:0”. Empty: one that is running, or else VcXsrv, which is started when a program needs it. Used by servers with ForwardX11 in their configuration."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString()});
    settings.add({.category = category,
                  .id = displayProgram,
                  .title = QCoreApplication::translate("Muxora", "Path of VcXsrv"),
                  .description = QCoreApplication::translate("Muxora", "Empty: where it is usually installed. When it starts, Windows may ask whether others in the network may reach it; it works without that."),
                  .kind = SettingDefinition::Kind::Text,
                  .defaultValue = QString()});
}

SshSetup::SshSetup(WindowManager& windows, QuickWorkspace& workspace, TerminalSetup& terminals, QQmlEngine& engine,
                   const QString& userDirectory, const QString& directory)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , terminals_(terminals)
    , engine_(engine)
    , catalog_(userDirectory, directory)
    , secrets_(std::make_unique<SystemSecretStore>())
    , tunnels_(userDirectory, std::make_unique<SystemSecretStore>(),
               {.ask = [self = QPointer(this)](const QString& id, const SshQuestion& question, const auto& reply) {
                    askLater(self, {{}, id, question, reply, {}});
                },
                .retries = [this](const QString& server, int attempt) { return mayRetry(server, attempt); },
                .find = [this](const QString& server) {
                    const auto found = catalog_.find(server);
                    return found ? std::optional(found->target) : std::nullopt;
                }})
{
    connect(&catalog_, &SessionCatalog::changed, this, [this] {
        reportProblems();
        refreshPlaces();
        emit terminals_.viewSettingsChanged();
    });
    connect(&windows_.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains(sftpCommand))
            refreshPlaces();
        if (ids.contains(display) || ids.contains(displayProgram))
            setUpX11();
        if (ids.contains(KeysPage::storage))
            KeysPage::offerToMove(windows_, catalog_);
    });
    setUpX11();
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
    windows_.commands().add({u"ssh.connect"_s, QCoreApplication::translate("Muxora", "Connect to a server…"), u"file"_s,
                             {}, {}, [this](const CommandContext&) {
                                 connectQuickly();
                                 return true;
                             },
                             {u"file"_s, u"newTab"_s}, 9});
    windows_.commands().add({u"ssh.tunnels"_s, QCoreApplication::translate("Muxora", "Tunnels"), u"file"_s, {}, {},
                             [this](const CommandContext& context) {
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Tunnels"), tunnelsType, {}}, context.group).isNull();
                             },
                             {u"file"_s, u"newTab"_s}, 9});
    windows_.commands().add({u"ssh.keys"_s, QCoreApplication::translate("Muxora", "Private keys"), u"file"_s, {}, {},
                             [this](const CommandContext& context) {
                                 return !windows_.addTab(context.window, {QCoreApplication::translate("Muxora", "Private keys"), keysType, {}}, context.group).isNull();
                             },
                             {u"file"_s, u"newTab"_s}, 9});
    SessionsPage::addCommands(windows_, catalog_, listType, [this](const CommandContext& context) {
        const QQuickItem* item = workspace_.content(context.pane);
        return item ? qobject_cast<SessionsPage*>(item->property("sessions").value<QObject*>()) : nullptr;
    });
}

QQuickItem* SshSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType == listType) {
        auto* page = new SessionsPage(windows_, workspace_, catalog_, [this](const QString& reference, bool window) {
            openTab(window ? windows_.createWindow() : windows_.context().window, reference);
        });
        QQuickItem* item = createStyledPage(engine_, windows_, u"SessionsPage"_s, {{u"sessions"_s, QVariant::fromValue<QObject*>(page)},
                                                                                 {u"texts"_s, SessionsPage::texts()}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == tunnelsType) {
        auto* page = new TunnelsPage(windows_, tunnels_, catalog_);
        QQuickItem* item = createStyledPage(engine_, windows_, u"TunnelsPage"_s, {{u"tunnels"_s, QVariant::fromValue<QObject*>(page)},
                                                                                {u"texts"_s, TunnelsPage::texts()}});
        page->setParent(item);
        return item;
    }
    if (options.contentType == keysType) {
        auto* page = new KeysPage(windows_, catalog_);
        QQuickItem* item = createStyledPage(engine_, windows_, u"KeysPage"_s, {{u"keys"_s, QVariant::fromValue<QObject*>(page)},
                                                                             {u"texts"_s, KeysPage::texts()}});
        page->setParent(item);
        return item;
    }
    if (options.contentType != terminalType)
        return nullptr;
    const QString reference = options.state.value(targetKey).toString();
    // Called on the thread that logs in.
    const auto askUser = [self = QPointer(this), pane, held = std::make_shared<LoginSecrets::Held>()](const SshQuestion& question, const auto& reply) {
        askLater(self, {pane, {}, question, reply, held});
    };
    const auto host = std::make_shared<QString>(); // As the shell calls it.
    const auto use = std::make_shared<std::shared_ptr<void>>(); // Of the tunnels for terminals of the server.
    const auto connectTo = [this, reference, askUser, pane, host, use](
                               const terminal_core::Size& size, TerminalTransport::Callbacks callbacks,
                               QString* error) -> std::unique_ptr<TerminalTransport> {
        const auto server = catalog_.find(reference);
        if (!server) {
            *error = SessionCatalog::sessionId(reference).isEmpty()
                ? QCoreApplication::translate("Muxora", "This is not the address of a server: %1").arg(reference)
                : QCoreApplication::translate("Muxora", "This session was deleted.");
            return nullptr;
        }
        host->clear();
        *use = tunnels_.terminalOpens(reference);
        SshShellCommand command{.terminal = terminals_.terminalType(server->settings).toUtf8()};
        const bool reports = terminals_.integratesShells(server->settings);
        const bool lasts = windows_.settings().value(inTmux, server->settings).toBool();
        if (reports || lasts) {
            command.asks = tunnels_.lendsTo(reference);
            const RemoteShell shell = remoteShell({.directory = windows_.paneOptions(pane).state.value(TerminalSetup::directoryKey).toString(),
                                                   .asksForVariables = command.asks,
                                                   .reports = reports,
                                                   .tmuxSession = lasts ? u"muxora-"_s + pane.toString(QUuid::WithoutBraces).first(8) : QString(),
                                                   .withoutTmux = QCoreApplication::translate("Muxora", "There is no tmux on this server, so what runs here ends with the connection.")});
            command.command = shell.command;
            command.mark = shell.mark;
        }
        auto transport = std::make_unique<SshShellTransport>(server->target, command, askUser, size, std::move(callbacks));
        if (command.asks)
            tunnels_.whenKnown(reference, [tell = transport->teller()](const QStringList& variables) { tell(remoteVariables(variables)); });
        return transport;
    };
    TerminalPane* item = terminals_.createPane({}, connectTo, pane, [this, reference, name = options.title]() -> TerminalSetup::Description {
        const auto server = catalog_.find(reference);
        return server ? TerminalSetup::Description{server->name, server->target.host, server->settings} : TerminalSetup::Description{name};
    });
    connect(&item->session(), &TerminalSession::ended, this, [use] { use->reset(); });
    item->session().setRetry([this, reference](int attempt) { return mayRetry(reference, attempt); });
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
        terminals_.reportSettings(host, catalog_.find(host)->settings);
    for (const auto& session : catalog_.sessions().sessions())
        terminals_.reportSettings(session.name, session.settings);
}

bool SshSetup::open(const QString& reference, const QString& directory)
{
    return openTab(windows_.context().window, reference, directory);
}

bool SshSetup::openTab(WindowId window, const QString& reference, const QString& directory)
{
    const auto server = catalog_.find(reference);
    QVariantMap state{{targetKey, reference}};
    if (!directory.isEmpty())
        state.insert(TerminalSetup::directoryKey, directory);
    return server && !windows_.addTab(window, {server->name, terminalType, state}).isNull();
}

ServerFiles::Server SshSetup::filesOf(const SessionCatalog::Server& server) const
{
    return {server.target, windows_.settings().value(sftpCommand, server.settings).toString()};
}

std::shared_ptr<FilePlace> SshSetup::files(const QString& reference)
{
    std::weak_ptr<ServerFiles>& known = places_[reference];
    if (const auto place = known.lock())
        return place;
    const auto server = catalog_.find(reference);
    if (!server)
        return nullptr;
    const auto held = std::make_shared<LoginSecrets::Held>();
    const auto ask = [self = QPointer(this), reference, held](bool onlyKnown) {
        return [=](const SshQuestion& question, const SshReply& reply) {
            askLater(self, {{}, {}, question, reply, held, reference, onlyKnown});
        };
    };
    const auto here = [self = QPointer(this)](auto what) {
        QMetaObject::invokeMethod(qApp, [self, what] {
            if (self)
                what(*self);
        });
    };
    const auto place = std::make_shared<ServerFiles>(reference, filesOf(*server), ServerFiles::Questions{
        .ask = ask(false),
        .known = ask(true),
        .notice = [here](const QString& text) {
            here([text](SshSetup& self) { self.windows_.setStatus(self.windows_.context().window, text); });
        },
        .over = [here, reference] { here([reference](SshSetup& self) { self.endQuestions(reference); }); }});
    known = place;
    return place;
}

void SshSetup::refreshPlaces()
{
    places_.removeIf([](const auto& place) { return place.value().expired(); });
    for (auto it = places_.cbegin(); it != places_.cend(); ++it) {
        if (const auto server = catalog_.find(it.key()))
            it.value().lock()->setServer(filesOf(*server));
    }
}

void SshSetup::endQuestions(const QString& place)
{
    std::erase_if(questions_, [&](const Question& question) { return question.place == place && !question.onlyKnown; });
    if (asked_.second == place)
        windows_.closeDialog(asked_.first);
}

void SshSetup::connectQuickly()
{
    const WindowId window = windows_.context().window;
    DialogRequest request;
    request.name = u"ConnectDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Connect to a server");
    request.text = QCoreApplication::translate("Muxora", "user@host:port, or the name of a session or of a host in the OpenSSH configuration");
    request.fields = {{targetKey, {}, DialogField::Kind::Text, QString()}};
    request.acceptText = QCoreApplication::translate("Muxora", "Connect");
    request.minimumSize = QSize(380, 0);
    request.acceptable = [this](const QVariantMap& values) {
        return !catalog_.referenceTo(values.value(targetKey).toString()).isEmpty();
    };
    request.accepted = [this, window](const QVariantMap& values) {
        openTab(window, catalog_.referenceTo(values.value(targetKey).toString()));
    };
    windows_.openDialog(window, std::move(request));
}

bool SshSetup::mayRetry(const QString& reference, int attempt) const
{
    if (catalog_.gone(reference))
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
    return terminal.contentType == terminalType ? terminal.state.value(targetKey).toString() : QString();
}

WindowId SshSetup::windowFor(const Question& question) const
{
    if (!question.place.isEmpty())
        return windows_.context().window;
    if (question.pane.isNull())
        return tunnels_.state(question.tunnel).step == Tunnels::State::Step::Connecting ? windows_.context().window : WindowId();
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(question.pane)));
    return group ? group->windowId : WindowId();
}

void SshSetup::askLater(const QPointer<SshSetup>& self, Question question)
{
    QMetaObject::invokeMethod(qApp, [self, question = std::move(question)] {
        if (!self)
            return;
        if (question.question.newHost && !self->windows_.settings().value(askForNewHosts).toBool())
            question.reply(QStringList());
        else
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
        emit waitsForUser(question.pane);
    questions_.push_back(std::move(question));
    if (!asking_)
        askNext();
}

bool SshSetup::answers(const Question& question)
{
    const QString& secret = question.question.secret;
    if (secret.isEmpty())
        return false;
    const auto known = secrets_.find(secret, *question.held);
    if (known)
        question.reply(SshAnswer({*known}, judge(secret, *known, false)));
    return known.has_value();
}

std::function<void(bool)> SshSetup::judge(const QString& secret, const QString& text, bool remember)
{
    return [self = QPointer(this), secret, text, remember](bool right) {
        QMetaObject::invokeMethod(qApp, [=] {
            if (!self)
                return;
            QString error;
            if (!right)
                self->secrets_.refuse(secret, text);
            else if (remember && !self->secrets_.save(secret, text, &error))
                self->windows_.setStatus(self->windows_.context().window,
                                         QCoreApplication::translate("Muxora", "The password was not saved: %1").arg(error));
        });
    };
}

void SshSetup::askNext()
{
    asking_ = false;
    asked_ = {};
    while (!questions_.empty()) {
        const Question next = std::move(questions_.front());
        questions_.pop_front();
        const WindowId window = windowFor(next);
        if (window.isNull())
            continue; // Closed or stopped in the meantime, which ended the login.
        if (answers(next)) // By what the user has just typed for another one.
            continue;
        DialogRequest request;
        request.name = u"SshQuestionDialog"_s;
        request.title = next.question.title;
        request.text = next.question.text;
        request.acceptText = next.question.acceptText;
        request.minimumSize = QSize(380, 0);
        for (const SshQuestion::Prompt& prompt : next.question.prompts)
            request.fields << DialogField{QString::number(request.fields.size()), prompt.label,
                                          prompt.hidden ? DialogField::Kind::Password : DialogField::Kind::Text, QString()};
        const auto prompts = request.fields.size();
        const QString secret = next.question.secret;
        if (!secret.isEmpty())
            request.fields << DialogField{rememberField, next.question.rememberText, DialogField::Kind::Check, secrets_.saved(secret)};
        request.applies = [this, next] { return !windowFor(next).isNull(); };
        const auto answer = std::make_shared<std::optional<SshAnswer>>();
        request.accepted = [this, answer, prompts, secret, held = next.held](const QVariantMap& values) {
            QStringList texts;
            for (qsizetype i = 0; i < prompts; ++i)
                texts << values.value(QString::number(i)).toString();
            answer->emplace(texts);
            if (secret.isEmpty())
                return;
            secrets_.hold(secret, texts.first(), *held);
            const bool remember = values.value(rememberField).toBool();
            if (!remember)
                secrets_.remove(secret);
            (*answer)->judged = judge(secret, texts.first(), remember);
        };
        // An open dialog goes with the workspace, after this object.
        request.finished = [self = QPointer(this), answer, reply = next.reply] {
            reply(*answer);
            if (self)
                QMetaObject::invokeMethod(self, &SshSetup::askNext, Qt::QueuedConnection);
        };
        if (!next.pane.isNull())
            windows_.activateTab(windows_.model().tabForPane(next.pane)); // So that the user sees what asks.
        asking_ = true;
        if (const quint64 dialog = windows_.openDialog(window, std::move(request))) {
            asked_ = {dialog, next.place};
            return;
        }
        asking_ = false;
        next.reply(std::nullopt);
    }
}

} // namespace muxora
