#include "ssh_setup.hpp"

#include "ssh/ssh_shell_transport.hpp"
#include "terminal/shell_integration/unix_shell.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_setup.hpp"
#include "tunnels_page.hpp"
#include "workspace_host/quick_placeholder.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDir>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto terminalType = u"terminal.ssh"_s;
const auto listType = u"sessions"_s;
const auto tunnelsType = u"tunnels"_s;
const auto targetKey = u"target"_s;
const auto askForNewHosts = u"ssh.askForNewHosts"_s;
const auto reconnect = u"ssh.reconnect.enabled"_s;
const auto reconnectLimit = u"ssh.reconnect.limit"_s;
const auto rememberField = u"remember"_s;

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
}

SshSetup::SshSetup(WindowManager& windows, QuickWorkspace& workspace, TerminalSetup& terminals, QQmlEngine& engine,
                   const QString& userDirectory, const QString& directory)
    : QObject(&workspace)
    , windows_(windows)
    , terminals_(terminals)
    , engine_(engine)
    , directory_(directory)
    , hosts_((directory.isEmpty() ? QDir::homePath() + u"/.ssh"_s : directory) + u"/config"_s)
    , hostSettings_(userDirectory, hosts_)
    , secrets_(std::make_unique<SystemSecretStore>())
    , tunnels_(userDirectory, std::make_unique<SystemSecretStore>(),
               {.ask = [self = QPointer(this)](const QString& id, const SshQuestion& question, const auto& reply) {
                    askLater(self, {{}, id, question, reply, {}});
                },
                .retries = [this](const SshTarget& server, int attempt) { return mayRetry(server.host, attempt); },
                .directory = directory})
{
    const auto remember = [this] {
        for (const QString& host : hosts())
            listed_.insert(host);
    };
    remember();
    connect(&hosts_, &SshHosts::changed, this, remember);
    connect(&hosts_, &SshHosts::changed, this, &SshSetup::hostsChanged);
    connect(&hostSettings_, &HostSettings::changed, this, [this] {
        reportHostSettings();
        emit terminals_.viewSettingsChanged();
    });
    QMetaObject::invokeMethod(this, &SshSetup::reportHostSettings, Qt::QueuedConnection); // Once there is a window.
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
}

QQuickItem* SshSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType == listType)
        return createStyledPage(engine_, windows_, u"SessionsPage"_s, {{u"sessions"_s, QVariant::fromValue<QObject*>(this)},
            {u"texts"_s, QVariantMap{
                {u"connect"_s, QCoreApplication::translate("Muxora", "Connect to a server…")},
                {u"empty"_s, QCoreApplication::translate("Muxora", "Hosts from the OpenSSH configuration (.ssh/config) appear here.")}}}});
    if (options.contentType == tunnelsType) {
        auto* page = new TunnelsPage(windows_, tunnels_, [this] { return hosts(); });
        QQuickItem* item = createStyledPage(engine_, windows_, u"TunnelsPage"_s, {{u"tunnels"_s, QVariant::fromValue<QObject*>(page)},
                                                                                {u"texts"_s, TunnelsPage::texts()}});
        page->setParent(item);
        return item;
    }
    if (options.contentType != terminalType)
        return nullptr;
    const QString text = options.state.value(targetKey).toString();
    // Called on the thread that logs in.
    const auto askUser = [self = QPointer(this), pane, held = std::make_shared<LoginSecrets::Held>()](const SshQuestion& question, const auto& reply) {
        askLater(self, {pane, {}, question, reply, held});
    };
    const auto host = std::make_shared<QString>(); // As the shell calls it.
    const auto use = std::make_shared<std::shared_ptr<void>>(); // Of the tunnels for terminals of the server.
    const auto connectTo = [this, text, askUser, pane, host, use](
                               const terminal_core::Size& size, TerminalTransport::Callbacks callbacks,
                               QString* error) -> std::unique_ptr<TerminalTransport> {
        auto target = SshTarget::parse(text);
        if (!target) {
            *error = QCoreApplication::translate("Muxora", "This is not the address of a server: %1").arg(text);
            return nullptr;
        }
        target->directory = directory_;
        host->clear();
        *use = tunnels_.terminalOpens(*target);
        SshShellCommand command;
        if (terminals_.integratesShells(hostSettings_.of(target->host))) {
            command.asks = tunnels_.lendsTo(*target);
            const RemoteShell shell = remoteShell(windows_.paneOptions(pane).state.value(TerminalSetup::directoryKey).toString(), command.asks);
            command.command = shell.command;
            command.mark = shell.mark;
        }
        auto transport = std::make_unique<SshShellTransport>(*target, command, askUser, size, std::move(callbacks));
        if (command.asks)
            tunnels_.whenKnown(*target, [tell = transport->teller()](const QStringList& variables) { tell(remoteVariables(variables)); });
        return transport;
    };
    TerminalPane* item = terminals_.createPane({}, connectTo, pane, [this, text]() -> TerminalSetup::Description {
        const QString server = SshTarget::parse(text).value_or(SshTarget()).host;
        return {text, server, hostSettings_.of(server)};
    });
    connect(&item->session(), &TerminalSession::ended, this, [use] { use->reset(); });
    item->session().setRetry([this, text](int attempt) {
        const auto target = SshTarget::parse(text);
        return target && mayRetry(target->host, attempt);
    });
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

void SshSetup::reportHostSettings()
{
    if (!hostSettings_.problem().isEmpty())
        windows_.setStatus(windows_.context().window, hostSettings_.problem());
    for (const QString& host : hosts())
        terminals_.reportSettings(host, hostSettings_.of(host));
}

QString SshSetup::problem() const
{
    QStringList files;
    for (const QString& file : hosts_.unreadable())
        files << QDir::toNativeSeparators(file);
    return files.isEmpty() ? QString()
                           : QCoreApplication::translate("Muxora", "Some hosts may be missing. This cannot be read: %1").arg(files.join(u", "_s));
}

bool SshSetup::open(const QString& target)
{
    return openTab(windows_.context().window, target);
}

bool SshSetup::openTab(WindowId window, const QString& target)
{
    return !windows_.addTab(window, {target, terminalType, {{targetKey, target}}}).isNull();
}

void SshSetup::connectQuickly()
{
    const WindowId window = windows_.context().window;
    DialogRequest request;
    request.name = u"ConnectDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Connect to a server");
    request.text = QCoreApplication::translate("Muxora", "user@host:port, or a name from the OpenSSH configuration");
    request.fields = {{targetKey, {}, DialogField::Kind::Text, QString()}};
    request.acceptText = QCoreApplication::translate("Muxora", "Connect");
    request.minimumSize = QSize(380, 0);
    request.acceptable = [](const QVariantMap& values) {
        return SshTarget::parse(values.value(targetKey).toString()).has_value();
    };
    request.accepted = [this, window](const QVariantMap& values) {
        openTab(window, SshTarget::parse(values.value(targetKey).toString())->text());
    };
    windows_.openDialog(window, std::move(request));
}

bool SshSetup::mayRetry(const QString& host, int attempt) const
{
    // Without its entry, a name could mean another server.
    if (listed_.contains(host) && !hosts().contains(host))
        return false;
    const int limit = windows_.settings().value(reconnectLimit).toInt();
    return windows_.settings().value(reconnect).toBool() && (limit == 0 || attempt <= limit);
}

WindowId SshSetup::windowFor(const Question& question) const
{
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
        if (windows_.openDialog(window, std::move(request)))
            return;
        asking_ = false;
        next.reply(std::nullopt);
    }
}

} // namespace muxora
