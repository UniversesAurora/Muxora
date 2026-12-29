#include "tunnels.hpp"

#include <QCoreApplication>
#include <QPointer>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QUrl>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QString secretName(const QString& id)
{
    return u"tunnel/"_s + id;
}

// Without characters that shells or addresses treat specially.
QString newPassword()
{
    constexpr QLatin1StringView letters("ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789");
    constexpr int length = 24;
    QString password;
    for (int i = 0; i < length; ++i)
        password += letters[QRandomGenerator::system()->bounded(letters.size())];
    return password;
}

} // namespace

Tunnels::Tunnels(const QString& userDirectory, std::unique_ptr<SecretStore> secrets, Options options, QObject* parent)
    : QObject(parent), store_(userDirectory), secrets_(std::move(secrets)), options_(std::move(options))
{
    connect(&store_, &TunnelStore::changed, this, &Tunnels::storeChanged);
    connect(this, &Tunnels::changed, this, &Tunnels::tellThose);
}

Tunnels::~Tunnels() = default;

Tunnels::State Tunnels::state(const QString& id) const
{
    const auto found = running_.find(id);
    return found == running_.end() ? State() : found->second.state;
}

const SshTraffic* Tunnels::traffic(const QString& id) const
{
    const auto found = running_.find(id);
    return found == running_.end() || !found->second.connection ? nullptr : &found->second.connection->traffic();
}

void Tunnels::start(const QString& id)
{
    const auto found = running_.find(id);
    if (!store_.tunnels().contains(id)
        || (found != running_.end() && found->second.connection)) // Waiting or failed ones start at once.
        return;
    const bool known = found != running_.end();
    Running& running = running_[id];
    if (!known) {
        running.retry.setSingleShot(true);
        running.retry.callOnTimeout(this, [this, id] {
            Running& again = running_[id];
            if (options_.retries(again.tunnel.server, again.waits.tries()))
                open(id);
            else
                set(id, {State::Step::Failed, again.state.text});
        });
    }
    running.tunnel = store_.tunnels()[id];
    running.waits.reset();
    if (running.tunnel.password) {
        QString error;
        running.password = password(id, &error);
        if (running.password.isEmpty()) {
            set(id, {State::Step::Failed, error});
            return;
        }
    }
    open(id);
}

void Tunnels::open(const QString& id)
{
    Running& running = running_[id];
    running.retry.stop();
    const int run = running.run = ++runs_;
    // On the thread of this object, and only as long as it is about this run.
    const auto later = [self = QPointer(this), id, run](const auto& call) {
        QMetaObject::invokeMethod(qApp, [self, id, run, call] {
            if (!self)
                return;
            const auto found = self->running_.find(id);
            if (found != self->running_.end() && found->second.run == run)
                call(self.data());
        });
    };
    SshTunnel::Callbacks callbacks;
    callbacks.progress = [later, id](const QString& text) {
        later([id, text](Tunnels* self) { self->set(id, {State::Step::Connecting, text}); });
    };
    callbacks.opened = [later, id] {
        later([id](Tunnels* self) {
            self->running_[id].waits.opened();
            self->set(id, {State::Step::Open});
        });
    };
    callbacks.ended = [later, id](const SshError& error) { later([id, error](Tunnels* self) { self->end(id, error); }); };
    const auto server = options_.find(running.tunnel.server);
    if (!server) {
        set(id, {State::Step::Failed, QCoreApplication::translate("Muxora", "This session was deleted.")});
        return;
    }
    SshForward forward = running.tunnel.forward;
    if (!running.password.isEmpty()) {
        forward.route.user = proxyUser;
        forward.route.password = running.password.toUtf8();
    }
    running.connection = std::make_unique<SshTunnel>(*server, forward, running.tunnel.atServer,
        [ask = options_.ask, id](const SshQuestion& question, const auto& reply) { ask(id, question, reply); }, callbacks,
        ends_.value(id));
    ends_.insert(id, running.connection->end());
    set(id, {State::Step::Connecting});
}

void Tunnels::end(const QString& id, const SshError& error)
{
    Running& running = running_[id];
    running.connection.reset();
    if (!error.network) {
        set(id, {State::Step::Failed, error.text});
        return;
    }
    // Also one that never worked: when it starts with Muxora, the network may
    // not be there yet.
    const int seconds = running.waits.next();
    if (!options_.retries(running.tunnel.server, running.waits.tries())) {
        set(id, {State::Step::Failed, error.text});
        return;
    }
    running.retry.start(seconds * 1000);
    set(id, {State::Step::Waiting, error.text, seconds});
}

void Tunnels::stop(const QString& id)
{
    if (running_.erase(id))
        emit changed(id);
}

void Tunnels::restart(const QString& id)
{
    // Erases without emitting Stopped so held login secrets stay alive across a settings restart.
    if (running_.erase(id))
        start(id);
}

void Tunnels::set(const QString& id, State state)
{
    running_[id].state = std::move(state);
    emit changed(id);
}

void Tunnels::startOwn()
{
    for (const QString& id : store_.tunnels().keys()) {
        if (store_.tunnels()[id].start == Tunnel::Start::WithMuxora)
            start(id);
    }
}

void Tunnels::storeChanged()
{
    if (saving_)
        storeChangedWhileSaving_ = true;
    else
        applyStoreChange();
}

void Tunnels::applyStoreChange(const QString& passwordChangedId)
{
    QStringList stopped;
    QStringList restarted;
    for (auto& [id, running] : running_) {
        const auto now = store_.tunnels().constFind(id);
        if (now == store_.tunnels().constEnd())
            stopped << id;
        else if (!now->forwardsLike(running.tunnel) || (!passwordChangedId.isEmpty() && id == passwordChangedId && now->password))
            restarted << id;
        else
            running.tunnel = *now;
    }
    for (const QString& id : std::as_const(stopped))
        stop(id);
    for (const QString& id : std::as_const(restarted))
        restart(id);
}

std::shared_ptr<void> Tunnels::terminalOpens(const QString& server)
{
    std::erase_if(servers_, [](const auto& entry) { return entry.second.expired(); });
    for (const auto& [other, use] : servers_) {
        if (other == server)
            return use.lock();
    }
    const auto each = [server](Tunnels* self, const auto& call) {
        for (const QString& id : self->store_.tunnels().keys()) {
            const Tunnel& tunnel = self->store_.tunnels()[id];
            if (tunnel.start == Tunnel::Start::WithTerminal && tunnel.server == server)
                call(id);
        }
    };
    each(this, [this](const QString& id) { start(id); });
    const std::shared_ptr<void> use(nullptr, [self = QPointer(this), each](void*) {
        if (self)
            each(self.data(), [self](const QString& id) { self->stop(id); });
    });
    servers_.emplace_back(server, use);
    return use;
}

QStringList Tunnels::environment(const std::optional<QString>& server) const
{
    for (const auto& [id, running] : running_) {
        const Tunnel& tunnel = running.tunnel;
        // Others may listen at the port of a server until it is ours.
        const bool ready = server ? running.state.step == State::Step::Open : running.state.step != State::Step::Failed;
        if (ready && concerns(tunnel, server))
            return variables(tunnel, running.password);
    }
    return {};
}

bool Tunnels::concerns(const Tunnel& tunnel, const std::optional<QString>& server)
{
    return tunnel.environment && tunnel.atServer == server.has_value() && (!server || tunnel.server == *server);
}

bool Tunnels::lendsTo(const QString& server) const
{
    return std::ranges::any_of(running_, [&](const auto& entry) {
        return entry.second.state.step != State::Step::Failed && concerns(entry.second.tunnel, server);
    });
}

void Tunnels::whenKnown(const QString& server, std::function<void(const QStringList& environment)> tell)
{
    QStringList waiting; // Somebody connects there now, so they need not wait.
    for (const auto& [id, running] : running_) {
        if (running.state.step == State::Step::Waiting && concerns(running.tunnel, server))
            waiting << id;
    }
    for (const QString& id : std::as_const(waiting))
        open(id);
    asking_.push_back({server, std::move(tell)});
    tellThose();
}

void Tunnels::tellThose()
{
    std::erase_if(asking_, [this](const Asking& asking) {
        for (const auto& [id, running] : running_) {
            if (running.state.step == State::Step::Connecting && concerns(running.tunnel, asking.server))
                return false;
        }
        asking.tell(environment(asking.server));
        return true;
    });
}

QString Tunnels::command(const QString& id)
{
    const Tunnel tunnel = store_.tunnels().value(id);
    QString error;
    QStringList words;
    for (const QString& variable : variables(tunnel, tunnel.password ? password(id, &error) : QString())) {
        const QString name = variable.section(u'=', 0, 0);
        const QString value = variable.section(u'=', 1);
#ifdef Q_OS_WIN
        if (!tunnel.atServer) { // For PowerShell, to which names in capitals are the same.
            if (name == name.toLower())
                words << u"$env:%1='%2';"_s.arg(name, QString(value).replace(u'\'', u"''"_s));
            continue;
        }
#endif
        words << name + u"='"_s + QString(value).replace(u'\'', u"'\\''"_s) + u'\'';
    }
    const QString command = words.join(u' ');
    return command.startsWith(u'$') ? command : u"export "_s + command;
}

QStringList Tunnels::variables(const Tunnel& tunnel, const QString& password)
{
    const QString& address = tunnel.forward.address;
    const bool everywhere = address == u'*' || address == "0.0.0.0"_L1 || address == "::"_L1;
    QUrl url;
    url.setScheme(u"http"_s); // Every program knows that one, unlike SOCKS.
    url.setHost(address.isEmpty() || everywhere ? u"127.0.0.1"_s : address);
    url.setPort(tunnel.forward.port);
    if (!password.isEmpty()) // Encoded more than QUrl would, as not every program splits it well.
        url.setUserInfo(u"%1:%2"_s.arg(QLatin1StringView(proxyUser), QString::fromLatin1(QUrl::toPercentEncoding(password))));
    QStringList variables;
    const auto add = [&](const QString& name, const QString& value) {
        variables << name + u'=' + value << name.toUpper() + u'=' + value; // Programs differ.
    };
    for (const auto& name : {u"http_proxy"_s, u"https_proxy"_s, u"all_proxy"_s})
        add(name, url.toString(QUrl::FullyEncoded));
    if (!tunnel.noProxy.isEmpty())
        add(u"no_proxy"_s, tunnel.noProxy);
    return variables;
}

QString Tunnels::makePassword()
{
    return newPassword();
}

std::optional<QString> Tunnels::existingPassword(const QString& id, QString* error) const
{
    error->clear();
    const auto known = secrets_->read(secretName(id), error);
    return known && !known->isEmpty() ? known : std::nullopt;
}

QString Tunnels::password(const QString& id, QString* error)
{
    error->clear();
    if (const auto known = secrets_->read(secretName(id), error); known && !known->isEmpty())
        return *known;
    if (!error->isEmpty())
        return {};
    const QString password = newPassword();
    return secrets_->write(secretName(id), password, error) ? password : QString();
}

bool Tunnels::setPassword(const QString& id, const QString& password, QString* error)
{
    if (!secrets_->write(secretName(id), password.isEmpty() ? newPassword() : password, error))
        return false;
    if (running_.contains(id))
        restart(id);
    return true;
}

bool Tunnels::save(Tunnel& tunnel, const std::optional<QString>& password, QString* error)
{
    saving_ = true;
    storeChangedWhileSaving_ = false;
    QString changedPasswordId;
    QString wrotePasswordId;
    std::optional<QString> previousPassword;
    bool removePasswordOnRollback = false;
    const auto finish = qScopeGuard([&] {
        saving_ = false;
        if (std::exchange(storeChangedWhileSaving_, false) || !changedPasswordId.isEmpty())
            applyStoreChange(changedPasswordId);
    });
    const auto writePassword = [&](const QString& id, QString* writeError) {
        if (!password || !tunnel.password)
            return true;
        if (tunnel.id.isEmpty()) {
            removePasswordOnRollback = true;
        } else {
            QString readError;
            previousPassword = secrets_->read(secretName(id), &readError);
            removePasswordOnRollback = !previousPassword && readError.isEmpty();
        }
        if (!secrets_->write(secretName(id), *password, writeError))
            return false;
        wrotePasswordId = id;
        return true;
    };
    if (!store_.save(tunnel, error, writePassword)) {
        if (!wrotePasswordId.isEmpty()) {
            QString ignored;
            if (previousPassword)
                secrets_->write(secretName(wrotePasswordId), *previousPassword, &ignored);
            else if (removePasswordOnRollback)
                secrets_->remove(secretName(wrotePasswordId));
        }
        return false;
    }
    changedPasswordId = wrotePasswordId;
    return true;
}

bool Tunnels::remove(const QString& id, QString* error)
{
    if (!store_.remove(id, error))
        return false;
    secrets_->remove(secretName(id));
    return true;
}

} // namespace muxora
