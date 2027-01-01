#include "recent_servers.hpp"

#include "common/json_file.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace muxora {

namespace {

constexpr auto key = "recentServers"_L1;
constexpr qsizetype most = 50; // As many as electerm keeps.

QJsonObject contents(const QString& path)
{
    JsonFile file;
    QString error;
    return file.read(path, &error) ? file.value.toObject() : QJsonObject(); // It may get lost.
}

} // namespace

RecentServers::RecentServers(QString file)
    : file_(std::move(file))
    , references_(contents(file_)[key].toVariant().toStringList())
{
}

bool RecentServers::add(const QString& reference)
{
    if (!references_.isEmpty() && references_.first() == reference)
        return false;
    references_.removeOne(reference);
    references_.prepend(reference);
    references_.resize(std::min(references_.size(), most));
    save();
    return true;
}

bool RecentServers::clear()
{
    if (references_.isEmpty())
        return false;
    references_.clear();
    save();
    return true;
}

void RecentServers::save() const
{
    QJsonObject all = contents(file_);
    all[key] = QJsonArray::fromStringList(references_);
    QString error;
    if (!JsonFile::write(file_, QJsonDocument(all).toJson(), &error))
        qWarning().noquote() << error;
}

} // namespace muxora
