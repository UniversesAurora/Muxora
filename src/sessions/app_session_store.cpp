#include "app_session_store.hpp"

#include "common/json_file.hpp"
#include "edited_json.hpp"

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

QString invalidSession()
{
    return QCoreApplication::translate("Muxora", "Invalid session name or connection settings.");
}

QString changedMeanwhile()
{
    return QCoreApplication::translate("Muxora", "The file was changed by someone else meanwhile.");
}

bool isForSsh(const SessionTarget& target)
{
    return std::holds_alternative<SshTarget>(target);
}

QJsonObject toJson(const AppSessionStore::Session& session)
{
    QJsonObject object = session_target::toJson(session.target);
    object["name"_L1] = session.name;
    if (!session.alias.isEmpty())
        object["alias"_L1] = session.alias;
    if (!session.synced && isForSsh(session.target))
        object["synced"_L1] = false;
    if (!session.options.isEmpty())
        object["options"_L1] = session.options;
    if (!session.settings.isEmpty())
        object["settings"_L1] = session.settings;
    if (!session.syncSnapshot.isEmpty())
        object["syncSnapshot"_L1] = session.syncSnapshot;
    if (!session.syncConflict.isEmpty())
        object["syncConflict"_L1] = session.syncConflict;
    if (!session.icon.isEmpty())
        object["icon"_L1] = session.icon;
    if (!session.color.isEmpty())
        object["color"_L1] = session.color;
    if (session.favorite)
        object["favorite"_L1] = true;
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
        nodes.append({.name = entry["name"_L1].toString(), .color = entry["color"_L1].toString(), .children = std::move(*children)});
    }
    return nodes;
}

QJsonArray toJson(const QList<Node>& nodes)
{
    QJsonArray array;
    for (const Node& node : nodes) {
        if (node.id.isEmpty()) {
            QJsonObject folder{{"name"_L1, node.name}, {"items"_L1, toJson(node.children)}};
            if (!node.color.isEmpty())
                folder["color"_L1] = node.color;
            array.append(folder);
        } else {
            array.append(node.id);
        }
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

bool AppSessionStore::valid(const QString& name, const SessionTarget& target)
{
    return !name.trimmed().isEmpty() && session_target::valid(target);
}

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
    const QString name = value["name"_L1].toString();
    const auto target = session_target::fromJson(value);
    if (!target || !valid(name, *target)) {
        problems_.insert(path, invalidSession());
        return {};
    }
    return Session{.id = id,
                   .name = name,
                   .target = *target,
                   .bytes = file.bytes,
                   .alias = value["alias"_L1].toString(),
                   .synced = isForSsh(*target) && value["synced"_L1].toBool(true),
                   .options = value["options"_L1].toObject(),
                   .settings = value["settings"_L1].toObject(),
                   .syncSnapshot = value["syncSnapshot"_L1].toObject(),
                   .syncConflict = value["syncConflict"_L1].toObject(),
                   .icon = value["icon"_L1].toString(),
                   .color = value["color"_L1].toString(),
                   .favorite = value["favorite"_L1].toBool(false)};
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

QString AppSessionStore::add(const QString& name, const SessionTarget& target, QString* error)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return insert({{.id = id, .name = name, .target = target}}, error) ? id : QString();
}

bool AppSessionStore::insert(const QList<Session>& sessions, QString* error)
{
    if (!std::ranges::all_of(sessions, [](const Session& session) { return valid(session.name, session.target); })) {
        *error = invalidSession();
        return false;
    }
    const bool written = std::ranges::all_of(sessions, [&](const Session& session) {
        return JsonFile::write(itemPath(session.id), QJsonDocument(toJson(session)).toJson(), error);
    });
    refresh();
    return written;
}

bool AppSessionStore::update(const Session& before, const QString& name, const SessionTarget& target, QString* error)
{
    Session after = before;
    after.name = name;
    after.target = target;
    return update(before, after, error);
}

bool AppSessionStore::update(const Session& before, const Session& after, QString* error)
{
    return save(itemPath(before.id), before, after, error);
}

bool AppSessionStore::updateDeleted(const Deleted& before, const Session& after, QString* error)
{
    return save(before.file, before.session, after, error);
}

bool AppSessionStore::save(const QString& path, const Session& before, const Session& after, QString* error)
{
    if (!valid(after.name, after.target)) {
        *error = invalidSession();
        return false;
    }
    JsonFile file;
    if (!file.read(path, error) || file.bytes != before.bytes) {
        *error = changedMeanwhile();
        refresh();
        return false;
    }
    const QString text = editedJson(file.text, toJson(before), toJson(after));
    if (!JsonFile::write(path, text.toUtf8(), error))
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
