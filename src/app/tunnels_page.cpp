#include "tunnels_page.hpp"

#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QLocale>
#include <QPointer>
#include <QRegularExpression>
#include <QUrl>
#include <optional>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Step = Tunnels::State::Step;

enum Role { Id = Qt::UserRole, Name, Kind, Listen, To, Server, Connections, Status, StepRole, Opens };

QString kindOf(const Tunnel& tunnel)
{
    return tunnel.atServer ? u"remote"_s : tunnel.isProxy() ? u"dynamic"_s : u"local"_s;
}

QString kindName(const Tunnel& tunnel)
{
    return tunnel.atServer     ? QCoreApplication::translate("Muxora", "Remote")
         : tunnel.isProxy() ? QCoreApplication::translate("Muxora", "Dynamic")
                            : QCoreApplication::translate("Muxora", "Local");
}

bool sameDraft(const QVariantMap& a, const QVariantMap& b)
{
    const auto text = [](const QVariantMap& map, const QString& key) { return map.value(key).toString(); };
    const auto flag = [](const QVariantMap& map, const QString& key) { return map.value(key).toBool(); };
    if (text(a, u"name"_s) != text(b, u"name"_s)
        || text(a, u"server"_s) != text(b, u"server"_s)
        || text(a, u"serverReference"_s) != text(b, u"serverReference"_s)
        || text(a, u"kind"_s) != text(b, u"kind"_s)
        || text(a, u"address"_s) != text(b, u"address"_s)
        || text(a, u"port"_s) != text(b, u"port"_s)
        || a.value(u"start"_s).toInt() != b.value(u"start"_s).toInt())
        return false;
    const QString kind = text(a, u"kind"_s);
    const bool remote = kind == "remote"_L1;
    const bool proxyA = kind == "dynamic"_L1 || (remote && flag(a, u"proxy"_s));
    const bool proxyB = kind == "dynamic"_L1 || (remote && flag(b, u"proxy"_s));
    if (proxyA != proxyB)
        return false;
    if (!proxyA)
        return text(a, u"host"_s) == text(b, u"host"_s) && text(a, u"hostPort"_s) == text(b, u"hostPort"_s);
    if (flag(a, u"password"_s) != flag(b, u"password"_s)
        || flag(a, u"environment"_s) != flag(b, u"environment"_s)
        || text(a, u"noProxy"_s) != text(b, u"noProxy"_s))
        return false;
    if (flag(a, u"password"_s) && text(a, u"secret"_s) != text(b, u"secret"_s))
        return false;
    if (remote && flag(a, u"thisComputer"_s) != flag(b, u"thisComputer"_s))
        return false;
    return true;
}

bool sameConfig(const Tunnel& a, const Tunnel& b)
{
    return a.name == b.name && a.server == b.server && a.atServer == b.atServer
        && a.forward.address == b.forward.address && a.forward.port == b.forward.port
        && a.forward.route.host == b.forward.route.host && a.forward.route.port == b.forward.route.port
        && a.forward.route.toThisComputer == b.forward.route.toThisComputer
        && a.start == b.start && a.password == b.password && a.environment == b.environment
        && a.noProxy == b.noProxy;
}

QString formatHostForProbe(const QString& host)
{
    return (host.contains(u':') ? u'[' + host + u']' : host) + u":1"_s;
}

bool isProxyDraft(const QVariantMap& map)
{
    const QString kind = map.value(u"kind"_s).toString();
    return kind == "dynamic"_L1 || (kind == "remote"_L1 && map.value(u"proxy"_s).toBool());
}

} // namespace

TunnelsPage::TunnelsPage(window_system::WindowManager& windows, Tunnels& tunnels, SessionCatalog& catalog,
                         SharedTableState& tableState, window_system::PaneId pane, QObject* parent)
    : ListModel(parent), windows_(windows), tunnels_(tunnels), catalog_(catalog), tableState_(tableState), pane_(pane)
{
    clock_.setInterval(1000);
    connect(&clock_, &QTimer::timeout, this, [this] {
        if (ids_.isEmpty())
            return;
        emit dataChanged(index(0), index(int(ids_.size()) - 1), {Connections, Status});
        if (tableState_.sortRole() == u"connections"_s || tableState_.sortRole() == u"status"_s)
            resort();
    });
    connect(&tableState_, &SharedTableState::columnsChanged, this, &TunnelsPage::columnsChanged);
    connect(&tableState_, &SharedTableState::sortChanged, this, [this] {
        emit sortChanged();
        resort();
    });
    connect(&tunnels_, &Tunnels::changed, this, &TunnelsPage::refresh);
    connect(&tunnels_.store(), &TunnelStore::changed, this, &TunnelsPage::readStore);
    connect(&catalog_, &SessionCatalog::changed, this, &TunnelsPage::readStore); // For the names of the servers.
    readStore();
}

void TunnelsPage::readStore()
{
    QStringList ids = tunnels_.store().tunnels().keys();
    sortIds(ids);
    update(ids_, ids, std::equal_to());
    if (editing_ && !selected_.isEmpty() && !dirty_) {
        if (has(selected_))
            load(selected_);
        else
            closeEditor();
        return;
    }
    ++revision_;
    emit revisionChanged();
}

void TunnelsPage::resort()
{
    QStringList sorted = ids_;
    sortIds(sorted);
    if (sorted != ids_)
        update(ids_, sorted, std::equal_to());
}

void TunnelsPage::sortBy(const QString& role, bool descending)
{
    tableState_.setSort(role, descending);
}

void TunnelsPage::setColumns(const QVariantList& columns)
{
    tableState_.setColumns(columns);
}

void TunnelsPage::sortIds(QStringList& ids) const
{
    if (ids.size() < 2)
        return;
    const auto& known = tunnels_.store().tunnels();
    const QString role = tableState_.sortRole();
    const bool descending = tableState_.sortDescending();
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);

    // Snapshot keys once so live atomic traffic/connection updates or timers
    // cannot violate strict weak ordering mid-sort.
    struct SortKey {
        QString id;
        int connections = 0;
        bool empty = false;
        std::optional<QCollatorSortKey> primary;
        QCollatorSortKey name;
    };
    const bool byConnections = role == u"connections"_s;
    std::vector<SortKey> keys;
    keys.reserve(size_t(ids.size()));
    for (const QString& id : ids) {
        const Tunnel& tunnel = known[id];
        SortKey key{.id = id, .name = order.sortKey(tunnel.name)};
        if (byConnections) {
            const SshTraffic* traffic = tunnels_.state(id).step == Step::Open ? tunnels_.traffic(id) : nullptr;
            key.connections = traffic ? traffic->connections.load() : 0;
        } else {
            const QString text = role == u"kind"_s   ? kindName(tunnel)
                               : role == u"listen"_s ? listenText(tunnel)
                               : role == u"to"_s     ? toText(tunnel)
                               : role == u"server"_s ? serverName(tunnel)
                               : role == u"status"_s ? status(id)
                                                     : tunnel.name;
            key.empty = text.isEmpty();
            key.primary.emplace(order.sortKey(text));
        }
        keys.push_back(std::move(key));
    }
    std::ranges::stable_sort(keys, [&](const SortKey& a, const SortKey& b) {
        if (byConnections) {
            if (a.connections != b.connections)
                return descending ? a.connections > b.connections : a.connections < b.connections;
            return a.name.compare(b.name) < 0;
        }
        if (a.empty != b.empty)
            return b.empty;
        if (const int cmp = a.primary->compare(*b.primary); cmp != 0)
            return descending ? cmp > 0 : cmp < 0;
        return a.name.compare(b.name) < 0;
    });
    for (qsizetype i = 0; i < ids.size(); ++i)
        ids[i] = std::move(keys[size_t(i)].id);
}

QString TunnelsPage::listenText(const Tunnel& tunnel) const
{
    const QStringList words = tunnel.forward.words();
    return (tunnel.atServer ? QCoreApplication::translate("Muxora", "Server %1") : QCoreApplication::translate("Muxora", "This computer %1"))
        .arg(tunnel.forward.address.isEmpty() ? u':' + words.first() : words.first());
}

QString TunnelsPage::toText(const Tunnel& tunnel) const
{
    const QStringList words = tunnel.forward.words();
    return !tunnel.isProxy() ? words.at(1)
         : tunnel.atServer   ? QCoreApplication::translate("Muxora", "Network of this computer (proxy)")
                             : QCoreApplication::translate("Muxora", "Network of the server (proxy)");
}

void TunnelsPage::refresh(const QString& id)
{
    if (const auto state = tunnels_.state(id); state.step == Step::Waiting)
        retries_[id].setRemainingTime(state.seconds * 1000);
    if (const auto row = ids_.indexOf(id); row >= 0)
        emit dataChanged(index(int(row)), index(int(row)));
    if (tableState_.sortRole() == u"connections"_s || tableState_.sortRole() == u"status"_s)
        resort();
    ++revision_;
    emit revisionChanged();
}

bool TunnelsPage::appliedProxy() const
{
    if (selected_.isEmpty())
        return false;
    const auto& known = tunnels_.store().tunnels();
    const auto found = known.constFind(selected_);
    return found != known.constEnd() && found->isProxy();
}

QString TunnelsPage::savedName(const QString& id) const
{
    return tunnels_.store().tunnels().value(id).name;
}

bool TunnelsPage::runs(const QString& id) const
{
    const Step step = tunnels_.state(id).step;
    return step != Step::Stopped && step != Step::Failed;
}

void TunnelsPage::toggle(const QString& id)
{
    if (runs(id)) {
        tunnels_.stop(id);
        return;
    }
    if (editing_ && dirty_ && selected_ == id) {
        askToApplyBeforeStart([this, id] { tunnels_.start(id); });
        return;
    }
    tunnels_.start(id);
}

int TunnelsPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(ids_.size());
}

QHash<int, QByteArray> TunnelsPage::roleNames() const
{
    return {{Id, "tunnelId"}, {Name, "name"}, {Kind, "kind"}, {Listen, "listen"}, {To, "to"}, {Server, "server"},
            {Connections, "connections"}, {Status, "status"}, {StepRole, "step"}, {Opens, "opens"}};
}

QStringList TunnelsPage::servers() const
{
    QStringList names;
    for (const auto& session : catalog_.sessions().sessions()) {
        if (std::holds_alternative<SshTarget>(session.target))
            names << session.name;
    }
    return names + catalog_.hosts().names();
}

QString TunnelsPage::serverName(const Tunnel& tunnel) const
{
    const auto server = catalog_.find(tunnel.server);
    return server ? server->name : QString();
}

QString TunnelsPage::status(const QString& id) const
{
    const Tunnels::State state = tunnels_.state(id);
    switch (state.step) {
    case Step::Stopped: return {};
    case Step::Connecting: return state.text.isEmpty() ? QCoreApplication::translate("Muxora", "Connecting…") : state.text;
    case Step::Waiting:
        return QCoreApplication::translate("Muxora", "Again in %1 s: %2")
            .arg((retries_.value(id).remainingTime() + 999) / 1000).arg(state.text);
    case Step::Failed: return state.text;
    case Step::Open: break;
    }
    const SshTraffic* traffic = tunnels_.traffic(id);
    return traffic ? QLocale().formattedDataSize(traffic->toServer + traffic->fromServer, 1, QLocale::DataSizeTraditionalFormat) : QString();
}

QVariant TunnelsPage::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const QString& id = ids_[index.row()];
    const Tunnel tunnel = tunnels_.store().tunnels()[id];
    const Step step = tunnels_.state(id).step;
    switch (role) {
    case Id: return id;
    case Name: return tunnel.name;
    case Kind: return kindName(tunnel);
    case Listen: return listenText(tunnel);
    case To: return toText(tunnel);
    case Server: return serverName(tunnel);
    case Connections: {
        const SshTraffic* traffic = step == Step::Open ? tunnels_.traffic(id) : nullptr;
        return traffic && traffic->connections > 0 ? QString::number(traffic->connections) : QString();
    }
    case Status: return status(id);
    case StepRole: return QStringList{u"stopped"_s, u"connecting"_s, u"open"_s, u"waiting"_s, u"failed"_s}[int(step)];
    case Opens: return !tunnel.atServer && !tunnel.isProxy();
    }
    return {};
}

void TunnelsPage::startAll()
{
    const auto start = [this] {
        for (const QString& id : QStringList(ids_))
            tunnels_.start(id);
    };
    if (editing_ && dirty_ && !selected_.isEmpty() && !runs(selected_)) {
        askToApplyBeforeStart(start);
        return;
    }
    start();
}

void TunnelsPage::stopAll()
{
    for (const QString& id : QStringList(ids_))
        tunnels_.stop(id);
}

void TunnelsPage::watch(bool shown)
{
    shown ? clock_.start() : clock_.stop();
}

QVariantMap TunnelsPage::settingsMap(const QString& id, const Tunnel& tunnel, const QString& secret) const
{
    const SshForward& forward = tunnel.forward;
    return {{u"id"_s, id},
            {u"name"_s, tunnel.name},
            {u"server"_s, serverName(tunnel)},
            {u"serverReference"_s, tunnel.server},
            {u"kind"_s, id.isEmpty() ? u"local"_s : kindOf(tunnel)},
            {u"address"_s, forward.address},
            {u"port"_s, forward.port ? QString::number(forward.port) : QString()},
            {u"proxy"_s, tunnel.isProxy()},
            {u"host"_s, id.isEmpty() ? u"127.0.0.1"_s : forward.route.host},
            {u"hostPort"_s, forward.route.port ? QString::number(forward.route.port) : QString()},
            {u"start"_s, int(tunnel.start)},
            {u"password"_s, tunnel.password},
            {u"secret"_s, secret},
            {u"environment"_s, tunnel.environment},
            {u"noProxy"_s, id.isEmpty() ? u"localhost,127.0.0.1,::1"_s : tunnel.noProxy},
            {u"thisComputer"_s, forward.route.toThisComputer}};
}

void TunnelsPage::load(const QString& id)
{
    const Tunnel tunnel = tunnels_.store().tunnels().value(id);
    QString secret;
    QString secretError;
    if (tunnel.isProxy() && tunnel.password)
        secret = tunnels_.password(id, &secretError);
    selected_ = id;
    editing_ = true;
    savedBytes_ = tunnel.bytes;
    baseline_ = settingsMap(id, tunnel, secret);
    draft_ = baseline_;
    dirty_ = false;
    clearProblem();
    if (secret.isEmpty() && !secretError.isEmpty())
        fail({}, secretError);
    emit draftChanged();
    emit draftReset();
    ++revision_;
    emit revisionChanged();
}

void TunnelsPage::loadNew()
{
    selected_.clear();
    editing_ = true;
    savedBytes_.clear();
    baseline_ = settingsMap({}, {}, {});
    draft_ = baseline_;
    dirty_ = false;
    clearProblem();
    emit draftChanged();
    emit draftReset();
    ++revision_;
    emit revisionChanged();
    emit focusField(u"name"_s);
}

void TunnelsPage::closeEditor()
{
    selected_.clear();
    editing_ = false;
    savedBytes_.clear();
    baseline_.clear();
    draft_.clear();
    dirty_ = false;
    clearProblem();
    emit draftChanged();
    emit draftReset();
    ++revision_;
    emit revisionChanged();
}

void TunnelsPage::discardDraft()
{
    if (!selected_.isEmpty() && has(selected_))
        load(selected_);
    else
        closeEditor();
}

void TunnelsPage::edit(const QString& id)
{
    if (editing_ && selected_ == id)
        return;
    if (!has(id))
        return;
    confirmLeave([this, id] {
        if (has(id))
            load(id);
    });
}

void TunnelsPage::create()
{
    if (editing_ && selected_.isEmpty() && !dirty_) {
        emit focusField(u"name"_s);
        return;
    }
    confirmLeave([this] { loadNew(); });
}

void TunnelsPage::leave()
{
    if (!editing_)
        return;
    confirmLeave([this] { closeEditor(); });
}

void TunnelsPage::cancel()
{
    if (editing_ && selected_.isEmpty())
        closeEditor();
}

void TunnelsPage::revert()
{
    if (!editing_)
        return;
    if (selected_.isEmpty())
        loadNew();
    else if (has(selected_))
        load(selected_);
    else
        closeEditor();
}

void TunnelsPage::ensureDraftPassword()
{
    if (!draft_.value(u"secret"_s).toString().isEmpty())
        return;
    if (!selected_.isEmpty()) {
        QString error;
        if (const auto stored = tunnels_.existingPassword(selected_, &error)) {
            draft_[u"secret"_s] = *stored;
            return;
        }
        if (!error.isEmpty()) {
            fail({}, error);
            return;
        }
    }
    draft_[u"secret"_s] = Tunnels::makePassword();
}

void TunnelsPage::change(const QString& field, const QVariant& value)
{
    if (!editing_)
        return;
    const bool neededPasswordBefore = isProxyDraft(draft_) && draft_.value(u"password"_s).toBool();
    const QVariant previous = draft_.value(field);
    draft_[field] = value;
    if (field == "server"_L1) {
        const QString baselineRef = baseline_.value(u"serverReference"_s).toString();
        const auto currentServer = baselineRef.isEmpty() ? std::nullopt : catalog_.find(baselineRef);
        if (currentServer && value.toString() == baseline_.value(u"server"_s).toString()
            && value.toString() == currentServer->name)
            draft_[u"serverReference"_s] = baselineRef;
        else
            draft_[u"serverReference"_s] = QString();
    }
    if (field == "kind"_L1 && value != previous) {
        const bool remote = value.toString() == "remote"_L1;
        // Others may be on the server too.
        draft_[u"password"_s] = remote;
        draft_[u"environment"_s] = remote;
        draft_[u"thisComputer"_s] = false;
    }
    clearProblem();
    if (!neededPasswordBefore && isProxyDraft(draft_) && draft_.value(u"password"_s).toBool())
        ensureDraftPassword();
    dirty_ = !sameDraft(draft_, baseline_);
    emit draftChanged();
}

void TunnelsPage::regeneratePassword()
{
    if (!editing_)
        return;
    draft_[u"secret"_s] = Tunnels::makePassword();
    clearProblem();
    dirty_ = !sameDraft(draft_, baseline_);
    emit draftChanged();
    emit draftReset();
}

void TunnelsPage::clearProblem()
{
    if (problem_.isEmpty() && problemField_.isEmpty())
        return;
    problem_.clear();
    problemField_.clear();
    emit problemChanged();
}

bool TunnelsPage::fail(const QString& field, const QString& message)
{
    problem_ = message;
    problemField_ = field;
    emit problemChanged();
    if (!field.isEmpty())
        emit focusField(field);
    return false;
}

bool TunnelsPage::apply()
{
    if (!editing_)
        return false;
    clearProblem();
    const auto text = [&](const QString& key) { return draft_.value(key).toString().trimmed(); };
    if (!selected_.isEmpty() && !has(selected_))
        return fail({}, QCoreApplication::translate("Muxora", "This tunnel was deleted."));

    const QString name = text(u"name"_s);
    if (name.isEmpty())
        return fail(u"name"_s, QCoreApplication::translate("Muxora", "Enter a name for the tunnel."));

    const QString serverText = text(u"server"_s);
    if (serverText.isEmpty())
        return fail(u"server"_s, QCoreApplication::translate("Muxora", "Choose or enter a server."));
    const QString kept = text(u"serverReference"_s);
    QString server;
    if (!kept.isEmpty()) {
        // The user did not edit the server field: keep the original reference even
        // if that session was renamed, and fail rather than re-resolving by old name if deleted.
        const auto keptServer = catalog_.find(kept);
        if (!keptServer || !std::holds_alternative<SshTarget>(keptServer->target)) {
            return fail(u"server"_s, !SessionCatalog::sessionId(kept).isEmpty()
                ? QCoreApplication::translate("Muxora", "This session was deleted.")
                : QCoreApplication::translate("Muxora", "This host is not in the OpenSSH configuration any more."));
        }
        server = kept;
    } else {
        server = catalog_.referenceTo(serverText);
        if (const auto found = catalog_.find(server); !found || !std::holds_alternative<SshTarget>(found->target))
            return fail(u"server"_s, QCoreApplication::translate("Muxora", "This is not the address of a server: %1").arg(serverText));
    }

    const QString listenAddress = text(u"address"_s);
    if (!listenAddress.isEmpty() && !SshForward::parse({formatHostForProbe(listenAddress)}))
        return fail(u"address"_s, QCoreApplication::translate("Muxora", "This listening address is not valid."));

    const QString portText = text(u"port"_s);
    bool portOk = false;
    const int port = portText.toInt(&portOk);
    if (portText.isEmpty() || !portOk || port < 1 || port > 65535)
        return fail(u"port"_s, QCoreApplication::translate("Muxora", "Enter a port from 1 to 65535."));

    const QString kind = text(u"kind"_s);
    const bool atServer = kind == "remote"_L1;
    const bool proxy = kind == "dynamic"_L1 || (atServer && draft_.value(u"proxy"_s).toBool());

    QString host;
    int hostPort = 0;
    if (!proxy) {
        host = text(u"host"_s);
        if (host.isEmpty())
            return fail(u"host"_s, QCoreApplication::translate("Muxora", "Where should the tunnel lead?"));
        if (!SshForward::parse({u"1"_s, formatHostForProbe(host)}))
            return fail(u"host"_s, QCoreApplication::translate("Muxora", "This destination address is not valid."));
        const QString hostPortText = text(u"hostPort"_s);
        bool hostPortOk = false;
        hostPort = hostPortText.toInt(&hostPortOk);
        if (hostPortText.isEmpty() || !hostPortOk || hostPort < 1 || hostPort > 65535)
            return fail(u"hostPort"_s, QCoreApplication::translate("Muxora", "Enter a port from 1 to 65535."));
    }

    const bool usePassword = proxy && draft_.value(u"password"_s).toBool();
    const QString secret = usePassword ? draft_.value(u"secret"_s).toString() : QString();
    if (usePassword && secret.isEmpty())
        return fail(u"secret"_s, QCoreApplication::translate("Muxora", "Enter a password, or turn off the password."));

    Tunnel tunnel = selected_.isEmpty() ? Tunnel() : tunnels_.store().tunnels().value(selected_);
    if (!selected_.isEmpty())
        tunnel.bytes = savedBytes_;
    tunnel.name = name;
    tunnel.server = std::move(server);
    tunnel.atServer = atServer;
    tunnel.start = Tunnel::Start(draft_.value(u"start"_s).toInt());
    tunnel.forward.address = listenAddress;
    tunnel.forward.port = port;
    tunnel.forward.route.host = proxy ? QString() : host;
    tunnel.forward.route.port = proxy ? 0 : hostPort;
    tunnel.password = usePassword;
    tunnel.environment = proxy && draft_.value(u"environment"_s).toBool();
    tunnel.noProxy = proxy ? text(u"noProxy"_s) : QString();
    tunnel.forward.route.toThisComputer = proxy && (!atServer || draft_.value(u"thisComputer"_s).toBool());

    const bool passwordChanged = usePassword
        && (selected_.isEmpty() || !baseline_.value(u"password"_s).toBool() || secret != baseline_.value(u"secret"_s).toString());

    QString error;
    const auto& storedMap = tunnels_.store().tunnels();
    if (!selected_.isEmpty() && storedMap.contains(selected_)
        && storedMap[selected_].bytes == savedBytes_ && sameConfig(tunnel, storedMap[selected_])) {
        if (passwordChanged && !tunnels_.setPassword(selected_, secret, &error))
            return fail({}, error);
    } else if (!tunnels_.save(tunnel, passwordChanged ? std::optional(secret) : std::nullopt, &error)) {
        return fail({}, error);
    }

    load(tunnel.id);
    return true;
}

void TunnelsPage::confirmLeave(const std::function<void()>& proceed)
{
    if (!dirty_) {
        proceed();
        return;
    }
    askToLeave(proceed);
}

bool TunnelsPage::askToLeave(const std::function<void()>& proceed, const std::function<void()>& onInvalid)
{
    Q_ASSERT(dirty_);
    if (askingDialog_ && windows_.raiseDialog(askingDialog_))
        return true;
    window_system::DialogRequest request;
    request.name = u"UnsavedTunnelDialog"_s;
    request.title = selected_.isEmpty()
        ? QCoreApplication::translate("Muxora", "Apply the new tunnel?")
        : QCoreApplication::translate("Muxora", "Apply changes to “%1”?").arg(savedName(selected_));
    request.text = QCoreApplication::translate("Muxora", "Unapplied changes will be lost if you do not apply them.");
    request.acceptText = QCoreApplication::translate("Muxora", "Apply");
    request.discardText = QCoreApplication::translate("Muxora", "Don't save");
    request.discardDestructive = true;
    request.cancelText = QCoreApplication::translate("Muxora", "Cancel");
    request.accepted = [self = QPointer(this), proceed, onInvalid](const QVariantMap&) {
        if (!self)
            return;
        if (self->apply())
            proceed();
        else if (onInvalid)
            onInvalid();
    };
    request.discarded = [self = QPointer(this), proceed] {
        if (!self)
            return;
        self->discardDraft();
        proceed();
    };
    request.finished = [self = QPointer(this)] {
        if (self)
            self->askingDialog_ = 0;
    };
    askingDialog_ = windows_.openDialog(window(), std::move(request));
    return askingDialog_ != 0;
}

void TunnelsPage::askToApplyBeforeStart(const std::function<void()>& start)
{
    if (askingDialog_ && windows_.raiseDialog(askingDialog_))
        return;
    window_system::DialogRequest request;
    request.name = u"ApplyTunnelDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Apply changes before starting?");
    request.text = QCoreApplication::translate("Muxora", "“%1” has unapplied changes.").arg(savedName(selected_));
    request.acceptText = QCoreApplication::translate("Muxora", "Apply and start");
    request.cancelText = QCoreApplication::translate("Muxora", "Cancel");
    request.accepted = [self = QPointer(this), start](const QVariantMap&) {
        if (self && self->apply())
            start();
    };
    request.finished = [self = QPointer(this)] {
        if (self)
            self->askingDialog_ = 0;
    };
    askingDialog_ = windows_.openDialog(window(), std::move(request));
}

void TunnelsPage::remove(const QString& id)
{
    window_system::DialogRequest request;
    request.name = u"RemoveTunnelDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Delete the tunnel?");
    request.text = QCoreApplication::translate("Muxora", "\"%1\" and its password are deleted for good.").arg(tunnels_.store().tunnels()[id].name);
    request.acceptText = QCoreApplication::translate("Muxora", "Delete");
    request.destructive = true;
    request.accepted = [self = QPointer(this), id](const QVariantMap&) {
        if (!self)
            return;
        QString error;
        if (!self->tunnels_.remove(id, &error)) {
            self->fail({}, error);
            return;
        }
        if (self->selected_ == id)
            self->closeEditor();
    };
    windows_.openDialog(window(), std::move(request));
}

void TunnelsPage::copy(const QString& text) const
{
    QGuiApplication::clipboard()->setText(text);
}

QString TunnelsPage::address(const QString& id) const
{
    const SshForward& forward = tunnels_.store().tunnels()[id].forward;
    return forward.address.isEmpty() || forward.address == u'*' ? u"127.0.0.1:%1"_s.arg(forward.port) : forward.words().first();
}

QString TunnelsPage::command(const QString& id, bool hidePassword) const
{
    static const QRegularExpression password(u"(//[^:/@]+:)[^@]+@"_s);
    const QString command = tunnels_.command(id);
    return hidePassword ? QString(command).replace(password, u"\\1…@"_s) : command;
}

void TunnelsPage::openInBrowser(const QString& id) const
{
    QDesktopServices::openUrl(QUrl(u"http://"_s + address(id)));
}

window_system::WindowId TunnelsPage::window() const
{
    if (!pane_.isNull()) {
        const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane_)));
        if (group)
            return group->windowId;
    }
    return windows_.context().window;
}

} // namespace muxora
