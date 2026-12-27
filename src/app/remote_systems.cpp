#include "remote_systems.hpp"

#include "common/json_file.hpp"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>

namespace muxora {

RemoteSystems::RemoteSystems(QString file)
    : file_(std::move(file))
{
    JsonFile stored;
    QString error;
    if (!stored.read(file_, &error))
        return;
    const QJsonObject systems = stored.value.toObject();
    for (auto system = systems.begin(); system != systems.end(); ++system) {
        if (system->isString())
            systems_.insert(system.key(), system->toString());
    }
}

bool RemoteSystems::set(const QString& reference, const QString& system)
{
    if (systems_.value(reference) == system)
        return false;
    systems_.insert(reference, system);
    save();
    return true;
}

QStringList RemoteSystems::change(const std::function<QString(const QString&)>& changed)
{
    QMap<QString, QString> systems;
    for (auto system = systems_.cbegin(); system != systems_.cend(); ++system) {
        if (const QString reference = changed(system.key()); !reference.isEmpty())
            systems.insert(reference, system.value());
    }
    if (systems == systems_)
        return {};
    systems_.swap(systems);
    save();
    QStringList others = systems.keys() + systems_.keys();
    others.removeDuplicates();
    others.removeIf([&](const QString& reference) { return systems.value(reference) == systems_.value(reference); });
    return others;
}

void RemoteSystems::save() const
{
    QJsonObject all;
    for (auto system = systems_.cbegin(); system != systems_.cend(); ++system)
        all.insert(system.key(), system.value());
    QString error;
    if (!JsonFile::write(file_, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
}

} // namespace muxora
