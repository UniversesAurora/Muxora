#include "tunnel_store.hpp"

#include "common/json_file.hpp"
#include "edited_json.hpp"
#include "session_catalog.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto usualNoProxy = u"localhost,127.0.0.1,::1"_s;

const QMap<Tunnel::Start, QString> starts{
    {Tunnel::Start::Manual, u"manual"_s}, {Tunnel::Start::WithMuxora, u"muxora"_s}, {Tunnel::Start::WithTerminal, u"terminal"_s}};

QJsonObject toJson(const Tunnel& tunnel)
{
    const SshForward& forward = tunnel.forward;
    const QString type = tunnel.atServer ? u"remote"_s : tunnel.isProxy() ? u"dynamic"_s : u"local"_s;
    const QStringList words = forward.words();
    QJsonObject object{{"name"_L1, tunnel.name},
                       {"server"_L1, tunnel.server},
                       {"type"_L1, type},
                       {"listen"_L1, words.first()},
                       {"start"_L1, starts[tunnel.start]}};
    if (words.size() > 1) {
        object["to"_L1] = words.at(1);
        return object;
    }
    object["password"_L1] = tunnel.password;
    object["environment"_L1] = tunnel.environment;
    object["noProxy"_L1] = tunnel.noProxy;
    if (tunnel.atServer)
        object["thisComputer"_L1] = forward.route.toThisComputer;
    return object;
}

bool isPort(int number)
{
    return number > 0 && number <= 65535;
}

std::optional<Tunnel> fromJson(const QJsonValue& value)
{
    const auto text = [&](QLatin1StringView key) { return value[key].toString(); };
    const QString type = text("type"_L1);
    const bool atServer = type == "remote"_L1;
    QStringList words{text("listen"_L1)};
    if (!value["to"_L1].isUndefined())
        words << text("to"_L1);
    const QString server = text("server"_L1);
    const auto forward = SshForward::parse(words);
    const QString start = value["start"_L1].toString(starts[Tunnel::Start::Manual]);
    if (text("name"_L1).trimmed().isEmpty() || !SessionCatalog::isSshReference(server) || !forward || !isPort(forward->port)
        || (words.size() > 1 && !isPort(forward->route.port))
        || !(atServer || type == (words.size() > 1 ? "local"_L1 : "dynamic"_L1)) || !starts.values().contains(start))
        return {};
    Tunnel tunnel{.name = text("name"_L1), .server = server, .atServer = atServer, .forward = *forward, .start = starts.key(start)};
    if (tunnel.isProxy()) {
        // Others at the server reach the port, too.
        tunnel.password = value["password"_L1].toBool(atServer);
        tunnel.environment = value["environment"_L1].toBool(atServer);
        tunnel.noProxy = value["noProxy"_L1].toString(usualNoProxy);
        tunnel.forward.route.toThisComputer = !atServer || value["thisComputer"_L1].toBool(false);
    }
    return tunnel;
}

QString invalidTunnel()
{
    return QCoreApplication::translate("Muxora", "Invalid name, server or ports of a tunnel.");
}

} // namespace

bool Tunnel::forwardsLike(const Tunnel& other) const
{
    return server == other.server && atServer == other.atServer && forward.words() == other.forward.words()
        && password == other.password && forward.route.toThisComputer == other.forward.route.toThisComputer;
}

TunnelStore::TunnelStore(const QString& userDirectory, QObject* parent)
    : QObject(parent), directory_(QDir(userDirectory).absoluteFilePath(u"tunnels"_s))
{
    connect(&watched_, &WatchedFiles::changed, this, &TunnelStore::refresh);
    refresh();
}

QString TunnelStore::path(const QString& id) const
{
    return directory_ + u'/' + id + u".json"_s;
}

void TunnelStore::refresh()
{
    const auto state = [this] {
        QMap<QString, QByteArray> files;
        for (const Tunnel& tunnel : std::as_const(tunnels_))
            files.insert(tunnel.id, tunnel.bytes);
        return std::pair(files, problems_);
    };
    const auto before = state();
    // What changes between reading a file and watching it goes unnoticed.
    if (watched_.watch(read()))
        watched_.watch(read());
    if (before != state())
        emit changed();
}

QStringList TunnelStore::read()
{
    // A name that no file has makes the directory watched, too.
    QStringList files{directory_ + "/*"_L1};
    problems_.clear();
    const auto known = std::exchange(tunnels_, {});
    for (const QFileInfo& info : QDir(directory_).entryInfoList({u"*.json"_s}, QDir::Files)) {
        const QString id = info.completeBaseName();
        files << info.filePath();
        JsonFile file;
        QString error;
        auto tunnel = file.read(info.filePath(), &error) ? fromJson(file.value) : std::nullopt;
        if (tunnel) {
            tunnel->id = id;
            tunnel->bytes = file.bytes;
            tunnels_.insert(id, *tunnel);
            continue;
        }
        problems_.insert(info.filePath(), error.isEmpty() ? invalidTunnel() : error);
        if (known.contains(id))
            tunnels_.insert(id, known[id]);
    }
    return files;
}

bool TunnelStore::save(Tunnel& tunnel, QString* error,
                       const std::function<bool(const QString& id, QString* error)>& beforeWrite)
{
    const QJsonObject wanted = toJson(tunnel);
    if (!fromJson(wanted)) {
        *error = invalidTunnel();
        return false;
    }
    const QString id = tunnel.id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : tunnel.id;
    JsonFile file;
    if (!file.read(path(id), error) || file.bytes != tunnel.bytes) {
        *error = QCoreApplication::translate("Muxora", "The file was changed by someone else meanwhile.");
        refresh();
        return false;
    }
    const QByteArray bytes = tunnel.id.isEmpty() ? QJsonDocument(wanted).toJson()
                                                 : editedJson(file.text, toJson(tunnels_[tunnel.id]), wanted).toUtf8();
    if (beforeWrite && !beforeWrite(id, error))
        return false;
    if (!JsonFile::write(path(id), bytes, error))
        return false;
    refresh();
    tunnel = tunnels_[id];
    return true;
}

bool TunnelStore::remove(const QString& id, QString* error)
{
    QFile file(path(id));
    const bool removed = file.remove();
    if (!removed)
        *error = file.errorString();
    refresh();
    return removed;
}

} // namespace muxora
