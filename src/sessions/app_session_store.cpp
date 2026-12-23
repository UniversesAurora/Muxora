#include "app_session_store.hpp"

#include "common/json_file.hpp"

#include <jsonc/jsonc.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>
#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Node = AppSessionStore::Node;

constexpr int daysKept = 30;

// The rules for what the user types to connect also keep passwords out.
bool valid(const QString& name, const SshTarget& target)
{
    const auto parsed = SshTarget::parse(SshTarget{.host = target.host, .user = target.user}.text());
    return !name.trimmed().isEmpty() && parsed && parsed->host == target.host && parsed->user == target.user
        && target.port >= 0 && target.port <= 65535
        && std::ranges::all_of(target.jumps.value_or(QStringList()),
                               [](const QString& jump) { return SshTarget::parse(jump).has_value(); });
}

QString invalidSession()
{
    return QCoreApplication::translate("Muxora", "Invalid session name or SSH connection settings.");
}

QString changedMeanwhile()
{
    return QCoreApplication::translate("Muxora", "The file was changed by someone else meanwhile.");
}

QJsonObject toJson(const QString& name, const SshTarget& target)
{
    QJsonObject object{{"name"_L1, name}, {"host"_L1, target.host}};
    if (!target.user.isEmpty())
        object["user"_L1] = target.user;
    if (target.port)
        object["port"_L1] = target.port;
    if (target.jumps)
        object["jumps"_L1] = QJsonArray::fromStringList(*target.jumps);
    return object;
}

std::optional<QList<Node>> nodesFrom(const QJsonValue& value)
{
    if (!value.isArray())
        return {};
    QList<Node> nodes;
    for (const QJsonValue entry : value.toArray()) {
        if (entry.isString()) {
            nodes.append({.id = entry.toString()});
            continue;
        }
        auto children = nodesFrom(entry["items"_L1]);
        if (!children || !entry["name"_L1].isString())
            return {};
        nodes.append({.name = entry["name"_L1].toString(), .children = std::move(*children)});
    }
    return nodes;
}

QJsonArray toJson(const QList<Node>& nodes)
{
    QJsonArray array;
    for (const Node& node : nodes) {
        if (node.id.isEmpty())
            array.append(QJsonObject{{"name"_L1, node.name}, {"items"_L1, toJson(node.children)}});
        else
            array.append(node.id);
    }
    return array;
}

// Takes out sessions that are not there, or were seen before.
void prune(QList<Node>& nodes, QSet<QString>& unplaced)
{
    nodes.removeIf([&](const Node& node) { return !node.id.isEmpty() && !unplaced.remove(node.id); });
    for (Node& node : nodes)
        prune(node.children, unplaced);
}

} // namespace

AppSessionStore::AppSessionStore(const QString& userDirectory, QObject* parent)
    : QObject(parent)
    , items_(QDir(userDirectory).absoluteFilePath(u"sessions/items"_s))
    , deletedItems_(QDir(userDirectory).absoluteFilePath(u"sessions/deleted"_s))
    , catalog_(QDir(userDirectory).absoluteFilePath(u"sessions/catalog.json"_s))
{
    connect(&watched_, &WatchedFiles::changed, this, &AppSessionStore::refresh);
    refresh();
    const QDateTime oldest = QDateTime::currentDateTimeUtc().addDays(-daysKept);
    if (deleted_.removeIf([&](const Deleted& deleted) { return deleted.at < oldest && QFile::remove(deleted.file); }))
        refresh();
}

QString AppSessionStore::itemPath(const QString& id) const
{
    return items_ + u'/' + id + u".json"_s;
}

void AppSessionStore::refresh()
{
    const auto before = std::tuple(sessions_, tree_, deleted_, problems_);
    // What changes between reading a file and watching it goes unnoticed.
    if (watched_.watch(read()))
        watched_.watch(read());
    if (before != std::tie(sessions_, tree_, deleted_, problems_))
        emit changed();
}

std::optional<AppSessionStore::Session> AppSessionStore::readSession(const QString& path, const QString& id)
{
    JsonFile file;
    QString error;
    if (!file.read(path, &error)) {
        problems_.insert(path, error);
        return {};
    }
    const QJsonValue& value = file.value;
    Session session{.id = id,
                    .name = value["name"_L1].toString(),
                    .target = {.host = value["host"_L1].toString(),
                               .user = value["user"_L1].toString(),
                               .port = value["port"_L1].toInt(value["port"_L1].isUndefined() ? 0 : -1)},
                    .bytes = file.bytes};
    if (const QJsonValue jumps = value["jumps"_L1]; !jumps.isUndefined())
        session.target.jumps = jumps.toVariant().toStringList();
    if (!valid(session.name, session.target)) {
        problems_.insert(path, invalidSession());
        return {};
    }
    return session;
}

QStringList AppSessionStore::read()
{
    // Names that no file has make their directories watched, too.
    QStringList files{catalog_, items_ + "/*"_L1, deletedItems_ + "/*"_L1};
    problems_.clear();
    const QStringList pattern{u"*.json"_s};

    const auto known = std::exchange(sessions_, {});
    for (const QFileInfo& info : QDir(items_).entryInfoList(pattern, QDir::Files)) {
        const QString path = info.filePath();
        const QString id = info.completeBaseName();
        files << path;
        if (const auto session = readSession(path, id))
            sessions_.insert(id, *session);
        else if (known.contains(id))
            sessions_.insert(id, known[id]);
    }

    JsonFile catalog;
    QString error;
    std::optional<QList<Node>> nodes = QList<Node>();
    if (!catalog.read(catalog_, &error))
        problems_.insert(catalog_, error);
    else if (!catalog.value.isUndefined() && !(nodes = nodesFrom(catalog.value)))
        problems_.insert(catalog_, QCoreApplication::translate("Muxora", "Invalid session folders or order."));
    catalogBytes_ = catalog.bytes;
    tree_ = nodes.value_or(QList<Node>());
    QSet<QString> unplaced(sessions_.keyBegin(), sessions_.keyEnd());
    prune(tree_, unplaced);
    for (const QString& id : sessions_.keys()) {
        if (unplaced.contains(id))
            tree_.append({.id = id});
    }

    deleted_.clear();
    for (const QFileInfo& info : QDir(deletedItems_).entryInfoList(pattern, QDir::Files)) {
        const QString path = info.filePath();
        const QString name = info.completeBaseName();
        bool ours = false;
        const auto at = QDateTime::fromMSecsSinceEpoch(name.section(u'_', 0, 0).toLongLong(&ours), QTimeZone::UTC);
        if (!ours)
            continue;
        files << path;
        if (const auto session = readSession(path, name.section(u'_', 1)))
            deleted_.append({path, at, *session});
    }
    std::ranges::stable_sort(deleted_, std::greater(), &Deleted::at);
    return files;
}

QString AppSessionStore::add(const QString& name, const SshTarget& target, QString* error)
{
    if (!valid(name, target)) {
        *error = invalidSession();
        return {};
    }
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!JsonFile::write(itemPath(id), QJsonDocument(toJson(name, target)).toJson(), error))
        return {};
    refresh();
    return id;
}

bool AppSessionStore::update(const Session& before, const QString& name, const SshTarget& target, QString* error)
{
    if (!valid(name, target)) {
        *error = invalidSession();
        return false;
    }
    JsonFile file;
    if (!file.read(itemPath(before.id), error) || file.bytes != before.bytes) {
        *error = changedMeanwhile();
        refresh();
        return false;
    }
    const QJsonObject old = toJson(before.name, before.target);
    const QJsonObject wanted = toJson(name, target);
    for (const auto& key : {u"name"_s, u"host"_s, u"user"_s, u"port"_s, u"jumps"_s}) {
        if (old[key] != wanted[key])
            file.text = *(wanted.contains(key) ? jsonc::setValue(file.text, {key}, wanted[key])
                                               : jsonc::remove(file.text, {key}));
    }
    if (!JsonFile::write(itemPath(before.id), file.text.toUtf8(), error))
        return false;
    refresh();
    return true;
}

bool AppSessionStore::move(const QString& from, const QString& to, QString* error)
{
    QDir().mkpath(QFileInfo(to).path());
    QFile file(from);
    const bool moved = file.rename(to);
    if (!moved)
        *error = file.errorString();
    refresh();
    return moved;
}

bool AppSessionStore::remove(const QString& id, QString* error)
{
    const auto now = QString::number(QDateTime::currentMSecsSinceEpoch());
    return move(itemPath(id), deletedItems_ + u'/' + now + u'_' + id + u".json"_s, error);
}

bool AppSessionStore::restore(const Deleted& deleted, QString* error)
{
    return move(deleted.file, itemPath(deleted.session.id), error);
}

bool AppSessionStore::setTree(const QList<Node>& tree, QString* error)
{
    JsonFile file;
    if (!file.read(catalog_, error) || file.bytes != catalogBytes_) {
        *error = changedMeanwhile();
        refresh();
        return false;
    }
    if (problems_.contains(catalog_)) { // The user has yet to mend it.
        *error = problems_[catalog_];
        return false;
    }
    if (!JsonFile::write(catalog_, QJsonDocument(toJson(tree)).toJson(), error))
        return false;
    refresh();
    return true;
}

} // namespace muxora
