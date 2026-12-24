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

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Step = Tunnels::State::Step;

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

} // namespace

TunnelsPage::TunnelsPage(window_system::WindowManager& windows, Tunnels& tunnels, SessionCatalog& catalog, QObject* parent)
    : QAbstractListModel(parent), windows_(windows), tunnels_(tunnels), catalog_(catalog)
{
    clock_.setInterval(1000);
    connect(&clock_, &QTimer::timeout, this, [this] {
        if (!ids_.isEmpty())
            emit dataChanged(index(0), index(int(ids_.size()) - 1));
    });
    connect(&tunnels_, &Tunnels::changed, this, &TunnelsPage::refresh);
    connect(&tunnels_.store(), &TunnelStore::changed, this, &TunnelsPage::readStore);
    connect(&catalog_, &SessionCatalog::changed, this, &TunnelsPage::readStore); // For the names of the servers.
    readStore();
}

void TunnelsPage::readStore()
{
    const auto& known = tunnels_.store().tunnels();
    QStringList ids = known.keys();
    QCollator order;
    order.setNumericMode(true);
    std::ranges::stable_sort(ids, [&](const QString& a, const QString& b) { return order.compare(known[a].name, known[b].name) < 0; });
    if (ids_ != ids) {
        beginResetModel();
        ids_ = ids;
        endResetModel();
    } else if (!ids.isEmpty()) {
        emit dataChanged(index(0), index(int(ids.size()) - 1));
    }
    for (const QString& id : std::as_const(ids_))
        emit tunnelChanged(id);
}

void TunnelsPage::refresh(const QString& id)
{
    if (const auto state = tunnels_.state(id); state.step == Step::Waiting)
        retries_[id].setRemainingTime(state.seconds * 1000);
    if (const auto row = ids_.indexOf(id); row >= 0)
        emit dataChanged(index(int(row)), index(int(row)));
    ++revision_;
    emit revisionChanged();
}

bool TunnelsPage::runs(const QString& id) const
{
    const Step step = tunnels_.state(id).step;
    return step != Step::Stopped && step != Step::Failed;
}

void TunnelsPage::toggle(const QString& id)
{
    runs(id) ? tunnels_.stop(id) : tunnels_.start(id);
}

QVariantMap TunnelsPage::texts()
{
    return {{u"create"_s, QCoreApplication::translate("Muxora", "New tunnel")},
            {u"startAll"_s, QCoreApplication::translate("Muxora", "Start all")},
            {u"stopAll"_s, QCoreApplication::translate("Muxora", "Stop all")},
            {u"empty"_s, QCoreApplication::translate("Muxora", "Tunnels lead a port to somewhere else: to a page that only the server can open, to its network, or from it to yours.")},
            {u"name"_s, QCoreApplication::translate("Muxora", "Name")},
            {u"kind"_s, QCoreApplication::translate("Muxora", "Type")},
            {u"listen"_s, QCoreApplication::translate("Muxora", "Listens at")},
            {u"port"_s, QCoreApplication::translate("Muxora", "Port")},
            {u"to"_s, QCoreApplication::translate("Muxora", "Leads to")},
            {u"server"_s, QCoreApplication::translate("Muxora", "Server")},
            {u"connections"_s, QCoreApplication::translate("Muxora", "Connections")},
            {u"status"_s, QCoreApplication::translate("Muxora", "Traffic / state")},
            {u"start"_s, QCoreApplication::translate("Muxora", "Start")},
            {u"stop"_s, QCoreApplication::translate("Muxora", "Stop")},
            {u"copyAddress"_s, QCoreApplication::translate("Muxora", "Copy the address")},
            {u"browser"_s, QCoreApplication::translate("Muxora", "Open in the browser")},
            {u"local"_s, QCoreApplication::translate("Muxora", "Local")},
            {u"dynamic"_s, QCoreApplication::translate("Muxora", "Dynamic")},
            {u"remote"_s, QCoreApplication::translate("Muxora", "Remote")},
            {u"onlyHere"_s, QCoreApplication::translate("Muxora", "Only this computer")},
            {u"onlyServer"_s, QCoreApplication::translate("Muxora", "Only the server itself")},
            {u"everywhere"_s, QCoreApplication::translate("Muxora", "All networks")},
            {u"fixed"_s, QCoreApplication::translate("Muxora", "A fixed address")},
            {u"lent"_s, QCoreApplication::translate("Muxora", "Network of this computer (proxy)")},
            {u"localHint"_s, QCoreApplication::translate("Muxora", "The server connects to it, so it can be a port that is open to the server only.")},
            {u"dynamicHint"_s, QCoreApplication::translate("Muxora", "A proxy for HTTP and SOCKS; the server connects.")},
            {u"remoteHint"_s, QCoreApplication::translate("Muxora", "This computer connects to it.")},
            {u"lentHint"_s, QCoreApplication::translate("Muxora", "A proxy for HTTP and SOCKS; this computer connects.")},
            {u"password"_s, QCoreApplication::translate("Muxora", "Password")},
            {u"noPassword"_s, QCoreApplication::translate("Muxora", "None")},
            {u"withPassword"_s, QCoreApplication::translate("Muxora", "Required")},
            {u"copy"_s, QCoreApplication::translate("Muxora", "Copy")},
            {u"another"_s, QCoreApplication::translate("Muxora", "Another one")},
            {u"terminalsHere"_s, QCoreApplication::translate("Muxora", "New terminals of this computer use it")},
            {u"terminalsThere"_s, QCoreApplication::translate("Muxora", "New terminals of the server use it")},
            {u"noProxy"_s, QCoreApplication::translate("Muxora", "Except for")},
            {u"thisComputer"_s, QCoreApplication::translate("Muxora", "May reach services of this computer itself")},
            {u"begins"_s, QCoreApplication::translate("Muxora", "Starts")},
            {u"manual"_s, QCoreApplication::translate("Muxora", "By hand")},
            {u"withMuxora"_s, QCoreApplication::translate("Muxora", "With Muxora")},
            {u"withTerminal"_s, QCoreApplication::translate("Muxora", "With terminals of the server")},
            {u"open"_s, QCoreApplication::translate("Muxora", "For terminals that are open already:")},
            {u"copyCommand"_s, QCoreApplication::translate("Muxora", "Copy the command")},
            {u"save"_s, QCoreApplication::translate("Muxora", "Create")},
            {u"cancel"_s, QCoreApplication::translate("Muxora", "Cancel")},
            {u"remove"_s, QCoreApplication::translate("Muxora", "Delete…")}};
}

int TunnelsPage::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(ids_.size());
}

QHash<int, QByteArray> TunnelsPage::roleNames() const
{
    const QByteArrayList names{"tunnelId", "name", "kind", "listen", "to", "server", "connections", "status", "step", "opens"};
    QHash<int, QByteArray> roles;
    for (int i = 0; i < names.size(); ++i)
        roles.insert(Qt::UserRole + i, names[i]);
    return roles;
}

QStringList TunnelsPage::servers() const
{
    QStringList names;
    for (const auto& session : catalog_.sessions().sessions())
        names << session.name;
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
    const QStringList words = tunnel.forward.words();
    const Step step = tunnels_.state(id).step;
    switch (role - Qt::UserRole) {
    case 0: return id;
    case 1: return tunnel.name;
    case 2: return kindName(tunnel);
    case 3:
        return (tunnel.atServer ? QCoreApplication::translate("Muxora", "Server %1") : QCoreApplication::translate("Muxora", "This computer %1"))
            .arg(tunnel.forward.address.isEmpty() ? u':' + words.first() : words.first());
    case 4:
        return !tunnel.isProxy() ? words.at(1)
             : tunnel.atServer   ? QCoreApplication::translate("Muxora", "Network of this computer (proxy)")
                                 : QCoreApplication::translate("Muxora", "Network of the server (proxy)");
    case 5: return serverName(tunnel);
    case 6: {
        const SshTraffic* traffic = step == Step::Open ? tunnels_.traffic(id) : nullptr;
        return traffic && traffic->connections > 0 ? QString::number(traffic->connections) : QString();
    }
    case 7: return status(id);
    case 8: return QStringList{u"stopped"_s, u"connecting"_s, u"open"_s, u"waiting"_s, u"failed"_s}[int(step)];
    case 9: return !tunnel.atServer && !tunnel.isProxy();
    }
    return {};
}

void TunnelsPage::startAll()
{
    for (const QString& id : QStringList(ids_))
        tunnels_.start(id);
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

QVariantMap TunnelsPage::settings(const QString& id) const
{
    const Tunnel tunnel = tunnels_.store().tunnels().value(id);
    const SshForward& forward = tunnel.forward;
    return {{u"id"_s, id},
            {u"name"_s, tunnel.name},
            {u"server"_s, serverName(tunnel)},
            {u"kind"_s, id.isEmpty() ? u"local"_s : kindOf(tunnel)},
            {u"address"_s, forward.address},
            {u"port"_s, forward.port ? QString::number(forward.port) : QString()},
            {u"proxy"_s, tunnel.isProxy()},
            {u"host"_s, id.isEmpty() ? u"127.0.0.1"_s : forward.route.host},
            {u"hostPort"_s, forward.route.port ? QString::number(forward.route.port) : QString()},
            {u"start"_s, int(tunnel.start)},
            {u"password"_s, tunnel.password},
            {u"environment"_s, tunnel.environment},
            {u"noProxy"_s, id.isEmpty() ? u"localhost,127.0.0.1,::1"_s : tunnel.noProxy},
            {u"thisComputer"_s, forward.route.toThisComputer}};
}

QString TunnelsPage::save(const QVariantMap& settings)
{
    const auto text = [&](const QString& name) { return settings[name].toString().trimmed(); };
    Tunnel tunnel = tunnels_.store().tunnels().value(text(u"id"_s));
    const QString server = catalog_.referenceTo(text(u"server"_s));
    if (server.isEmpty()) {
        emit failed(QCoreApplication::translate("Muxora", "This is not the address of a server: %1").arg(text(u"server"_s)));
        return {};
    }
    const QString kind = text(u"kind"_s);
    tunnel.name = text(u"name"_s);
    tunnel.server = server;
    tunnel.atServer = kind == "remote"_L1;
    tunnel.start = Tunnel::Start(settings[u"start"_s].toInt());
    tunnel.forward.address = text(u"address"_s);
    tunnel.forward.port = text(u"port"_s).toInt();
    const bool proxy = kind == "dynamic"_L1 || (tunnel.atServer && settings[u"proxy"_s].toBool());
    if (!proxy && text(u"host"_s).isEmpty()) {
        emit failed(QCoreApplication::translate("Muxora", "Where should the tunnel lead?"));
        return {};
    }
    tunnel.forward.route.host = proxy ? QString() : text(u"host"_s);
    tunnel.forward.route.port = proxy ? 0 : text(u"hostPort"_s).toInt();
    tunnel.password = proxy && settings[u"password"_s].toBool();
    tunnel.environment = proxy && settings[u"environment"_s].toBool();
    tunnel.noProxy = proxy ? text(u"noProxy"_s) : QString();
    tunnel.forward.route.toThisComputer = proxy && (!tunnel.atServer || settings[u"thisComputer"_s].toBool());
    QString error;
    if (tunnels_.store().save(tunnel, &error))
        return tunnel.id;
    emit failed(error);
    return {};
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
        QString error;
        if (self && !self->tunnels_.remove(id, &error))
            emit self->failed(error);
    };
    windows_.openDialog(windows_.context().window, std::move(request));
}

QString TunnelsPage::password(const QString& id)
{
    QString error;
    const QString password = tunnels_.password(id, &error);
    if (password.isEmpty())
        emit failed(error);
    return password;
}

void TunnelsPage::setPassword(const QString& id, const QString& password)
{
    QString error;
    if (!tunnels_.setPassword(id, password, &error))
        emit failed(error);
    emit tunnelChanged(id);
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

} // namespace muxora
