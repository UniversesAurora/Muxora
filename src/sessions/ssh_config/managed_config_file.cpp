#include "managed_config_file.hpp"

#include "managed_config_sync.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora::ssh {
namespace {

QString cannotWrite(const QString& path)
{
    return QCoreApplication::translate("Muxora", "Cannot write %1.").arg(QDir::toNativeSeparators(path));
}

// As written in the configuration.
QString relative(const QString& path, const QString& configFile)
{
    return QFileInfo(configFile).absoluteDir().relativeFilePath(path);
}

} // namespace

bool isManaged(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly)
        && std::ranges::any_of(Document::parse(file.readAll()).lines, [](const Line& line) { return line.comment.trimmed() == managedNotice; });
}

QList<NameClash> nameClashes(const AppSessionStore& store, const SshHosts& hosts)
{
    QList<NameClash> result;
    for (const auto& session : store.sessions()) {
        const QString alias = session.alias.isEmpty() ? aliasFor(session.name, {}) : session.alias;
        if (session.synced && hosts.names().contains(alias, Qt::CaseInsensitive))
            result << NameClash{session.id, alias};
    }
    return result;
}

bool settle(AppSessionStore& store, const NameClash& clash, ClashChoice choice, QString* error)
{
    const auto before = store.sessions().value(clash.session);
    auto after = before;
    after.alias = choice == ClashChoice::HideHost ? clash.alias : QString(); // Else a free one is found.
    after.synced = choice != ClashChoice::LeaveOut;
    return store.update(before, after, error);
}

bool isIncluded(const QString& path, const QString& configFile)
{
    const auto current = plan(Documents::read(configFile), {InsertInclude{relative(path, configFile)}});
    return current.issue == Issue::None && current.changes.isEmpty();
}

QString include(const QString& path, const QString& configFile, const WriteOptions& options)
{
    QDir().mkpath(QFileInfo(configFile).absolutePath());
    const auto result = write(Documents::read(configFile), {InsertInclude{relative(path, configFile)}}, options);
    return result.status == Status::Written ? QString() : cannotWrite(configFile);
}

QString stopManaging(const QString& path, const WriteOptions& options)
{
    const auto docs = Documents::read(path);
    const auto doc = docs.files.value(docs.root);
    QByteArray bytes = doc.toText();
    bytes.replace(bytes.indexOf(managedNotice), managedNotice.size(), stoppedNotice);
    return writeManaged(docs, bytes, options).status == Status::Written ? QString() : cannotWrite(path);
}

QString removeManaged(const QString& path, const QString& configFile, const WriteOptions& options)
{
    // So that there is a backup of what is in it now.
    if (const QString error = stopManaging(path, options); !error.isEmpty())
        return error;
    if (!QFile::remove(path))
        return cannotWrite(path);
    for (const QString& file : exportedKeys(path))
        QFile::remove(file);
    const QString directory = QFileInfo(path).absolutePath();
    QDir(directory).rmdir(u"keys"_s); // Only when they are empty.
    QDir().rmdir(directory);
    // Last: ssh does not mind when the file it names is missing.
    const auto result = write(Documents::read(configFile), {RemoveMuxoraInclude{relative(path, configFile)}}, options);
    return result.status == Status::Written ? QString() : cannotWrite(configFile);
}

} // namespace muxora::ssh
